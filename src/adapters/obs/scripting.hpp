// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/playback/controller_runtime.hpp"
#include <obs.h>

namespace playlist::obs {

inline constexpr char snapshot_procedure[] = "mplflow_get_snapshot";
inline constexpr char snapshot_signal[] = "mplflow_snapshot_changed";

// Register the read-only procedure on one source and the shared notification on
// the global handler. The caller must retain a strong source reference for every
// procedure invocation. Its runtime remains source-owned.
void register_snapshot_procedure(obs_source_t* source, playback::ControllerRuntime& runtime);
[[nodiscard]] bool register_snapshot_signal();

// Sample observed state changes on the parent video thread. This is intentionally
// coalesced, unlike the FIFO of accepted session completion facts.
class SnapshotNotifier final {
  public:
    void publish(obs_source_t* source, const playback::PublishedState& snapshot,
                 bool runtime_failed);

  private:
    playback::PublishedState previous_;
    bool previous_failed_ = false;
};

} // namespace playlist::obs
