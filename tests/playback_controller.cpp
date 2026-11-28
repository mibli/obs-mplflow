#include "application/playback/playback_controller.hpp"
#include "support/mock_player.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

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
    MockPlayer* player;
    PlaybackController controller;

    explicit Fixture(bool empty = false) : Fixture(std::make_unique<MockPlayer>(), empty) {
    }

    Fixture(std::unique_ptr<MockPlayer> backend, bool empty)
        : player(backend.get()),
          controller(std::make_shared<const Playlist>(
                         empty ? std::vector<Entry>{}
                               : std::vector<Entry>{MediaItem{1, LocalFile{"/music/a.mp3"}, {}},
                                                    MediaItem{2, LocalFile{"/music/b.mp3"}, {}}}),
                     std::move(backend)) {
    }

    void drain() {
        for (int i = 0; i < 100; ++i) {
            if (!controller.step()) {
                return;
            }
        }
        throw std::runtime_error("Queue failed to become idle");
    }

    void command(Command command) {
        controller.post(std::move(command));
        drain();
    }

    void start() {
        command(Start{});
        player->ready(10s, true);
        drain();
    }
};

void start_and_natural_completion() {
    // Contract: starting loads configured order; only natural final EOF completes a session.
    Fixture f;
    f.controller.post(Start{});
    check(!f.player->request(), "Posting is not execution");
    f.drain();
    check(f.controller.snapshot().current == 1, "First occurrence selected");
    check(std::get<LocalFile>(f.player->request()->location).path == "/music/a.mp3",
          "Correct file loaded");
    const auto first_token = f.player->request()->token;
    f.player->ready(10s, true);
    f.player->advance(10s);
    f.drain();
    check(f.controller.snapshot().current == 1, "Final position is not EOF");
    f.player->finish();
    f.player->deliver_delayed({first_token, StateChanged{PlayerStatus{PlayerState::ended}}});
    f.drain();
    check(f.controller.snapshot().current == 2, "Duplicate EOF advances only once");
    check(f.player->request()->token != first_token, "New attempt receives new token");
    check(f.controller.snapshot().session == SessionState::active, "Second item active");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::completed,
          "Final EOF completes session");
    check(!f.controller.snapshot().token, "Completed attempt retired");
    f.command(Start{});
    check(f.controller.snapshot().current == 1, "New session starts from first item");
}

void stop_and_stale_events() {
    // Contract: stopping retires the token before backend calls; late EOF cannot advance.
    Fixture f;
    f.start();
    const auto token = f.player->request()->token;
    f.controller.post(Stop{});
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::stopped,
          "Queued stop wins over later EOF");
    check(f.controller.snapshot().current == 1, "Stopped cursor remains unchanged");
    f.start();
    f.player->deliver_delayed({token, StateChanged{PlayerStatus{PlayerState::ended}}});
    f.drain();
    check(f.controller.snapshot().current == 1, "Old EOF cannot advance replay of same item");
    check(f.controller.snapshot().player.state == PlayerState::playing, "Current status intact");
}

void selection_and_transport() {
    // Contract: selection loads a fresh attempt, previous uses history, and transport does not
    // change order.
    Fixture f;
    f.start();
    f.command(Select{2});
    f.player->ready(20s, true);
    f.drain();
    f.command(Pause{});
    f.command(Seek{5s});
    check(f.controller.snapshot().player.state == PlayerState::paused, "Pause propagated");
    check(f.controller.snapshot().player.position == 5s, "Seek propagated");
    f.command(Resume{});
    check(f.controller.snapshot().player.state == PlayerState::playing, "Resume propagated");
    f.command(Previous{});
    check(f.controller.snapshot().current == 1, "Previous follows history");
    f.command(Next{});
    check(f.controller.snapshot().current == 2, "Next follows history");
    f.command(Next{});
    check(f.controller.snapshot().session == SessionState::stopped,
          "Manual exhaustion is not natural completion");
}

void failure_and_duplicate_terminal_events() {
    // Contract: failure and failed-state notification are one outcome; stale errors cannot affect
    // new attempts.
    Fixture f;
    f.start();
    const auto token = f.player->request()->token;
    f.player->fail("Decoder error");
    f.drain();
    check(f.controller.snapshot().session == SessionState::failed,
          "Failure distinct from completion");
    check(f.controller.snapshot().error == "Decoder error",
          "Diagnostic survives duplicate failed event");
    f.command(Select{2});
    f.player->ready(10s, true);
    f.player->deliver_delayed({token, PlaybackFailed{"Obsolete error"}});
    f.drain();
    check(f.controller.snapshot().session == SessionState::active, "Obsolete failure ignored");
    check(f.controller.snapshot().error.empty(), "New attempt clears old error");
}

void empty_and_isolation() {
    // Contract: empty sessions never load; independent source instances may reuse IDs and tokens.
    Fixture empty(true);
    empty.command(Start{});
    check(!empty.player->request(), "Empty playlist never loads");
    check(empty.controller.snapshot().session == SessionState::stopped,
          "Empty is not natural completion");
    Fixture a, b;
    a.start();
    b.start();
    a.player->finish();
    a.drain();
    check(a.controller.snapshot().current == 2, "First source advances");
    check(b.controller.snapshot().current == 1, "Second source unaffected");
}
void loading_and_ingress() {
    // Contract: a producer can submit commands without executing them; loading transport
    // is serialized by the owner, and cancelled readiness cannot resurrect a stopped session.
    Fixture f;
    std::thread producer([&] {
        f.controller.post(Start{});
        f.controller.post(Pause{});
    });
    producer.join();
    check(!f.player->request(), "Producer cannot invoke backend directly");
    f.drain();
    f.player->ready(10s, true);
    f.drain();
    check(f.controller.snapshot().player.state == PlayerState::paused,
          "Pause intent honored on readiness");
    f.command(Select{2});
    const auto token = f.player->request()->token;
    f.command(Stop{});
    f.player->deliver_delayed({token, StateChanged{PlayerStatus{PlayerState::playing}}});
    f.drain();
    check(f.controller.snapshot().session == SessionState::stopped, "Cancelled load cannot resume");
    check(f.controller.snapshot().player.state == PlayerState::stopped, "Late readiness ignored");
}
} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"Natural playback advances and completes exactly once", start_and_natural_completion},
        {"Stop invalidates the attempt and rejects late EOF", stop_and_stale_events},
        {"Selection, history and transport remain independent", selection_and_transport},
        {"Failure and duplicate terminal notifications are one outcome",
         failure_and_duplicate_terminal_events},
        {"Empty playlists and independent source instances", empty_and_isolation},
        {"Cross-thread ingress and cancellation during loading", loading_and_ingress},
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
