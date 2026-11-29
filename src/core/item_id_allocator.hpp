// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/item_id.hpp"

#include <limits>
#include <stdexcept>

namespace playlist {

// One allocator per playlist source. The owner serializes access and persists
// the high-water mark, including IDs consumed by unsuccessful edits.
class ItemIdAllocator final {
  public:
    explicit ItemIdAllocator(ItemId high_water_mark = 0) noexcept
        : high_water_mark_(high_water_mark) {
    }

    [[nodiscard]] ItemId allocate() {
        if (high_water_mark_ == std::numeric_limits<ItemId>::max()) {
            throw std::overflow_error("Occurrence identity space exhausted");
        }
        return ++high_water_mark_;
    }

    [[nodiscard]] ItemId high_water_mark() const noexcept {
        return high_water_mark_;
    }

  private:
    ItemId high_water_mark_;
};

} // namespace playlist
