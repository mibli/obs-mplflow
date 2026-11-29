#pragma once

#include "application/persistence/configuration.hpp"
#include <obs.h>

namespace playlist::obs {

inline constexpr char configuration_key[] = "playlist_state";

// The existing JSON schema is the only authoritative setting. Missing or
// empty JSON means a new empty playlist. Other source fields are untouched.
[[nodiscard]] persistence::Configuration read_configuration(obs_data_t* data);
void write_configuration(obs_data_t* data, const playback::ControllerSnapshot& state);

} // namespace playlist::obs
