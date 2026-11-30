# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

include_guard(GLOBAL)

# Cache pinned archives by versioned filename. Verify even cached downloads;
# publish an extraction only after its layout is checked. A lock serializes
# access when two build directories share the same dependency cache.
function(mplflow_dependency_archive out cache url sha256 expected)
  get_filename_component(filename "${url}" NAME)
  get_filename_component(stem "${filename}" NAME_WE)
  set(root "${cache}/${stem}")
  set(archive "${root}/${filename}")
  set(extracted "${root}/extracted")
  file(MAKE_DIRECTORY "${root}")
  file(LOCK "${root}/lock" GUARD FUNCTION TIMEOUT 600)

  if(EXISTS "${archive}")
    file(SHA256 "${archive}" actual)
    if(NOT actual STREQUAL sha256)
      file(REMOVE "${archive}")
    endif()
  endif()
  if(NOT EXISTS "${archive}")
    file(REMOVE_RECURSE "${extracted}")
    file(REMOVE "${archive}.partial")
    message(STATUS "Downloading ${filename}")
    file(DOWNLOAD "${url}" "${archive}.partial"
      TLS_VERIFY ON EXPECTED_HASH "SHA256=${sha256}"
      TIMEOUT 900 INACTIVITY_TIMEOUT 60 SHOW_PROGRESS)
    file(RENAME "${archive}.partial" "${archive}")
  endif()

  set(extracted_hash "")
  if(EXISTS "${extracted}/.mplflow-sha256")
    file(READ "${extracted}/.mplflow-sha256" extracted_hash)
  endif()
  if(NOT extracted_hash STREQUAL sha256 OR NOT EXISTS "${extracted}/${expected}")
    file(REMOVE_RECURSE "${extracted}" "${extracted}.partial")
    file(MAKE_DIRECTORY "${extracted}.partial")
    message(STATUS "Extracting ${filename}")
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${extracted}.partial")
    if(NOT EXISTS "${extracted}.partial/${expected}")
      message(FATAL_ERROR "Unexpected layout in ${filename}: missing ${expected}")
    endif()
    file(WRITE "${extracted}.partial/.mplflow-sha256" "${sha256}")
    file(RENAME "${extracted}.partial" "${extracted}")
  endif()
  set(${out} "${extracted}" PARENT_SCOPE)
endfunction()
