<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# OBS backend

The module `obs-mplflow` registers `obs_mplflow_source` (MPLFlow Media Playlist). The optional native player wraps a private `ffmpeg_source` per token. See [design](DESIGN.md) and [backend history](OBS_BACKEND_HISTORY.md) for detailed ownership analysis and upstream OBS 32.2.2 source references.

Local input only; remote input is rejected. Media speed is 1–200%. Observed audio or video readiness is required; width-based video readiness is provisional. Opening timeout is tick-based, not a hard I/O timeout. Decoder operations are asynchronous. Native MP3 seeking can terminate playback. No duration-based EOF heuristic is used.

Explicit errors or termination before output evidence fail. An ambiguous end after output is `ended_unverified`; strict policy rejects it, acceptance policy counts it with separate provenance. Acceptance is recommended for the native build but not the default. Audio-tail drainage and precise A/V timing remain unverified.

## Notification

Global libobs signal `mplflow_session_completed`:

| Field | Type |
| --- | --- |
| source | borrowed source pointer |
| final_token, completed_items, unverified_completed_items | decimal strings |
| reason | string (`item_limit` or `traversal_exhausted`) |
| source_active, streaming_established, current | bool |

Delivered synchronously on the video thread. Copy borrowed values before returning; do not block, reenter transport or invoke frontend functions from the callback. Queue work and revalidate on the GUI thread. Historical events have `current=false`; native media-ended is current-only. No durable external delivery guarantee. Lua compatibility is not yet verified.

## Scene automation

Frontend only; destination UUID and separate permission for accepted unverified endings. Disabled by default and on Defaults. Rename retains UUID; missing destination clears the rule via 250 ms reconciliation, suspended during collection loading. No originating scene binding. Dispatch requires current completion, unchanged rule, active source at completion and dispatch, current program scene membership and permitted provenance. Already-current target is a no-op; identical simultaneous actions coalesce and conflicts are suppressed. Pending actions cancel on scene changes, rule edits and collection transitions. No atomic playback/frontend transaction is promised.
