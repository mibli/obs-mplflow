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
    check(order.committed_count() == 2, "Going backwards does not erase history");
    check(order.next() == 2 && order.next() == 3, "Forward follows history then pending");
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
    check(order.next() == 1, "Commit first item");
    check(order.select(4), "Pending item selectable");
    check(order.current() == 4, "Selected item becomes current");
    check(order.sequence() == std::vector<ItemId>{1, 4, 2, 3}, "Other pending items retained");
    check(order.select(1), "Historical item selectable");
    check(order.next() == 4, "Historical sequence retained");
    check(!order.select(99), "Unknown identity cannot be selected");
}

void removed_items() {
    // Contract: removed history retains positions but is skipped; current identity survives
    // removal.
    PlaybackOrder order(42);
    const std::array<ItemId, 4> ids{1, 2, 3, 4};
    order.reset(ids);
    check(order.next() == 1 && order.next() == 2, "Commit two items");
    const std::array<ItemId, 1> updated{4};
    order.reconcile(updated);
    check(order.current() == 2, "Removed current identity retained until navigation");
    check(!order.previous(), "Removed historical item skipped");
    check(!order.select(1), "Removed item cannot be selected");
    check(!order.position_of(3), "Removed pending item discarded");
    check(order.next() == 4, "Next available candidate selected");
    check(!order.previous(), "Removed prefix skipped");
}

void mode_changes() {
    // Contract: disabling shuffle restores configured order for pending identities only.
    PlaybackOrder order(42);
    const std::array<ItemId, 4> ids{1, 2, 3, 4};
    order.reset(ids, true);
    const auto first = order.next();
    const std::array<ItemId, 4> reordered{4, 3, 2, 1};
    order.reconcile(reordered);
    order.set_shuffle(false);
    std::vector<ItemId> expected{*first};
    for (auto id : reordered) {
        if (id != first) {
            expected.push_back(id);
        }
    }
    check(order.sequence() == expected, "Pending suffix follows latest configuration");
    check(order.current() == first, "Current identity unchanged");
    order.set_shuffle(true);
    check(order.current() == first && order.committed_count() == 1, "Shuffle preserves prefix");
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
        {"Removed identities are skipped without rewriting history", removed_items},
        {"Mode changes affect only pending identities", mode_changes},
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
