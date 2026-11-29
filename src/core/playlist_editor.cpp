// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/playlist_editor.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace playlist::edit {
namespace {

ItemId id_of(const Entry& entry) {
    return std::visit([](const auto& value) { return value.id; }, entry);
}

std::size_t entry_index(const std::vector<Entry>& entries, ItemId id) {
    const auto it = std::find_if(entries.begin(), entries.end(),
                                 [id](const Entry& entry) { return id_of(entry) == id; });
    if (it == entries.end()) {
        throw std::invalid_argument("Expected a configured entry ID");
    }
    return static_cast<std::size_t>(it - entries.begin());
}

bool same_location(const Location& a, const Location& b) {
    if (const auto* local = std::get_if<LocalFile>(&a)) {
        const auto* other = std::get_if<LocalFile>(&b);
        return other && local->path == other->path;
    }
    const auto* other = std::get_if<RemoteMedia>(&b);
    return other && std::get<RemoteMedia>(a).url == other->url;
}

std::unordered_set<ItemId> all_ids(const Playlist& playlist) {
    std::unordered_set<ItemId> ids;
    for (const auto& entry : playlist.entries()) {
        ids.insert(id_of(entry));
        if (const auto* directory = std::get_if<DirectoryEntry>(&entry)) {
            for (const auto& child : directory->children) {
                ids.insert(child.id);
            }
        }
    }
    return ids;
}

void require_fresh_id(const Playlist& playlist, ItemId id) {
    if (id == 0 || all_ids(playlist).contains(id)) {
        throw std::invalid_argument("Replacement ID must be fresh and nonzero");
    }
}

} // namespace

Playlist insert(const Playlist& playlist, std::size_t position, Entry entry) {
    auto entries = playlist.entries();
    if (position > entries.size()) {
        throw std::out_of_range("Insertion position is outside configured entries");
    }
    entries.insert(entries.begin() + static_cast<std::ptrdiff_t>(position), std::move(entry));
    return Playlist(std::move(entries));
}

Playlist remove(const Playlist& playlist, ItemId entry_id) {
    auto entries = playlist.entries();
    const auto index = entry_index(entries, entry_id);
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
    return Playlist(std::move(entries));
}

Playlist move(const Playlist& playlist, ItemId entry_id, std::size_t position) {
    auto entries = playlist.entries();
    const auto index = entry_index(entries, entry_id);
    if (position >= entries.size()) {
        throw std::out_of_range("Move destination is outside configured entries");
    }
    auto entry = std::move(entries[index]);
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
    entries.insert(entries.begin() + static_cast<std::ptrdiff_t>(position), std::move(entry));
    return Playlist(std::move(entries));
}

Playlist configure_media(const Playlist& playlist, ItemId entry_id, ItemId replacement_id,
                         Location location) {
    auto entries = playlist.entries();
    auto* media = std::get_if<MediaItem>(&entries[entry_index(entries, entry_id)]);
    if (!media) {
        throw std::invalid_argument("Expected a standalone media entry");
    }
    if (same_location(media->location, location)) {
        return playlist;
    }
    require_fresh_id(playlist, replacement_id);
    *media = MediaItem{replacement_id, std::move(location), {}};
    return Playlist(std::move(entries));
}

Playlist configure_directory(const Playlist& playlist, ItemId entry_id, ItemId replacement_id,
                             std::filesystem::path path, std::optional<bool> recursive) {
    auto entries = playlist.entries();
    auto* directory = std::get_if<DirectoryEntry>(&entries[entry_index(entries, entry_id)]);
    if (!directory) {
        throw std::invalid_argument("Expected a directory entry");
    }
    if (directory->path == path) {
        if (recursive && *recursive != directory->recursive) {
            directory->recursive = *recursive;
            return Playlist(std::move(entries));
        }
        return playlist;
    }
    require_fresh_id(playlist, replacement_id);
    *directory = DirectoryEntry{
        replacement_id, std::move(path), {}, recursive.value_or(directory->recursive)};
    return Playlist(std::move(entries));
}

Playlist set_directory_recursive(const Playlist& playlist, ItemId directory_id, bool recursive) {
    auto entries = playlist.entries();
    auto* directory = std::get_if<DirectoryEntry>(&entries[entry_index(entries, directory_id)]);
    if (!directory) {
        throw std::invalid_argument("Expected a directory entry");
    }
    directory->recursive = recursive;
    return Playlist(std::move(entries));
}

Playlist refresh_directory(const Playlist& playlist, ItemId directory_id,
                           std::span<const std::filesystem::path> paths,
                           const AllocateId& allocate_id) {
    auto entries = playlist.entries();
    auto* directory = std::get_if<DirectoryEntry>(&entries[entry_index(entries, directory_id)]);
    if (!directory) {
        throw std::invalid_argument("Expected a directory entry");
    }
    std::map<std::filesystem::path, const MediaItem*> previous;
    for (const auto& child : directory->children) {
        const auto* file = std::get_if<LocalFile>(&child.location);
        if (!file || !previous.emplace(file->path, &child).second) {
            throw std::invalid_argument("Directory children must be unique local paths");
        }
    }
    // Reject malformed scan results before allocating identities.
    std::set<std::filesystem::path> seen;
    for (const auto& path : paths) {
        if (path.empty() || !seen.insert(path).second) {
            throw std::invalid_argument("Scan must contain unique nonempty paths");
        }
    }
    auto used = all_ids(playlist);
    std::vector<MediaItem> children;
    children.reserve(paths.size());
    for (const auto& path : paths) {
        const auto existing = previous.find(path);
        if (existing != previous.end()) {
            children.push_back(*existing->second);
        } else {
            const auto id = allocate_id();
            if (id == 0 || !used.insert(id).second) {
                throw std::invalid_argument("Allocator returned a non-fresh ID");
            }
            children.push_back(MediaItem{id, LocalFile{path}, {}});
        }
    }
    directory->children = std::move(children);
    return Playlist(std::move(entries));
}

Playlist update_metadata(const Playlist& playlist, ItemId media_id, Metadata metadata) {
    auto entries = playlist.entries();
    for (auto& entry : entries) {
        if (auto* media = std::get_if<MediaItem>(&entry)) {
            if (media->id == media_id) {
                media->metadata = std::move(metadata);
                return Playlist(std::move(entries));
            }
        } else {
            for (auto& child : std::get<DirectoryEntry>(entry).children) {
                if (child.id == media_id) {
                    child.metadata = std::move(metadata);
                    return Playlist(std::move(entries));
                }
            }
        }
    }
    throw std::invalid_argument("Expected an existing playable media ID");
}

} // namespace playlist::edit
