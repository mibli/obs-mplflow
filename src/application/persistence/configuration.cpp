// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "application/persistence/configuration.hpp"

#include <stdexcept>

namespace playlist::persistence {
namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}
void validate_path(const std::filesystem::path& path) {
    require(path.is_absolute() && path.native().find(std::filesystem::path::value_type{}) ==
                                      std::filesystem::path::string_type::npos,
            "Local paths must be absolute and contain no NUL");
}
Snapshot without_metadata(const Playlist& playlist) {
    auto entries = playlist.entries();
    for (auto& entry : entries) {
        if (auto* media = std::get_if<MediaItem>(&entry)) {
            media->metadata = {};
        } else {
            for (auto& child : std::get<DirectoryEntry>(entry).children) {
                child.metadata = {};
            }
        }
    }
    return std::make_shared<const Playlist>(std::move(entries));
}
} // namespace

void validate(const Configuration& configuration) {
    require(bool(configuration.playlist), "Missing playlist");
    require(configuration.playback.item_limit != 0, "Item limit must be positive");
    require(configuration.player.speed_percent != 0, "Speed must be positive");
    using namespace playback;
    switch (configuration.lifecycle.visibility) {
    case VisibilityBehavior::continue_playback:
    case VisibilityBehavior::pause_and_reactivate:
    case VisibilityBehavior::stop_and_reactivate:
    case VisibilityBehavior::stop_when_inactive:
        break;
    default:
        throw std::invalid_argument("Invalid visibility policy");
    }
    switch (configuration.lifecycle.reactivation) {
    case ReactivationBehavior::first_item:
    case ReactivationBehavior::current_item:
    case ReactivationBehavior::next_item:
    case ReactivationBehavior::resume_item:
        break;
    default:
        throw std::invalid_argument("Invalid reactivation policy");
    }
    const auto validate_id = [&](ItemId id) {
        require(id != 0 && id <= configuration.identity_high_water_mark,
                "Identity outside saved high-water mark");
    };
    const auto validate_media = [&](const MediaItem& media) {
        validate_id(media.id);
        if (const auto* local = std::get_if<LocalFile>(&media.location)) {
            validate_path(local->path);
        } else {
            const auto& url = std::get<RemoteMedia>(media.location).url;
            require(!url.empty() && url.find('\0') == std::string::npos, "Invalid remote locator");
        }
    };
    for (const auto& entry : configuration.playlist->entries()) {
        if (const auto* media = std::get_if<MediaItem>(&entry)) {
            validate_media(*media);
        } else {
            const auto& directory = std::get<DirectoryEntry>(entry);
            validate_id(directory.id);
            validate_path(directory.path);
            for (const auto& child : directory.children) {
                validate_media(child);
            }
        }
    }
    require(!configuration.last_item || configuration.playlist->index_of(*configuration.last_item),
            "Checkpoint must reference a playable occurrence");
}

Configuration capture(const playback::ControllerSnapshot& state) {
    require(bool(state.playlist), "Missing playlist");
    Configuration configuration{
        without_metadata(*state.playlist),
        state.identity_high_water_mark,
        state.policy,
        state.lifecycle,
        state.player_options,
        state.refresh_policy,
        state.current && state.playlist->index_of(*state.current) ? state.current : std::nullopt};
    validate(configuration);
    return configuration;
}

std::unique_ptr<playback::PlaybackController>
restore(const Configuration& configuration, std::unique_ptr<playback::Player> player,
        std::unique_ptr<discovery::Discovery> discovery,
        playback::UnverifiedEndPolicy unverified_end_policy) {
    validate(configuration);
    // Even callers constructing a Configuration directly cannot restore metadata.
    return std::make_unique<playback::PlaybackController>(
        without_metadata(*configuration.playlist), std::move(player), configuration.player,
        configuration.identity_high_water_mark, configuration.playback, configuration.lifecycle,
        std::move(discovery), configuration.refresh, configuration.last_item,
        unverified_end_policy);
}
} // namespace playlist::persistence
