// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/discovery/worker.hpp"
#include "application/playback/runtime_access.hpp"
#include "support/mock_player.hpp"
#include "support/test_paths.hpp"

#include <iostream>
#include <stdexcept>

using namespace playlist;
using namespace playlist::playback;
using namespace std::chrono_literals;
using playlist::playback::testing::MockPlayer;

namespace {
void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::unique_ptr<PlaybackController>
make_controller(std::vector<Entry> entries = {},
                std::unique_ptr<discovery::Discovery> worker = {}) {
    return std::make_unique<PlaybackController>(
        std::make_shared<const Playlist>(std::move(entries)), std::make_unique<MockPlayer>(),
        PlayerOptions{}, std::nullopt, PlaybackPolicy{}, LifecyclePolicy{}, std::move(worker));
}

template <class Predicate> PublishedState await(ControllerRuntime& runtime, Predicate predicate) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    auto state = runtime.snapshot();
    while (!predicate(state->state)) {
        const auto remaining =
            std::chrono::duration_cast<Milliseconds>(deadline - std::chrono::steady_clock::now());
        check(remaining > 0ms, "Publication deadline exceeded");
        auto next = runtime.wait_for_change(state, remaining);
        check(static_cast<bool>(next), "Runtime stopped or publication timed out");
        check(next->revision > state->revision, "Revisions strictly increase");
        state = std::move(next);
    }
    return state;
}

void immutable_publication() {
    // Contract: readers retain complete old revisions while edits and backend
    // notifications produce coherent new revisions without reader-side mutation.
    Metadata metadata;
    metadata.duration = 12s;
    ControllerRuntime runtime(
        make_controller({MediaItem{1, RemoteMedia{"https://example.invalid/a"}, metadata}}));
    const auto initial = runtime.snapshot();
    check(initial->revision == 0, "Initial publication exists before runtime returns");
    check(runtime.post(Start{}), "Start accepted");
    auto playing = await(runtime, [](const auto& s) { return s.token.has_value(); });
    check(runtime.post(EditCommand{InsertMedia{1, RemoteMedia{"https://example.invalid/b"}}}),
          "Edit accepted");
    auto edited = await(runtime, [](const auto& s) { return s.playlist->size() == 2; });
    check(edited->state.order == std::vector<ItemId>{1, 2},
          "Order and playlist published together");
    check(edited->state.token == playing->state.token, "Edit retains decoder token");
    check(playing->state.timing.session_remaining.value == 12s &&
              edited->state.timing.session_remaining.kind == EstimateKind::unknown,
          "Timing and playlist are published coherently; old timing remains valid");
    check(initial->state.playlist->size() == 1 && !initial->state.token, "Old revision unchanged");
    check(runtime.post(Stop{}), "Stop accepted");
    auto stopped = await(runtime, [](const auto& s) { return s.session == SessionState::stopped; });
    check(!stopped->state.token && playing->state.token, "Old token snapshot survives stop");
}

void concurrent_producers() {
    // Contract: multiple producers can post without owning the controller;
    // independent sources retain independent allocators and publications.
    ControllerRuntime runtime(make_controller());
    ControllerRuntime other(make_controller());
    std::exception_ptr reader_error;
    std::jthread reader([&] {
        try {
            auto current = runtime.snapshot();
            while (true) {
                const auto& state = current->state;
                check(state.order.size() == state.playlist->size(),
                      "Concurrent reader sees coherent size");
                for (std::size_t i = 0; i < state.order.size(); ++i) {
                    check(state.order[i] == state.playlist->at(i)->id,
                          "Concurrent reader sees coherent order");
                }
                if (state.playlist->size() == 40)
                    break;
                current = runtime.wait_for_change(current, 5s);
                check(static_cast<bool>(current), "Reader publication timed out");
            }
        } catch (...) {
            reader_error = std::current_exception();
        }
    });
    std::jthread a([&] {
        for (int i = 0; i < 20; ++i)
            (void)runtime.post(
                EditCommand{InsertMedia{0, RemoteMedia{"https://example.invalid/a"}}});
    });
    std::jthread b([&] {
        for (int i = 0; i < 20; ++i)
            (void)runtime.post(
                EditCommand{InsertMedia{0, RemoteMedia{"https://example.invalid/b"}}});
    });
    a.join();
    b.join();
    reader.join();
    if (reader_error)
        std::rethrow_exception(reader_error);
    auto final = await(runtime, [](const auto& s) { return s.playlist->size() == 40; });
    check(final->state.order.size() == 40 && final->state.identity_high_water_mark == 40,
          "All edits committed coherently");
    check(other.snapshot()->state.playlist->size() == 0, "Other source unchanged");
}

