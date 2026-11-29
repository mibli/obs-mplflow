<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# MPLFlow — Media Playlist for OBS

A media playlist source for OBS Studio, designed for music, videos and automated scene transitions.

## Features

- Local audio and video playlists, including recursive directories and live edits.
- Sequential or shuffled playback, looping and configurable completion limits.
- Track metadata, elapsed time and estimated remaining session time.
- Native OBS media controls, mixer, filters and scene transformations.
- Independent playlist sources with visibility and reactivation policies.
- Optional automatic scene switching when a playback session completes.
- Playlist Manager for editing and monitoring playback without leaving OBS.

## Example: two songs before going live

1. Add **MPLFlow Media Playlist** to your Starting Soon scene. Close the informational Properties window.
2. Open **Tools → MPLFlow: Edit playlist → your source name**.
3. Add music files or a directory. Enable shuffle and set the completion limit to two items.
4. Select **Stop and reactivate** (or **Pause and reactivate**) and the desired reactivation behavior. Enable **Require established stream for automatic playback** if playback should wait for streaming to start.
5. Open **Completion action…**, enable scene switching and choose your main scene. With the recommended acceptance-mode build, also enable **Allow accepted unverified completions**.
6. Activate the Starting Soon scene and start streaming. The playlist advances after accepted track endings and switches scenes when the session completes.

Manual skips do not count toward the completion limit. The remaining time is an estimate, not the trigger for switching. Switching is disabled by default; a removed destination clears the action, while a renamed destination retains its identity.

## Installation

Build and install manually using [BUILDING.md](BUILDING.md). Linux is the tested host platform; packaged releases and Windows validation are planned. This development revision changes the OBS source identity: remove the previous prototype module and recreate its sources in a backed-up scene collection.

## Known limitations

- Native OBS Media Source cannot reliably distinguish EOF from some decoding failures. Acceptance mode permits ambiguous endings after observed playback; automation requires separate opt-in. Some MP3 seeks may prematurely end playback.
- Playback speed supported by the native backend is 1–200%. Out-of-range values are highlighted but remain editable.
- Remaining time is approximate; gapless playback and frame-accurate scene transitions are not guaranteed.
- URL playback is not currently supported by the OBS adapter.

## Roadmap

- Restore URL entry and remote media playback.
- CMake installation targets and AUR packaging.
- Lua-compatible playback, metadata and timing notifications and procedures.
- Optional localization and Windows verification.

## Development and credits

See [design](docs/DESIGN.md), [contracts](docs/CONTRACTS.md) and [OBS backend](docs/OBS_BACKEND.md). Inspired by Media Playlist Source for OBS Studio by CodeYan01; MPLFlow is an independent implementation written from scratch. Licensed under GPL-3.0-or-later; see [LICENSE](LICENSE).
