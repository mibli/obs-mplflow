<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Public scripting API (version 1)

MPLFlow exposes a source-scoped read-only snapshot procedure and two global
libobs signals. The API works without the Qt frontend. It requires no additional
Lua library in MPLFlow: OBS provides the `obslua` bindings. All calls refer to a
particular source instance (`obs_mplflow_source`), not a scene or private decoder.

## Query a snapshot

Use `obs_source_get_proc_handler(source)` and call `mplflow_get_snapshot` with
an allocated `calldata_t`. There are no input fields. Check both the boolean
result of `proc_handler_call` (procedure found) and `valid` (data produced).
Check `api_version` before interpreting the fields. All fields below are output
parameters. Example in Lua, given a selected source UUID:

```lua
local obs = obslua
local source_uuid = "your-selected-source-uuid"
local source = obs.obs_get_source_by_uuid(source_uuid)
if source ~= nil then
    if not obs.obs_source_removed(source)
        and obs.obs_source_get_id(source) == "obs_mplflow_source" then
        local cd = obs.calldata_create()
        local handler = obs.obs_source_get_proc_handler(source)
        if obs.proc_handler_call(handler, "mplflow_get_snapshot", cd)
            and obs.calldata_bool(cd, "valid")
            and obs.calldata_int(cd, "api_version") == 1 then
            print(obs.calldata_string(cd, "display_name"))
            print(obs.calldata_string(cd, "session_remaining_kind"))
            print(obs.calldata_int(cd, "display_session_remaining_ms"))
        end
        obs.calldata_destroy(cd)
    end
    obs.obs_source_release(source)
end
```

| Field | Calldata type | Meaning |
| --- | --- | --- |
| `api_version` | int | `1` |
| `valid` | bool | False on failed query; ignore all other fields in that case |
| `revision` | string | Decimal immutable runtime publication revision, instance-local |
| `item_id` | string | Decimal selected occurrence ID, empty if none; may be a stopped checkpoint or removed occurrence |
| `token` | string | Decimal decoder attempt token, empty if no attempt |
| `session_state` | string | `idle`, `active`, `stopped`, `completed`, `failed` |
| `player_state` | string | `idle`, `loading`, `playing`, `paused`, `stopped`, `ended`, `failed`, `ended_unverified` |
| `runtime_failed` | bool | Runtime execution failed; remaining snapshot fields are last acknowledged state, not live transport |
| `source_active`, `streaming_established` | bool | Acknowledged environmental facts |
| `waiting_for_stream`, `waiting_for_discovery` | bool | Acknowledged automatic-start conditions |
| `seekable` | bool | Current attempt permits seeking |
| `completed_items`, `unverified_completed_items` | string | Decimal counts; latter is a subset of former |
| `display_name` | string | Current selected occurrence's title or filename/URL fallback |
| `title`, `artist`, `license`, `copyright` | string | Known metadata, empty when absent |
| `metadata_duration_ms` | int | Known metadata duration, not necessarily decoder duration |
| `elapsed_ms`, `duration_ms` | int | Exact observed/estimated media timeline values |
| `track_remaining_kind`, `session_remaining_kind` | string | `unavailable`, `finite`, `unknown`, `unbounded` |
| `track_remaining_ms`, `session_remaining_ms` | int | Estimated remaining wall-clock time, at effective playback speed |
| `display_elapsed_ms` | int | Media timeline display sample |
| `display_track_remaining_ms`, `display_session_remaining_ms` | int | Remaining wall-clock estimates aligned to the same display sample as the Qt manager |

