# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

# Included from the root after all production targets are declared.
# Keep tests in the root build directory, including existing fixture paths.

# Test support and portable domain contracts
# ------------------------------------------

add_library(playlist-mock-player tests/support/mock_player.cpp)
target_include_directories(playlist-mock-player PUBLIC tests)
target_link_libraries(playlist-mock-player PUBLIC playlist-player-port)

add_executable(item-id-allocator-tests tests/item_id_allocator.cpp)
target_link_libraries(item-id-allocator-tests PRIVATE playlist-core)
add_test(NAME item-id-allocator-tests COMMAND item-id-allocator-tests)

add_executable(player-interface-tests tests/player_interface.cpp)
target_link_libraries(player-interface-tests PRIVATE playlist-player-port)
add_test(NAME player-interface-tests COMMAND player-interface-tests)

add_executable(playlist-tests tests/playlist.cpp)
target_link_libraries(playlist-tests PRIVATE playlist-core)
add_test(NAME playlist-tests COMMAND playlist-tests)

add_executable(playback-order-tests tests/playback_order.cpp)
target_link_libraries(playback-order-tests PRIVATE playlist-core)
add_test(NAME playback-order-tests COMMAND playback-order-tests)

add_executable(playlist-editor-tests tests/playlist_editor.cpp)
target_link_libraries(playlist-editor-tests PRIVATE playlist-core)
add_test(NAME playlist-editor-tests COMMAND playlist-editor-tests)

# Application, persistence and playback contracts
# -----------------------------------------------

add_executable(persistence-tests tests/persistence.cpp)
target_link_libraries(persistence-tests PRIVATE playlist-persistence playlist-mock-player)
if(BUILD_JSON_CODEC)
  target_link_libraries(persistence-tests PRIVATE playlist-json-codec)
  target_compile_definitions(persistence-tests PRIVATE PLAYLIST_HAVE_JSON)
endif()
add_test(NAME persistence-tests COMMAND persistence-tests)

add_executable(timing-tests tests/timing.cpp)
target_link_libraries(timing-tests PRIVATE playlist-application)
add_test(NAME timing-tests COMMAND timing-tests)

add_executable(playback-controller-tests tests/playback_controller.cpp)
target_link_libraries(playback-controller-tests
  PRIVATE playlist-application playlist-mock-player Threads::Threads)
add_test(NAME playback-controller-tests COMMAND playback-controller-tests)

add_executable(discovery-tests tests/discovery.cpp)
target_link_libraries(discovery-tests
  PRIVATE playlist-application playlist-mock-player playlist-discovery-worker Threads::Threads)
