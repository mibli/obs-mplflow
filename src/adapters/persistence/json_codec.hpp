// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/persistence/configuration.hpp"
#include <string_view>

namespace playlist::persistence::json {
// No disk I/O. Malformed, unsupported or invalid documents throw invalid_argument.
[[nodiscard]] std::string serialize(const Configuration& configuration);
[[nodiscard]] Configuration deserialize(std::string_view document);
} // namespace playlist::persistence::json
