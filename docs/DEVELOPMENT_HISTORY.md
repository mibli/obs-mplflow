<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

> Historical development record through v30. Names, build commands and policies may be obsolete; use the current README, BUILDING.md and design documents.

# Playlist source — v30 destination-only scene automation

A standalone C++20/Qt 6 prototype of a new OBS playlist source. No upstream plugin implementation code is copied into this tree. The preview uses a silent simulated player; an experimental optional OBS Media Source adapter exists since v22, and v24 adds a loadable source target with native controls and parent output routing. Licensing for future distribution is deliberately undecided. The sections below document historical iterations; PROJECT_CONTEXT.txt consolidates current behavior and NEXT_PROMPT.txt provides a continuation prompt. The latest sections supersede older contracts.

## v30 — Destination-only completion action

Open **Tools > Edit playlist > source name**, then **Completion action…**.
Switching is disabled by default and by Defaults. Enable it and choose a
**Destination scene**. No originating scene is configured or tracked. The
existing source lifecycle applies normally, including for shared sources.

The action runs only after accepted session completion (item limit reached or
nonlooping traversal exhausted), not after intermediate tracks, manual stop/skip,
failed sessions or estimated remaining time. For the recommended native build
with `OBS_ACCEPT_UNVERIFIED_ENDS=ON`, also enable **Allow accepted unverified
completions** to permit ambiguous OBS Media Source endings to switch scenes.
This may include seek-induced premature MP3 EOF; the separate permission is off
by default.

At dispatch the source must still be active within the current program scene,
not just the Studio Mode preview. A destination already current is a no-op.
Existing pending-action cancellation on program scene changes, rule edits and
collection transitions is retained. No special handling for moving between
scenes containing the same source; precise ordering around scene transitions is
not guaranteed. Same-target requests in one poll coalesce; conflicting requests
are suppressed. This is best-effort asynchronous automation.

The destination UUID and unverified permission are stored in separate OBS source
settings, not playlist JSON. Renames retain identity and update the displayed
name. A missing destination clears the entire rule and requests saving even
without a deletion notification; reconciliation runs every 250 ms when the
collection is ready. Removing unrelated scenes does not clear the rule. A
same-name replacement does not restore it. Collection loading/cleanup suspends
validation and actions. Headless builds publish notifications but do not switch
scenes or validate rules. No migration or removal of the experimental v29 origin
setting is needed; it is simply no longer read or written.

