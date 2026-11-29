<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

> Historical development record through v30. Names, build commands and policies may be obsolete; use the current README, BUILDING.md and design documents.

# OBS playback adapter — architecture and integration history (v26)

## Historical v23 scope (see later sections for the loadable source)

`playlist::obs::ObsPlayer` implements the existing `playback::Player` interface.
`BUILD_OBS_PLAYER=ON` builds `playlist-obs-player` against libobs (`OBS::libobs`);
default OFF. v22–v25 pinned 32.2.2; v26 accepts the installed package version. There is no OBS plugin entry point, parent source,
rendering/audio routing, active/show propagation or settings/frontend integration.
The adapter is an integration increment, not a usable OBS playlist source yet.
No OBS dependency enters the domain or application. v23 extends the Player state
contract and controller completion accounting; existing default policy, persistence
schema, traversal and preview behavior are unchanged. No new playback dependency.

## Pinned upstream evidence

All findings below refer to the OBS Studio **32.2.2** tag, not master.

| Upstream source | Relevant contract |
| --- | --- |
| [libobs/obs.h](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs.h), [obs-source.h](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.h) | Private source creation, release, controllable-media flag, media state and transport APIs; capture callback signature. |
| [libobs/obs-source.c](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.c) | `obs_source_create_private` can return a non-null invalid source; `obs_obj_invalid` checks it. `obs_source_update` defers video source update. `obs_source_media_*` control calls queue actions, getters observe source callbacks. Source tick processes queued actions/update. Last release can defer destruction. Audio capture callback removal synchronizes with dispatch. `obs_source_get_frame` consumes the current async frame, unsuitable for polling readiness. |
| [libobs/obs-video.c](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-video.c), [libobs/obs.c](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs.c) | Video tick callbacks run before source ticks under the draw callbacks mutex; tick removal uses that same mutex. Do not remove/destroy from inside the tick. |
| [libobs/callback/signal.c](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/callback/signal.c) | Per-signal mutex protects dispatch and disconnect. Keep callback context alive until disconnect returns. |
| [obs-ffmpeg-source.c](https://github.com/obsproject/obs-studio/blob/32.2.2/plugins/obs-ffmpeg/obs-ffmpeg-source.c) | `media_started` and PLAYING may precede successful asynchronous open; `media_stopped` emits ENDED unless explicitly stopped. Time/duration and set-time use milliseconds. Local speed is 1–200%; remote reconnect/speed behavior differs. Source destroy closes media and joins decoder. |
| [media.c](https://github.com/obsproject/obs-studio/blob/32.2.2/shared/media-playback/media-playback/media.c) | Decoder thread opens asynchronously; natural EOF and decoder failures can converge on stop callback. Media timeline is media time, not wall time. Seek is asynchronous. FFmpeg options parsed and passed to demuxer; local open lacks the remote interrupt callback. |
| [shared/media-playback/CMakeLists.txt](https://github.com/obsproject/obs-studio/blob/32.2.2/shared/media-playback/CMakeLists.txt) | `OBS::media-playback` is an in-tree INTERFACE target carrying implementation sources and FFmpeg dependencies, not an installed libobs playback API. |
| [libobsConfig.cmake.in](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/cmake/libobsConfig.cmake.in) | CMake SDK package exports libobs target under OBS namespace. |

These are source-level findings, not real runtime measurements. No guarantee of
arbitrary libobs thread safety or decoder-internal data-race freedom is inferred.

## Ownership, execution and observations

* Host initializes audio/video and loads obs-ffmpeg before constructing the player;
  destroys players before OBS shutdown, outside tick callbacks and event sinks.
* One player per controller/source, one private `ffmpeg_source` and callback context
  per load attempt. Create with empty locator, connect callbacks, then update with
  actual path. Own/release the source and settings references; disconnect callbacks
  before releasing the source. Never wait for the OBS destruction queue.
* Controller commands enter a short mutex-protected mailbox, replacing earlier load
  or stop intents. OBS operations execute on the video tick except callback
  registration/removal and final cleanup. Tick removal quiesces tick access.
  Decoder callbacks only record atomic observations. No libobs calls under the
  publication mutex. The existing enqueue-only sink is invoked under that mutex to
  synchronize detachment; no reentrancy. Token recheck rejects in-flight stale samples.
* Loading is immediately visible. Readiness requires PLAYING/PAUSED plus
  nonempty audio capture or positive async video width on the fresh source.
  The width is a provisional proxy, not a decoded-frame callback: libobs sets
  async texture dimensions during rendering/preloaded-frame display, so a private
  unrendered video-only child may not become ready. See source-level details below. Pause
  during opening is applied once ready (possible short pre-roll). Default opening
  deadline is 10 seconds, evaluated on running ticks; not a hard I/O timeout.
* Poll actual status and timeline once per tick, deduplicating equal snapshots.
  Negative position and nonpositive duration are unknown; finite local duration
  allows best-effort seek, not proof of demuxer seekability. Seek clamps to duration.
  Pause/resume/seek requests are not acknowledgements; publish observed state/time.
  Stop immediately retires token; underlying stop/release happens at next tick or
  destruction. Old signals never carry a newer token.
* Absolute local paths only (UTF-8, no embedded NUL). Pass `protocol_whitelist=file`
  to FFmpeg to restrict protocol use; not a filesystem sandbox. Forward hardware
  decode, close-when-inactive and 1–200% speed settings; actual option effectiveness
  and lifecycle are unverified. Disable child looping and restart-on-activate.
  Remote input is explicitly rejected; reconnect/EOF semantics require separate work.

## Termination evidence and application policy (v23)

### Why neither duration nor the native signal proves natural EOF

In 32.2.2, `mp_media_next_packet` returns the FFmpeg demuxer result.
`mp_media_prepare_frames` treats `AVERROR_EOF` **and** `AVERROR_EXIT` as exhaustion
in its ordinary playback path; other read errors, decoder failures or scaling
failures can return false. `mp_media_thread_start` invokes `stop_cb` on failure;
`mp_media_eof` also reaches the same callback via `mp_media_reset`. That reset
can seek back to the file start before the terminal notification. The Media Source's
`media_stopped` sets ENDED and calls `obs_source_media_ended` unless explicitly stopped.
`libobs/obs-source.c` defines `media_ended` with a source pointer only; the media
state getter cannot recover the lost reason. No public per-attempt reason is available.
See the pinned upstream links above (especially `media.c` and `obs-ffmpeg-source.c`).

Position equal to duration is neither necessary nor sufficient: MP3 estimates
can be too long or short; seek, unknown durations, the decoder reset, and polling
cadence also make a final comparison unreliable. No duration threshold, elapsed
wall time or global log parsing is used as terminal evidence.

### Adapter classification

| Observation on the current attempt | Report |
| --- | --- |
| Sampled ERROR or unexpected STOPPED (even if end signal also observed) | `PlaybackFailed` |
| `media_ended` or ENDED without previous output evidence | `PlaybackFailed` |
| `media_ended` or ENDED with previous output evidence | `StateChanged{ended_unverified}` |
| Explicit stop/replacement/retired token | No completion; stale publication suppressed |
| Position at or beyond duration without termination | Continue reporting observed playback |

Evidence is a previous active readiness sample, or a nonempty audio capture
callback on the same fresh source (even if the whole clip fits between ticks).
A terminal width alone is not evidence; a preloaded frame can have dimensions.
Prior video readiness is still only a provisional width proxy (see
`get_base_width`, `set_async_texture_size`, `obs_source_update_async_video`, and
`obs_source_show_preloaded_video` in `libobs/obs-source.c`). Very short video-only
clips or unrendered children can still be misclassified as failed. Positive
width and nonempty audio do not establish presentation to the OBS output or
successful completion of the intended content. Verify video frame observation
and audio/video tail drain during real host/routing work. The native source can
clear video immediately on its own end; retirement of our child can also discard
buffered tail. No guarantee of complete output delivery is claimed.

The adapter retires the child and token before publishing a single terminal
observation, rechecking token under the publication mutex. An unverified end
retains the last observed position/duration (possibly unknown), disables seek,
and never fabricates final time or samples a rewound timeline as the end. Manual
stop and newer load intent retain precedence if they win the publication race.
`PlayerState::ended` still denotes a backend-confirmed EOF; ObsPlayer never emits it.

### Strict by default, explicit pragmatic acceptance

The new immutable construction parameter `UnverifiedEndPolicy` belongs to the
application controller, not the decoder or traversal. `reject` (default) treats
unverified ends as bounded diagnostic failures. `accept` permits unverified ends
to advance normally, count toward item limits, reset failure recovery and clear
previous item diagnostics. This is intentionally a tradeoff: a midstream failure
or truncated file may count after output was observed. It does not change how
explicit failures, stops, skips, stale tokens or initial open failures are handled.

Example construction for a future OBS host (not a shipped plugin or preference):

```cpp
using namespace playlist::playback;
PlaybackController controller{
    playlist, std::make_unique<playlist::obs::ObsPlayer>(),
    {}, std::nullopt, PlaybackPolicy{false, false, 3}, {}, {}, {},
    std::nullopt, UnverifiedEndPolicy::accept};
```

`ControllerSnapshot::completed_items` counts accepted completions, and
`unverified_completed_items` is the subset accepted without verified EOF.
Both reset at the normal new-session boundary; skips/stop do not increment them.
The snapshot also records `unverified_end_policy`. Existing callers and JSON
schema are unchanged; there is no user-facing setting yet. Do not silently
enable acceptance in the future production host; review it with the user and
expose provenance to any scene automation. The future reliable completion
notification must carry the same evidence, not infer completion from countdown
or only the final player's state.

### Backend alternatives reviewed

* **Stock OBS Media Source:** best integration fit now. No additional decoder
  dependency, native OBS audio/video and clock path. End reason is ambiguous;
  use the opt-in policy only if acceptable for the application.
* **Upstream OBS improvement:** add reason-bearing termination at the decoder
  and carry it through the Media Source to a documented source signal/API.
  Distinguish cancellation (`AVERROR_EXIT`), errors and drained EOF; don't just
  relabel the existing stop callback. A separate local build from OBS's in-tree
  `media-playback` sources would require FFmpeg, compatibility/maintenance and
  licensing review. Neither upstream patch nor vendored code is included here.
* **Direct FFmpeg:** can report demuxer return codes and decoder drain explicitly;
  still cannot promise file integrity (a truncated stream may report EOF). We
  would own decode scheduling, video formats, audio resampling, seeking, timing,
  hardware decode, interruption and source output. Not justified for this issue alone.
* **libmpv:** [client.h](https://github.com/mpv-player/mpv/blob/master/include/mpv/client.h)
  documents `MPV_EVENT_END_FILE` and EOF/STOP/QUIT/ERROR/REDIRECT reasons, including
  EOF on some broken or incomplete inputs. Its [render API](https://github.com/mpv-player/mpv/blob/master/include/mpv/render.h)
  provides embedded video with graphics-context/threading restrictions. There is
  no comparable straightforward public decoded PCM callback in the standard client/
  render APIs ([audio callback discussion](https://github.com/mpv-player/mpv-examples/issues/14));
  standard [audio outputs](https://mpv.io/manual/stable/#audio-output-drivers) are
  device/file outputs, not OBS per-source audio. External loopback or custom audio
  output would add buffering, routing and synchronization work; packaged libmpv
  also adds transitive dependencies and licensing review. This was an API/design
  review, not a specific mpv build or benchmark; no mpv dependency is introduced.

Before production integration, verify real audio/video readiness, seek behavior,
thread affinity (including decoder state getters), stalled playback, local I/O
blocking and tick latency; source creation can be expensive on the video thread.
Parent audio mixing, render routing and active/show ownership are a separate
increment; adding an active child alone does not mix its audio into a parent.

## Build and verification

```
cmake -S . -B build-obs -DBUILD_PREVIEW=OFF -DBUILD_METADATA_PROVIDER=OFF -DBUILD_JSON_CODEC=OFF -DBUILD_OBS_PLAYER=ON
cmake --build build-obs -j
ctest --test-dir build-obs --output-on-failure
```

Install the matching SDK or supply its prefix via `CMAKE_PREFIX_PATH`/`libobs_DIR`.
This builds a library, not an installable OBS module. The test target compiles the
same production adapter translation unit with an isolated deterministic libobs
API double. It exercises deferred controls, readiness, option mapping, stale tokens
(including replacement during sampling and terminal cleanup), timeout/terminal paths,
invalid requests, independent instances, timeline, short clips, explicit failure
precedence, both completion policies, sink detachment and teardown. Core controller
contracts additionally test mixed confirmed/unverified completions, counter reset,
manual and obsolete events, loop/limit accounting and bounded strict failure recovery.
It is not an ABI test or evidence of real decoder behavior.

Verification in this environment (GCC 14.2.0): v21 core 13/13; v22 core and JSON
14/14 each. v23 core-only Debug build 14/14 CTest targets; all 14 OBS and 35 controller
contract cases pass. v23 JSON-enabled verification: 14/14 CTest targets passed (Boost 1.83).
Nine modified C++ files formatted using clangd with existing .clang-format; second
pass zero changes. Real OBS-enabled configure attempted again but missing libobs
32.2.2 SDK; cannot claim actual adapter compile/link or runtime success. Qt/FFmpeg
headers, GUI, Windows and TSan unverified. Next local steps: validate v21 GUI regressions,
build with exact SDK, then develop real host smoke tests with valid audio/video,
VBR MP3 (missing/incorrect duration), very short clips, unknown duration, invalid/
truncated/corrupt input before and after output, rapid replacement, pause, seek,
stop, independent instances, teardown and final buffered output. Review acceptance
policy and determine whether an upstream reason-bearing API is worth pursuing.

## v24 — native OBS host and parent output bridge

The optional `BUILD_OBS_PLUGIN` module is now the composition root. The earlier
standalone adapter command still builds only a library. See README for the module
build and user installation. `OBS_ACCEPT_UNVERIFIED_ENDS` defaults OFF; recommend
explicit ON for smoke tests, not a change to the controller default or JSON schema.

Pinned upstream evidence (OBS 32.2.2):

- [obs-source.h](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.h):
  source flags, synchronous render callback, media transport, color space and source
  registration. Composite sources cannot be AUDIO inputs; use a normal AUDIO | VIDEO
  | CUSTOM_DRAW | CONTROLLABLE_MEDIA input to retain the parent's audio mixer/filters.
- [obs-source.c](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.c):
  deferred video-source update, active/show counters, capture dispatch under child
  audio/filter/callback locks, resampling, mixer selection and deferred destruction.
  The active lease is separate from parent lifecycle, zero mixer mask prevents child
  contribution to normal mixes, and raw capture occurs before mix selection. No
  parent composite audio traversal or active-child enumeration is used.
- [obs-module.h](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-module.h)
  and [obs-properties.h](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-properties.h):
  module entry and native deferred-update editable file list. Native transport callbacks
  enqueue; source update and video tick reconcile settings via runtime fences.
- [obs-ffmpeg-source.c](https://github.com/obsproject/obs-studio/blob/32.2.2/plugins/obs-ffmpeg/obs-ffmpeg-source.c):
  existing child lifecycle/media semantics retained, restart-on-activate disabled.

The per-instance ObsOutput publishes a shared reference to the current private decoder.
Readers retain it while rendering/querying; retirement unpublishes before disconnecting
callbacks and dropping the active lease. Capture buffers are borrowed and are copied
in the callback in OBS's resampled/remixed planar float format. Forward original
capture timestamp to parent from a dedicated worker, not while child locks are held.
This avoids the obvious child-audio -> parent-filter vs parent-render -> child-filter
lock inversion. It does NOT prove absence of all host deadlocks or A/V sync: synchronous
parent video and parent audio clock adjustment may differ from async child timing.
Queue bounded to one second; drop oldest if overloaded. Pending packets discarded at
retirement, an in-flight packet can still arrive and OBS may retain buffered audio.
No guaranteed drain, gapless transition or stale audio suppression across seek/stop.
These are live-test priorities, especially short media and EOF. Parent borrowed pointer
is used until its destroy callback returns; runtime/player torn down before output
worker joins. Do not wait on OBS deferred-destruction queue from destroy callbacks.

Native editor accepts only absolute local files. Reconcile matching occurrences and
retain existing IDs; duplicate identical paths are indistinguishable except occurrence
order. Insert/move before removing obsolete entries to avoid temporarily emptying a
nonempty replacement. Save coherent acknowledged JSON configuration on host save;
OBS native settings may be ahead of that snapshot and reconcile on restore. No schema
change; no guaranteed persistence of unacknowledged edits, no session counter restore.
Native seek captures current token at callback time, not gesture start. Restart is two
queued commands. Parent media state is session projection, not a verified EOF signal;
no parent completion automation signal emitted. Full Qt window ownership, directory/
remote UI, streaming gate and frontend notification work deferred.

Test double compiles production source registration, native settings planner, output
bridge and player. New host contract checks registration, settings reconciliation and
identity restore, native seek/stop, active lease/mixer mask, sample copy and timestamp,
dimensions/render delegation and teardown. Asynchronous integration test pumps ticks
with a bounded deadline and uses a condition variable for audio delivery; not a decoder
simulation or proof of actual host affinity. Real OBS build still requires matching SDK.

v24 verification: GCC 14.2.0, core-only CTest 14/14 and JSON-enabled CTest 15/15
(Boost 1.83), both after formatting. All 14 existing OBS player cases still pass.
14 changed/new C++ files formatted via clangd; second pass zero changes. Real
BUILD_OBS_PLUGIN configure fails because libobs 32.2.2 config/SDK is absent.
No actual module binary, host test, Qt/FFmpeg build or sanitizer result claimed.


## v25 — frontend editor and JSON-only configuration

v24 user host report passes registration, playback, parent mixer, video, transport,
accepted completion limit, independent instances, scene switching, removal/shutdown
(zero OBS-reported leaks). Mixer visibility lags; MP3 seek sometimes terminates while
video seek works. No workaround or policy default change. A/V sync, tail delivery,
filters and restart persistence unconfirmed.

Pinned API references (32.2.2):
- [frontend API header](https://github.com/obsproject/obs-studio/blob/32.2.2/frontend/api/obs-frontend-api.h): main window, Tools QAction, event callbacks, streaming facts and project save.
- [source API](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs.h) and [source info](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.h): enumeration, removal, type data/free callback, optional properties/update/save.
- [CMake export helper](https://github.com/obsproject/obs-studio/blob/32.2.2/cmake/common/helpers_common.cmake): installed OBS::obs-frontend-api export with canonical version.

BUILD_OBS_QT_EDITOR adds Qt/frontend linkage only when explicitly enabled. Source
registration no longer exposes native properties or update callback. Tools menu
lists live registered playlist sources; Qt manager uses a detachable access
capability to original runtime. No extra player or preview. Registry is type
infrastructure only, weak entries; no source refs retained by editors. Detach
precedes runtime destruction; source removal/collection change closes dialogs;
EXIT removes frontend hooks. Qt modal close deferral and event affinity require
real host tests. Streaming established facts wired; no completion signal.

JSON playlist_state replaces native settings, schema unchanged. Absent/empty JSON
migrates legacy fields, valid nonempty JSON wins, malformed JSON fails creation;
save removes obsolete fields only after serialization. No live external update
contract. User-configuration revisions trigger coalesced GUI-thread host saves;
source save snapshots without blocking. Pending asynchronous changes can be lost
at immediate exit. Automatic refresh/metadata/transport do not trigger project
saves. No backend routing/seek/termination changes in v25.

v25 verification: core-only 14/14 and JSON-enabled 15/15 CTest targets after
formatting. Production source registration/settings exercised with libobs test
double; Qt offscreen host-window test included but unrun. 19 changed/new C++
files formatted via clangd, second pass zero changes. Qt configure blocked by
missing Qt6 SDK, OBS frontend configure blocked by missing libobs 32.2.2 SDK.


## v26 — review refinements after live v25 validation

The user verified the v25 full Qt/OBS build and live editor, native controls,
per-source independence, save/restart and off-scene persistence, source removal,
collection changes, and exit with open editors. No apparent leaks. The file-picker
removal case was not verified because normal source controls are blocked while the
picker is modal. The user also reports 400% failures, initial toolbar unresponsiveness,
and staggered countdown/elapsed updates. See PROJECT_CONTEXT for the full report.

- Source runtime is held by a `shared_ptr` in the source; `RuntimeAccess` holds a
  `weak_ptr`. Each access method locks under the gate, uses a short lease and
  releases it before unlocking. `detach()` captures the final snapshot and clears
  the weak ref before source-owned host resources are released. On unexpected owner
  expiry, access rejects commands/fences and returns the last observed publication.
  The preview follows the same strong-owner/weak-access pattern. No editor owns an
  OBS source or retains a long-lived runtime lease.
- `playlist_state` is the sole source configuration key. Missing/empty JSON means
  a new empty playlist; nonempty invalid JSON rejects source creation. Removed v24
  native-field read/migration/unset and associated fake libobs APIs. Save writes only
  the JSON field and leaves other settings untouched. Schema unchanged.
- `find_package(libobs CONFIG REQUIRED)` and `find_package(obs-frontend-api CONFIG
  REQUIRED)` no longer enforce exact versions. Build against the installed host's
  matching development packages and Qt. API evidence is still pinned to the
  audited 32.2.2 tag; no broad compatibility guarantee.
- `PlaybackTiming.display` carries a presentation-only sample from the same
  publication. Quantize current media position to the previous whole wall-second
  boundary (`speed_percent * 10ms` in media time), except a reached estimated
  duration is exact. Compute both display countdowns from that aligned current
  position and the same future tail. Preserve unknown/unbounded/unavailable,
  overflow handling and exact millisecond timing. At a fixed speed and unchanged
  estimates all labels sample the same phase, not independent rounding thresholds.
  Precise elapsed still drives seeks and the slider. No decoder/EOF changes.
- OBS 32.2.2 [`MediaControls.cpp`](https://github.com/obsproject/obs-studio/blob/32.2.2/frontend/components/MediaControls.cpp)
  `RefreshControls` presents NONE as restartable, but `on_playPauseButton_clicked`
  handles STOPPED/ENDED/PLAYING/PAUSED, not NONE. The parent maps controller idle
  to STOPPED without changing the domain session state. ERROR remains ERROR.
  `SetSource` subscribes to media_started and native action signals. On the host
  parent source `video_tick`, after reading a coherent publication, signal
  `obs_source_media_started(parent)` once per token observed PLAYING. This refreshes
  the native toolbar for actual starts including editor/automatic ones. No signal
  during loading, no duplicate on pause/resume, no replay of stale token; best-effort
  observation, not guaranteed notification delivery for very short attempts.
  [`obs-source.c`](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.c)
  processes media actions before source tick and emits native command signals; the
  public `obs_source_media_started` emits only the signal, not another command.
  No parent media_ended or reliable session-completion signal introduced. Full
  toolbar synchronization for non-native pause/resume/stop and error/retry is not
  solved by this change; verify on host before expanding signal semantics.
- Same libobs source implementation: `obs_source_configurable` requires
  `get_properties`/`get_properties2`. Such callbacks are descriptor queries,
  including source-type queries without an instance, not a supported custom dialog
  launch hook. Frontend API opens the built-in Properties dialog; no public override
  identified. A one-button stub would still show native window/preview; a Qt event
  interception would depend on private frontend widgets. No hack introduced. Consider
  a supported shortcut/menu action for the selected source in a later increment.
- [`obs-ffmpeg-source.c`](https://github.com/obsproject/obs-studio/blob/32.2.2/plugins/obs-ffmpeg/obs-ffmpeg-source.c)
  declares 1–200% speed and substitutes 100 outside that range. Our adapter explicitly
  rejects out-of-range options before allocating a decoder to avoid silent mismatch
  with requested timing. 400% is an intentional failure-path test; leave unchanged.

Policy observations (deferred, user request): changing pause-when-inactive while
already off-scene does not pause immediately (current policy updates future edges);
changing first-item restart behavior off-scene reportedly requires two switches.
Investigate actual activation and pending-intent ordering before modifying policy
contracts. No changes to visibility/restart, MP3 seeking, audio buffering or
unverified-completion default. Modal picker blocks normal source removal; no claim
that an external removal while modal is safe until separately tested.

Test readability: source_contract has a six-phase plan at its top, spaced sections,
RAII cleanup and real production callback assertions for empty configuration, off-scene
edits, stable duplicate identities, native restart/pause/resume/seek/stop, activation,
output routing, start notification, detached handles, JSON restore and invalid JSON.
Restore missing contract descriptions across the suite. Add runtime expiration and
aligned-display timing tests; preserve explicit detach, 201% rejection and add 400%.

Verification: GCC 14.2.0 / Boost 1.83; 14/14 core-only and 15/15 JSON-enabled
CTest targets passed. Source and runtime contract targets passed 25 consecutive
runs each. Formatting of 20 modified C++ files is idempotent. Real OBS and Qt
configuration blocked by missing SDKs; no v26 host or FFmpeg verification here.


## v27 — parent lifecycle policies and toolbar boundary (historical intent model)

The parent continues to report program activation/deactivation through existing source
callbacks. Controller v27 now separates initial start from armed reactivation and supports
stop-and-reactivate, pause-and-reactivate, continue and stop-only. First/current/next/resume
apply only to a reactivation in the first two modes; see PROJECT_CONTEXT.txt section 5 for
exact initial/manual Start and counter semantics. Inactive visibility edits apply immediately.
The production source integration test exercises an editor policy change after deactivation,
observed decoder pause, same-token activation resume and lifecycle settings roundtrip.
No new libobs commands, child activation flags, decoder options, audio/video routing or
completion notifications. Strict default and explicit acceptance build unchanged.

Upstream evidence: OBS 32.2.2 [OBSBasic_ContextToolbar.cpp](https://github.com/obsproject/obs-studio/blob/32.2.2/frontend/widgets/OBSBasic_ContextToolbar.cpp),
`UpdateContextBar`, chooses `MediaControls` when the selected source declares
`OBS_SOURCE_CONTROLLABLE_MEDIA` (our parent does). Built-in specialized source toolbars
are selected by hardcoded IDs. The private ffmpeg decoder is not what exposes the parent's
toolbar. `ClearContextBar` destroys the widget on source/context changes. The public
[frontend API](https://docs.obsproject.com/reference-frontend-api?highlight=obs_frontend_get_current_scene)
provides Tools-menu actions and `obs_frontend_add_dock_by_id`/`obs_frontend_add_custom_qdock`,
not a context-toolbar extension registration. Avoid injecting buttons via private widget
names, event filters or source-ID spoofing. A small supported dock or selected-source action
may be useful later; no duplicate transport removal until native synchronization is tested.

User reports v26 Qt clock labels aligned, native toolbar clock rounding still staggered,
and source video/album-art transformations work (square bounds). Do not alter native
media timeline to compensate for host label rounding. The Qt warning for unsupported
OBS speed is advisory only, visible for positive values above 200 as well as invalid input;
backend remains unchanged. Qt/OBS SDK builds and real v27 lifecycle behavior remain to be
verified on host. Core and JSON suites pass (14/14 and 15/15); see project context.


## v28 — lifecycle edge reconciliation and native help descriptor

No adapter/decoder transport, active-source facts, token ownership, output routing,
completion accounting or acceptance default changes. The controller removes persistent
reactivation arming; current policy applies on next real rising edge, regardless of
manual/automatic stop or pause. Explicit transport may cancel the current gated action;
future cycles are unaffected. A stopped hidden source remains stopped until activation.
Missing checkpoint fallback respects shuffle and does not wrap valid nonlooping Next.
User's v27 host checklist passed all 11 cases; reported hidden Stop-only policy change
bug and delayed Pause+Resume. Timing delay not measured or changed here. Tools menu
stays; user prefers it to a required custom dock. No private UI manipulation.

Read-only native Properties:
- [obs-properties.h at 32.2.2](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-properties.h)
  declares obs_properties_create/destroy, obs_properties_add_text, OBS_TEXT_INFO and
  obs_property_text_set_info_word_wrap. Return a new descriptor list to host per query.
- [obs-source.c at 32.2.2](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.c)
  `obs_get_source_properties` calls the descriptor callback with null instance;
  `obs_source_properties` uses live instance; `obs_source_configurable` tests presence
  of callback. Callback does not access runtime/Qt or require live data.
- [properties-view.cpp at 32.2.2](https://github.com/obsproject/obs-studio/blob/32.2.2/shared/properties-view/properties-view.cpp)
  `AddText` for OBS_TEXT_INFO uses description as the label when value and long
  description are empty, and honors word wrapping. No default string or update
  callback is required. A single descriptor provides instruction, not editable
  configuration. Host may still show its own source preview/standard buttons.
  Dialog rendering/enablement and add-source flow must be tested in real OBS.

The API double implements only the descriptor calls needed to verify one wrapped
read-only entry, null/live queries and destruction. The production source contract
also exercises native manual pause then same-token activation, stop-only deactivation,
off-scene policy edit without a new decoder, fresh token exactly once on activation
and teardown/restored configuration. Not a real GUI or ABI test. No new SDK dependency.

Verification: both non-Qt build configurations pass, 14/14 core and 15/15 JSON;
source and controller targets each pass 25 consecutive executions. Seven modified
C++ files formatted idempotently. Actual OBS module configuration fails at missing
libobs SDK, standalone Qt configuration at missing Qt6 SDK; no live v28 verification.

## v29: accepted session completion and frontend scene actions

The controller publishes a historical immutable SessionCompleted only on an
accepted final end (item_limit or traversal_exhausted). Runtime opt-in FIFO
preserves distinct events across snapshot replacement. OBS drains it on the
parent video tick; no host frontend calls on this thread. Current completions
also produce parent obs_source_media_ended. Historical events still produce the
custom notification, with current=false. No replay on editor open or enabling
a rule. Normal EOF, strict rejection, cancellation and failure retain their
existing Player/controller semantics.

Global libobs signal declaration:

```text
void playlist_session_completed(ptr source, string final_token, string reason,
 string completed_items, string unverified_completed_items, bool source_active,
 bool streaming_established, bool current)
```

Source and calldata are borrowed for the synchronous callback only. Copy any
needed data before returning; do not block, reenter transport, or call frontend
functions from the callback. Token and counters are lossless decimal strings.
Reason is item_limit or traversal_exhausted. Active/streaming facts refer to the
completion; current means the completion was still current when delivered, not
a promise about later state. External consumers should enqueue their own work
and revalidate on the GUI thread. Headless builds also publish this signal.

v30 host-only settings playlist_completion_target and
playlist_completion_accept_unverified store the destination UUID and explicit
permission. Missing/default values disable; Defaults clears both. No originating
scene field or binding. Qt dialog and 250 ms frontend reconciliation use UUID
membership rather than names. Missing destination clears the entire rule and
requests project save; removing other scenes does not. Collection changes/loading/
exit suspend reconciliation and discard pending notices. Active source tree
membership in the current program scene is checked at dispatch; stale events,
rule edits, disallowed unverified counts and already-current destination suppress
action. Existing pending-action cancellation on program scene changes retained;
no additional shared-source lifecycle behavior or scene tracking. Simultaneous
identical destinations coalesce, conflicts suppress. All frontend calls run on
GUI thread, scene lists and current-source refs released via RAII; no registry
lock held during switching. No atomic guarantee across runtime and frontend
threads, no audio tail drain guarantee. Headless builds have no scene validation
or switching. No companion script needed for built-in feature.

OBS 32.2.2 reference evidence (not a pinned build dependency):
- https://github.com/obsproject/obs-studio/blob/32.2.2/frontend/api/obs-frontend-api.h — scene enumeration/list release, current scene ownership, lifecycle events.
- https://github.com/obsproject/obs-studio/blob/32.2.2/frontend/OBSStudioAPI.cpp — current program scene in Studio Mode, transition implementation, frontend event suppression during save/load.
- https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs.h — source UUID, active tree enumeration, source activity, media notifications.
- https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.c — source activity and active tree traversal, media notification implementation.
- https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/callback/signal.c — synchronous signal dispatch under callback locks.
- https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/callback/calldata.h — calldata lifetime and typed parameters.

Verification against API double only: source completion contracts in strict and
acceptance builds, registry/predicate tests, persistence across recreation; real
Qt/frontend compile and host behavior remain unverified (SDKs unavailable).
