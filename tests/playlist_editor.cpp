// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/playlist_editor.hpp"
#include "core/playback_order.hpp"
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

template <typename Operation> void rejects(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::out_of_range&) {
        return;
    }
    throw std::runtime_error("Invalid operation was accepted");
}

MediaItem file(ItemId id, const std::filesystem::path& path) {
    return {id, LocalFile{path}, {}};
}

void configured_edits() {
    // Contract: edits address top-level entries by ID and preserve all surviving
    // occurrence identities; move destinations are final top-level positions.
    const Playlist original(
        {file(1, test::absolute_path("a")),
         DirectoryEntry{2, test::absolute_path("dir"), {file(3, test::absolute_path("dir/b"))}}});
    const auto added = edit::insert(original, 1, file(4, test::absolute_path("a")));
    const auto moved = edit::move(added, 2, 0);
    const auto removed = edit::remove(moved, 1);
    check(original.size() == 2, "Original unchanged");
    check(added.index_of(4) == 1, "Duplicate path is a separate occurrence");
    check(moved.index_of(3) == 0, "Directory moves as a unit");
    check(removed.size() == 2 && removed.index_of(4) == 1, "Surviving identity preserved");
    check(!removed.index_of(1), "Removed occurrence absent");
    check(edit::remove(removed, 2).size() == 1, "Removing folder removes children");
    check(edit::move(moved, 2, 2).index_of(3) == 2, "Move to final position");
}

void locator_edits() {
    // Contract: unchanged locators preserve identity and metadata; changed
    // locators replace the occurrence, avoiding stale playback/probe results.
    auto media = file(1, test::absolute_path("a"));
    media.metadata.title = "Original";
    const Playlist original(
        {media,
         DirectoryEntry{2, test::absolute_path("dir"), {file(3, test::absolute_path("dir/b"))}}});
    const auto same = edit::configure_media(original, 1, 0, LocalFile{test::absolute_path("a")});
    check(same.at(0)->id == 1 && same.at(0)->metadata.title == "Original", "No-op retains data");
    const auto changed =
        edit::configure_media(original, 1, 4, RemoteMedia{"https://example.org/a"});
    check(changed.at(0)->id == 4 && changed.at(0)->metadata.title.empty(), "New media identity");
    const auto folder = edit::configure_directory(changed, 2, 5, test::absolute_path("other"));
    check(folder.size() == 1 && !folder.index_of(3), "Changed directory clears old children");
    check(std::get<DirectoryEntry>(folder.entries()[1]).id == 5, "New folder identity");
    check(edit::configure_directory(original, 2, 0, test::absolute_path("dir")).index_of(3) == 1,
          "Same folder retained");
    rejects([&] {
        (void)edit::configure_media(original, 1, 1, LocalFile{test::absolute_path("new")});
    });
    rejects([&] { (void)edit::update_metadata(changed, 1, {}); });
    rejects([&] { (void)edit::refresh_directory(folder, 2, {}, [] { return 6; }); });
}

void refresh_identity() {
    // Contract: successful refresh follows resolver ordering, retains surviving
    // paths and metadata, and assigns fresh IDs to newly discovered paths.
    auto b = file(3, test::absolute_path("dir/b"));
    b.metadata.artist = "Artist";
    const Playlist original({file(1, test::absolute_path("dir/b")),
                             DirectoryEntry{2,
                                            test::absolute_path("dir"),
                                            {b, file(4, test::absolute_path("dir/c"))}}});
    ItemId next_id = 5;
    const auto allocate = [&] { return next_id++; };
    const std::filesystem::path paths[] = {test::absolute_path("dir/a"),
                                           test::absolute_path("dir/b")};
    const auto refreshed = edit::refresh_directory(original, 2, paths, allocate);
    check(refreshed.at(0)->id == 1, "Standalone duplicate unaffected");
    check(refreshed.at(1)->id == 5, "New file receives new ID");
    check(refreshed.at(2)->id == 3 && refreshed.at(2)->metadata.artist == "Artist",
          "Survivor retains metadata");
    check(!refreshed.index_of(4) && original.index_of(4) == 2, "Removal affects only new revision");
    const auto repeated = edit::refresh_directory(refreshed, 2, paths, allocate);
    check(repeated.at(1)->id == 5 && next_id == 6, "Unchanged scan allocates nothing");
    const auto empty = edit::refresh_directory(repeated, 2, {}, allocate);
    check(empty.size() == 1, "Successful empty scan removes children, not folder");
    const auto restored = edit::refresh_directory(empty, 2, paths, allocate);
    check(restored.at(1)->id == 6 && restored.at(2)->id == 7,
          "Reappearing paths receive fresh IDs");
}

