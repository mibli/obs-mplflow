<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Licensing and third-party source references

MPLFlow is distributed under [GPL-3.0-or-later](../LICENSE). The canonical
[GPLv3 text](https://www.gnu.org/licenses/gpl-3.0.html) and the
[GNU licensing FAQ](https://www.gnu.org/licenses/gpl-faq.html) provide further
context. External components retain their own licenses and notices; this
page does not relicense them or grant a linking exception. OBS's GPL-2.0-or-later
terms permit use under GPLv3; GPL-3.0-or-later is retained for MPLFlow.
See the [OBS resource policy](https://obsproject.com/forum/threads/forum-resource-and-ip-policy.178569/)
and the GNU FAQ for plugin linking and license compatibility.

## Build and runtime dependencies

| Component | Usage and licensing reference | Source reference |
| --- | --- | --- |
| OBS Studio / libobs / frontend API | Linked host APIs; upstream GPL-2.0-or-later. See [COPYING](https://github.com/obsproject/obs-studio/blob/33.0.3/COPYING) and upstream file notices. | [OBS 33.0.3 source](https://github.com/obsproject/obs-studio/tree/f2aa9ce69caa7239ef26660b5889de4f53d9880e) |
| FFmpeg (libavformat, libavutil) | Metadata adapter; LGPL/GPL terms depend on build configuration. See [FFmpeg licensing](https://ffmpeg.org/legal.html). | [FFmpeg source](https://ffmpeg.org/download.html), [OBS dependency build](https://github.com/obsproject/obs-deps/tree/2026-10-23) |
| Qt 6 Widgets | Playlist editor; open-source LGPLv3/GPL terms vary by module and component. See [Qt licensing](https://doc.qt.io/qt-6/licensing.html). | [Qt source](https://code.qt.io/cgit/), [OBS dependency build](https://github.com/obsproject/obs-deps/tree/2026-10-23) |
| Boost (including Boost.JSON) | Header dependencies and compiled Boost.JSON implementation; [Boost Software License 1.0](https://www.boost.org/LICENSE_1_0.txt). | [Boost 1.89.0 source archive](https://archives.boost.io/release/1.89.0/source/boost_1_89_0.tar.bz2) |

Windows reference builds use OBS 33.0.3 and the OBS dependency archives dated
2026-10-23, with Boost 1.89.0. The archive URLs and SHA-256 pins are in
[WindowsDependencies.cmake](../cmake/WindowsDependencies.cmake); the OBS commit
is pinned in [WindowsObsSdk.cmake](../cmake/WindowsObsSdk.cmake). Linux builds
use distribution-provided SDKs. Local SDK overrides may change the actual
versions and license configuration. Consult the corresponding upstream sources
and notices for the exact build rather than assuming a generic license label
covers every component. No separate OBS, Qt or FFmpeg runtime DLLs are shipped
in the Windows plugin ZIP; Boost.JSON implementation code is compiled into the
module. The source archive includes the build scripts and dependency pins.

## Corresponding source and attribution

For each distributed binary, the matching [release tag](https://github.com/mibli/obs-mplflow/releases)
provides MPLFlow source, tests and build instructions. The release description
links to the exact tagged source. [BUILDING.md](../BUILDING.md) explains how to
build and install it. Preserve upstream notices and ensure applicable
Corresponding Source is available when distributing binaries, as required by
the GPL and relevant component licenses. References here are a starting point
for verification, not an exhaustive dependency inventory or a legal finding
that all distribution obligations have been satisfied.

MPLFlow was inspired by [Media Playlist Source for OBS Studio](https://github.com/CodeYan01/media-playlist-source)
by CodeYan01. The project is independently maintained; no intentional copying
of that implementation is known to the maintainer. Test audio fixtures are generated as
[documented here](../tests/fixtures/README.md).

See [development transparency](DEVELOPMENT_TRANSPARENCY.md) for AI-assisted
provenance and the process for reporting concerns.
