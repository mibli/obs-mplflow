#include "adapters/obs/source_settings.hpp"
#include "adapters/persistence/json_codec.hpp"
#include "core/item_id_allocator.hpp"

#include <limits>
#include <stdexcept>

namespace playlist::obs {
namespace {
constexpr char files_key[] = "files";
constexpr char shuffle_key[] = "shuffle";
constexpr char loop_key[] = "loop";
constexpr char limit_key[] = "item_limit";
} // namespace

persistence::Configuration read_configuration(obs_data_t* data) {
    const std::string saved = obs_data_get_string(data, configuration_key);
    if (!saved.empty())
        return persistence::json::deserialize(saved);

    persistence::Configuration config;
    ItemIdAllocator allocator;
    std::vector<Entry> entries;
    using ArrayRef = std::unique_ptr<obs_data_array_t, decltype(&obs_data_array_release)>;
    using DataRef = std::unique_ptr<obs_data_t, decltype(&obs_data_release)>;
    const ArrayRef files{obs_data_get_array(data, files_key), obs_data_array_release};
    if (files) {
        for (size_t i = 0; i < obs_data_array_count(files.get()); ++i) {
            const DataRef item{obs_data_array_item(files.get(), i), obs_data_release};
            if (!item)
                throw std::invalid_argument("Invalid legacy OBS file list item");
            const std::string path = obs_data_get_string(item.get(), "value");
            entries.emplace_back(
                MediaItem{allocator.allocate(),
                          LocalFile{std::filesystem::path(std::u8string(path.begin(), path.end()))},
                          {}});
        }
    }
    const auto limit = obs_data_get_int(data, limit_key);
    if (limit < 0 || static_cast<unsigned long long>(limit) > std::numeric_limits<size_t>::max())
        throw std::invalid_argument("Invalid legacy OBS completion limit");
    config.playlist = std::make_shared<const Playlist>(std::move(entries));
    config.identity_high_water_mark = allocator.high_water_mark();
    config.playback = {obs_data_get_bool(data, shuffle_key), obs_data_get_bool(data, loop_key),
                       limit ? std::optional<size_t>{static_cast<size_t>(limit)} : std::nullopt};
    persistence::validate(config);
    return config;
}

void write_configuration(obs_data_t* data, const playback::ControllerSnapshot& state) {
    // Serialize first: an invalid snapshot must not erase the previous checkpoint.
    const auto json = persistence::json::serialize(persistence::capture(state));
    obs_data_set_string(data, configuration_key, json.c_str());
    for (const auto* key : {files_key, shuffle_key, loop_key, limit_key})
        obs_data_unset_user_value(data, key);
}

} // namespace playlist::obs
