// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/obs/obs_player.hpp"
#include "application/playback/playback_controller.hpp"
#include "support/obs/fake_obs.hpp"
#include "support/test_paths.hpp"

#include <algorithm>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace playlist;
using namespace playlist::playback;
using namespace std::chrono_literals;
using obs::ObsPlayer;

namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

struct Fixture {
    ObsPlayer::Clock::time_point now{};
    std::vector<PlayerEvent> events;
    ObsPlayer player{5s, [this] { return now; }};

    Fixture() {
        player.set_event_sink([this](PlayerEvent event) { events.push_back(std::move(event)); });
    }

    void load(PlaybackToken token, PlayerOptions options = {}) {
        player.load({token, LocalFile{test::absolute_path("music/track.flac")}, options});
        fake_obs::tick();
    }

    void ready(std::size_t index, Milliseconds duration = 8s, Milliseconds position = 1s) {
        auto& source = fake_obs::source(index);
        source.state = OBS_MEDIA_STATE_PLAYING;
        source.duration = duration.count();
        source.position = position.count();
        fake_obs::audio(index);
        fake_obs::tick();
    }

    void unverified(PlaybackToken token, std::optional<Milliseconds> position,
                    std::optional<Milliseconds> duration) const {
        const auto status = player.status();
        check(status.state == PlayerState::ended_unverified && !status.seekable &&
                  status.position == position && status.duration == duration,
              "Unverified end retains observed timeline and disables seek");
        const auto* changed = std::get_if<StateChanged>(&events.back().data);
        check(events.back().token == token && changed &&
                  changed->status.state == PlayerState::ended_unverified &&
                  changed->status.position == position && changed->status.duration == duration &&
                  !changed->status.seekable,
              "Unverified terminal event preserves attempt identity and evidence");
    }

    void failed(PlaybackToken token) const {
        check(player.status().state == PlayerState::failed, "Backend status records failure");
        check(events.back().token == token &&
                  std::holds_alternative<PlaybackFailed>(events.back().data),
              "Terminal diagnostic carries exact attempt token");
    }
};

void load_and_transport() {
    // Contract: resource setup is deferred to the video tick. Readiness is
    // observed output, not the Media Source's optimistic PLAYING state.
    Fixture f;
    f.player.load({11, LocalFile{test::absolute_path("music/track.flac")}, {true, true, 150}});
    check(f.player.status().state == PlayerState::loading && fake_obs::source_count() == 0,
          "Load is queued and loading is published without OBS access");
    f.player.pause();
    fake_obs::tick();
    auto& source = fake_obs::source(0);
    check(std::get<std::string>(source.initial.at("local_file")).empty() &&
              source.subscribed_before_update,
          "Subscribe to private source before supplying a resource");
    const auto expected_path = test::absolute_path("music/track.flac").u8string();
    check(std::get<std::string>(source.settings.at("local_file")) ==
                  std::string(expected_path.begin(), expected_path.end()) &&
              std::get<std::string>(source.settings.at("ffmpeg_options")) ==
                  "protocol_whitelist=file" &&
              std::get<bool>(source.settings.at("hw_decode")) &&
              std::get<bool>(source.settings.at("close_when_inactive")) &&
              std::get<long long>(source.settings.at("speed_percent")) == 150 &&
              !std::get<bool>(source.settings.at("looping")) &&
              !std::get<bool>(source.settings.at("restart_on_activate")),
          "Snapshot decoder options and disable child-level looping/restart");
    check(fake_obs::live_settings() == 0, "Release both settings references after use");
    source.state = OBS_MEDIA_STATE_PLAYING;
    source.duration = 8000;
    fake_obs::tick();
    check(f.player.status().state == PlayerState::loading && source.pause_requests.empty(),
          "PLAYING alone is not evidence of decoder readiness");
    fake_obs::audio(0, 0);
    fake_obs::tick();
    check(f.player.status().state == PlayerState::loading, "Empty audio callback is not readiness");
    f.ready(0);
    check(f.player.status().state == PlayerState::playing && f.player.status().duration == 8s &&
              f.player.status().position == 1s && source.pause_requests == std::vector<bool>{true},
          "Read actual media timeline and carry pause intent across opening");
    source.state = OBS_MEDIA_STATE_PAUSED;
    fake_obs::tick();
    check(f.player.status().state == PlayerState::paused, "Pause state observed, not predicted");
    f.player.seek(20s);
    fake_obs::tick();
    check(source.seeks == std::vector<int64_t>{8000} && f.player.status().position == 1s,
          "Seek is clamped but requested position is not published as actual");
    source.position = 7500;
    fake_obs::tick();
    check(f.player.status().position == 7500ms && f.events.back().token == 11,
          "Publish observed seek result under the same token");
    f.player.resume();
    fake_obs::tick();
    check(source.pause_requests == std::vector<bool>({true, false}) &&
              f.player.status().state == PlayerState::paused,
          "Resume is queued; remain paused until observed playback");
    source.state = OBS_MEDIA_STATE_PLAYING;
    source.position = 8000;
    fake_obs::tick();
    check(f.player.status().state == PlayerState::playing,
          "Reaching duration does not manufacture EOF");
    const auto count = f.events.size();
    fake_obs::tick();
    check(f.events.size() == count, "Identical snapshots are not republished every video tick");
}

