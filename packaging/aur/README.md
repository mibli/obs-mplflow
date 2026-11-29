<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Arch Linux packaging (pre-release)

This directory contains a local `makepkg` recipe for MPLFlow's full OBS module.
The companion `obs-mplflow-aur-v33.zip` includes the checksummed source tarball
beside `PKGBUILD` and `.SRCINFO`. The provisional package version `0.0.33-1`
tracks development revision v33; it is not a published release/tag.

## Local testing

On a current native Arch Linux system, install `base-devel` and ensure the
installed OBS SDK, Qt 6 and FFmpeg packages are mutually compatible. Run as a
normal user (not root):

```sh
unzip obs-mplflow-aur-v33.zip
cd obs-mplflow-aur-v33
makepkg --verifysource
makepkg -s
```

The recipe builds the full Qt editor and FFmpeg metadata adapter, accepts
unverified native playback ends and runs CTest (including offscreen Qt tests)
by default. The separate scene-switching permission is still off by default.
The portable controller and the normal CMake option defaults are unchanged.
Inspect the produced `.pkg.tar.zst` with `pacman -Qlp <package-file>` before
installation. With OBS closed, remove any previous manually installed MPLFlow
module and its data directory (not your OBS scene collection), then install
using `makepkg -i` or `sudo pacman -U <package-file>`. Alternatively use
`makepkg -si` to build and install in one step. Pacman owns the installed module
and can remove it with `sudo pacman -R obs-mplflow`.

Check that exactly one MPLFlow module is loaded, its source is available, the
Tools menu opens the manager, an existing v31/v32 MPLFlow source restores and
plays, and shutdown works. Do not install a second copy into the user plugin
path. No package script changes or removes user configuration.

The package uses `/usr`, `lib` and `share`, CMake's SDK-selected install layout,
and `DESTDIR="$pkgdir"`. `obs-studio` variants providing the same package and
SDK can satisfy the dependency; their FFmpeg and Qt must also be compatible.
Arch's current GCC runtime is split into `libgcc` and `libstdc++`; older
Manjaro snapshots may still require adapting those dependencies to `gcc-libs`.
Boost.JSON is compiled into our private static codec, so `boost` is a build
rather than an additional runtime dependency. No exact OBS SDK version is
pinned, but ABI-changing OBS/Qt/FFmpeg upgrades can require a package rebuild.

## Before publishing to AUR

The recipe is intentionally local: neither the GitHub repository URL nor a
release tag/source URL has been confirmed. No AUR submission has been made.

1. Publish the approved source release (with license, docs, fixtures and tests)
   under a real immutable release tag and choose the final package version.
2. Set `url` to the actual project page and replace the local `source` entry
   with its hosted release tarball, keeping the extracted directory in sync.
   Use the checksum of that actual tarball, not a placeholder or `SKIP`.
3. Run `makepkg --verifysource`, `makepkg --printsrcinfo > .SRCINFO`, and a full
   build/check/package in an Arch clean chroot (e.g. `extra-x86_64-build` from
   `devtools`). Inspect package dependencies and file list with `namcap`.
4. Install and smoke-test against the supported OBS packages, including the
   new OBS 33 layout if applicable; rebuild on relevant ABI transitions.
5. Check name availability on AUR and submit only the approved PKGBUILD and
   generated `.SRCINFO` (not source archives or binaries) to its AUR Git repo.

See the [Arch package guidelines](https://wiki.archlinux.org/title/Arch_package_guidelines)
and [AUR submission guidelines](https://wiki.archlinux.org/title/AUR_submission_guidelines).
`makepkg`, `namcap`, Arch clean chroot builds and real OBS SDK linking are not
available in the v33 development container; local recipe syntax, source
checksum and CMake staging are separately verified.
