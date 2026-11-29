#include "adapters/obs/native_settings.hpp"

#include <algorithm>
#include <stdexcept>

namespace playlist::obs {
using namespace playback;

std::vector<Command> plan_local_files(const Playlist& current,
                                      const std::vector<std::filesystem::path>& desired) {
    struct Occurrence {
        ItemId id;
        std::filesystem::path path;
        bool used = false;
    };
    std::vector<Occurrence> old;
    std::vector<std::optional<ItemId>> order;
    for (const auto& entry : current.entries()) {
        const auto* media = std::get_if<MediaItem>(&entry);
        const auto* local = media ? std::get_if<LocalFile>(&media->location) : nullptr;
        if (!local)
            throw std::invalid_argument("Native OBS smoke editor supports local files only");
        old.push_back({media->id, local->path});
        order.push_back(media->id);
    }
    std::vector<Command> commands;
    // Build the desired prefix before removing obsolete occurrences. A nonempty
    // replacement must not temporarily empty the controller's playlist.
    for (size_t i = 0; i < desired.size(); ++i) {
        const auto& path = desired[i];
        if (!path.is_absolute() || path.native().find(std::filesystem::path::value_type{}) !=
                                       std::filesystem::path::string_type::npos)
            throw std::invalid_argument("Native OBS file paths must be absolute, without NUL");
        const auto match = std::find_if(old.begin(), old.end(), [&](const Occurrence& item) {
            return !item.used && item.path == path;
        });
        if (match == old.end()) {
            commands.push_back(EditCommand{InsertMedia{i, LocalFile{path}}});
            order.insert(order.begin() + static_cast<std::ptrdiff_t>(i), std::nullopt);
        } else {
            match->used = true;
            const auto from = std::find(order.begin(), order.end(), match->id);
            if (static_cast<size_t>(from - order.begin()) != i) {
                commands.push_back(EditCommand{MoveEntry{match->id, i}});
                order.erase(from);
                order.insert(order.begin() + static_cast<std::ptrdiff_t>(i), match->id);
            }
        }
    }
    for (const auto& item : old) {
        if (!item.used)
            commands.push_back(EditCommand{RemoveEntry{item.id}});
    }
    return commands;
}

} // namespace playlist::obs