void retirement_and_replacement() {
    // Contract: stop and replacement retire callbacks and own references once.
    // A replay of the same locator is an independent decoder attempt.
    Fixture f;
    f.load(1);
    f.ready(0);
    f.player.seek(3s);
    f.player.load({2, LocalFile{test::absolute_path("music/track.flac")}, {}});
    fake_obs::ended(0);
    fake_obs::tick();
    const auto& old = fake_obs::source(0);
    check(old.releases == 1 && old.stop_requests == 1 && old.disconnected_before_release &&
              old.seeks.empty() && fake_obs::source_count() == 2,
          "Retire old source, discard its queued seek, and create new source for replay");
    fake_obs::ended(0);
    fake_obs::audio(0);
    fake_obs::tick();
    check(f.player.status().state == PlayerState::loading,
          "Late callbacks from released child cannot affect replacement");
    f.ready(1);
    fake_obs::ended(1);
    f.player.stop();
    check(f.events.back().token == 2 &&
              std::get<StateChanged>(f.events.back().data).status.state == PlayerState::stopped,
          "Manual stop retires token before queued terminal observation");
    const auto count = f.events.size();
    fake_obs::tick();
    fake_obs::ended(1);
    fake_obs::tick();
    check(f.events.size() == count && fake_obs::source(1).releases == 1,
          "No terminal notification after manual retirement");
    f.player.load({3, LocalFile{test::absolute_path("music/track.flac")}, {}});
    f.player.stop();
    fake_obs::tick();
    check(fake_obs::source_count() == 2, "Stop cancels a load not yet processed by OBS");
}

void stale_sample() {
    // Contract: the owner can issue a replacement during a backend sample;
    // the old result cannot be relabelled with the new token or overwrite status.
    Fixture f;
    f.load(1);
    f.ready(0);
    fake_obs::source(0).position = 2000;
    fake_obs::before_duration(
        [&] { f.player.load({2, LocalFile{test::absolute_path("music/track.flac")}, {}}); });
    fake_obs::tick();
    check(f.player.status().state == PlayerState::loading && f.events.back().token == 2,
          "In-flight status does not overwrite the replacement load");
    fake_obs::tick();
    f.ready(1);
    check(f.events.back().token == 2 && f.player.status().position == 1s,
          "Replacement samples carry their own token");
}

