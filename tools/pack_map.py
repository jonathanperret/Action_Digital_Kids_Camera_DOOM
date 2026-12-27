#!/usr/bin/env python3
"""Make the game data of one big map, for the loader of firmware/port/wad.c: the camera's memory holds this map and only what it uses.

    GbaWadUtil -in nodes.wad -out converted.wad
    python3 tools/pack_map.py --converted converted.wad --raw nodes.wad --base doom1.wad --engine firmware/GBADoom --out doom.wad [--sound-rate 8000] [--bare]

nodes.wad has the map as E1M1 and no other (tools/udmf_to_iwad.py). The converter already leaves out the textures and flats that the map does not use; this
leaves out the sprites and sounds of the monsters, weapons and things it does not have. --bare: no title or intermission either.
If the walls still do not fit, the most similar columns of their pictures become one, as few as needed (needs numpy).
The file is that of tools/pack_upstream.py, with two groups: the always loaded one, and the map with its walls.
"""
import argparse
import collections
import struct
import zlib
from pathlib import Path

import pack_upstream as pack
import wad_trim

WEAPONS = {'PUNG', 'PISG', 'PISF', 'SHTG', 'SHTF'}
DOT = struct.pack('<4hI6B', 1, 1, 0, 0, 12, 0, 1, 0, 0, 0, 255) + b'\0\0'       # a picture of one black pixel
MAP = ('E1M1', 'THINGS', 'LINEDEFS', 'SIDEDEFS', 'SEGS', 'SSECTORS', 'NODES', 'SECTORS', 'REJECT', 'BLOCKMAP', 'SECLINES')


