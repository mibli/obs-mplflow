// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

// Compile the bundled-header implementation exactly once, separately from
// our codec. See the CMake GNU/LTO boundary for this third-party code.
#include <boost/json/src.hpp>
