#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Convert the Shelf view's art into WonderSwan Color tiles.

    tools/shelf/make_art.py --out build/menu/shelf [--preview shelf.png]

Reads assets/shelf/ and writes shelf_art.c and shelf_art.h: 4bpp planar
tiles, tile maps and RGB444 palettes, ready to copy into VRAM.

Screen layout (224x144, 28x18 tiles):
  - rows 0-15:  the desk (wood.png), BG palette 0
  - rows 16-17: the WonderSwan's cart slot (slot_ws_back + slot_ws_front),
                BG palette 1
  - a cart is a 15x9 tile stamp: ws_neutral.png scaled to 113x64, placed so
    its label well lands on whole tiles (columns 1-13, rows 2-6: 104x40 px).
    The 65 label tiles are filled in at run time, from a label pack or with
    the game's name.

Only Pillow is needed.
"""

import argparse
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'assets' / 'shelf'

SCREEN_W, SCREEN_H = 224, 144
DESK_ROWS = 16
STRIP_ROWS = 2

STAMP_W, STAMP_H = 15, 9           # tiles
CART_SIZE = (113, 64)              # px; ws_neutral is 352x211
CART_AT = (3, 7)                   # px, inside the stamp
LABEL_COL, LABEL_ROW = 1, 2        # tiles, inside the stamp
LABEL_W, LABEL_H = 13, 5           # tiles (104x40 px)

CELL_EMPTY = 0xFFFF
CELL_LABEL = 0xFFFE
FLIP_H, FLIP_V = 0x4000, 0x8000
DECAL = 0x2000                     # cart cell uses the decal palette
DECAL_ROW = 7                      # stamp rows from here on show the board


# ---------------------------------------------------------------- helpers

def to12(c):
    """RGB888 -> nearest RGB444, still as RGB888 (for previews)."""
    return tuple(min(255, round(v / 17)) * 17 for v in c[:3])


def rgb444(c):
    r, g, b = (round(v / 17) for v in c[:3])
    return (r << 8) | (g << 4) | b


def quantize(img, colours, dither):
    """RGB image -> (index image with indices 1..colours, palette list).

    Index 0 is left free: it is transparent on the WonderSwan Color."""
    img = img.convert('RGB').point(lambda v: round(v / 17) * 17)
    q = img.quantize(colors=colours, method=Image.Quantize.MEDIANCUT,
                     dither=Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE)
    flat = q.getpalette()[:colours * 3]
    pal = [tuple(flat[i:i + 3]) for i in range(0, len(flat), 3)]
    while len(pal) < colours:
        pal.append((0, 0, 0))
    idx = [[q.getpixel((x, y)) + 1 for x in range(q.width)] for y in range(q.height)]
    return idx, [to12(c) for c in pal]


def tile_planar(pix):
    """8x8 list of 4-bit indices -> 32 bytes, WSC planar (4 planes per row, bit 7 leftmost)."""
    out = bytearray()
    for row in pix:
        for plane in range(4):
            b = 0
            for x, v in enumerate(row):
                if (v >> plane) & 1:
                    b |= 0x80 >> x
            out.append(b)
    return bytes(out)


def cut(idx, tx, ty):
    return [idx[ty * 8 + y][tx * 8:tx * 8 + 8] for y in range(8)]


def variants(pix):
    """The tile, and its flips, with the map flags that undo them."""
    h = [row[::-1] for row in pix]
    v = pix[::-1]
    hv = [row[::-1] for row in v]
    return [(pix, 0), (h, FLIP_H), (v, FLIP_V), (hv, FLIP_H | FLIP_V)]


class TileSet:
    def __init__(self):
        self.tiles = []
        self.lookup = {}

    def add(self, pix):
        for p, flags in variants(pix):
            key = tile_planar(p)
            if key in self.lookup:
                return self.lookup[key] | flags
        data = tile_planar(pix)
        i = len(self.tiles)
        self.tiles.append(data)
        self.lookup[data] = i
        return i


# ---------------------------------------------------------------- art

def desk():
    wood = Image.open(SRC / 'wood.png').convert('RGB')
    wood = wood.resize((SCREEN_W, round(wood.height * SCREEN_W / wood.width)), Image.LANCZOS)
    top = (wood.height - DESK_ROWS * 8) // 2
    wood = wood.crop((0, top, SCREEN_W, top + DESK_ROWS * 8))
    # Slot's desk is drawn for a backlit screen; the WonderSwan Color's and
    # SwanCrystal's LCDs show it almost black. Lift it (gamma, then gain).
    return wood.point(lambda v: min(255, round(255 * (v / 255) ** DESK_GAMMA * DESK_GAIN)))


def strip():
    back = Image.open(SRC / 'slot_ws_back.png').convert('RGBA')
    front = Image.open(SRC / 'slot_ws_front.png').convert('RGBA')
    both = Image.alpha_composite(back, front).convert('RGB')
    return both.resize((SCREEN_W, STRIP_ROWS * 8), Image.LANCZOS)


def cart():
    src = Image.open(SRC / 'ws_neutral.png').convert('RGBA').resize(CART_SIZE, Image.LANCZOS)
    stamp = Image.new('RGBA', (STAMP_W * 8, STAMP_H * 8), (0, 0, 0, 0))
    stamp.paste(src, CART_AT, src)
    return stamp


def decal():
    """The bare board and gold contacts below the cart's shoulder."""
    src = Image.open(SRC / 'ws_decal.png').convert('RGBA').resize(CART_SIZE, Image.LANCZOS)
    stamp = Image.new('RGBA', (STAMP_W * 8, STAMP_H * 8), (0, 0, 0, 0))
    stamp.paste(src, CART_AT)
    return stamp