def fewer_columns(cols, pool, texture1, palette, target):
    """The same walls with `target` columns: again and again the two most similar become the one that more of the walls' columns use."""
    import numpy as np
    count = len(pool) // pack.COLUMN
    textures = struct.unpack_from('<I', cols)[0]
    at = struct.unpack_from(f'<{textures}I', cols, 4)
    ids = np.frombuffer(cols, '<u2').copy()
    places = []         # those of the columns' numbers in TEXCOLS; after them a texture with holes has the numbers of its runs
    for a, t in zip(at, struct.unpack_from(f'<{textures}I', texture1, 4)):
        places += range(a // 2, a // 2 + struct.unpack_from('<h', texture1, t + 12)[0])
    places = np.array(places)
    uses = np.bincount(ids[places], minlength=count)
    colour = np.frombuffer(palette[:768], 'u1').reshape(256, 3).astype('f4')[np.frombuffer(pool, 'u1')].reshape(count, -1)
    square = (colour ** 2).sum(1)
    apart = square[:, None] + square - 2 * colour @ colour.T
    first, second = np.triu_indices(count, 1)
    apart = apart[first, second]
    near = np.argpartition(apart, min(len(apart) - 1, 4000000))[:4000000]
    near = near[np.argsort(apart[near])]
    into, taken, left = np.arange(count), np.zeros(count, bool), count
    worst = 0
    for k in near:
        if left <= target:
            break
        a, b = first[k], second[k]
        if into[a] != a or into[b] != b or taken[a] and taken[b]:
            continue
        if taken[a] or not taken[b] and uses[a] > uses[b]:
            a, b = b, a
        into[a], taken[b], left, worst = b, True, left - 1, apart[k]
    keep = np.flatnonzero(into == np.arange(count))
    number = np.zeros(count, 'u2')
    number[keep] = np.arange(len(keep))
    ids[places] = number[into[ids[places]]]
    print(f'{len(keep)} wall columns of {count} kept; the last two that became one differ by {(worst / pack.COLUMN / 3) ** .5:.0f} of 255 (root mean square)')
    return ids.tobytes(), b''.join(pool[pack.COLUMN * k:pack.COLUMN * (k + 1)] for k in keep)


def pack_all(a, lumps, raw, base, engine, too_many):
    """Writes the file; returns how many bytes too many it needs in memory."""
    if too_many:
        d = dict(lumps)
        cols, pool = fewer_columns(d['TEXCOLS'], d['COLPOOL'], d['TEXTURE1'], base['PLAYPAL'], (len(d['COLPOOL']) - too_many - pack.SECTOR) // pack.COLUMN)
        lumps = [(n, {'TEXCOLS': cols, 'COLPOOL': pool}.get(n, b)) for n, b in lumps]
    sided = pack.numbered_sides(raw)
    info = {}
    placed = {t[3] for t in struct.iter_unpack('<hhHhH', dict(raw)['THINGS'])}
    special = {l[3] for l in struct.iter_unpack('<7H', dict(raw)['LINEDEFS'])}
    wad_trim.needed(sided, engine, a.engine, 'E1M1', WEAPONS, (), (), info)
    sprites, sounds = info['sprites'] - {'PLAY'}, {'DS' + s.upper() for s in info['sounds']}

    if 2035 not in placed:                                  # barrels
        sprites -= {'BAR1', 'BEXP'}
        sounds -= {'DSBAREXP'}
    if not special & {39, 97, 125, 126} and 14 not in placed:    # teleporters with fog
        sprites -= {'TFOG', 'IFOG'}
        sounds -= {'DSTELEPT'}

    names = [n for n, _ in lumps]
    s0, s1 = names.index('S_START'), names.index('S_END')
    f0, f1 = (next(i for i, n in enumerate(names) if n in x) for x in (('F_START', 'F1_START'), ('F_END', 'F1_END')))
    groups, table, kinds = [bytearray(), bytearray()], b'', collections.Counter()
    out = [(n, b, i) for i, (n, b) in enumerate(lumps)]
    out += [(n, base[n], None) for n in pack.STATUS_BAR]
    for name, b, i in out:
        if name in pack.PICTURES or name.startswith('D_') and name in base:
            b = base[name]
        kind, group, keep = 'tables, menus, status bar', 0, name not in pack.NEVER and not name.startswith('M_EPI')
        if i is not None and s0 < i < s1:
            kind, keep = 'sprites', name[:4] in sprites
        elif i is not None and f0 < i < f1:
            kind, group, keep = 'flats', 1, name not in ('FLOOR4_8', 'F_UPPER')      # behind the text after the last map
        elif name in MAP:
            kind, group = 'map ' + name, 1
        elif name in ('TEXCOLS', 'COLPOOL'):
            kind, group, keep, name = 'walls', 1, True, {'TEXCOLS': 'COLSE1M1', 'COLPOOL': 'POOLE1M1'}[name]
        elif name.startswith('DS'):
            kind, keep, b = 'sounds', name in sounds, pack.resample(b, a.sound_rate)
        elif name.startswith('D_'):
            kind, keep = 'music', name == 'D_E1M1' or name == 'D_INTROA' and not a.bare
        elif name in pack.PICTURES or name.startswith('WI'):
            kind, keep, b = 'title and intermission', name == 'TITLEPIC', DOT if a.bare else b
        place = 0xff000000
        if keep and b:
            g = groups[group]
            g += bytes(-len(g) % 4)
            place = group << 24 | len(g)
            g += b
            kinds[kind] += len(b)
        table += struct.pack('<8sII', name.encode('latin1'), len(b) if place >> 24 != 255 else 0, place)

    size = 32 + len(table)
    sector, head, body = 1 + -(-size // pack.SECTOR), b'', b''
    for g, maps in zip(groups, (pack.ALL, 1)):
        g += bytes(-len(g) % pack.SECTOR)
        head += struct.pack('<IIII', sector, len(g) // pack.SECTOR, maps, zlib.crc32(g))
        sector += len(g) // pack.SECTOR
        body += g
    use = len(groups[0]) + len(groups[1])
    front = struct.pack('<8sIIIIII', b'DOOMEP2', len(out), 2, size, zlib.crc32(head + table), use, sector * pack.SECTOR).ljust(pack.SECTOR, b'\0') + head + table
    Path(a.out).write_bytes(front + bytes(-len(front) % pack.SECTOR) + body)
    for kind, n in sorted(kinds.items()):
        print(f'{n:9} {kind}')
    ram = use + 2 * pack.SECTOR + 16 * len(out)
    print(f'{ram:9} in memory, of {a.room}: {"fits, " + str(a.room - ram) + " left" if ram <= a.room else str(ram - a.room) + " too many"}')
    return ram - a.room


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in 'converted', 'raw', 'base', 'engine', 'out':
        ap.add_argument('--' + name, required=True)
    ap.add_argument('--sound-rate', type=int, default=0)
    ap.add_argument('--bare', action='store_true')
    ap.add_argument('--room', type=int, default=2532 * 1024, help='WAD_ROOM of firmware/port/wad.c')
    ap.add_argument('--music', help='FILE.wad:LUMP, the music of the map in place of that of E1M1')
    a = ap.parse_args()
    lumps, raw, base = wad_trim.read_wad(a.converted), wad_trim.read_wad(a.raw), dict(wad_trim.read_wad(a.base))
    if a.music:
        wad, _, lump = a.music.rpartition(':')
        base['D_E1M1'] = dict(wad_trim.read_wad(wad))[lump]
    engine = pack.tables(a.engine, dict(lumps))
    too_many = pack_all(a, lumps, raw, base, engine, 0)
    if too_many > 0:
        pack_all(a, lumps, raw, base, engine, too_many)


if __name__ == '__main__':
    main()