target_compile_definitions(discovery-tests PRIVATE
  PLAYLIST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
if(BUILD_METADATA_PROVIDER)
  target_compile_definitions(discovery-tests PRIVATE PLAYLIST_HAVE_METADATA)
endif()
add_test(NAME discovery-tests COMMAND discovery-tests)

add_executable(controller-runtime-tests tests/controller_runtime.cpp)
target_link_libraries(controller-runtime-tests
  PRIVATE playlist-application playlist-mock-player playlist-discovery-worker Threads::Threads)
add_test(NAME controller-runtime-tests COMMAND controller-runtime-tests)
set_tests_properties(controller-runtime-tests PROPERTIES TIMEOUT 20)

add_executable(mock-player-tests tests/mock_player.cpp)
target_link_libraries(mock-player-tests PRIVATE playlist-mock-player)
add_test(NAME mock-player-tests COMMAND mock-player-tests)

add_executable(simulated-player-tests tests/simulated_player.cpp)
target_link_libraries(simulated-player-tests
  PRIVATE playlist-simulated-player Threads::Threads)
add_test(NAME simulated-player-tests COMMAND simulated-player-tests)
set_tests_properties(simulated-player-tests PROPERTIES TIMEOUT 10)

# Filesystem and optional metadata / Qt contracts
# -----------------------------------------------

add_executable(directory-resolver-tests tests/directory_resolver.cpp)
target_link_libraries(directory-resolver-tests PRIVATE playlist-filesystem playlist-core)
add_test(NAME directory-resolver-tests COMMAND directory-resolver-tests)

if(BUILD_METADATA_PROVIDER)
  add_executable(metadata-provider-tests tests/metadata_provider.cpp)
  target_link_libraries(metadata-provider-tests PRIVATE playlist-ffmpeg)
  add_test(NAME metadata-provider-tests
    COMMAND metadata-provider-tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
endif()

if(BUILD_PREVIEW OR BUILD_OBS_QT_EDITOR)
  add_executable(qt-playlist-model-tests tests/qt_playlist_model.cpp)
  target_link_libraries(qt-playlist-model-tests PRIVATE playlist-qt playlist-mock-player)

  # OBS's prebuilt Qt SDK omits Qt Test. Keep all project-specific contracts
  # runnable with Qt Widgets alone; only the additional Qt model tester is optional.
  if(MPLFLOW_QT_MODEL_TESTER)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    target_link_libraries(qt-playlist-model-tests PRIVATE Qt6::Test)
    target_compile_definitions(qt-playlist-model-tests PRIVATE MPLFLOW_HAVE_QT_MODEL_TESTER)
  else()
    message(STATUS "Qt contracts enabled; additional QAbstractItemModelTester checks disabled")
  endif()
  add_test(NAME qt-playlist-model-tests COMMAND qt-playlist-model-tests)
  # OBS's Windows Qt SDK ships minimal, but not offscreen. Both backends
  # support our widget contracts without requiring a desktop session.
  if(WIN32)
    set(_qt_test_platform minimal)
  else()
    set(_qt_test_platform offscreen)
  endif()
  set_tests_properties(qt-playlist-model-tests PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${_qt_test_platform}")
  unset(_qt_test_platform)
endif()

# OBS adapter contracts (test double, not the SDK)
# ------------------------------------------------

# Compile the actual adapter against a small deterministic C API double;
# this does not verify the ABI or runtime behavior of real libobs.
add_executable(obs-player-contract-tests
  tests/obs_player.cpp
  tests/support/obs/fake_obs.cpp
  src/adapters/obs/obs_player.cpp
  src/adapters/obs/obs_output.cpp)
target_include_directories(obs-player-contract-tests PRIVATE tests/support/obs)
target_link_libraries(obs-player-contract-tests PRIVATE playlist-application Threads::Threads)
add_test(NAME obs-player-contract-tests COMMAND obs-player-contract-tests)
set_tests_properties(obs-player-contract-tests PROPERTIES TIMEOUT 20)
if(BUILD_JSON_CODEC)
  add_executable(obs-source-contract-tests
    tests/obs_source.cpp
    tests/support/obs/fake_obs.cpp
    src/adapters/obs/obs_source.cpp
    src/adapters/obs/source_settings.cpp
    src/adapters/obs/scripting.cpp
    src/adapters/obs/obs_player.cpp
    src/adapters/obs/obs_output.cpp)
  target_include_directories(obs-source-contract-tests PRIVATE tests/support/obs)
  if(OBS_ACCEPT_UNVERIFIED_ENDS)
    target_compile_definitions(obs-source-contract-tests PRIVATE PLAYLIST_OBS_ACCEPT_UNVERIFIED_ENDS)
  endif()
  target_link_libraries(obs-source-contract-tests
    PRIVATE playlist-json-codec playlist-discovery-worker Threads::Threads)
  add_test(NAME obs-source-contract-tests COMMAND obs-source-contract-tests)
  set_tests_properties(obs-source-contract-tests PROPERTIES TIMEOUT 20)
endif()

# Build infrastructure contracts
# ------------------------------

add_test(NAME dependency-archive-contract-tests
  COMMAND ${CMAKE_COMMAND}
    "-DPROJECT_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/dependency-archive-contract"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/dependencies/contract.cmake")

# Installation, Linux packaging and optional Lua contracts
# ------------------------------------------

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR WIN32)
  add_test(NAME installation-contract-tests
    COMMAND ${CMAKE_COMMAND}
      "-DPROJECT_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
      "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/installation-contract"
      "-DTEST_GENERATOR=${CMAKE_GENERATOR}"
      "-DTEST_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
      "-DTEST_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
      "-DTEST_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/installation/contract.cmake")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # The release-generator test uses local curl/makepkg doubles and real hashing.
  find_program(MPLFLOW_BASH bash)
  if(MPLFLOW_BASH)
    add_test(NAME release-preparation-contract-tests
      COMMAND "${MPLFLOW_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/packaging/prepare_release.sh"
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/aur/prepare-release.sh")
  endif()
endif()

# The example is optional and has no Lua dependency in the plugin itself.
find_program(MPLFLOW_LUA NAMES luajit lua lua5.4 lua5.3 lua5.2 lua5.1)
if(MPLFLOW_LUA)
  add_test(NAME scripting-overlay-contract-tests
    COMMAND "${MPLFLOW_LUA}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/overlay.lua"
      "${CMAKE_CURRENT_SOURCE_DIR}/examples/mplflow-overlay.lua")
endif()

# Runtime lookup for Windows SDK-backed tests. Never change the system PATH.
if(MPLFLOW_FETCH_DEPENDENCIES)
  get_property(_tests DIRECTORY PROPERTY TESTS)
  foreach(_test IN LISTS _tests)
    foreach(_path IN LISTS MPLFLOW_TEST_RUNTIME_PATHS)
      set_property(TEST ${_test} APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${_path}")
    endforeach()
  endforeach()
  if(TEST qt-playlist-model-tests)
    set_property(TEST qt-playlist-model-tests APPEND PROPERTY ENVIRONMENT
      "QT_PLUGIN_PATH=${MPLFLOW_TEST_QT_PLUGINS}")
  endif()
endif()
