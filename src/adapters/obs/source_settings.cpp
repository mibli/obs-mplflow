// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/obs/source_settings.hpp"
#include "adapters/persistence/json_codec.hpp"

namespace playlist::obs {

persistence::Configuration read_configuration(obs_data_t* data) {
    const std::string saved = obs_data_get_string(data, configuration_key);
    if (!saved.empty())
        return persistence::json::deserialize(saved);

    persistence::Configuration config;
    config.playlist = std::make_shared<const Playlist>();
    return config;
}

void write_configuration(obs_data_t* data, const playback::ControllerSnapshot& state) {
    // Serialize first: an invalid snapshot must not erase the previous checkpoint.
    const auto json = persistence::json::serialize(persistence::capture(state));
    obs_data_set_string(data, configuration_key, json.c_str());
}

CompletionAction read_completion_action(obs_data_t* data) {
    return {obs_data_get_string(data, "playlist_completion_target"),
            obs_data_get_bool(data, "playlist_completion_accept_unverified")};
}

void write_completion_action(obs_data_t* data, const CompletionAction& action) {
    obs_data_set_string(data, "playlist_completion_target", action.target_scene.c_str());
    obs_data_set_bool(data, "playlist_completion_accept_unverified", action.accept_unverified);
}

} // namespace playlist::obs