void unverified_terminal_preserves_timeline() {
    // Contract: reported duration is not a completion threshold. The backend
    // must preserve uncertainty and not sample the source after it rewinds.
    Fixture f;
    f.load(1);
    f.ready(0, 8s, 2s);
    fake_obs::source(0).position = 0;
    fake_obs::source(0).duration = 0;
    fake_obs::ended(0);
    fake_obs::tick();
    f.unverified(1, 2s, 8s);
    check(fake_obs::source(0).releases == 1, "Terminal attempt is retired immediately");
    const auto count = f.events.size();
    fake_obs::ended(0);
    fake_obs::tick();
    check(f.events.size() == count, "Terminal observation is delivered at most once");

    f.load(2);
    f.ready(1, 8s, 8s);
    fake_obs::source(1).position = 11'000;
    fake_obs::tick();
    check(f.player.status().state == PlayerState::playing && f.player.status().position == 11s,
          "An underestimated duration does not end playback");
    fake_obs::source(1).state = OBS_MEDIA_STATE_ENDED;
    fake_obs::tick();
    f.unverified(2, 11s, 8s);
}

void short_audio_and_video_ends() {
    // Contract: a short audio file may start and finish between video ticks.
    // Only actual audio observations or earlier active video evidence qualify.
    Fixture f;
    f.load(1);
    fake_obs::source(0).state = OBS_MEDIA_STATE_ENDED;
    fake_obs::audio(0);
    fake_obs::ended(0);
    fake_obs::tick();
    f.unverified(1, {}, {});

    f.load(2);
    fake_obs::source(1).state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::source(1).width = 1920;
    fake_obs::source(1).position = -1;
    fake_obs::tick();
    check(f.player.status().state == PlayerState::playing, "Video readiness observed");
    fake_obs::source(1).width = 0;
    fake_obs::source(1).state = OBS_MEDIA_STATE_ENDED;
    fake_obs::tick();
    f.unverified(2, {}, {});
}

void terminal_before_output_and_explicit_failures() {
    // Contract: no output means failure, even with an optimistic PLAYING state,
    // a final-looking timeline, or video dimensions only observed after end.
    Fixture f;
    f.load(1);
    fake_obs::source(0).state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::source(0).duration = 8000;
    fake_obs::source(0).position = 8000;
    fake_obs::audio(0, 0);
    fake_obs::ended(0);
    fake_obs::tick();
    f.failed(1);
    f.load(2);
    fake_obs::source(1).state = OBS_MEDIA_STATE_ENDED;
    fake_obs::source(1).width = 1920;
    fake_obs::tick();
    f.failed(2);
    // Explicit error/stop wins over ambiguous end even after observed output.
    f.load(3);
    f.ready(2);
    fake_obs::source(2).state = OBS_MEDIA_STATE_ERROR;
    fake_obs::ended(2);
    fake_obs::tick();
    f.failed(3);
    f.load(4);
    f.ready(3);
    fake_obs::source(3).state = OBS_MEDIA_STATE_STOPPED;
    fake_obs::ended(3);
    fake_obs::tick();
    f.failed(4);
}

void bounded_opening_timeout() {
    // Contract: An optimistic PLAYING state without output is not readiness;
    // the injected clock produces one bounded attempt-scoped opening failure.
    Fixture f;
    f.load(1);
    fake_obs::source(0).state = OBS_MEDIA_STATE_PLAYING;
    f.now += 4999ms;
    fake_obs::tick();
    check(f.player.status().state == PlayerState::loading, "Opening deadline not reached");
    f.now += 1ms;
    fake_obs::tick();
    f.failed(1);
    check(std::get<PlaybackFailed>(f.events.back().data).message.find("timed out") !=
              std::string::npos,
          "Silent decoder produces a bounded opening failure while ticks run");
}

