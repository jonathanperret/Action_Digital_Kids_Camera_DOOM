#!/usr/bin/env python3
"""Make the game data of one big map, for the loader of firmware/port/wad.c: the camera's memory holds this map, or one of its parts, and only what it uses.

    GbaWadUtil -in nodes.wad -out converted.wad
    python3 tools/pack_map.py --converted converted.wad --raw nodes.wad --base doom1.wad --engine firmware/GBADoom --out doom.wad [--sound-rate 8000] [--bare]

nodes.wad has the map as E1M1, its other parts as E1M2 and so on, and no other (tools/udmf_to_iwad.py). The converter already leaves out the textures and flats that the map does not use; this
leaves out the sprites and sounds of the monsters, weapons and things it does not have. --bare: no title or intermission either.
If the walls still do not fit, the most similar columns of their pictures become one, as few as needed (needs numpy).
The file is that of tools/pack_upstream.py; what all parts need is loaded once.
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


TITLE = 32      # the number of the map that the title is loaded as, P_LoadTitle of firmware/GBADoom/source/p_setup.c


def fewer_columns(cols, pool, texture1, palette, wanted, target=0, limit=1e9, fixed=()):
    """The same walls with fewer columns: again and again the two most similar of these textures become the one that more of the walls' columns use,
    until `target` are left or the next two differ by more than `limit` (root mean square). The columns of the `fixed` textures stay as they are.
    Returns TEXCOLS, the columns of `pool` still used, and how much the last two differed."""
    import numpy as np
    textures = struct.unpack_from('<I', cols)[0]
    at, info = struct.unpack_from(f'<{textures}I', cols, 4), struct.unpack_from(f'<{textures}I', texture1, 4)
    ids = np.frombuffer(cols, '<u2').copy()
    # where the numbers of a texture's columns are in TEXCOLS; after them a texture with holes has the numbers of its runs
    places = lambda some: np.array([p for n in sorted(some) for p in range(at[n] // 2, at[n] // 2 + struct.unpack_from('<h', texture1, info[n] + 12)[0])], int)
    here = places(wanted)
    columns, which = np.unique(ids[here], return_inverse=True)
    count = len(columns)
    uses = np.bincount(which, minlength=count)
    pixels = np.frombuffer(pool, 'u1').reshape(-1, pack.COLUMN)
    colour = np.frombuffer(palette[:768], 'u1').reshape(256, 3).astype('f4')[pixels[columns]].reshape(count, -1)
    square = (colour ** 2).sum(1)
    apart = square[:, None] + square - 2 * colour @ colour.T
    first, second = np.triu_indices(count, 1)
    apart = apart[first, second]
    near = np.argpartition(apart, min(len(apart) - 1, 4000000))[:4000000]
    near = near[np.argsort(apart[near])]
    into, taken, left = np.arange(count), np.isin(columns, ids[places(fixed)]), count
    worst, limit = 0, limit ** 2 * pack.COLUMN * 3
    for k in near:
        if left <= target or apart[k] > limit:
            break
        a, b = first[k], second[k]
        if into[a] != a or into[b] != b or taken[a] and taken[b]:
            continue
        if taken[a] or not taken[b] and uses[a] > uses[b]:
            a, b = b, a
        into[a], taken[b], left, worst = b, True, left - 1, apart[k]
    ids[here] = columns[into[which]]
    return ids.tobytes(), left, (max(worst, 0) / pack.COLUMN / 3) ** .5 if left <= target or not target else 1e9


def texture_names(b):
    return [b[o:o + 8].rstrip(b'\0').upper() for o in struct.unpack_from(f"<{struct.unpack_from('<I', b)[0]}I", b, 4)]


def pack_all(a, lumps, raw, base, engine):
    names = [n for n, _ in lumps]
    d = dict(lumps)
    maps = [k for k, n in enumerate(pack.MAPS) if n in names and len(raw[[r for r, _ in raw].index(n) + 1][1])]
    every = sum(1 << k for k in maps)
    sided = pack.numbered_sides(raw)
    at = {k: [r for r, _ in raw].index(pack.MAPS[k]) for k in maps}
    level = {k: dict(raw[at[k] + 1:at[k] + 11]) for k in maps}

    # ---- which maps need each picture and sound
    users, textures = collections.defaultdict(int), {}
    raw_names, here = texture_names(dict(raw)['TEXTURE1']), {n: i for i, n in enumerate(texture_names(d['TEXTURE1']))}
    for k in maps:
        info = {}
        wad_trim.needed(sided, engine, a.engine, pack.MAPS[k], WEAPONS, (), (), info)
        sprites, sounds = info['sprites'] - {'PLAY'}, {'DS' + s.upper() for s in info['sounds']}
        placed = {t[3] for t in struct.iter_unpack('<hhHhH', level[k]['THINGS'])}
        special = {l[3] for l in struct.iter_unpack('<7H', level[k]['LINEDEFS'])}
        if 2035 not in placed:                                  # barrels
            sprites -= {'BAR1', 'BEXP'}
            sounds -= {'DSBAREXP'}
        if not special & {39, 97, 125, 126} and 14 not in placed:    # teleporters with fog
            sprites -= {'TFOG', 'IFOG'}
            sounds -= {'DSTELEPT'}
        for n in sprites | sounds | {'flat ' + f for f in info['flats']}:
            users[n] |= 1 << k
        textures[k] = {here[raw_names[t]] for t in info['textures'] if raw_names[t] in here}      # the converter leaves out some, so its numbers are others

    s0, s1 = names.index('S_START'), names.index('S_END')
    f0, f1 = (next(i for i, n in enumerate(names) if n in x) for x in (('F_START', 'F1_START'), ('F_END', 'F1_END')))
    out, inside = [], 0             # name, contents, kind, maps
    for i, (name, b) in enumerate(lumps):
        kind, mask = 'tables, menus, status bar', 0 if name in pack.NEVER or name.startswith('M_EPI') else every
        if name in pack.MAPS:
            inside = 1 << pack.MAPS.index(name) if pack.MAPS.index(name) in maps else 0
            mask = 0
        elif name in MAP:
            kind, mask = 'map ' + name, inside
        elif s0 < i < s1:
            kind, mask = 'sprites', users[name[:4]]
        elif f0 < i < f1:                                       # FLOOR4_8 is behind the text after the last map
            kind, mask = 'flats', 0 if name in ('FLOOR4_8', 'F_UPPER') else users['flat ' + name]
        elif name.startswith('DS'):
            kind, mask, b = 'sounds', users[name], pack.resample(b, a.sound_rate)
        elif a.title and name in ('TITLEPIC', 'D_INTROA'):         # as if they were a map of their own
            kind, mask, b = 'title', 1 << TITLE - 1, Path(a.title).read_bytes() if name == 'TITLEPIC' else base.get('D_DM2TTL', b)
        elif name.startswith('D_'):
            kind, mask, b = 'music', every if name == 'D_E1M1' or name == 'D_INTROA' and not a.bare else 0, base.get(name, b)
            if a.last_music and name == 'D_E1M2':       # LAST_MAP of firmware/GBADoom/source/g_game.c
                mask, b = 1 << maps[-1], dict(wad_trim.read_wad(a.last_music.rpartition(':')[0]))[a.last_music.rpartition(':')[2]]
        elif name in pack.PICTURES or name.startswith('WI'):
            kind, mask, b = 'title and intermission', every if name == 'TITLEPIC' else 0, DOT if a.bare else base.get(name, b)
        if kind != 'sprites' or mask:           # the engine does without: a sprite with no frames is not drawn
            out.append((name, b, kind, mask))
    out += [(n, dict(raw).get(n, base[n]), 'tables, menus, status bar', every) for n in pack.STATUS_BAR]
    for n, b in wad_trim.read_wad(a.more) if a.more else []:
        out.append((n, b, 'scripts and actions', 1 << int(n[4:]) - 1 if n[:4] == 'ZMAP' else every))

    directory = 16 * (len(out) + 2 * len(maps))
    aligned = lambda parts: sum(-(-len(b) // 4) * 4 for b in parts)
    whole = lambda n: -(-n // pack.SECTOR) * pack.SECTOR
    masks = sorted({m for _, b, _, m in out if m and b})
    use = lambda k, extra=0: sum(whole(aligned([b for _, b, _, m in out if m == n]) + (extra if n == 1 << k else 0)) for n in {*masks, 1 << k} if n >> k & 1)
    def fitted(converted, fixed=()):
        """The walls of each map, with fewer columns if there is no room for all, and how much the last two that became one differ."""
        walls, worst = {}, 0
        for k in maps:
            cols, pool = pack.own_columns(converted, textures[k])
            over = use(k, len(cols) + 4 + len(pool)) + directory + 2 * pack.SECTOR - a.room
            if over > 0:
                target = (len(pool) - over - pack.SECTOR) // pack.COLUMN
                ids, left, apart = fewer_columns(cols, pool, d['TEXTURE1'], base['PLAYPAL'], textures[k], target, fixed=set(fixed) & textures[k])
                print(f'{pack.MAPS[k]}: {left} wall columns of {len(pool) // pack.COLUMN} kept; the last two that became one differ by {apart:.0f} of 255 (root mean square)')
                cols, pool = pack.own_columns({'TEXCOLS': ids, 'COLPOOL': pool, 'TEXTURE1': d['TEXTURE1']}, textures[k])
                worst = max(worst, apart)
                tight.add(k)
            walls[k] = cols, pool
        return walls, worst

    tight = set()
    walls, worst = fitted(d)
    if len(tight) > 1:          # the walls that they share get fewer columns once, the same in all maps: one goes from map to map without seeing it
        shared = set.intersection(*(textures[k] for k in tight))
        low, high, walls, best = 0, 40, None, 1e9
        for _ in range(6):
            limit = (low + high) / 2
            ids, left, _ = fewer_columns(d['TEXCOLS'], d['COLPOOL'], d['TEXTURE1'], base['PLAYPAL'], shared, limit=limit)
            these, worst = fitted({**d, 'TEXCOLS': ids}, shared)
            print(f'  with {left} columns for the {len(shared)} walls they share, which differ by up to {limit:.1f}')
            if max(limit, worst) < best:
                walls, best = these, max(limit, worst)
            low, high = (limit, high) if worst > limit else (low, limit)
        if not walls:
            raise SystemExit('no room for the walls')
        print(f'the same walls in all maps: columns that became one differ by up to {best:.1f} of 255 (root mean square)')
    for k in maps:
        cols, pool = walls[k]
        out += [('COLS' + pack.MAPS[k], cols, 'walls', 1 << k), ('POOL' + pack.MAPS[k], pool, 'walls', 1 << k)]

    # ---- the file: what all maps need is the first group, loaded once
    order = sorted({m for _, b, _, m in out if m and b}, key=lambda m: (m != every, m))
    groups, table = {m: bytearray() for m in order}, b''
    for name, b, _, m in out:
        place = 0xff000000
        if m and b:
            g = groups[m]
            g += bytes(-len(g) % 4)
            place = order.index(m) << 24 | len(g)
            g += b
        table += struct.pack('<8sII', name.encode('latin1'), len(b) if place >> 24 != 255 else 0, place)
    size = 16 * len(order) + len(table)
    sector, head, body = 1 + -(-size // pack.SECTOR), b'', b''
    for m in order:
        g = groups[m]
        g += bytes(-len(g) % pack.SECTOR)
        head += struct.pack('<IIII', sector, len(g) // pack.SECTOR, pack.ALL if m == every else m, zlib.crc32(g))
        sector += len(g) // pack.SECTOR
        body += g
    most = max(use(k) for k in maps)
    front = struct.pack('<8sIIIIII', b'DOOMEP2', len(out), len(order), size, zlib.crc32(head + table), most, sector * pack.SECTOR).ljust(pack.SECTOR, b'\0') + head + table
    Path(a.out).write_bytes(front + bytes(-len(front) % pack.SECTOR) + body)
    print(f'{a.out}: {sector * pack.SECTOR} bytes, {len(out)} lumps in {len(order)} groups')
    for k in maps:
        kinds = collections.Counter()
        for _, b, kind, m in out:
            if m >> k & 1:
                kinds[kind.split()[0] if kind.startswith('map') else kind] += len(b)
        ram = use(k) + 2 * pack.SECTOR + directory
        print(f'  {pack.MAPS[k]}: {ram} in memory, of {a.room}: {"fits, " + str(a.room - ram) + " left" if ram <= a.room else str(ram - a.room) + " too many"};', dict(kinds))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in 'converted', 'raw', 'base', 'engine', 'out':
        ap.add_argument('--' + name, required=True)
    ap.add_argument('--sound-rate', type=int, default=0)
    ap.add_argument('--bare', action='store_true')
    ap.add_argument('--room', type=int, default=2532 * 1024, help='WAD_ROOM of firmware/port/wad.c')
    ap.add_argument('--music', help='FILE.wad:LUMP, the music of the map in place of that of E1M1')
    ap.add_argument('--last-music', help='the same for the last map, which is one of its own after the parts of the first')
    ap.add_argument('--title', help='a picture of 320 x 200 in Doom format, shown before the game starts, with the music D_DM2TTL')
    ap.add_argument('--more', help='a WAD with the scripts and actions that tools/udmf_to_iwad.py wrote beside its own')
    a = ap.parse_args()
    lumps, raw, base = wad_trim.read_wad(a.converted), wad_trim.read_wad(a.raw), dict(wad_trim.read_wad(a.base))
    if a.music:
        wad, _, lump = a.music.rpartition(':')
        base['D_E1M1'] = dict(wad_trim.read_wad(wad))[lump]
    engine = pack.tables(a.engine, dict(lumps))
    pack_all(a, lumps, raw, base, engine)


if __name__ == '__main__':
    main()
