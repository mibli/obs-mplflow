# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

include_guard(GLOBAL)

# Build the SDK in a separate CMake project, following the OBS plugin template's
# SDK-only configure/build/install approach. Never add OBS as a subdirectory:
# its global compiler settings and targets belong to its own build.
set(MPLFLOW_WINDOWS_OBS_ROOT "" CACHE PATH "Compatible installed OBS SDK (optional)")
set(MPLFLOW_OBS_SDK_JOBS "2" CACHE STRING "Parallel jobs for the OBS SDK build")

if(MPLFLOW_WINDOWS_OBS_ROOT)
  set(_obs_sdk "${MPLFLOW_WINDOWS_OBS_ROOT}")
else()
  include(FetchContent)
  # OBS 33.0.3 release commit; Git object identity pins the source rather than
  # relying on a mutable tag or an unverified generated archive checksum.
  FetchContent_Declare(mplflow_obs_source
    GIT_REPOSITORY https://github.com/obsproject/obs-studio.git
    GIT_TAG f2aa9ce69caa7239ef26660b5889de4f53d9880e
    GIT_SUBMODULES ""
    GIT_CONFIG core.longpaths=true
    GIT_PROGRESS TRUE
    SOURCE_SUBDIR mplflow-sdk-source-only)
  FetchContent_MakeAvailable(mplflow_obs_source)
  set(_obs_build "${CMAKE_BINARY_DIR}/obs-sdk-build")
  set(_obs_sdk "${CMAKE_BINARY_DIR}/obs-sdk")

  # OBS 33's own dependency bootstrap also configures the x86 helper project.
  # Let upstream select and verify its required architecture-specific archives.
  # The x64 Qt/general archives are the same versions pinned by MPLFlow.
  # Seed upstream's archive cache from our already verified x64 downloads.
  # OBS owns extraction and will additionally fetch the x86 bundle. Verify
  # the bytes again before handing them to the upstream bootstrap (which
  # trusts a pre-existing archive). Local SDK overrides may leave no archive.
  foreach(_family IN ITEMS general qt)
    set(_bundle "${_obs_${_family}_bundle}")
    set(_archive "${MPLFLOW_DEPENDENCY_CACHE}/${_bundle}/${_bundle}.zip")
    if(EXISTS "${_archive}")
      file(SHA256 "${_archive}" _hash)
      if(NOT _hash STREQUAL "${_obs_${_family}_hash}")
        message(FATAL_ERROR "Invalid cached OBS dependency: ${_archive}")
      endif()
      file(MAKE_DIRECTORY "${mplflow_obs_source_SOURCE_DIR}/.deps")
      file(COPY_FILE "${_archive}" "${mplflow_obs_source_SOURCE_DIR}/.deps/${_bundle}.zip" ONLY_IF_DIFFERENT)
    endif()
  endforeach()
  set(_obs_toolset_args "")
  if(CMAKE_GENERATOR_TOOLSET)
    list(APPEND _obs_toolset_args -T "${CMAKE_GENERATOR_TOOLSET}")
  endif()
  set(_obs_arch "x64")
  if(CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
    string(APPEND _obs_arch ",version=${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
  endif()
  message(STATUS "Preparing OBS 33.0.3 Release SDK")
  execute_process(COMMAND "${CMAKE_COMMAND}"
    -S "${mplflow_obs_source_SOURCE_DIR}" -B "${_obs_build}"
    -G "${CMAKE_GENERATOR}" -A "${_obs_arch}" ${_obs_toolset_args}
    -DOBS_VERSION_OVERRIDE:STRING=33.0.3
    -DENABLE_CORE_MODULES:BOOL=OFF -DENABLE_FRONTEND:BOOL=OFF
    -DENABLE_BROWSER:BOOL=OFF -DENABLE_SCRIPTING:BOOL=OFF
    COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${CMAKE_COMMAND}" --build "${_obs_build}"
    --target obs-frontend-api --config Release --parallel "${MPLFLOW_OBS_SDK_JOBS}"
    COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${CMAKE_COMMAND}" --install "${_obs_build}"
    --component Development --config Release --prefix "${_obs_sdk}"
    COMMAND_ERROR_IS_FATAL ANY)
endif()

# libobsConfig resolves SDK-owned dependencies (notably w32-pthreads)
# through find_dependency, which does not inherit find_package PATHS.
list(PREPEND CMAKE_PREFIX_PATH "${_obs_sdk}")

# Constrain SDK discovery to one prefix, rather than accidentally combining
# headers and import libraries from unrelated OBS installations.
unset(libobs_DIR)
unset(libobs_DIR CACHE)
find_package(libobs CONFIG REQUIRED PATHS "${_obs_sdk}" NO_DEFAULT_PATH)
if(BUILD_OBS_QT_EDITOR)
  unset(obs-frontend-api_DIR)
  unset(obs-frontend-api_DIR CACHE)
  find_package(obs-frontend-api CONFIG REQUIRED PATHS "${_obs_sdk}" NO_DEFAULT_PATH)
endif()
