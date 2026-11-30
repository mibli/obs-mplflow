# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.21)
project(ffmpeg_sdk_fixture LANGUAGES NONE)

# Emulate MSVC import-library naming on all test hosts. No compilation or
# claim of ABI compatibility: this only tests the actual SDK search rules.
set(CMAKE_FIND_LIBRARY_PREFIXES "" "lib")
set(CMAKE_FIND_LIBRARY_SUFFIXES ".lib")
include("${PROJECT_ROOT}/cmake/WindowsFFmpeg.cmake")
get_target_property(includes mplflow-ffmpeg-sdk INTERFACE_INCLUDE_DIRECTORIES)
get_target_property(libraries mplflow-ffmpeg-sdk INTERFACE_LINK_LIBRARIES)
file(REAL_PATH "${includes}" actual_include)
file(REAL_PATH "${MPLFLOW_FFMPEG_ROOT}/include" expected_include)
if(NOT actual_include STREQUAL expected_include)
  message(FATAL_ERROR "Headers escaped selected SDK: ${includes}")
endif()
foreach(library IN LISTS libraries)
  get_filename_component(directory "${library}" DIRECTORY)
  file(REAL_PATH "${directory}" actual_directory)
  file(REAL_PATH "${MPLFLOW_FFMPEG_ROOT}/lib" expected_directory)
  if(NOT actual_directory STREQUAL expected_directory)
    message(FATAL_ERROR "Import library escaped selected SDK: ${library}")
  endif()
endforeach()
