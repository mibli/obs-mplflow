#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 [mibli@github]
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

# Contract: release preparation verifies the requested tag before writing the
# recipes, accepts both a new directory and an existing checkout, and preserves
# unrelated files. These are local fixtures, not GitHub or makepkg integration.
script=$1
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/bin" "$work/source/obs-mplflow-0.0.34" "$work/repo/.git"
touch "$work/source/obs-mplflow-0.0.34/CMakeLists.txt"
tar -C "$work/source" -czf "$work/source.tar.gz" obs-mplflow-0.0.34
export FIXTURE="$work/source.tar.gz"
export PATH="$work/bin:$PATH"
cat > "$work/bin/curl" <<'MOCK'
#!/usr/bin/env bash
set -euo pipefail
while [[ $# -gt 0 ]]; do
  if [[ $1 == --output ]]; then
    cp -- "$FIXTURE" "$2"
    exit
  fi
  shift
done
exit 1
MOCK
cat > "$work/bin/makepkg" <<'MOCK'
#!/usr/bin/env bash
set -euo pipefail
case "$1" in
  --verifysource)
    [[ ${FAIL_VERIFY:-0} == 0 ]]
    sha=$(sha256sum obs-mplflow-0.0.34.tar.gz)
    grep -Fq "sha256sums=('${sha%% *}')" PKGBUILD
    ;;
  --printsrcinfo)
    grep -Fq 'pkgver=0.0.34' PKGBUILD
    printf 'pkgbase = obs-mplflow\n\tpkgver = 0.0.34\n\n pkgname = obs-mplflow\n'
    ;;
  *) exit 1 ;;
esac
MOCK
chmod +x "$work/bin/curl" "$work/bin/makepkg"

# New directory and an already existing Git checkout both succeed.
bash "$script" 0.0.34 "$work/new"
printf 'old recipe\n' > "$work/repo/PKGBUILD"
printf 'old metadata\n' > "$work/repo/.SRCINFO"
printf 'do not touch\n' > "$work/repo/.git/config"
printf 'keep me\n' > "$work/repo/notes"
bash "$script" 0.0.34 "$work/repo"
cmp "$work/new/PKGBUILD" "$work/repo/PKGBUILD"
cmp "$work/new/.SRCINFO" "$work/repo/.SRCINFO"
grep -Fxq 'do not touch' "$work/repo/.git/config"
grep -Fxq 'keep me' "$work/repo/notes"

# Failed verification, wrong archive root and unsafe output paths never
# overwrite the verified recipes or unrelated files.
if FAIL_VERIFY=1 bash "$script" 0.0.34 "$work/repo"; then
  echo 'Verification failure unexpectedly accepted' >&2
  exit 1
fi
if bash "$script" 0.0.35 "$work/repo"; then
  echo 'Incorrect archive root unexpectedly accepted' >&2
  exit 1
fi
cmp "$work/new/PKGBUILD" "$work/repo/PKGBUILD"
cmp "$work/new/.SRCINFO" "$work/repo/.SRCINFO"
rm "$work/repo/.SRCINFO"
ln -s notes "$work/repo/.SRCINFO"
if bash "$script" 0.0.34 "$work/repo"; then
  echo 'Symlinked recipe unexpectedly accepted' >&2
  exit 1
fi
cmp "$work/new/PKGBUILD" "$work/repo/PKGBUILD"
grep -Fxq 'keep me' "$work/repo/notes"
[[ -L "$work/repo/.SRCINFO" ]]
printf 'PASS: existing checkout, verification failure, archive mismatch, unsafe output\n'
