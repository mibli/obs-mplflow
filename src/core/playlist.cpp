#include "core/playlist.hpp"
#include <stdexcept>
#include <utility>
#include <unordered_set>
namespace playlist {
std::string MediaItem::display_name() const {
    if (!metadata.title.empty()) return metadata.title;
    if (const auto* local = std::get_if<LocalFile>(&location)) {
        auto name = local->path.filename().u8string();
        return std::string(name.begin(), name.end());
    }
    return std::get<RemoteMedia>(location).url;
}
Playlist::Playlist(std::vector<Entry> entries) : entries_(std::move(entries)) {
    std::unordered_set<ItemId> ids;
    auto add = [&](ItemId id) {
        if (id == 0 || !ids.insert(id).second) throw std::invalid_argument("Playlist IDs must be unique and nonzero");
    };
    for (const auto& entry : entries_) {
        if (const auto* media = std::get_if<MediaItem>(&entry)) add(media->id);
        else {
            const auto& directory = std::get<DirectoryEntry>(entry);
            add(directory.id);
            for (const auto& child : directory.children) add(child.id);
        }
    }
}
std::size_t Playlist::size() const noexcept {
    std::size_t n = 0;
    for (const auto& e : entries_) n += std::holds_alternative<MediaItem>(e) ? 1 : std::get<DirectoryEntry>(e).children.size();
    return n;
}
const MediaItem* Playlist::at(std::size_t i) const noexcept {
    for (const auto& e : entries_) {
        if (const auto* m = std::get_if<MediaItem>(&e)) {
            if (i == 0) return m;
            --i;
        } else {
            const auto& children = std::get<DirectoryEntry>(e).children;
            if (i < children.size()) return &children[i];
            i -= children.size();
        }
    }
    return nullptr;
}
std::optional<std::size_t> Playlist::index_of(ItemId id) const noexcept {
    std::size_t i = 0;
    for (const auto& e : entries_) {
        if (const auto* m = std::get_if<MediaItem>(&e)) {
            if (m->id == id) return i;
            ++i;
        } else for (const auto& m : std::get<DirectoryEntry>(e).children) {
            if (m.id == id) return i;
            ++i;
        }
    }
    return std::nullopt;
}
}
