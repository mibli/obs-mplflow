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

} // namespace playlist::obs
