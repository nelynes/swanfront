#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Build the Shelf's label pack from slotPlus-art and libretro's No-Intro lists.
#
#     tools/shelf/build_labels.sh [OUT_DIR] [--roms GAMES_DIR]
#
# Writes OUT_DIR/NILESWAN/SHELF/LABELS.BIN (default OUT_DIR: dist-labels),
# ready to copy onto the storage card. Needs git, curl, Python 3 and Pillow.
# Only the WonderSwan labels are fetched, not the whole art set.
#
# With --roms, your own games are matched by checksum too, so labels also
# find games that don't keep their No-Intro names.

set -e

HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-dist-labels}
[ $# -gt 0 ] && shift
ART_REPO=${ART_REPO:-https://github.com/nelynes/slotPlus-art}
DAT_URL=https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

echo "  LABELS  fetching WonderSwan labels from $ART_REPO"
git clone -q --depth 1 --filter=blob:none --sparse "$ART_REPO" "$WORK/art"
git -C "$WORK/art" sparse-checkout set WS/support-texture
ART_SHA=$(git -C "$WORK/art" rev-parse --short HEAD)

echo "  LABELS  fetching No-Intro lists"
curl -sSfL -o "$WORK/ws.dat" "$DAT_URL/Bandai%20-%20WonderSwan.dat"
curl -sSfL -o "$WORK/wsc.dat" "$DAT_URL/Bandai%20-%20WonderSwan%20Color.dat"

mkdir -p "$OUT/NILESWAN/SHELF"
python3 "$HERE/make_pack.py" --art-set "$WORK/art/WS" --dat "$WORK/ws.dat" --dat "$WORK/wsc.dat" \
    "$@" -o "$OUT/NILESWAN/SHELF/LABELS.BIN"

cat > "$OUT/NILESWAN/SHELF/LABELS.TXT" <<EOF
SwanFront label pack
====================

LABELS.BIN gives the Shelf's carts their real labels. Keep it here, in
NILESWAN/SHELF/ on the storage card.

The label art comes from slotPlus-art ($ART_REPO, commit $ART_SHA)
and belongs to each game's publisher. It is not covered by SwanFront's
licence (GPL-3.0-or-later), which is for the program.

Carts find their labels by their No-Intro file names, e.g.
"Final Fantasy IV (Japan).wsc". To match games with other names, build
your own pack with make_pack.py --roms (see README.txt in this folder).
EOF
echo "  LABELS  $OUT/NILESWAN/SHELF/LABELS.BIN"
