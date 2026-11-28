# Playlist preview — first vertical slice

A standalone C++20/Qt 6 prototype. No OBS, FFmpeg or upstream plugin code is required. This is a new experimental implementation, not a patch to the existing plugin. Licensing for a future distributed plugin is deliberately not decided here.

## Build on Manjaro / Arch

With GCC, CMake and Qt 6 base installed (`sudo pacman -S --needed gcc cmake qt6-base`):

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/playlist-preview
```

Core-only build (no Qt):

```sh
cmake -S . -B build-core -DBUILD_PREVIEW=OFF
cmake --build build-core
ctest --test-dir build-core --output-on-failure
```

## Prototype scope

The sample entries are illustrative, not real media. Expand/collapse folders, select rows, double-click a media item to simulate playback, and stop mock playback. Playing rows have a play icon and bold text; folder children are muted visually but selectable. A collapsed directory containing the active item is marked too. The order column is sequential, not a shuffle implementation. Metadata is supplied by fixtures; files are not scanned or decoded.

## Boundaries

- `playlist-core`: standard C++ types and immutable-by-contract playlist snapshots. Hierarchical storage and derived flat indexing; no second media array. IDs identify occurrences rather than filenames. The caller supplies and preserves IDs across revisions. Folder children are a flat collection; production resolution will produce local files only.
- `playlist-qt`: read-only `QAbstractItemModel` adapter retaining a shared snapshot. Model calls and snapshot updates belong on the GUI thread. Snapshot replacement currently uses a full model reset; incremental updates and selection/expansion restoration are deferred.
- `playlist-preview`: fixture data and mock transport interaction. The adapter's `setPlaying` method is a temporary presentation input; the eventual controller will supply this together with playlist/traversal state in a coherent snapshot.

No background threads or mutexes are introduced yet: there is no concurrent mutation in this slice. Future publication will synchronize immutable snapshots at the controller boundary, not on every Qt data access.

## Next steps

Validate the Qt model in the standalone app, ideally with `QAbstractItemModelTester`; add stable selection/expansion restoration, directory resolution and refresh, then the independent PlaybackOrder and controller. Add OBS and FFmpeg adapters only once the domain contracts are exercised.

## Verification

The core target and tests were compiled and executed successfully with GCC/CMake in the generation environment. Qt 6 development packages were unavailable there; the preview has not been compiled or run there.

## Second preview iteration

The side toolbar supports adding files, folders and URLs, removing and reordering top-level entries, and changing their locators. Folder children remain read-only but playable. New directories are empty until a resolver is implemented; Refresh reports that limitation. Transport is mock playback only. Loop, shuffle, visibility/restart policy, hardware decoding, close-on-inactive, automatic directory refresh and speed are UI controls only; no policy or decoder is connected. The preview resets the model and expands folders after edits; it restores the edited top-level selection where possible. Removing or changing the active item stops mock playback; production behavior will follow the design contract. Video preview is intentionally deferred to the OBS adapter.

## Formatting

The repository includes `.clang-format` (four spaces, 100 columns, left-aligned pointers). Run from the repository root:

```sh
find src tests tools -type f \( -name '*.cpp' -o -name '*.hpp' \) -exec clang-format -i {} +
```

Tests are named by contract, and each assertion has a diagnostic message. Use `ctest --test-dir build -V` to see individual contract results. The core tests pass in this iteration. Qt development headers are unavailable in the generation environment; the GUI has not been compiled here. In v3 all C++ files were formatted using clangd’s integrated clang-format engine and a second pass confirmed no further edits.

## Third preview iteration

The playlist manager and mock transport are separate windows. The transport is the primary window; its playlist button reopens the manager. OK closes the manager without rolling back live edits. Defaults resets playback settings only (not the playlist). There is no video preview. Playlist editing and transport use theme icons with Qt standard-icon fallbacks and accessible tooltips. Double-click playback is still available in the manager. Transport play/pause, stop, previous/next, simulated progress, seeking and elapsed/remaining time share the same mock state. Unknown-duration media cannot be seeked in the mock. Playback settings remain illustrative; the real traversal and OBS adapters are not connected. C++20 UTF-8 filesystem path construction replaces deprecated `u8path`.
