#include "adapters/persistence/json_codec.hpp"
#include "support/obs/fake_obs.hpp"
#include <chrono>
#include <iostream>
#include <obs-module.h>
#include <stdexcept>
#include <thread>
using namespace std::chrono_literals;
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
        info.video_tick(source, 0.016f);
        std::this_thread::yield();
    }
}
auto ids(const playlist::persistence::Configuration& c) {
    std::vector<playlist::ItemId> result;
    for (const auto& entry : c.playlist->entries())
        result.push_back(std::get<playlist::MediaItem>(entry).id);
    return result;
}
void source_contract() {
    fake_obs::reset();
    check(obs_module_load(), "Module loads");
    const auto& info = fake_obs::registered_source();
    check(std::string(info.id) == "experimental_playlist_source", "Stable source ID");
    check((info.output_flags &
           (OBS_SOURCE_AUDIO | OBS_SOURCE_VIDEO | OBS_SOURCE_CONTROLLABLE_MEDIA)) ==
              (OBS_SOURCE_AUDIO | OBS_SOURCE_VIDEO | OBS_SOURCE_CONTROLLABLE_MEDIA),
          "Parent is audio/video media input");
    auto* settings = obs_data_create();
    info.get_defaults(settings);
    fake_obs::set_files(settings, {"/music/a.mp3", "/music/b.mp3", "/music/a.mp3"});
    auto* parent = obs_source_create_private("parent", "parent", settings);
    auto* source = info.create(settings, parent);
    check(source != nullptr, "Source creates with local settings");
    obs_properties_destroy(info.get_properties(source));
    auto saved = [&] {
        info.save(source, settings);
        return playlist::persistence::json::deserialize(
            obs_data_get_string(settings, "playlist_state"));
    };
    pump(info, source, [&] { return saved().playlist->entries().size() == 3; });
    auto original = saved();
    fake_obs::set_files(settings, {"/music/b.mp3", "/music/a.mp3", "/music/a.mp3"});
    info.update(source, settings);
    pump(info, source, [&] { return ids(saved())[0] == ids(original)[1]; });
    auto reordered = saved();
    check(ids(reordered)[1] == ids(original)[0] && ids(reordered)[2] == ids(original)[2],
          "Reordering retains duplicate occurrence identities");
    info.activate(source);
    info.media_play_pause(source, false);
    pump(info, source, [&] { return fake_obs::source_count() >= 2; });
    auto& decoder = fake_obs::source(1);
    check(decoder.mixers == 0 && decoder.active_refs == 1,
          "Private decoder is active but not independently mixed");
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
    check(info.get_width(source) == 640 && info.get_height(source) == 360,
          "Parent dimensions delegate");
    info.video_render(source, nullptr);
    check(decoder.renders == 1, "Parent renders private decoder");
    pump(info, source, [&] { return info.media_get_state(source) == OBS_MEDIA_STATE_PLAYING; });
    info.media_set_time(source, 3000);
    pump(info, source, [&] { return !decoder.seeks.empty(); });
    check(decoder.seeks.back() == 3000, "Native seek reaches decoder");
    info.media_stop(source);
    pump(info, source, [&] { return decoder.releases == 1; });
    check(decoder.active_refs == 0 && decoder.disconnected_before_release,
          "Stop retires decoder and active lease");
    info.save(source, settings);
    info.destroy(source);
    check(fake_obs::callback_count() == 0, "Destroy removes global tick");
    source = info.create(settings, parent);
    check(source != nullptr, "Saved source restores");
    check(ids(saved()) == ids(reordered), "Restore preserves saved identity and order");
    info.destroy(source);
    obs_source_release(parent);
    obs_data_release(settings);
    check(fake_obs::callback_count() == 0 && fake_obs::live_settings() == 0,
          "All test resources retired");
}
} // namespace
int main() {
    try {
        source_contract();
        std::cout << "PASS: registration, native settings, transport, routing and persistence\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
