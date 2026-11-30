<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Building MPLFlow

Requires CMake 3.20+, a C++20 compiler, threads, Boost 1.75+ (JSON), Qt 6 Widgets and the installed libobs and OBS frontend SDKs for the full plugin. Optional metadata extraction uses pkg-config and FFmpeg development libraries. Qt Test is required for the additional model invariant checks (enabled by default); the project-specific Qt contracts need only Qt Widgets. OBS 32.2.2 is the historical host reference, not a pinned SDK requirement.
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
use the matching explicit destinations. Flatpak installation is not implemented by these system install rules.
For Windows, see the OBS 33 package instructions below. A pre-MPLFlow prototype (v30 or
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

On Windows x64, install Visual Studio 2026 with the Desktop development with
C++ workload and Windows SDK, and CMake 4.2 or newer (required by the VS 18
generator). If migrating from VS2022, move aside or remove the old
`build/windows-core` and `build/windows-dependencies` build trees before
configuring; CMake cannot switch generators in-place. Move them aside to
retain downloaded dependency archives. From a terminal in the source directory:

```powershell
cmake --preset windows-core
cmake --build --preset windows-core --parallel
ctest --preset windows-core
```

Both presets disable Qt, FFmpeg, Boost.JSON and the real OBS targets. They
still build the production playback adapter against the test-only OBS double.
Windows uses the Release configuration of a multi-config generator; Linux
uses a single-config Release Ninja build. Installation contracts run on both
platforms; AUR release preparation remains Linux-only. The GitHub Actions core workflow
runs these same commands on pushes and pull requests.

Synthetic test paths use `tests/support/test_paths.hpp`; real filesystem tests
use temporary directories. The Windows-specific persistence cases check UNC
and drive-relative semantics without accessing a network share. MSVC builds
use `/utf-8` for source and execution character sets. The Windows `C:/`
root in the test helper is a lexical fixture, not a reference to an installed
drive; tests performing I/O use real temporary directories. The initial core
CI run passed on Linux and MSVC (see the development handoff). A passing core
CI run does not establish Windows OBS plugin compatibility. Existing explicit
CMake options and Linux package builds are unchanged.

The root `CMakeLists.txt` declares options, portable libraries, adapters and
composition roots in dependency order. `cmake/Testing.cmake` registers the
contracts after production targets exist; `cmake/InstallObsModule.cmake`
contains installation layout selection.

## Windows dependency acquisition (development only)

The `windows-dependencies` preset builds the standalone Qt preview, JSON codec,
FFmpeg metadata adapter and the portable contracts, including the production
OBS adapter compiled against the test double. It intentionally does **not**
build a loadable OBS module yet. This isolates the dependency and MSVC adapter
checks from libobs SDK preparation and actual Windows host testing.

Use a native Windows x64 environment with Visual Studio 2026 (Desktop
development with C++ workload and Windows SDK) and CMake 4.2 or newer:

```powershell
cmake --preset windows-dependencies
cmake --build --preset windows-dependencies --parallel
ctest --preset windows-dependencies
```

The first configure downloads only the dependency families needed by the
selected targets. Subsequent configurations reuse their cached archives and
extractions. The preset uses Release, not Debug, to match the supplied SDKs.
No separate Boost build, pkg-config or manually installed Qt is necessary.
The GitHub Actions `Windows dependency contracts` workflow runs the same
commands, caching the original archives and re-verifying their hashes locally.
The existing core workflow remains independent.

Windows Qt contracts use the `minimal` QPA platform plugin, which is present
in the OBS Qt SDK. Other platforms retain `offscreen`. For diagnosing a
Windows test startup failure, run:

```powershell
ctest --preset windows-dependencies -R qt-playlist-model-tests -V
```

The official OBS Qt archive does not ship Qt Test. The `windows-dependencies`
preset sets `MPLFLOW_QT_MODEL_TESTER=OFF`, disabling only the optional
`QAbstractItemModelTester` invariant checker. All project-specific model and
window contracts still build and run with Qt Widgets. Ordinary builds keep the
checker enabled by default and require Qt Test if Qt contracts are built.
For a compatible full local Qt SDK, override the preset with
`-DMPLFLOW_QT_MODEL_TESTER=ON`. Do not mix Qt Test from another SDK into the OBS
Qt distribution.

`MPLFLOW_FETCH_DEPENDENCIES` is OFF by default and is supported only on native
Windows/MSVC x64 with the Visual Studio generator. The Linux/AUR path continues
to use system packages and never performs these downloads. The pinned Windows
bundles are selected to match [OBS 33.0.3's dependency manifest](https://github.com/obsproject/obs-studio/blob/33.0.3/CMakePresets.json).
This is a build reference, not a new minimum OBS version for Linux.

| Dependency | Pinned source | Purpose |
| --- | --- | --- |
| Qt 6 | [obs-deps 2026-10-23](https://github.com/obsproject/obs-deps/releases/tag/2026-10-23), x64 Qt archive | Widgets (Qt Test not included) |
| FFmpeg and supporting libraries | Same obs-deps release, x64 general archive | Metadata adapter; compatible Qt/OBS SDK dependencies |
| Boost headers | [Boost 1.89.0](https://archives.boost.io/release/1.89.0/source/) | Existing compiled-header JSON implementation |
| libobs / frontend API | [OBS 33.0.3](https://github.com/obsproject/obs-studio/releases/tag/33.0.3) pinned source commit | Real module build in `windows-obs` |

URLs and SHA-256 pins live in `cmake/WindowsDependencies.cmake`. The helper
in `cmake/DependencyArchive.cmake` verifies archive bytes (including cached
files), checks expected extraction paths and publishes an extraction only on
success. It is not a full integrity scan of every extracted file; delete a
modified extraction to restore it from the verified archive. Downloads and
SDK caches are build artifacts and must not be committed or installed with
MPLFlow. CTest sets SDK DLL and Qt plugin search paths in the test processes,
not the system environment.

### Local dependency overrides

If you already have compatible x64 SDKs, use explicit paths to their extracted
roots. Supply only the roots you wish to override; other enabled dependency
families are acquired automatically. Ensure Qt and the general SDK match the
intended OBS runtime. Use a fresh build directory when changing Qt or OBS SDKs to
avoid CMake retaining component package locations from a previous SDK.

| CMake cache option | Meaning |
| --- | --- |
| `MPLFLOW_DEPENDENCY_CACHE` | Archive/extraction cache (default: `build/windows-dependencies/deps` in the preset) |
| `MPLFLOW_WINDOWS_QT_ROOT` | Root containing `lib/cmake/Qt6/Qt6Config.cmake` |
| `MPLFLOW_FFMPEG_ROOT` | General obs-deps SDK root containing `include/libavformat` and `lib` |
| `MPLFLOW_WINDOWS_BOOST_ROOT` | Root containing `boost/json/src.hpp` |

For example:

```powershell
cmake --preset windows-dependencies -DMPLFLOW_DEPENDENCY_CACHE=D:/mplflow-deps
```

Without automatic acquisition, supply the existing CMake package search paths
and, on Windows, `MPLFLOW_FFMPEG_ROOT` for the metadata SDK. Windows FFmpeg
headers and import libraries are discovered together by
`cmake/WindowsFFmpeg.cmake`; Linux still uses pkg-config.

### Optional standalone preview

After the default preset build, the preview can be started from a PowerShell
session with the fetched SDK DLLs and Qt platform plugin available. With the
default cache location and no overrides:

```powershell
$deps = (Resolve-Path build/windows-dependencies/deps).Path
$qt = Join-Path $deps 'windows-deps-qt6-2026-10-23-x64/extracted'
$general = Join-Path $deps 'windows-deps-2026-10-23-x64/extracted'
$env:PATH = "$qt/bin;$general/bin;$env:PATH"
$env:QT_PLUGIN_PATH = "$qt/plugins"
& ./build/windows-dependencies/Release/mplflow-preview.exe
```

The preview remains a silent simulated player. It is not the Windows OBS
plugin. The full plugin has its own preset below.

## Windows OBS module

OBS 33's official Windows toolchain is Visual Studio 2026 with Windows SDK
10.0.26100.0. Install the Desktop development with C++ workload (including
x86 and x64 tools), Git, and CMake 4.2+ for the Visual Studio 18 generator.
All Windows presets inherit the same VS 18 generator from `windows-core`.

```powershell
cmake --preset windows-obs
cmake --build --preset windows-obs --parallel 2
ctest --preset windows-obs -V
```

The first configure fetches the pinned OBS 33.0.3 Git commit and prepares a
Release SDK in `build/windows-obs/obs-sdk`. It runs OBS's own CMake in a
separate build directory with frontend UI, core modules, scripting and browser
disabled, builds `obs-frontend-api` (which builds libobs), and installs its
Development component. OBS may also configure x86 helper targets and acquire
its pinned x86 dependencies. No full OBS executable is built. The existing
verified x64 archives seed upstream's cache when available; the SDK build
uses upstream's own dependency bootstrap. The installed SDK prefix is added
to `CMAKE_PREFIX_PATH` before loading libobs so its transitive SDK packages
(such as w32-pthreads) are discoverable. Git fetch and the nested build may
need considerable disk space. Subsequent configurations reuse the build tree.

`MPLFLOW_WINDOWS_OBS_ROOT` optionally selects an existing compatible installed
SDK instead of fetching and building OBS. Qt and FFmpeg must still match the
intended OBS runtime. `MPLFLOW_OBS_SDK_JOBS` controls nested build parallelism
(default 2). The preset is Release-only to match the supplied binaries. For
non-preset builds, use a separate build directory and compatible generator.

The expected output is `build/windows-obs/Release/obs-mplflow.dll`.
The maintainer reports successful VS2026 CI and local builds, both installation
methods and all nine Windows host QA checks for increment 5.

### Windows OBS 33 installation and ZIP

Stage the Release plugin into a clean directory (use a new directory or remove
only a previous disposable staging tree):

```powershell
cmake --install build/windows-obs --config Release --prefix "$PWD/build/windows-obs/package"
```

The `windows-obs` preset defaults its install prefix to this same staging
directory, so `cmake --build --preset windows-obs --target INSTALL` also
stages the plugin without modifying OBS. The install prefix is the
**plugins root**, not the individual plugin folder.
The resulting tree is:

```text
package/
  obs-mplflow/
    obs-mplflow.dll
    LICENSE
    data/
      README.md
```

The Windows OBS CI workflow stages and verifies exactly these files after
successful tests, then uploads the directory as the downloadable GitHub Actions
ZIP `obs-mplflow-windows-obs33-x64-development`. On version tags the release job
creates a single versioned ZIP from that same staged artifact and attaches it
to a draft GitHub Release. There is no nested ZIP or installer.
For a local ZIP, run:

```powershell
Compress-Archive -Path build/windows-obs/package/obs-mplflow -DestinationPath build/windows-obs/obs-mplflow-windows-obs33-x64.zip -Force
```

Close OBS before installing. Extract the ZIP into
`%ProgramData%/obs-studio/plugins` (or copy the staged `obs-mplflow` directory
there). For portable OBS 33, use `plugins` inside the portable OBS root instead.
Remove any old manually installed MPLFlow DLL/data copies from legacy locations;
do not remove scene collections or user settings. To install directly with CMake,
use the desired plugins root as the prefix, with elevated privileges only if
required:

```powershell
cmake --install build/windows-obs --config Release --prefix "$env:ProgramData/obs-studio/plugins"
```

See the [OBS 33 developer layout](https://obsproject.com/kb/legacy-plugin-developer-info).
`MPLFLOW_OBS_LAYOUT` remains Linux-only; Windows uses the OBS 33 layout.
`MPLFLOW_OBS_MODULE_DIR` and `MPLFLOW_OBS_DATA_DIR` can override the relative
module/data destinations; the Windows license remains in `obs-mplflow`.
Only the plugin DLL, resources and license are installed; OBS, Qt, FFmpeg,
MSVC runtime, SDK files and developer tools are not bundled. Use compatible OBS
33 x64 (33.0.3 is the pinned SDK reference). No OBS 32 ABI compatibility is claimed.
Uninstall by closing OBS and deleting only the installed `obs-mplflow` directory.

### Windows host QA (passed for increment 5; repeat for releases)

Use a clean Windows x64 VM or machine with official OBS 33.0.3 and no developer
SDK PATH entries. Install from the CI ZIP, not the build directory. Check:

- OBS starts, loads `obs-mplflow` without missing DLL errors and does not flag
  the modern installation as legacy. Inspect the OBS log; if loading fails,
  capture the log and `dumpbin /DEPENDENTS obs-mplflow.dll` on a developer machine.
- Add MPLFlow Media Playlist, open the Tools playlist manager and exercise local
  audio/video, Unicode paths, directory discovery and metadata.
- Exercise play/pause/stop/next, shuffle, completion limits and scene switching;
  verify independent sources and save/restore across OBS restart.
- Exercise direct HTTP/HTTPS media and the example Lua overlay separately (the
  example remains repository-only). Check source deletion and clean shutdown.
- Remove the plugin directory with OBS closed and verify it no longer loads.

A successful compile, deterministic tests and staged manifest do not establish
host compatibility. Do not publish a Windows release until the host checks pass.


## Remote playback smoke test

Use a disposable source at 100% speed with completion switching disabled initially. To test a finite HTTP resource without depending on external stream availability, run from the project root:

```sh
python3 -m http.server 8765 --bind 127.0.0.1 --directory tests/fixtures
```

Keep the server running during the test and add `http://127.0.0.1:8765/tagged.flac` as a URL. The short synthetic fixture should finish under acceptance mode; follow it with a local track. For pause/stop, use a longer trusted media file served from a test-only directory, or a known direct radio stream. Check an unreachable URL (e.g. a nonexistent path on the test server), seek rejection, manual stop/skip, source removal while opening/playing, and restoration across OBS restart. For a live stream, also test network interruption and confirm that ambiguous endings follow the configured policy. Use trusted HTTPS media separately to exercise TLS support. No network services are required for CTest; this is an optional live-host check.

## Release preparation

See [release checklist and readiness review](docs/RELEASING.md) before publishing
new tags or AUR metadata.
