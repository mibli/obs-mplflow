<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Building MPLFlow

Requires CMake 3.20+, a C++20 compiler, threads, Boost 1.75+ (JSON), Qt 6 Widgets and the installed libobs and OBS frontend SDKs for the full plugin. Optional metadata extraction uses pkg-config and FFmpeg development libraries. Qt Test is required when building Qt tests. OBS 32.2.2 is the historical host reference, not a pinned SDK requirement.
Boost.JSON is compiled from its headers in a dedicated translation unit; GCC
LTO is disabled only for that vendor implementation to avoid the observed
array-relocation diagnostics. Our codec retains ordinary optimization and
diagnostics. No shared Boost.JSON dependency is introduced. An available Lua
interpreter enables the optional standalone overlay contract test.

Acceptance mode is recommended for native playback; strict mode remains the default. Set `BUILD_METADATA_PROVIDER=OFF` to omit metadata extraction.

## Native Linux installation

For a system-wide installation, configure the build with the same prefix and
library directory as your installed OBS (on Arch Linux, `/usr` and `lib`):

```sh
cmake -S . -B build-obs \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_LIBDIR=lib \
  -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=ON \
  -DBUILD_JSON_CODEC=ON -DBUILD_OBS_PLUGIN=ON \
  -DBUILD_OBS_QT_EDITOR=ON -DOBS_ACCEPT_UNVERIFIED_ENDS=ON
cmake --build build-obs -j
ctest --test-dir build-obs --output-on-failure
# Optional: inspect the package tree without installing anything on the system.
DESTDIR="$PWD/stage" cmake --install build-obs
```

Close OBS and remove any previous manually installed copy of MPLFlow before
installing the new module. Do not delete the scene collection or source settings.
Use `sudo cmake --install build-obs` for the system-wide manual installation,
or use the Arch package below to let pacman track the installed files. Do not mix
both methods. Restart OBS and inspect its log for `obs-mplflow.so`.

The install rules use `GNUInstallDirs`, install only the loadable module, its
required data directory (with a resource README so packaging tools do not drop
an empty directory), the GPL license (repository documentation stays online), and honor
`DESTDIR` and `cmake --install --prefix`. No test executable, standalone preview,
private static library, fixture, or user configuration is installed.

| SDK layout (`MPLFLOW_OBS_LAYOUT`) | Module (relative to prefix) | Data directory (relative to prefix) |
| --- | --- | --- |
| `legacy` (OBS 32 and earlier) | `lib/obs-plugins/obs-mplflow.so` | `share/obs/obs-plugins/obs-mplflow/` |
| `modern` (OBS 33 and later) | `lib/obs-modules/plugins/obs-mplflow.so` | `share/obs/obs-modules/plugins/obs-mplflow/` |

