#!/usr/bin/env python3
"""Takes some of the separate areas of a big UDMF map out of a PK3, as a WAD for tools/udmf_to_iwad.py (its --map).

    python3 tools/udmf_areas.py big.pk3 house.wad --list
    python3 tools/udmf_areas.py big.pk3 house.wad --areas 6,22 --out part.wad

An area is all that one can reach without a portal, a teleporter or a script. They are numbered from the one with the most lines. An area that
shows above the ceilings of one of them (Sector_SetPortal) comes too, put beside them. The PK3's own pictures come
with the map, at the size at which TEXTURES.txt shows them. (Needs PIL.)
"""
import argparse
import collections
import io
import re
import struct
import zipfile

from PIL import Image


def lumps_of(d):
    _, n, at = struct.unpack_from('<4sii', d)
    for i in range(n):
        p, size, name = struct.unpack_from('<ii8s', d, at + 16 * i)
        yield name.split(b'\0')[0].decode('latin1').upper(), d[p:p + size]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('pk3')
    ap.add_argument('wad', help='the WAD in it that has the map')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--areas', default='')
    ap.add_argument('--out')
    a = ap.parse_args()
    z = zipfile.ZipFile(a.pk3)
    text = dict(lumps_of(z.read(a.wad)))['TEXTMAP'].decode('latin1')
    blocks = collections.defaultdict(list)
    for kind, body in re.findall(r'(\w+)[^\n{=;]*\n?\{([^}]*)\}', text):
        blocks[kind].append(dict(re.findall(r'(\w+)\s*=\s*("[^"]*"|[^;]+);', body)))
    V, L, S, C, T = (blocks[k] for k in ('vertex', 'linedef', 'sidedef', 'sector', 'thing'))
    place = [(float(v['x']), float(v['y'])) for v in V]

    up = list(range(len(C)))

    def root(n):
        while up[n] != n:
            up[n] = up[up[n]]
            n = up[n]
        return n
    sector = lambda l, side: int(S[int(l[side])]['sector'])
    for l in L:
        if 'sideback' in l:
            up[root(sector(l, 'sidefront'))] = root(sector(l, 'sideback'))
    count = collections.Counter(root(sector(l, 'sidefront')) for l in L)
    number = {c: i for i, (c, _) in enumerate(count.most_common())}
    area = lambda l: number[root(sector(l, 'sidefront'))]
    if a.list:
        for c, n in count.most_common(70):
            print(number[c], n, 'lines')
        return
    want = {int(n) for n in a.areas.split(',')}
    lines = [l for l in L if area(l) in want]

    # what is above their open ceilings: Sector_SetPortal(tag, 0, 1), on a line there (arg3 0) and on the same line of the upper part (arg3 1)
    opens = [l for l in L if l.get('special') == '57' and l.get('arg1', '0') == '0' and l.get('arg2', '0') == '1']
    moved = {}
    for l in opens:
        if l.get('arg3', '0') != '0' or area(l) not in want:
            continue
        for m in opens:
            if m.get('arg3', '0') == '1' and m['arg0'] == l['arg0'] and area(m) not in want:
                above = [k for k in L if area(k) == area(m)]
                points = {int(k[e]) for k in above for e in ('v1', 'v2')}
                (x, y), (x1, y1) = place[int(l['v1'])], place[int(m['v1'])]
                top = max(place[int(k[e])][1] for k in lines for e in ('v1', 'v2'))
                up_by = -(-(top + 64 - min(place[n][1] for n in points) + y1 - y) // 64) * 64
                for n in points:
                    moved[n] = place[n][0] + x - x1, place[n][1] + y - y1 + up_by
                print(f'above the ceilings with number {l["arg0"]}: area {area(m)}, {len(above)} lines, {up_by:.0f} units further')
                extra = above
                break
        else:
            continue
        break
    else:
        extra = []

    def inside(x, y):
        """Whether a point is in one of the areas: the side of the nearest line to its east."""
        best = None
        for l in lines:
            (ax, ay), (bx, by) = place[int(l['v1'])], place[int(l['v2'])]
            if (ay > y) != (by > y):
                at = ax + (y - ay) / (by - ay) * (bx - ax)
                if at > x and (best is None or at < best[0]):
                    best = at, ('sidefront' if by < ay else 'sideback') in l
        return bool(best and best[1])
    things = [t for t in T if inside(float(t['x']), float(t['y']))]
    lines += extra

    out, numbers = [], {k: {} for k in ('vertex', 'sidedef', 'sector')}
    new = lambda kind, n: str(numbers[kind].setdefault(int(n), len(numbers[kind])))
    write = lambda kind, b: out.append(kind + '\n{\n' + ''.join(f'{k} = {v};\n' for k, v in b.items()) + '}\n')
    ids = {l['id'] for l in lines if 'id' in l}
    lost = collections.Counter()
    sides = []
    for l in lines:
        l = dict(l, v1=new('vertex', l['v1']), v2=new('vertex', l['v2']))
        if l.get('special') == '156' and l.get('arg0') not in ids:
            lost['portals that lead to another area'] += 1
        for k in 'sidefront', 'sideback':
            if k in l:
                s = S[int(l[k])]
                l[k] = new('sidedef', l[k])
                sides.append(dict(s, sector=new('sector', s['sector'])))
        write('linedef', l)
    for s in sides:
        write('sidedef', s)
    for n in numbers['vertex']:
        write('vertex', dict(x=moved[n][0], y=moved[n][1]) if n in moved else V[n])
    for n in numbers['sector']:
        write('sector', C[n])
    for t in things:
        write('thing', t)

    names = {v.strip('"').upper() for b in sides + [C[n] for n in numbers['sector']] for k, v in b.items() if k.startswith('texture')}
    scale = {}
    for name, body in re.findall(r'(?im)^\s*(?:wall)?texture\s+"?([^",\s]+)"?[^{]*\{(.*?)\n\}', z.read('TEXTURES.txt').decode('latin1'), re.S):
        f = dict((k.lower(), float(v)) for k, v in re.findall(r'(?i)([xy]scale)\s+([\d.]+)', body))
        scale[name.upper()] = f.get('xscale', 1), f.get('yscale', 1)
    walls, flats = [], []
    for i in z.infolist():
        folder, _, name = i.filename.partition('/')
        name = name.split('.')[0].upper()
        if folder not in ('TEXTURES', 'FLATS') or name not in names:
            continue
        b = z.read(i)
        if folder == 'FLATS' and len(b) == 4096:
            flats.append((name, b))
            continue
        if b[:4] != b'\x89PNG':
            lost['own pictures that are not PNG: ' + name] += 1
            continue
        im = Image.open(io.BytesIO(b), formats=['PNG']).convert('RGBA')
        sx, sy = scale.get(name, (1, 1))
        w, h = max(1, round(im.width / sx)), max(1, round(im.height / sy))
        im = im.resize((w, h), Image.LANCZOS)
        f = io.BytesIO()
        im.save(f, 'PNG')
        walls.append((name, f.getvalue()))
    lumps = [('MAP01', b''), ('TEXTMAP', ''.join(out).encode('latin1')), ('ENDMAP', b''), ('TX_START', b''), *walls, ('TX_END', b''),
             ('F_START', b''), *flats, ('F_END', b'')]
    body, table = b'', b''
    for name, b in lumps:
        table += struct.pack('<ii8s', 12 + len(body), len(b), name.encode())
        body += b
    with open(a.out, 'wb') as f:
        f.write(struct.pack('<4sii', b'PWAD', len(lumps), 12 + len(body)) + body + table)
    print(f'{a.out}: {len(lines)} lines, {len(numbers["sector"])} sectors, {len(things)} things, {len(walls)} own walls, {len(flats)} own flats')
    for k, n in sorted(lost.items()):
        print(f'  {k}: {n}')


if __name__ == '__main__':
    main()