Every unavailable millisecond value is `-1`, not zero. Only a `finite`
remaining kind has a numeric value. A completed session's remaining time can be
zero. Remaining time is conditional on unchanged policy/membership and natural
playback; it is not an authoritative end-of-media indicator. Do not extrapolate
it independently when paused or use it to switch scenes. Display and exact
remaining kinds agree. For very long durations, Lua's floating-point number
representation may lose precision; IDs, tokens, revisions and counters use
strings to preserve all bits. IDs and revisions are not global or persisted
attempt identifiers. A selected item can exist without an active token; clear a
Now Playing display when the token is empty if that is your intended behavior.
Removed selected media retains its identity where applicable, but no longer has
metadata in the playlist. No album field or live network/ICY metadata extraction
is introduced here. The display-name URL fallback can expose configured URLs;
only display it publicly if appropriate.

The query reads one immutable acknowledged publication. The runtime failure flag
is sampled separately and is terminal. It does not wait for a decoder, command
fence, discovery or the GUI. A procedure handler is borrowed from a live source;
keep a strong source reference for the entire call, release after use, and never
cache the handler past that reference or query a destroying source. The procedure
is synchronous on the caller's thread. Copy strings before freeing calldata.

The UUID is the OBS source identity, not a playlist item ID or playback token.
Use `obs_source_get_uuid(source)` to obtain it from a selected source.

## Notifications

Global handler: `obs_get_signal_handler()`.

### `mplflow_snapshot_changed`

Contains every snapshot field above, plus:

| Field | Type | Meaning |
| --- | --- | --- |
| `source` | ptr | Borrowed parent source pointer |
| `playback_changed` | bool | Observed state, gate, seekability, completion counts or runtime failure changed |
| `track_changed` | bool | Selected occurrence or attempt token changed |
| `metadata_changed` | bool | Selected metadata/display name changed, or track changed |
| `timing_changed` | bool | Display timing/kind or duration changed, or track changed |

The first sampled publication sets all four flags. On subsequent ticks only
changed categories are set. Intermediate publications between video ticks can
be coalesced; subsecond position updates alone do not trigger this signal.
Ordinary clock notifications follow the display sample (typically one second),
not a hard rate limit: seeks, metadata or policies can change values sooner.
The included values and flags refer to the same sampled publication, so reading
another snapshot during a callback is neither required nor guaranteed to return
that revision. A late subscriber should query an initial snapshot. Source
removal is handled by ordinary OBS source lifetime signals, not a synthetic
snapshot notification. This is not a lossless history of track transitions.

### `mplflow_session_completed`

The existing terminal event remains independent of the coalesced snapshot signal.
See [OBS backend](OBS_BACKEND.md) for its fields, completion provenance and
historical `current=false` behavior. Use it for completion rather than zero
remaining time or observing `session_state=completed`. Accepted unverified
completions are explicitly counted; rejected ends and manual skips are not events.

Both signals are synchronous on the OBS video thread. Treat calldata as read-only,
copy values during the callback, return promptly, do not release the borrowed
source, wait for another thread, reenter transport or invoke frontend functions
inside the callback. Defer host operations and revalidate the source and token
before acting. Lua uses `calldata_source` for a typed borrowed source pointer;
no ownership is transferred. Example of a minimal listener (use your own queue
or scalar state; no blocking operations):

```lua
local obs = obslua
local latest_revision = nil
local function changed(cd)
    if obs.calldata_bool(cd, "track_changed") then
        latest_revision = obs.calldata_string(cd, "revision")
    end
end
function script_load(settings)
    obs.signal_handler_connect(obs.obs_get_signal_handler(),
                               "mplflow_snapshot_changed", changed)
end
function script_unload()
    obs.signal_handler_disconnect(obs.obs_get_signal_handler(),
                                  "mplflow_snapshot_changed", changed)
end
```

The handler is global: filter by the borrowed source if monitoring one playlist;
never treat revisions or tokens from different sources as comparable. The
example listener merely illustrates registration; the practical overlay below
uses a periodic query and does not rely on notification delivery.

## Transport

Use the existing public OBS source media functions from outside signal callbacks:

