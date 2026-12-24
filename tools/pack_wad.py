#!/usr/bin/env python3
"""Compress the game data for the program: a raw deflate stream (FOLDER/wad.deflate) and what checks it (FOLDER/wad_size.h).

    python3 tools/pack_wad.py WAD FOLDER

firmware/port/wad.c unpacks it. The WAD is one in GBADoom's format: wad/README.md.
"""
import sys
import zlib
from pathlib import Path

if len(sys.argv) != 3:
    sys.exit(__doc__)
raw, folder = Path(sys.argv[1]).read_bytes(), Path(sys.argv[2])
if raw[:4] != b'IWAD' or len(raw) % 4:
    sys.exit(f'{sys.argv[1]}: not an IWAD in GBADoom\'s format')
c = zlib.compressobj(9, zlib.DEFLATED, -15)
folder.mkdir(parents=True, exist_ok=True)
(folder / 'wad.deflate').write_bytes(c.compress(raw) + c.flush())
(folder / 'wad_size.h').write_text(f'#define WAD_SIZE {len(raw)}u\n#define WAD_CRC {zlib.crc32(raw):#x}u\n')
