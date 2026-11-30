// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../tools/mplflow-preview/simulated_player.hpp"
#include "support/test_paths.hpp"
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <vector>

using namespace playlist;
using namespace playlist::playback;
using namespace std::chrono_literals;
namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
void preview_backend_contract() {
    // The test observes the silent backend's real ticking thread, not the mock
    // used for deterministic controller tests. No sleeps or timing tolerances.
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<PlayerEvent> events;
    preview::SimulatedPlayer player;
    player.set_event_sink([&](PlayerEvent event) {
        {
            std::lock_guard lock(mutex);
            events.push_back(std::move(event));
        }
        changed.notify_all();
    });
    player.load({1, LocalFile{test::absolute_path("music/a.mp3")}, {}});
    player.pause();
    check(player.status().state == PlayerState::paused && player.status().duration == 180s,
          "Local simulation is pausable and has a synthetic duration");
    player.seek(90s);
    check(player.status().position == 90s, "Paused seek updates media timeline");
    player.seek(190s);
    check(player.status().position == 180s && player.status().state == PlayerState::paused,
          "Seeking clamps without manufacturing EOF while paused");
    player.resume();
    {
        std::unique_lock lock(mutex);
        check(changed.wait_for(lock, 5s,
                               [&] {
                                   return !events.empty() && events.back().token == 1 &&
                                          std::get<StateChanged>(events.back().data).status.state ==
                                              PlayerState::ended;
                               }),
              "Resumed end position emits natural EOF");
    }
    player.load({2, RemoteMedia{"https://example.invalid/stream"}, {}});
    player.pause();
    check(!player.status().duration && !player.status().seekable,
          "Remote simulation is unknown and unseekable");
    const auto position = player.status().position;
    player.seek(10s);
    check(player.status().position == position, "Unseekable request is ignored");
    player.set_event_sink({});
    std::size_t count;
    {
        std::lock_guard lock(mutex);
        count = events.size();
    }
    player.stop();
    {
        std::lock_guard lock(mutex);
        check(events.size() == count, "Detached sink receives no events");
    }
}
} // namespace
int main() {
    try {
        preview_backend_contract();
        std::cout << "Simulated preview backend contract passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