| Lua function (first parameter: live source) | Action |
| --- | --- |
| `obs_source_media_play_pause(source, false)` | Start or resume |
| `obs_source_media_play_pause(source, true)` | Pause |
| `obs_source_media_restart(source)` | Restart session |
| `obs_source_media_stop(source)` | Stop |
| `obs_source_media_next(source)`, `obs_source_media_previous(source)` | Navigate traversal |
| `obs_source_media_set_time(source, milliseconds)` | Seek current seekable attempt |

They follow the same asynchronous controller semantics as the native toolbar.
No duplicate transport procedures or raw configuration mutation are exposed.
The native seek snapshots its token at invocation, not at a prior script query;
there is no caller-supplied token guard in this API version. Do not treat a
successful native call as acknowledged execution; query the next publication.

## Example: countdown and Now Playing

1. Add two OBS text sources, e.g. `Now Playing` and `Countdown`, with file reading
   disabled. They can be used in any scene.
2. Open **Tools → Scripts**, add [`examples/mplflow-overlay.lua`](../examples/mplflow-overlay.lua)
   from this repository and select your MPLFlow source and two distinct text
   sources from the dropdowns. Select **None** for either output to disable
   further writes to it.
3. Start playback. The script samples every 250 ms, formats the synchronized
   session clock and updates text only when it changes. It clears the track on
   missing/failed source or empty token, and displays `--:--` or `Unlimited`
   rather than inventing a finite countdown.
4. Use **Refresh source lists** after adding, renaming or deleting sources.
   Choices are filtered by source type, sorted by name and stored as UUIDs.
   Renaming a source does not require selecting it again. A missing selection
   remains unavailable until its UUID returns or you select another source;
   a same-named replacement is not automatically bound. The script skips writes
   to unavailable or removed outputs. Returning to a collection with the same
   UUIDs restores the binding without retaining OBS source references.

If upgrading the v34 example, select the three sources once in the new dropdowns.
The old name-based script settings are not migrated. This does not affect the
MPLFlow source configuration or API version.

### Convenience helpers

The example's `convenience_*` functions are ordinary local Lua functions, not
additional plugin endpoints. `convenience_collect_choices` enumerates sources
once, copies UUID/name pairs and releases the reference-incremented list with
`source_list_release`. `convenience_fill_dropdown` uses the name as the label
and the UUID as the stored string. `convenience_get_source` obtains a fresh
strong reference using `obs_get_source_by_uuid`, rejects removed or wrong-type
sources, and returns it for the caller to release. Enumeration is only needed
when building or refreshing the properties, never on every overlay tick.
The snapshot query, display formatting and native transport remain independent
of the selection UI. See the [OBS scripting reference](https://docs.obsproject.com/scripting)
and [properties API](https://docs.obsproject.com/reference-properties) for these
standard Lua bindings.

The example is intentionally not installed by the minimal Linux package. It is
available from the repository. It does not perform scene switching; built-in
completion automation remains independent.

## Implementation evidence and verification boundary

The OBS 32.2.2 public [source](https://docs.obsproject.com/reference-sources)
and [callback](https://docs.obsproject.com/reference-libobs-callback) APIs are
used without private frontend access. The upstream [source implementation](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/obs-source.c)
initializes the context before source creation and destroys it with the source;
[procedure dispatch](https://github.com/obsproject/obs-studio/blob/32.2.2/libobs/callback/proc.c)
invokes the registered callback synchronously outside the procedure lookup lock.
The [Lua SWIG interface](https://github.com/obsproject/obs-studio/blob/32.2.2/shared/obs-scripting/obslua/obslua.i)
includes the source, procedure and calldata APIs; [Lua callback wrappers](https://github.com/obsproject/obs-studio/blob/32.2.2/shared/obs-scripting/obs-scripting-lua.c)
provide signal connection/disconnection and `calldata_source`.
The production adapter is compiled against the deterministic test-only libobs
double; the example has a standalone Lua contract test. Real OBS and obslua
runtime behavior still requires host QA.
