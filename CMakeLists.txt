# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
project(obs-mplflow VERSION 0.2.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Build options and toolchain settings
# ------------------------------------
option(MPLFLOW_FETCH_DEPENDENCIES "Acquire pinned Windows build dependencies" OFF)
option(BUILD_PREVIEW "Build standalone Qt preview" ON)
option(BUILD_METADATA_PROVIDER "Build FFmpeg metadata adapter" ON)
option(BUILD_JSON_CODEC "Build JSON configuration codec" ON)
option(BUILD_OBS_PLAYER "Build the isolated OBS playback adapter" OFF)
option(BUILD_OBS_PLUGIN "Build the loadable MPLFlow OBS module" OFF)
option(BUILD_OBS_QT_EDITOR "Enable OBS frontend Qt playlist editor" OFF)
option(MPLFLOW_QT_MODEL_TESTER "Enable Qt Test model invariant checks in Qt contracts" ON)
option(OBS_ACCEPT_UNVERIFIED_ENDS "Accept ambiguous OBS ends after decoded output" OFF)

if(BUILD_OBS_QT_EDITOR AND NOT BUILD_OBS_PLUGIN)
  message(FATAL_ERROR "BUILD_OBS_QT_EDITOR requires BUILD_OBS_PLUGIN")
endif()
if(BUILD_OBS_PLUGIN AND NOT BUILD_JSON_CODEC)
  message(FATAL_ERROR "BUILD_OBS_PLUGIN requires BUILD_JSON_CODEC for source persistence")
endif()

if(BUILD_OBS_PLUGIN)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# Source files and narrow UTF-8 literals use UTF-8 on all toolchains.
if(MSVC)
  add_compile_options(/utf-8)
  # The real OBS SDK can include Windows headers; keep std::min/max usable.
  add_compile_definitions(NOMINMAX)
endif()

find_package(Threads REQUIRED)
include(CTest)

if(MPLFLOW_FETCH_DEPENDENCIES)
  include(cmake/WindowsDependencies.cmake)
  if(BUILD_OBS_PLAYER OR BUILD_OBS_PLUGIN)
    include(cmake/WindowsObsSdk.cmake)
  endif()
endif()

# Portable domain and application libraries
# -----------------------------------------

add_library(playlist-core STATIC
  src/core/playlist.cpp
  src/core/playback_order.cpp
  src/core/playlist_editor.cpp)
target_include_directories(playlist-core PUBLIC src)

add_library(playlist-player-port INTERFACE)
target_link_libraries(playlist-player-port INTERFACE playlist-core)

add_library(playlist-application STATIC
  src/application/playback/playback_controller.cpp
  src/application/playback/controller_runtime.cpp
  src/application/playback/timing.cpp)
target_link_libraries(playlist-application
  PUBLIC playlist-player-port
  PRIVATE Threads::Threads)

add_library(playlist-persistence STATIC src/application/persistence/configuration.cpp)
target_link_libraries(playlist-persistence PUBLIC playlist-application)

# Platform adapters
# -----------------

add_library(playlist-filesystem STATIC src/adapters/filesystem/directory_resolver.cpp)
target_include_directories(playlist-filesystem PUBLIC src)

if(BUILD_METADATA_PROVIDER)
  if(WIN32)
    include(cmake/WindowsFFmpeg.cmake)
    set(_ffmpeg_target mplflow-ffmpeg-sdk)
  else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavutil)
    set(_ffmpeg_target PkgConfig::FFMPEG)
  endif()
  add_library(playlist-ffmpeg STATIC src/adapters/ffmpeg/metadata_provider.cpp)
  target_link_libraries(playlist-ffmpeg PUBLIC playlist-core PRIVATE ${_ffmpeg_target})
endif()

if(BUILD_JSON_CODEC)
  if(NOT TARGET Boost::headers)
    find_package(Boost 1.75 REQUIRED CONFIG)
  endif()
  add_library(playlist-json-codec STATIC
    src/adapters/persistence/json_codec.cpp
    src/adapters/persistence/boost_json.cpp)
  # GCC can diagnose Boost.JSON array relocation incorrectly during LTO.
  # Keep the third-party implementation out of cross-TU optimization, without
  # disabling diagnostics or LTO for our own codec or any other code.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(src/adapters/persistence/boost_json.cpp
      PROPERTIES COMPILE_OPTIONS "-fno-lto")
  endif()
  target_link_libraries(playlist-json-codec PUBLIC playlist-persistence PRIVATE Boost::headers)
  # Both libraries can request MSVC autolinking, even in a header-only build.
  target_compile_definitions(playlist-json-codec PRIVATE BOOST_JSON_NO_LIB BOOST_CONTAINER_NO_LIB)
