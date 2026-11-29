// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/playlist.hpp"

#include <functional>
#include <span>

namespace playlist {

// The caller owns identity allocation and serializes edits. New IDs must never
// be recycled during a traversal, even if an earlier occurrence was removed.
using AllocateId = std::function<ItemId()>;

// Pure snapshot transformations. No filesystem access or publication occurs here.
// Invalid targets/positions throw; the input snapshot is never modified.
namespace edit {

[[nodiscard]] Playlist insert(const Playlist& playlist, std::size_t position, Entry entry);
[[nodiscard]] Playlist remove(const Playlist& playlist, ItemId entry_id);
[[nodiscard]] Playlist move(const Playlist& playlist, ItemId entry_id, std::size_t position);

// A changed locator denotes a new occurrence. The replacement ID is supplied by
// the caller; an unchanged locator is a no-op. Directory changes clear children.
[[nodiscard]] Playlist configure_media(const Playlist& playlist, ItemId entry_id,
                                       ItemId replacement_id, Location location);
[[nodiscard]] Playlist configure_directory(const Playlist& playlist, ItemId entry_id,
                                           ItemId replacement_id, std::filesystem::path path,
                                           std::optional<bool> recursive = std::nullopt);

// Changing scan options preserves the directory and cached children until a scan succeeds.
[[nodiscard]] Playlist set_directory_recursive(const Playlist& playlist, ItemId directory_id,
                                               bool recursive);

// A successful scan supplies paths in resolver-defined order. Retained paths
// keep their identities and metadata. Failed scans must not call this operation.
[[nodiscard]] Playlist refresh_directory(const Playlist& playlist, ItemId directory_id,
                                         std::span<const std::filesystem::path> paths,
                                         const AllocateId& allocate_id);

[[nodiscard]] Playlist update_metadata(const Playlist& playlist, ItemId media_id,
                                       Metadata metadata);

} // namespace edit
} // namespace playlist
