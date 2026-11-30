# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later

# Resolve import libraries and headers from the selected SDK without pkg-config.
# Only the two components used directly by the metadata adapter are needed.
if(CMAKE_VERSION VERSION_LESS 3.21)
  message(FATAL_ERROR "Windows FFmpeg discovery requires CMake 3.21+")
endif()
set(MPLFLOW_FFMPEG_ROOT "" CACHE PATH "Compatible Windows FFmpeg SDK root (optional)")
if(NOT DEFINED _mplflow_ffmpeg_root)
  set(_mplflow_ffmpeg_root "${MPLFLOW_FFMPEG_ROOT}")
endif()

set(_ffmpeg_search)
if(_mplflow_ffmpeg_root)
  # Explicit or fetched SDK: never fall back to an unrelated system library.
  set(_ffmpeg_search PATHS "${_mplflow_ffmpeg_root}" NO_DEFAULT_PATH)
endif()

# Search again on reconfigure so SDK changes cannot reuse old cache entries.
find_path(_ffmpeg_include libavformat/avformat.h
  PATH_SUFFIXES include NO_CACHE ${_ffmpeg_search})
foreach(component IN ITEMS avformat avutil)
  find_library(_ffmpeg_${component} NAMES ${component} lib${component}
    PATH_SUFFIXES lib NO_CACHE ${_ffmpeg_search})
  if(NOT _ffmpeg_${component})
    message(FATAL_ERROR "Missing FFmpeg ${component} import library (set MPLFLOW_FFMPEG_ROOT)")
  endif()
endforeach()
if(NOT _ffmpeg_include OR NOT EXISTS "${_ffmpeg_include}/libavutil/dict.h")
  message(FATAL_ERROR "Missing FFmpeg development headers (set MPLFLOW_FFMPEG_ROOT)")
endif()

add_library(mplflow-ffmpeg-sdk INTERFACE)
target_include_directories(mplflow-ffmpeg-sdk SYSTEM INTERFACE "${_ffmpeg_include}")
target_link_libraries(mplflow-ffmpeg-sdk INTERFACE "${_ffmpeg_avformat}" "${_ffmpeg_avutil}")