`auto` is the default: select the layout from the installed libobs CMake SDK
version, not an exact dependency pin. If the SDK version is unavailable, fall
back to legacy with a warning. A distribution's own OBS build may use different
paths: override the layout or `MPLFLOW_OBS_MODULE_DIR` and `MPLFLOW_OBS_DATA_DIR`
(relative destinations are recommended). For multiarch installations, set
`CMAKE_INSTALL_LIBDIR` to match the actual OBS plugin directory. The OBS 33
[release notes](https://obsproject.com/blog/obs-studio-33-0-release-notes) describe
the loader transition; the [33.0.3 Flatpak build definition](https://github.com/obsproject/obs-studio/blob/33.0.3/build-aux/com.obsproject.Studio.json)
also identifies the modern Linux system directories. Legacy loading remains
supported during the transition; neither layout implies that the plugin ABI has
been validated against all SDK versions.

### Per-user installation (legacy OBS layout)

For the previously tested native Linux OBS 32 user-plugin layout, configure the
same plugin build with these additional cache options instead of `/usr`:

```sh
cmake -S . -B build-obs \
  -DCMAKE_INSTALL_PREFIX="$HOME/.config/obs-studio/plugins/obs-mplflow" \
  -DMPLFLOW_OBS_MODULE_DIR=bin/64bit -DMPLFLOW_OBS_DATA_DIR=data
cmake --build build-obs -j
cmake --install build-obs
```

This configure command assumes the plugin options were enabled already. Use a
separate build directory when maintaining both installation profiles, or clear
the two destination overrides before switching back to a system-wide build.
This layout is also a legacy fallback for OBS 33; for a different host layout,
use the matching explicit destinations. Flatpak and Windows installation are
not implemented by these system install rules. A pre-MPLFlow prototype (v30 or
earlier) has a different source identity: remove the old module and recreate
its sources in a backed-up scene collection.

### Arch Linux / AUR preparation

The release recipe template is under `packaging/aur/`. Generate a checksummed
recipe from a published GitHub tag using `prepare-release.sh` as described in
that directory, then run `makepkg -si` in the generated directory as your normal
user. Close OBS before installing/upgrading and remove the old manual module
first. See `packaging/aur/README.md` in the source tree for dependencies,
clean-chroot testing, uninstallation and the release/AUR submission checklist.
The package is available on the [AUR](https://aur.archlinux.org/packages/obs-mplflow). Use the same system libobs, Qt and
FFmpeg as the installed OBS; rebuild after ABI-changing upgrades.

## Developer builds

Standalone preview: configure with `BUILD_PREVIEW=ON` and `BUILD_OBS_PLUGIN=OFF`; run `mplflow-preview` from the build directory. It uses a silent simulated player. Core-only verification:

```sh
cmake -S . -B build-core -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=OFF -DBUILD_JSON_CODEC=OFF
cmake --build build-core -j
ctest --test-dir build-core --output-on-failure
```

Enable `BUILD_JSON_CODEC` for persistence and source integration tests. Test both values of `OBS_ACCEPT_UNVERIFIED_ENDS`. The isolated `BUILD_OBS_PLAYER` target needs libobs; the loadable module also needs JSON. With `BUILD_OBS_QT_EDITOR=OFF` the module has no manager or frontend scene automation. The fake OBS API is test-only and cannot establish actual SDK compatibility.

## Portable core presets and CI

The dependency-free contracts can also be built with the checked-in CMake
presets. On Linux, install Ninja and a C++20 compiler and run:

```sh
cmake --preset linux-core
cmake --build --preset linux-core --parallel
ctest --preset linux-core
```

On Windows x64, install Visual Studio 2022 with the Desktop development with
C++ workload and Windows SDK, and CMake 3.21 or newer (required by the VS 2022
generator). From a terminal in the source directory:

```powershell
cmake --preset windows-core
cmake --build --preset windows-core --parallel
ctest --preset windows-core
```

Both presets disable Qt, FFmpeg, Boost.JSON and the real OBS targets. They
still build the production playback adapter against the test-only OBS double.
Windows uses the Release configuration of a multi-config generator; Linux
uses a single-config Release Ninja build. Linux-only installation and AUR
contracts are not registered on Windows. The GitHub Actions core workflow
runs these same commands on pushes and pull requests.

Synthetic test paths use `tests/support/test_paths.hpp`; real filesystem tests
use temporary directories. The Windows-specific persistence cases check UNC
and drive-relative semantics without accessing a network share. MSVC builds
use `/utf-8` for source and execution character sets. A passing core CI run
does not establish Windows OBS plugin compatibility. Full SDK acquisition,
JSON/Qt/FFmpeg Windows verification and Windows installation are subsequent
increments. Existing explicit CMake options and Linux package builds are unchanged.

The root `CMakeLists.txt` declares options, portable libraries, adapters and
composition roots in dependency order. `cmake/Testing.cmake` registers the
contracts after production targets exist; `cmake/InstallObsModule.cmake`
contains installation layout selection.

## Remote playback smoke test

Use a disposable source at 100% speed with completion switching disabled initially. To test a finite HTTP resource without depending on external stream availability, run from the project root:

```sh
python3 -m http.server 8765 --bind 127.0.0.1 --directory tests/fixtures
```

Keep the server running during the test and add `http://127.0.0.1:8765/tagged.flac` as a URL. The short synthetic fixture should finish under acceptance mode; follow it with a local track. For pause/stop, use a longer trusted media file served from a test-only directory, or a known direct radio stream. Check an unreachable URL (e.g. a nonexistent path on the test server), seek rejection, manual stop/skip, source removal while opening/playing, and restoration across OBS restart. For a live stream, also test network interruption and confirm that ambiguous endings follow the configured policy. Use trusted HTTPS media separately to exercise TLS support. No network services are required for CTest; this is an optional live-host check.

## Release preparation

See [release checklist and readiness review](docs/RELEASING.md) before publishing
new tags or AUR metadata.
