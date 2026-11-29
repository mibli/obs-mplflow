#include "adapters/obs/editor_registry.hpp"
#include "adapters/obs/source_settings.hpp"
#include "adapters/persistence/json_codec.hpp"
#include "support/obs/fake_obs.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <obs-module.h>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
using namespace playlist;
using namespace playlist::playback;

namespace {
void check(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}

template <class Predicate>
void pump(const obs_source_info& info, void* source, Predicate predicate) {
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline)
            throw std::runtime_error("Host callback test timed out");
        fake_obs::tick();
        if (info.video_tick)
            info.video_tick(source, 0.016f);
        std::this_thread::yield();
    }
}

auto ids(const persistence::Configuration& c) {
    std::vector<ItemId> result;
    for (const auto& entry : c.playlist->entries())
        result.push_back(std::get<MediaItem>(entry).id);
    return result;
}

// Contract: production source callbacks compose one live runtime, decoder and
// output bridge per source. A source may be edited off-scene and persisted via
// its JSON string; editor access must neither own the source nor outlive its
// runtime. This is one integration scenario because the saved settings and
// stale editor handle must survive the same source's destroy/recreate boundary.
//
// Plan:
//   1. Register the source, verify informational Properties and create an
//      empty, restartable input.
//   2. Edit the existing runtime off-scene, including duplicate occurrences;
//      verify stable identities, coalesced saves and streaming facts.
//   3. Start through the native restart callback, verify decoder ownership,
//      copied audio, delegated video and observed parent media-start signal.
//   4. Activate/deactivate, reconcile an off-scene policy change, reactivate
//      the same attempt, exercise native transport and observe a fresh token
//      on editor selection. Verify manual pause across activation and change
//      Stop-only to Stop-and-reactivate while hidden. Retire the source while
//      its editor access lives.
//   5. Restore the same JSON checkpoint, edit a directory, and verify that the
//      old access remains detached and every resource is retired.
//   6. Reject malformed JSON without silently replacing the checkpoint.
// The libobs double exercises our real callbacks, not OBS's GUI, ABI or decoder.
void source_contract() {
    // 1. Registration, empty configuration and ownership.
    fake_obs::reset();
    check(obs_module_load(), "Module loads");
    const auto& info = fake_obs::registered_source();
    check(std::string(info.id) == "experimental_playlist_source", "Stable source ID");
    check((info.output_flags &
           (OBS_SOURCE_AUDIO | OBS_SOURCE_VIDEO | OBS_SOURCE_CONTROLLABLE_MEDIA)) ==
              (OBS_SOURCE_AUDIO | OBS_SOURCE_VIDEO | OBS_SOURCE_CONTROLLABLE_MEDIA),
          "Parent is audio/video media input");
    using DataRef = std::unique_ptr<obs_data_t, decltype(&obs_data_release)>;
    using ParentRef = std::unique_ptr<obs_source_t, decltype(&obs_source_release)>;
    using SourceRef = std::unique_ptr<void, decltype(info.destroy)>;
    const DataRef settings{obs_data_create(), obs_data_release};
    info.get_defaults(settings.get());
    obs_data_set_string(settings.get(), "unrelated_setting", "retain me");
    const ParentRef parent{obs_source_create_private("parent", "parent", settings.get()),
                           obs_source_release};
    SourceRef source{info.create(settings.get(), parent.get()), info.destroy};
    check(bool(source), "Source creates with empty settings");
    check(info.get_properties && !info.update,
          "Native properties are informational, not a settings replacement endpoint");
    // Descriptor queries must work even without a live source instance.
    for (auto* context : {static_cast<void*>(nullptr), source.get()}) {
        const std::unique_ptr<obs_properties_t, decltype(&obs_properties_destroy)> props{
            info.get_properties(context), obs_properties_destroy};
        check(bool(props), "Host owns an independently allocated descriptor list");
        auto* property = obs_properties_first(props.get());
        check(property && obs_property_text_type(property) == OBS_TEXT_INFO &&
                  obs_property_text_info_word_wrap(property),
              "Only a wrapped read-only instruction");
        check(std::string(obs_property_description(property)).find("Tools > Edit playlist") !=
                      std::string::npos &&
                  std::string(obs_property_name(property)) != obs::configuration_key,
              "Instruction identifies the editor without exposing JSON");
        check(!obs_property_next(&property), "No additional native controls");
    }
    check(std::string(obs_data_get_string(settings.get(), "playlist_manager_info")).empty(),
          "Instruction does not create a persisted setting");
    check(info.media_get_state(source.get()) == OBS_MEDIA_STATE_STOPPED,
          "Idle parent is restartable by the OBS toolbar");

    const auto registry = *static_cast<std::shared_ptr<obs::EditorRegistry>*>(info.type_data);
    const auto access = registry->find(parent.get());
    check(access && access->connected(), "Live runtime is accessible without owning source");
    auto saved = [&] {
        info.save(source.get(), settings.get());
        return persistence::json::deserialize(
            obs_data_get_string(settings.get(), obs::configuration_key));
    };
    check(saved().playlist->entries().empty(), "Absent JSON creates an empty playlist");
    check(fake_obs::source_count() == 1, "Empty playlist has no decoder");

    // 2. Off-scene editor commands, persisted configuration, and environment facts.
    for (const auto* path : {"/music/a.mp3", "/music/b.mp3", "/music/a.mp3"}) {
        check(access->post(EditCommand{InsertMedia{std::nullopt, LocalFile{path}}}),
              "Editor adds a local occurrence");
    }
    pump(info, source.get(), [&] { return saved().playlist->entries().size() == 3; });
    const auto original = saved();
    check(ids(original)[0] != ids(original)[2], "Duplicate paths have distinct occurrence IDs");
    check(!access->snapshot()->state.source_active, "Edits commit while source is inactive");
    check(registry->take_save_request() && !registry->take_save_request(),
          "Committed insertions request one coalesced save");

    check(access->post(EditCommand{MoveEntry{ids(original)[1], 0}}), "Editor move accepted");
    pump(info, source.get(), [&] { return ids(saved())[0] == ids(original)[1]; });
    const auto reordered = saved();
    check(ids(reordered)[1] == ids(original)[0] && ids(reordered)[2] == ids(original)[2],
          "Reordering retains duplicate occurrence identities");
    check(registry->take_save_request() && !registry->take_save_request(),
          "Committed move requests one coalesced save");
    check(std::string(obs_data_get_string(settings.get(), "unrelated_setting")) == "retain me",
          "Save writes only the playlist JSON setting");

    registry->set_streaming(true);
    pump(info, source.get(), [&] { return access->snapshot()->state.streaming_established; });
    check(!registry->take_save_request(), "Environment facts do not request save");

    // 3. Native restart, output readiness, and parent transport notification.
    info.media_restart(source.get());
    pump(info, source.get(), [&] { return fake_obs::source_count() >= 2; });
    auto& decoder = fake_obs::source(1);
    check(decoder.mixers == 0 && decoder.active_refs == 1,
          "Private decoder is active but not independently mixed");
    check(fake_obs::source(0).media_started_signals == 0,
          "Loading alone must not emit parent media_started");

    decoder.width = 640;
    decoder.height = 360;
    decoder.duration = 10000;
    decoder.position = 1000;
    decoder.state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::audio(1, 100, false, 123456);
    check(fake_obs::wait_for_audio(0, 1), "Parent receives copied audio");
    check(fake_obs::source(0).output_audio[0].timestamp == 123456 &&
              fake_obs::source(0).first_samples[0] == 0.25f,
          "Audio timestamp and sample preserved");
    check(info.get_width(source.get()) == 640 && info.get_height(source.get()) == 360,
          "Parent dimensions delegate");
    info.video_render(source.get(), nullptr);
    check(decoder.renders == 1, "Parent renders private decoder");
    pump(info, source.get(), [&] { return fake_obs::source(0).media_started_signals == 1; });
    check(info.media_get_state(source.get()) == OBS_MEDIA_STATE_PLAYING,
          "Parent reports observed playback");
    info.video_tick(source.get(), 0.016f);
    check(fake_obs::source(0).media_started_signals == 1,
          "Repeated tick does not duplicate attempt start");
    const auto first_token = access->snapshot()->state.token;

    // 4. Native lifecycle and transport, editor-started replacement, destruction.
    info.activate(source.get());
    pump(info, source.get(), [&] { return access->snapshot()->state.source_active; });
    info.deactivate(source.get());
    pump(info, source.get(), [&] { return !access->snapshot()->state.source_active; });
    check(access->snapshot()->state.token == first_token && decoder.releases == 0,
          "Default visibility policy continues the same attempt across host activation edges");

    // Change the lifecycle policy while already inactive, without another edge.
    const LifecyclePolicy lifecycle{VisibilityBehavior::pause_and_reactivate,
                                    ReactivationBehavior::resume_item};
    check(access->post(SetLifecyclePolicy{lifecycle}), "Off-scene lifecycle edit accepted");
    pump(info, source.get(), [&] {
        return access->snapshot()->state.paused_by_visibility && !decoder.pause_requests.empty() &&
               decoder.pause_requests.back();
    });
    decoder.state = OBS_MEDIA_STATE_PAUSED;
    pump(info, source.get(),
         [&] { return info.media_get_state(source.get()) == OBS_MEDIA_STATE_PAUSED; });
    info.activate(source.get());
    pump(info, source.get(),
         [&] { return access->snapshot()->state.source_active && !decoder.pause_requests.back(); });
    decoder.state = OBS_MEDIA_STATE_PLAYING;
    pump(info, source.get(),
         [&] { return info.media_get_state(source.get()) == OBS_MEDIA_STATE_PLAYING; });
    check(access->snapshot()->state.token == first_token && decoder.releases == 0,
          "Visibility resume keeps the parent and private decoder attempt");

    info.media_play_pause(source.get(), true);
    pump(info, source.get(),
         [&] { return !decoder.pause_requests.empty() && decoder.pause_requests.back(); });
    decoder.state = OBS_MEDIA_STATE_PAUSED;
    pump(info, source.get(),
         [&] { return info.media_get_state(source.get()) == OBS_MEDIA_STATE_PAUSED; });
    info.media_play_pause(source.get(), false);
    pump(info, source.get(), [&] { return !decoder.pause_requests.back(); });
    decoder.state = OBS_MEDIA_STATE_PLAYING;
    pump(info, source.get(),
         [&] { return info.media_get_state(source.get()) == OBS_MEDIA_STATE_PLAYING; });
    info.video_tick(source.get(), 0.016f);
    check(fake_obs::source(0).media_started_signals == 1,
          "Resume is not a second start of the same playback attempt");

    // A native manual pause is an operation on this attempt, not a persistent
    // override of the configured activation policy.
    info.media_play_pause(source.get(), true);
    pump(info, source.get(), [&] { return decoder.pause_requests.back(); });
    decoder.state = OBS_MEDIA_STATE_PAUSED;
    pump(info, source.get(),
         [&] { return info.media_get_state(source.get()) == OBS_MEDIA_STATE_PAUSED; });
    info.deactivate(source.get());
    pump(info, source.get(), [&] { return !access->snapshot()->state.source_active; });
    info.activate(source.get());
    pump(info, source.get(),
         [&] { return access->snapshot()->state.source_active && !decoder.pause_requests.back(); });
    decoder.state = OBS_MEDIA_STATE_PLAYING;
    pump(info, source.get(),
         [&] { return info.media_get_state(source.get()) == OBS_MEDIA_STATE_PLAYING; });
    check(access->snapshot()->state.token == first_token && decoder.releases == 0,
          "Manual pause is resumed on the next real activation");

    info.media_set_time(source.get(), 3000);
    pump(info, source.get(), [&] { return !decoder.seeks.empty(); });
    check(decoder.seeks.back() == 3000, "Native seek reaches decoder");
    info.media_stop(source.get());
    pump(info, source.get(), [&] { return decoder.releases == 1; });
    check(decoder.active_refs == 0 && decoder.disconnected_before_release,
          "Stop retires decoder and active lease");

    check(access->post(Select{ids(reordered)[1]}), "Editor starts another occurrence");
    pump(info, source.get(), [&] { return fake_obs::source_count() >= 3; });
    auto& next_decoder = fake_obs::source(2);
    next_decoder.duration = 8000;
    next_decoder.state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::audio(2);
    pump(info, source.get(), [&] { return fake_obs::source(0).media_started_signals == 2; });
    check(access->snapshot()->state.token != first_token,
          "Editor playback has a fresh token and notifies the native toolbar");

    // Reproduce the reported live policy transition with the same source.
    const LifecyclePolicy stop_only{VisibilityBehavior::stop_when_inactive,
                                    ReactivationBehavior::current_item};
    check(access->post(SetLifecyclePolicy{stop_only}), "Stop-only policy accepted");
    pump(info, source.get(), [&] { return access->snapshot()->state.lifecycle == stop_only; });
    const auto previous_token = access->snapshot()->state.token;
    const auto previous_item = access->snapshot()->state.current;
    info.deactivate(source.get());
    pump(info, source.get(), [&] {
        return !access->snapshot()->state.source_active && !access->snapshot()->state.token &&
               next_decoder.releases == 1;
    });
    const LifecyclePolicy stop_reactivate{VisibilityBehavior::stop_and_reactivate,
                                          ReactivationBehavior::current_item};
    check(access->post(SetLifecyclePolicy{stop_reactivate}), "Hidden policy edit accepted");
    pump(info, source.get(),
         [&] { return access->snapshot()->state.lifecycle == stop_reactivate; });
    check(!access->snapshot()->state.token && fake_obs::source_count() == 3,
          "Changing the hidden stopped source does not open a decoder");
    info.activate(source.get());
    pump(info, source.get(), [&] {
        const auto token = access->snapshot()->state.token;
        return fake_obs::source_count() >= 4 && token && token != previous_token;
    });
    auto& reactivated_decoder = fake_obs::source(3);
    check(access->snapshot()->state.current == previous_item,
          "Next activation reloads the surviving checkpoint exactly once");
    reactivated_decoder.duration = 8000;
    reactivated_decoder.state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::audio(3);
    pump(info, source.get(), [&] { return fake_obs::source(0).media_started_signals == 3; });
    check(fake_obs::source_count() == 4, "Exactly one decoder opens on reactivation");
    check(access->post(SetLifecyclePolicy{lifecycle}), "Restore policy for persistence test");
    pump(info, source.get(), [&] { return access->snapshot()->state.lifecycle == lifecycle; });

    info.save(source.get(), settings.get());
    source.reset();
    check(!access->connected() && !registry->find(parent.get()) && !access->post(Start{}) &&
              !access->post_fence() && access->snapshot(),
          "Editor survives detach without runtime access");
    check(next_decoder.releases == 1 && reactivated_decoder.releases == 1 &&
              fake_obs::callback_count() == 0,
          "Destroy retires live decoder and removes global tick");

    // 5. Restore the same JSON, without retaining any earlier runtime or decoder.
    source.reset(info.create(settings.get(), parent.get()));
    check(bool(source), "Saved source restores");
    check(ids(saved()) == ids(reordered) && !saved().playback.shuffle &&
              saved().lifecycle == lifecycle,
          "JSON restores identity, order and both lifecycle choices");
    const auto restored = registry->find(parent.get());
    check(restored != access && restored->connected() && !access->connected(),
          "Recreated source has a new access handle; old handle stays detached");
    pump(info, source.get(), [&] { return restored->snapshot()->state.streaming_established; });

    check(
        restored->post(EditCommand{InsertDirectory{std::nullopt, "/missing-v26-directory", true}}),
        "Directory edit reaches existing runtime");
    pump(info, source.get(), [&] { return saved().playlist->entries().size() == 4; });
    check(std::get<DirectoryEntry>(saved().playlist->entries().back()).recursive,
          "JSON exports directory configuration");
    source.reset();
    check(!restored->connected() && !registry->find(parent.get()), "Restored source also detaches");

    // 6. Invalid persisted JSON is not interpreted as an empty playlist.
    obs_data_set_string(settings.get(), obs::configuration_key, "{invalid");
    source.reset(info.create(settings.get(), parent.get()));
    check(!source, "Malformed configuration rejects creation");
    check(std::string(obs_data_get_string(settings.get(), obs::configuration_key)) == "{invalid",
          "Failed creation leaves original configuration intact");
    check(fake_obs::callback_count() == 0 && fake_obs::live_settings() == 1,
          "Only the test-owned settings reference remains before scope exit");
}
} // namespace

int main() {
    try {
        source_contract();
        check(fake_obs::live_settings() == 0 && fake_obs::source(0).releases == 1,
              "All test settings and parent reference retired");
        fake_obs::reset();
        std::cout << "PASS: registration, live editor access, native toolbar, transport, "
                     "routing and JSON persistence\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
