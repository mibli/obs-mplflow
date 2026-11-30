<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# MPLFlow v0.2.0 — Windows support

MPLFlow now supports native Windows x64 alongside Linux. The playlist source,
Playlist Manager, completion automation and Lua scripting API retain their
existing behavior. No Linux feature or configuration migration is introduced.

## What's new

- Windows x64 builds using Visual Studio 2026 and the OBS 33.0.3 SDK reference.
- Portable Windows ZIP with the OBS 33 plugin layout and CMake install support.
- CI builds and tests the Windows module with pinned build dependencies.

## Installation

**Windows:** Close OBS, download `obs-mplflow-v0.2.0-windows-obs33-x64.zip`,
and extract into `%ProgramData%/obs-studio/plugins` (or the portable OBS
`plugins` directory). The ZIP contains the `obs-mplflow` folder with the DLL,
data and GPL license. No installer or bundled OBS runtime. Remove previous
manual copies to avoid duplicate modules. Uninstall by deleting that folder
with OBS closed. OBS 33.0.3 x64 is the compatibility reference; older OBS ABI
versions are not qualified.

**Linux:** Update the [AUR package](https://aur.archlinux.org/packages/obs-mplflow)
when its v0.2.0 recipe is published, or build from the tagged source using
[BUILDING.md](https://github.com/mibli/obs-mplflow/blob/v0.2.0/BUILDING.md).

## Validation

Maintainer-reported increment 5 Windows CI ZIP and local CMake install both
passed host QA: module loading, source registration, Playlist Manager,
local/Unicode media and metadata, transport/shuffle/completion actions,
HTTP/HTTPS, independent sources and persistence, Lua snapshot/overlay,
and clean removal/shutdown. The release build uses the same module and
installation logic.

## Known limitations

- Ambiguous native media endings are not proof of natural EOF; automation
  requires separate opt-in. Some MP3 seeks can terminate playback.
- Remote seeking is disabled; remaining time is estimated. Gapless playback
  and frame-accurate scene transitions are not guaranteed.
- Avoid exposing private URL credentials in overlays or shared configurations.
- macOS and Flatpak are not qualified.

Full source is available under GPL-3.0-or-later in the tagged repository.
