// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "application/playback/timing.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace playlist::playback {
namespace {
using Duration = std::optional<Milliseconds>;

TimeEstimate unknown() {
    return {EstimateKind::unknown, std::nullopt};
}
TimeEstimate wall_time(long double media, unsigned speed) {
    const auto value = std::ceil(media * 100.0L / speed);
    // Reject unrepresentable totals rather than wrapping chrono's signed rep.
    if (value >= static_cast<long double>(Milliseconds::max().count()) + 1.0L)
        return unknown();
    return {EstimateKind::finite, Milliseconds{static_cast<Milliseconds::rep>(value)}};
}
std::optional<long double> sum(std::span<const Duration> values) {
    long double total = 0;
    for (const auto& value : values) {
        if (!value || *value < Milliseconds::zero())
            return std::nullopt;
        total += value->count();
    }
    return total;
}
} // namespace

PlaybackTiming calculate_timing(const TimingInput& input) {
    if (!input.speed_percent || input.future_speed_percent == 0)
        throw std::invalid_argument("Timing requires nonzero speed");
    PlaybackTiming result;
    if (input.completed) {
        result.session_remaining = wall_time(0, input.speed_percent);
        result.display.session_remaining = result.session_remaining;
        return result;
    }
    if (!input.active)
        return result;
    result.duration = input.status.duration ? input.status.duration : input.fallback_duration;
    if (result.duration && *result.duration < Milliseconds::zero())
        result.duration.reset();
    result.elapsed = input.status.position;
    if (!result.elapsed && input.status.state == PlayerState::loading)
        result.elapsed = Milliseconds::zero();
    if (result.elapsed) {
        *result.elapsed = std::max(*result.elapsed, Milliseconds::zero());
        if (result.duration)
            *result.elapsed = std::min(*result.elapsed, *result.duration);
    }
    if (result.elapsed) {
        // One wall second corresponds to speed * 10 media milliseconds. Sample
        // all display clocks at that boundary, not three independent floors of
        // subsecond values. Keep a reached duration exact; this is not EOF.
        const auto period = Milliseconds{static_cast<Milliseconds::rep>(input.speed_percent) * 10};
        result.display.elapsed = result.duration == result.elapsed
                                     ? result.elapsed
                                     : std::optional{*result.elapsed - *result.elapsed % period};
    }
    result.track_remaining = unknown();
    result.session_remaining = unknown();
    if (input.loop && !input.remaining_completions && !input.cycle.empty()) {
        result.session_remaining = {EstimateKind::unbounded, std::nullopt};
    }
    result.display.track_remaining = result.track_remaining;
    result.display.session_remaining = result.session_remaining;
    if (!result.duration || !result.elapsed)
        return result;
    long double total = (*result.duration - *result.elapsed).count();
    result.track_remaining = wall_time(total, input.speed_percent);
    const long double display_total = (*result.duration - *result.display.elapsed).count();
    result.display.track_remaining = wall_time(display_total, input.speed_percent);
    // Do not turn a representable precise estimate into Unknown solely for display.
    if (result.display.track_remaining.kind != result.track_remaining.kind)
        result.display.track_remaining = result.track_remaining;
    if (result.session_remaining.kind == EstimateKind::unbounded)
        return result;
    // A reduced limit is evaluated at the next EOF, so current always counts.
    auto remaining = input.remaining_completions
                         ? (*input.remaining_completions > 0 ? *input.remaining_completions - 1 : 0)
                         : input.suffix.size();
    const auto take = std::min(remaining, input.suffix.size());
    const auto tail = sum(input.suffix.first(take));
    if (!tail)
        return result;
    const auto current_wall = total * 100.0L / input.speed_percent;
    total = *tail;
    remaining -= take;
    if (input.loop && remaining && !input.cycle.empty()) {
        const auto cycles = remaining / input.cycle.size();
        const auto partial = remaining % input.cycle.size();
        if (cycles) {
            const auto full = sum(input.cycle);
            if (!full)
                return result;
            total += *full * cycles;
        }
        if (partial) {
            // Future shuffled cycles have not been generated. A partial cycle
            // is predictable only when every candidate has the same duration.
            if (input.shuffle &&
                !std::all_of(input.cycle.begin(), input.cycle.end(),
                             [&](const auto& value) { return value == input.cycle.front(); }))
                return result;
            const auto prefix = sum(input.cycle.first(partial));
            if (!prefix)
                return result;
            total += *prefix;
        }
    }
    const auto future_wall =
        total * 100.0L / input.future_speed_percent.value_or(input.speed_percent);
    result.session_remaining = wall_time(current_wall + future_wall, 100);
    result.display.session_remaining =
        wall_time(display_total * 100.0L / input.speed_percent + future_wall, 100);
    if (result.display.session_remaining.kind != result.session_remaining.kind)
        result.display.session_remaining = result.session_remaining;
    return result;
}
} // namespace playlist::playback