void stale_terminal_publication() {
    // Contract: a replacement that arrives during terminal source release wins;
    // old evidence cannot overwrite the new load or be relabelled with its token.
    Fixture f;
    f.load(1);
    f.ready(0);
    fake_obs::ended(0);
    fake_obs::before_release(
        [&] { f.player.load({2, LocalFile{test::absolute_path("music/track.flac")}, {}}); });
    fake_obs::tick();
    check(f.player.status().state == PlayerState::loading && f.events.back().token == 2,
          "Replacement loading status survives terminal cleanup");
    check(std::none_of(f.events.begin(), f.events.end(),
                       [](const PlayerEvent& event) {
                           const auto* changed = std::get_if<StateChanged>(&event.data);
                           return changed && changed->status.state == PlayerState::ended_unverified;
                       }),
          "No obsolete unverified end was published");
    fake_obs::tick();
    f.ready(1);
    fake_obs::ended(1);
    fake_obs::before_release([&] { f.player.stop(); });
    fake_obs::tick();
    check(f.player.status().state == PlayerState::stopped &&
              std::get<StateChanged>(f.events.back().data).status.state == PlayerState::stopped,
          "Stop during terminal cleanup wins over old observation");
}

void unsupported_and_invalid_loads() {
    // Contract: unsupported media/options and a nonnull invalid OBS source
    // produce an attempt-scoped diagnostic rather than silent fallback.
    Fixture f;
    f.player.load({1, RemoteMedia{"file:///music/track.flac"}, {}});
    fake_obs::tick();
    f.failed(1);
    f.load(2, {false, false, 201});
    f.failed(2);
    f.load(3, {false, false, 400});
    f.failed(3);
    check(std::get<PlaybackFailed>(f.events.back().data).message.find("1 to 200") !=
              std::string::npos,
          "Unsupported 400 percent is an explicit backend diagnostic");
    f.player.load({4, LocalFile{"relative.mp3"}, {}});
    fake_obs::tick();
    f.failed(4);
    fake_obs::set_module_available(false);
    f.load(5);
    f.failed(5);
    check(fake_obs::source_count() == 0, "Reject invalid requests before source allocation");
    fake_obs::set_module_available(true);
    fake_obs::set_invalid_creation(true);
    f.load(6);
    f.failed(6);
    check(fake_obs::source(0).releases == 1 && fake_obs::live_settings() == 0,
          "Invalid nonnull source and its settings are released");
}

void remote_load_and_transport() {
    // Contract: a URL uses the native nonlocal decoder path, with the same
    // token and deferred readiness rules as local playback. Remote duration
    // does not imply seekability, and transport requests remain asynchronous.
    Fixture f;
    const std::string url = "https://example.invalid/live?channel=one&format=mp3";
    f.player.load({10, RemoteMedia{url}, {true, true, 100}});
    check(fake_obs::source_count() == 0 && f.player.status().state == PlayerState::loading,
          "URL load is queued, not opened by the controller thread");
    f.player.pause();
    fake_obs::tick();
    auto& child = fake_obs::source(0);
    check(std::get<std::string>(child.initial.at("input")).empty() &&
              child.subscribed_before_update &&
              std::get<std::string>(child.settings.at("input")) == url &&
              !child.settings.contains("local_file") &&
              !std::get<bool>(child.settings.at("is_local_file")) &&
              !std::get<bool>(child.settings.at("seekable")) &&
              !std::get<bool>(child.settings.at("looping")) &&
              !std::get<bool>(child.settings.at("restart_on_activate")) &&
              std::get<bool>(child.settings.at("hw_decode")) &&
              std::get<bool>(child.settings.at("close_when_inactive")) &&
              std::get<long long>(child.settings.at("speed_percent")) == 100,
          "Preserve the URL and options, using OBS's interruptible network mode");
    check(std::get<std::string>(child.settings.at("ffmpeg_options")) ==
                  "protocol_whitelist=http,https,tcp,tls,httpproxy,crypto "
                  "rw_timeout=10000000 tls_verify=1" &&
              std::get<long long>(child.settings.at("reconnect_delay_sec")) == 60 &&
              !std::get<bool>(child.settings.at("log_changes")),
          "Request restricted protocols, I/O timeout and delayed native reconnect");
    child.state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::tick();
    check(f.player.status().state == PlayerState::loading && child.pause_requests.empty(),
          "Optimistic network PLAYING is not readiness");
    f.ready(0, 0ms, 1s);
    check(f.player.status().state == PlayerState::playing && !f.player.status().duration &&
              f.player.status().position == 1s && !f.player.status().seekable &&
              child.pause_requests == std::vector<bool>{true},
          "Live stream can play without a duration; pending pause is delivered");
    child.state = OBS_MEDIA_STATE_PAUSED;
    fake_obs::tick();
    f.player.resume();
    fake_obs::tick();
    check(f.player.status().state == PlayerState::paused &&
              child.pause_requests == std::vector<bool>({true, false}),
          "Resume is an operation on the current decoder");
    child.state = OBS_MEDIA_STATE_PLAYING;
    child.duration = 20000;
    fake_obs::tick();
    f.player.seek(12s);
    fake_obs::tick();
    check(f.player.status().duration == 20s && !f.player.status().seekable && child.seeks.empty(),
          "Even a finite HTTP resource is not advertised as seekable");

    f.player.stop();
    fake_obs::ended(0);
    fake_obs::tick();
    check(f.player.status().state == PlayerState::stopped && child.stop_requests == 1 &&
              child.releases == 1 && child.disconnected_before_release &&
              f.events.back().token == 10,
          "Manual stop retires the remote attempt without an end event");
    const auto count = f.events.size();
    fake_obs::ended(0);
    fake_obs::tick();
    check(f.events.size() == count, "Retired stream cannot publish a later reconnect/end");
}

