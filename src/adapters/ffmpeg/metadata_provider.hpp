// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/playlist.hpp"

namespace playlist::ffmpeg {

struct ProbeFailure {
    enum class Reason { not_regular_file, open_failed, stream_info_failed, no_media_stream };
    Reason reason;
    std::string message;
};

// Remote resources are deliberately not opened by the metadata provider.
struct ProbeDeferred {};
using ProbeResult = std::variant<Metadata, ProbeFailure, ProbeDeferred>;

// Synchronous local probe. The caller owns scheduling and stale-result handling.
[[nodiscard]] ProbeResult probe_metadata(const Location& location);

} // namespace playlist::ffmpeg
