// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <stdexcept>

namespace playlist::test {

// Synthetic locators only: no filesystem access, working-directory dependency,
// or normalization of the supplied relative components.
inline std::filesystem::path absolute_path(const std::filesystem::path& relative) {
    if (relative.has_root_path()) {
        throw std::invalid_argument("Test path must be relative");
    }
#ifdef _WIN32
    return std::filesystem::path{"C:/"} / relative;
#else
    return std::filesystem::path{"/"} / relative;
#endif
}

} // namespace playlist::test