void remote_terminal_and_replacement() {
    // Contract: an unsuccessful network open fails, while an end after output
    // is unverified even for a durationless stream. A reconnect state cannot
    // erase latched termination, and stale callbacks cannot affect replacements.
    Fixture f;
    const auto load = [&](PlaybackToken token) {
        f.player.load({token, RemoteMedia{"http://example.invalid/live"}, {}});
        fake_obs::tick();
    };
    load(1);
    fake_obs::ended(0);
    fake_obs::tick();
    f.failed(1);
    load(2);
    f.now += 5s;
    fake_obs::tick();
    f.failed(2);
    check(fake_obs::source(1).releases == 1 &&
              std::get<PlaybackFailed>(f.events.back().data).message.find("timed out") !=
                  std::string::npos,
          "Silent network open uses the bounded opening observation deadline");
    load(3);
    f.ready(2, 0ms, 4s);
    fake_obs::ended(2);
    fake_obs::source(2).state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::tick();
    f.unverified(3, 4s, {});
    check(fake_obs::source(2).releases == 1, "Retire despite optimistic reconnect state");
    fake_obs::tick();
    check(fake_obs::source_count() == 3, "Adapter does not independently retry the stream");
    load(4);
    f.ready(3, 0ms, 2s);
    fake_obs::ended(3);
    fake_obs::source(3).state = OBS_MEDIA_STATE_ERROR;
    fake_obs::tick();
    f.failed(4);
    load(5);
    f.ready(4, 0ms, 3s);
    f.player.load({6, LocalFile{test::absolute_path("music/track.flac")}, {}});
    fake_obs::ended(4);
    fake_obs::tick();
    fake_obs::ended(4);
    fake_obs::audio(4);
    fake_obs::tick();
    check(fake_obs::source(4).releases == 1 && fake_obs::source_count() == 6 &&
              f.player.status().state == PlayerState::loading && f.events.back().token == 6,
          "Old network end and audio cannot terminate a replacement local attempt");
    f.ready(5);
    check(f.player.status().seekable, "Local seeking remains available after URL playback");
}

