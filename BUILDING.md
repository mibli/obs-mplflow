<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Building MPLFlow

Requires CMake 3.20+, a C++20 compiler, threads, Boost 1.75+ (JSON), Qt 6 Widgets and the installed libobs and OBS frontend SDKs for the full plugin. Optional metadata extraction uses pkg-config and FFmpeg development libraries. Qt Test is required when building Qt tests. OBS 32.2.2 is the historical host reference, not a pinned SDK requirement.

```sh
cmake -S . -B build-obs \
  -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=ON \
  -DBUILD_JSON_CODEC=ON -DBUILD_OBS_PLUGIN=ON \
  -DBUILD_OBS_QT_EDITOR=ON -DOBS_ACCEPT_UNVERIFIED_ENDS=ON
cmake --build build-obs -j
ctest --test-dir build-obs --output-on-failure
```

Acceptance mode is recommended for native playback; strict mode remains the default. Set `BUILD_METADATA_PROVIDER=OFF` to omit metadata extraction.

Close OBS before manually installing on a conventional native Linux OBS installation (remove the old prototype module if upgrading from v30 or earlier):

```sh
plugin="$HOME/.config/obs-studio/plugins/obs-mplflow"
mkdir -p "$plugin/bin/64bit" "$plugin/data"
install -m 755 build-obs/obs-mplflow.so "$plugin/bin/64bit/obs-mplflow.so"
```

Other installation layouts (including Flatpak) may differ. Back up the scene collection and recreate old prototype sources; there is no source-ID migration. Restart OBS and inspect its log. Standard CMake install and packaging are planned, not implemented yet.

## Developer builds

Standalone preview: configure with `BUILD_PREVIEW=ON` and `BUILD_OBS_PLUGIN=OFF`; run `mplflow-preview` from the build directory. It uses a silent simulated player. Core-only verification:

```sh
cmake -S . -B build-core -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=OFF -DBUILD_JSON_CODEC=OFF
cmake --build build-core -j
ctest --test-dir build-core --output-on-failure
```

Enable `BUILD_JSON_CODEC` for persistence and source integration tests. Test both values of `OBS_ACCEPT_UNVERIFIED_ENDS`. The isolated `BUILD_OBS_PLAYER` target needs libobs; the loadable module also needs JSON. With `BUILD_OBS_QT_EDITOR=OFF` the module has no manager or frontend scene automation. The fake OBS API is test-only and cannot establish actual SDK compatibility.

## Remote playback smoke test

Use a disposable source at 100% speed with completion switching disabled initially. To test a finite HTTP resource without depending on external stream availability, run from the project root:

```sh
python3 -m http.server 8765 --bind 127.0.0.1 --directory tests/fixtures
```

Keep the server running during the test and add `http://127.0.0.1:8765/tagged.flac` as a URL. The short synthetic fixture should finish under acceptance mode; follow it with a local track. For pause/stop, use a longer trusted media file served from a test-only directory, or a known direct radio stream. Check an unreachable URL (e.g. a nonexistent path on the test server), seek rejection, manual stop/skip, source removal while opening/playing, and restoration across OBS restart. For a live stream, also test network interruption and confirm that ambiguous endings follow the configured policy. Use trusted HTTPS media separately to exercise TLS support. No network services are required for CTest; this is an optional live-host check.
