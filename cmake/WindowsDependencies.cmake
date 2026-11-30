# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/DependencyArchive.cmake")

# OBS 33.0.3 CMakePresets.json: matching x64 Qt and general dependency archives.
# https://github.com/obsproject/obs-studio/blob/33.0.3/CMakePresets.json
# Boost hash: https://archives.boost.io/release/1.89.0/source/boost_1_89_0.tar.bz2.json
set(MPLFLOW_DEPENDENCY_CACHE "${CMAKE_BINARY_DIR}/deps" CACHE PATH
  "Cache for verified Windows dependency archives")
set(MPLFLOW_WINDOWS_QT_ROOT "" CACHE PATH "Compatible local Qt SDK (optional)")
set(MPLFLOW_FFMPEG_ROOT "" CACHE PATH "Compatible local obs-deps SDK (optional)")
set(MPLFLOW_WINDOWS_BOOST_ROOT "" CACHE PATH "Local Boost header tree (optional)")

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
    NOT CMAKE_VS_PLATFORM_NAME STREQUAL "x64")
  message(FATAL_ERROR "Automatic dependencies currently support Visual Studio MSVC x64 on Windows only")
endif()
if(CMAKE_VERSION VERSION_LESS 3.28)
  message(FATAL_ERROR "Automatic Windows dependencies require CMake 3.28+")
endif()

set(_obs_deps_url "https://github.com/obsproject/obs-deps/releases/download/2026-10-23")
set(_obs_general_bundle windows-deps-2026-10-23-x64)
set(_obs_general_hash 7508972a867a0ef68c26cd8bdba61fd999edd0a92fa9eb9585774de9bf51bfbe)
set(_obs_qt_bundle windows-deps-qt6-2026-10-23-x64)
set(_obs_qt_hash 78cd7a138464bb6edcdd3b85fcd63a5a7c69e369629963f3bc395bab74fb3f47)

# Explicit local overrides are intentional: do not silently pick an unrelated
# Qt installation that might have a different ABI from the target OBS.
if(BUILD_PREVIEW OR BUILD_OBS_QT_EDITOR)
  if(NOT MPLFLOW_WINDOWS_QT_ROOT)
    mplflow_dependency_archive(_qt "${MPLFLOW_DEPENDENCY_CACHE}"
      "${_obs_deps_url}/${_obs_qt_bundle}.zip" "${_obs_qt_hash}"
      "lib/cmake/Qt6/Qt6Config.cmake")
  else()
    set(_qt "${MPLFLOW_WINDOWS_QT_ROOT}")
  endif()
  if(NOT EXISTS "${_qt}/lib/cmake/Qt6/Qt6Config.cmake")
    message(FATAL_ERROR "Invalid Qt SDK root: ${_qt}")
  endif()
  list(PREPEND CMAKE_PREFIX_PATH "${_qt}")
  set(Qt6_DIR "${_qt}/lib/cmake/Qt6")
  list(APPEND MPLFLOW_TEST_RUNTIME_PATHS "${_qt}/bin")
  set(MPLFLOW_TEST_QT_PLUGINS "${_qt}/plugins")
endif()

if(BUILD_METADATA_PROVIDER OR BUILD_PREVIEW OR BUILD_OBS_QT_EDITOR OR
    BUILD_OBS_PLAYER OR BUILD_OBS_PLUGIN)
  # The general bundle also supplies dependencies for the OBS Qt and libobs SDKs.
  if(NOT MPLFLOW_FFMPEG_ROOT)
    mplflow_dependency_archive(_ffmpeg "${MPLFLOW_DEPENDENCY_CACHE}"
      "${_obs_deps_url}/${_obs_general_bundle}.zip" "${_obs_general_hash}"
      "include/libavformat/avformat.h")
  else()
    set(_ffmpeg "${MPLFLOW_FFMPEG_ROOT}")
  endif()
  if(NOT EXISTS "${_ffmpeg}/include/libavformat/avformat.h")
    message(FATAL_ERROR "Invalid obs-deps SDK root: ${_ffmpeg}")
  endif()
  list(PREPEND CMAKE_PREFIX_PATH "${_ffmpeg}")
  list(APPEND MPLFLOW_TEST_RUNTIME_PATHS "${_ffmpeg}/bin")
  set(_mplflow_ffmpeg_root "${_ffmpeg}")
endif()

if(BUILD_JSON_CODEC)
  if(NOT MPLFLOW_WINDOWS_BOOST_ROOT)
    mplflow_dependency_archive(_boost "${MPLFLOW_DEPENDENCY_CACHE}"
      "https://archives.boost.io/release/1.89.0/source/boost_1_89_0.tar.bz2"
      85a33fa22621b4f314f8e85e1a5e2a9363d22e4f4992925d4bb3bc631b5a0c7a
      "boost_1_89_0/boost/json/src.hpp")
    set(_boost "${_boost}/boost_1_89_0")
  else()
    set(_boost "${MPLFLOW_WINDOWS_BOOST_ROOT}")
  endif()
  if(NOT EXISTS "${_boost}/boost/json/src.hpp")
    message(FATAL_ERROR "Invalid Boost header root: ${_boost}")
  endif()
  # The codec compiles Boost.JSON's implementation itself; do not build Boost.
  add_library(Boost::headers INTERFACE IMPORTED)
  set_target_properties(Boost::headers PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${_boost}")
endif()
