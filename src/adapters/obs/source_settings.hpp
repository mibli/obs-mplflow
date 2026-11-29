#pragma once

#include "application/persistence/configuration.hpp"
#include <obs.h>

namespace playlist::obs {

inline constexpr char configuration_key[] = "playlist_state";

// The existing JSON schema is the only authoritative setting. Legacy v24
// native fields are read once only when no checkpoint exists.
[[nodiscard]] persistence::Configuration read_configuration(obs_data_t* data);
void write_configuration(obs_data_t* data, const playback::ControllerSnapshot& state);

} // namespace playlist::obs
