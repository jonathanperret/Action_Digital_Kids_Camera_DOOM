#!/usr/bin/env python3
"""The game data of the one-level trial with upstream's GBADoom, in two steps around its converter:

    python3 one_level.py cut doom1.wad e1m1.wad            E1M1 as the only level, no demos
    GbaWadUtil -in e1m1.wad -out e1m1-gba.wad
    python3 one_level.py finish e1m1-gba.wad doom1.wad doom.wad upstream.wad

finish puts back the music as id Software made it, which our FM player reads (GbaWadUtil makes MIDI of it), and empties the lumps that E1M1 does not need:
those that doom.wad, the file of nine levels of tools/pack_episode.py, does not load for it.
"""
import re
import struct
import sys
from pathlib import Path


def read(path):
    d = Path(path).read_bytes()
    n, at = struct.unpack('<ii', d[4:12])
    return [(name.rstrip(b'\0').decode(), d[p:p + s]) for p, s, name in struct.iter_unpack('<ii8s', d[at:at + 16 * n])]


def write(path, lumps):
    # the directory first: every lump at a multiple of 4
    body, entries, at = b'', b'', 12 + 16 * len(lumps)
    for name, data in lumps:
        entries += struct.pack('<ii8s', at + len(body) if data else 0, len(data), name.encode())
        body += data + b'\0' * (-len(data) % 4)
    Path(path).write_bytes(b'IWAD' + struct.pack('<ii', len(lumps), 12) + entries + body)
    print(f'{path}: {at + len(body)} bytes, {len(lumps)} lumps')


def cut(source, out):
    lumps, skip = [], 0
    for name, data in read(source):
        if re.fullmatch('E1M[2-9]', name):
            skip = 10
        elif skip:
            skip -= 1
        elif not name.startswith('DEMO'):
            lumps.append((name, data))
    write(out, lumps)


def finish(converted, original, episode, out):
    music = {n: d for n, d in read(original) if n in ('D_E1M1', 'D_INTER', 'D_INTROA')}
    d = Path(episode).read_bytes()
    count, groups = struct.unpack('<II', d[8:16])
    maps = [struct.unpack('<IIII', d[512 + 16 * g:528 + 16 * g])[2] for g in range(groups)]
    needed, known = set(), set()
    for i in range(count):
        name, _, place = struct.unpack('<8sII', d[512 + 16 * (groups + i):528 + 16 * (groups + i)])
        name = name.rstrip(b'\0').decode()
        known.add(name)
        if place >> 24 < groups and maps[place >> 24] & 1:
            needed.add(name)
    lumps, emptied = [], 0
    for name, data in read(converted):
        if name.startswith('D_'):
            data = music.get(name, b'')
        elif name in known - needed and name != 'CREDIT':
            emptied += len(data)
            data = b''
        lumps.append((name, data))
    print(emptied, 'bytes that E1M1 does not need')
    write(out, lumps)


if __name__ == '__main__':
    {'cut': cut, 'finish': finish}[sys.argv[1]](*sys.argv[2:])
