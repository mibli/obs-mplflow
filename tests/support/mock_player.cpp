// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "support/mock_player.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace playlist::playback::testing {

void MockPlayer::set_event_sink(EventSink sink) {
    sink_ = std::move(sink);
}

void MockPlayer::notify(PlayerEventData data) {
    if (sink_ && request_) {
        sink_(PlayerEvent{request_->token, std::move(data)});
    }
}

void MockPlayer::change_state(PlayerState state) {
    status_.state = state;
    notify(StateChanged{status_});
}

void MockPlayer::load(LoadRequest request) {
    request_ = std::move(request);
    status_ = {};
    pause_on_ready_ = false;
    change_state(PlayerState::loading);
}

void MockPlayer::pause() {
    if (status_.state == PlayerState::loading) {
        pause_on_ready_ = true;
    } else if (status_.state == PlayerState::playing) {
        change_state(PlayerState::paused);
    }
}

void MockPlayer::resume() {
    if (status_.state == PlayerState::loading) {
        pause_on_ready_ = false;
    } else if (status_.state == PlayerState::paused) {
        change_state(PlayerState::playing);
    }
}

void MockPlayer::stop() {
    if (!request_ || status_.state == PlayerState::stopped) {
        return;
    }
    pause_on_ready_ = false;
    status_.position.reset();
    status_.seekable = false;
    change_state(PlayerState::stopped);
}

void MockPlayer::seek(Milliseconds position) {
    if (!status_.seekable ||
        (status_.state != PlayerState::playing && status_.state != PlayerState::paused)) {
        return;
    }
    position = std::max(position, Milliseconds::zero());
    if (status_.duration) {
        position = std::min(position, *status_.duration);
    }
    status_.position = position;
    notify(StateChanged{status_});
}

PlayerStatus MockPlayer::status() const {
    return status_;
}

void MockPlayer::ready(std::optional<Milliseconds> duration, bool seekable) {
    if (duration && *duration < Milliseconds::zero()) {
        throw std::invalid_argument("Negative mock duration");
    }
    if (status_.state != PlayerState::loading) {
        return;
    }
    status_.duration = duration;
    status_.position = Milliseconds::zero();
    status_.seekable = seekable;
    change_state(pause_on_ready_ ? PlayerState::paused : PlayerState::playing);
}

void MockPlayer::advance(Milliseconds elapsed) {
    if (elapsed < Milliseconds::zero()) {
        throw std::invalid_argument("Negative mock advancement");
    }
    if (status_.state != PlayerState::playing || !status_.position) {
        return;
    }
    const auto ceiling = status_.duration.value_or(Milliseconds::max());
    status_.position = *status_.position + std::min(elapsed, ceiling - *status_.position);
    notify(StateChanged{status_});
}

void MockPlayer::finish() {
    if (status_.state != PlayerState::playing) {
        return;
    }
    if (status_.duration) {
        status_.position = status_.duration;
    }
    status_.seekable = false;
    change_state(PlayerState::ended);
}

void MockPlayer::fail(std::string message) {
    if (status_.state != PlayerState::loading && status_.state != PlayerState::playing &&
        status_.state != PlayerState::paused) {
        return;
    }
    status_.seekable = false;
    status_.state = PlayerState::failed;
    notify(PlaybackFailed{std::move(message)});
    notify(StateChanged{status_});
}

void MockPlayer::discover_metadata(Metadata metadata) {
    if (status_.state == PlayerState::loading || status_.state == PlayerState::playing ||
        status_.state == PlayerState::paused) {
        notify(MetadataDiscovered{std::move(metadata)});
    }
}

void MockPlayer::deliver_delayed(PlayerEvent event) {
    if (sink_) {
        sink_(std::move(event));
    }
}

const std::optional<LoadRequest>& MockPlayer::request() const noexcept {
    return request_;
}

} // namespace playlist::playback::testing
