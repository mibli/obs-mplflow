// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "application/playback/controller_runtime.hpp"

#include <limits>
#include <stdexcept>

namespace playlist::playback {

ControllerRuntime::ControllerRuntime(std::unique_ptr<PlaybackController> controller,
                                     CompletionDelivery completion_delivery)
    : controller_(std::move(controller)), completion_delivery_(completion_delivery) {
    if (!controller_) {
        throw std::invalid_argument("Runtime requires a controller");
    }
    published_ =
        std::make_shared<const PublishedSnapshot>(PublishedSnapshot{0, controller_->snapshot()});
    thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

ControllerRuntime::~ControllerRuntime() {
    {
        std::lock_guard lock(publication_mutex_);
        closed_ = true;
    }
    publication_ready_.notify_all();
    thread_.request_stop();
    thread_.join();
}

bool ControllerRuntime::post(Command command) {
    std::lock_guard lock(publication_mutex_);
    if (closed_ || std::holds_alternative<Synchronize>(command)) {
        return false;
    }
    controller_->post(std::move(command));
    return true;
}

std::optional<std::uint64_t> ControllerRuntime::post_fence() {
    std::lock_guard lock(publication_mutex_);
    if (closed_ || last_fence_ == std::numeric_limits<std::uint64_t>::max())
        return std::nullopt;
    controller_->post(Synchronize{++last_fence_});
    return last_fence_;
}

PublishedState ControllerRuntime::snapshot() const {
    std::lock_guard lock(publication_mutex_);
    return published_;
}

PublishedState ControllerRuntime::wait_for_change(const PublishedState& previous,
                                                  Milliseconds timeout) const {
    std::unique_lock lock(publication_mutex_);
    publication_ready_.wait_for(lock, timeout,
                                [this, &previous] { return published_ != previous || closed_; });
    return published_ != previous ? published_ : PublishedState{};
}

std::exception_ptr ControllerRuntime::failure() const {
    std::lock_guard lock(publication_mutex_);
    return failure_;
}

std::deque<SessionCompleted> ControllerRuntime::take_completions() {
    std::deque<SessionCompleted> result;
    std::lock_guard lock(publication_mutex_);
    result.swap(completions_);
    return result;
}

void ControllerRuntime::run(std::stop_token stop) noexcept {
    try {
        std::uint64_t revision = 0;
        while (controller_->wait_step(stop)) {
            if (revision == std::numeric_limits<std::uint64_t>::max()) {
                throw std::overflow_error("Publication revision exhausted");
            }
            auto next = std::make_shared<const PublishedSnapshot>(
                PublishedSnapshot{++revision, controller_->snapshot()});
            {
                std::lock_guard lock(publication_mutex_);
                const auto& completion = next->state.last_completion;
                if (completion_delivery_ == CompletionDelivery::queue && completion &&
                    completion != published_->state.last_completion)
                    completions_.push_back(*completion);
                published_.swap(next);
            }
            publication_ready_.notify_all();
        }
    } catch (...) {
        {
            std::lock_guard lock(publication_mutex_);
            failure_ = std::current_exception();
            closed_ = true;
        }
        publication_ready_.notify_all();
    }
    // Shutdown on the execution thread, after closing ingress to external
    // producers. Controller teardown quiesces discovery and player callbacks.
    controller_.reset();
}

} // namespace playlist::playback
