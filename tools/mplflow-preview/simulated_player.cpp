// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "simulated_player.hpp"
#include <algorithm>

namespace playlist::preview {
using namespace playback;
using namespace std::chrono_literals;
SimulatedPlayer::SimulatedPlayer() : thread_([this](std::stop_token stop) { run(stop); }) {
}
SimulatedPlayer::~SimulatedPlayer() {
    thread_.request_stop();
    ready_.notify_all();
    thread_.join();
}
void SimulatedPlayer::set_event_sink(EventSink sink) {
    std::lock_guard lock(mutex_);
    sink_ = std::move(sink);
}
void SimulatedPlayer::publish() {
    if (sink_ && token_)
        sink_({token_, StateChanged{status_}});
}
void SimulatedPlayer::load(LoadRequest request) {
    std::lock_guard lock(mutex_);
    token_ = request.token;
    speed_ = request.options.speed_percent;
    const bool local = std::holds_alternative<LocalFile>(request.location);
    status_ = {PlayerState::playing, 0ms, local ? std::optional<Milliseconds>{180s} : std::nullopt,
               local};
    sampled_ = std::chrono::steady_clock::now();
    base_position_ = 0ms;
    publish();
    ready_.notify_all();
}
void SimulatedPlayer::pause() {
    std::lock_guard lock(mutex_);
    if (status_.state == PlayerState::playing) {
        sample_position();
        status_.state = PlayerState::paused;
        publish();
        ready_.notify_all();
    }
}
void SimulatedPlayer::resume() {
    std::lock_guard lock(mutex_);
    if (status_.state == PlayerState::paused) {
        status_.state = PlayerState::playing;
        base_position_ = status_.position.value_or(0ms);
        sampled_ = std::chrono::steady_clock::now();
        publish();
        ready_.notify_all();
    }
}
void SimulatedPlayer::stop() {
    std::lock_guard lock(mutex_);
    status_ = {PlayerState::stopped, {}, {}, false};
    publish();
    ready_.notify_all();
}
void SimulatedPlayer::seek(Milliseconds position) {
    std::lock_guard lock(mutex_);
    if (!status_.seekable || !status_.duration ||
        (status_.state != PlayerState::playing && status_.state != PlayerState::paused))
        return;
    status_.position = std::clamp(position, 0ms, *status_.duration);
    base_position_ = *status_.position;
    sampled_ = std::chrono::steady_clock::now();
    publish();
}
PlayerStatus SimulatedPlayer::status() const {
    std::lock_guard lock(mutex_);
    return status_;
}
void SimulatedPlayer::sample_position() {
    // Derive position from one anchor instead of repeatedly truncating elapsed
    // milliseconds. The worker's wake cadence does not affect playback speed.
    const auto elapsed =
        std::chrono::duration<long double, std::milli>(std::chrono::steady_clock::now() - sampled_)
            .count();
    const long double next = base_position_.count() + elapsed * speed_ / 100;
    const auto cap = status_.duration.value_or(Milliseconds::max());
    status_.position = next >= static_cast<long double>(cap.count())
                           ? cap
                           : Milliseconds{static_cast<Milliseconds::rep>(next)};
}
void SimulatedPlayer::run(std::stop_token stop) {
    std::unique_lock lock(mutex_);
    while (!stop.stop_requested()) {
        if (!ready_.wait(lock, stop, [this] { return status_.state == PlayerState::playing; }))
            break;
        const auto token = token_;
        ready_.wait_for(lock, stop, 100ms, [this, token] {
            return token_ != token || status_.state != PlayerState::playing;
        });
        if (stop.stop_requested() || token_ != token || status_.state != PlayerState::playing)
            continue;
        sample_position();
        if (status_.duration && status_.position == status_.duration)
            status_.state = PlayerState::ended;
        publish();
    }
}
} // namespace playlist::preview
