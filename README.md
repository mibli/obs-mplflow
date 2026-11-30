<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# MPLFlow — Media Playlist for OBS

A media playlist source for OBS Studio, designed for music, videos and automated scene transitions.

![MPLFlow Playlist Manager](docs/images/playlist-manager.png)

*The MPLFlow Playlist Manager inside OBS, showing the playlist, playback state and source lifecycle settings.*

## Features

- Local audio and video playlists, including recursive directories and live edits.
- Direct HTTP/HTTPS media URLs and internet radio streams.
- Sequential or shuffled playback, looping and configurable completion limits.
- Track metadata, elapsed time and estimated remaining session time.
- Native OBS media controls, mixer, filters and scene transformations.
- Independent playlist sources with visibility and reactivation policies.
- Optional automatic scene switching when a playback session completes.
- Playlist Manager for editing and monitoring playback without leaving OBS.
- Public scripting API and example Lua countdown / Now Playing overlay.

## Example: two songs before going live

1. Add **MPLFlow Media Playlist** to your Starting Soon scene. Close the informational Properties window.
2. Open **Tools → MPLFlow: Edit playlist → your source name**.
3. Add music files or a directory. Enable shuffle and set the completion limit to two items.
4. Select **Stop and reactivate** (or **Pause and reactivate**) and the desired reactivation behavior. Enable **Require established stream for automatic playback** if playback should wait for streaming to start.
5. Open **Completion action…**, enable scene switching and choose your main scene. With the recommended acceptance-mode build, also enable **Allow accepted unverified completions**.

   ![Completion action dialog](docs/images/completion-action.png)

   *Scene switching is optional and disabled by default. MPLFlow stores the destination scene identity, clears the action when that scene disappears, and keeps the action when the destination is renamed.*
6. Activate the Starting Soon scene and start streaming. The playlist advances after accepted track endings and switches scenes when the session completes.

Manual skips do not count toward the completion limit. The remaining time is an estimate, not the trigger for switching. Switching is disabled by default; a removed destination clears the action, while a renamed destination retains its identity.

## Adding remote media

Choose **Add → URL…** and enter a direct `http://` or `https://` media address. Use 100% playback speed for playlists containing URLs. A live stream may have no known duration and can continue until stopped or skipped. The URL is saved with the playlist; do not include private credentials in URLs you intend to share.

## Scripting

Use the [example overlay](examples/mplflow-overlay.lua) to display current track
and remaining session time in ordinary OBS text sources. The script now uses dropdowns for source selection while storing UUID-backed bindings that survive renames. See the [API guide](docs/SCRIPTING.md)
for setup, snapshot fields, notifications and native transport controls.

![Lua overlay configuration](docs/images/lua-overlay-script.png)

*The example Lua script configuration with UUID-backed source selection for the MPLFlow source and the overlay text sources.*

## Installation

**Linux:** Install the [AUR package](https://aur.archlinux.org/packages/obs-mplflow) or build with CMake using [BUILDING.md](BUILDING.md).

**Windows x64 (OBS 33):** Download the versioned Windows ZIP from [GitHub Releases](https://github.com/mibli/obs-mplflow/releases), close OBS and extract into `%ProgramData%/obs-studio/plugins` (or the portable OBS `plugins` directory). Both ZIP and CMake installation passed host QA; OBS 33.0.3 is the SDK reference. No installer is needed. Remove only the `obs-mplflow` plugin folder to uninstall with OBS closed. Older OBS ABI compatibility, macOS and Flatpak are not qualified.

If upgrading from a pre-MPLFlow prototype (v30 or earlier), remove its old module and recreate its sources in a backed-up scene collection. v31 and later share the MPLFlow identity.

## Known limitations

- Native OBS Media Source cannot reliably distinguish EOF from some decoding failures. Acceptance mode permits ambiguous endings after observed playback; automation requires separate opt-in. Some MP3 seeks may prematurely end playback.
- Playback speed supported by the native backend is 1–200% for local files and 100% for URLs. Unsupported values are highlighted but remain editable.
- Remaining time is approximate; gapless playback and frame-accurate scene transitions are not guaranteed.
- Remote playback does not support seeking or background metadata probes. A disconnect after decoded output is an unverified end and may advance the playlist in acceptance mode. Automatic network reconnection is not a playlist feature. Ordinary website URLs (e.g. YouTube pages) are not supported.

## Roadmap

- Optional localization.

## Development, AI disclosure and licensing

MPLFlow is developed with substantial assistance from ChatGPT (OpenAI), including
code generation and revision, tests, build configuration and documentation.
The maintainer directs the architecture and requirements, reviews changes,
performs real-host validation and approves releases. AI assistance is not a
substitute for human review or responsibility. See [development transparency](docs/DEVELOPMENT_TRANSPARENCY.md)
for the scope of assistance, review practices and reporting concerns.

MPLFlow is an independent third-party plugin, not affiliated with or endorsed
by the OBS Project. Inspired by [Media Playlist Source for OBS Studio](https://github.com/CodeYan01/media-playlist-source)
by CodeYan01; no intentional copying of its implementation is known to the maintainer. See
[design](docs/DESIGN.md), [contracts](docs/CONTRACTS.md) and [OBS backend](docs/OBS_BACKEND.md).

MPLFlow is distributed under GPL-3.0-or-later; see [LICENSE](LICENSE) and
[third-party licensing and source references](docs/THIRD_PARTY.md). Source for
released binaries is available from the matching tag in [GitHub Releases](https://github.com/mibli/obs-mplflow/releases).
Report defects, attribution or licensing concerns via [GitHub Issues](https://github.com/mibli/obs-mplflow/issues).