void invalid_edits() {
    // Contract: directory children cannot be structurally edited individually;
    // invalid positions and identities are rejected without changing the source.
    const Playlist original(
        {file(1, test::absolute_path("a")),
         DirectoryEntry{2, test::absolute_path("dir"), {file(3, test::absolute_path("dir/b"))}}});
    rejects([&] { (void)edit::remove(original, 3); });
    rejects([&] { (void)edit::move(original, 3, 0); });
    rejects([&] {
        (void)edit::configure_media(original, 3, 4, LocalFile{test::absolute_path("new")});
    });
    rejects([&] { (void)edit::insert(original, 3, file(4, test::absolute_path("new"))); });
    rejects([&] { (void)edit::move(original, 1, 2); });
    rejects([&] { (void)edit::insert(original, 0, file(3, test::absolute_path("new"))); });
    rejects([&] { (void)edit::update_metadata(original, 2, {}); });
    const std::filesystem::path duplicate[] = {test::absolute_path("dir/a"),
                                               test::absolute_path("dir/a")};
    const std::filesystem::path new_path[] = {test::absolute_path("dir/a")};
    int calls = 0;
    rejects([&] {
        (void)edit::refresh_directory(original, 2, duplicate, [&] {
            ++calls;
            return 4;
        });
    });
    check(calls == 0, "Malformed scan rejected before allocation");
    rejects([&] { (void)edit::refresh_directory(original, 2, new_path, [] { return 3; }); });
    check(original.size() == 2 && original.index_of(3) == 1, "Original remains valid");
}

void metadata_edits() {
    // Contract: metadata can be updated for any playable occurrence, without
    // changing membership, ordering or identity, including directory children.
    const Playlist original(
        {file(1, test::absolute_path("a")),
         DirectoryEntry{2, test::absolute_path("dir"), {file(3, test::absolute_path("dir/b"))}}});
    Metadata tags;
    tags.title = "New title";
    tags.duration = std::chrono::seconds(12);
    const auto updated = edit::update_metadata(original, 3, tags);
    check(updated.at(1)->display_name() == "New title", "Child tags updated");
    check(updated.at(1)->metadata.duration == std::chrono::seconds(12), "Duration updated");
    check(updated.index_of(3) == original.index_of(3), "Position unchanged");
    check(original.at(1)->metadata.title.empty(), "Old snapshot unchanged");
    check(edit::update_metadata(updated, 1, tags).at(0)->metadata.title == "New title",
          "Standalone tags updated");
}

std::vector<ItemId> ids(const Playlist& playlist) {
    std::vector<ItemId> result;
    for (std::size_t i = 0; i < playlist.size(); ++i) {
        result.push_back(playlist.at(i)->id);
    }
    return result;
}

void reconcile_after_edit() {
    // Contract: the controller can reconcile independently after a mutation;
    // removing the current occurrence does not erase the traversal cursor.
    const Playlist original({file(1, test::absolute_path("a")), file(2, test::absolute_path("b")),
                             file(3, test::absolute_path("c"))});
    PlaybackOrder order(42);
    order.reset(ids(original));
    check(order.next() == 1, "First item selected");
    const auto changed = edit::remove(original, 1);
    order.reconcile(ids(changed));
    check(order.current() == 1, "Removed current identity retained");
    check(order.next() == 2, "Next surviving candidate selected");
    check(!order.previous(), "Removed historical item is skipped");
}

} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"Configured edits preserve surviving occurrences", configured_edits},
        {"Locator changes replace identities; no-ops preserve data", locator_edits},
        {"Refresh reconciles paths and preserves surviving identities", refresh_identity},
        {"Invalid mutations leave input snapshots untouched", invalid_edits},
        {"Metadata edits preserve membership and identity", metadata_edits},
        {"Traversal reconciles independently after playlist edit", reconcile_after_edit},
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
