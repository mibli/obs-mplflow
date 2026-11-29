# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
project(installation-fixture LANGUAGES CXX)
# Use a minimal module, not a counterfeit libobs SDK. Exercise the exact
# production install rules with no OBS or Qt development dependencies.
add_library(obs-mplflow MODULE fixture.cpp)
set_target_properties(obs-mplflow PROPERTIES PREFIX "")
# The production helper installs the real project's documentation.
set(PROJECT_SOURCE_DIR "${PROJECT_ROOT}")
include("${PROJECT_ROOT}/cmake/InstallObsModule.cmake")
mplflow_install_obs_module(obs-mplflow "${TEST_SDK_VERSION}")