endif()

add_library(playlist-discovery-worker STATIC
  src/adapters/discovery/worker.cpp
  src/adapters/discovery/default_worker.cpp)
target_link_libraries(playlist-discovery-worker
  PUBLIC playlist-core
  PRIVATE playlist-filesystem Threads::Threads)
if(BUILD_METADATA_PROVIDER)
  target_link_libraries(playlist-discovery-worker PRIVATE playlist-ffmpeg)
  target_compile_definitions(playlist-discovery-worker PRIVATE PLAYLIST_HAVE_METADATA)
endif()

if(BUILD_OBS_PLAYER OR BUILD_OBS_PLUGIN)
  if(NOT TARGET OBS::libobs)
    find_package(libobs CONFIG REQUIRED)
  endif()
  add_library(playlist-obs-player STATIC
    src/adapters/obs/obs_player.cpp
    src/adapters/obs/obs_output.cpp)
  target_link_libraries(playlist-obs-player
    PUBLIC playlist-player-port
    PRIVATE OBS::libobs Threads::Threads)
  set_target_properties(playlist-obs-player PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

if(BUILD_PREVIEW OR BUILD_OBS_QT_EDITOR)
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
  add_library(playlist-qt STATIC
    src/adapters/qt/playlist_model.cpp
    src/adapters/qt/playlist_window.cpp)
  target_link_libraries(playlist-qt PUBLIC playlist-application Qt6::Widgets)
endif()

# Composition roots and standalone tools
# --------------------------------------

if(BUILD_OBS_PLUGIN)
  add_library(obs-mplflow MODULE
    src/adapters/obs/obs_source.cpp
    src/adapters/obs/source_settings.cpp
    src/adapters/obs/scripting.cpp)
  target_link_libraries(obs-mplflow
    PRIVATE
      playlist-obs-player
      playlist-json-codec
      playlist-discovery-worker
      OBS::libobs
      Threads::Threads)
  set_target_properties(obs-mplflow PROPERTIES PREFIX "")
  if(OBS_ACCEPT_UNVERIFIED_ENDS)
    target_compile_definitions(obs-mplflow PRIVATE PLAYLIST_OBS_ACCEPT_UNVERIFIED_ENDS)
  endif()
endif()

if(BUILD_OBS_QT_EDITOR)
  if(NOT TARGET OBS::obs-frontend-api AND NOT TARGET OBS::frontend-api)
    find_package(obs-frontend-api CONFIG REQUIRED)
  endif()
  # OBS 33 uses frontend-api; older installed SDKs export obs-frontend-api.
  if(TARGET OBS::frontend-api)
    set(_obs_frontend_target OBS::frontend-api)
  else()
    set(_obs_frontend_target OBS::obs-frontend-api)
  endif()
  target_sources(obs-mplflow PRIVATE src/adapters/obs/obs_frontend.cpp)
  target_link_libraries(obs-mplflow PRIVATE playlist-qt ${_obs_frontend_target})
  target_compile_definitions(obs-mplflow PRIVATE PLAYLIST_OBS_QT_EDITOR)
endif()

if(BUILD_PREVIEW OR BUILD_TESTING)
  add_library(playlist-simulated-player tools/mplflow-preview/simulated_player.cpp)
  target_link_libraries(playlist-simulated-player
    PUBLIC playlist-player-port
    PRIVATE Threads::Threads)
endif()

if(BUILD_PREVIEW)
  add_executable(mplflow-preview tools/mplflow-preview/main.cpp)
  target_link_libraries(mplflow-preview
    PRIVATE playlist-qt playlist-persistence playlist-discovery-worker playlist-simulated-player)
  if(BUILD_JSON_CODEC)
    target_link_libraries(mplflow-preview PRIVATE playlist-json-codec)
    target_compile_definitions(mplflow-preview PRIVATE PLAYLIST_HAVE_JSON)
  endif()
endif()

# Installation and verification
# -----------------------------

if(BUILD_OBS_PLUGIN)
  include(cmake/InstallObsModule.cmake)
  mplflow_install_obs_module(obs-mplflow "${libobs_VERSION}")
endif()

if(BUILD_TESTING)
  include(cmake/Testing.cmake)
endif()
