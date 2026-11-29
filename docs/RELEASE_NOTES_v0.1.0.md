<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# MPLFlow v0.1.0 release notes (draft)

MPLFlow is a media playlist source for OBS Studio on Linux. It provides
playlists for local files and direct media URLs, a dedicated Playlist Manager,
source-aware lifecycle policies, optional scene switching on accepted session
completion, and a public scripting API with an example Lua overlay.

## Highlights

- Local audio and video playlists with recursive directories and live edits.
- Direct HTTP/HTTPS media URLs and internet radio streams.
- Sequential or shuffled playback, looping and accepted completion limits.
- Visibility and reactivation policies for scene-driven workflows.
- Optional scene switching on session completion.
- Public scripting API v1 and example Now Playing / countdown overlay.
- Independent playlist sources sharing native OBS mixer, filters and scene
  transformations.

## Recommended setup scenario

For a “Starting Soon” workflow:

1. Add **MPLFlow Media Playlist** to the Starting Soon scene.
2. Open **Tools → MPLFlow: Edit playlist → your source**.
3. Add music, enable shuffle and set the completion limit to two items.
4. Require an established stream if playback should wait for streaming to begin.
5. Configure **Completion action…** to switch to the main scene.
6. Start streaming.

MPLFlow advances after accepted track endings and switches scenes when the
playback session completes.

## Included scripting example

`examples/mplflow-overlay.lua` demonstrates a common MPLFlow use case:
showing the current track and estimated remaining session time in ordinary OBS
text sources. The script uses dropdowns for selecting the MPLFlow source and
text outputs while storing UUID-backed selections that survive source renames.

## Known limitations

- Native OBS Media Source cannot reliably distinguish EOF from some decoding
  failures. Acceptance mode permits ambiguous endings after observed playback.
  Automation based on those endings requires separate opt-in.
- MP3 seeking may terminate playback early. Remote seeking is disabled.
- Remaining time is an estimate and is not used as the automation trigger.
- Remote playback supports direct media URLs rather than general web pages.

## Support boundary

The first public release targets native Linux OBS. Arch/Manjaro workflows are
host-tested. Windows validation and localization are planned future work.
