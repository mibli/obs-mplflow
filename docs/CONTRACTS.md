<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Behavioral contracts

The named cases and comments in `tests/` are the executable specification. This index describes the current intent rather than historical behavior.

| Area | Contract | Tests (CTest targets) |
| --- | --- | --- |
| Identity | Nonzero unique occurrence IDs; allocator never recycles; duplicate locators allowed | playlist-tests, item-id-allocator-tests |
| Editing | Immutable edits; reorder retains IDs; locator replacement creates identity; same-directory refresh preserves surviving children | playlist-editor-tests, directory-resolver-tests, playback-controller-tests |
| Traversal | Sequential order and shuffle committed history; explicit historical jump releases suffix; ordinary Previous/Next retain history; nonlooping exhaustion does not wrap | playback-order-tests, playback-controller-tests |
| Playback | Per-attempt tokens reject stale observations; manual stop/skip not completions; bounded failure recovery; only accepted ends count | player-interface-tests, mock-player-tests, playback-controller-tests, obs-player-contract-tests |
| Lifecycle | Visibility and reactivation independent; genuine activation uses current policy; manual intent only controls current cycle; missing checkpoint starts fresh traversal; Resume retains paused attempt | playback-controller-tests, obs-source-contract-tests |
| Discovery | Async results correlated to identity/request; failed scan retains cache; successful empty scan clears children | discovery-tests, directory-resolver-tests, playback-controller-tests |
| Runtime | Serialized commands, immutable snapshots, fences, synchronized weak access detachment | controller-runtime-tests |
| Timing | Unknown duration stays unknown; remaining estimates do not determine completion; display labels share quantized playback sample | timing-tests, qt-playlist-model-tests |
| Native paths | Synthetic fixtures are absolute on the host; relative paths rejected; Unicode discovery preserved; Windows UNC locators round trip without I/O | persistence-tests, directory-resolver-tests |
| Persistence | Identity and high-water mark restored; invalid configuration rejected; acknowledged state serialized | persistence-tests, obs-source-contract-tests |
| OBS | Independent source lifetimes; deferred decoder commands, observed readiness, stale-token rejection, audio forwarding and delegated rendering | obs-player-contract-tests, obs-source-contract-tests |
| Remote media | Exact URL/identity persistence; network-mode decoder at 100%; no seeking or background metadata probe; unknown duration retained; timeout/failure/ambiguous end use existing accounting; old callbacks cannot affect replacements | persistence-tests, discovery-tests, obs-player-contract-tests, obs-source-contract-tests |
| Notifications | Accepted terminal session fact only; FIFO when opted in; public signal retains provenance and current flag | playback-controller-tests, controller-runtime-tests, obs-source-contract-tests |
| Scripting | Source-scoped immutable snapshot; decimal IDs and explicit timing sentinels; coalesced notification flags and synchronized display values; no ownership extension or duplicate completion | obs-source-contract-tests, scripting-overlay-contract-tests (optional Lua interpreter) |
| Lua example | UUID-backed type-filtered source choices, rename-safe selection, missing/wrong-type sources never rebound by name; release enumerated and queried references; update text only when changed | scripting-overlay-contract-tests (optional Lua interpreter) |
| Dependency acquisition | Pinned SHA-256 verified before extraction, including cached archives; incomplete caches recover; invalid archive/layout rejected; selected Windows FFmpeg SDK headers/import libraries do not mix with other roots; installed OBS SDK supports transitive package lookup and rejects missing required packages | dependency-archive-contract-tests |
| Release preparation | Verify archive root/checksum before writing; existing AUR checkout accepted, unrelated files preserved | release-preparation-contract-tests |
| Scene automation | Disabled by default; UUID rename survives, missing target clears; no origin binding; current active program source and permitted provenance required | obs-source-contract-tests, qt-playlist-model-tests |
| Installation (Linux/Windows) | One loadable module, required data directory and license; no repository documentation; Linux legacy/modern and Windows OBS 33 layouts; explicit overrides, prefix relocation and Linux `DESTDIR` staging; no developer binaries | installation-contract-tests |
| Presentation | Editor does not own runtime; controls consume snapshots; disabled selector remembers value; URL entry and speed warning do not enforce backend range | qt-playlist-model-tests |

The OBS double exercises production adapter code but is not an ABI or real-decoder test. Host QA remains necessary for GUI, mixer, rendering, timing and scene transitions. Precise ordering at a simultaneous scene change/completion and complete audio-tail delivery are not guaranteed.

The installation test compiles a minimal shared module and runs the same CMake install helper as production. It validates file placement, not OBS ABI compatibility.

The Qt contract executable always runs its project-specific model and window
assertions. `MPLFLOW_QT_MODEL_TESTER` additionally enables Qt Test’s
`QAbstractItemModelTester` invariant checker; the pinned Windows OBS Qt SDK
omits Qt Test, so the Windows dependency preset disables only that checker.
