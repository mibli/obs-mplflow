#include "core/playback_order.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace playlist {
namespace {

void validate(std::span<const ItemId> ids) {
    std::unordered_set<ItemId> seen;
    for (const auto id : ids) {
        if (id == 0 || !seen.insert(id).second) {
            throw std::invalid_argument("Playback identities must be unique and nonzero");
        }
    }
}

} // namespace

PlaybackOrder::PlaybackOrder(std::mt19937::result_type seed) : random_(seed) {
}

void PlaybackOrder::reset(std::span<const ItemId> ids, bool shuffle) {
    validate(ids);
    configured_.assign(ids.begin(), ids.end());
    sequence_ = configured_;
    cursor_.reset();
    committed_ = 0;
    shuffled_ = shuffle;
    if (shuffled_) {
        std::shuffle(sequence_.begin(), sequence_.end(), random_);
    }
}

bool PlaybackOrder::available(ItemId id) const noexcept {
    return std::find(configured_.begin(), configured_.end(), id) != configured_.end();
}

void PlaybackOrder::reconcile(std::span<const ItemId> ids) {
    validate(ids);
    const std::unordered_set<ItemId> old(configured_.begin(), configured_.end());
    const std::unordered_set<ItemId> incoming(ids.begin(), ids.end());
    const bool added =
        std::any_of(ids.begin(), ids.end(), [&](ItemId id) { return !old.contains(id); });
    configured_.assign(ids.begin(), ids.end());
    if (!shuffled_ || added) {
        rebuild_pending(shuffled_);
    } else {
        // A removal alone does not disturb the surviving shuffled order.
        const auto start = sequence_.begin() + committed_;
        sequence_.erase(std::remove_if(start, sequence_.end(),
                                       [&](ItemId id) { return !incoming.contains(id); }),
                        sequence_.end());
    }
}

void PlaybackOrder::rebuild_pending(bool reshuffle) {
    const std::unordered_set<ItemId> history(sequence_.begin(), sequence_.begin() + committed_);
    sequence_.resize(committed_);
    for (auto id : configured_) {
        if (!history.contains(id)) {
            sequence_.push_back(id);
        }
    }
    if (reshuffle) {
        std::shuffle(sequence_.begin() + committed_, sequence_.end(), random_);
    }
}

void PlaybackOrder::set_shuffle(bool enabled) {
    if (shuffled_ != enabled) {
        shuffled_ = enabled;
        rebuild_pending(enabled);
    }
}

std::optional<ItemId> PlaybackOrder::current() const noexcept {
    return cursor_ ? std::optional<ItemId>{sequence_[*cursor_]} : std::nullopt;
}

std::optional<ItemId> PlaybackOrder::next() noexcept {
    for (auto i = cursor_ ? *cursor_ + 1 : 0; i < sequence_.size(); ++i) {
        if (available(sequence_[i])) {
            cursor_ = i;
            committed_ = std::max(committed_, i + 1);
            return sequence_[i];
        }
    }
    return std::nullopt;
}

std::optional<ItemId> PlaybackOrder::previous() noexcept {
    if (!cursor_) {
        return std::nullopt;
    }
    for (auto i = *cursor_; i > 0; --i) {
        if (available(sequence_[i - 1])) {
            cursor_ = i - 1;
            return sequence_[i - 1];
        }
    }
    return std::nullopt;
}

bool PlaybackOrder::select(ItemId id) {
    const auto position = position_of(id);
    if (!position || !available(id)) {
        return false;
    }
    if (*position >= committed_) {
        // Insert at the frontier, even if the user has navigated backwards into history.
        // The committed history must not be rewritten.
        std::rotate(sequence_.begin() + committed_, sequence_.begin() + *position,
                    sequence_.begin() + *position + 1);
        cursor_ = committed_++;
    } else {
        cursor_ = *position;
    }
    return true;
}

std::optional<std::size_t> PlaybackOrder::position_of(ItemId id) const noexcept {
    const auto it = std::find(sequence_.begin(), sequence_.end(), id);
    if (it == sequence_.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(it - sequence_.begin());
}

const std::vector<ItemId>& PlaybackOrder::sequence() const noexcept {
    return sequence_;
}

std::size_t PlaybackOrder::committed_count() const noexcept {
    return committed_;
}

bool PlaybackOrder::shuffled() const noexcept {
    return shuffled_;
}

} // namespace playlist
