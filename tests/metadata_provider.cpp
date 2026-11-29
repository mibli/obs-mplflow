// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/ffmpeg/metadata_provider.hpp"
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

namespace fs = std::filesystem;
namespace provider = playlist::ffmpeg;
using namespace playlist;

namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

struct Fixture {
    fs::path root;
    Fixture() {
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto path =
                fs::temp_directory_path() / ("playlist-metadata-" + std::to_string(random()));
            if (fs::create_directory(path)) {
                root = std::move(path);
                return;
            }
        }
        throw std::runtime_error("Unable to create fixture directory");
    }
    ~Fixture() {
        std::error_code error;
        fs::remove_all(root, error);
    }
};

Metadata probe(const fs::path& path) {
    auto result = provider::probe_metadata(LocalFile{path});
    if (const auto* failure = std::get_if<provider::ProbeFailure>(&result)) {
        throw std::runtime_error(failure->message);
    }
    return std::get<Metadata>(std::move(result));
}

void tagged_media(const fs::path& fixtures) {
    // Contract: embedded tags and finite duration are extracted without inventing metadata.
    const auto metadata = probe(fixtures / "tagged.flac");
    check(metadata.title == "\xc5\xbb"
                            "ar and Echo",
          "UTF-8 title preserved");
    check(metadata.artist == "Fixture Artist", "Artist extracted");
    check(metadata.license == "CC0", "Explicit license extracted");
    check(metadata.copyright == "Fixture copyright", "Copyright extracted separately");
    check(metadata.duration == std::chrono::milliseconds(500), "Duration in milliseconds");
}

void untagged_media(const fs::path& fixtures) {
    // Contract: absent tags remain empty; filename fallback belongs to the domain.
    const auto path = fixtures / "untagged.wav";
    const auto metadata = probe(path);
    check(metadata.title.empty() && metadata.artist.empty() && metadata.license.empty() &&
              metadata.copyright.empty(),
          "Absent tags are not synthesized");
    check(metadata.duration == std::chrono::milliseconds(250), "Untagged media still has duration");
    const MediaItem item{1, LocalFile{path}, metadata};
    check(item.display_name() == "untagged.wav", "Domain provides display fallback");
}

void unicode_path(const fs::path& fixtures) {
    // Contract: local filenames with non-ASCII characters and spaces are accepted.
    Fixture f;
    const auto path = f.root / fs::path(u8"\u017car i echo.flac");
    fs::copy_file(fixtures / "tagged.flac", path);
    check(probe(path).artist == "Fixture Artist", "UTF-8 path opens successfully");
}

void invalid_media(const fs::path&) {
    // Contract: missing, non-regular and malformed inputs are explicit failures.
    Fixture f;
    for (const auto& path : {f.root / "missing.mp3", f.root}) {
        const auto result = provider::probe_metadata(LocalFile{path});
        const auto* failure = std::get_if<provider::ProbeFailure>(&result);
        check(failure && failure->reason == provider::ProbeFailure::Reason::not_regular_file,
              "Missing/non-regular path rejected");
    }
    const auto corrupt = f.root / "corrupt.mp3";
    {
        std::ofstream out(corrupt);
        out << "not audio";
    }
    check(std::holds_alternative<provider::ProbeFailure>(
              provider::probe_metadata(LocalFile{corrupt})),
          "Malformed media fails");
}

void remote_deferred(const fs::path&) {
    // Contract: metadata discovery never opens a remote URL.
    const auto result = provider::probe_metadata(RemoteMedia{"https://example.invalid/audio"});
    check(std::holds_alternative<provider::ProbeDeferred>(result), "Remote probing deferred");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2)
        return 1;
    const fs::path fixtures = argv[1];
    const std::pair<const char*, void (*)(const fs::path&)> tests[] = {
        {"Embedded tags and finite duration", tagged_media},
        {"Absent tags and display fallback", untagged_media},
        {"Unicode local path", unicode_path},
        {"Invalid local media", invalid_media},
        {"Remote probing deferred", remote_deferred},
    };
    for (const auto& [name, test] : tests) {
        try {
            test(fixtures);
            std::cout << "PASS: " << name << '\n';
        } catch (const std::exception& e) {
            std::cerr << "FAIL: " << name << ": " << e.what() << '\n';
            return 1;
        }
    }
}
