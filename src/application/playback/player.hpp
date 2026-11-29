// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/playlist.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <variant>

namespace playlist::playback {

using Milliseconds = std::chrono::milliseconds;
// Identifies a load attempt, not a playlist occurrence. Never reuse within a
// player instance, including when restarting or replaying the same item.
using PlaybackToken = std::uint64_t;

struct PlayerOptions {
    bool hardware_decoding = false;
    bool close_when_inactive = false;
    unsigned speed_percent = 100;
    bool operator==(const PlayerOptions&) const = default;
};

struct LoadRequest {
    PlaybackToken token;
    Location location;
    PlayerOptions options;
};

enum class PlayerState { idle, loading, playing, paused, stopped, ended, failed, ended_unverified };

struct PlayerStatus {
    PlayerState state = PlayerState::idle;
    std::optional<Milliseconds> position;
    std::optional<Milliseconds> duration;
    bool seekable = false;
};

struct StateChanged {
    PlayerStatus status;
};
struct MetadataDiscovered {
    Metadata metadata;
};
struct PlaybackFailed {
    std::string message;
};
using PlayerEventData = std::variant<StateChanged, MetadataDiscovered, PlaybackFailed>;

struct PlayerEvent {
    PlaybackToken token;
    PlayerEventData data;
};

using EventSink = std::function<void(PlayerEvent)>;

// Application port: a single media decoder, not a playlist engine.
// Calls are serialized by the owner. Events may arrive synchronously or on
// backend threads; the sink must enqueue them without reentering the player.
// Each event carries the token of the load that produced it, even after stop
// or replacement. The controller discards obsolete events. StateChanged with
// ended denotes backend-confirmed natural EOF only. ended_unverified denotes
// termination after output evidence when EOF cannot be distinguished from failure.
// Neither end state denotes manual stop. The application decides whether to
// accept an unverified end; it is not an authoritative natural EOF.
// PlaybackFailed is the diagnostic terminal event. If the backend also emits a
// failed StateChanged, deliver the diagnostic first; either alone is terminal.
// Positions and durations are media timeline values, not wall-clock time.
// Backends emit token-tagged StateChanged snapshots for position changes,
// including seeks, so published timing can update without querying the decoder.
// The backend owns any synchronization needed to implement its own operations.
class Player {
  public:
    virtual ~Player() = default;

    // Install before loading. An empty sink detaches notifications. Detaching
    // must quiesce in-flight sink calls before returning; do not detach from
    // inside the sink. Destruction must likewise quiesce all callbacks.
    virtual void set_event_sink(EventSink sink) = 0;

    // Replaces the previous load and starts playback when ready. The backend
    // reports operational failures through PlaybackFailed, not exceptions.
    virtual void load(LoadRequest request) = 0;
    virtual void pause() = 0;
    virtual void resume() = 0;
    virtual void stop() = 0;
    virtual void seek(Milliseconds position) = 0;

    // A coherent snapshot for the current load, without waiting on I/O.
    [[nodiscard]] virtual PlayerStatus status() const = 0;
};

} // namespace playlist::playback
