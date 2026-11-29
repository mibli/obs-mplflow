// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

namespace playlist::filesystem {

struct ScanOptions {
    bool recursive = false;
    // ASCII lowercase extensions including the dot; empty means all regular files.
    std::vector<std::string> extensions = {
        ".mp3", ".wav", ".flac", ".ogg", ".opus", ".m4a",  ".aac", ".mp4", ".mkv",  ".webm",
        ".mov", ".avi", ".m4v",  ".wma", ".wmv",  ".aiff", ".m4b", ".ts",  ".mpeg", ".mpg"};
};

struct ScanSuccess {
    std::vector<std::filesystem::path> paths;
};

struct ScanFailure {
    std::filesystem::path path;
    std::error_code error;
};

using ScanResult = std::variant<ScanSuccess, ScanFailure>;

// Synchronous I/O. Call from a worker, not the UI or playback thread.
// Canonical root, absolute child paths; sorted by generic UTF-8 bytes.
// Explicit root aliases are resolved; discovered symlinks are skipped.
// A scan error discards all partial results.
[[nodiscard]] ScanResult scan_directory(const std::filesystem::path& directory,
                                        const ScanOptions& options = {});

} // namespace playlist::filesystem
