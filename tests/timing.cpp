#include "application/playback/timing.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace playlist::playback;
using namespace std::chrono_literals;

namespace {
void check(bool condition, std::string_view description) {
    if (!condition)
        throw std::runtime_error(std::string(description));
}

void timing_policy_and_speed() {
    // Contract: finite limits restrict the suffix, future shuffle is not predicted,
    // unlimited looping is unbounded, and speed changes media-to-wall conversion.
    using D = std::optional<Milliseconds>;
    const std::vector<D> suffix{20s, std::nullopt};
    const std::vector<D> cycle{10s, 20s};
    TimingInput input{
        true,  false, {PlayerState::playing, 4s, 10s, true}, {}, 200, suffix, cycle, false,
        false, 2};
    auto t = calculate_timing(input);
    check(t.elapsed == 4s && t.track_remaining.value == 3s && t.session_remaining.value == 13s,
          "Speed and limit exclude unknown tail");
    input.remaining_completions = 3;
    check(calculate_timing(input).session_remaining.kind == EstimateKind::unknown,
          "Unknown included tail");
    input.suffix = {};
    input.loop = true;
    input.remaining_completions.reset();
    check(calculate_timing(input).session_remaining.kind == EstimateKind::unbounded,
          "Unlimited loop");
    input.remaining_completions = 4;
    check(calculate_timing(input).session_remaining.value == 23s, "Sequential partial cycle");
    input.shuffle = true;
    check(calculate_timing(input).session_remaining.kind == EstimateKind::unknown,
          "Unknown future shuffled prefix");
    input.remaining_completions = 3;
    check(calculate_timing(input).session_remaining.value == 18s,
          "Full shuffled cycle has known sum");
    input.remaining_completions = 0;
    check(calculate_timing(input).session_remaining.value == 3s, "Reduced limit waits for EOF");
    input.status.duration = 0ms;
    check(calculate_timing(input).track_remaining.value == 0ms, "Zero is known");
    input.status.duration.reset();
    check(calculate_timing(input).track_remaining.kind == EstimateKind::unknown,
          "Unknown duration is not zero");
    input.status.duration = Milliseconds::max();
    input.speed_percent = 1;
    check(calculate_timing(input).track_remaining.kind == EstimateKind::unknown,
          "Overflow is not wrapped");
}

void timing_clamps_and_cycles() {
    using D = std::optional<Milliseconds>;
    const std::vector<D> cycle{10s, 10s};
    TimingInput input{true, false, {PlayerState::playing, 12s, 10s, true}, {}, 150, {}, cycle, true,
                      true, 2};
    auto t = calculate_timing(input);
    check(t.elapsed == 10s && t.track_remaining.value == 0ms, "Overshoot clamps, not EOF");
    check(t.session_remaining.value == 6667ms,
          "Equal-length shuffled prefix is predictable; round up");
    input.status.position = -2s;
    check(calculate_timing(input).elapsed == 0ms, "Negative positions clamp");
    input.status.position.reset();
    check(calculate_timing(input).track_remaining.kind == EstimateKind::unknown,
          "Missing position while playing stays unknown");
    input.status.state = PlayerState::loading;
    check(calculate_timing(input).elapsed == 0ms, "Initial load starts at zero");
    input.status.duration = -1ms;
    check(!calculate_timing(input).duration, "Negative duration is invalid");
    input.active = false;
    input.completed = true;
    check(calculate_timing(input).session_remaining.value == 0ms,
          "Natural completion reports zero");
    input.completed = false;
    check(calculate_timing(input).session_remaining.kind == EstimateKind::unavailable,
          "No session is unavailable");
}
} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"Speed, completion limits, loop cycles and unknown duration", timing_policy_and_speed},
        {"Clamped positions, equal-length shuffled prefix and inactive states",
         timing_clamps_and_cycles},
    };
    int failures = 0;
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "PASS: " << test.name << '\n';
        } catch (const std::exception& e) {
            ++failures;
            std::cerr << "FAIL: " << test.name << ": " << e.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
