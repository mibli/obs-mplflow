// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

// A real shared module is sufficient to verify CMake staging, not OBS ABI.
extern "C"
#ifdef _WIN32
__declspec(dllexport)
#endif
int installation_fixture() {
    return 0;
}
