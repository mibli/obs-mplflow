// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "core/item_id.hpp"
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace playlist {
struct LocalFile {
    std::filesystem::path path;
};
struct RemoteMedia {
    std::string url;
};
using Location = std::variant<LocalFile, RemoteMedia>;
struct Metadata {
    std::string title, artist, license, copyright;
    std::optional<std::chrono::milliseconds> duration;
};
struct MediaItem {
    ItemId id;
    Location location;
    Metadata metadata;
    [[nodiscard]] std::string display_name() const;
};
struct DirectoryEntry {
    ItemId id;
    std::filesystem::path path;
    std::vector<MediaItem> children;
    bool recursive = false;
};
using Entry = std::variant<MediaItem, DirectoryEntry>;

// Immutable after construction. References are valid while this snapshot lives.
class Playlist final {
  public:
    explicit Playlist(std::vector<Entry> entries = {});
    [[nodiscard]] const std::vector<Entry>& entries() const noexcept {
        return entries_;
    }
    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] const MediaItem* at(std::size_t index) const noexcept;
    [[nodiscard]] std::optional<std::size_t> index_of(ItemId id) const noexcept;

  private:
    std::vector<Entry> entries_;
};
using Snapshot = std::shared_ptr<const Playlist>;
} // namespace playlist
