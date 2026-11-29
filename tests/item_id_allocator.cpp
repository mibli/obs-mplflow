// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/item_id_allocator.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

using namespace playlist;

namespace {
void check(bool condition, std::string_view description) {
    if (!condition) {
        throw std::runtime_error(std::string(description));
    }
}

void monotonic_ids() {
    // Contract: IDs start at one, increase, and consumed IDs are never reclaimed.
    ItemIdAllocator allocator;
    check(allocator.high_water_mark() == 0, "Fresh allocator has no issued IDs");
    check(allocator.allocate() == 1, "First ID is nonzero");
    check(allocator.allocate() == 2, "Second ID increases");
    check(allocator.high_water_mark() == 2, "Consumed ID is recorded");
    check(allocator.allocate() == 3, "Discarded ID is not reused");
}

void independent_sources() {
    // Contract: each source owns its allocator; allocation never affects another source.
    ItemIdAllocator first;
    ItemIdAllocator second;
    check(first.allocate() == 1, "First source starts at one");
    check(first.allocate() == 2, "First source advances independently");
    check(second.allocate() == 1, "Second source starts at one");
}

void restoration() {
    // Contract: restoring the saved high-water mark does not reuse removed IDs.
    ItemIdAllocator original(41);
    check(original.allocate() == 42, "Allocate before saving");
    ItemIdAllocator restored(original.high_water_mark());
    check(restored.allocate() == 43, "Restored allocation continues above saved mark");
}

void exhaustion() {
    // Contract: exhausting the integer space fails explicitly and never wraps to zero.
    constexpr auto maximum = std::numeric_limits<ItemId>::max();
    ItemIdAllocator allocator(maximum - 1);
    check(allocator.allocate() == maximum, "Final representable ID is usable");
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool rejected = false;
        try {
            (void)allocator.allocate();
        } catch (const std::overflow_error&) {
            rejected = true;
        }
        check(rejected, "Exhausted allocator rejects allocation");
        check(allocator.high_water_mark() == maximum, "High-water mark remains unchanged");
    }
}
} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {{"IDs increase without reuse", monotonic_ids},
                          {"Source allocators are independent", independent_sources},
                          {"Restoration continues above saved high-water mark", restoration},
                          {"Exhaustion never wraps", exhaustion}};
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
