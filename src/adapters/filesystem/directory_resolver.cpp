// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/filesystem/directory_resolver.hpp"

#include <algorithm>

namespace playlist::filesystem {
namespace fs = std::filesystem;
namespace {

bool accepts(const fs::path& path, const ScanOptions& options) {
    if (options.extensions.empty()) {
        return true;
    }
    auto extension = path.extension().u8string();
    std::string ascii;
    for (auto c : extension) {
        if (c > 127) {
            return false;
        }
        ascii.push_back(static_cast<char>(c >= u8'A' && c <= u8'Z' ? c + 32 : c));
    }
    return std::find(options.extensions.begin(), options.extensions.end(), ascii) !=
           options.extensions.end();
}

} // namespace

ScanResult scan_directory(const fs::path& directory, const ScanOptions& options) {
    std::error_code error;
    if (directory.empty()) {
        return ScanFailure{directory, std::make_error_code(std::errc::invalid_argument)};
    }
    // Resolve only the configured root. Discovered symlink entries are not
    // followed, and all returned paths share a consistent absolute root.
    const auto root = fs::canonical(directory, error);
    if (error) {
        return ScanFailure{directory, error};
    }
    ScanSuccess result;
    std::vector<fs::path> pending{root};
    while (!pending.empty()) {
        const auto current = std::move(pending.back());
        pending.pop_back();
        fs::directory_iterator it(current, error);
        if (error) {
            return ScanFailure{current, error};
        }
        const fs::directory_iterator end;
        while (it != end) {
            const auto path = it->path();
            const auto status = it->symlink_status(error);
            if (error) {
                return ScanFailure{path, error};
            }
            if (fs::is_regular_file(status) && accepts(path, options)) {
                result.paths.push_back(path.lexically_normal());
            } else if (options.recursive && fs::is_directory(status)) {
                pending.push_back(path);
            }
            it.increment(error);
            if (error) {
                return ScanFailure{current, error};
            }
        }
    }
    std::sort(result.paths.begin(), result.paths.end(), [](const auto& left, const auto& right) {
        return left.generic_u8string() < right.generic_u8string();
    });
    return result;
}

} // namespace playlist::filesystem
