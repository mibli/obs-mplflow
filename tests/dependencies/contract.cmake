# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
include("${PROJECT_ROOT}/cmake/DependencyArchive.cmake")

# Child invocations isolate expected fatal errors from the contract runner.
if(PROBE)
  mplflow_dependency_archive(root "${CACHE_ROOT}" "${URL}" "${HASH}" "${EXPECTED}")
  file(WRITE "${RESULT_FILE}" "${root}")
  return()
endif()

# Contract: verify before extracting; reuse verified archives offline; recover
# damaged/incomplete caches; never publish an invalid or partial extraction.
# Use a small local ZIP instead of network access or Windows-only dependencies.
file(REMOVE_RECURSE "${TEST_ROOT}")
file(MAKE_DIRECTORY "${TEST_ROOT}/origin/include")
file(WRITE "${TEST_ROOT}/origin/include/fixture.h" "fixture contents\n")
set(archive "${TEST_ROOT}/origin/fixture.zip")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${archive}" --format=zip include
  WORKING_DIRECTORY "${TEST_ROOT}/origin" COMMAND_ERROR_IS_FATAL ANY)
file(SHA256 "${archive}" sha256)
if(WIN32)
  set(url "file:///${archive}")
else()
  set(url "file://${archive}")
endif()
string(REPLACE " " "%20" url "${url}")
set(cache "${TEST_ROOT}/cache with spaces")
set(result_file "${TEST_ROOT}/result.txt")
set(cached_archive "${cache}/fixture/fixture.zip")
set(extracted "${cache}/fixture/extracted")

function(probe succeeds hash expected cache_root)
  file(REMOVE "${result_file}")
  execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}" -DPROBE=ON "-DURL=${url}"
    "-DHASH=${hash}" "-DEXPECTED=${expected}" "-DCACHE_ROOT=${cache_root}"
    "-DRESULT_FILE=${result_file}" -P "${CMAKE_SCRIPT_MODE_FILE}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(succeeds)
    if(NOT status EQUAL 0 OR NOT EXISTS "${result_file}")
      message(FATAL_ERROR "Dependency probe unexpectedly failed: ${output}\n${error}")
    endif()
    file(READ "${result_file}" root)
    if(NOT EXISTS "${root}/${expected}")
      message(FATAL_ERROR "Dependency probe returned an incomplete extraction")
    endif()
  elseif(status EQUAL 0 OR EXISTS "${result_file}")
    message(FATAL_ERROR "Invalid dependency was unexpectedly accepted")
  endif()
endfunction()

# 1. Verify and extract from an empty cache.
probe(TRUE "${sha256}" include/fixture.h "${cache}")
file(SHA256 "${cached_archive}" actual)
if(NOT actual STREQUAL sha256)
  message(FATAL_ERROR "Cached archive differs from the verified source")
endif()

# 2. Repeat offline, including an incomplete extracted directory.
file(RENAME "${archive}" "${archive}.hidden")
probe(TRUE "${sha256}" include/fixture.h "${cache}")
file(REMOVE "${extracted}/include/fixture.h")
probe(TRUE "${sha256}" include/fixture.h "${cache}")

# 3. A corrupt cached archive must not authorize use of an old extraction.
file(WRITE "${cached_archive}" "corrupt")
probe(FALSE "${sha256}" include/fixture.h "${cache}")
if(EXISTS "${extracted}" OR EXISTS "${cached_archive}")
  message(FATAL_ERROR "Corrupt cache was retained as valid")
endif()
file(RENAME "${archive}.hidden" "${archive}")
probe(TRUE "${sha256}" include/fixture.h "${cache}")

# 4. A bad pinned hash and a valid archive with the wrong layout fail closed.
set(bad_cache "${TEST_ROOT}/bad-hash")
string(REPEAT "0" 64 wrong_hash)
probe(FALSE "${wrong_hash}" include/fixture.h "${bad_cache}")
if(EXISTS "${bad_cache}/fixture/extracted" OR EXISTS "${bad_cache}/fixture/fixture.zip")
  message(FATAL_ERROR "Hash mismatch published an archive or extraction")
endif()
set(bad_layout "${TEST_ROOT}/bad-layout")
probe(FALSE "${sha256}" include/missing.h "${bad_layout}")
if(EXISTS "${bad_layout}/fixture/extracted")
  message(FATAL_ERROR "Layout failure published an extraction")
endif()

