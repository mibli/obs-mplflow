// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/obs/editor_registry.hpp"
#include "adapters/obs/scripting.hpp"
#include "adapters/obs/source_settings.hpp"
#include "adapters/persistence/json_codec.hpp"
#include "support/obs/fake_obs.hpp"
#include "support/test_paths.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <obs-module.h>
#include <stdexcept>
#include <string_view>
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

struct SignalRecord {
    void* source;
    std::string token;
    std::string reason;
    std::string completed;
    std::string unverified;
    bool active;
    bool streaming;
    bool current;
};

void record_completion(void* data, calldata_t* params) {
    static_cast<std::vector<SignalRecord>*>(data)->push_back(
        {calldata_ptr(params, "source"), calldata_string(params, "final_token"),
         calldata_string(params, "reason"), calldata_string(params, "completed_items"),
         calldata_string(params, "unverified_completed_items"),
         calldata_bool(params, "source_active"), calldata_bool(params, "streaming_established"),
         calldata_bool(params, "current")});
}

// Contract: the real source callback emits a public completion signal only for
// accepted terminal sessions. The event survives a restart before the tick,
// but a superseded completion cannot start a native end notification or action.
// This case runs in both strict and acceptance builds of the same source code.
void completion_signal_contract() {
    fake_obs::reset();
    check(obs_module_load(), "Module registers the public completion signal");
    const auto& info = fake_obs::registered_source();
    const std::unique_ptr<obs_data_t, decltype(&obs_data_release)> settings{obs_data_create(),
                                                                            obs_data_release};
    const std::unique_ptr<obs_source_t, decltype(&obs_source_release)> parent{
        obs_source_create_private("parent", "parent", settings.get()), obs_source_release};
    const std::unique_ptr<void, decltype(info.destroy)> source{
        info.create(settings.get(), parent.get()), info.destroy};
    check(bool(source), "Source creates");
    const auto registry = *static_cast<std::shared_ptr<obs::EditorRegistry>*>(info.type_data);
    const auto access = registry->find(parent.get());
    std::vector<SignalRecord> records;
    check(std::string_view(obs::completion_signal) == "mplflow_session_completed",
          "Public completion signal is namespaced to MPLFlow");
    signal_handler_connect(obs_get_signal_handler(), obs::completion_signal, record_completion,
                           &records);
    registry->set_automation_ready(true);
    registry->set_streaming(true);
    check(access->post(EditCommand{
              InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/one.mp3")}}}),
          "Insert track");
    check(access->post(SetPlaybackPolicy{{false, false, 1}}), "Set limit");
    check(registry->set_completion_action(access, {"target", true}), "Configure action");
    info.activate(source.get());
    pump(info, source.get(), [&] { return fake_obs::source_count() == 2; });
    auto ready = [&](size_t index) {
        fake_obs::source(index).state = OBS_MEDIA_STATE_PLAYING;
        fake_obs::source(index).duration = 10000;
        fake_obs::audio(index);
        pump(info, source.get(),
             [&] { return access->snapshot()->state.player.state == PlayerState::playing; });
    };
    ready(1);
    [[maybe_unused]] const auto token = *access->snapshot()->state.token;
    fake_obs::source(1).state = OBS_MEDIA_STATE_ENDED;
    fake_obs::ended(1);
    pump(info, source.get(), [&] {
        const auto session = access->snapshot()->state.session;
        return session == SessionState::completed || session == SessionState::failed;
    });
    info.video_tick(source.get(), 0.016f);
#ifdef PLAYLIST_OBS_ACCEPT_UNVERIFIED_ENDS
    check(records.size() == 1 && records[0].source == parent.get() &&
              records[0].token == std::to_string(token) && records[0].reason == "item_limit" &&
              records[0].completed == "1" && records[0].unverified == "1" && records[0].active &&
              records[0].streaming && records[0].current,
          "Public event preserves token, reason, counts and environmental facts");
    check(fake_obs::source(0).media_ended_signals == 1, "One native session end");
    const auto actions = registry->take_completion_actions();
    check(actions.size() == 1 && actions.front().event.final_token == token &&
              obs::should_switch_scene(actions.front().action, actions.front().event,
                                       access->snapshot()->state, "origin"),
          "Action consumes the same accepted completion, not the native signal");
    info.video_tick(source.get(), 0.016f);
    check(records.size() == 1 && registry->take_completion_actions().empty(),
          "No duplicate delivery");

    // Produce a second completion, then acknowledge Stop before the parent tick.
    info.media_restart(source.get());
    pump(info, source.get(), [&] { return fake_obs::source_count() == 3; });
    ready(2);
    fake_obs::source(2).state = OBS_MEDIA_STATE_ENDED;
    fake_obs::ended(2);
    fake_obs::tick();
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (access->snapshot()->state.session != SessionState::completed) {
        check(std::chrono::steady_clock::now() < deadline, "Completion before parent tick");
        std::this_thread::yield();
    }
    info.media_stop(source.get());
    while (access->snapshot()->state.session != SessionState::stopped) {
        check(std::chrono::steady_clock::now() < deadline, "Stop before parent tick");
        std::this_thread::yield();
    }
    info.video_tick(source.get(), 0.016f);
    check(records.size() == 2 && !records.back().current &&
              fake_obs::source(0).media_ended_signals == 1 &&
              registry->take_completion_actions().empty(),
          "Historical fact delivered; stale automation and native end suppressed");
#else
    check(access->snapshot()->state.session == SessionState::failed && records.empty() &&
              fake_obs::source(0).media_ended_signals == 0 &&
              registry->take_completion_actions().empty(),
          "Strict policy never announces rejected ambiguous end");
#endif
    signal_handler_disconnect(obs_get_signal_handler(), obs::completion_signal, record_completion,
                              &records);
}

// Contract: host-only settings are opt-in, tied to UUIDs, and invalidated by an
// authoritative scene-list reconciliation even without any notification.
// Collection transitions never treat temporary absence as deletion. Rule edits
// and deletion cancel pending actions; same-target requests and stale completions
// cannot trigger a switch. No scene name is used as identity.
void scene_action_contract() {
    fake_obs::reset();
    check(obs_module_load(), "Module loads for scene-rule tests");
    const auto& info = fake_obs::registered_source();
    const std::unique_ptr<obs_data_t, decltype(&obs_data_release)> settings{obs_data_create(),
                                                                            obs_data_release};
    const std::unique_ptr<obs_source_t, decltype(&obs_source_release)> parent{
        obs_source_create_private("parent", "parent", settings.get()), obs_source_release};
    const std::unique_ptr<void, decltype(info.destroy)> source{
        info.create(settings.get(), parent.get()), info.destroy};
    check(bool(source), "Source creates");
    const auto registry = *static_cast<std::shared_ptr<obs::EditorRegistry>*>(info.type_data);
    const auto access = registry->find(parent.get());
    check(registry->completion_action(parent.get()) == obs::CompletionAction{},
          "New source defaults disabled");
    const obs::CompletionAction rule{"uuid-target", false};
    check(registry->set_completion_action(access, rule), "Rule edit accepted");
    check(registry->take_save_request() && !registry->take_save_request(),
          "Rule edits coalesce one save");
    info.save(source.get(), settings.get());
    check(obs::read_completion_action(settings.get()) == rule,
          "Rule persists separately from playlist JSON");

    registry->reconcile_scenes({});
    check(registry->completion_action(parent.get()) == rule && !registry->take_save_request(),
          "No destructive reconciliation during collection loading");
    registry->set_automation_ready(true);
    registry->reconcile_scenes({"uuid-origin", "uuid-target"});
    check(registry->completion_action(parent.get()) == rule && !registry->take_save_request(),
          "Scene rename leaves the UUID-based rule unchanged");
    const SessionCompleted event{1, CompletionReason::item_limit, 1, 0, true, true};
    registry->publish_completion(parent.get(), event);
    registry->reconcile_scenes({"uuid-origin", "new-uuid-for-same-name"});
    check(registry->completion_action(parent.get()) == obs::CompletionAction{} &&
              registry->take_completion_actions().empty() && registry->take_save_request(),
          "Missing target clears rule, pending action and requests save even without a signal");
    info.save(source.get(), settings.get());
    check(obs::read_completion_action(settings.get()) == obs::CompletionAction{},
          "Cleared rule persists");
    registry->reconcile_scenes({"uuid-origin", "uuid-target"});
    check(!registry->completion_action(parent.get()).enabled(),
          "Reappearing identity does not re-enable rule");
    check(registry->set_completion_action(access, rule), "New explicit selection accepted");
    registry->publish_completion(parent.get(), event);
    check(registry->take_completion_actions().empty(), "Observed token never replays on rule edit");
    auto next = event;
    ++next.final_token;
    registry->publish_completion(parent.get(), next);
    registry->discard_completion_actions();
    check(registry->take_completion_actions().empty(),
          "Program scene change cancels pending action");
    ++next.final_token;
    registry->publish_completion(parent.get(), next);
    registry->set_automation_ready(false);
    check(registry->take_completion_actions().empty(), "Collection change cancels pending action");
    registry->reconcile_scenes({});
    check(registry->completion_action(parent.get()) == rule,
          "Collection absence preserves rule while suspended");
    registry->set_automation_ready(true);
    registry->reconcile_scenes({"uuid-target"});
    check(registry->completion_action(parent.get()) == rule,
          "Only destination membership matters; unrelated scene removal preserves rule");

    auto state = access->snapshot()->state;
    state.session = SessionState::completed;
    state.source_active = true;
    state.last_completion = event;
    check(obs::should_switch_scene(rule, event, state, "uuid-origin"),
          "Current verified completion can switch");
    check(obs::should_switch_scene(rule, event, state, "other"),
          "Any current program scene other than destination is eligible");
    check(!obs::should_switch_scene({}, event, state, "uuid-origin") &&
              !obs::should_switch_scene(rule, event, state, "uuid-target") &&
              !obs::should_switch_scene(rule, event, state, ""),
          "Disabled, missing program scene or already-current destination never switches");
    auto ambiguous = event;
    ambiguous.unverified_completed_items = 1;
    state.last_completion = ambiguous;
    check(!obs::should_switch_scene(rule, ambiguous, state, "uuid-origin") &&
              obs::should_switch_scene({"uuid-target", true}, ambiguous, state, "uuid-origin"),
          "Accepted unverified ends require separate automation permission");
    state.source_active = false;
    check(!obs::should_switch_scene(rule, event, state, "uuid-origin"),
          "Inactive source cannot switch");
    state.source_active = true;
    state.last_completion = event;
    state.session = SessionState::active;
    check(!obs::should_switch_scene(rule, event, state, "uuid-origin"),
          "Restarted source rejects stale event");
}

// Contract: remote items use the same persistent source configuration and
// native transport as local media. The saved URL is reopened on a fresh source;
// a finite reported duration must not grant remote seek or count manual stop.
void remote_source_contract() {
    fake_obs::reset();
    check(obs_module_load(), "Module loads for URL source test");
    const auto& info = fake_obs::registered_source();
    using DataRef = std::unique_ptr<obs_data_t, decltype(&obs_data_release)>;
    using ParentRef = std::unique_ptr<obs_source_t, decltype(&obs_source_release)>;
    using SourceRef = std::unique_ptr<void, decltype(info.destroy)>;
    const DataRef settings{obs_data_create(), obs_data_release};
    ParentRef parent{obs_source_create_private("parent", "parent", settings.get()),
                     obs_source_release};
    SourceRef source{info.create(settings.get(), parent.get()), info.destroy};
    check(bool(source), "Empty source creates");
    const auto registry = *static_cast<std::shared_ptr<obs::EditorRegistry>*>(info.type_data);
    const auto access = registry->find(parent.get());

    // Edit off-scene and save the exact locator and newly allocated identity.
    const std::string url = "https://example.invalid/audio?channel=one&quality=high";
    check(access->post(EditCommand{InsertMedia{std::nullopt, RemoteMedia{url}}}),
          "Editor adds URL through the existing command port");
    pump(info, source.get(), [&] { return access->snapshot()->state.playlist->size() == 1; });
    const auto id = access->snapshot()->state.playlist->at(0)->id;
    info.save(source.get(), settings.get());
    source.reset();
    check(!access->connected() && fake_obs::source_count() == 1,
          "Off-scene URL edits perform no decoder open and detach on destruction");

    // Restore the same configuration, then start with native controls.
    parent.reset(obs_source_create_private("parent", "restored", settings.get()));
    source.reset(info.create(settings.get(), parent.get()));
    check(bool(source), "URL source restores");
    const auto restored = registry->find(parent.get());
    const auto restored_state = restored->snapshot();
    const auto* media = restored_state->state.playlist->at(0);
    check(media && media->id == id && std::get<RemoteMedia>(media->location).url == url,
          "OBS settings preserve URL identity and full query");
    info.media_restart(source.get());
    pump(info, source.get(), [&] { return fake_obs::source_count() == 3; });
    auto& decoder = fake_obs::source(2);
    check(std::get<std::string>(decoder.settings.at("input")) == url &&
              !std::get<bool>(decoder.settings.at("is_local_file")),
          "Restored URL reaches private network decoder");
    decoder.state = OBS_MEDIA_STATE_PLAYING;
    decoder.position = 1000;
    fake_obs::audio(2);
    pump(info, source.get(),
         [&] { return restored->snapshot()->state.player.state == PlayerState::playing; });
    calldata_t unknown{};
    check(proc_handler_call(obs_source_get_proc_handler(parent.get()), obs::snapshot_procedure,
                            &unknown) &&
              calldata_bool(&unknown, "valid") && calldata_int(&unknown, "duration_ms") == -1 &&
              calldata_int(&unknown, "track_remaining_ms") == -1 &&
              std::string_view(calldata_string(&unknown, "session_remaining_kind")) == "unknown",
          "Live remote stream retains unknown duration and remaining time in public snapshot");
    decoder.duration = 30000;
    pump(info, source.get(), [&] { return info.media_get_duration(source.get()) == 30000; });
    check(info.media_get_duration(source.get()) == 30000 &&
              !restored->snapshot()->state.player.seekable,
          "Observed finite URL duration does not grant seeking");
    check(fake_obs::wait_for_audio(1, 1), "Remote decoder forwards parent audio");
    info.media_set_time(source.get(), 15000);
    const auto fence = restored->post_fence();
    check(fence.has_value(), "Native seek fence accepted");
    pump(info, source.get(), [&] { return restored->snapshot()->state.completed_fence >= *fence; });
    fake_obs::tick();
    check(decoder.seeks.empty(), "Remote seek remains ignored while the decoder is live");
    info.media_stop(source.get());
    pump(info, source.get(), [&] {
        return restored->snapshot()->state.session == SessionState::stopped &&
               decoder.releases == 1;
    });
    fake_obs::ended(2);
    info.video_tick(source.get(), 0.016f);
    check(decoder.seeks.empty() && restored->snapshot()->state.completed_items == 0 &&
              fake_obs::source(1).media_ended_signals == 0,
          "Native seek is ignored and explicit stop does not complete the session");
    source.reset();
    check(!restored->connected() && fake_obs::callback_count() == 0,
          "Remote source teardown detaches editor and removes tick");
}

// Contract: scripting is a read-only projection of one immutable runtime
// publication, scoped to the parent source. The coalesced signal describes that
// very publication, not an independent decoder query or an ordered event log.
// First test two independent sources and empty-state sentinels, then exercise
// real host callbacks, metadata edits, display-clock sampling and token retirement.
void scripting_contract() {
    fake_obs::reset();
    check(obs_module_load(), "Module registers scripting interface");
    const auto& info = fake_obs::registered_source();
    using DataRef = std::unique_ptr<obs_data_t, decltype(&obs_data_release)>;
    using ParentRef = std::unique_ptr<obs_source_t, decltype(&obs_source_release)>;
    using SourceRef = std::unique_ptr<void, decltype(info.destroy)>;
    const DataRef settings{obs_data_create(), obs_data_release};
    const ParentRef parent{obs_source_create_private("parent", "one", settings.get()),
                           obs_source_release};
    const ParentRef other{obs_source_create_private("parent", "two", settings.get()),
                          obs_source_release};
    SourceRef source{info.create(settings.get(), parent.get()), info.destroy};
    const SourceRef independent{info.create(settings.get(), other.get()), info.destroy};
    check(bool(source) && bool(independent), "Two independent runtimes");
    const auto registry = *static_cast<std::shared_ptr<obs::EditorRegistry>*>(info.type_data);
    const auto access = registry->find(parent.get());

    const auto read = [](obs_source_t* source) {
        calldata_t data{};
        check(proc_handler_call(obs_source_get_proc_handler(source), obs::snapshot_procedure,
                                &data) &&
                  calldata_bool(&data, "valid"),
              "Source-scoped procedure returns a valid publication");
        check(calldata_int(&data, "api_version") == 1, "Public schema version");
        return data;
    };
    const auto text = [](const calldata_t& data, const char* field) {
        return std::string(calldata_string(&data, field));
    };
    const auto number = [](const calldata_t& data, const char* field) {
        return calldata_int(&data, field);
    };
    const auto idle = read(parent.get());
    check(text(idle, "session_state") == "idle" && text(idle, "token").empty() &&
              text(idle, "item_id").empty() &&
              text(idle, "session_remaining_kind") == "unavailable" &&
              number(idle, "elapsed_ms") == -1 && number(idle, "session_remaining_ms") == -1,
          "Empty snapshot distinguishes unavailable values from zero");
    calldata_t unavailable{};
    check(!proc_handler_call(obs_source_get_proc_handler(other.get()), "not_a_procedure",
                             &unavailable),
          "Unknown procedure is not a successful query");

    // Subscribe to the actual global callback. The API double copies calldata
    // here just as a script must copy scalar values before returning.
    std::vector<calldata_t> notices;
    const auto callback = +[](void* data, calldata_t* params) {
        static_cast<std::vector<calldata_t>*>(data)->push_back(*params);
    };
    signal_handler_connect(obs_get_signal_handler(), obs::snapshot_signal, callback, &notices);
    info.video_tick(source.get(), 0.016f);
    check(notices.size() == 1 && calldata_ptr(&notices.back(), "source") == parent.get() &&
              calldata_bool(&notices.back(), "playback_changed") &&
              calldata_bool(&notices.back(), "track_changed") &&
              calldata_bool(&notices.back(), "metadata_changed") &&
              calldata_bool(&notices.back(), "timing_changed"),
          "First observed sample initializes all change categories");
    info.video_tick(source.get(), 0.016f);
    check(notices.size() == 1, "Repeated tick does not repeat notification");

    // Configure two known durations and launch the first attempt through OBS.
    check(access->post(EditCommand{
              InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/one.mp3")}}}) &&
              access->post(EditCommand{
                  InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/two.mp3")}}}),
          "Insert media");
    pump(info, source.get(), [&] { return access->snapshot()->state.playlist->size() == 2; });
    const auto configured = access->snapshot();
    const auto first = configured->state.playlist->at(0)->id;
    const auto second = configured->state.playlist->at(1)->id;
    const Metadata one{"First", "Artist", "License", "Copyright", 10s};
    const Metadata two{"Second", "", "", "", 20s};
    check(access->post(EditCommand{UpdateMetadata{first, one}}) &&
              access->post(EditCommand{UpdateMetadata{second, two}}),
          "Set known metadata");
    const auto fence = access->post_fence();
    check(bool(fence), "Fence accepted");
    pump(info, source.get(), [&] { return access->snapshot()->state.completed_fence >= *fence; });
    info.media_restart(source.get());
    pump(info, source.get(), [&] { return fake_obs::source_count() == 3; });
    auto& decoder = fake_obs::source(2);
    decoder.state = OBS_MEDIA_STATE_PLAYING;
    decoder.duration = 10000;
    decoder.position = 1200;
    fake_obs::audio(2);
    pump(info, source.get(),
         [&] { return access->snapshot()->state.player.state == PlayerState::playing; });
    info.video_tick(source.get(), 0.016f);
    const auto playing = read(parent.get());
    const auto token = text(playing, "token");
    check(!token.empty() && text(playing, "item_id") == std::to_string(first) &&
              text(playing, "player_state") == "playing" && text(playing, "title") == "First" &&
              text(playing, "artist") == "Artist" && text(playing, "license") == "License" &&
              number(playing, "metadata_duration_ms") == 10000 &&
              number(playing, "elapsed_ms") == 1200 && number(playing, "duration_ms") == 10000 &&
              text(playing, "track_remaining_kind") == "finite" &&
              number(playing, "track_remaining_ms") == 8800 &&
              number(playing, "session_remaining_ms") == 28800 &&
              number(playing, "display_elapsed_ms") == 1000 &&
              number(playing, "display_track_remaining_ms") == 9000 &&
              number(playing, "display_session_remaining_ms") == 29000 &&
              calldata_bool(&playing, "seekable"),
          "Metadata, exact timeline and synchronized display estimates share one publication");
    check(text(read(other.get()), "token").empty() && text(read(other.get()), "title").empty(),
          "A second source cannot see the playing source's token or tags");
    check(text(notices.back(), "token") == token && text(notices.back(), "title") == "First" &&
              number(notices.back(), "elapsed_ms") == 1200,
          "Notification carries values from its sampled publication");

    // Subsecond position publications are queryable, not notification spam.
    notices.clear();
    decoder.position = 1500;
    pump(info, source.get(), [&] { return access->snapshot()->state.player.position == 1500ms; });
    info.video_tick(source.get(), 0.016f);
    check(number(read(parent.get()), "elapsed_ms") == 1500 && notices.empty(),
          "Subsecond query is fresh without a new display-clock notification");
    decoder.position = 2200;
    pump(info, source.get(), [&] { return access->snapshot()->state.player.position == 2200ms; });
    info.video_tick(source.get(), 0.016f);
    check(notices.size() == 1 && calldata_bool(&notices.back(), "timing_changed") &&
              !calldata_bool(&notices.back(), "track_changed") &&
              !calldata_bool(&notices.back(), "metadata_changed") &&
              !calldata_bool(&notices.back(), "playback_changed") &&
              number(notices.back(), "display_session_remaining_ms") == 28000,
          "One display-clock notification with coherent timing and change flags");

    // Unbounded looping remains distinct from an unknown finite session.
    check(access->post(SetPlaybackPolicy{{false, true, std::nullopt}}), "Enable unlimited loop");
    pump(info, source.get(), [&] { return access->snapshot()->state.policy.loop; });
    const auto unlimited = read(parent.get());
    check(text(unlimited, "session_remaining_kind") == "unbounded" &&
              number(unlimited, "session_remaining_ms") == -1 &&
              number(unlimited, "display_session_remaining_ms") == -1,
          "Loop without limit publishes unbounded rather than unknown or zero");
    check(access->post(SetPlaybackPolicy{{false, false, std::nullopt}}),
          "Restore finite traversal");
    pump(info, source.get(), [&] { return !access->snapshot()->state.policy.loop; });
    info.video_tick(source.get(), 0.016f);

    // A metadata-only edit and native pause keep the same attempt. An obsolete
    // attempt cannot overwrite the next track, and a manual stop is not EOF.
    notices.clear();
    auto updated = one;
    updated.title = "Updated";
    check(access->post(EditCommand{UpdateMetadata{first, updated}}), "Edit live metadata");
    pump(info, source.get(),
         [&] { return access->snapshot()->state.playlist->at(0)->metadata.title == "Updated"; });
    info.video_tick(source.get(), 0.016f);
    check(notices.size() == 1 && calldata_bool(&notices.back(), "metadata_changed") &&
              !calldata_bool(&notices.back(), "track_changed") &&
              text(notices.back(), "token") == token && text(notices.back(), "title") == "Updated",
          "Metadata update has no false track transition");
    notices.clear();
    info.media_play_pause(source.get(), true);
    pump(info, source.get(), [&] { return !decoder.pause_requests.empty(); });
    decoder.state = OBS_MEDIA_STATE_PAUSED;
    pump(info, source.get(),
         [&] { return access->snapshot()->state.player.state == PlayerState::paused; });
    info.video_tick(source.get(), 0.016f);
    check(notices.size() == 1 && calldata_bool(&notices.back(), "playback_changed") &&
              text(notices.back(), "player_state") == "paused" &&
              text(notices.back(), "token") == token,
          "Observed pause notification preserves token");
    info.media_next(source.get());
    pump(info, source.get(), [&] { return fake_obs::source_count() == 4; });
    info.video_tick(source.get(), 0.016f);
    const auto next = read(parent.get());
    check(text(next, "token") != token && text(next, "item_id") == std::to_string(second) &&
              text(next, "title") == "Second" && calldata_bool(&notices.back(), "track_changed"),
          "Native next starts a distinct attempt and publishes the selected track");
    fake_obs::ended(2);
    info.media_stop(source.get());
    pump(info, source.get(),
         [&] { return access->snapshot()->state.session == SessionState::stopped; });
    info.video_tick(source.get(), 0.016f);
    const auto stopped = read(parent.get());
    check(text(stopped, "token").empty() && text(stopped, "session_state") == "stopped" &&
              text(stopped, "completed_items") == "0" &&
              number(stopped, "session_remaining_ms") == -1,
          "Manual stop and stale callback retire token without completing");
    signal_handler_disconnect(obs_get_signal_handler(), obs::snapshot_signal, callback, &notices);
    source.reset();
    check(!access->connected(), "Procedure does not extend source runtime ownership");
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
//      verify stable identities, coalesced saves, streaming facts and action settings.
//   3. Start through the native restart callback, verify decoder ownership,
//      copied audio, delegated video and observed parent media-start signal.
//   4. Activate/deactivate, reconcile an off-scene policy change, reactivate
//      the same attempt, exercise native transport and observe a fresh token
//      on editor selection. Verify manual pause across activation and change
//      Stop-only to Stop-and-reactivate while hidden. Retire the source while
//      its editor access lives.
//   5. Restore the same JSON checkpoint, edit a directory, and verify that the
//      old access remains detached, action settings persist, and every resource retires.
//   6. Reject malformed JSON without silently replacing the checkpoint.
// The libobs double exercises our real callbacks, not OBS's GUI, ABI or decoder.
void source_contract() {
    // 1. Registration, empty configuration and ownership.
    fake_obs::reset();
    check(obs_module_load(), "Module loads");
    const auto& info = fake_obs::registered_source();
    // Contract: public module and source identities belong to MPLFlow, not the prototype.
    check(std::string(obs_module_name()) == "MPLFlow", "Branded module name");
    check(std::string_view(obs_module_description()).find("Media playlists") !=
              std::string_view::npos,
          "Module description identifies its purpose");
    check(std::string(info.id) == "obs_mplflow_source", "MPLFlow source registration ID");
    check(std::string(info.get_name(nullptr)) == "MPLFlow Media Playlist",
          "Branded source display name");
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
    ParentRef parent{obs_source_create_private("parent", "parent", settings.get()),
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
        check(std::string(obs_property_description(property))
                          .find("Tools > MPLFlow: Edit playlist") != std::string::npos &&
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
    for (const auto& path : {test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3"),
                             test::absolute_path("music/a.mp3")}) {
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
          "Save leaves unrelated OBS settings intact");

    const obs::CompletionAction saved_action{"scene-b", true};
    check(registry->set_completion_action(access, saved_action), "Edit host-only action off-scene");
    check(registry->take_save_request() && !registry->take_save_request(),
          "Host action requests save");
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
    parent.reset(obs_source_create_private("parent", "restored", settings.get()));
    source.reset(info.create(settings.get(), parent.get()));
    check(bool(source), "Saved source restores");
    check(ids(saved()) == ids(reordered) && !saved().playback.shuffle &&
              saved().lifecycle == lifecycle,
          "JSON restores identity, order and both lifecycle choices");
    const auto restored = registry->find(parent.get());
    check(registry->completion_action(parent.get()) == saved_action,
          "Host-only rule restores with the same scene UUIDs");
    check(restored != access && restored->connected() && !access->connected(),
          "Recreated source has a new access handle; old handle stays detached");
    pump(info, source.get(), [&] { return restored->snapshot()->state.streaming_established; });

    check(restored->post(EditCommand{
              InsertDirectory{std::nullopt, test::absolute_path("missing-v26-directory"), true}}),
          "Directory edit reaches existing runtime");
    pump(info, source.get(), [&] { return saved().playlist->entries().size() == 4; });
    check(std::get<DirectoryEntry>(saved().playlist->entries().back()).recursive,
          "JSON exports directory configuration");
    source.reset();
    check(!restored->connected() && !registry->find(parent.get()), "Restored source also detaches");

    // 6. Invalid persisted JSON is not interpreted as an empty playlist.
    obs_data_set_string(settings.get(), obs::configuration_key, "{invalid");
    parent.reset(obs_source_create_private("parent", "restored", settings.get()));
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
        completion_signal_contract();
        scene_action_contract();
        remote_source_contract();
        scripting_contract();
        fake_obs::reset();
        std::cout << "PASS: registration, live editor access, native toolbar, transport, "
                     "routing, JSON persistence, remote media, scripting, completion events and "
                     "scene rule "
                     "contracts\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
