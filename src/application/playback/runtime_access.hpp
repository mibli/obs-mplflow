// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/playback/controller_runtime.hpp"

#include <stdexcept>

namespace playlist::playback {

// A detachable, non-owning capability for an editor that may outlive its source.
// A weak reference prevents dangling access even if the owner expires. Explicit
// detach also quiesces short strong leases before the source tears down dependent
// host resources. Never hold the gate across I/O, UI callbacks, or a future wait.
class RuntimeAccess final {
  public:
    explicit RuntimeAccess(const std::shared_ptr<ControllerRuntime>& runtime) : runtime_(runtime) {
        if (!runtime)
            throw std::invalid_argument("Runtime access requires a runtime");
        last_ = runtime->snapshot();
    }

    void detach() {
        std::lock_guard lock(mutex_);
        if (const auto runtime = runtime_.lock())
            last_ = runtime->snapshot();
        runtime_.reset();
    }

    [[nodiscard]] bool connected() const {
        std::lock_guard lock(mutex_);
        return !runtime_.expired();
    }

    [[nodiscard]] PublishedState snapshot() const {
        std::lock_guard lock(mutex_);
        if (const auto runtime = runtime_.lock())
            last_ = runtime->snapshot();
        return last_;
    }

    [[nodiscard]] bool post(Command command) {
        std::lock_guard lock(mutex_);
        const auto runtime = runtime_.lock();
        return runtime && runtime->post(std::move(command));
    }

    [[nodiscard]] std::optional<std::uint64_t> post_fence() {
        std::lock_guard lock(mutex_);
        const auto runtime = runtime_.lock();
        return runtime ? runtime->post_fence() : std::nullopt;
    }

    [[nodiscard]] std::exception_ptr failure() const {
        std::lock_guard lock(mutex_);
        const auto runtime = runtime_.lock();
        return runtime ? runtime->failure() : std::exception_ptr{};
    }

  private:
    mutable std::mutex mutex_;
    std::weak_ptr<ControllerRuntime> runtime_;
    mutable PublishedState last_;
};

} // namespace playlist::playback
