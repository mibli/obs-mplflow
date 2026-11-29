// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/playback/playback_controller.hpp"

#include <exception>
#include <thread>

namespace playlist::playback {

struct PublishedSnapshot {
    std::uint64_t revision;
    ControllerSnapshot state;
};
using PublishedState = std::shared_ptr<const PublishedSnapshot>;
enum class CompletionDelivery { discard, queue };

// Owns one controller and its execution thread. Construction transfers exclusive
// access to the controller; external callers must not retain/use its raw pointer.
// Readers may retain immutable snapshots indefinitely. Stop external producers
// before destroying the runtime. No callbacks are invoked on reader threads.
class ControllerRuntime final {
  public:
    explicit ControllerRuntime(
        std::unique_ptr<PlaybackController> controller,
        CompletionDelivery completion_delivery = CompletionDelivery::discard);
    ~ControllerRuntime();
    ControllerRuntime(const ControllerRuntime&) = delete;
    ControllerRuntime& operator=(const ControllerRuntime&) = delete;

    // False means execution has failed or shutdown has started, not that a
    // previously accepted command is guaranteed to have executed.
    [[nodiscard]] bool post(Command command);
    // Acknowledge previously queued commands in a future publication.
    [[nodiscard]] std::optional<std::uint64_t> post_fence();
    [[nodiscard]] PublishedState snapshot() const;
    // Wait for a different publication, or return empty on timeout/termination.
    // Intended for non-GUI consumers and tests; GUI readers need not block.
    [[nodiscard]] PublishedState wait_for_change(const PublishedState& previous,
                                                 Milliseconds timeout) const;
    [[nodiscard]] std::exception_ptr failure() const;
    // Single designated consumer; FIFO, destructive drain. Queue only when opted in.
    // A completion and its snapshot are committed under the same publication lock.
    [[nodiscard]] std::deque<SessionCompleted> take_completions();

  private:
    void run(std::stop_token stop) noexcept;
    std::unique_ptr<PlaybackController> controller_;
    mutable std::mutex publication_mutex_;
    mutable std::condition_variable publication_ready_;
    PublishedState published_;
    const CompletionDelivery completion_delivery_;
    std::deque<SessionCompleted> completions_;
    std::exception_ptr failure_;
    bool closed_ = false;
    std::uint64_t last_fence_ = 0;
    std::jthread thread_;
};

} // namespace playlist::playback
