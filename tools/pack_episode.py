#!/usr/bin/env python3
"""Make doom.wad, the game data that DOOM reads from the memory card: all nine maps of the shareware episode.

    python3 tools/pack_episode.py --full FULL.WAD --raw wad/shareware/doom1.wad --engine firmware/GBADoom --out doom.wad

FULL.WAD is what GBADoom's GbaWadUtil makes of doom1.wad (wad/README.md): graphics and levels converted, no sounds, no music. Those two come
from doom1.wad itself.

The camera holds one map at a time. Each lump is given the set of maps that need it (tools/wad_trim.py finds out); lumps with the same set make
a group, a run of whole 512-byte sectors, so that a map is a few dozen fast reads. The group that every map needs is loaded once and stays at
the same place: the engine keeps pointers into it. firmware/port/wad.c reads this file:

    header, one sector:  "DOOMEP1\\0", u32 lumps, groups, bytes of the two tables, their CRC-32, most RAM a map takes, bytes of the file
    group table:         u32 first sector, sectors, maps (bit 0 = E1M1), CRC-32
    lump table:          char name[8], u32 size, u32 group << 24 | offset in the group; in the order of the WAD (group 255: left out)
    the groups
"""
import argparse
import re
import struct
import sys
import zlib
from pathlib import Path

import wad_trim

MAPS = [f'E1M{i}' for i in range(1, 10)]
ALL = (1 << len(MAPS)) - 1
MAP_LUMPS = {'THINGS', 'LINEDEFS', 'SIDEDEFS', 'VERTEXES', 'SEGS', 'SSECTORS', 'NODES', 'SECTORS', 'REJECT', 'BLOCKMAP'}
SECTOR = 512
# The engine never asks for these: the attract demos (it shows the title instead), help and credit pages, DOS leftovers, gamma levels above the second,
# GBADoom's own numbers for a status bar of 240 dots.
NEVER = {'HELP1', 'CREDIT', 'DEMO1', 'DEMO2', 'DEMO3', 'ENDOOM', 'DMXGUS', 'PLAYPAL2', 'PLAYPAL3', 'PLAYPAL4', 'PLAYPAL5'} | {f'STGANUM{i}' for i in range(10)}
MUSIC_ALWAYS = {'D_INTER', 'D_INTROA'}
EPISODE_END = {'D_VICTOR', 'HELP2', 'FLOOR4_8'}       # after E1M8 (f_finale.c)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in 'full', 'raw', 'engine', 'out':
        ap.add_argument('--' + name, required=True)
    a = ap.parse_args()

    lumps = wad_trim.read_wad(a.full)
    raw = wad_trim.read_wad(a.raw)
    engine = wad_trim.parse_engine(a.engine)
    converted = len(lumps)
    lumps += [[n, wad_trim.resample(b, 8000)] for n, b in raw if n.startswith('DS')]
    lumps += [[n, b] for n, b in raw if n in MUSIC_ALWAYS or n == 'D_VICTOR' or re.fullmatch(r'D_E1M\d', n)]

    # The engine takes the last lump of a name: what is added must not hide a converted one.
    names = [n for n, _ in lumps]
    if len(set(names[converted:])) != len(names) - converted or set(names[converted:]) & set(names[:converted]):
        sys.exit('sounds or music are in the converted WAD already')

    # Which maps need each lump.
    masks = [0] * len(lumps)
    inside = 0      # the map whose lumps these are
    for i, (n, _) in enumerate(lumps):
        if n in MAPS:
            inside = 1 << MAPS.index(n)
        elif n in MAP_LUMPS and inside:
            masks[i] = inside
        else:
            inside = 0
    of_a_map = [bool(m) for m in masks]
    for k, name in enumerate(MAPS):
        for i, keep in enumerate(wad_trim.needed(lumps, engine, a.engine, name)):
            if keep and not of_a_map[i]:
                masks[i] |= 1 << k
    for i, (n, _) in enumerate(lumps):
        if n in NEVER:
            masks[i] = 0
        elif n in MUSIC_ALWAYS:
            masks[i] = ALL
        elif n in EPISODE_END:
            masks[i] = (masks[i] if n == 'FLOOR4_8' else 0) | 1 << MAPS.index('E1M8')
        elif re.fullmatch(r'D_E1M\d', n):
            masks[i] = 1 << MAPS.index(n[2:])

    order = sorted({m for m, (_, b) in zip(masks, lumps) if m and b}, key=lambda m: (m != ALL, m))
    if order[0] != ALL or len(order) > 254:
        sys.exit('no lump that every map needs, or too many groups')
    groups = {m: bytearray() for m in order}
    table = b''
    for (name, blob), m in zip(lumps, masks):
        place = 0xff000000
        if m and blob:
            g = groups[m]
            g += bytes(-len(g) % 4)
            if len(g) >> 24:
                sys.exit('group too large')
            place = order.index(m) << 24 | len(g)
            g += blob
        table += struct.pack('<8sII', name.encode('latin1'), len(blob) if place >> 24 != 255 else 0, place)

    tables = 16 * len(order) + len(table)
    sector = 1 + -(-tables // SECTOR)
    group_table, body = b'', b''
    for m in order:
        g = bytes(groups[m]) + bytes(-len(groups[m]) % SECTOR)
        group_table += struct.pack('<IIII', sector, len(g) // SECTOR, m, zlib.crc32(g))
        sector += len(g) // SECTOR
        body += g
    use = [sum(len(g) + -len(g) % SECTOR for m, g in groups.items() if m >> k & 1) for k in range(len(MAPS))]
    head = struct.pack('<8sIIIIII', b'DOOMEP1', len(lumps), len(order), tables, zlib.crc32(group_table + table), max(use), sector * SECTOR)
    front = head.ljust(SECTOR, b'\0') + group_table + table
    out = front + bytes(-len(front) % SECTOR) + body
    assert len(out) == sector * SECTOR
    Path(a.out).write_bytes(out)

    always = len(groups[ALL])
    print(f'{a.out}: {len(out)} bytes, {len(lumps)} lumps in {len(order)} groups; always loaded: {always}')
    for name, n in zip(MAPS, use):
        k = MAPS.index(name)
        print(f'  {name}: {n} bytes in RAM, {n - always} read for it in {sum(m >> k & 1 for m in order) - 1} reads')


if __name__ == '__main__':
    main()
