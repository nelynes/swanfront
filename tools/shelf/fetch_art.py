#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Refresh the Shelf view's source art from a slotPlus checkout.

    tools/shelf/fetch_art.py ../slotPlus

Copies the WonderSwan cart and slot strips from slotPlus/assets into
assets/shelf/, and makes wood.png from Slot's background_default.png.

The wood is rebuilt from the clear middle band of Slot's desk (x 250-530),
mirrored across the width, because the stickers on the original desk (hearts
and Poke Balls) don't belong on a WonderSwan shelf. The grain runs across,
so the mirrored band joins without a visible seam. It is stored at twice the
WonderSwan's screen size so make_art.py has something to filter down from.

This only needs running when the slotPlus art changes; the results are
committed, so a normal build doesn't need slotPlus.
"""

import shutil
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'assets' / 'shelf'

COPY = ['ws_neutral.png', 'ws_decal.png', 'slot_ws_back.png', 'slot_ws_front.png']
BAND = (250, 530)


def clean_wood(src):
    img = Image.open(src).convert('RGB')
    w, h = img.size
    band = img.crop((BAND[0], 0, BAND[1], h))
    bw = band.width
    out = Image.new('RGB', (w, h))
    x = 0
    flip = False
    while x < w:
        piece = band.transpose(Image.FLIP_LEFT_RIGHT) if flip else band
        out.paste(piece, (x, 0))
        x += bw
        flip = not flip
    # Slot's desk is darker towards its edges; the band came from the middle,
    # so put a gentle vignette back.
    px = out.load()
    for yy in range(h):
        for xx in range(w):
            dx = (xx - w / 2) / (w / 2)
            dy = (yy - h / 2) / (h / 2)
            f = 1.0 - 0.22 * min(1.0, dx * dx * 0.8 + dy * dy * 0.6)
            r, g, b = px[xx, yy]
            px[xx, yy] = (int(r * f), int(g * f), int(b * f))
    return out.resize((448, 298), Image.LANCZOS)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    assets = Path(sys.argv[1]) / 'assets'
    OUT.mkdir(parents=True, exist_ok=True)
    for name in COPY:
        shutil.copyfile(assets / name, OUT / name)
    clean_wood(assets / 'background_default.png').save(OUT / 'wood.png', optimize=True)
    print('Updated', OUT)


if __name__ == '__main__':
    main()
