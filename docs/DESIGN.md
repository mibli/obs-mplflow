<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Design

MPLFlow separates immutable playlist data, serialized application decisions and host-dependent I/O. The same application runs with the silent preview, deterministic test players and the OBS player.

| Layer | Responsibility | Dependencies |
| --- | --- | --- |
| `src/core` | Playlist values, stable identities, pure edits and traversal | C++ standard library |
| `src/application` | Controller, command runtime, timing, discovery and typed persistence | Core and application ports |
| `src/adapters/filesystem`, `discovery`, `ffmpeg` | Directory resolution, asynchronous discovery and optional metadata | Application contracts and platform libraries |
| `src/adapters/persistence` | Boost.JSON serialization | Typed configuration |
| `src/adapters/qt` | Playlist model, editor and transport presentation | Runtime access and snapshots, Qt |
| `src/adapters/obs` | Player, source lifecycle, audio/video forwarding, persistence and frontend | Application ports, libobs, optional Qt/frontend |
| `tools/mplflow-preview` | Independent composition root and simulated playback | Same application and Qt adapter |

Dependencies point toward the core and application. Platform types never enter the portable domain or playback controller. The composition roots construct dependencies rather than letting domain objects discover services.

## Ownership and execution

Each OBS source owns its runtime, player, discovery worker and output bridge. Scene references to the same source share this state; distinct sources do not. `ControllerRuntime` serializes commands and publishes immutable snapshots. `RuntimeAccess` weakly references the runtime and synchronizes detachment before dependent host resources are destroyed. The editor never owns a source.

`ObsPlayer` translates requests to video-tick operations, using a fresh private decoder and callback context per attempt. Decoder observations are token-scoped. Local and direct HTTP/HTTPS inputs use the same port and attempt lifetime; protocol, speed and seekability restrictions belong to the OBS adapter. No separate remote player or background network metadata probe is introduced. Video rendering retains a decoder reference; audio capture copies data to a bounded worker queue for forwarding outside child locks. See [OBS backend](OBS_BACKEND.md) for limitations.

Discovery and metadata operate asynchronously through application ports; results correlate to current identity and request. The controller applies edits, not the worker. Qt consumes acknowledged snapshots and posts typed commands rather than mutating the playlist.

## Persistence and notifications

Typed configuration captures acknowledged state, including identity high-water mark and selection. Boost.JSON encodes this as the OBS `playlist_state` string. Host-only completion action settings store the destination UUID and unverified-end permission separately. The source save callback captures state; runtime configuration revisions drive coalesced project saves. Native Properties is instructional only.

`SessionCompleted` is an application fact, optionally queued by the runtime. The OBS source publishes it on the video thread; frontend automation consumes a separate mailbox on the GUI thread. The controller knows nothing about scenes. Scene UUID reconciliation and validation occur only in the frontend. No private OBS widgets are modified.

The OBS scripting adapter projects one immutable runtime publication into scalar
calldata through a source-scoped procedure. A video-thread notifier compares the
previous publication and emits coalesced playback/track/metadata/display-clock
changes; the FIFO completion event remains separate. No scripting types or
callbacks enter the controller. Source-scoped procedure invocation requires a
strong source reference; signals borrow their source pointer only for the call.
See [scripting API](SCRIPTING.md) for schemas and threading.

See [contracts](CONTRACTS.md) for behavioral guarantees and corresponding tests. Historical reasoning and version-specific API evidence are retained in [backend history](OBS_BACKEND_HISTORY.md).

## Distribution boundary

Only the loadable OBS module and its data directory and license are installed on Linux. Private libraries linked into the module are static archives, not installed SDKs. GNUInstallDirs and SDK-selected OBS layouts keep packaging separate from domain/application code; package staging does not modify user configuration. The standalone preview remains a development tool.
