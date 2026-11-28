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

    // Preserve the committed prefix, discard removed pending IDs, and incorporate additions.
    // In shuffled mode, a changed membership reshuffles only the pending suffix.
    void reconcile(std::span<const ItemId> ids);
    void set_shuffle(bool enabled);

    [[nodiscard]] std::optional<ItemId> current() const noexcept;
    [[nodiscard]] std::optional<ItemId> next() noexcept;
    [[nodiscard]] std::optional<ItemId> previous() noexcept;
    // Historical selection moves the cursor; pending selection commits that ID at the frontier.
    [[nodiscard]] bool select(ItemId id);

    // Zero-based traversal position, including retained historical slots.
    [[nodiscard]] std::optional<std::size_t> position_of(ItemId id) const noexcept;
    [[nodiscard]] const std::vector<ItemId>& sequence() const noexcept;
    [[nodiscard]] std::size_t committed_count() const noexcept;
    [[nodiscard]] bool shuffled() const noexcept;

  private:
    void rebuild_pending(bool reshuffle);
    [[nodiscard]] bool available(ItemId id) const noexcept;

    std::vector<ItemId> configured_;
    std::vector<ItemId> sequence_;
    std::optional<std::size_t> cursor_;
    std::size_t committed_ = 0;
    bool shuffled_ = false;
    std::mt19937 random_;
};

} // namespace playlist
