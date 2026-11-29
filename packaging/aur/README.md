<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Arch Linux packaging

The release recipe targets the public [MPLFlow repository](https://github.com/mibli/obs-mplflow).
The first tag is `v0.0.33`; its local-source package passed live host QA. The
lean installation manifest is a subsequent source change: publish it under a
new tag, rather than rewriting the existing tag.

## Generate a recipe after tagging

On Arch, install `base-devel` and `curl`, then run as a normal user:

```sh
# Example after publishing v0.0.34 (use the actual release version).
./packaging/aur/prepare-release.sh 0.0.34 ../obs-mplflow-aur
cd ../obs-mplflow-aur
makepkg --verifysource
makepkg -si
```

The generator downloads the tag archive, checks its expected source root,
computes SHA-256, verifies the source with makepkg and generates `.SRCINFO`.
It accepts a new directory or an existing AUR checkout and updates only
`PKGBUILD` and `.SRCINFO` after verification. Review the diff before committing;
any cached source archive for the same version must still match the checksum.
The generated recipe and `.SRCINFO` belong
in the separate AUR repository, not in the source tag: including an archive's
own checksum in that archive creates a self-reference. Never use `SKIP` for a
release tarball or move a published tag. Generating for `0.0.33` builds that
original version, including its original larger installation manifest.

The recipe builds the full Qt editor and FFmpeg metadata adapter, accepts
unverified native playback ends and runs CTest. The separate scene-switching
permission is off by default. Normal CMake defaults remain unchanged.
The SDK selects the OBS installation layout. No exact OBS SDK version is pinned;
ABI-changing OBS/Qt/FFmpeg upgrades can require a package rebuild.

Close OBS and remove any previous manually installed module before installing.
Do not remove scene collections. Pacman owns the installed module and can remove
it with `sudo pacman -R obs-mplflow`. The package does not touch user settings.
The installed files are the module, resource README and license; development
and user documentation remains in the source repository.

Before AUR submission, perform a clean Arch chroot build (e.g.
`extra-x86_64-build` from `devtools`), inspect with `namcap`, confirm name
availability, and submit only the generated PKGBUILD and .SRCINFO. No source
archives or binaries belong in the AUR repository. See the [Arch packaging guidelines](https://wiki.archlinux.org/title/Arch_package_guidelines) and
[AUR submission guidelines](https://wiki.archlinux.org/title/AUR_submission_guidelines).
