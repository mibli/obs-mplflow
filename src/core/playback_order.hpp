// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/item_id.hpp"

#include <cstddef>
#include <optional>
#include <random>
#include <span>
#include <vector>

namespace playlist {

// A value-type traversal for one session. No media ownership or internal locking.
// A controller must serialize writes and publish this together with its playlist revision.
class PlaybackOrder final {
  public:
    explicit PlaybackOrder(std::mt19937::result_type seed = std::random_device{}());

    // Start a new session. The first call to next() selects the first item.
    void reset(std::span<const ItemId> ids, bool shuffle = false);

    // Sequential mode follows configuration; only a detached current cursor is retained.
    // Shuffled mode preserves the committed prefix and incorporates additions.
    // In shuffled mode, a changed membership reshuffles only the pending suffix.
    void reconcile(std::span<const ItemId> ids);
    // A changed mode resets history but retains the current identity.
    void set_shuffle(bool enabled);

    [[nodiscard]] std::optional<ItemId> current() const noexcept;
    [[nodiscard]] std::optional<ItemId> next() noexcept;
    [[nodiscard]] std::optional<ItemId> previous() noexcept;
    // Sequential selection moves the cursor only. In shuffle mode, pending selection
    // commits the selected ID at the frontier.
    [[nodiscard]] bool select(ItemId id);

    // Explicit user jump: release and reshuffle history after the selected item.
    // Ordinary previous/next and internal selection retain committed history.
    [[nodiscard]] bool jump(ItemId id);

    // Zero-based internal traversal position, including shuffled historical slots
    // or a single detached sequential cursor.
    [[nodiscard]] std::optional<std::size_t> position_of(ItemId id) const noexcept;
    [[nodiscard]] const std::vector<ItemId>& sequence() const noexcept;
    // Always zero in sequential mode.
    [[nodiscard]] std::size_t committed_count() const noexcept;
    [[nodiscard]] bool shuffled() const noexcept;

  private:
    void rebuild_pending(bool reshuffle);
    void rebuild_sequential();
    void select_sequential(std::size_t position) noexcept;
    [[nodiscard]] bool available(ItemId id) const noexcept;

    std::vector<ItemId> configured_;
    std::vector<ItemId> sequence_;
    std::optional<std::size_t> cursor_;
    std::size_t committed_ = 0;
    bool shuffled_ = false;
    std::mt19937 random_;
};

} // namespace playlist
