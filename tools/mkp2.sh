#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# SPDX-FileCopyrightText: (c) 2026 Evgeny Ugreninov
# Build p2.iso for the Prehistorik 2 Pocket core from a folder with the
# game's own files.
#
#   tools/mkp2.sh <prehistorik2-folder> [p2.iso]
#
# Uses xorriso or mkisofs when on PATH, else hdiutil (macOS). ISO9660 level 1:
# the game files are 8.3 already; the kernel's iso9660 driver reads the
# primary descriptor.
set -euo pipefail
SRC="${1:?usage: mkp2.sh <prehistorik2-folder> [p2.iso]}"
OUT="${2:-p2.iso}"

# What makes a folder a Prehistorik 2 folder: the files the game cannot start
# without. Matched without regard to case, since some sources unpack the
# names in lower case.
have() { [ -n "$(find "$SRC" -maxdepth 1 -iname "$1" -print -quit 2>/dev/null)" ]; }
for f in SPRITES.SQZ MOTIF.SQZ ALLFONTS.SQZ MAP.SQZ LEVEL1.SQZ; do
    have "$f" || { echo "mkp2: $SRC does not look like a Prehistorik 2 folder ($f missing)" >&2; exit 1; }
done

OUT_ABS="$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")"

# Everything the game reads is a .SQZ or a .TRK. Only those go into the
# image, under upper-case names; the DOS executable and the rest stay behind.
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
find "$SRC" -maxdepth 1 -type f \( -iname '*.sqz' -o -iname '*.trk' \) -print0 |
while IFS= read -r -d '' f; do
    cp "$f" "$STAGE/$(basename "$f" | tr '[:lower:]' '[:upper:]')"
done

if command -v xorriso >/dev/null 2>&1; then
    xorriso -as mkisofs -quiet -iso-level 1 -V P2 -o "$OUT_ABS" "$STAGE"
elif command -v mkisofs >/dev/null 2>&1; then
    mkisofs -quiet -iso-level 1 -V P2 -o "$OUT_ABS" "$STAGE"
elif command -v hdiutil >/dev/null 2>&1; then
    [ -e "$OUT_ABS" ] && { echo "mkp2: $OUT exists already, move it away first" >&2; exit 1; }
    hdiutil makehybrid -quiet -iso -joliet -default-volume-name P2 -o "$OUT_ABS" "$STAGE"
else
    echo "mkp2: need xorriso, mkisofs or hdiutil; or open tools/p2-iso.html in a browser" >&2
    exit 1
fi
echo "mkp2: wrote $OUT ($(du -h "$OUT_ABS" | cut -f1))"
