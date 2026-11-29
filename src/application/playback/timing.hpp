// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/playback/player.hpp"
#include <span>

namespace playlist::playback {

// Finite estimates are conditional on natural completion, unchanged policy and
// membership, and exclude loading time or pauses. Unbounded means no planned end.
enum class EstimateKind { unavailable, finite, unknown, unbounded };
struct TimeEstimate {
    EstimateKind kind = EstimateKind::unavailable;
    std::optional<Milliseconds> value;
};
// Display-only sample at a common whole wall-second boundary of the current
// media timeline. Never use these values for seeking, EOF, or session accounting.
struct TimingDisplay {
    std::optional<Milliseconds> elapsed;
    TimeEstimate track_remaining;
    TimeEstimate session_remaining;
};
struct PlaybackTiming {
    // Elapsed and duration are media timeline values; remaining values are wall time.
    std::optional<Milliseconds> elapsed;
    std::optional<Milliseconds> duration;
    TimeEstimate track_remaining;
    TimeEstimate session_remaining;
    TimingDisplay display;
};
// All input durations are media timeline values. The controller supplies the
// effective suffix (after current), and the configured durations for future cycles.
// The current load counts even if remaining_completions is zero after a policy edit.
struct TimingInput {
    bool active;
    bool completed;
    PlayerStatus status;
    std::optional<Milliseconds> fallback_duration;
    unsigned speed_percent;
    std::span<const std::optional<Milliseconds>> suffix;
    std::span<const std::optional<Milliseconds>> cycle;
    bool loop;
    bool shuffle;
    std::optional<std::size_t> remaining_completions;
    // Future loads may use a different configured speed.
    std::optional<unsigned> future_speed_percent = std::nullopt;
};
[[nodiscard]] PlaybackTiming calculate_timing(const TimingInput& input);

} // namespace playlist::playback
