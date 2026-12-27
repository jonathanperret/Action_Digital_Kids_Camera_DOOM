#!/usr/bin/env python3
"""Make the game data that DOOM reads from the memory card, for GBADoom 7763f5f: all nine maps of the shareware episode.

    GbaWadUtil -in doom1.wad -out converted.wad
    python3 tools/pack_upstream.py --converted converted.wad --raw doom1.wad --engine firmware/GBADoom --out doom.wad [--sound-rate 8000]

GbaWadUtil is the converter that comes with GBADoom (tools/GbaWadUtil there). From doom1.wad itself come what it changes or leaves out and we want as id Software
made it: the music, the full-screen pictures of 320 x 200 (the converter makes them 240 x 160), the status bar and its large numbers.

The camera holds one map at a time. Each lump is given the set of maps that need it (needed(), tools/wad_trim.py); lumps with the same set make a group, a run of whole
512-byte sectors. The group that every map needs is loaded once and stays at the same place: the engine keeps pointers into it. The converter puts the columns of
all walls in one lump, COLPOOL, with their numbers in TEXCOLS: here each map has its own two, POOLE1Mx and COLSE1Mx, with the columns of its own walls.
firmware/port/wad.c reads this file:

    header, one sector:  "DOOMEP2\\0", u32 lumps, groups, bytes of the two tables, their CRC-32, most RAM a map takes, bytes of the file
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

MAPS = [f'E{e}M{i}' for e in (1, 2) for i in range(1, 10)]
ALL = (1 << len(MAPS)) - 1
SECTOR = 512
COLUMN = 128
NEVER = {'CREDIT', 'DEMO1', 'DEMO2', 'DEMO3', 'COLPOOL', 'TEXCOLS'} | {f'STGANUM{i}' for i in range(10)}
MUSIC_ALWAYS = {'D_INTER', 'D_INTROA'}
EPISODE_END = {'D_VICTOR', 'HELP2', 'FLOOR4_8'}       # after E1M8 (f_finale.c)
PICTURES = {'TITLEPIC', 'WIMAP0', 'HELP2'}
STATUS_BAR = ['STBAR', 'STARMS', 'STTPRCNT'] + [f'STTNUM{i}' for i in range(10)]


def enum(text, first, last):
    """The names of an enumeration, in order."""
    body = re.search(r'\b' + first + r'\b.*?\b' + last + r'\b', text, re.S).group(0)
    out = []
    for n in re.sub(r'/\*.*?\*/|//[^\n]*|#[^\n]*', '', body, flags=re.S).split(',')[:-1]:
        name, _, value = (x.strip() for x in n.partition('='))
        if value:       # NAME = OTHER+41: those between have no name
            base, plus = value.split('+')
            out += [f'{base}+{k}' for k in range(len(out) - out.index(base), int(plus))]
        out.append(name)
    return out


def tables(engine, converted):
    """What wad_trim.parse_engine() gives, from the converter's tables: the engine no longer has them in its source."""
    info_h = Path(engine, 'include/info.h').read_text()
    sprites = re.findall(r'"(\w{4})"', re.search(r'sprnames\[NUMSPRITES\+1\] = \{(.*?)\};', Path(engine, 'source/info.c').read_text(), re.S).group(1))
    state_names = enum(info_h, 'S_NULL', 'NUMSTATES')
    type_names = enum(info_h, 'MT_PLAYER', 'NUMMOBJTYPES')
    fields = re.findall(r'^\s*(?:unsigned )?int\s+(\w+);', re.search(r'int doomednum;.*?mobjinfo_t;', info_h, re.S).group(0), re.M)
    enum_names = re.findall(r'\bsfx_(\w+)', re.search(r'\{([^{}]*sfx_None.*?)\}', Path(engine, 'include/sounds.h').read_text(), re.S).group(1))
    table_names = re.findall(r'\{\s*"(\w+)"', re.search(r'S_sfx\[\] = \{(.*?)\n\};', Path(engine, 'source/sounds.c').read_text(), re.S).group(1))
    states = [(sprites[s], state_names[n]) for s, _, _, _, n in struct.iter_unpack('<HHhHH', converted['GBASTATE'])]
    rows = list(struct.iter_unpack(f'<{len(fields)}i', converted['GBAMOBJ']))
    if len(fields) != 23 or len(states) != len(state_names) or len(rows) != len(type_names):
        sys.exit('the tables of the converted WAD are not those of this engine')
    types, byednum = {}, {}
    for name, row in zip(type_names, rows):
        f = dict(zip(fields, row))
        types[name] = {k: state_names[v] if k.endswith('state') else 'sfx_' + enum_names[v] if k.endswith('sound') else str(v) for k, v in f.items()}
        if f['doomednum'] > 0:
            byednum[f['doomednum']] = name
    return sprites, states, {n: i for i, n in enumerate(state_names)}, types, byednum, enum_names, table_names