void discovery_wakes_runtime() {
    // Contract: initial discovery happens without activation and wakes an idle
    // executor; activation waits for outstanding scans, not for metadata.
    auto worker =
        discovery::make_worker([](const discovery::Request& request) -> discovery::Outcome {
            if (std::holds_alternative<discovery::Scan>(request.operation)) {
                return std::vector<std::filesystem::path>{test::absolute_path("music/a.mp3")};
            }
            Metadata metadata;
            metadata.title = "Discovered title";
            return metadata;
        });
    ControllerRuntime runtime(
        make_controller({DirectoryEntry{1, test::absolute_path("music"), {}}}, std::move(worker)));
    auto discovered = await(runtime, [](const auto& s) {
        return s.playlist->size() == 1 && s.pending_discovery.empty();
    });
    check(!discovered->state.source_active && !discovered->state.token,
          "Discovery does not activate playback");
    check(discovered->state.playlist->at(0)->metadata.title == "Discovered title",
          "Probe woke executor");
    check(runtime.post(SetSourceActive{true}), "Activation accepted");
    await(runtime, [](const auto& s) { return s.token.has_value(); });
}

class ImmediateEndPlayer final : public Player {
  public:
    void set_event_sink(EventSink sink) override {
        sink_ = std::move(sink);
    }
    void load(LoadRequest request) override {
        sink_({request.token, StateChanged{PlayerStatus{PlayerState::ended}}});
        // Duplicate notification from the same attempt must not duplicate the fact.
        sink_({request.token, StateChanged{PlayerStatus{PlayerState::ended}}});
    }
    void pause() override {
    }
    void resume() override {
    }
    void stop() override {
    }
    void seek(Milliseconds) override {
    }
    PlayerStatus status() const override {
        return {};
    }

  private:
    EventSink sink_;
};

void completion_delivery() {
    // Contract: an opt-in single consumer receives every committed completion
    // exactly once, in order, even when subsequent commands supersede its
    // snapshot before the consumer drains the FIFO. Preview need not queue.
    const auto make = [] {
        return std::make_unique<PlaybackController>(
            std::make_shared<const Playlist>(
                std::vector<Entry>{MediaItem{1, LocalFile{"a.mp3"}, {}}}),
            std::make_unique<ImmediateEndPlayer>());
    };
    ControllerRuntime runtime(make(), CompletionDelivery::queue);
    check(runtime.take_completions().empty(), "No historical event at construction");
    check(runtime.post(Start{}), "Start accepted");
    const auto first = await(runtime, [](const auto& s) { return s.last_completion.has_value(); });
    const auto first_event = *first->state.last_completion;
    check(runtime.post(Start{}), "Second start accepted");
    const auto second = await(runtime, [&](const auto& s) {
        return s.last_completion && s.last_completion != first_event;
    });
    check(runtime.post(Stop{}), "Stop supersedes second terminal snapshot");
    await(runtime, [](const auto& s) { return s.session == SessionState::stopped; });
    const auto events = runtime.take_completions();
    check(events == std::deque<SessionCompleted>{first_event, *second->state.last_completion},
          "Both historical facts survive newer publications in FIFO order");
    const auto fence = runtime.post_fence();
    check(fence.has_value(), "Fence accepted");
    await(runtime, [&](const auto& s) { return s.completed_fence >= *fence; });
    check(runtime.take_completions().empty(), "Duplicate EOF, stop and fences never replay facts");

    ControllerRuntime preview(make());
    check(preview.post(Start{}), "Preview starts");
    await(preview, [](const auto& s) { return s.last_completion.has_value(); });
    check(preview.take_completions().empty(), "Default runtime retains no unread event queue");
}

void idle_shutdown() {
    // Contract: stop-aware waiting exits even when there are no queued messages.
    auto controller = make_controller();
    std::stop_source stop;
    stop.request_stop();
    controller->post(Start{});
    check(!controller->wait_step(stop.get_token()), "Cancellation wins over queued command");
    check(controller->step(), "Manual queue remains intact");
    ControllerRuntime runtime(make_controller());
    auto state = runtime.snapshot();
    check(!runtime.wait_for_change(state, 0ms), "Unchanged idle state does not publish");
}
class ExceptionalPlayer final : public Player {
  public:
    explicit ExceptionalPlayer(bool& stopped) : stopped_(stopped) {
    }
    void set_event_sink(EventSink) override {
    }
    void load(LoadRequest) override {
        throw std::runtime_error("Unexpected backend exception");
    }
    void pause() override {
    }
    void resume() override {
    }
    void stop() override {
        stopped_ = true;
    }
    void seek(Milliseconds) override {
    }
    PlayerStatus status() const override {
        return {};
    }

