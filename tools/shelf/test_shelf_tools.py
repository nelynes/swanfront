#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks for the Shelf view's tools. Run: python3 tools/shelf/test_shelf_tools.py

Builds the art and a small label pack in a temporary folder, then reads the
pack back the way the menu does (ui_shelf.c): header, binary search on the
sorted keys, label records, and the footer and name keys.
"""

import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
LABEL_BYTES = 32 + 65 * 32


def crc32_like_menu(data, lower):
    """ui_shelf.c's crc32_add, bit by bit."""
    crc = 0xFFFFFFFF
    for c in data:
        if lower and 0x41 <= c <= 0x5A:
            c += 32
        crc ^= c
        for _ in range(8):
            crc = (crc >> 1) ^ (0xEDB88320 if crc & 1 else 0)
    return ~crc & 0xFFFFFFFF


def find(pack, key):
    """ui_shelf.c's pack_find."""
    count = struct.unpack_from('<H', pack, 6)[0]
    lo, hi = 0, count
    while lo < hi:
        mid = (lo + hi) >> 1
        k, n = struct.unpack_from('<II', pack, 16 + mid * 8)
        if k == key:
            return n
        if k < key:
            lo = mid + 1
        else:
            hi = mid
    return -1


def rom(path, publisher, game, checksum):
    footer = bytes([0xEA, 0, 0, 0, 0x40, 0, publisher, 1, game, 0, 2, 0, 4, 1]) + struct.pack('<H', checksum)
    path.write_bytes(b'\xff' * (65536 - 16) + footer)
    return footer


def main():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        # The art converts and fits its tile banks.
        subprocess.run([sys.executable, HERE / 'make_art.py', '--out', tmp / 'art',
                        '--preview', tmp / 'preview.png'], check=True)
        header = (tmp / 'art' / 'shelf_art.h').read_text()
        assert 'SHELF_LABEL_TILES (13 * 5)' in header

        # A pack: one label matched by footer (renamed file), one by name only.
        labels, roms = tmp / 'labels', tmp / 'roms'
        labels.mkdir()
        roms.mkdir()
        Image.new('RGB', (324, 132), (200, 30, 40)).save(labels / 'Klonoa (Japan).png')
        Image.new('RGB', (100, 100), (20, 90, 200)).save(labels / 'Gunpey.png')
        footer = rom(roms / 'Klonoa (Japan).wsc', 1, 2, 0x1234)
        subprocess.run([sys.executable, HERE / 'make_pack.py', '--labels', labels, '--roms', roms,
                        '-o', tmp / 'LABELS.BIN'], check=True)
        pack = (tmp / 'LABELS.BIN').read_bytes()

        magic, version, keys, w, h, count, first = struct.unpack_from('<4sHHBBHI', pack)
        assert magic == b'SWFL' and version == 1 and (w, h) == (13, 5)
        assert count == 2 and keys == 3, (count, keys)
        assert first == 16 + keys * 8
        assert len(pack) == first + count * LABEL_BYTES
        table = [struct.unpack_from('<I', pack, 16 + i * 8)[0] for i in range(keys)]
        assert table == sorted(table)

        # Footer key, as the menu computes it, finds Klonoa even when renamed.
        fkey = crc32_like_menu(footer, False) & 0x7FFFFFFF
        assert fkey == zlib.crc32(footer) & 0x7FFFFFFF
        n = find(pack, fkey)
        assert n >= 0
        # Name keys ignore A-Z case only.
        nkey = crc32_like_menu('GUNPEY'.encode(), True) | 0x80000000
        g = find(pack, nkey)
        assert g >= 0 and g != n
        assert find(pack, crc32_like_menu('Tetris'.encode(), True) | 0x80000000) == -1

        # Label records: a palette (colour 0 unused) and 65 tiles; Klonoa's is red.
        rec = pack[first + n * LABEL_BYTES:first + (n + 1) * LABEL_BYTES]
        pal = struct.unpack_from('<16H', rec)
        assert pal[0] == 0
        reds = [c for c in pal[1:] if (c >> 8) >= 0xB and (c & 0xF) <= 0x3]
        assert reds, [hex(c) for c in pal]

        # An art set (pictures named by ROM CRC32) with a No-Intro .dat for names.
        art = tmp / 'art-set' / 'WS' / 'support-texture'
        art.mkdir(parents=True)
        renamed = roms / 'my copy.ws'
        footer2 = rom(renamed, 9, 9, 0xBEEF)
        crc = zlib.crc32(renamed.read_bytes())
        Image.new('RGB', (338, 130), (30, 160, 60)).save(art / f'{crc:08X}.png')
        dat = tmp / 'ws.dat'
        dat.write_text('game (\n\tname "Green Game (Japan)"\n\trom ( name "Green Game (Japan).ws" '
                       f'size 65536 crc {crc:08X} md5 0 sha1 0 )\n)\n')
        subprocess.run([sys.executable, HERE / 'make_pack.py', '--art-set', tmp / 'art-set', '--dat', dat,
                        '--roms', roms, '-o', tmp / 'ART.BIN'], check=True)
        art_pack = (tmp / 'ART.BIN').read_bytes()
        green = find(art_pack, crc32_like_menu('Green Game (Japan)'.encode(), True) | 0x80000000)
        assert green >= 0, 'No-Intro name not keyed'
        assert find(art_pack, crc32_like_menu(footer2, False) & 0x7FFFFFFF) == green, 'footer not keyed'
        assert find(art_pack, crc32_like_menu('my copy'.encode(), True) | 0x80000000) == green
        assert struct.unpack_from('<H', art_pack, 10)[0] == 1

    print('shelf tools: ok')


if __name__ == '__main__':
    main()