void remote_request_validation() {
    // Contract: unsupported URL schemes/shapes and non-native speed fail before
    // allocating a child; the adapter never silently changes the requested rate.
    Fixture f;
    PlaybackToken token = 0;
    for (const auto& url :
         {std::string{}, std::string{"rtsp://example.invalid/live"},
          std::string{"https:///missing-host"}, std::string{"https://"},
          std::string{"http://example.invalid/a b"}, std::string{"https://example.invalid/a\n"},
          std::string{"http://host/a\0b", 15}}) {
        f.player.load({++token, RemoteMedia{url}, {}});
        fake_obs::tick();
        f.failed(token);
    }
    for (const unsigned speed : {1u, 99u, 101u, 200u}) {
        f.player.load(
            {++token, RemoteMedia{"https://example.invalid/track.mp3"}, {false, false, speed}});
        fake_obs::tick();
        f.failed(token);
        check(std::get<PlaybackFailed>(f.events.back().data).message.find("100 percent") !=
                  std::string::npos,
              "Network speed mismatch has an explicit diagnostic");
    }
    check(fake_obs::source_count() == 0, "Invalid network requests do not create a decoder");
}

void independent_instances_and_unknown_duration() {
    // Contract: sources may reuse numeric tokens, but share no attempt state.
    Fixture a;
    Fixture b;
    a.player.load({1, LocalFile{test::absolute_path("music/a.wav")}, {}});
    b.player.load({1, LocalFile{test::absolute_path("music/b.wav")}, {}});
    fake_obs::tick();
    auto& first = fake_obs::source(0);
    first.state = OBS_MEDIA_STATE_PLAYING;
    first.width = 1920;
    first.position = -1;
    first.duration = 0;
    fake_obs::tick();
    check(a.player.status().state == PlayerState::playing && !a.player.status().duration &&
              !a.player.status().position && !a.player.status().seekable &&
              b.player.status().state == PlayerState::loading,
          "Video readiness and unknown timeline belong only to the matching instance");
    a.player.seek(1s);
    fake_obs::tick();
    check(first.seeks.empty(), "Unknown duration is not seekable");
    a.player.set_event_sink({});
    const auto count = a.events.size();
    fake_obs::ended(0);
    fake_obs::tick();
    check(a.events.size() == count && a.player.status().state == PlayerState::ended_unverified &&
              b.player.status().state == PlayerState::loading,
          "Detached sink and independent second instance are unaffected by terminal callback");
}

void controller_rejects_unverified_end_by_default() {
    // Contract: use the real application controller with the concrete adapter;
    // an ambiguous libobs terminal observation cannot complete a session.
    auto player = std::make_unique<ObsPlayer>();
    auto playlist = std::make_shared<const Playlist>(
        std::vector<Entry>{MediaItem{1, LocalFile{test::absolute_path("music/a.wav")}, {}}});
    PlaybackController controller{playlist, std::move(player), {}, {}, {false, false, 1}};
    const auto drain = [&] {
        while (controller.step()) {
        }
    };
    controller.post(Start{});
    drain();
    fake_obs::tick();
    fake_obs::source(0).state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::source(0).duration = 1000;
    fake_obs::source(0).position = 1000;
    fake_obs::audio(0);
    fake_obs::tick();
    drain();
    fake_obs::ended(0);
    fake_obs::tick();
    drain();
    const auto state = controller.snapshot();
    check(state.session == SessionState::failed && state.completed_items == 0 &&
              state.unverified_completed_items == 0 &&
              state.unverified_end_policy == UnverifiedEndPolicy::reject &&
              state.failed_items.contains(1),
          "Default policy treats an unverified end as failure, not completion");
}