  private:
    bool& stopped_;
};

void execution_failure() {
    // Contract: an unexpected execution exception closes ingress, retains the
    // last fully published revision and tears down the backend before join.
    bool stopped = false;
    {
        ControllerRuntime runtime(std::make_unique<PlaybackController>(
            std::make_shared<const Playlist>(
                std::vector<Entry>{MediaItem{1, RemoteMedia{"https://example.invalid/a"}, {}}}),
            std::make_unique<ExceptionalPlayer>(stopped)));
        auto initial = runtime.snapshot();
        check(runtime.post(Start{}), "Start accepted before exception");
        check(!runtime.wait_for_change(initial, 5s), "Fault terminates publication wait");
        check(static_cast<bool>(runtime.failure()), "Unexpected exception is observable");
        check(!runtime.post(Start{}), "Fault closes ingress");
        check(runtime.snapshot() == initial, "Last coherent publication retained");
    }
    check(stopped, "Backend stopped before runtime destruction returns");
}
void detachable_editor_access() {
    // Contract: Explicit detachment rejects all new editor commands and fences,
    // preserves the final immutable publication, and does not retain the runtime.
    auto runtime = std::make_shared<ControllerRuntime>(make_controller());
    auto access = std::make_shared<RuntimeAccess>(runtime);
    check(access->connected(), "Editor capability initially connected");
    check(access->post(EditCommand{
              InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/a.mp3")}}}),
          "Editor posts to the existing runtime");
    const auto fence = access->post_fence();
    check(fence.has_value(), "Editor fence accepted");
    auto published = await(*runtime, [&](const auto& s) { return s.completed_fence >= *fence; });
    const std::weak_ptr<ControllerRuntime> observer = runtime;
    access->detach();
    check(!access->connected() && !observer.expired(), "Detach works before owner destruction");
    runtime.reset();
    check(observer.expired(), "Editor access does not retain the owner");
    check(!access->connected() && !access->post(Start{}) && !access->post_fence(),
          "Detached editor rejects commands and fences after destruction");
    check(access->snapshot() == published, "Detached editor retains immutable last publication");
    access->detach();
}

void expired_editor_access() {
    // Contract: expiration is safe even without explicit detachment; a surviving
    // access handle cannot resurrect a runtime and returns its last observed state.
    auto runtime = std::make_shared<ControllerRuntime>(make_controller());
    auto access = std::make_shared<RuntimeAccess>(runtime);
    check(access->post(EditCommand{
              InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/expired.mp3")}}}),
          "Edit accepted before owner expiration");
    const auto published = await(*runtime, [](const auto& s) { return s.playlist->size() == 1; });
    check(access->snapshot() == published, "Access caches an observed publication");
    const std::weak_ptr<ControllerRuntime> observer = runtime;
    runtime.reset();
    check(observer.expired() && !access->connected(), "Weak access expires with its owner");
    check(!access->post(Start{}) && !access->post_fence() && !access->failure(),
          "Expired access safely rejects commands and queries");
    check(access->snapshot() == published, "Expired access retains the last observed publication");
    access->detach();
    check(access->snapshot() == published, "Detach after expiration is idempotent");
}

void fence_acknowledges_prior_commands() {
    // Contract: A runtime-owned fence acknowledges earlier commands in order,
    // without letting callers forge fence IDs or implying that pending I/O is done.
    ControllerRuntime runtime(make_controller());
    check(runtime.post(EditCommand{
              InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/a.mp3")}}}),
          "Edit accepted");
    check(runtime.post(SetPlayerOptions{{false, false, 150}}), "Settings accepted");
    const auto fence = runtime.post_fence();
    check(fence.has_value(), "Fence accepted");
    auto state = await(runtime, [&](const auto& s) { return s.completed_fence >= *fence; });
    check(state->state.playlist->size() == 1 && state->state.player_options.speed_percent == 150,
          "Fence publishes preceding commands");
    check(!runtime.post(Synchronize{999}), "Fence IDs allocated only by runtime");
}
} // namespace

int main() {
    try {
        immutable_publication();
        concurrent_producers();
        discovery_wakes_runtime();
        idle_shutdown();
        completion_delivery();
        execution_failure();
        fence_acknowledges_prior_commands();
        detachable_editor_access();
        expired_editor_access();
        std::cout << "Nine runtime contracts passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
