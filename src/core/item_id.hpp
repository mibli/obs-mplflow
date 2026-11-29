// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>

namespace playlist {
// An occurrence identity, not a path or an array index. Zero is reserved.
using ItemId = std::uint64_t;
} // namespace playlist
