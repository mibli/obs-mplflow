// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/playlist.hpp"
#include "support/test_paths.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace playlist;

namespace {

void check(bool condition, std::string_view description) {
    if (!condition) {
        throw std::runtime_error(std::string(description));
    }
}

MediaItem file(ItemId id, const std::filesystem::path& path) {
    return {id, LocalFile{path}, {}};
}

void flattened_access() {
    // Contract: folders contribute their children in order; empty folders contribute nothing.
    const Playlist playlist({file(1, test::absolute_path("music/a.mp3")),
                             DirectoryEntry{2,
                                            test::absolute_path("music"),
                                            {file(3, test::absolute_path("music/b.mp3"))}},
                             DirectoryEntry{4, test::absolute_path("empty"), {}},
                             file(5, test::absolute_path("music/a.mp3"))});
    check(playlist.size() == 3, "Only playable items count");
    check(playlist.at(0) && playlist.at(0)->id == 1, "First standalone item");
    check(playlist.at(1) && playlist.at(1)->id == 3, "Directory child follows standalone item");
    check(playlist.at(2) && playlist.at(2)->id == 5, "Empty directory is skipped");
    check(!playlist.at(3), "Out-of-range index returns null");
    check(playlist.index_of(3) == 1, "Child identity resolves to flattened position");
    check(!playlist.index_of(2), "Directory identity is not playable");
    check(!playlist.index_of(999), "Unknown identity has no position");
}

void display_names() {
    // Contract: embedded title takes precedence, with filename/URL as fallback.
    auto item = file(1, test::absolute_path("music/a.mp3"));
    check(item.display_name() == "a.mp3", "Filename fallback");
    item.metadata.title = "A";
    check(item.display_name() == "A", "Embedded title takes precedence");
    const MediaItem remote{2, RemoteMedia{"https://example.org"}, {}};
    check(remote.display_name() == "https://example.org", "URL fallback");
}

void refreshed_identity() {
    // Contract: a new revision may change indices but does not mutate an older snapshot.
    const auto a = file(1, test::absolute_path("music/a.mp3"));
    const auto b = file(3, test::absolute_path("music/b.mp3"));
    const Playlist original({a, DirectoryEntry{2, test::absolute_path("music"), {b}}});
    const Playlist refreshed(
        {a, DirectoryEntry{2,
                           test::absolute_path("music"),
                           {file(4, test::absolute_path("music/new.mp3")), b}}});
    check(original.index_of(3) == 1, "Old revision retains original position");
    check(refreshed.index_of(3) == 2, "Same identity moves in refreshed revision");
}

void empty_playlist() {
    // Contract: an empty playlist has no playable positions.
    const Playlist playlist;
    check(playlist.size() == 0, "Empty size");
    check(!playlist.at(0), "Empty playlist has no first item");
}

void unique_identity() {
    // Contract: IDs identify occurrences, not paths; duplicates and zero are invalid.
    const auto a = file(1, test::absolute_path("music/a.mp3"));
    const auto b = file(2, test::absolute_path("music/a.mp3"));
    check(Playlist({a, b}).size() == 2, "Duplicate paths with distinct IDs are valid");
    for (const auto& entries :
         {std::vector<Entry>{a, a},
          std::vector<Entry>{file(0, test::absolute_path("music/zero.mp3"))},
          std::vector<Entry>{a, DirectoryEntry{3, test::absolute_path("music"), {a}}}}) {
        bool rejected = false;
        try {
            const Playlist invalid(entries);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "Invalid identity must be rejected");
    }
}

} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {{"Flattened access preserves configured order", flattened_access},
                          {"Display names use metadata with locator fallback", display_names},
                          {"Refresh preserves identity and old revisions", refreshed_identity},
                          {"Empty playlists expose no media", empty_playlist},
                          {"Occurrence IDs are unique and nonzero", unique_identity}};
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
