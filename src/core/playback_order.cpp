// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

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
    if (!shuffled_) {
        rebuild_sequential();
    } else if (added) {
        rebuild_pending(true);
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

void PlaybackOrder::rebuild_sequential() {
    const auto selected = current();
    // If the current occurrence disappeared, retain just that cursor as a
    // temporary gap after the surviving predecessors, not as playback history.
    std::size_t gap = 0;
    if (selected && !available(*selected)) {
        const std::unordered_set<ItemId> surviving(configured_.begin(), configured_.end());
        for (std::size_t i = 0; i < *cursor_; ++i) {
            if (surviving.contains(sequence_[i]))
                ++gap;
        }
    }
    sequence_ = configured_;
    cursor_.reset();
    committed_ = 0;
    if (!selected)
        return;
    cursor_ = position_of(*selected);
    if (!cursor_) {
        sequence_.insert(sequence_.begin() + gap, *selected);
        cursor_ = gap;
    }
}

void PlaybackOrder::set_shuffle(bool enabled) {
    if (shuffled_ == enabled)
        return;
    const auto selected = current();
    shuffled_ = enabled;
    if (!enabled) {
        rebuild_sequential();
        return;
    }
    // A mode change starts a new permutation, retaining only the current
    // occurrence (even when detached), not the preceding sequential history.
    sequence_ = configured_;
    cursor_.reset();
    committed_ = 0;
    if (selected) {
        std::erase(sequence_, *selected);
        sequence_.insert(sequence_.begin(), *selected);
        cursor_ = 0;
        committed_ = 1;
    }
    std::shuffle(sequence_.begin() + committed_, sequence_.end(), random_);
}

void PlaybackOrder::select_sequential(std::size_t position) noexcept {
    if (cursor_ && !available(sequence_[*cursor_])) {
        const auto detached = *cursor_;
        sequence_.erase(sequence_.begin() + detached);
        if (detached < position)
            --position;
    }
    cursor_ = position;
}

std::optional<ItemId> PlaybackOrder::current() const noexcept {
    return cursor_ ? std::optional<ItemId>{sequence_[*cursor_]} : std::nullopt;
}

std::optional<ItemId> PlaybackOrder::next() noexcept {
    for (auto i = cursor_ ? *cursor_ + 1 : 0; i < sequence_.size(); ++i) {
        if (available(sequence_[i])) {
            const auto id = sequence_[i];
            if (shuffled_) {
                cursor_ = i;
                committed_ = std::max(committed_, i + 1);
            } else {
                select_sequential(i);
            }
            return id;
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
            const auto id = sequence_[i - 1];
            if (shuffled_)
                cursor_ = i - 1;
            else
                select_sequential(i - 1);
            return id;
        }
    }
    return std::nullopt;
}

bool PlaybackOrder::select(ItemId id) {
    const auto position = position_of(id);
    if (!position || !available(id)) {
        return false;
    }
    if (!shuffled_) {
        select_sequential(*position);
    } else if (*position >= committed_) {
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

bool PlaybackOrder::jump(ItemId id) {
    if (!select(id))
        return false;
    if (shuffled_ && *cursor_ + 1 < committed_) {
        committed_ = *cursor_ + 1;
        rebuild_pending(true);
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
