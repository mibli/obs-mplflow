#pragma once

#include "application/playback/controller_runtime.hpp"

namespace playlist::playback {

// A detachable, non-owning capability for an editor that may outlive its source.
// The owner must detach before destroying the runtime. No call holds the gate
// across I/O, UI callbacks, or a wait for a future publication.
class RuntimeAccess final {
  public:
    explicit RuntimeAccess(ControllerRuntime& runtime) : runtime_(&runtime) {
    }

    void detach() {
        std::lock_guard lock(mutex_);
        if (runtime_) {
            last_ = runtime_->snapshot();
            runtime_ = nullptr;
        }
    }

    [[nodiscard]] bool connected() const {
        std::lock_guard lock(mutex_);
        return runtime_ != nullptr;
    }

    [[nodiscard]] PublishedState snapshot() const {
        std::lock_guard lock(mutex_);
        return runtime_ ? runtime_->snapshot() : last_;
    }

    [[nodiscard]] bool post(Command command) {
        std::lock_guard lock(mutex_);
        return runtime_ && runtime_->post(std::move(command));
    }

    [[nodiscard]] std::optional<std::uint64_t> post_fence() {
        std::lock_guard lock(mutex_);
        return runtime_ ? runtime_->post_fence() : std::nullopt;
    }

    [[nodiscard]] std::exception_ptr failure() const {
        std::lock_guard lock(mutex_);
        return runtime_ ? runtime_->failure() : std::exception_ptr{};
    }

  private:
    mutable std::mutex mutex_;
    ControllerRuntime* runtime_;
    PublishedState last_;
};

} // namespace playlist::playback