def numbered_sides(raw):
    """doom1.wad with the side definitions as wad_trim.needed() reads them: textures by number."""
    tex = dict(raw)['TEXTURE1']
    count = struct.unpack_from('<i', tex)[0]
    names = {tex[o:o + 8].rstrip(b'\0').upper(): i for i, o in enumerate(struct.unpack_from(f'<{count}i', tex, 4))}
    out = []
    for name, b in raw:
        if name == 'SIDEDEFS':
            b = b''.join(struct.pack('<6h', 0, 0, *(names.get(t.rstrip(b'\0').upper(), -1) for t in side[2:5]), 0)
                         for side in struct.iter_unpack('<hh8s8s8sh', b))
        out.append([name, b])
    return out


def own_columns(converted, textures):
    """TEXCOLS and COLPOOL with the columns of these textures only. A texture's numbers are those of its columns, then, if it has holes, of their runs."""
    cols, pool = converted['TEXCOLS'], converted['COLPOOL']
    count = struct.unpack_from('<I', cols)[0]
    at = list(struct.unpack_from(f'<{count}I', cols, 4)) + [len(cols)]
    tex = converted['TEXTURE1']
    where = struct.unpack_from(f'<{count}I', tex, 4)
    number, kept, offsets, body = {}, bytearray(), [], b''
    start = 4 + 4 * count
    for t in range(count):
        if t not in textures:
            offsets.append(start)
            continue
        width = struct.unpack_from('<h', tex, where[t] + 12)[0]
        end = min(o for o in at if o > at[t])
        ids = struct.unpack_from(f'<{(end - at[t]) // 2}H', cols, at[t])
        if len(ids) < width:
            sys.exit(f'texture {t}: {len(ids)} columns, {width} wide')
        for c in ids[:width]:
            if c not in number:
                number[c] = len(number)
                kept += pool[c * COLUMN:(c + 1) * COLUMN]
        offsets.append(start + len(body))
        body += struct.pack(f'<{len(ids)}H', *(number[c] for c in ids[:width]), *ids[width:])
        body += bytes(-len(body) % 4)
    return struct.pack(f'<I{count}I', count, *offsets) + body, bytes(kept)


