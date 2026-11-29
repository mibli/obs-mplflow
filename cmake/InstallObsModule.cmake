# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

include(GNUInstallDirs)

set(MPLFLOW_OBS_LAYOUT "auto" CACHE STRING "Linux OBS installation layout (auto, legacy, modern)")
set_property(CACHE MPLFLOW_OBS_LAYOUT PROPERTY STRINGS auto legacy modern)
set(MPLFLOW_OBS_MODULE_DIR "" CACHE STRING "Override module destination (relative to install prefix)")
set(MPLFLOW_OBS_DATA_DIR "" CACHE STRING "Override module data destination (relative to install prefix)")

# Install only the loadable module and its resources/documentation. Nothing in
# the developer preview, test suite, or private static libraries is distributed.
function(mplflow_install_obs_module target sdk_version)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
  endif()

  set(layout "${MPLFLOW_OBS_LAYOUT}")
  if(layout STREQUAL "auto")
    if(sdk_version VERSION_GREATER_EQUAL "33.0")
      set(layout modern)
    else()
      set(layout legacy)
      if(sdk_version STREQUAL "")
        message(WARNING "libobs version unavailable; using legacy OBS install layout. Override MPLFLOW_OBS_LAYOUT if needed.")
      endif()
    endif()
  endif()
  if(layout STREQUAL "modern")
    set(module_dir "${CMAKE_INSTALL_LIBDIR}/obs-modules/plugins")
    set(data_dir "${CMAKE_INSTALL_DATADIR}/obs/obs-modules/plugins/obs-mplflow")
  elseif(layout STREQUAL "legacy")
    set(module_dir "${CMAKE_INSTALL_LIBDIR}/obs-plugins")
    set(data_dir "${CMAKE_INSTALL_DATADIR}/obs/obs-plugins/obs-mplflow")
  else()
    message(FATAL_ERROR "MPLFLOW_OBS_LAYOUT must be auto, legacy or modern")
  endif()
  if(NOT MPLFLOW_OBS_MODULE_DIR STREQUAL "")
    set(module_dir "${MPLFLOW_OBS_MODULE_DIR}")
  endif()
  if(NOT MPLFLOW_OBS_DATA_DIR STREQUAL "")
    set(data_dir "${MPLFLOW_OBS_DATA_DIR}")
  endif()
  message(STATUS "MPLFlow OBS install layout: ${layout}; module: ${module_dir}; data: ${data_dir}")

  install(TARGETS ${target} LIBRARY DESTINATION "${module_dir}")
  # The module loader expects a data directory. Keep a documented resource
  # even before localization, so packaging tools cannot drop an empty directory.
  install(DIRECTORY "${PROJECT_SOURCE_DIR}/data/" DESTINATION "${data_dir}")
  install(FILES "${PROJECT_SOURCE_DIR}/README.md" "${PROJECT_SOURCE_DIR}/BUILDING.md"
    "${PROJECT_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/obs-mplflow")
  install(DIRECTORY "${PROJECT_SOURCE_DIR}/docs"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/obs-mplflow"
    FILES_MATCHING PATTERN "*.md")
  install(FILES "${PROJECT_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/obs-mplflow")
endfunction()
