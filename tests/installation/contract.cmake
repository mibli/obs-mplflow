# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

# Contract: installation is relocatable and stages exactly one module, its
# data directory and license, not repository docs, private libraries or tools.
# Plan: configure the same install helper for legacy and modern SDK versions,
# exercise explicit layout selection and custom destinations, then verify the
# staged manifest and a prefix override. No host paths are modified.
cmake_minimum_required(VERSION 3.20)

function(run_checked)
  execute_process(COMMAND ${ARGV} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Command failed (${result}): ${ARGV}\n${output}\n${error}")
  endif()
endfunction()

function(check_layout name sdk layout module_dir data_dir)
  set(build "${TEST_ROOT}/${name}/build")
  set(stage "${TEST_ROOT}/${name}/stage")
  file(REMOVE_RECURSE "${TEST_ROOT}/${name}")

  set(generator_args -G "${TEST_GENERATOR}")
  if(TEST_GENERATOR_PLATFORM)
    list(APPEND generator_args -A "${TEST_GENERATOR_PLATFORM}")
  endif()
  if(TEST_GENERATOR_TOOLSET)
    list(APPEND generator_args -T "${TEST_GENERATOR_TOOLSET}")
  endif()
  set(configured_prefix "${TEST_ROOT}/${name}/unused prefix")
  # Phase 1: configuration and compilation. Relative paths honor the prefix.
  set(install_dirs)
  if(NOT WIN32)
    list(APPEND install_dirs -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_DATADIR=share)
  endif()
  run_checked("${CMAKE_COMMAND}" -S "${PROJECT_ROOT}/tests/installation" -B "${build}"
    ${generator_args} "-DCMAKE_CXX_COMPILER=${TEST_CXX_COMPILER}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}" "-DTEST_SDK_VERSION=${sdk}"
    "-DMPLFLOW_OBS_LAYOUT=${layout}" "-DCMAKE_INSTALL_PREFIX=${configured_prefix}"
    ${install_dirs} ${ARGN})
  run_checked("${CMAKE_COMMAND}" --build "${build}" --config Release)

  # Phase 2: override the configured prefix at install time.
  if(WIN32)
    set(root "${stage}/plugin root")
    run_checked("${CMAKE_COMMAND}" --install "${build}" --config Release --prefix "${root}")
    set(module_file obs-mplflow.dll)
    set(license_file obs-mplflow/LICENSE)
  else()
    # DESTDIR is not supported on Windows drive-letter prefixes.
    run_checked("${CMAKE_COMMAND}" -E env "DESTDIR=${stage}"
      "${CMAKE_COMMAND}" --install "${build}" --config Release --prefix /opt/mplflow-test)
    set(root "${stage}/opt/mplflow-test")
    if(EXISTS "${stage}${configured_prefix}")
      message(FATAL_ERROR "${name}: configured prefix was not overridden")
    endif()
    set(module_file obs-mplflow.so)
    set(license_file share/licenses/obs-mplflow/LICENSE)
  endif()
  if(NOT IS_DIRECTORY "${root}/${data_dir}")
    message(FATAL_ERROR "${name}: missing module data directory")
  endif()
  file(GLOB_RECURSE actual RELATIVE "${root}" "${root}/*")
  set(expected "${module_dir}/${module_file}" "${data_dir}/README.md"
    "${license_file}")
  list(SORT actual)
  list(SORT expected)
  if(NOT actual STREQUAL expected OR EXISTS "${configured_prefix}")
    message(FATAL_ERROR "${name}: unexpected staged files: ${actual}; expected ${expected}")
  endif()
  message(STATUS "${name}: staged layout passed")
endfunction()

if(WIN32)
  check_layout(modern-windows 33.0.3 auto obs-mplflow obs-mplflow/data)
  check_layout(custom-windows 33.0.3 auto custom/bin custom/data
    -DMPLFLOW_OBS_MODULE_DIR=custom/bin -DMPLFLOW_OBS_DATA_DIR=custom/data)
else()
  check_layout(legacy 32.2.2 auto lib/obs-plugins share/obs/obs-plugins/obs-mplflow)
  check_layout(modern 33.0.3 auto lib/obs-modules/plugins share/obs/obs-modules/plugins/obs-mplflow)
  check_layout(override 33.0.3 legacy lib/obs-plugins share/obs/obs-plugins/obs-mplflow)
  check_layout(custom 32.2.2 modern obs-mplflow/bin/64bit obs-mplflow/data
    -DMPLFLOW_OBS_MODULE_DIR=obs-mplflow/bin/64bit -DMPLFLOW_OBS_DATA_DIR=obs-mplflow/data)
  check_layout(unknown "" auto lib/obs-plugins share/obs/obs-plugins/obs-mplflow)
endif()
