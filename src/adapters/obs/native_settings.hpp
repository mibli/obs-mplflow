#pragma once

#include "application/playback/playback_controller.hpp"

namespace playlist::obs {

// Temporary native OBS file-list editor. Match duplicate paths in occurrence
// order; retain existing identities for surviving occurrences, allocate new
// identities only through the controller. No filesystem access.
[[nodiscard]] std::vector<playback::Command>
plan_local_files(const Playlist& current, const std::vector<std::filesystem::path>& desired);

} // namespace playlist::obs
