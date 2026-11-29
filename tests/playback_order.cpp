// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/playback_order.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace playlist;

namespace {

void check(bool condition, std::string_view description) {
    if (!condition) {
        throw std::runtime_error(std::string(description));
    }
}

void sequential_navigation() {
    // Contract: navigation follows configured order and does not wrap at either boundary.
    PlaybackOrder order(42);
    const std::array<ItemId, 3> ids{1, 2, 3};
    order.reset(ids);
    check(!order.current(), "Reset leaves cursor unselected");
    check(!order.previous(), "No previous item before start");
    check(order.next() == 1, "First next selects first item");
    check(!order.previous(), "First item has no predecessor");
    check(order.next() == 2, "Next advances");
    check(order.previous() == 1, "Previous follows established order");
    check(order.committed_count() == 0, "Sequential mode does not commit history");
    check(order.next() == 2 && order.next() == 3, "Forward follows configured order");
    check(!order.next() && order.current() == 3, "End leaves cursor at last item");
}

void shuffled_refresh() {
    // Contract: additions reshuffle only the pending suffix and never duplicate identities.
    PlaybackOrder order(42);
    const std::array<ItemId, 5> ids{1, 2, 3, 4, 5};
    order.reset(ids, true);
    const auto first = order.next();
    const auto second = order.next();
    check(first && second, "Two items committed");
    check(order.previous() == first, "Cursor can revisit history");
    const std::array<ItemId, 7> updated{1, 2, 3, 4, 5, 6, 7};
    order.reconcile(updated);
    check(order.sequence()[0] == first && order.sequence()[1] == second,
          "Committed prefix preserved despite cursor moving backwards");
    auto sorted = order.sequence();
    std::sort(sorted.begin(), sorted.end());
    check(std::equal(sorted.begin(), sorted.end(), updated.begin(), updated.end()),
          "Every identity appears exactly once");
    check(order.next() == second, "Next follows retained history");
}

void pending_selection() {
    // Contract: explicit selection commits a pending item without discarding other candidates.
    PlaybackOrder order(42);
    const std::array<ItemId, 4> ids{1, 2, 3, 4};
    order.reset(ids);
    check(order.next() == 1, "Select first item");
    order.set_shuffle(true);
    check(order.select(4), "Pending item selectable");
    check(order.current() == 4, "Selected item becomes current");
    check(order.sequence()[0] == 1 && order.sequence()[1] == 4 && order.sequence().size() == 4,
          "Other pending items retained");
    check(order.select(1), "Historical item selectable");
    check(order.next() == 4, "Historical sequence retained");
    check(!order.select(99), "Unknown identity cannot be selected");
}

void manual_jump_releases_future_history() {
    // Contract: explicit historical selection keeps the prefix through the target,
    // releases later committed items, and reshuffles only the remaining candidates.
    PlaybackOrder order(42);
    const std::array<ItemId, 8> ids{1, 2, 3, 4, 5, 6, 7, 8};
    order.reset(ids, true);
    for (int i = 0; i < 5; ++i)
        check(order.next().has_value(), "Commit initial history");
    const auto before = order.sequence();
    check(order.previous() == before[3] && order.committed_count() == 5,
          "Ordinary previous retains history");
    check(order.jump(before[1]) && order.current() == before[1], "Jump to favorite");
    check(order.committed_count() == 2 && order.sequence()[0] == before[0] &&
              order.sequence()[1] == before[1],
          "Keep only history through target");
    auto sorted = order.sequence();
    std::sort(sorted.begin(), sorted.end());
    check(sorted == std::vector<ItemId>(ids.begin(), ids.end()), "Every candidate retained once");
    const auto after = order.sequence();
    check(!order.jump(99) && order.sequence() == after, "Invalid jump leaves permutation alone");
    check(order.previous() == before[0] && order.next() == before[1], "Prefix remains navigable");
    check(order.jump(after.back()) && order.committed_count() == 3,
          "Pending selection promotes at existing frontier");
}

void removed_items() {
    // Contract: removed shuffled history retains positions but is skipped; current identity
    // survives removal.
    PlaybackOrder order(42);
    const std::array<ItemId, 4> ids{1, 2, 3, 4};
    order.reset(ids);
    check(order.next() == 1, "Select first item");
    order.set_shuffle(true);
    check(order.select(2), "Commit second shuffled item");
    const std::array<ItemId, 1> updated{4};
    order.reconcile(updated);
    check(order.current() == 2, "Removed current identity retained until navigation");
    check(!order.previous(), "Removed historical item skipped");
    check(!order.select(1), "Removed item cannot be selected");
    check(!order.position_of(3), "Removed pending item discarded");
    check(order.next() == 4, "Next available candidate selected");
    check(!order.previous(), "Removed prefix skipped");
}

void sequential_selection_and_edits() {
    // Contract: selection and reordering never promote sequential media into a history prefix.
    PlaybackOrder order(42);
    const std::array<ItemId, 5> ids{1, 2, 3, 4, 5};
    order.reset(ids);
    check(order.select(4) && order.current() == 4, "Select a later occurrence");
    check(order.sequence() == std::vector<ItemId>{1, 2, 3, 4, 5},
          "Selection does not rewrite configured order");
    check(order.previous() == 3 && order.next() == 4 && order.next() == 5,
          "Navigation follows configured neighbors");
    const std::array<ItemId, 5> reordered{5, 2, 4, 3, 1};
    order.reconcile(reordered);
    check(order.current() == 5 && order.next() == 2, "Reorder updates current neighbors");
    const std::array<ItemId, 4> removed{5, 4, 3, 1};
    order.reconcile(removed);
    check(order.current() == 2 && order.next() == 4, "Detached cursor preserves next slot");
    check(order.sequence() == std::vector<ItemId>{5, 4, 3, 1} && order.previous() == 5,
          "Detached marker retired on navigation");
    check(order.committed_count() == 0, "No committed prefix in sequential mode");
}

void mode_changes() {
    // Contract: changing mode discards old history, not the current identity.
    PlaybackOrder order(42);
    const std::array<ItemId, 4> ids{1, 2, 3, 4};
    order.reset(ids, true);
    check(order.next().has_value(), "First shuffled item");
    const auto current = order.next();
    const std::array<ItemId, 4> reordered{4, 3, 2, 1};
    order.reconcile(reordered);
    order.set_shuffle(false);
    check(order.sequence() == std::vector<ItemId>(reordered.begin(), reordered.end()),
          "Entire sequential order follows latest configuration");
    check(order.current() == current && order.committed_count() == 0,
          "Current identity unchanged; history discarded");
    order.set_shuffle(true);
    check(order.current() == current && order.sequence().front() == current &&
              order.committed_count() == 1,
          "New permutation commits only current occurrence");
    auto sorted = order.sequence();
    std::sort(sorted.begin(), sorted.end());
    check(sorted == std::vector<ItemId>(ids.begin(), ids.end()), "Every item is eligible again");
    // Mode changes also work when the decoder is playing a removed occurrence.
    std::vector<ItemId> remaining;
    for (const auto id : ids) {
        if (id != current)
            remaining.push_back(id);
    }
    order.reconcile(remaining);
    order.set_shuffle(false);
    check(order.current() == current, "Detached current survives disabling shuffle");
    order.set_shuffle(true);
    check(order.current() == current && order.next().has_value(),
          "Detached current survives enabling shuffle and can advance");
}

void empty_and_invalid() {
    // Contract: empty sequences are safe, invalid identity lists are rejected before mutation.
    PlaybackOrder order(42);
    order.reset({});
    check(!order.next() && !order.previous() && !order.current(), "Empty navigation is safe");
    const std::array<ItemId, 2> ids{1, 2};
    order.reset(ids);
    for (const auto invalid : {std::array<ItemId, 2>{1, 1}, std::array<ItemId, 2>{1, 0}}) {
        bool rejected = false;
        try {
            order.reconcile(invalid);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "Invalid identities rejected");
        check(order.sequence() == std::vector<ItemId>{1, 2}, "Valid state preserved");
    }
}

void unchanged_shuffle() {
    // Contract: metadata-only revisions and configuration reordering do not reshuffle an active
    // permutation.
    PlaybackOrder order(42);
    const std::array<ItemId, 4> ids{1, 2, 3, 4};
    order.reset(ids, true);
    const auto before = order.sequence();
    order.reconcile(ids);
    const std::array<ItemId, 4> reordered{4, 3, 2, 1};
    order.reconcile(reordered);
    check(order.sequence() == before, "Existing permutation remains unchanged");
}

} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"Sequential navigation preserves history and boundaries", sequential_navigation},
        {"Shuffle refresh preserves history and unique candidates", shuffled_refresh},
        {"Manual selection promotes pending items without dropping others", pending_selection},
        {"Explicit historical jump releases future committed items",
         manual_jump_releases_future_history},
        {"Removed identities are skipped without rewriting history", removed_items},
        {"Sequential selection and edits preserve configured order",
         sequential_selection_and_edits},
        {"Mode changes reset history but preserve current identity", mode_changes},
        {"Empty and invalid identity lists are handled safely", empty_and_invalid},
        {"Unchanged shuffled membership preserves the permutation", unchanged_shuffle},
    };
    int failures = 0;
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "PASS: " << test.name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL: " << test.name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