# 5. An explicitly selected FFmpeg SDK is an atomic header/library choice.
# Reconfiguring the same build with another SDK must not retain old paths,
# and a missing import library must not be borrowed from an unrelated prefix.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
  foreach(sdk IN ITEMS first second incomplete)
    set(prefix "${TEST_ROOT}/${sdk}")
    file(MAKE_DIRECTORY "${prefix}/include/libavformat" "${prefix}/include/libavutil" "${prefix}/lib")
    file(WRITE "${prefix}/include/libavformat/avformat.h" "")
    file(WRITE "${prefix}/include/libavutil/dict.h" "")
    file(WRITE "${prefix}/lib/avformat.lib" "")
    if(NOT sdk STREQUAL incomplete)
      file(WRITE "${prefix}/lib/libavutil.lib" "")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}"
      -S "${PROJECT_ROOT}/tests/dependencies/ffmpeg" -B "${TEST_ROOT}/ffmpeg-build"
      "-DPROJECT_ROOT=${PROJECT_ROOT}" "-DMPLFLOW_FFMPEG_ROOT=${prefix}"
      "-DCMAKE_PREFIX_PATH=${TEST_ROOT}/first"
      RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(sdk STREQUAL incomplete)
      if(status EQUAL 0 OR NOT error MATCHES "Missing FFmpeg avutil import library")
        message(FATAL_ERROR "Incomplete SDK did not fail as expected: ${output}\n${error}")
      endif()
    elseif(NOT status EQUAL 0)
      message(FATAL_ERROR "Explicit SDK configuration failed: ${output}\n${error}")
    endif()
  endforeach()
endif()

# 6. An installed OBS SDK override bypasses source acquisition and must keep
# libobs and frontend API in the same explicitly selected SDK prefix.
set(obs_fixture "${TEST_ROOT}/obs-fixture")
set(obs_sdk "${TEST_ROOT}/obs sdk")
# Match the OBS Development installation layout and its transitive package lookup.
file(MAKE_DIRECTORY "${obs_fixture}" "${obs_sdk}/cmake")
file(WRITE "${obs_sdk}/cmake/w32-pthreadsConfig.cmake"
  "add_library(OBS::w32-pthreads INTERFACE IMPORTED)\n")
file(WRITE "${obs_sdk}/cmake/libobsConfig.cmake" [=[
include(CMakeFindDependencyMacro)
find_dependency(w32-pthreads CONFIG)
if(NOT TARGET OBS::libobs)
  add_library(OBS::libobs INTERFACE IMPORTED)
  target_link_libraries(OBS::libobs INTERFACE OBS::w32-pthreads)
endif()
]=])
file(WRITE "${obs_sdk}/cmake/obs-frontend-apiConfig.cmake"
  "add_library(OBS::frontend-api INTERFACE IMPORTED)\n")
file(WRITE "${obs_fixture}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.20)
project(obs_sdk_fixture LANGUAGES NONE)
# Only the fixture prefix should participate in package lookup. In particular,
# a real SDK installed on the developer's machine must not satisfy a missing
# synthetic dependency and hide the regression.
set(CMAKE_FIND_USE_PACKAGE_ROOT_PATH FALSE)
set(CMAKE_FIND_USE_CMAKE_ENVIRONMENT_PATH FALSE)
set(CMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH FALSE)
set(CMAKE_FIND_USE_PACKAGE_REGISTRY FALSE)
set(CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY FALSE)
set(CMAKE_FIND_USE_CMAKE_SYSTEM_PATH FALSE)
set(CMAKE_PREFIX_PATH "")
include("${PROJECT_ROOT}/cmake/WindowsObsSdk.cmake")
if(NOT TARGET OBS::libobs OR NOT TARGET OBS::w32-pthreads OR
    (BUILD_OBS_QT_EDITOR AND NOT TARGET OBS::frontend-api))
  message(FATAL_ERROR "Explicit SDK targets not available")
endif()
]=])
function(probe_obs_sdk succeeds frontend missing_package)
  execute_process(COMMAND "${CMAKE_COMMAND}" -S "${obs_fixture}"
    -B "${obs_fixture}/build" "-DPROJECT_ROOT=${PROJECT_ROOT}"
    "-DMPLFLOW_WINDOWS_OBS_ROOT=${obs_sdk}" "-DBUILD_OBS_QT_EDITOR=${frontend}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(succeeds AND NOT status EQUAL 0)
    message(FATAL_ERROR "Local OBS SDK probe failed: ${output}\n${error}")
  elseif(NOT succeeds AND (status EQUAL 0 OR NOT error MATCHES "${missing_package}"))
    message(FATAL_ERROR "Incomplete local OBS SDK did not fail as expected: ${output}\n${error}")
  endif()
endfunction()
probe_obs_sdk(TRUE ON "")
file(REMOVE "${obs_sdk}/cmake/obs-frontend-apiConfig.cmake")
probe_obs_sdk(FALSE ON "obs-frontend-api")
probe_obs_sdk(TRUE OFF "")
# A missing SDK-owned dependency must fail in a fresh consumer build.
file(REMOVE "${obs_sdk}/cmake/w32-pthreadsConfig.cmake")
file(REMOVE_RECURSE "${obs_fixture}/build")
probe_obs_sdk(FALSE OFF "w32-pthreads")

message(STATUS "Dependency acquisition and SDK selection contracts passed")
