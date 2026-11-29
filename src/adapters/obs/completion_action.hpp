// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/playback/playback_controller.hpp"
#include <string_view>

namespace playlist::obs {

// Host-only configuration, stored separately from playlist_state. Empty target
// disables automation. Scene UUIDs survive rename; names are only presentation.
struct CompletionAction {
    std::string target_scene;
    bool accept_unverified = false;
    bool operator==(const CompletionAction&) const = default;

    [[nodiscard]] bool enabled() const noexcept {
        return !target_scene.empty();
    }
};

inline constexpr char completion_signal[] = "mplflow_session_completed";
inline constexpr char completion_signal_decl[] =
    "void mplflow_session_completed(ptr source, string final_token, string reason, "
    "string completed_items, string unverified_completed_items, bool source_active, "
    "bool streaming_established, bool current)";

[[nodiscard]] inline bool current_completion(const playback::SessionCompleted& event,
                                             const playback::ControllerSnapshot& state) {
    return state.session == playback::SessionState::completed && state.last_completion == event;
}

// Independent automation decision. Never infer completion from an estimated time
// or a terminal snapshot alone. The caller also checks live source/scene refs.
[[nodiscard]] inline bool should_switch_scene(const CompletionAction& action,
                                              const playback::SessionCompleted& event,
                                              const playback::ControllerSnapshot& state,
                                              std::string_view program_scene) {
    return action.enabled() && !program_scene.empty() && action.target_scene != program_scene &&
           event.source_active && state.source_active && current_completion(event, state) &&
           (action.accept_unverified || event.unverified_completed_items == 0);
}

} // namespace playlist::obs
