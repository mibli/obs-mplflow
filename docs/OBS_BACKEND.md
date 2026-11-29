<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# OBS backend

The module `obs-mplflow` registers `obs_mplflow_source` (MPLFlow Media Playlist). The optional native player wraps a private `ffmpeg_source` per token. See [design](DESIGN.md) and [backend history](OBS_BACKEND_HISTORY.md) for detailed ownership analysis and upstream OBS 32.2.2 source references.

Local absolute paths use the existing file-only protocol configuration. Direct HTTP/HTTPS URLs use the remote decoder path. Media speed is 1–200% for local media and 100% for remote. Observed audio or video readiness is required; width-based video readiness is provisional. Opening timeout is tick-based, not a hard I/O timeout. Decoder operations are asynchronous. Native MP3 seeking can terminate playback. No duration-based EOF heuristic is used.

Explicit errors or termination before output evidence fail. An ambiguous end after output is `ended_unverified`; strict policy rejects it, acceptance policy counts it with separate provenance. Acceptance is recommended for the native build but not the default. Audio-tail drainage and precise A/V timing remain unverified.

## Remote input

A remote occurrence is not a new domain type or player port. Its UTF-8 URL is preserved verbatim through the existing JSON configuration. The OBS adapter checks for a lowercase `http://` or `https://` prefix, nonempty authority and no ASCII whitespace/control bytes. This is a conservative input shape check, not a complete URL parser, trust boundary or SSRF protection. FFmpeg resolves the resource and format. The shared Qt editor accepts nonempty URLs without embedded NULs and provides advisory speed validation, not a platform-specific domain constraint.

As for local files, create the private child with an empty locator, connect per-attempt callbacks, acquire its active lease, then update the locator. Remote settings use `is_local_file=false`, `input`, `seekable=false`, autodetected `input_format` and the existing per-load hardware/close options. Keep OBS's network interrupt mechanism by not pretending remote inputs are local. OBS 32.2.2 forces nonlocal media to 100%; reject other rates with an attempt-scoped diagnostic rather than silently misreport timing. Remote seeking is disabled even if a finite duration is reported. The native OBS toolbar may still present its own slider when duration is positive; our source rejects seek commands in that case. Pause/resume is best effort; server-side buffering or disconnection may affect resumed streams. No remote metadata extraction or separate network probe occurs.

Request FFmpeg options `protocol_whitelist=http,https,tcp,tls,httpproxy,crypto rw_timeout=10000000 tls_verify=1`. This restricts the requested nested protocols, requests a 10-second network read/write timeout and TLS peer verification. Actual option support, CA configuration, hostname validation, redirects and interruption depend on the linked FFmpeg and TLS backend; this is not a sandbox or a guarantee of total open/shutdown time. Only trusted resource URLs should be configured. URLs can be visible in saved scene collections, UI and upstream failure logs, even though verbose decoder settings logging is disabled for remote loads. Do not treat them as secret storage.

The existing opening deadline (10 seconds, sampled on video ticks) still requires decoded audio or observed active video dimensions. This bounds observed silent openings while the host ticks, not blocking I/O or libobs destruction. OBS Media Source has an automatic reconnect thread; its delay is set to 60 seconds (not zero, which selects the upstream default). The adapter retires the child on first observed terminal signal/state, including a latched `media_ended` if the child has since returned to PLAYING. It never schedules its own network retry. Reconnection cannot be guaranteed suppressed if host processing stalls; cleanup and cancellation depend on native Media Source destruction. Normal playlist loop/failure recovery can still load a new attempt.

Explicit errors or end before output evidence are failures. After output, a remote disconnect and finite-resource EOF are indistinguishable and use the same `ended_unverified` contract as local files. Strict mode rejects them; acceptance counts them, even for an unknown-duration stream. Therefore a disconnect may also trigger a separately authorized completion action. Manual stop or skip retires the token without counting it. Unknown/nonpositive duration stays unknown; never infer completion from duration or network silence. No independent post-readiness inactivity watchdog is introduced.

API evidence (OBS 32.2.2 reference, not a pinned dependency):

- [Media Source implementation](https://github.com/obsproject/obs-studio/blob/32.2.2/plugins/obs-ffmpeg/obs-ffmpeg-source.c): remote settings, `ffmpeg_source_open`, `ffmpeg_source_update`, `media_stopped`, reconnect thread/tick, transport and destroy callbacks.
- [Media playback implementation](https://github.com/obsproject/obs-studio/blob/32.2.2/shared/media-playback/media-playback/media.c): `mp_media_init` nonlocal speed, `init_avformat` FFmpeg options and interrupt callback, `mp_media_stop`/`mp_kill_thread` cancellation.
- [FFmpeg protocol options](https://ffmpeg.org/ffmpeg-protocols.html): protocol allowlist, `rw_timeout`, HTTP/TLS options and backend-dependent verification.

## Notification

Global libobs signal `mplflow_session_completed`:

| Field | Type |
| --- | --- |
| source | borrowed source pointer |
| final_token, completed_items, unverified_completed_items | decimal strings |
| reason | string (`item_limit` or `traversal_exhausted`) |
| source_active, streaming_established, current | bool |

Delivered synchronously on the video thread. Copy borrowed values before returning; do not block, reenter transport or invoke frontend functions from the callback. Queue work and revalidate on the GUI thread. Historical events have `current=false`; native media-ended is current-only. No durable external delivery guarantee. See [public scripting API](SCRIPTING.md) for the read-only snapshot procedure and
coalesced state signal. Actual obslua runtime delivery remains unverified.

## Scene automation

Frontend only; destination UUID and separate permission for accepted unverified endings. Disabled by default and on Defaults. Rename retains UUID; missing destination clears the rule via 250 ms reconciliation, suspended during collection loading. No originating scene binding. Dispatch requires current completion, unchanged rule, active source at completion and dispatch, current program scene membership and permitted provenance. Already-current target is a no-op; identical simultaneous actions coalesce and conflicts are suppressed. Pending actions cancel on scene changes, rule edits and collection transitions. No atomic playback/frontend transaction is promised.

## Host verification

The user verified all eleven v32 remote-playback smoke checks on their native OBS host: add/edit and persistence, HTTP/HTTPS, unknown-duration radio, advancement to a local item, pause/resume/stop, failed opening, speed warning, disconnect accounting and removal during remote opening. This is live host evidence, not proof of all network/decoder combinations. v33 changes packaging only.
