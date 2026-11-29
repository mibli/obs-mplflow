#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

# Generate outside the tagged source tree: an archive cannot contain its own hash.
if [[ $# != 2 || ! $1 =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  echo "Usage: $0 VERSION NEW_OUTPUT_DIRECTORY" >&2
  exit 2
fi
version=$1
output=$2
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
url="https://github.com/mibli/obs-mplflow/archive/refs/tags/v${version}.tar.gz"
archive="obs-mplflow-${version}.tar.gz"
for tool in curl sha256sum makepkg tar; do
  command -v "$tool" >/dev/null || { echo "Missing tool: $tool" >&2; exit 1; }
done
# Require a fresh output directory to avoid stale recipes or cached archives.
[[ ! -e "$output" ]] || { echo "Output already exists: $output" >&2; exit 1; }
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
curl --fail --location --retry 2 --output "$work/$archive" "$url"
tar -tzf "$work/$archive" > "$work/manifest"
grep -Fxq "obs-mplflow-${version}/CMakeLists.txt" "$work/manifest"
checksum=$(sha256sum "$work/$archive")
checksum=${checksum%% *}
sed -e "s/@VERSION@/$version/g" -e "s/@SHA256@/$checksum/g" \
  "$here/PKGBUILD.in" > "$work/PKGBUILD"
(
  cd "$work"
  makepkg --verifysource
  makepkg --printsrcinfo > .SRCINFO
)
mkdir -- "$output"
cp -- "$work/PKGBUILD" "$work/.SRCINFO" "$output/"
printf 'Generated %s for tag v%s (SHA-256 %s)\n' "$output" "$version" "$checksum"
