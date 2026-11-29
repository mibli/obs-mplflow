# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

# Contract: installation is relocatable and stages exactly one module, its
# data directory and documentation, not private libraries or development tools.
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

  # Phase 1: configuration and compilation. Relative paths honor the prefix.
  run_checked("${CMAKE_COMMAND}" -S "${PROJECT_ROOT}/tests/installation" -B "${build}"
    -G "${TEST_GENERATOR}" "-DCMAKE_CXX_COMPILER=${TEST_CXX_COMPILER}"
    "-DPROJECT_ROOT=${PROJECT_ROOT}" "-DTEST_SDK_VERSION=${sdk}"
    "-DMPLFLOW_OBS_LAYOUT=${layout}" -DCMAKE_INSTALL_PREFIX=/usr
    -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_DATADIR=share ${ARGN})
  run_checked("${CMAKE_COMMAND}" --build "${build}" --config Release)

  # Phase 2: install via DESTDIR, overriding the configured prefix at install time.
  run_checked("${CMAKE_COMMAND}" -E env "DESTDIR=${stage}"
    "${CMAKE_COMMAND}" --install "${build}" --config Release --prefix /opt/mplflow-test)
  set(root "${stage}/opt/mplflow-test")
  if(NOT IS_DIRECTORY "${root}/${data_dir}")
    message(FATAL_ERROR "${name}: missing module data directory")
  endif()
  file(GLOB_RECURSE actual RELATIVE "${root}" "${root}/*")
  set(expected "${module_dir}/obs-mplflow.so" "${data_dir}/README.md"
    share/doc/obs-mplflow/README.md
    share/doc/obs-mplflow/BUILDING.md share/doc/obs-mplflow/LICENSE
    share/doc/obs-mplflow/docs/CONTRACTS.md share/doc/obs-mplflow/docs/DESIGN.md
    share/doc/obs-mplflow/docs/OBS_BACKEND.md share/doc/obs-mplflow/docs/OBS_BACKEND_HISTORY.md
    share/doc/obs-mplflow/docs/DEVELOPMENT_HISTORY.md share/licenses/obs-mplflow/LICENSE)
  list(SORT actual)
  list(SORT expected)
  if(NOT actual STREQUAL expected OR EXISTS "${stage}/usr")
    message(FATAL_ERROR "${name}: unexpected staged files: ${actual}; expected ${expected}")
  endif()
  message(STATUS "${name}: staged layout passed")
endfunction()

check_layout(legacy 32.2.2 auto lib/obs-plugins share/obs/obs-plugins/obs-mplflow)
check_layout(modern 33.0.3 auto lib/obs-modules/plugins share/obs/obs-modules/plugins/obs-mplflow)
check_layout(override 33.0.3 legacy lib/obs-plugins share/obs/obs-plugins/obs-mplflow)
check_layout(custom 32.2.2 modern obs-mplflow/bin/64bit obs-mplflow/data
  -DMPLFLOW_OBS_MODULE_DIR=obs-mplflow/bin/64bit -DMPLFLOW_OBS_DATA_DIR=obs-mplflow/data)
check_layout(unknown "" auto lib/obs-plugins share/obs/obs-plugins/obs-mplflow)