def decal_rows(levels, board):
    """Rows from DECAL_ROW down: shell in 7 greys (1..7), board in 8 colours (8..15)."""
    y0 = DECAL_ROW * 8
    w, h = board.size
    pts = [(x, y) for y in range(y0, h) for x in range(w) if board.getpixel((x, y))[3] >= 128]
    strip = Image.new('RGB', (len(pts), 1))
    for i, p in enumerate(pts):
        strip.putpixel((i, 0), board.getpixel(p)[:3])
    q, pal = quantize(strip, 8, False)
    out = [row[:] for row in levels]
    for y in range(y0, h):
        for x in range(w):
            if levels[y][x]:
                out[y][x] = 1 + (levels[y][x] - 1) * 6 // 14
    for i, (x, y) in enumerate(pts):
        out[y][x] = 7 + q[0][i]
    return out, pal


def cart_levels(stamp):
    """Neutral cart -> 15 grey levels (1..15, dark to light); 0 where clear."""
    w, h = stamp.size
    lum = []
    for y in range(h):
        row = []
        for x in range(w):
            r, g, b, a = stamp.getpixel((x, y))
            row.append(None if a < 128 else (r * 299 + g * 587 + b * 114) // 1000)
        lum.append(row)
    vals = sorted(v for row in lum for v in row if v is not None)
    lo, hi = vals[len(vals) // 200], vals[-1 - len(vals) // 200]
    levels = [[0 if v is None else 1 + max(0, min(14, round((v - lo) * 14 / max(1, hi - lo))))
               for v in row] for row in lum]
    return levels, lo, hi


def tint(dark, light, dim=1.0, levels=15):
    """Palette for a cart shell: grey levels 1..levels, from its shadow colour to its highlight."""
    pal = [(0, 0, 0)]
    for i in range(1, levels + 1):
        t = (i - 1) / (levels - 1)
        c = tuple(min(255, (d + (l - d) * t) * dim) for d, l in zip(dark, light))
        pal.append(to12(c))
    return pal


def decal_pal(dark, light, board, dim=1.0):
    pal = tint(dark, light, dim, 7)
    return pal + [to12(tuple(min(255, v * BOARD_GAIN * dim) for v in c)) for c in board]


# The WonderSwan's black shell for .ws games, and a smoky clear shell for
# .wsc games (slotPlus draws the board through it; here it is just tinted).
# (shadow, highlight) for each. These are bright for what they are, because
# the consoles' LCDs are dark.
SHELLS = [
    ((34, 34, 40), (165, 165, 175)),       # ws: black plastic
    ((70, 80, 104), (210, 216, 232)),      # wsc: smoky clear
]
DIM = 0.62
DESK_GAMMA = 0.85
DESK_GAIN = 1.9
BOARD_GAIN = 1.25


# ---------------------------------------------------------------- output

def c_array(ctype, name, data, per_line=16, fmt='0x{:02X}'):
    lines = [f'const {ctype} __far {name}[{len(data)}] __attribute__((aligned(2))) = {{']
    for i in range(0, len(data), per_line):
        lines.append('    ' + ', '.join(fmt.format(v) for v in data[i:i + per_line]) + ',')
    lines.append('};')
    return '\n'.join(lines)


def build():
    # Desk and strip share one tile set, with a palette each.
    bg = TileSet()
    bg_map = []
    desk_idx, desk_pal = quantize(desk(), 15, True)
    strip_idx, strip_pal = quantize(strip(), 15, True)
    for ty in range(DESK_ROWS + STRIP_ROWS):
        for tx in range(SCREEN_W // 8):
            if ty < DESK_ROWS:
                t, pal = bg.add(cut(desk_idx, tx, ty)), 0
            else:
                t, pal = bg.add(cut(strip_idx, tx, ty - DESK_ROWS)), 1
            bg_map.append(t | (pal << 9))

    # Cart frame.
    stamp = cart()
    levels, lo, hi = cart_levels(stamp)
    mixed, board = decal_rows(levels, decal())
    frame = TileSet()
    blank = [[0] * 8 for _ in range(8)]
    cart_map = []
    for ty in range(STAMP_H):
        for tx in range(STAMP_W):
            if LABEL_COL <= tx < LABEL_COL + LABEL_W and LABEL_ROW <= ty < LABEL_ROW + LABEL_H:
                cart_map.append(CELL_LABEL)
                continue
            if ty >= DECAL_ROW:
                pix = cut(mixed, tx, ty)
                cart_map.append(CELL_EMPTY if pix == blank else frame.add(pix) | DECAL)
            else:
                pix = cut(levels, tx, ty)
                cart_map.append(CELL_EMPTY if pix == blank else frame.add(pix))

    cart_pals = ([tint(d, l) for d, l in SHELLS] + [tint(d, l, DIM) for d, l in SHELLS]
                 + [decal_pal(d, l, board) for d, l in SHELLS]
                 + [decal_pal(d, l, board, DIM) for d, l in SHELLS])
    return dict(bg=bg, bg_map=bg_map, bg_pals=[[(0, 0, 0)] + desk_pal, [(0, 0, 0)] + strip_pal],
                frame=frame, cart_map=cart_map, cart_pals=cart_pals,
                levels=levels, desk_idx=desk_idx, strip_idx=strip_idx)


def write_c(art, out):
    out.mkdir(parents=True, exist_ok=True)
    bg_tiles = b''.join(art['bg'].tiles)
    fr_tiles = b''.join(art['frame'].tiles)
    bg_pal = [rgb444(c) for p in art['bg_pals'] for c in p]
    cart_pal = [rgb444(c) for p in art['cart_pals'] for c in p]
    assert len(art['bg'].tiles) <= 512, 'desk + strip need more than one tile bank'

    h = f"""// Generated by tools/shelf/make_art.py. Do not edit.
#ifndef SHELF_ART_H_
#define SHELF_ART_H_

#include <stdint.h>
#include <wonderful.h>

#define SHELF_DESK_ROWS {DESK_ROWS}
#define SHELF_STRIP_ROWS {STRIP_ROWS}

#define SHELF_BG_TILE_COUNT {len(art['bg'].tiles)}
#define SHELF_FRAME_TILE_COUNT {len(art['frame'].tiles)}

#define SHELF_STAMP_W {STAMP_W}
#define SHELF_STAMP_H {STAMP_H}
#define SHELF_LABEL_COL {LABEL_COL}
#define SHELF_LABEL_ROW {LABEL_ROW}
#define SHELF_LABEL_W {LABEL_W}
#define SHELF_LABEL_H {LABEL_H}
#define SHELF_LABEL_TILES ({LABEL_W} * {LABEL_H})

#define SHELF_CELL_EMPTY 0x{CELL_EMPTY:04X}
#define SHELF_CELL_LABEL 0x{CELL_LABEL:04X}

// Cart palettes: shelf_cart_palettes + SHELF_CART_PAL_x * 16
#define SHELF_CART_PAL_WS 0
#define SHELF_CART_PAL_WSC 1
#define SHELF_CART_PAL_WS_DIM 2
#define SHELF_CART_PAL_WSC_DIM 3
// ...and the same four for cells flagged SHELF_CELL_DECAL (the board).
#define SHELF_CART_PAL_DECAL 4
#define SHELF_CELL_DECAL 0x{DECAL:04X}
#define SHELF_CELL_FLIP 0xC000

// Desk and strip: one tile per screen cell (28x18), as screen map entries
// (tile index within the background tiles, palette 0 or 1, flips).
extern const uint8_t __far shelf_bg_tiles[{len(bg_tiles)}];
extern const uint16_t __far shelf_bg_map[{len(art['bg_map'])}];
extern const uint16_t __far shelf_bg_palettes[{len(bg_pal)}];

// Cart frame: SHELF_STAMP_W x SHELF_STAMP_H cells, row by row. Each is
// SHELF_CELL_EMPTY, SHELF_CELL_LABEL, or a frame tile index with flip bits
// and SHELF_CELL_DECAL.
extern const uint8_t __far shelf_frame_tiles[{len(fr_tiles)}];
extern const uint16_t __far shelf_cart_map[{len(art['cart_map'])}];
extern const uint16_t __far shelf_cart_palettes[{len(cart_pal)}];

#endif /* SHELF_ART_H_ */
"""
    c = '\n\n'.join([
        '// Generated by tools/shelf/make_art.py from assets/shelf/. Do not edit.\n'
        '// Art: Slot by Brandon Kowalski (art by Markus), and slotPlus by Nelynes; GPL-3.0.\n'
        '#include "shelf_art.h"',
        c_array('uint8_t', 'shelf_bg_tiles', bg_tiles),
        c_array('uint16_t', 'shelf_bg_map', art['bg_map'], 14, '0x{:04X}'),
        c_array('uint16_t', 'shelf_bg_palettes', bg_pal, 16, '0x{:03X}'),
        c_array('uint8_t', 'shelf_frame_tiles', fr_tiles),
        c_array('uint16_t', 'shelf_cart_map', art['cart_map'], 15, '0x{:04X}'),
        c_array('uint16_t', 'shelf_cart_palettes', cart_pal, 16, '0x{:03X}'),
    ]) + '\n'
    (out / 'shelf_art.h').write_text(h)
    (out / 'shelf_art.c').write_text(c)


# ---------------------------------------------------------------- preview

def decode(tiles, i, flags):
    data = tiles[i]
    pix = []
    for y in range(8):
        row = []
        for x in range(8):
            v = 0
            for p in range(4):
                if data[y * 4 + p] & (0x80 >> x):
                    v |= 1 << p
            row.append(v)
        pix.append(row)
    if flags & FLIP_H:
        pix = [r[::-1] for r in pix]
    if flags & FLIP_V:
        pix = pix[::-1]
    return pix


def preview(art, path, names=('Klonoa', 'Gunpey', 'Judgement Silversword')):
    """Draw the shelf as the WonderSwan would: three carts, plain labels."""
    img = Image.new('RGB', (SCREEN_W, SCREEN_H))
    px = img.load()
    for cy in range(18):
        for cx in range(28):
            e = art['bg_map'][cy * 28 + cx]
            pal = art['bg_pals'][(e >> 9) & 15]
            pix = decode(art['bg'].tiles, e & 0x1FF, e & 0xC000)
            for y in range(8):
                for x in range(8):
                    px[cx * 8 + x, cy * 8 + y] = pal[pix[y][x]]
    label = Image.new('RGB', (LABEL_W * 8, LABEL_H * 8), (238, 238, 221))
    from PIL import ImageDraw
    for n, sx in enumerate((52 - 128, 52, 52 + 128)):
        shell = (0 if n == 1 else 2) if n != 2 else 3
        for ty in range(STAMP_H):
            for tx in range(STAMP_W):
                e = art['cart_map'][ty * STAMP_W + tx]
                if e == CELL_EMPTY:
                    continue
                if e == CELL_LABEL:
                    continue
                pal = art['cart_pals'][shell + (4 if e & DECAL else 0)]
                pix = decode(art['frame'].tiles, e & 0x1FF, e & 0xC000)
                for y in range(8):
                    for x in range(8):
                        X, Y = sx + tx * 8 + x, 24 + ty * 8 + y
                        if pix[y][x] and 0 <= X < SCREEN_W:
                            px[X, Y] = pal[pix[y][x]]
        lab = label.copy()
        d = ImageDraw.Draw(lab)
        d.text((52, 20), names[n], fill=(40, 40, 52), anchor='mm')
        if n != 1:
            lab = lab.point(lambda v: int(v * DIM))
        img.paste(lab, (sx + LABEL_COL * 8, 24 + LABEL_ROW * 8))
    d = ImageDraw.Draw(img)
    d.text((SCREEN_W // 2 + 1, 113), names[1], fill=(20, 12, 8), anchor='mm')
    d.text((SCREEN_W // 2, 112), names[1], fill=(240, 236, 228), anchor='mm')
    d.text((8, 132), '2/3', fill=(60, 60, 64))
    img = img.point(lambda v: round(v / 17) * 17)
    img.resize((SCREEN_W * 3, SCREEN_H * 3), Image.NEAREST).save(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--preview', type=Path)
    args = ap.parse_args()
    art = build()
    write_c(art, args.out)
    if args.preview:
        preview(art, args.preview)
    print(f"  SHELF   {len(art['bg'].tiles)} desk/strip tiles, {len(art['frame'].tiles)} cart tiles")


if __name__ == '__main__':
    main()