void controller_accepts_unverified_end_only_when_enabled() {
    // Contract: the production adapter supplies evidence, the application
    // explicitly decides whether that evidence can satisfy a completion limit.
    auto player = std::make_unique<ObsPlayer>();
    auto playlist = std::make_shared<const Playlist>(
        std::vector<Entry>{MediaItem{1, LocalFile{test::absolute_path("music/a.wav")}, {}},
                           MediaItem{2, LocalFile{test::absolute_path("music/b.wav")}, {}}});
    PlaybackController controller{
        playlist, std::move(player),          {}, {}, {false, true, 1}, {}, {}, {},
        {},       UnverifiedEndPolicy::accept};
    const auto drain = [&] {
        for (int i = 0; i < 100; ++i) {
            if (!controller.step())
                return;
        }
        throw std::runtime_error("Queue failed to become idle");
    };
    controller.post(Start{});
    drain();
    fake_obs::tick();
    // A real open failure must still be skipped even in permissive mode.
    fake_obs::ended(0);
    fake_obs::tick();
    drain();
    auto state = controller.snapshot();
    check(state.session == SessionState::active && state.current == 2 &&
              state.completed_items == 0 && state.failed_items.contains(1),
          "Opening failure neither counts nor satisfies the completion limit");
    fake_obs::tick();
    fake_obs::source(1).state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::source(1).position = -1;
    fake_obs::audio(1);
    fake_obs::tick();
    drain();
    fake_obs::ended(1);
    fake_obs::tick();
    drain();
    state = controller.snapshot();
    check(state.session == SessionState::completed && !state.token && state.completed_items == 1 &&
              state.unverified_completed_items == 1 &&
              state.unverified_end_policy == UnverifiedEndPolicy::accept &&
              state.player.state == PlayerState::ended_unverified,
          "Explicit acceptance satisfies limit without falsely labelling end as confirmed EOF");
    fake_obs::tick();
    check(fake_obs::source_count() == 2, "Completion limit wins over looping");
}

void controller_mixed_remote_playlist() {
    // Contract: the actual controller applies the same failure and completion
    // accounting to a mixed playlist. No new network retry/session policy is
    // introduced; manual navigation never counts an interrupted stream.
    auto playlist = std::make_shared<const Playlist>(
        std::vector<Entry>{MediaItem{1, RemoteMedia{"https://example.invalid/bad"}, {}},
                           MediaItem{2, RemoteMedia{"http://example.invalid/live"}, {}},
                           MediaItem{3, LocalFile{test::absolute_path("music/track.flac")}, {}}});
    PlaybackController controller{
        playlist, std::make_unique<ObsPlayer>(), {}, {}, {false, false, 1}, {}, {}, {},
        {},       UnverifiedEndPolicy::accept};
    const auto drain = [&] {
        while (controller.step()) {
        }
    };
    controller.post(Start{});
    drain();
    fake_obs::tick();
    fake_obs::ended(0);
    fake_obs::tick();
    drain();
    check(controller.snapshot().current == 2 && controller.snapshot().completed_items == 0 &&
              controller.snapshot().failed_items.contains(1),
          "Failed URL advances without consuming the completion limit");
    fake_obs::tick();
    fake_obs::source(1).state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::audio(1);
    fake_obs::tick();
    drain();
    check(controller.snapshot().session == SessionState::active &&
              !controller.snapshot().player.duration && !controller.snapshot().player.seekable,
          "Active stream can have unknown duration");
    controller.post(Next{});
    drain();
    fake_obs::tick();
    fake_obs::ended(1);
    fake_obs::tick();
    drain();
    check(controller.snapshot().current == 3 && controller.snapshot().completed_items == 0,
          "Manual skip of a live URL never completes the session");
    fake_obs::source(2).state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::audio(2);
    fake_obs::tick();
    drain();
    fake_obs::ended(2);
    fake_obs::tick();
    drain();
    check(controller.snapshot().session == SessionState::completed &&
              controller.snapshot().completed_items == 1 &&
              controller.snapshot().unverified_completed_items == 1,
          "Accepted end of subsequent local media satisfies the same completion limit");
}

