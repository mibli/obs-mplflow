// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "application/playback/player.hpp"

#include <type_traits>

using namespace playlist::playback;

// Contract: the application port is abstract, safely destroyed polymorphically,
// and events carry owned payloads suitable for queued delivery.
static_assert(std::is_abstract_v<Player>);
static_assert(std::has_virtual_destructor_v<Player>);
static_assert(std::is_move_constructible_v<PlayerEvent>);
static_assert(std::is_copy_constructible_v<LoadRequest>);

int main() {
}
