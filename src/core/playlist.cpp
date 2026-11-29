// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/playlist.hpp"

#include <set>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace playlist {

std::string MediaItem::display_name() const {
    if (!metadata.title.empty()) {
        return metadata.title;
    }
    if (const auto* local = std::get_if<LocalFile>(&location)) {
        const auto name = local->path.filename().u8string();
        return std::string(name.begin(), name.end());
    }
    return std::get<RemoteMedia>(location).url;
}

Playlist::Playlist(std::vector<Entry> entries) : entries_(std::move(entries)) {
    std::unordered_set<ItemId> ids;
    const auto add = [&](ItemId id) {
        if (id == 0 || !ids.insert(id).second) {
            throw std::invalid_argument("Playlist IDs must be unique and nonzero");
        }
    };
    for (const auto& entry : entries_) {
        if (const auto* media = std::get_if<MediaItem>(&entry)) {
            add(media->id);
        } else {
            const auto& directory = std::get<DirectoryEntry>(entry);
            add(directory.id);
            std::set<std::filesystem::path> paths;
            for (const auto& child : directory.children) {
                const auto* local = std::get_if<LocalFile>(&child.location);
                if (!local || local->path.empty() || !paths.insert(local->path).second) {
                    throw std::invalid_argument(
                        "Directory children must have unique nonempty local paths");
                }
                add(child.id);
            }
        }
    }
}

std::size_t Playlist::size() const noexcept {
    std::size_t count = 0;
    for (const auto& entry : entries_) {
        if (const auto* directory = std::get_if<DirectoryEntry>(&entry)) {
            count += directory->children.size();
        } else {
            ++count;
        }
    }
    return count;
}

const MediaItem* Playlist::at(std::size_t index) const noexcept {
    for (const auto& entry : entries_) {
        if (const auto* media = std::get_if<MediaItem>(&entry)) {
            if (index == 0) {
                return media;
            }
            --index;
        } else {
            const auto& children = std::get<DirectoryEntry>(entry).children;
            if (index < children.size()) {
                return &children[index];
            }
            index -= children.size();
        }
    }
    return nullptr;
}

std::optional<std::size_t> Playlist::index_of(ItemId id) const noexcept {
    std::size_t index = 0;
    for (const auto& entry : entries_) {
        if (const auto* media = std::get_if<MediaItem>(&entry)) {
            if (media->id == id) {
                return index;
            }
            ++index;
        } else {
            for (const auto& child : std::get<DirectoryEntry>(entry).children) {
                if (child.id == id) {
                    return index;
                }
                ++index;
            }
        }
    }
    return std::nullopt;
}

} // namespace playlist