void detach_quiesces_sink() {
    // Contract: a callback can be in flight on the video thread while the
    // owner detaches. Coordinate both threads explicitly, without sleeps.
    Fixture f;
    f.load(1);
    std::mutex mutex;
    std::condition_variable changed;
    bool entered = false;
    bool release = false;
    bool detaching = false;
    bool detached = false;
    f.player.set_event_sink([&](PlayerEvent) {
        std::unique_lock lock(mutex);
        entered = true;
        changed.notify_all();
        changed.wait(lock, [&] { return release; });
    });
    fake_obs::source(0).state = OBS_MEDIA_STATE_PLAYING;
    fake_obs::source(0).width = 10;
    std::jthread tick_thread([] { fake_obs::tick(); });
    {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return entered; });
    }
    std::jthread owner([&] {
        {
            std::lock_guard lock(mutex);
            detaching = true;
            changed.notify_all();
        }
        f.player.set_event_sink({});
        {
            std::lock_guard lock(mutex);
            detached = true;
        }
    });
    bool detached_early;
    {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return detaching; });
        detached_early = detached;
        release = true;
        changed.notify_all();
    }
    tick_thread.join();
    owner.join();
    check(!detached_early && detached, "Detach cannot return while a sink call is in flight");
    fake_obs::source(0).position = 100;
    entered = false;
    fake_obs::tick();
    check(!entered, "No sink calls after detachment returns");
}

void requires_host_context() {
    // Contract: Construction without initialized OBS is rejected before any
    // global tick callback can be installed.
    fake_obs::set_initialized(false);
    bool rejected = false;
    try {
        ObsPlayer player;
    } catch (const std::logic_error&) {
        rejected = true;
    }
    check(rejected && fake_obs::callback_count() == 0,
          "Construction before OBS initialization registers no callback");
}
} // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"Deferred load, readiness, options and observed transport", load_and_transport},
        {"Manual stop and replacement retire the original attempt", retirement_and_replacement},
        {"An in-flight sample cannot replace a newer token", stale_sample},
        {"Unverified terminal observations preserve the observed timeline",
         unverified_terminal_preserves_timeline},
        {"Short audio and video-only unverified ends", short_audio_and_video_ends},
        {"End before output, explicit errors and unexpected stop remain failures",
         terminal_before_output_and_explicit_failures},
        {"Bounded opening timeout", bounded_opening_timeout},
        {"Replacement or stop during terminal cleanup suppresses stale publication",
         stale_terminal_publication},
        {"Unsupported requests and invalid source allocation", unsupported_and_invalid_loads},
        {"Remote URL configuration, unknown duration and transport", remote_load_and_transport},
        {"Remote opening, terminal observations and replacement", remote_terminal_and_replacement},
        {"Remote URL and speed validation", remote_request_validation},
        {"Mixed remote/local controller accounting", controller_mixed_remote_playlist},
        {"Independent instances and unknown timeline", independent_instances_and_unknown_duration},
        {"Controller rejects unverified OBS ends by default",
         controller_rejects_unverified_end_by_default},
        {"Controller accepts unverified OBS ends only under explicit policy",
         controller_accepts_unverified_end_only_when_enabled},
        {"Sink detachment quiesces in-flight delivery", detach_quiesces_sink},
        {"Initialized host is a construction precondition", requires_host_context},
    };
    for (const auto& [name, run] : tests) {
        fake_obs::reset();
        try {
            run();
            check(fake_obs::callback_count() == 0, "Destructor removes video tick callback");
            check(fake_obs::live_settings() == 0, "No settings references leaked");
            check(fake_obs::logged_errors() == 0, "No unexpected C callback exceptions");
            for (std::size_t i = 0; i < fake_obs::source_count(); ++i) {
                check(fake_obs::source(i).releases == 1 &&
                          fake_obs::source(i).disconnected_before_release,
                      "Every child released exactly once after callbacks disconnected");
            }
            std::cout << "PASS: " << name << '\n';
        } catch (const std::exception& e) {
            std::cerr << "FAIL: " << name << ": " << e.what() << '\n';
            return 1;
        }
    }
}
