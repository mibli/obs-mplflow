// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/filesystem/directory_resolver.hpp"
#include "core/playlist_editor.hpp"

#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

namespace fs = std::filesystem;
namespace resolver = playlist::filesystem;
using namespace playlist;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct Fixture {
    fs::path root;
    Fixture() {
        const auto base = fs::canonical(fs::temp_directory_path());
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto path = base / ("playlist-resolver-" + std::to_string(random()));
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
    void file(const fs::path& relative) const {
        std::ofstream out(root / relative);
        out << "fixture";
        check(static_cast<bool>(out), "Could not write fixture");
    }
};

std::vector<fs::path> scan(const fs::path& path, const resolver::ScanOptions& options = {}) {
    auto result = resolver::scan_directory(path, options);
    check(std::holds_alternative<resolver::ScanSuccess>(result), "Expected successful scan");
    return std::get<resolver::ScanSuccess>(std::move(result)).paths;
}

void ordered_files() {
    // Contract: scan order is deterministic; extension matching is ASCII case-insensitive.
    Fixture f;
    f.file("z.MP3");
    f.file("a.flac");
    f.file("notes.txt");
    fs::create_directory(f.root / "folder.mp3");
    check(scan(f.root) == std::vector<fs::path>{f.root / "a.flac", f.root / "z.MP3"},
          "Expected only sorted media candidates");
    resolver::ScanOptions options;
    options.extensions = {".txt"};
    check(scan(f.root, options) == std::vector<fs::path>{f.root / "notes.txt"},
          "Custom extension policy");
    options.extensions.clear();
    check(scan(f.root, options).size() == 3, "Empty filter accepts all regular files");
}

void root_aliases() {
    // Contract: equivalent configured root spellings yield the same child paths.
    Fixture f;
    fs::create_directory(f.root / "sub");
    f.file("a.mp3");
    check(scan(f.root / "sub" / "..") == scan(f.root), "Root path resolved consistently");
}

void nested_files() {
    // Contract: recursive discovery flattens subdirectories; default scanning is shallow.
    Fixture f;
    fs::create_directories(f.root / "sub" / "nested");
    f.file("a.mp3");
    f.file("sub/b.mp3");
    f.file("sub/nested/c.mp3");
    check(scan(f.root).size() == 1, "Shallow scan");
    resolver::ScanOptions options;
    options.recursive = true;
    check(scan(f.root, options) == std::vector<fs::path>{f.root / "a.mp3", f.root / "sub/b.mp3",
                                                         f.root / "sub/nested/c.mp3"},
          "Recursive flattened order");
}

void unicode_files() {
    // Contract: discovery preserves Unicode path components in the native
    // filesystem representation, including directories with spaces.
    Fixture f;
    const fs::path directory(u8"\u017bar i echo");
    const fs::path name(u8"\u015bcie\u017cka.MP3");
    fs::create_directory(f.root / directory);
    f.file(directory / name);
    resolver::ScanOptions options;
    options.recursive = true;
    check(scan(f.root, options) == std::vector<fs::path>{f.root / directory / name},
          "Unicode filename and parent survive recursive discovery");
}

void scan_failures() {
    // Contract: an empty directory is successful; missing paths and non-directories fail.
    Fixture f;
    check(scan(f.root).empty(), "Empty scan succeeds");
    f.file("a.mp3");
    for (const auto& path : {f.root / "missing", f.root / "a.mp3", fs::path{}}) {
        auto result = resolver::scan_directory(path);
        check(std::holds_alternative<resolver::ScanFailure>(result), "Expected failure");
        check(static_cast<bool>(std::get<resolver::ScanFailure>(result).error),
              "Error code present");
    }
}

void symlink_policy() {
    // Contract: discovered symlinks are excluded, including links forming directory cycles.
    Fixture f;
    f.file("a.mp3");
    std::error_code error;
    fs::create_symlink(f.root / "a.mp3", f.root / "link.mp3", error);
    if (error) {
        std::cout << "SKIP: file symlink unavailable: " << error.message() << '\n';
    }
    error.clear();
    fs::create_directory_symlink(f.root, f.root / "cycle", error);
    if (error) {
        std::cout << "SKIP: directory symlink unavailable: " << error.message() << '\n';
    }
    resolver::ScanOptions options;
    options.recursive = true;
    check(scan(f.root, options) == std::vector<fs::path>{f.root / "a.mp3"},
          "No symlink entries traversed");
}

void refresh_integration() {
    // Contract: successful scans feed the pure editor; failure leaves the prior snapshot intact.
    Fixture f;
    f.file("b.mp3");
    Playlist initial({DirectoryEntry{1, f.root, {}}});
    ItemId next_id = 2;
    auto allocate = [&] { return next_id++; };
    const auto first = edit::refresh_directory(initial, 1, scan(f.root), allocate);
    f.file("a.mp3");
    const auto second = edit::refresh_directory(first, 1, scan(f.root), allocate);
    check(second.at(1)->id == first.at(0)->id, "Survivor retains identity after insertion");
    fs::remove(f.root / "a.mp3");
    const auto third = edit::refresh_directory(second, 1, scan(f.root), allocate);
    check(third.size() == 1 && third.at(0)->id == first.at(0)->id, "Disappearance reconciled");
    fs::remove_all(f.root);
    auto result = resolver::scan_directory(f.root);
    check(std::holds_alternative<resolver::ScanFailure>(result), "Removed directory fails");
    check(third.size() == 1, "Caller keeps last successful snapshot");
}

} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"Ordered files and extension policy", ordered_files},
        {"Equivalent root spellings", root_aliases},
        {"Shallow and recursive scanning", nested_files},
        {"Unicode filenames and directory components", unicode_files},
        {"Empty success and scan failures", scan_failures},
        {"Symlink exclusion", symlink_policy},
        {"Directory refresh integration", refresh_integration},
    };
    int failures = 0;
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "PASS: " << test.name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL: " << test.name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
