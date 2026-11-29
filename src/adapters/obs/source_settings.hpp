// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "adapters/obs/completion_action.hpp"
#include "application/persistence/configuration.hpp"
#include <obs.h>

namespace playlist::obs {

inline constexpr char configuration_key[] = "playlist_state";

// The existing JSON schema is authoritative for playback configuration. Missing or
// empty JSON means a new empty playlist. Host automation is stored separately.
[[nodiscard]] persistence::Configuration read_configuration(obs_data_t* data);
void write_configuration(obs_data_t* data, const playback::ControllerSnapshot& state);
[[nodiscard]] CompletionAction read_completion_action(obs_data_t* data);
void write_completion_action(obs_data_t* data, const CompletionAction& action);

} // namespace playlist::obs