def resample(b, target):
    """A converted sound, signed, at a lower rate."""
    head, rate, count = struct.unpack_from('<HHI', b)
    if not target or rate <= target:
        return b
    signed = struct.unpack_from(f'<{count}b', b, 8)
    n = count * target // rate
    out = []
    for i in range(n):
        p = i * rate / target
        k, f = int(p), p % 1
        out.append(round(signed[k] * (1 - f) + signed[min(k + 1, count - 1)] * f))
    return struct.pack(f'<HHI{n}b', head, target, n, *out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in 'converted', 'raw', 'engine', 'out':
        ap.add_argument('--' + name, required=True)
    ap.add_argument('--sound-rate', type=int, default=0, help='lower the sounds to this rate (0: as converted, 13379)')
    a = ap.parse_args()

    lumps = wad_trim.read_wad(a.converted)
    raw = wad_trim.read_wad(a.raw)
    by_name, original = dict(lumps), dict(raw)
    engine = tables(a.engine, by_name)
    sided = numbered_sides(raw)

    lumps = [[n, original[n] if n in PICTURES or n.startswith('D_') else resample(b, a.sound_rate) if n.startswith('DS') else b] for n, b in lumps]
    lumps += [[n, original[n]] for n in STATUS_BAR]

    # Which maps need each lump: found out with doom1.wad, whose names the converted file keeps.
    names = [n for n, _ in lumps]
    masks = [ALL] * len(lumps)
    inside = 0
    first = {n: i for i, n in reversed(list(enumerate(names)))}
    for i, (n, _) in enumerate(lumps):
        if n in MAPS:
            inside = 1 << MAPS.index(n)
            masks[i] = 0
        elif i > first['E1M9'] + 10:
            inside = 0
        elif inside:
            masks[i] = inside
    limited = {}
    for k, name in enumerate(MAPS):
        info = {}
        for (n, _), keep in zip(sided, wad_trim.needed(sided, engine, a.engine, name, info=info)):
            limited[n] = limited.get(n, 0) | keep << k
        cols, pool = own_columns(by_name, info['textures'])
        for lump, blob in (('COLS' + name, cols), ('POOL' + name, pool)):
            lumps.append([lump, blob])
            masks.append(1 << k)
    for i, (n, _) in enumerate(lumps):
        if n in NEVER:
            masks[i] = 0
        elif n in MUSIC_ALWAYS:
            masks[i] = ALL
        elif re.fullmatch(r'D_E1M\d', n):
            masks[i] = 1 << MAPS.index(n[2:])
        elif n.startswith('D_') and n not in EPISODE_END:
            masks[i] = 0
        elif masks[i] == ALL and n in limited:
            masks[i] = limited[n]
        if n in EPISODE_END:
            masks[i] = (masks[i] if n == 'FLOOR4_8' else 0) | 1 << MAPS.index('E1M8')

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
            place = order.index(m) << 24 | len(g)
            g += blob
        table += struct.pack('<8sII', name.encode('latin1'), len(blob) if place >> 24 != 255 else 0, place)

    size = 16 * len(order) + len(table)
    sector = 1 + -(-size // SECTOR)
    group_table, body = b'', b''
    for m in order:
        g = bytes(groups[m]) + bytes(-len(groups[m]) % SECTOR)
        group_table += struct.pack('<IIII', sector, len(g) // SECTOR, m, zlib.crc32(g))
        sector += len(g) // SECTOR
        body += g
    use = [sum(len(g) + -len(g) % SECTOR for m, g in groups.items() if m >> k & 1) for k in range(len(MAPS))]
    head = struct.pack('<8sIIIIII', b'DOOMEP2', len(lumps), len(order), size, zlib.crc32(group_table + table), max(use), sector * SECTOR)
    front = head.ljust(SECTOR, b'\0') + group_table + table
    out = front + bytes(-len(front) % SECTOR) + body
    assert len(out) == sector * SECTOR
    Path(a.out).write_bytes(out)

    directory = 16 + 16 * len(lumps)
    print(f'{a.out}: {len(out)} bytes, {len(lumps)} lumps in {len(order)} groups; always loaded: {len(groups[ALL])}, directory {directory}, tables {size}')
    for k, name in enumerate(MAPS):
        kinds = {}
        for (n, b), m in zip(lumps, masks):
            if m >> k & 1 and m != ALL:
                kind = 'walls' if n[:4] in ('POOL', 'COLS') else 'sounds' if n.startswith('DS') else 'music' if n.startswith('D_') else 'map' if m == 1 << k and n in \
                    ('THINGS', 'LINEDEFS', 'SIDEDEFS', 'SEGS', 'SSECTORS', 'NODES', 'SECTORS', 'REJECT', 'BLOCKMAP', 'SECLINES') else 'sprites, flats'
                kinds[kind] = kinds.get(kind, 0) + len(b)
        print(f'  {name}: {use[k] + directory} bytes in RAM; read for it: {kinds}')


if __name__ == '__main__':
    main()