The public global libobs signal `playlist_session_completed` and current-only
native `media_ended` notification are unchanged from v29. The global signal
includes source, final token, reason, accepted and unverified counts, activity,
streaming state and whether the completion was still current when sampled.
Token and counters are decimal strings. The synchronous video-thread callback
requires consumers to copy borrowed data, enqueue work and revalidate on the
frontend thread. See [OBS_BACKEND.md](OBS_BACKEND_HISTORY.md#v29-accepted-session-completion-and-frontend-scene-actions).
No companion script is required.

**Host smoke test:** use a disposable collection with a source in scene A and
destination B. Set a finite limit, enable acceptance and the separate automation
permission. Intermediate tracks must not switch; the final accepted end should
switch once. Test disabled rules, permission off, manual Stop/Next and 400%
failure, off-scene completion, already-current destination, rename/delete the
destination, deletion of unrelated scenes, same-name replacement, save/restart,
Defaults, collection switching and Studio Mode. Shared-source activation uses
ordinary playback lifecycle. Check for audio-tail truncation. Actual Qt/OBS
frontend behavior remains to be verified on the host. Build instructions unchanged.

## v28 — Visibility transitions are authoritative

Manual transport takes effect immediately, not as a persistent override. A real
activation transition applies the **current** visibility/reactivation policy, including
when the previous playback attempt was manually stopped or paused. Continue and
Stop-only still do not reactivate on later scene switches. Manual commands cancel a
pending automatic action in the current visibility cycle, not future cycles; the
streaming gate still applies to automatic starts and duplicate facts are inert.
Changing Stop-only to either reactivating mode while hidden does not start playback
immediately; the next activation applies the selected action. Resume keeps the same
token and position for a paused attempt (either pause origin), otherwise reloads the
surviving current occurrence. Current/Next/Resume without a surviving checkpoint
start a fresh traversal, respecting shuffle; Next at a valid last entry still stops
if not looping. No EOF counted for navigation, no schema or selector changes.

Native Properties now contains just a wrapped, read-only message directing users to
**Tools > Edit playlist > source name**. Close the native dialog before opening the
manager. If the menu is missing, use a build with Qt editor support. No editable native
fields, stored help setting or live JSON replacement. This uses public `OBS_TEXT_INFO`;
OBS still owns its Properties window/preview. No custom toolbar widget or mandatory dock.

User reported all 11 v27 host checks passing, including immediate off-scene policy
change, resume/restart/next, stop-only, old manual transport persistence, selector,
400% speed warning and restart persistence. The old manual suppression is deliberately
replaced in v28. User found Stop-only -> Stop-and-reactivate while hidden failed;
now covered by controller and actual host-callback regression. Activation delay
remains a host observation, not addressed by changing timer or visibility facts.

For v28 host verification, rebuild with the same v26 commands below. Check the new
source Properties dialog, menu instructions and no alternate settings UI. With each
reactivating policy test manual Pause/Stop followed by hide/show, Stop-only changed
off-scene to both reactivating modes, missing checkpoint (remove last selected item),
valid nonlooping Next exhaustion, established-stream gating and normal resume. Confirm
no playback starts from a hidden policy edit alone, and no regression in save/teardown.

Verification: 14/14 core-only and 15/15 JSON-enabled CTest targets pass; 44 named
controller contracts and 7 JSON persistence cases. Controller and OBS source
contract targets passed 25 consecutive runs each. Seven changed C++ files formatted
idempotently. Qt/libobs SDKs unavailable, so real OBS module, Properties dialog,
Qt offscreen tests and FFmpeg build remain unverified here.

## v27 — Independent visibility and reactivation policies (historical; v28 supersedes intent rules)

The existing Qt playlist manager now separates what happens on deactivation from
what happens on activation. OBS supplies actual program activation, not preview visibility.

| Visibility behavior | Inactive | Active again |
| --- | --- | --- |
| Stop when inactive; reactivate when active | Stop | Apply reactivation |
| Pause when inactive; reactivate when active | Pause | Apply reactivation |
| Continue playback (default) | Keep playing | No change |
| Stop when inactive | Stop | No automatic restart |

Reactivation behavior is disabled for the last two modes, but its selection is retained.
The four choices are **Play first file in playlist** (fresh traversal, respecting shuffle),
**Restart current file**, **Play next file** (actual traversal, respecting loop), and
**Resume current file** (same paused token/position, or restart current if stopped).
If current has disappeared, current/resume fallback to a fresh traversal (v28 also
handles Next). Next at the end of a nonlooping traversal stops rather than completes. Resume preserves the session;
other actions while visibility-paused preserve completion counts but get new tokens.
After a visibility stop, reactivation creates a new counted session. No skipped track
is counted as a completion.

In v27 manual pause/stop and successful explicit navigation took precedence over automatic
reactivation; v28 removes this persistent override (see above). First activation
remains distinct: a new configured source starts even in Continue/stop-only. Initial/manual Start never skips to Next; reactivating modes with a
non-first action honor a surviving checkpoint, disabled modes start a fresh traversal.
An empty initial activation remains eligible for a later first start without autoplay
on editing. Stream establishment gates automatic initial start/reactivation, not manual
transport; pending starts wait for directory scans when there is no active session.
Streaming loss alone does not interrupt playback. Changing visibility while inactive
reconciles immediately, and switching to Continue releases an existing automatic pause.
Changing reactivation action while gated uses the latest value on the next release.
See PROJECT_CONTEXT.txt section 5 for precise terminal/intent and policy-change rules.

Existing JSON schema-1 documents remain readable without a migration layer. The wire
field `lifecycle.restart` remains, with `first`, `current`, `next`, `resume`; visibility
strings remain `continue`, `pause`, `stop`, plus new `stop_only`. **If you used Pause in
v26, select Resume current file to retain the old always-unpause behavior**: first/current
now actually apply after a visibility pause. Older builds cannot read the new enum values.
No playlist identity reset, no extra native fields, no live external settings replacement.

Playback speed outside OBS Media Source's inclusive 1–200% range is shown in red with an
explanatory tooltip. Positive values like 400% are still saved unmodified (useful for
failure tests) and rejected at load by the OBS adapter; zero/negative/nonnumeric remain
invalid. The shared player/controller contract is not restricted to OBS's range.

The native context toolbar is generated by OBS from the parent's controllable-media flag;
no supported custom-toolbar hook was identified. Keep Tools > Edit playlist and embedded
transport for now. Consider a supported dock or shortcut instead of private Qt changes.
User confirms v26 aligned Qt clocks and native album-art/video transformations; native
clock rounding remains in OBS. No backend or completion acceptance changes.

Verification: core-only 14/14, JSON-enabled 15/15; 42 controller cases and 7 JSON-enabled
persistence cases. Matrix tests cover all 16 combinations, plus inactive reconciliation,
manual intent, gate changes, shuffled Next and initial/terminal activation. Host-callback
test covers off-scene pause/resume and lifecycle JSON restoration. Offscreen Qt test added
but not run; Qt/libobs SDKs unavailable. Ten modified C++ files formatted idempotently.
Build/install commands immediately below still apply to v28. Historical v27 verification should
exercise the full visibility matrix, first/next after scene switching, policy edits while
off-scene, manual override, stream gate, selector and red speed field, and save/reopen.

## v26 — live Qt playlist manager and integration refinements (build/install still current)

Add **Playlist Source (experimental)** to a scene, then open **Tools > Edit playlist >
<source name>**. The existing Qt manager edits the live source, not a second preview
runtime. Transport and seek are embedded; no separate video preview. Native media
controls remain. Separate sources have independent editors; reopening one raises
its existing window. Closing the editor does not stop playback.

Build using the libobs and obs-frontend-api development packages from the installed
OBS build, the same Qt 6 installation as OBS, Boost headers and optionally FFmpeg.
CMake no longer pins either OBS package to an exact version (including for Arch/AUR
builds). The API audit and user host tests used 32.2.2; accepting other SDK versions
at configure time is not a claim that every version builds or behaves identically.

```sh
cmake -S . -B build-obs \
  -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=ON \
  -DBUILD_JSON_CODEC=ON -DBUILD_OBS_PLUGIN=ON \
  -DBUILD_OBS_QT_EDITOR=ON -DOBS_ACCEPT_UNVERIFIED_ENDS=ON
cmake --build build-obs -j
ctest --test-dir build-obs --output-on-failure
```

Set `BUILD_METADATA_PROVIDER=OFF` if the optional FFmpeg SDK is unavailable.
Acceptance mode is recommended following the live tests; the strict default
remains unchanged. Quit OBS and replace the old module using the installation
instructions below. Back up the experimental scene collection before changing it.

`playlist_state` is the authoritative JSON string in source settings. It is read at
creation and written from an acknowledged runtime snapshot on OBS save. A missing
or empty value creates an empty playlist; malformed nonempty JSON rejects creation.
The v24 native-field migration and deletion logic has been removed. Other source
settings are neither interpreted nor removed by the playlist codec. Existing valid
v25 JSON checkpoints remain compatible. If experimenting with an older source
that has only native settings, recreate/reconfigure it manually. No native
editable properties form or live `obs_source_update` replacement is registered. v28
adds informational native Properties only. Headless
builds support JSON creation and native transport but no editor. Committed user
edits request an OBS save through a coalescing frontend timer; pending edits/scans
are not synchronously flushed on shutdown.

Runtime access now uses `std::weak_ptr<ControllerRuntime>` and retains the last
observed immutable publication. The source remains the sole persistent strong
owner. Explicit detachment still synchronizes short leases before host resource
teardown. Standalone preview owns its own runtime similarly. The controller's
precise timing estimates and seek bar remain millisecond-based; the three clock
labels use a common whole wall-second sample derived from the same publication.
At non-100% speed elapsed media seconds and remaining wall seconds naturally
advance at different rates. Clock rounding is presentation only, never EOF.

The native toolbar's first-play issue has a concrete upstream explanation: OBS
32.2.2 `MediaControls::on_playPauseButton_clicked` does not handle `NONE` despite
showing a restart icon for it. v26 exposes controller idle as restartable `STOPPED`
at the host boundary. The parent video tick also emits `media_started` once per
observed playing token, including editor/automatic starts. It does not emit a
completion signal or pretend that requests are acknowledged. Very short starts
may be missed between snapshots; complete native toolbar state/event integration
remains a separate task. In v26 the Properties button was unavailable; v28 enables
it with a read-only instruction, not a replacement action. Keep the Tools menu
rather than rely on private Qt widget names/event filters or a custom dock.

Speed values outside 1–200% fail at load in the OBS adapter (including 400%). This
is deliberate, not decoder corruption: OBS Media Source supports 1–200% and
otherwise substitutes 100%; our adapter refuses silent fallback so timing remains
honest. The shared editor still permits positive values for other backends and
failure-recovery testing. Reset speed to a supported value before normal playback.

**v25 real host verification (user):** module and Tools menu, v24 checkpoint restore,
Qt manager without video preview, file/directory editing, metadata, shuffle/history,
embedded/native controls, close/reopen, independent editors, removal with editor
open, collection switching, restart/off-scene persistence, and exit with editors
open passed. No apparent leaks. Source removal while a modal file picker is open was
not verified (the OBS source UI is blocked by the modal dialog). v24 previously
reported zero OBS memory leaks, consecutive MP3s, video, mixer/mute/volume and accepted
completion limits. Mixer visibility lags; MP3 seeking sometimes ends a track.

**Historical v26 deferred policy refinement (superseded by v27):** changing to pause-when-inactive while already
inactive and playing does not immediately pause; current lifecycle contract applies
visibility changes to future activation edges. User also observed that selecting
first-item restart behavior from another scene can take two scene switches to take
effect; investigate activation/selection ordering later. Neither policy changes in
v26. Keep source removal while modal/streaming gate, accurate A/V sync, buffered audio
tail, filters, and full native transport notifications in the verification backlog.

For v26, retest fresh source (before any restart), playback started from Qt and native
controls, synchronized clocks at normal and altered speeds, save/restart, editor
close/removal/collection changes and OBS shutdown. Check builds against your installed
OBS SDK and Qt. See PROJECT_CONTEXT.txt and OBS_BACKEND.md for contracts and limitations.

## v25 — historical frontend integration

v25 introduced optional `BUILD_OBS_QT_EDITOR`, the live Qt editor/Tools menu,
detachable runtime access, frontend streaming facts and coalesced JSON saves. Its
experimental v24 native migration and exact OBS dependency pin are superseded by v26.

## v24 — first real OBS smoke-test build

**Historical v24 instructions.** v24 was subsequently tested in real OBS; see above. Use a disposable scene collection,
not a live stream. Install the matching OBS 32.2.2 development SDK and Boost headers.
The standalone preview is unchanged. For a minimal OBS-only build:

```sh
cmake -S . -B build-obs \
  -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=OFF \
  -DBUILD_JSON_CODEC=ON -DBUILD_OBS_PLUGIN=ON \
  -DOBS_ACCEPT_UNVERIFIED_ENDS=ON
cmake --build build-obs -j
ctest --test-dir build-obs --output-on-failure
```

The last option is an **explicit smoke-test recommendation**, not the default.
The controller and CMake default remain strict (`OFF`). With acceptance enabled,
ends after output evidence count toward the completion limit, while explicit
errors and ends before evidence remain failures. No duration threshold is used.
With strict mode, OBS's ambiguous ends go through failure recovery instead.
No libmpv or Qt dependency is introduced into the host module.

For a conventional native Linux OBS installation (not Flatpak), quit OBS and
install the module into your user plugin directory:

```sh
plugin="$HOME/.config/obs-studio/plugins/playlist-obs"
mkdir -p "$plugin/bin/64bit" "$plugin/data"
install -m 755 build-obs/playlist-obs.so "$plugin/bin/64bit/playlist-obs.so"
```

This layout is a manual smoke-test procedure, not a packaged installer. If OBS
uses a different plugin search path, use that installation's configured path.
Start OBS and check its log for module loading; add **Playlist Source (experimental)**.
Add absolute local file paths using the editable file list. Apply properties, then
use the native media controls to play. Shuffle, loop and completion limit are wired
to the controller. A completion limit of zero means unlimited. Use two short local
files first, then an MP3 and a video. Source settings persist in the scene collection;
identities of surviving paths are retained by occurrence order. The full Qt editor,
directory/URL management, streaming gate, and automation notifications are deferred.

Test parent mixer mute/volume, audio filters, absence of duplicate sound, video
rendering/size, A/V sync, seek/pause/resume, next/previous, stop/restart, switching
scenes, shared references versus separate source instances, save/reopen, deletion
and clean OBS shutdown. Check very short files, invalid input, VBR MP3 and whether
the final audio/video tail is truncated. See OBS_BACKEND.md for known limitations.
To uninstall, quit OBS and remove the user plugin directory above.

## Build on Manjaro / Arch

With GCC, CMake, Qt 6 base, FFmpeg, pkgconf and Boost headers installed:

```sh
sudo pacman -S --needed gcc cmake qt6-base ffmpeg pkgconf boost
cmake -S . -B build
cmake --build build -j
ctest --test-dir build -V
./build/playlist-preview
```

To restore an exported JSON configuration, pass its path as the sole positional argument:

```sh
./build/playlist-preview /absolute/path/to/playlist.json
```

Qt model tests run offscreen automatically. Without Qt, FFmpeg and Boost, use:

```sh
cmake -S . -B build-core -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=OFF -DBUILD_JSON_CODEC=OFF
cmake --build build-core -j
ctest --test-dir build-core -V
```

## Second preview iteration

The side toolbar supports adding files, folders and URLs, removing and reordering top-level entries, and changing their locators. Folder children remain read-only but playable. New directories are empty until a resolver is implemented; Refresh reports that limitation. Transport is mock playback only. Loop, shuffle, visibility/restart policy, hardware decoding, close-on-inactive, automatic directory refresh and speed are UI controls only; no policy or decoder is connected. The preview resets the model and expands folders after edits; it restores the edited top-level selection where possible. Removing or changing the active item stops mock playback; production behavior will follow the design contract. Video preview is intentionally deferred to the OBS adapter.

## Formatting

The repository includes `.clang-format` (four spaces, 100 columns, left-aligned pointers). Run from the repository root:

```sh
find src tests tools -type f \( -name '*.cpp' -o -name '*.hpp' \) -exec clang-format -i {} +
```

Tests are named by contract, and each assertion has a diagnostic message. Use `ctest --test-dir build -V` to see individual contract results. The core tests pass in this iteration. Qt development headers are unavailable in the generation environment; the GUI has not been compiled here. In v3 all C++ files were formatted using clangd’s integrated clang-format engine and a second pass confirmed no further edits.

## Third preview iteration

The playlist manager and mock transport are separate windows. The transport is the primary window; its playlist button reopens the manager. OK closes the manager without rolling back live edits. Defaults resets playback settings only (not the playlist). There is no video preview. Playlist editing and transport use theme icons with Qt standard-icon fallbacks and accessible tooltips. Double-click playback is still available in the manager. Transport play/pause, stop, previous/next, simulated progress, seeking and elapsed/remaining time share the same mock state. Unknown-duration media cannot be seeked in the mock. Playback settings remain illustrative; the real traversal and OBS adapters are not connected. C++20 UTF-8 filesystem path construction replaces deprecated `u8path`.

## Fourth iteration — PlaybackOrder

The new standard-C++ traversal component accepts only unique, nonzero occurrence IDs in configured order. It retains a committed prefix independently of the movable cursor. Pending selection promotes the selected ID to the frontier, even when navigating backwards; historical selection merely moves the cursor. Removed committed IDs retain their positions but are skipped by navigation. The current ID can survive removal until the controller advances. `next()` does not wrap; the controller owns completion, looping, playback limits and decoder failure policy. `reconcile()` applies changes immediately when invoked; the future controller decides when to invoke it (e.g. at track boundaries for automatic directory refresh). A new member in shuffle mode reshuffles the pending suffix; removal alone preserves the surviving permutation. A configured reorder in shuffle mode does not change the permutation. No GUI wiring is changed in this iteration.

The component is not internally synchronized. All mutations belong to the future controller; publish an immutable coherent playlist/traversal snapshot under a short lock. Do not retain references returned by `sequence()` across mutation. IDs supplied by the controller must remain stable and must not be recycled within a traversal. `current()` reports the cursor, not whether audio is actually playing.

### Deferred tasks

- Give the playlist manager modeless dialog window hints (`Qt::Dialog`, non-modal); verify floating behavior under tiling WMs such as i3 (WM policy ultimately decides).
- Add a Filters button to the transport toolbar when integrating with OBS.
- Require active, established streaming for automatic playback (optional activation gate); manual playback remains available offline. Cancel pending activation when the source becomes inactive. Do not restart an already playing item on stream start. Stream-stop behavior remains a separate policy.
- Connect the Qt model to the real traversal and controller; no GUI changes in this iteration.
- Resolve limit accounting, natural completion, loop restart and failure exhaustion in the controller; directory scan/reconciliation and coherent snapshot publication remain to be implemented.

## Fifth iteration — playlist mutations

`core/playlist_editor.hpp` exposes snapshot transformations in `playlist::edit`. Each operation returns a new Playlist value; publication remains the controller's responsibility. The editor does not own mutable state, allocate IDs globally, perform I/O or acquire locks. Insert/remove/move operate on configured entries, not flattened media indices. Move destinations are final top-level positions. Directory children cannot be structurally edited individually, but their metadata can be updated.

Changing a locator replaces its occurrence with a fresh ID and clears stale metadata (or directory children). An unchanged locator preserves identity and content. This is a deliberate identity policy: an active decoder may still refer to the old occurrence. The controller must allocate nonzero IDs that are not recycled while any history or asynchronous operation can reference them. The editor validates uniqueness within the input and result, not historical allocation. IDs consumed by a failed operation may remain consumed.

A successful directory scan provides an ordered list of unique, nonempty local paths. Refresh matches by filesystem path equality within that directory only, preserves surviving identities and metadata, drops absent children, and requests IDs for new children. It does not sort, canonicalize, inspect the filesystem, or deduplicate independent configured occurrences. Failed scans must not call refresh; an empty successful scan intentionally clears the children. The resolver is responsible for consistent path representation and deterministic ordering. A file replaced in place under the same path retains its ID; metadata invalidation on content changes is deferred to the resolver/controller. The controller must reject stale asynchronous results (including out-of-order scans for the same directory ID) before applying them. Metadata updates replace the metadata value and do not alter traversal membership.

All operations leave the input unchanged, including on exceptions. The new tests cover edit operations, directory refresh, metadata updates, invalid requests, identity replacement and traversal reconciliation. No Qt wiring changes in this iteration; the standalone GUI still uses its existing mock editing code. The next steps are a resolver, identity allocation and a controller that publishes coherent playlist/traversal revisions, followed by adapter wiring.

## Sixth iteration — filesystem resolution

`adapters/filesystem/directory_resolver.hpp` provides a synchronous, standard-C++ directory scanning function in its own `playlist-filesystem` build target. It accepts a filesystem path and scan options and returns either `ScanSuccess` (ordered paths, possibly empty) or `ScanFailure` (the affected path and error code). There is no dependency on the playlist model, Qt, OBS or FFmpeg. The controller will schedule scans on a worker and decide when to apply them; the resolver performs no publication, ID allocation, metadata extraction or playback decisions.

The configured root is canonicalized once, including explicitly selected symlink roots. Discovered symlink entries are excluded, including directory links, by default. Optional nested traversal uses an explicit worklist, not recursive calls. Results are flat and sorted by the UTF-8 bytes of generic paths (case-sensitive, not locale or natural-number order). The default extension allowlist is provisional and configurable; matching ASCII extensions is case-insensitive, and an empty allowlist includes every regular file. Extension filtering identifies candidates, not verified playable media. Errors opening or enumerating directories or obtaining entry status discard partial results. The filesystem is not a transactional snapshot: changes during scanning may still affect results. No special handling of Windows reparse points, race-resistant symlink traversal, cancellation, or file-change fingerprints is implemented; Windows behavior remains to be tested.

A successful empty scan may remove all children, but a failed scan must leave the previous playlist revision intact. The resolver returns paths; the existing editor reconciles occurrences. A new successful scan does not automatically invalidate metadata for a surviving path whose content has changed. That will be handled through a later metadata/identity policy. The GUI continues using its mock editing code.

### Persistence TODO

- Introduce a versioned serializer/deserializer for persistent playlist and configuration state, separate from the domain and independent of the GUI. The OBS adapter owns the translation to OBS settings.
- Use monotonically increasing, nonzero occurrence IDs; persist the allocator high-water mark with the configuration and validate it against restored IDs. Handle overflow explicitly; never recycle IDs that history or outstanding work may reference.
- Decide which directory-derived IDs/cache, traversal state and playback position survive restart according to restart policy; configuration and runtime state have distinct semantics.
- Serialize paths with explicit UTF-8 encoding, with a documented native-platform interpretation. Cross-platform relocation/remapping is separate from separator conversion; do not assume Windows and Linux paths identify the same resource.

## Seventh iteration — media metadata provider

`adapters/ffmpeg/metadata_provider.hpp` exposes a synchronous probe accepting a domain `Location`. It returns `Metadata`, `ProbeFailure` (category and diagnostic), or `ProbeDeferred` for URLs. It neither owns media items nor allocates IDs, caches, schedules jobs, or edits snapshots. The controller applies successful results through `update_metadata` and must reject stale results; a failed metadata probe is not proof that playback will fail.

Local regular files are opened using UTF-8 paths and libavformat, with a file-only protocol whitelist. Container tags take precedence, with missing tags filled from the first audio stream (otherwise first non-attached-picture video stream). Title, artist, license and copyright are independent strings; absence is empty and no license is inferred. Duration is optional, in milliseconds, from container duration (truncated to milliseconds); FFmpeg may estimate it. A recognized audio/video stream is required, but probing is not full decoding or validation. No remote URL is opened; remote metadata may be supplied by the playback backend later. Local probing can still block on filesystem or demuxer operations; schedule it outside the controller lock. No cancellation, strict local sandbox, fingerprinting, or probing cache is introduced here.

The adapter is an optional CMake target (`BUILD_METADATA_PROVIDER`, default ON) using pkg-config for libavformat and libavutil. On Manjaro install `ffmpeg` and `pkgconf`; Windows package discovery and Unicode paths are not verified. To build only existing dependency-free tests use `-DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=OFF`. No FFmpeg command-line executable is needed at runtime or for the tests. The test fixtures are original generated silence; see `tests/fixtures/README.md` for reproduction. Existing four suites pass; the new adapter and its five contract tests cannot be compiled here because FFmpeg development headers/pkg-config files are missing. Fixtures were independently verified with ffprobe. All C++ files passed clangd formatting, including a no-change second pass. Qt is unchanged.

## Eighth iteration — identity allocation and player port

Each OBS source instance will own its own allocator, playlist, traversal, controller, backend and configuration. Scene references to the same source share that state; distinct source instances are isolated. Occurrence IDs are scoped to a source. `ItemIdAllocator` is an unsynchronized monotonic counter with an explicit high-water mark, starting at zero and issuing nonzero IDs. Exhaustion throws rather than wrapping. Consumed IDs are not reclaimed, even on failed edits. The future serializer must persist the high-water mark and reject restored configurations whose existing IDs exceed it; allocator construction alone does not validate restored playlists.

`application/playback/player.hpp` defines the standard-C++ application port for one decoder. It has no playlist traversal, source activation policy, Qt or OBS dependency. A load request carries a locator, decoder options and a per-load token distinct from occurrence identity. Events own their payloads and carry the originating token, allowing the controller to reject callbacks from obsolete loads even when the same item is replayed. The controller serializes commands, queues callbacks without reentrant calls, and distinguishes natural EOF, stop and failure. Backend implementations must quiesce notifications on sink detachment/destruction. The port is provisional until tested against a concrete backend; no backend or controller is implemented in this iteration. Status positions/durations are media timeline values; wall-clock countdown adjustment is a controller concern.

Path policy (agreed, enforcement deferred to configuration/restore boundaries): persist absolute native-platform paths, reject relative paths and unexpanded tilde syntax, do not implicitly depend on OBS working directory. Absolute paths containing `..` are permitted; avoid lexical normalization that changes symlink semantics. Profile relocation/home expansion may be explicit future features. Existing fixtures and path behavior are unchanged. ProbeDeferred is an operation result, not a failure; backend-discovered metadata may be applied later if the backend supports it. Windows FFmpeg packaging/discovery remains an integration concern.

## Ninth iteration — deterministic mock player

`tests/support/mock_player.hpp` implements the `Player` port in the test-only `playlist-mock-player` target. It owns a single load request and status, and never opens media, starts timers, creates threads, consults a playlist or performs real I/O. Commands and test-driver methods are serialized on one thread. Notifications are synchronous, and the sink must not reenter the mock. Sink detachment is immediate in this single-threaded implementation; concurrent callback quiescence remains a real backend responsibility.

Tests explicitly drive `ready`, `advance`, `finish`, `fail` and `discover_metadata`. Advancement takes media-timeline time, not wall-clock time; reaching duration does not implicitly emit EOF. Seeking clamps to valid bounds and ignores unseekable resources. Pause during loading records an intent honored at readiness; stopping cancels readiness. These are mock policies to exercise the controller, not yet claims about OBS decoder behavior. `deliver_delayed` injects an owned event with its original token and deliberately does not modify current backend status. Tokens are assigned by the caller; the mock does not reject stale tokens at delivery, because that is the controller's responsibility. The mock reports failure via PlaybackFailed followed by StateChanged(failed); the controller must treat these as one terminal outcome. No event queue is introduced here. The future controller should own a framework-independent ingress queue or equivalent serialized executor, with adapters free to bridge notifications to Qt or OBS threads.

Seven new runtime contract tests cover explicit readiness, transport, terminal outcomes, stale tokens, remote metadata and unknown duration, sink detachment/source isolation, and loading commands. All seven dependency-free CTest targets pass. Qt and FFmpeg adapters are unchanged and were not rebuilt in this environment. The existing GUI continues to use its original simulated transport until the controller is connected. All C++ files were formatted via clangd; the second pass made no changes.

## Tenth iteration — basic playback controller

`application/playback/playback_controller.hpp` introduces the `playlist-application` target. The controller owns a player, a fixed immutable playlist snapshot, a traversal and per-attempt tokens. Commands and backend events enter the same mutex-protected FIFO. Only the owner thread calls `step()` and `snapshot()`. `step()` removes one message under the ingress lock, then releases the lock before processing it; synchronous decoder callbacks can safely enqueue new events. There is no worker thread, Qt event loop, blocking drain or automatic scheduler. Producers must stop posting before destruction; the backend must quiesce callbacks when its sink is detached. Destruction detaches the sink before stopping the player. A production scheduler and thread-safe publication to readers are deferred. The snapshot is a coherent value returned on the owner thread, not yet a cross-thread subscription or publication API.

`Start` creates a sequential traversal from the first item when inactive, and is a no-op while active (including paused/loading). `Resume` is separate. `Select`, `Next` and `Previous` navigate through the real PlaybackOrder and load a fresh token. Manual Next at the end stops rather than completing. Empty start stops without loading. Stop retires the token before calling the backend. Natural EOF advances, or marks the session completed if no next item exists. The last cursor is retained on stop/completion; it is not proof of active playback. Old callbacks, including duplicate terminal notifications and events from a previous attempt of the same item, are ignored. Events for the same attempt are assumed to be delivered in causal order by the backend. Failure currently terminates the session with a diagnostic (fail-closed); skip-on-failure and failure exhaustion are deferred until policy implementation. Metadata events are intentionally not applied yet. Backend commands are expected to report operational errors through the Player contract, rather than throw.

Six integration contracts use the real Playlist and PlaybackOrder with MockPlayer: natural completion and duplicate EOF, stop and stale tokens, manual selection/history/transport, failure and duplicate terminal notifications, empty playlists/source isolation, and cross-thread command ingress with loading cancellation. The integration suite has no clock sleeps. The producer thread in the ingress test only posts commands; deterministic owner-thread processing remains explicit. Playlist edits, allocator ownership, directory/metadata jobs, shuffle/loop, playback limits, activation/streaming policies, wall-clock duration and asynchronous immutable publication are not wired into the controller yet. GUI and OBS integration remain unchanged.

## Eleventh iteration — controller-owned playlist mutations

The controller accepts `EditCommand` values through the same FIFO as transport commands and backend events. InsertMedia/InsertDirectory, RemoveEntry, MoveEntry, ConfigureMedia/ConfigureDirectory, RefreshDirectory and UpdateMetadata delegate to the existing pure editor functions. The controller owns the per-source ID allocator; callers supply locators, not new IDs. Construction derives the maximum existing ID (including empty directory entries), or accepts a restored high-water mark that must be at least that maximum. The snapshot exposes the allocator high-water mark for future serialization. Failed edits and unchanged configurations may consume IDs; they are never reclaimed.

Each mutation prepares a replacement immutable playlist, flattened IDs and a reconciled copy of PlaybackOrder before committing them on the owner thread. Metadata-only changes do not reconcile traversal. Existing snapshots remain valid; no player reload occurs merely because the playlist changes. A removed/replaced current occurrence may finish playing while other playable entries remain; the next traversal operation skips removed identities. If the playable collection becomes empty, stop and retire the token immediately. Invalid target/position/identity exhaustion errors are reported in `edit_error`, separately from playback errors, and leave the playlist and traversal unchanged; a successful edit clears the edit diagnostic. This remains owner-thread publication, not yet a cross-thread subscription mechanism.

Current-token backend metadata is applied only if the corresponding occurrence still exists. Nonempty tags and known duration merge into the existing metadata so partial backend information cannot erase license or other known tags. Stale tokens and metadata for removed items are ignored. Explicit UpdateMetadata replaces metadata. RefreshDirectory takes ordered successful scan results only; asynchronous scheduling, request-generation validation (including out-of-order scans of the same surviving directory), path validation and probe freshness are deferred. Do not send failed scans as empty results.

Retry lifecycle requirement for the next policy increment: no accumulating retry queue and no implicit repeated load of the same failed candidate. Skip terminal failures, track distinct failed candidates in a bounded traversal/cycle, and terminate with a failure if no candidate can play. Retire each attempt token before advancing; duplicate terminal events are ignored. Define reset boundaries for new sessions, successful playback and explicit manual retries; avoid allowing looping or rapid playlist changes to create an unbounded failure loop. Timeouts/cancellation for network opening remain backend concerns. Failure currently remains fail-closed, as in v10.

Four additional controller integration tests cover active edits and order reconciliation, replacement/stale metadata, directory refresh/invalid edits/empty stop, and restored allocator watermark. GUI, Qt and FFmpeg adapters are unchanged; actual async workers, policy logic and persistence remain future work.


## Twelfth iteration — playback policies and bounded failure recovery

`PlaybackPolicy` is separate from `PlayerOptions`: shuffle, loop and an optional positive item limit belong to session orchestration, not to the decoder. `SetPlaybackPolicy` is serialized through the same command ingress as transport and edits. The constructor also accepts an initial policy after the optional restored identity watermark. A zero limit is rejected (constructor throws, command reports `policy_error` without modifying policy or traversal); `std::nullopt` means unlimited. The snapshot exposes the effective policy, completed item count and last failure diagnostics keyed by surviving occurrence IDs.

### Traversal and session accounting

- Start while inactive resets the session's completed count, resets failure recovery and creates a fresh traversal using the configured shuffle mode. Start while active remains a no-op; Resume remains separate. Explicit selection of the current identity loads a fresh attempt and is a manual retry/restart.
- Shuffle mode changes rebuild only the pending suffix through PlaybackOrder. Loop changes do not reload media. Playlist edits continue to reconcile immediately; a controller-side boundary policy for automatically scheduled directory refresh is deferred until workers are integrated.
- A loop at the end of traversal creates a new traversal (and fresh shuffle permutation if enabled) without resetting the session's completed count. Previous follows the current traversal's history and does not wrap across cycles. Manual Next at the end wraps if looping, otherwise stops. Successful explicit navigation from an inactive session resets completion accounting while retaining the existing traversal semantics; Start is the explicit fresh traversal.
- A limit counts accepted natural EOF events, including explicitly replayed items that finish. Failed loads and manual skips do not count. The limit takes precedence over looping and is evaluated at natural EOF. Lowering a limit during playback does not interrupt the current track. A finite playlist without looping can finish before reaching its limit. The limit does not truncate the underlying playlist or the full traversal permutation; the eventual GUI/countdown must derive the effective remaining session from the policy.
- Natural final EOF completes the session, even if an earlier item was skipped after failure. Exhaustion following a terminal failure is failed, never natural completion, even if earlier items succeeded. Manual stop and manual exhaustion without looping are stopped, not completed. Duplicate EOF/failure events cannot count or advance twice.

### Failure lifecycle

There is no retry queue. At the first accepted terminal failure of an episode, freeze the set of existing playable occurrence identities. Remove each failed identity from this set before advancing. Select the next eligible surviving identity in traversal order. If looping and there is no eligible identity ahead, reset the traversal and search once from its beginning. Newly inserted/refreshed identities are not eligible during the ongoing recovery episode; removed candidates are pruned. Consequently, continuous directory discovery cannot extend a failure episode indefinitely. A ready/playing notification does not reset recovery: a decoder that opens successfully but fails immediately must not create an infinite loop. Accepted natural EOF, explicit manual navigation/retry, or termination/new session resets the episode. No timers or retry jobs are created, and every load still has its own token. Network timeouts and cancellation remain backend responsibilities.

Last observed failures are stored once per surviving occurrence, replaced on a new failure, cleared on successful natural EOF for that occurrence, and removed when the occurrence disappears. These are historical diagnostics, not continuous availability checks. The final session error is separate from item diagnostics and from edit/policy errors. The Player port documents that a diagnostic PlaybackFailed should precede a redundant failed StateChanged; either event alone is terminal, and subsequent events with retired tokens are discarded.

Eight additional controller contracts cover shuffle/live edits, loop/limit composition, shuffled completion limits and manual skips, bounded recovery under repeated directory refresh, recovery wrap and successful EOF reset, live limit changes, mixed outcomes and manual retry/removal of candidates. The original failure test now verifies skipping and exhaustion instead of v10's fail-closed behavior. No changes to the core traversal, editor, MockPlayer, Qt preview or FFmpeg implementation were needed. Visibility/activation/restart and established-stream gating, live decoder option updates, async workers, countdown calculations, cross-thread snapshot publication, persistence and OBS/GUI wiring remain deferred.

## v13 — Visibility, restart and streaming activation policies

`LifecyclePolicy` belongs to the controller, independent of traversal policy and decoder options. `SetSourceActive` and `SetStreamingEstablished` supply environment facts through the same command queue as transport and editing. Initial environmental state is inactive/offline; the host must supply its actual initial state. No Qt or OBS dependency is required to exercise these policies.

- A rising source activation edge starts an inactive session or resumes a visibility-paused attempt. Duplicate notifications are idempotent. Continue mode leaves active playback alone on deactivation. Pause mode preserves token and position, including pause during loading. Stop mode retires the token and stops the backend.
- First-item restart starts a new traversal (shuffled when configured). Current-item restart preserves the traversal and reloads the surviving selected occurrence from the beginning with a fresh token. Both reset session completion accounting. A missing current occurrence falls back to fresh traversal. Explicit Start uses the same restart policy; when active it is a no-op (Resume is separate).
- The optional established-stream gate applies only to automatic start/resume. Deactivation cancels pending activation, and explicit Stop cancels it even while visible. Explicit transport remains available offline. Streaming loss alone does not stop or pause playback. A new streaming event does not restart an already playing item. Manual pause is not automatically undone by a visibility cycle.
- Changing the visibility/restart policy applies to subsequent lifecycle edges, not retroactively to the current source. Changing the gate can release an already pending activation. Automatic pause intent is inherited by a replacement load when a queued EOF/failure advances during deactivation.
- The controller snapshot exposes policy, active/established state, waiting-for-stream, and visibility-pause state. The OBS adapter must map actual program activation and established streaming notifications and seed those values on construction; source showing/preview and program activation are not interchangeable. The adapter must implement decoder-specific close-when-inactive behavior compatibly with pause/resume; that is not implemented here.

Seven additional deterministic integration contracts verify gate release and idempotence, cancellation/manual override, pause/resume and manual pause, loading and gated resume, restart and stale EOF, missing restart target and policy changes, and queued EOF inheriting pause intent. No changes to the Player port, MockPlayer, domain, Qt or FFmpeg adapters are required. Runtime OBS event mapping, GUI policy binding, workers, publication, duration and persistence remain future work.

## v14: asynchronous discovery integration

The application owns an optional `discovery::Discovery` port, injected into the
controller constructor. `playlist-discovery-worker` provides `make_default_worker()`
which delegates to the existing synchronous filesystem and optional FFmpeg adapters.
No adapter dependency enters `playlist-application`. Each source gets its own worker;
without injection the controller still supports explicit resolved edits as before.

New/restored directories are scanned shallowly and new/restored local media are
probed automatically. Newly discovered children are probed, surviving children are
not re-probed on every scan, and remote media are left to playback metadata. Explicit
`RequestDirectoryScan{id, recursive}` and `RequestMetadataProbe{id}` commands schedule
work; recursive selection is per request for now, not persisted. The optional FFmpeg
build returns Deferred when unavailable. Probe failure is diagnostic only and never
excludes a playback candidate. Accepted probe tags fill missing fields; playback tags
can replace nonempty values, and explicit metadata edits invalidate pending probes.
A same-path content replacement still needs a future metadata invalidation policy.

Results carry occurrence ID and a monotonically increasing, source-local generation.
Only the latest outstanding generation is accepted. Removed or replaced occurrences
cancel queued work, retire generations and remove diagnostics. Direct resolved edits
supersede matching pending operations. Failed scans preserve children; successful
empty scans clear them. Discovery results do not alter active playback tokens except
through the existing empty-playlist stop rule. Snapshot fields `pending_discovery`,
`discovery_errors`, and `waiting_for_discovery` expose independent discovery state.
Automatic activation waits for pending directory scans (not metadata probes) before
starting a new session, then reevaluates the stream gate. Manual start is not delayed;
it uses the currently available playlist. Manual stop or deactivation cancels pending
activation, not useful discovery work. Scans are applied as they arrive; active
sessions do not wait for them at playback boundaries yet.

The worker is a single thread per source with at most one queued request per ID plus
one running request. Superseding a queued request replaces it in place; cancellation
removes queued work. The queue lock is never held across I/O or result delivery.
Shutdown discards pending work, clears the sink and joins before controller members
are destroyed. Running synchronous I/O cannot currently be interrupted: teardown can
wait for that operation, especially on slow/mounted filesystems. No implicit retries,
no periodic refresh, no worker-to-controller direct mutation. The owner still drains
messages explicitly; cross-thread snapshot publication and executor wake-up are future
work. Pending requests are bounded by occurrence count, not a fixed global cap.

The discovery suite checks stale scan and probe rejection, failed versus empty scan,
explicit metadata precedence, removal cancellation, startup waiting, real resolver
and optional FFmpeg wiring, and worker request coalescing with condition variables.

## v15: controller execution and immutable publication

`ControllerRuntime` owns a `PlaybackController` and a single `std::jthread` per
source. The controller's existing FIFO remains the only ingress for commands,
player events and discovery results. Producers notify a stop-aware condition
variable after enqueueing; `wait_step(stop_token)` blocks without polling and
processes one message outside the queue mutex. `step()` remains available for
manual deterministic tests. Do not mix the two execution modes or retain an
external controller pointer after transferring ownership to the runtime.

Source initialization and playback activation are distinct. Constructing the
controller schedules restored directories and local metadata probes immediately;
the runtime processes their results independently of scene/source visibility.
Automatic activation waits for initial directory discovery and the streaming
condition, but not metadata probes. The OBS adapter must create the runtime when
its source is created/restored (not when first shown), and supply the effective
activation state, including scene/source visibility semantics, when integrated.
The current runtime and discovery worker each have one thread per source; a
shared discovery pool is a possible future optimization, not implemented here.

`PublishedState` is a `shared_ptr<const PublishedSnapshot>` containing a revision
and the entire `ControllerSnapshot`. Revision zero is available synchronously
before the runtime constructor returns; one complete publication follows each
processed message, even if the message makes no observable change. A short
publication mutex protects pointer swaps and acquisition, not playlist access,
backend calls or snapshot construction. Readers retain old snapshots safely,
including after the runtime is destroyed. Revisions are runtime-local and are
not persisted. GUI consumers can acquire the latest state without waiting;
`wait_for_change(previous, timeout)` is for blocking consumers/tests, not GUI
threads. Intermediate revisions may be skipped by readers; publication is a
latest-state interface, not a reliable event subscription. No notification or
callback executes GUI code on the runtime thread. Qt marshalling/notification
and high-frequency status sampling/coalescing remain future work.

The runtime closes external ingress on destruction, requests stop, wakes idle
execution, finishes any in-progress message and discards queued messages rather
than draining them. Controller destruction runs on the execution thread after
processing stops, shuts down discovery and detaches the player sink before
stopping the backend. The destructor joins before returning. Initial controller
construction/sink attachment occurs on the constructing thread; this contract
assumes serialized player calls, not fixed thread affinity. An OBS/Qt backend
with affinity requirements must marshal such operations appropriately. External
producers/readers must cease using the runtime before destruction begins; keeping
a published snapshot does not require keeping the runtime alive. As in v14,
in-flight synchronous discovery may delay teardown.

An unexpected dispatch/publication exception closes ingress, records an
`exception_ptr` available through `failure()`, retains the last complete
publication and tears down the controller. It does not masquerade as an ordinary
media failure. `post()` returns false once ingress is closed, but true means only
accepted for processing, not execution guaranteed. There is no automatic runtime
restart. A failed runtime's last published state is historical; consumers must
check the separate runtime fault. This path assumes backend destruction and sink
detachment satisfy their non-throwing teardown obligations.

Five new runtime contracts cover immutable coherent publication and old revision
retention, concurrent producers/readers and source isolation, discovery waking an
inactive controller, stop-aware idle shutdown, and unexpected execution failure.
No test uses sleeps; blocking waits have deadlines to make failures diagnosable.

## v16: Playback timing and remaining-session estimates

`application/playback/timing.hpp` defines a pure calculation component. The
controller supplies the current decoder status, current occurrence's metadata
fallback, effective traversal suffix, configured cycle durations, speed, and
remaining natural-completion budget. The calculator does not query the player,
access a filesystem, mutate traversal, generate a shuffle, or read a clock.
Every coherent controller/runtime snapshot now includes `PlaybackTiming`.

- `elapsed` and `duration` describe the media timeline. `track_remaining` and
  `session_remaining` describe remaining playback time at configured speed,
  rounded up to milliseconds. They exclude loading/buffering delays and future
  pauses, and assume successful natural completion under the current policy and
  membership. A paused track retains its estimate, not a ticking deadline.
- `TimeEstimate` distinguishes `finite` (including zero), `unknown` (missing
  duration/position, unpredictable future shuffled prefix, or unrepresentable
  result), `unbounded` (loop with no completion limit and available candidates),
  and `unavailable` (no active attempt/session, including initial waiting,
  stopped and failed sessions). A naturally completed session reports finite zero.
  A zero estimate is never a completion event; accepted natural EOF drives
  completion. A URL alone does not establish that its duration is unbounded.
- Current decoder duration takes precedence over metadata. Loading starts at
  media position zero; a missing position during playback remains unknown.
  Negative positions and overshoots clamp to the timeline, and negative durations
  are treated as unknown. The current attempt retains its metadata fallback even
  when removed from the playlist; current-token metadata can refine that fallback
  without restoring the removed occurrence. Future occurrences use their stored
  metadata. Explicit metadata changes and discovery are reflected in subsequent
  coherent publications.
- The suffix follows the actual traversal cursor, including surviving historical
  successors after backward navigation and excluding removed identities. Only the
  remaining completion budget contributes; a reduced limit still waits for the
  current EOF, and a non-looping playlist can finish before reaching its limit.
  Recovery estimates assume the current candidate succeeds naturally, which
  clears the recovery episode. Last-failure diagnostics are not a permanent filter.
- Future complete loop cycles contribute their total without materializing or
  iterating every repetition. A sequential partial cycle uses its configured
  prefix; a shuffled partial cycle with unequal/unknown durations cannot be
  predicted before the next permutation exists. Equal known durations make such
  a prefix predictable. No random state is consumed by estimation. The arithmetic
  is bounded by the current traversal and one configured cycle, not the limit.
- Seeking already uses `Seek{position}` in media timeline units. The controller
  does not optimistically change its playhead: the current-token backend status
  notification reports the new actual position. The Player port now explicitly
  documents position-change notifications, including seek acknowledgements. Old
  playback-token notifications cannot affect timing. No periodic controller
  polling, wall-clock extrapolation, or new thread is introduced; the real OBS
  backend must provide position updates at a sensible cadence. A backend must
  distinguish a genuinely zero duration from an unavailable duration.

Four additional controller integration contracts cover seek/pause/live edits,
limits and stale playhead updates, actual shuffled order and historical cursor
navigation, and waiting/failure/retained-attempt metadata. Two isolated timing
contracts exercise speed, limits, loop arithmetic, unknown/zero/unbounded values,
clamping, rounding, equal-duration shuffle and overflow handling. The existing
runtime publication test also checks coherent timing across a playlist edit and
old-revision retention. All eleven dependency-free CTest targets pass. Qt and
FFmpeg are unchanged and were not rebuilt here. The real OBS reporting cadence,
GUI seek wiring, completion notification delivery, and explicitly classified live
media durations remain future integration work.

## v17: Directory refresh policies and playback-boundary reconciliation

`RefreshPolicy{.on_track_change = true}` enables automatic directory refresh;
manual-only refresh is the default. It is an application policy, independent of
visibility, shuffle/loop, and decoder options. The controller accepts the policy
on construction or via `SetRefreshPolicy`. Initial scans still run immediately
when the source is restored/created, even when automatic refresh is disabled.
Manual scans and explicit resolved edits also work independently of the policy.

- When loading a track (or enabling the policy during an active attempt), the
  controller requests one automatic scan per configured directory that has no
  pending request or staged result. Scans are prefetched during playback, never
  awaited at EOF; the existing discovery worker and generation checks are reused.
  No periodic timer, filesystem watcher, additional thread, or retry queue.
- Successful automatic scan results received during an active session are staged
  by directory identity. The playlist, traversal, active playback token, timing
  inputs and metadata remain unchanged until a playback boundary. The snapshot
  exposes `staged_directory_refreshes` (directory IDs) separately from pending
  I/O, and includes the current `refresh_policy`. An automatic failure publishes
  its diagnostic immediately and retains cached children.
- Natural forward advancement and manual navigation commit ready scans before
  choosing the next item; invalid navigation requests do not flush staging. A
  valid target can disappear during reconciliation, in which case it must not be
  loaded. All ready directories are folded into one playlist revision and one
  traversal reconciliation, preserving the committed prefix and reshuffling only
  eligible pending items as required by PlaybackOrder. Probes for new children
  are scheduled after commit. Staging is also flushed at stop, completion or
  terminal failure, when it can no longer influence that session. Successful
  scans arriving while inactive are applied immediately, without starting playback.
- No playback gap is introduced intentionally. A late scan is not resubmitted at
  every boundary: the next track uses the last committed membership and the
  result can be used at a later boundary. If the last EOF occurs before the scan
  returns, the session completes rather than waiting for more candidates; the
  result is useful for the next session. Even a fast prefetch is not a guarantee
  of detecting filesystem changes occurring later in that track. A strict
  scan-at-EOF/wait-for-fresh-results mode is not implemented.
- The natural completion budget takes precedence over refreshed membership. A
  successful empty staged scan at natural EOF still produces natural completion
  (unless another eligible item exists), rather than changing the outcome to a
  manual stop. Explicit immediate edits that empty an active playlist retain the
  existing stop semantics. There is no automatic restart on discovery alone.
- Automatic failure advancement does not commit staged scans or schedule new
  automatic scans while a consecutive failure episode is active. The frozen
  failure candidate set remains authoritative; explicit edits still reconcile
  and prune it as before, and new identities cannot extend it. Successful EOF,
  explicit navigation or session termination ends that recovery episode.
- A manual scan supersedes a staged result and any pending generation for the
  same directory. An explicit resolved refresh retires outstanding work before
  committing its revision, including when that edit stops an emptied playlist.
  Removing or replacing a directory retires its work. Disabling automatic
  refresh cancels only automatic generations and discards staged results;
  independent manual and initial requests remain valid. If cancelling a scan
  releases a pending automatic activation, the activation conditions are
  reevaluated. In-flight synchronous I/O remains non-interruptible as before.
- `DirectoryEntry::recursive` is now configured per directory (default false).
  `InsertDirectory` accepts the same flag, a path replacement preserves the
  directory's scan option while assigning a new identity, and changing recursion
  preserves identity/cached children until a successful scan. An explicit
  `RequestDirectoryScan{id, true/false}` now updates the configured recursion
  option and requests an immediate scan. `RequestDirectoryScan{id}` uses the
  existing option, rather than silently reverting to shallow discovery. Initial,
  manual and automatic scans all use the configured option. The future serializer
  must persist it together with the source refresh policy.

Nine additional deterministic discovery integration contracts cover staged
reconciliation, late scans and completion, manual supersession, empty boundary
and failure exhaustion, cancellation and directory removal, batched shuffle,
activation release, failed scans and completion limits, and manual navigation.
The existing manual discovery fixture also verifies recursion persistence.
Qt preview and FFmpeg integration are unchanged and were not rebuilt here.

### Deferred user-facing documentation and distribution

- Create a user-facing guide (not merely the developer README) with installation,
  quick-start/how-to examples, source configuration, directory refresh and
  recursive discovery, playback/visibility/restart/streaming policies, error
  diagnostics, seeking, and practical scene/countdown automation examples.
- Explain timing semantics and how to obtain a reliable remaining-session
  estimate: known finite durations, initialized traversal, sufficient available
  items, a finite completion limit or non-looping playlist, and predictable future
  cycles. Explain unknown/unbounded/unavailable values, speed, seek/pause,
  buffering exclusions, refresh/edits/failures, future shuffled prefixes, and
  why zero remaining time must never substitute for a natural completion event.
- Prepare Arch Linux AUR packaging (PKGBUILD, dependency/build/install layout,
  OBS compatibility, source release/checksums and packaging validation on Arch).
  Resolve project licensing, naming, release strategy and optional FFmpeg
  dependency handling before publishing the package. AUR publication is deferred.

## v18: versioned source configuration and restart checkpoint

`playlist-persistence` is an application-level target, independent of Qt, OBS,
FFmpeg and any serialization library. `persistence::capture(ControllerSnapshot)`
extracts a single coherent publication; `persistence::restore(Configuration,
Player, Discovery)` validates and constructs a fresh controller. It does not
activate playback. The controller snapshot now includes `player_options`.
The optional restored current ID is a selection in a newly initialized order,
not a restored playback session. Neither the old shuffle permutation nor its
history is persisted. `first_item` ignores that selection when starting a session;
`current_item` starts the selected occurrence from the beginning if still present.
A missing target falls back to the ordinary fresh traversal. The checkpoint is
the last selected/attempted surviving media occurrence, not necessarily a track
that finished successfully. A detached playing occurrence is not persisted as a
checkpoint. Seek-position restoration is deferred: it requires an explicit
resume-position policy and a token-scoped seek after the backend is ready.

The persistent configuration contains:

- Configured entries in configured order, nonzero occurrence IDs, file paths or
  URLs, directory paths and recursive flags, and cached directory child IDs/paths.
- The identity allocator high-water mark, including IDs of removed occurrences.
- Playback, lifecycle, player and refresh policies.
- An optional last selected media ID.

The child list is an **identity cache**, not verified availability. Startup scans
always run again when a discovery adapter is supplied, even if refresh-on-track
change is disabled and the source is inactive. The existing automatic activation
barrier waits for directory scans (not metadata probes). Successful scans retain
IDs only for surviving paths and remove missing children; newly found paths get
fresh IDs. A failed scan retains the previous child list and exposes a discovery
error, consistent with the normal refresh contract; playback may attempt cached
paths and use bounded failure recovery. Explicit manual startup can use the
currently available cache as before. No timestamps, staged results, metadata
(including explicitly updated tags), diagnostics, runtime counters, active
playback tokens, seek positions, source visibility or streaming flags are saved.
Metadata probes run again. If user-authored metadata overrides become a feature,
we must model them separately from discovered metadata before persisting them.

`playlist-json-codec` is an optional Boost.JSON adapter (Boost >= 1.75 headers;
compiled against 1.83 locally). The codec has no disk I/O. It converts between
`Configuration` and UTF-8 JSON with a mandatory `schema_version` of 1. The schema
uses tagged `file`, `url` and `directory` entries; directory children are file
entries. IDs, the allocator high-water mark and finite completion limits are
unsigned decimal strings, so 64-bit values survive JSON readers that use double
precision numbers. Nullable values use JSON null. Policy enums use named strings.
The codec rejects invalid JSON, unsupported versions, missing required fields,
wrong types, invalid enum values, zero/duplicate occurrence IDs, invalid counters,
nonplayable checkpoint IDs, zero speed/limit, relative local paths, embedded NUL
locators and invalid UTF-8. Unknown fields in a supported version are ignored;
there is no migration from earlier preview versions because they had no codec.
Boost.JSON handles duplicate object keys with its parser's behavior; the codec
validates the resulting object, not duplicate key spelling. A future schema
migration must be explicit, not silently reinterpret an unsupported version.

Paths are stored as native UTF-8 path strings. Absolute paths containing `..`
are allowed and not resolved lexically, because symlinks can change their meaning.
`~/` and relative paths are rejected by the persistence boundary; GUI/configuration
inputs still need to enforce or explicitly resolve those before issuing commands.
Cross-platform path remapping and non-UTF-8 POSIX filenames are not supported.
The serializer validates its generated JSON before returning, so it will not emit
invalid UTF-8. No filesystem checks are performed during validation.

Build the optional JSON adapter with Boost headers installed (Arch: `boost`):

```sh
cmake -S . -B build-core -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=OFF
cmake --build build-core -j
ctest --test-dir build-core -V
```

To build the typed persistence layer without any JSON dependency, additionally
pass `-DBUILD_JSON_CODEC=OFF`. OBS may eventually map this same configuration to
its `obs_data_t` settings rather than use the standalone JSON codec; this keeps
storage ownership, save/load callbacks, error recovery and scene-collection
migration outside the controller. No OBS settings writes are implemented yet.

The persistence suite covers configuration capture/restore, detached current
items, new allocator IDs, initial discovery with surviving/disappearing cached
children, absolute path validation, JSON round trips including Unicode and
maximum uint64 IDs, empty configuration, and rejection of malformed documents.


## Nineteenth iteration — controller-backed Qt integration

The Qt adapter now consumes `ControllerRuntime` publications instead of owning
its own playlist, traversal, playback clock or allocator. `make_playlist_window`
creates the modeless manager and its transport window on the GUI thread. The
caller owns the runtime and must destroy the window before the runtime. In the
preview, `main.cpp` composes the runtime with the real discovery worker and
optional metadata provider, a silent `SimulatedPlayer`, and optional JSON import
and export. `playlist-qt` does not depend on the JSON codec, FFmpeg or a particular
player implementation. The standalone preview begins with an empty playlist
unless a JSON file is supplied. No actual audio/video decoding occurs.

The manager posts value commands for all playlist edits, recursion configuration,
manual scans, playback settings, visibility/restart settings, refresh settings,
decoder options and transport. File dialogs yield absolute paths. URL inputs
reject empty values and embedded NUL. Add commands use `std::nullopt` position
for append-at-execution semantics, so a batch of posted additions cannot use a
stale GUI row count. The selection and expansion states are restored by ID
when the hierarchy changes. Metadata-only changes preserve model indexes;
traversal order, playing decoration, discovery state and warning diagnostics
come from the same coherent publication. `QAbstractItemModelTester` is included
in an offscreen Qt test target. The manager remains modeless with `Qt::Dialog`
window hints; actual i3 floating behavior still depends on WM configuration.

The GUI uses a 100 ms Qt timer to acquire the latest immutable publication;
unchanged publications are ignored. No GUI thread waits for the runtime, and no
extra GUI bridge thread is introduced. This is a latest-state presentation,
not a reliable application event stream. Playback buttons submit transport
commands; the seek slider uses the reported media timeline and carries the
attempt token captured during the gesture. `Seek::expected_token` is validated
by the controller, avoiding a race where a queued EOF changes the attempt
before the seek command executes. Keyboard and page seek steps also carry the
published token. Track and session time estimates are consumed directly from
the snapshot. The standalone transport has simulated Active and Streaming
switches for exercising lifecycle policies; these are not OBS controls.

`SetPlayerOptions` updates configured decoder options for subsequent loads.
It does not reload or change the speed of an already active decoder. The
controller retains the active load's speed and the pure timing calculator
uses configured future speed for the remaining suffix/cycles. Zero speed is
rejected. The GUI accepts a positive integer speed percentage; the eventual
OBS backend may impose a narrower supported range. The silent preview backend
reports synthetic 180-second local durations (not actual file durations) and
unknown, unseekable remote durations. It neither opens local files nor connects
to URLs. The real metadata provider still supplies actual discovered tags and
metadata durations to the playlist model. Its playback timing is demonstration
only, and can differ from metadata; hardware and close-when-inactive options
are stored but not enacted by the simulator. The simulator samples its steady
clock on a thread that blocks while inactive; pause/seek/stop/load are synchronized,
and event sink detachment quiesces callbacks. Existing deterministic MockPlayer
remains the integration-test backend.

`ControllerRuntime::post_fence()` returns a per-runtime sequence ID. A
publication with `completed_fence >= id` acknowledges that previously enqueued
commands have been processed. The fence does not imply they succeeded and does
not wait for work whose results have not yet been enqueued (e.g. scans or decoder
callbacks). The GUI uses fences to avoid overwriting locally edited settings
with older publications, and to export only after earlier queued edits have
been processed. Export is optional and supplied by the standalone composition
as a callback; JSON writes use `QSaveFile` for atomic replacement. Export
captures a single coherent publication, not every intermediate state.

### Persistence save scheduling — OBS integration TODO

Keep persistent configuration dirty tracking separate from serialization.
Request a save after committed settings/playlist edits, and after a successful
manual scan that actually changes cached membership. Capture the latest
configuration when OBS requests settings (including any periodic save request),
and flush it before source/application shutdown. Automatic refreshes and
track checkpoint changes may mark the cache dirty but should be coalesced into
those saves, not trigger repeated serialization. Metadata/position publications
do not require saving. A command ingress fence alone is insufficient to
acknowledge asynchronous manual scan completion; OBS integration must observe
the accepted scan result/commit separately. Standalone v19 supports explicit
fenced export and startup import only; automatic save, dirty notifications,
OBS save callbacks, and shutdown flush are not implemented yet. Closing the
preview while an export is still pending may cancel it; wait for export to
finish before closing. JSON encoding and disk writes happen on the GUI thread
for explicit export only; production save scheduling/I/O is still to be decided.

### Verification and limitations

The dependency-free and JSON-enabled C++ builds include controller tests for
queued append, attempt-scoped seek, next-load decoder options and mixed-speed
estimates, runtime fence acknowledgement, plus a silent backend contract test.
The Qt model test checks hierarchy, metadata-only index stability, traversal
order and diagnostics. Qt 6 development headers are unavailable in the generation
environment and package download was blocked by DNS, so the Qt adapter and its
offscreen model test have not been compiled or run here. FFmpeg development
headers are also unavailable. The GUI needs a local build and smoke test before
OBS integration. Filters toolbar integration, actual OBS media backend, native
transport placement, completion notifications, AUR packaging and user-facing
how-tos/timing documentation remain pending.

## v20 — traversal corrections from interactive GUI testing

This revision supersedes the earlier committed-prefix contract in sequential
mode. Sequential traversal is always the configured flattened media order;
selection and navigation move the cursor without promoting items. Configuration
reorders immediately determine the current item's new neighbors. If the current
item is removed, an internal detached cursor occupies a temporary gap after the
number of its old predecessors that survive the edit. The gap is retired on
navigation and excluded from the published sequential order, so visible order
numbers remain contiguous. This also covers a replacement at the removed slot.

The committed prefix is now specific to shuffle mode. Changing modes discards
previous traversal history, while preserving the current identity, decoder
attempt, position, pause intent and session completion count. Enabling shuffle
starts a new permutation with the current occurrence at the frontier (or a
fully shuffled, unselected sequence when there is no cursor); disabling shuffle
restores the entire configured order and relocates the cursor by identity.
Previously played items can become eligible again after a mode change. Unchanged
shuffle mode still retains committed history across edits and metadata updates.

Persistence restores the saved selection without changing sequential numbering.
First-item restart begins at the top; current-item restart begins the saved item
from zero if it survives initial discovery. Neither mode implicitly starts at
the item following the saved checkpoint. No schema change is necessary.

The completion limit deliberately continues to count natural EOFs, not manual
skips or failed attempts. Manual navigation recalculates the remaining estimate
from the new cursor and the remaining completion budget, so a countdown can jump
up or down when the user skips a track. A non-looping playlist can finish before
reaching the limit if the remaining traversal is exhausted. The GUI limit tooltip
now explains the EOF-only semantics. Countdown how-tos should include this caveat.

Regression coverage: later sequential selection, live reorder, detached cursor
navigation, mode changes (including detached playback), preserved token and
position, manual skip timing, restored checkpoint under both restart policies,
and model order numbering. The Qt model test requires a Qt-enabled build.

## v21 — directory configuration, explicit shuffle jumps and handoff

Configure always prompts for recursion, defaulting to the existing directory setting.
Cancel posts no change. A changed path and chosen recursion are one command; the
replacement identity's first scan uses the chosen flag. Same-path configuration
retains cached children and identity and requests a fresh manual scan.

Explicit user selection now uses `PlaybackOrder::jump()`: selecting a historical
shuffled item keeps the committed prefix through that item and releases/rebuilds
the remaining suffix, which is shuffled again. Ordinary Previous/Next and internal
`select()` retain history; pending explicit selection still promotes at the frontier.
No guarantee against random repetition of a recently played song. Active session
completion count is preserved, new decoder attempt receives a fresh token.
Sequential selection is unchanged.

Regression tests cover historical jump, controller selection accounting and directory
replacement/same-path scan options. All 13 dependency-free CTest targets passed;
10 modified C++ files formatted, second pass unchanged. Qt, FFmpeg and JSON-enabled
v21 builds were not verified here. GUI validation and real OBS backend are next.
See PROJECT_CONTEXT.txt and NEXT_PROMPT.txt for the self-contained handoff.

## v22 — experimental isolated OBS Player adapter

Historical v22 `BUILD_OBS_PLAYER` target pinned libobs 32.2.2 (removed in v26), with one private Media Source
per playback token, video-tick command dispatch and observed status/transport.
The controller and preview are unchanged. Nine deterministic adapter contract cases
compile the production implementation against a test-only API double.

Important: upstream `media_ended` cannot reliably distinguish EOF and decoder failure.
All ambiguous endings intentionally fail rather than increment completion count.
Local input only; no parent source registration, audio/video routing or lifecycle
integration yet. See [OBS_BACKEND.md](OBS_BACKEND_HISTORY.md) for API evidence, build instructions,
limitations and next milestone.

Verification: v21 baseline 13/13; v22 core-only and JSON-enabled core 14/14 each.
Six new C++ files formatted using clangd, second pass unchanged. Real OBS-enabled
configure blocked by missing SDK; Qt/FFmpeg and live OBS tests not performed.


## v23 — distinguish unverified termination from EOF

OBS 32.2.2 Media Source conflates natural end and failure; libmpv offers a better
end reason but no straightforward equivalent of OBS-native per-source PCM routing.
Retain stock Media Source. No additional dependency or duration-based EOF heuristic.
`PlayerState::ended_unverified` represents termination after observed output evidence
(nonempty audio or prior active video width); end before evidence and explicit
ERROR/STOPPED still fail. Very short audio may end between ticks; prior video width
is provisional and needs real-host verification. Last observed timeline is retained,
source/token retired, duplicate and stale publication suppressed.

`UnverifiedEndPolicy::reject` is the controller's default, preserving the natural
EOF-only completion limit and bounded failure recovery. Explicit constructor opt-in
`accept` counts an unverified end toward limits while recording the subset in
`ControllerSnapshot::unverified_completed_items`. It can count midstream failures;
no hidden opt-in, user-facing preference or persisted schema change. Future completion
automation must preserve provenance. See [OBS_BACKEND.md](OBS_BACKEND_HISTORY.md) for precise
contracts, upstream source analysis, alternatives and the local smoke-test plan.

Verification: v23 core-only 14/14 CTest targets; 14 OBS adapter and 35 controller
cases passed. JSON-enabled verification: 14/14 CTest targets passed (Boost 1.83). Nine modified C++ files
formatted via clangd; second pass zero changes. Real OBS configure still blocked by
missing matching SDK; live OBS, Qt/FFmpeg, Windows and TSan unverified. Parent routing
and actual OBS source registration remain future work.
