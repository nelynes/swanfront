#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a label pack for the Shelf view.

    tools/shelf/make_pack.py --labels Labels/WS --roms /media/sd/Games -o LABELS.BIN

Copy the result to NILESWAN/SHELF/LABELS.BIN on the storage card.

Labels are PNG or JPEG pictures named after the game, like slotPlus's
Labels/WS folder: "Klonoa - Moonlight Museum (Japan).png" labels
"Klonoa - Moonlight Museum (Japan).wsc". Any size works; each is scaled to
cover the cart's 104x40 label and cropped, then cut down to 15 colours.

Each label is found on the cart in one of two ways:
  - by the game's ROM footer (the last 16 bytes of the file), so a label
    keeps working when the file is renamed. This needs --roms, pointing at
    the games (searched recursively).
  - by the file's name, so labels also work for games that aren't on hand
    when the pack is built.

Pack format ("SWFL", version 1, little-endian):
  header (16 bytes): "SWFL", u16 version, u16 key count, u8 label width in
      tiles (13), u8 label height in tiles (5), u16 label count,
      u32 offset of the first label
  keys: key count x (u32 key, u32 label number), sorted by key
  labels: label count x (16 x u16 RGB444 palette, colour 0 unused,
      then 65 tiles of 32 bytes, 4bpp planar, column by column)
Keys: crc32(footer) with the top bit clear, or crc32(name) with the top bit
set. The name is the file name without its extension, with A-Z lowered to
a-z (and nothing else changed), as UTF-8.
"""

import argparse
import struct
import sys
import zlib
from pathlib import Path

from PIL import Image

LABEL_W, LABEL_H = 13, 5
PX_W, PX_H = LABEL_W * 8, LABEL_H * 8
ROM_EXTS = {'.ws', '.wsc', '.pc2'}
PIC_EXTS = {'.png', '.jpg', '.jpeg', '.bmp', '.webp'}


def name_key(stem):
    low = ''.join(chr(ord(c) + 32) if 'A' <= c <= 'Z' else c for c in stem)
    return zlib.crc32(low.encode('utf-8')) | 0x80000000


def footer_key(path):
    with open(path, 'rb') as f:
        f.seek(-16, 2)
        footer = f.read(16)
    if len(footer) != 16 or footer[0] != 0xEA:
        return None
    return zlib.crc32(footer) & 0x7FFFFFFF


def cover(img):
    img = img.convert('RGB')
    scale = max(PX_W / img.width, PX_H / img.height)
    w, h = max(PX_W, round(img.width * scale)), max(PX_H, round(img.height * scale))
    img = img.resize((w, h), Image.LANCZOS)
    x, y = (w - PX_W) // 2, (h - PX_H) // 2
    return img.crop((x, y, x + PX_W, y + PX_H))


def encode(img):
    img = cover(img).point(lambda v: round(v / 17) * 17)
    q = img.quantize(colors=15, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    flat = q.getpalette()[:45]
    flat += [0] * (45 - len(flat))
    pal = [0]
    for i in range(15):
        r, g, b = (round(v / 17) for v in flat[i * 3:i * 3 + 3])
        pal.append((r << 8) | (g << 4) | b)
    out = bytearray(struct.pack('<16H', *pal))
    for tx in range(LABEL_W):            # column by column, as the menu's bitmaps are
        for ty in range(LABEL_H):
            for y in range(8):
                row = [q.getpixel((tx * 8 + x, ty * 8 + y)) + 1 for x in range(8)]
                for plane in range(4):
                    b = 0
                    for x, v in enumerate(row):
                        if (v >> plane) & 1:
                            b |= 0x80 >> x
                    out.append(b)
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description='Build a Shelf label pack (LABELS.BIN).')
    ap.add_argument('--labels', type=Path, required=True, help='folder of label pictures')
    ap.add_argument('--roms', type=Path, help='folder of games, to match labels by ROM footer too')
    ap.add_argument('-o', '--out', type=Path, default=Path('LABELS.BIN'))
    args = ap.parse_args()

    pics = {}
    for p in sorted(args.labels.iterdir()):
        if p.suffix.lower() in PIC_EXTS:
            pics.setdefault(p.stem.lower(), p)
    if not pics:
        sys.exit(f'No pictures in {args.labels}')

    labels, keys, by_pic = [], {}, {}

    def label_for(pic):
        if pic not in by_pic:
            by_pic[pic] = len(labels)
            labels.append(encode(Image.open(pic)))
        return by_pic[pic]

    def add(key, n, what):
        if key in keys and keys[key] != n:
            print(f'warning: {what}: key {key:08x} already used, skipped', file=sys.stderr)
            return
        keys[key] = n

    for stem, pic in pics.items():
        add(name_key(pic.stem), label_for(pic), pic.name)

    matched = 0
    if args.roms:
        for rom in sorted(args.roms.rglob('*')):
            if rom.suffix.lower() not in ROM_EXTS:
                continue
            pic = pics.get(rom.stem.lower())
            if pic is None:
                continue
            k = footer_key(rom)
            if k is None:
                print(f'warning: {rom.name}: no WonderSwan footer', file=sys.stderr)
                continue
            add(k, label_for(pic), rom.name)
            add(name_key(rom.stem), label_for(pic), rom.name)
            matched += 1

    if len(keys) > 0xFFFF or len(labels) > 0xFFFF:
        sys.exit('Too many labels for one pack')
    table = sorted(keys.items())
    first = 16 + 8 * len(table)
    with open(args.out, 'wb') as f:
        f.write(b'SWFL' + struct.pack('<HHBBHI', 1, len(table), LABEL_W, LABEL_H, len(labels), first))
        for k, n in table:
            f.write(struct.pack('<II', k, n))
        for data in labels:
            f.write(data)
    size = args.out.stat().st_size
    print(f'{args.out}: {len(labels)} labels, {len(table)} keys'
          + (f', {matched} games matched by footer' if args.roms else '')
          + f', {size // 1024} KB')


if __name__ == '__main__':
    main()
