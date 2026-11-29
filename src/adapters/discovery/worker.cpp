// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/discovery/worker.hpp"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace playlist::discovery {
namespace {
class Worker final : public Discovery {
  public:
    explicit Worker(Execute execute) : execute_(std::move(execute)) {
        if (!execute_)
            throw std::invalid_argument("Discovery requires executor");
        thread_ = std::thread([this] { run(); });
    }
    ~Worker() override {
        shutdown();
    }
    void set_sink(Sink sink) override {
        std::lock_guard lock(mutex_);
        sink_ = std::move(sink);
    }
    void submit(Request request) override {
        {
            std::lock_guard lock(mutex_);
            if (closed_)
                return;
            // Replace in place to preserve fairness between unrelated IDs.
            const auto it = std::find_if(queue_.begin(), queue_.end(), [&](const auto& pending) {
                return pending.id == request.id;
            });
            if (it == queue_.end())
                queue_.push_back(std::move(request));
            else
                *it = std::move(request);
        }
        wake_.notify_one();
    }
    void cancel(ItemId id) override {
        std::lock_guard lock(mutex_);
        std::erase_if(queue_, [id](const auto& request) { return request.id == id; });
    }
    void shutdown() noexcept override {
        {
            std::lock_guard lock(mutex_);
            closed_ = true;
            queue_.clear();
            sink_ = {};
        }
        wake_.notify_one();
        if (thread_.joinable())
            thread_.join();
    }

  private:
    void run() {
        for (;;) {
            std::optional<Request> request;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [this] { return closed_ || !queue_.empty(); });
                if (closed_)
                    return;
                request.emplace(std::move(queue_.front()));
                queue_.pop_front();
            }
            Outcome outcome;
            try {
                outcome = execute_(*request);
            } catch (const std::exception& e) {
                outcome = Failure{e.what()};
            }
            Sink sink;
            {
                std::lock_guard lock(mutex_);
                if (closed_)
                    return;
                sink = sink_;
            }
            if (sink)
                sink({request->id, request->generation, std::move(outcome)});
        }
    }
    Execute execute_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Request> queue_;
    Sink sink_;
    bool closed_ = false;
    std::thread thread_;
};
} // namespace
std::unique_ptr<Discovery> make_worker(Execute execute) {
    return std::make_unique<Worker>(std::move(execute));
}
} // namespace playlist::discovery
