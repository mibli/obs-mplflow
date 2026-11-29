#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

# Generate outside the tagged source tree: an archive cannot contain its own hash.
if [[ $# != 2 || ! $1 =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  echo "Usage: $0 VERSION OUTPUT_DIRECTORY" >&2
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
# Existing AUR checkouts are valid. Do not follow output-file symlinks or
# replace nonregular files. Validate again when publishing generated recipes.
[[ ! -e "$output" || -d "$output" ]] || { echo "Not a directory: $output" >&2; exit 1; }
work=$(mktemp -d)
stage=
cleanup() {
  rm -rf -- "$work"
  if [[ -n "$stage" ]]; then
    rm -rf -- "$stage"
  fi
}
trap cleanup EXIT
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
mkdir -p -- "$output"
for file in PKGBUILD .SRCINFO; do
  path="$output/$file"
  if [[ -L "$path" || ( -e "$path" && ! -f "$path" ) ]]; then
    echo "Refusing to replace nonregular recipe: $path" >&2
    exit 1
  fi
done
# Verification is complete; update only the two recipe files. Leave .git,
# cached archives and all unrelated files alone.
stage=$(mktemp -d "$output/.mplflow-release.XXXXXX")
cp -- "$work/PKGBUILD" "$work/.SRCINFO" "$stage/"
for file in PKGBUILD .SRCINFO; do
  mv -fT -- "$stage/$file" "$output/$file"
done
printf 'Generated %s for tag v%s (SHA-256 %s)\n' "$output" "$version" "$checksum"
