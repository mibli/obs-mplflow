<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Generated media fixtures

These contain only synthetic silence and invented tags; no external media. Regenerate from this directory using FFmpeg:

```sh
ffmpeg -v error -f lavfi -i anullsrc=r=8000:cl=mono -t 0.5 -c:a flac -metadata title='Żar and Echo' -metadata artist='Fixture Artist' -metadata license='CC0' -metadata copyright='Fixture copyright' -y tagged.flac
ffmpeg -v error -f lavfi -i anullsrc=r=8000:cl=mono -t 0.25 -c:a pcm_s16le -y untagged.wav
```

The synthetic fixture files are distributed with this project under GPL-3.0-or-later; embedded tags are test data, not licensing declarations.
