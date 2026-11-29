// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/discovery/worker.hpp"
#include "adapters/filesystem/directory_resolver.hpp"
#ifdef PLAYLIST_HAVE_METADATA
#include "adapters/ffmpeg/metadata_provider.hpp"
#endif

namespace playlist::discovery {
std::unique_ptr<Discovery> make_default_worker() {
    return make_worker([](const Request& request) -> Outcome {
        if (const auto* scan = std::get_if<Scan>(&request.operation)) {
            filesystem::ScanOptions options;
            options.recursive = scan->recursive;
            auto result = filesystem::scan_directory(scan->path, options);
            if (auto* success = std::get_if<filesystem::ScanSuccess>(&result))
                return std::move(success->paths);
            const auto& failure = std::get<filesystem::ScanFailure>(result);
            return Failure{failure.error.message()};
        }
#ifdef PLAYLIST_HAVE_METADATA
        auto result = ffmpeg::probe_metadata(std::get<Probe>(request.operation).location);
        if (auto* metadata = std::get_if<Metadata>(&result))
            return std::move(*metadata);
        if (auto* failure = std::get_if<ffmpeg::ProbeFailure>(&result))
            return Failure{std::move(failure->message)};
#endif
        return Deferred{};
    });
}
} // namespace playlist::discovery
