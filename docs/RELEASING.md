<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Release preparation

The first public release candidate targets native Linux OBS. Arch/Manjaro is
host-tested; Windows OBS 33 development packaging is implemented but host QA
remains pending. macOS and Flatpak installation are not claimed. A release
is not an ABI guarantee across arbitrary system OBS, Qt or FFmpeg versions.
Keep the [README](../README.md) focused on installation, the use case and known
limitations, and the [contracts](CONTRACTS.md) and [scripting API](SCRIPTING.md)
accurate. No configuration migration or compatibility alias for pre-MPLFlow
prototypes is promised.

## Release checklist

- Run the core-only, strict JSON and acceptance JSON tests. With matching SDKs,
  also run the full OBS/Qt/metadata build and tests, including the optional Lua
  overlay test (install a Lua interpreter if CTest does not register it).
- Build the optimized package with the distribution toolchain. Check warnings,
  exact staged manifest, dynamic dependencies, and a clean Arch chroot build;
  inspect the PKGBUILD and package with `namcap`.
- On real OBS, verify fresh-source registration, restored configuration,
  directories, local and network media, lifecycle policies, native transport,
  completion automation, multiple sources and clean shutdown. Smoke-test the
  Lua procedure, both public signals and the overlay including source renames,
  missing outputs, scene collection changes and OBS restart.
- Verify the source ID (`obs_mplflow_source`), module filename, JSON schema and
  scripting API v1 are preserved. Inspect SPDX identifiers, fixture provenance
  and the full GPL license. Keep development artifacts and internal handoff
  files out of the public patch and installed package.
- Commit the reviewed source and tag a new version (proposed first release:
  `v0.1.0`). Do not move an existing published tag. Use the actual tag version
  in the [AUR recipe generator](../packaging/aur/README.md), verify the remote
  checksum and inspect the resulting recipe diff. Publish the release and AUR
  metadata only after the maintainer's approval and final checks.

## Known limitations to retain in release notes

- Accepted ambiguous native media endings (including remote disconnects) are
  not proof of natural EOF. Automation requires separate opt-in. Strict mode
  remains available; the Arch recipe enables acceptance mode.
- MP3 seeking may terminate playback; remote seeking is disabled. Media timing
  is estimated, not an automation trigger. Audio-tail drainage and exact
  simultaneous scene-change/completion ordering are not guaranteed.
- The script's display-name fallback may contain a configured URL; avoid
  exposing credentials through public overlays or shared configurations.
- Localization, cross-platform installation and additional metadata formats
  remain optional future work, not requirements for the initial Linux release.

## v35 readiness review

Maintainer-reported v34 host QA: all eleven checks passed (existing AUR checkout,
reported Boost warnings absent, module load, Lua snapshot, overlay, synchronized
countdown, unknown/unlimited timing, transport, completion switching,
independent sources and clean shutdown). Prior host checks cover the remote
media and Arch installation contracts. These are historical host results,
not execution of v35 on a real host.

For this revision: GCC 14.2, Boost 1.83, Release/Ninja; core-only 16/16,
strict JSON 17/17 and fortified LTO acceptance JSON 17/17 CTest targets pass.
Neither reported Boost diagnostic occurs. The expanded standalone Lua 5.4
mock test passes with the installed Lua shared library; CTest did not discover
a Lua executable in this environment. Installation and release preparation
contracts are included. SPDX and local Markdown links checked; the GPL text
matches the installed full GPLv3 reference. All production C++ and CMake code
are unchanged from v34. Real libobs, Qt and FFmpeg SDK configuration attempts
remain blocked here, as do genuine makepkg and clean-chroot validation.

v35 host QA now passed all eight UUID-dropdown checks (appropriate source
types only, renames preserved, refresh updates choices, deleted sources are not
rebound to same-name replacements, None disables output, selections survive OBS
restart, scene-collection switching remains clean, script unload and OBS
shutdown remain clean). Screenshots of the Playlist Manager, completion-action
dialog and overlay script configuration are now included in repository-facing
documentation only.

Pending before a public release: package build from the final remote tag, clean
Arch chroot validation, maintainer approval and the final release publication
steps. This review is not an exhaustive security, real-host concurrency or ABI
audit. No public release or AUR submission has been performed by this revision.
