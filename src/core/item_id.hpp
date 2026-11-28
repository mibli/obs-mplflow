#pragma once

#include <cstdint>

namespace playlist {
// An occurrence identity, not a path or an array index. Zero is reserved.
using ItemId = std::uint64_t;
} // namespace playlist
