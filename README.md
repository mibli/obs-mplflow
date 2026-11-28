# Playlist preview — first vertical slice

A standalone C++20/Qt 6 prototype. No OBS, FFmpeg or upstream plugin code is required. This is a new experimental implementation, not a patch to the existing plugin. Licensing for a future distributed plugin is deliberately not decided here.

## Build on Manjaro / Arch

With GCC, CMake and Qt 6 base installed (`sudo pacman -S --needed gcc cmake qt6-base`):

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/playlist-preview
```

Core-only build (no Qt):

```sh
cmake -S . -B build-core -DBUILD_PREVIEW=OFF
cmake --build build-core
ctest --test-dir build-core --output-on-failure
```

## Prototype scope

The sample entries are illustrative, not real media. Expand/collapse folders, select rows, double-click a media item to simulate playback, and stop mock playback. Playing rows have a play icon and bold text; folder children are muted visually but selectable. A collapsed directory containing the active item is marked too. The order column is sequential, not a shuffle implementation. Metadata is supplied by fixtures; files are not scanned or decoded.

## Boundaries

- `playlist-core`: standard C++ types and immutable-by-contract playlist snapshots. Hierarchical storage and derived flat indexing; no second media array. IDs identify occurrences rather than filenames. The caller supplies and preserves IDs across revisions. Folder children are a flat collection; production resolution will produce local files only.
- `playlist-qt`: read-only `QAbstractItemModel` adapter retaining a shared snapshot. Model calls and snapshot updates belong on the GUI thread. Snapshot replacement currently uses a full model reset; incremental updates and selection/expansion restoration are deferred.
- `playlist-preview`: fixture data and mock transport interaction. The adapter's `setPlaying` method is a temporary presentation input; the eventual controller will supply this together with playlist/traversal state in a coherent snapshot.

No background threads or mutexes are introduced yet: there is no concurrent mutation in this slice. Future publication will synchronize immutable snapshots at the controller boundary, not on every Qt data access.

## Next steps

Validate the Qt model in the standalone app, ideally with `QAbstractItemModelTester`; add stable selection/expansion restoration, directory resolution and refresh, then the independent PlaybackOrder and controller. Add OBS and FFmpeg adapters only once the domain contracts are exercised.

## Verification

The core target and tests were compiled and executed successfully with GCC/CMake in the generation environment. Qt 6 development packages were unavailable there; the preview has not been compiled or run there.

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
