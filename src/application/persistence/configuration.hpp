// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/playback/playback_controller.hpp"

namespace playlist::persistence {

inline constexpr unsigned schema_version = 1;

// Only source configuration and an optional selection checkpoint. Directory
// children are an identity cache, not a guarantee of current availability.
struct Configuration {
    Snapshot playlist;
    ItemId identity_high_water_mark = 0;
    playback::PlaybackPolicy playback;
    playback::LifecyclePolicy lifecycle;
    playback::PlayerOptions player;
    playback::RefreshPolicy refresh;
    std::optional<ItemId> last_item;
};

// Captures one coherent revision, dropping discovered metadata and runtime state.
[[nodiscard]] Configuration capture(const playback::ControllerSnapshot& state);
// Throws invalid_argument for invalid configuration; never performs filesystem I/O.
void validate(const Configuration& configuration);
[[nodiscard]] std::unique_ptr<playback::PlaybackController> restore(
    const Configuration& configuration, std::unique_ptr<playback::Player> player,
    std::unique_ptr<discovery::Discovery> discovery = {},
    playback::UnverifiedEndPolicy unverified_end_policy = playback::UnverifiedEndPolicy::reject);

} // namespace playlist::persistence
