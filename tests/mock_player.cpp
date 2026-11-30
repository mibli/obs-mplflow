// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "support/mock_player.hpp"
#include "support/test_paths.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace playlist;
using namespace playlist::playback;
using playlist::playback::testing::MockPlayer;
using namespace std::chrono_literals;

namespace {
void check(bool condition, std::string_view description) {
    if (!condition) {
        throw std::runtime_error(std::string(description));
    }
}

struct Fixture {
    std::vector<PlayerEvent> events;
    MockPlayer player;

    Fixture() {
        player.set_event_sink([this](PlayerEvent event) { events.push_back(std::move(event)); });
    }

    void load(PlaybackToken token = 1) {
        player.load({token, LocalFile{test::absolute_path("music/intro.mp3")}, {true, false, 150}});
    }
};

void loading_and_ready() {
    // Contract: a load starts a new attempt; readiness is explicitly driven.
    Fixture f;
    check(f.player.status().state == PlayerState::idle, "Initially idle");
    f.load(42);
    check(f.player.status().state == PlayerState::loading, "Load is not immediately ready");
    check(!f.player.status().duration, "Duration initially unknown");
    check(f.player.request()->options.speed_percent == 150, "Decoder options retained");
    check(f.events.size() == 1 && f.events.back().token == 42, "Loading event carries token");
    f.player.ready(10s, true);
    check(f.player.status().state == PlayerState::playing, "Ready starts playback");
    check(f.player.status().position == 0ms, "Starts at zero");
    check(f.player.status().duration == 10s, "Duration exposed");
    check(std::get<StateChanged>(f.events.back().data).status.seekable,
          "Ready event exposes seeking");
}

void transport_and_progress() {
    // Contract: explicit time advancement uses media timeline units; pause freezes progress.
    Fixture f;
    f.load();
    f.player.ready(10s, true);
    f.player.advance(2s);
    check(f.player.status().position == 2s, "Media time is not multiplied by speed");
    f.player.pause();
    f.player.advance(3s);
    check(f.player.status().position == 2s, "Paused progress does not advance");
    f.player.seek(8s);
    check(f.player.status().position == 8s, "Seeking while paused works");
    f.player.resume();
    f.player.advance(5s);
    check(f.player.status().position == 10s, "Advancement clamps at duration");
    check(f.player.status().state == PlayerState::playing, "EOF is explicitly driven");
    f.player.seek(-1s);
    check(f.player.status().position == 0ms, "Negative seek clamps to zero");
    f.player.seek(20s);
    check(f.player.status().position == 10s, "Oversized seek clamps to duration");
}

void terminal_events() {
    // Contract: manual stop, natural EOF and failure are distinct and never implicitly advance.
    Fixture f;
    f.load();
    f.player.ready(5s, true);
    f.player.stop();
    check(f.player.status().state == PlayerState::stopped, "Manual stop is stopped");
    const auto stopped_count = f.events.size();
    f.player.finish();
    check(f.events.size() == stopped_count, "Stopped attempt cannot emit natural EOF");
    f.load(2);
    f.player.ready(5s, true);
    f.player.finish();
    check(f.player.status().state == PlayerState::ended, "Explicit EOF ends playback");
    check(f.player.status().position == 5s, "EOF reaches known duration");
    const auto ended_count = f.events.size();
    f.player.finish();
    check(f.events.size() == ended_count, "EOF is not emitted twice");
    f.load(3);
    f.player.fail("Decoder could not open media");
    check(f.player.status().state == PlayerState::failed, "Failure is terminal");
    check(std::get<PlaybackFailed>(f.events[f.events.size() - 2].data).message ==
              "Decoder could not open media",
          "Diagnostic survives delivery");
    check(f.events.back().token == 3, "Failure state is tagged with originating attempt");
}

void delayed_events() {
    // Contract: late events retain their originating token and do not overwrite current state.
    Fixture f;
    f.load(10);
    f.player.ready(5s, true);
    auto old = PlayerEvent{10, StateChanged{PlayerStatus{PlayerState::ended, 5s, 5s, false}}};
    f.load(11);
    f.player.ready(20s, true);
    f.player.deliver_delayed(old);
    check(f.events.back().token == 10, "Late EOF retains old token");
    check(f.player.status().state == PlayerState::playing, "Late EOF does not stop new attempt");
    check(f.player.status().duration == 20s, "New attempt retains own duration");
    check(f.player.request()->token == 11, "Current request unchanged");
}

void remote_and_metadata() {
    // Contract: unknown duration and unseekable resources are legitimate; metadata is an owned
    // event.
    Fixture f;
    f.player.load({7, RemoteMedia{"https://example.invalid/radio"}, {}});
    f.player.ready(std::nullopt, false);
    f.player.advance(3s);
    f.player.seek(12s);
    check(!f.player.status().duration, "Unknown duration is not zero");
    check(f.player.status().position == 3s, "Nonseekable source ignores seek");
    Metadata tags;
    tags.title = "Remote title";
    f.player.discover_metadata(tags);
    tags.title = "Changed";
    check(std::get<MetadataDiscovered>(f.events.back().data).metadata.title == "Remote title",
          "Event owns original metadata");
    check(f.events.back().token == 7, "Metadata belongs to current attempt");
}

void detach_and_isolation() {
    // Contract: instances own independent state; detached sinks receive no further notifications.
    Fixture first;
    Fixture second;
    first.load();
    second.load();
    first.player.ready(5s, true);
    check(second.player.status().state == PlayerState::loading,
          "Same token in another source is independent");
    first.player.set_event_sink({});
    const auto count = first.events.size();
    first.player.finish();
    first.player.deliver_delayed({1, PlaybackFailed{"late"}});
    check(first.events.size() == count, "Detached sink receives neither direct nor delayed events");
    check(first.player.status().state == PlayerState::ended, "Playback works without sink");
}

void loading_commands() {
    // Contract: pause while loading is honored on readiness; stop cancels pending readiness.
    Fixture f;
    f.load();
    f.player.pause();
    f.player.ready(5s, true);
    check(f.player.status().state == PlayerState::paused, "Pause intent honored on ready");
    f.load(2);
    f.player.pause();
    f.player.resume();
    f.player.ready(5s, true);
    check(f.player.status().state == PlayerState::playing, "Resume clears pending pause");
    f.load(3);
    f.player.stop();
    f.player.ready(5s, true);
    check(f.player.status().state == PlayerState::stopped, "Late readiness after stop is ignored");
}
} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"Load and readiness are explicit", loading_and_ready},
        {"Transport and media timeline progress", transport_and_progress},
        {"Stop, EOF and failure are distinct", terminal_events},
        {"Delayed events retain original tokens", delayed_events},
        {"Remote duration, seeking and owned metadata", remote_and_metadata},
        {"Sink detachment and source isolation", detach_and_isolation},
        {"Commands during loading", loading_commands},
    };
    int failures = 0;
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "PASS: " << test.name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL: " << test.name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
