#!/usr/bin/env python3
"""Turn a map in zdoom's text format (UDMF) into one in Doom's binary format, in a WAD that GbaWadUtil can convert.

    python3 -I tools/udmf_to_iwad.py --map big.wad --base doom1.wad --art freedoom2.wad --out plain.wad [--thing 21006=POB1:79:BSH2 ...]
    zdbsp -R -s 60 -o nodes.wad plain.wad       (github.com/ZDoom/zdbsp)
    GbaWadUtil -in nodes.wad -out converted.wad

The map becomes E1M1 of --base, whose other maps go. Walls and floors come from the map's own WAD, then --base, then --art. Doom keeps wall textures and flats apart
and zdoom does not, so each picture used in the other place is made again as one of those. What the binary format or the engine lacks is changed or left out, and
counted in the report: fractions of a unit, offsets for each part of a side, panned, turned and scaled floors (quarter turns are kept), light for one plane or
side, translucency, mirrors, horizons, transferred heights.
"""
import math
import argparse
import collections
import json
import io
import re
import struct
import sys
from pathlib import Path

MAPLUMPS = ('THINGS', 'LINEDEFS', 'SIDEDEFS', 'VERTEXES', 'SEGS', 'SSECTORS', 'NODES', 'SECTORS', 'REJECT', 'BLOCKMAP')
FLAT_GROUPS = (['FWATER1', 'FWATER2', 'FWATER3', 'FWATER4'], ['NUKAGE1', 'NUKAGE2', 'NUKAGE3'], ['LAVA1', 'LAVA2', 'LAVA3', 'LAVA4'],
               ['BLOOD1', 'BLOOD2', 'BLOOD3'], [f'SLIME0{i}' for i in range(1, 5)], [f'SLIME0{i}' for i in range(5, 9)],
               ['SLIME09', 'SLIME10', 'SLIME11', 'SLIME12'], ['RROCK05', 'RROCK06', 'RROCK07', 'RROCK08'])
report = collections.Counter()


def read_wad(path):
    d = Path(path).read_bytes()
    _, count, at = struct.unpack_from('<4sii', d)
    out = []
    for i in range(count):
        pos, size, name = struct.unpack_from('<ii8s', d, at + 16 * i)
        out.append((name.split(b'\0')[0].decode('latin1').upper(), d[pos:pos + size]))
    return out


def write_wad(path, lumps):
    body, table = b'', []
    for name, b in lumps:
        body += bytes(-len(body) % 4)
        table.append(struct.pack('<ii8s', 12 + len(body), len(b), name.encode()))
        body += b
    body += bytes(-len(body) % 4)
    Path(path).write_bytes(struct.pack('<4sii', b'IWAD', len(lumps), 12 + len(body)) + body + b''.join(table))


class Picture:
    """w x h pixels by row; None is a hole."""
    def __init__(self, w, h, px=None):
        self.w, self.h, self.px = w, h, px or [None] * (w * h)

    def crop(self, w, h):
        """The top left part, repeated if the picture is smaller."""
        return Picture(w, h, [self.px[y % self.h * self.w + x % self.w] for y in range(h) for x in range(w)])

    def turned(self, quarters):
        p = self
        for _ in range(quarters % 4):
            p = Picture(p.h, p.w, [p.px[x * p.w + p.w - 1 - y] for y in range(p.w) for x in range(p.h)])
        return p

    def flat(self, quarters):
        return bytes(c or 0 for c in self.crop(64, 64).turned(quarters).px)

    def patch(self):
        cols, at = b'', []
        for x in range(self.w):
            at.append(8 + 4 * self.w + len(cols))
            y = 0
            while y < self.h:
                run = []
                while y + len(run) < self.h and len(run) < 128 and self.px[(y + len(run)) * self.w + x] is not None:
                    run.append(self.px[(y + len(run)) * self.w + x])
                if run:
                    cols += bytes([y, len(run), 0, *run, 0])
                y += len(run) or 1
            cols += b'\xff'
        return struct.pack(f'<4h{self.w}I', self.w, self.h, 0, 0, *at) + cols


def draw_patch(onto, b, ox, oy):
    w = struct.unpack_from('<h', b)[0]
    if w <= 0 or 8 + 4 * w > len(b):
        report['wall patches that are not one, left out'] += 1
        return
    for x, at in enumerate(struct.unpack_from(f'<{w}I', b, 8)):
        while b[at] != 0xff:
            for k in range(b[at + 1]):
                y = oy + b[at] + k
                if 0 <= x + ox < onto.w and 0 <= y < onto.h:
                    onto.px[y * onto.w + x + ox] = b[at + 3 + k]
            at += b[at + 1] + 4


class Art:
    """The walls and flats of a WAD."""
    def __init__(self, lumps, palette):
        self.lumps, self.walls, self.flats, self.palette = {}, {}, {}, palette
        inside = ''
        for name, b in lumps:
            if name.endswith('_START'):
                inside = name[0] if name[0] in 'FST' else ''
            elif name.endswith('_END'):
                inside = ''
            elif inside == 'F' and len(b) == 4096:
                self.flats[name] = b
            elif inside == 'T':
                self.walls[name] = b
            elif inside != 'S':
                self.lumps[name] = b        # wall patches among them; a flat may have the name of one
        pn = self.lumps.get('PNAMES', b'\0\0\0\0')
        self.patches = [pn[4 + 8 * i:12 + 8 * i].split(b'\0')[0].decode('latin1').upper() for i in range(struct.unpack_from('<i', pn)[0])]
        for lump in 'TEXTURE1', 'TEXTURE2':
            t = self.lumps.get(lump)
            for o in struct.unpack_from(f'<{struct.unpack_from("<i", t)[0]}i', t, 4) if t else ():
                name = t[o:o + 8].split(b'\0')[0].decode('latin1').upper()
                w, h, _, count = struct.unpack_from('<hhih', t, o + 12)
                self.walls.setdefault(name, (w, h, [struct.unpack_from('<3h', t, o + 22 + 10 * k) for k in range(count)]))

    def wall(self, name):
        t = self.walls[name]
        if isinstance(t, bytes):
            if t[:4] == b'\x89PNG':
                return self.png(t)
            p = Picture(*struct.unpack_from('<hh', t))      # a picture as Doom has them
            draw_patch(p, t, 0, 0)
            return p
        p = Picture(t[0], t[1])
        for x, y, n in t[2]:
            if self.patches[n] in self.lumps:
                draw_patch(p, self.lumps[self.patches[n]], x, y)
        return p

    def png(self, b):
        from PIL import Image
        im = Image.open(io.BytesIO(b), formats=['PNG']).convert('RGBA')
        report[f'own picture {im.width} x {im.height}'] += 1
        near, px = {}, []
        for r, g, bl, a in zip(*[iter(im.tobytes())] * 4):
            if (r, g, bl) not in near:
                near[r, g, bl] = min(range(256), key=lambda i: sum((u - v) ** 2 for u, v in zip((r, g, bl), self.palette[3 * i:3 * i + 3])))
            px.append(near[r, g, bl] if a > 127 else None)
        return Picture(im.width, im.height, px)


def parse(text):
    out = collections.defaultdict(list)
    for kind, body in re.findall(r'(\w+)\s*(?://[^\n]*)?\s*\{([^}]*)\}', text):
        out[kind].append({k: v.strip().strip('"') for k, v in re.findall(r'(\w+)\s*=\s*([^;]*);', body)})
    return out


# The actions of zdoom that the engine does (p_zdoom.c), and those whose first argument is the number of sectors
ACTIONS = {12, 20, 21, 22, 23, 35, 36, 37, 40, 41, 47, 62, 66, 67, 71, 80, 113, 127, 132, 193, 194, 198, 238, 243}
PLANES = ACTIONS - {71, 80, 127, 132, 243}
DOOM_KEYS = {'BlueCard': 0, 'YellowCard': 1, 'RedCard': 2, 'BlueSkull': 3, 'YellowSkull': 4, 'RedSkull': 5}     # card_t
DOOM_LOCKS = {1: 'RedCard', 2: 'BlueCard', 3: 'YellowCard', 4: 'RedSkull', 5: 'BlueSkull', 6: 'YellowSkull'}    # zdoom's own LOCKDEFS
WATCHED = {'9998', '9999'}      # things whose action is for who enters their sector (9998) or stands on its floor (9999)


def stepped_slopes(m):
    """Slopes (Plane_Align) that decide where one can go become flat steps: a ceiling that one can stand under at its high end only, a ground too high for one step."""
    V, L, S, C = (m[k] for k in ('vertex', 'linedef', 'sidedef', 'sector'))
    place = lambda v: (number(V[int(v)], 'x'), number(V[int(v)], 'y'))
    known = {place(i): i for i in range(len(V))}
    def vertex(p):
        if p not in known:
            known[p] = len(V)
            V.append({'x': str(p[0]), 'y': str(p[1])})
        return str(known[p])
    slopes, planes = {}, {}
    sector = lambda l, k: int(S[int(l[k])]['sector'])
    corners = collections.defaultdict(set)
    for l in L:
        for k in ('sidefront', 'sideback'):
            if k in l:
                corners[sector(l, k)] |= {place(l['v1']), place(l['v2'])}
    def signed(a, b, p):
        return ((p[0] - a[0]) * (b[1] - a[1]) - (p[1] - a[1]) * (b[0] - a[0])) / math.dist(a, b)
    for l in L:
        for arg, plane in ('arg1', 'heightceiling'), ('arg0', 'heightfloor'):
            way = int(number(l, arg))
            if l.get('special') == '181' and way in (1, 2) and 'sideback' in l:
                own, other = (sector(l, k) for k in (('sidefront', 'sideback') if way == 1 else ('sideback', 'sidefront')))
                floor, low, high = number(C[own], 'heightfloor'), number(C[own], plane), number(C[other], plane)
                a, b = place(l['v1']), place(l['v2'])
                if signed(a, b, max(corners[own], key=lambda p: abs(signed(a, b, p)))) < 0:
                    a, b = b, a
                far = max(signed(a, b, p) for p in corners[own])
                planes.setdefault((own, plane), (a, b, low, high, far))
                if plane == 'heightceiling' and low - floor < 56 <= high - floor:
                    slopes.setdefault(own, (a, b, low, high, plane, 8, far))
                elif plane == 'heightfloor' and abs(high - low) > 24:
                    slopes.setdefault(own, (a, b, low, high, plane, math.ceil(abs(high - low) / 16), far))
    named = {}
    for n, c in enumerate(C):
        for i in [c.get('id', '0')] + c.get('moreids', '').strip('"').split():
            named.setdefault(i, n)
    copies = []                                 # Plane_Copy: a sector has the ceiling of another
    for l in L:
        if l.get('special') == '118':
            for arg, k in ('arg1', 'sidefront'), ('arg3', 'sideback'):
                if k in l and l.get(arg, '0') in named and l.get(arg, '0') != '0':
                    copies.append((sector(l, k), named[l[arg]]))
            if 'sideback' in l and int(number(l, 'arg4')) & 12:
                pair = sector(l, 'sideback'), sector(l, 'sidefront')
                copies.append(pair if int(number(l, 'arg4')) & 4 else pair[::-1])
    for _ in range(4):
        for n, source in copies:
            if (source, 'heightceiling') in planes and (n, 'heightceiling') not in planes:
                a, b, low, high, far = planes[n, 'heightceiling'] = planes[source, 'heightceiling']
                floor, nearest = number(C[n], 'heightfloor'), min(signed(a, b, p) for p in corners[n])
                if number(C[n], 'heightceiling') - floor < 56 <= high - (high - low) * nearest / far - floor:
                    slopes.setdefault(n, (a, b, low, high, 'heightceiling', 8, far))
                    report['ceilings with the slope of another'] += 1
    around = lambda n: [(l, k) for l in L for k in ('sidefront', 'sideback') if k in l and int(S[int(l[k])]['sector']) == n]
    for n, (a, b, low, high, plane, steps, far) in slopes.items():
        length = math.dist(a, b)
        away = lambda p: signed(a, b, p)
        along = lambda p: ((p[0] - a[0]) * (b[0] - a[0]) + (p[1] - a[1]) * (b[1] - a[1])) / length
        if plane == 'heightfloor' and far < abs(high - low):       # too steep to walk on
            continue
        least, most = (f(away(place(l[v])) for l, _ in around(n) for v in ('v1', 'v2')) for f in (min, max))
        first = max(0, math.floor(least * steps / far + .01)) if least > 0 else -math.ceil(-least * steps / far - .01)
        cuts = [c for c in (round(far * k / steps) for k in range(first + 1, math.ceil(most * steps / far) + 1)) if least + .5 < c < most - .5]
        first = sum(round(far * k / steps) <= least + .5 for k in range(first + 1, first + 3)) + first
        for l in {id(l): l for l, _ in around(n)}.values():
            p, q = place(l['v1']), place(l['v2'])
            at = sorted((c for c in cuts if min(away(p), away(q)) < c < max(away(p), away(q))), reverse=away(p) > away(q))
            points = [p, *(tuple(round(p[i] + (q[i] - p[i]) * (c - away(p)) / (away(q) - away(p)), 3) for i in (0, 1)) for c in at), q]
            whole = {k: dict(S[int(l[k])]) for k in ('sidefront', 'sideback') if k in l}
            for i, (start, end) in enumerate(zip(points, points[1:])):
                piece = dict(l) if i else l
                for k, side in whole.items():
                    s = {**side, 'offsetx': str(number(side, 'offsetx') + (math.dist(p, start) if k == 'sidefront' else math.dist(q, end)))}
                    if i:
                        S.append(s)
                        piece[k] = str(len(S) - 1)
                    else:
                        S[int(l[k])] = s
                piece['v1'], piece['v2'] = vertex(start), vertex(end)
                if i:
                    L.append(piece)
        edge = [(place(l['v1']), place(l['v2'])) for l, _ in around(n)]
        def inside(p):
            return sum((s[1] > p[1]) != (e[1] > p[1]) and p[0] < s[0] + (p[1] - s[1]) / (e[1] - s[1]) * (e[0] - s[0]) for s, e in edge) % 2 == 1
        strips = [n]
        for k in range(len(cuts)):
            C.append(dict(C[n]))
            strips.append(len(C) - 1)
        for k, number_of in enumerate(strips):
            C[number_of][plane] = str(round(high - (high - low) * (first + k + .5) / steps))
        strip = lambda p: strips[sum(away(p) > c for c in cuts)]
        for l, k in around(n):
            p, q = place(l['v1']), place(l['v2'])
            if k == 'sideback':
                p, q = q, p
            d = math.dist(p, q)
            S[int(l[k])]['sector'] = str(strip(((p[0] + q[0]) / 2 + (q[1] - p[1]) / d * .1, (p[1] + q[1]) / 2 - (q[0] - p[0]) / d * .1)))
        joined = {frozenset(e) for e in edge}
        for c in cuts:
            row = sorted({p for e in edge for p in e if abs(away(p) - c) < .01}, key=along)
            for p, q in zip(row, row[1:]):
                middle = ((p[0] + q[0]) / 2 + .0007, (p[1] + q[1]) / 2 + .0007)
                if frozenset((p, q)) not in joined and inside(middle):
                    d = math.dist(p, q)
                    right = (middle[0] + (q[1] - p[1]) / d * .1, middle[1] - (q[0] - p[0]) / d * .1)
                    left = (2 * middle[0] - right[0], 2 * middle[1] - right[1])
                    S.extend({'sector': str(strip(x))} for x in (right, left))
                    L.append({'v1': vertex(p), 'v2': vertex(q), 'sidefront': str(len(S) - 2), 'sideback': str(len(S) - 1), 'twosided': 'true'})
        report[f'sloped {plane[6:]}s made of steps'] += 1


def headroom(m):
    """Between two slopes that are flat here, one's floor may leave too little under the other's ceiling: that ceiling goes up to what a player needs."""
    S, C = m['sidedef'], m['sector']
    for l in m['linedef']:
        if l.get('special') in ('118', '181') and 'sideback' in l and l.get('blocking') != 'true':
            both = [C[int(S[int(l[k])]['sector'])] for k in ('sidefront', 'sideback')]
            floor = max(number(c, 'heightfloor') for c in both)
            low = min(both, key=lambda c: number(c, 'heightceiling'))
            if 40 <= number(low, 'heightceiling') - floor < 56 <= min(number(c, 'heightceiling') - number(c, 'heightfloor') for c in both):
                low['heightceiling'] = str(floor + 56)
                report['ceilings higher where two slopes meet'] += 1


def cut_where_they_part(lines):
    """Lines that are on the same place for a part of their length only are cut there, so that without_slivers() can join what they share."""
    along = collections.defaultdict(list)
    for l in lines:
        (ax, ay), (bx, by) = l[:2]
        dx, dy = bx - ax, by - ay
        n = math.gcd(dx, dy)
        if n:
            dx, dy = max((dx // n, dy // n), (-dx // n, -dy // n))
            along[dx, dy, ax * dy - ay * dx].append((*sorted((ax * dx + ay * dy, bx * dx + by * dy)), l))
    out = []
    for (dx, dy, _), group in along.items():
        for low, high, l in group:
            cuts = {t for a, b, other in group if other is not l and a < high and low < b for t in (a, b) if low < t < high} if l[3] in (0, 114, 309) else ()
            place = {t: p for a, b, other in group for t, p in zip(sorted((a, b)), sorted(other[:2], key=lambda p: p[0] * dx + p[1] * dy))}
            points = [l[0], *(place[t] for t in sorted(cuts, reverse=l[0][0] * dx + l[0][1] * dy > low)), l[1]]
            for p, q in zip(points, points[1:]):
                sides = [list(s) for s in l[5:]]
                for s, start, here in zip(sides, l[:2], (p, q)):    # a side's picture starts at its own left end
                    s[0] += round(math.dist(start, here))
                out.append([p, q, *l[2:5], *sides])
            report['cuts where lines on the same place part'] += len(cuts)
    return out


def without_slivers(lines, sectors):
    """Two lines on the same place, that were less than a unit apart, become one between the sectors on their far sides: the engine may draw the wrong one of them."""
    at = collections.defaultdict(list)
    for l in lines:
        at[frozenset(l[:2])].append(l)
    gone = set()
    ends = lambda l: [s[5] for s in l[5:]]
    tags = lambda *some, but=None: {n for k in some if k != but for n in (sectors[k].get('id', '0') + ' ' + sectors[k].get('moreids', '').strip('"')).split()} - {'0'}
    todo = [group for group in at.values() if len(group) > 1]
    while todo:
        group = todo.pop()
        pair = next(((a, b, thin) for i, a in enumerate(group) for b in group[i + 1:] for thin in set(ends(a)) & set(ends(b))
                     if not (a[3] and b[3]) and {a[3], b[3]} <= {0, 114, 309} and max(len(a), len(b)) == 7 and set(ends(a)) != set(ends(b))
                     and not (tags(thin) - tags(*ends(a), *ends(b), but=thin) and not (a[3] or b[3]))), None)     # one that something moves stays
        if not pair:
            continue
        a, b, thin = pair
        seen = lambda l: next((k for k in range(5, len(l)) if l[k][5] != thin), None)
        action = a[3:5] if a[3] else b[3:5]
        used_from = [tuple(v) for v in (a if a[3] else b)[:2]] if action[0] else None    # a line is used from its front: the new one faces as this one did
        if seen(a) is None:
            a, b = b, a
        near, far = seen(a), seen(b)        # the sides that one can stand at
        if near is None:
            continue
        group.remove(b)
        todo.append(group)
        if far is None and len(b) == 7:     # inside the gap: nothing is behind it
            a[3:5] = action
            for s, seen_through in zip(a[5:], b[5:] if len(a) == 7 else []):
                if s[4] == '-':
                    s[4] = seen_through[4]
            if len(a) == 7 and used_from == [tuple(v) for v in a[1::-1]]:
                a[:] = [a[1], a[0], *a[2:5], a[6], a[5]]
            gone.add(id(b))
            report['lines on the same place that became one'] += 1
            continue
        height = lambda n: [number(sectors[n], 'height' + plane) for plane in ('floor', 'ceiling')]
        def joined(l, k, other):
            """The side k of l, with what shows of the line behind it: of each part, the picture of the taller piece."""
            s, behind = list(l[k]), next((x for x in other[5:] if x[5] == thin), None)
            here, mid = height(s[5]), height(thin)
            past = next((height(x[5]) for x in other[5:] if x[5] != thin), None)
            if past is None:                # a wall behind the gap
                s[4] = behind[4] if behind[4] != '-' else s[2] if s[2] != '-' else s[3]
                if behind[4] != '-':
                    s[0:2] = behind[0:2]
                return s
            for part, first, second in ((2, here[1] - mid[1], min(here[1], mid[1]) - past[1]), (3, mid[0] - here[0], past[0] - max(here[0], mid[0]))):
                if behind[part] != '-' and (s[part] == '-' or second > max(first, 0)):
                    s[part] = behind[part]
                    if part == 2 or s[2] == '-':
                        s[0:2] = behind[0:2]
            if s[4] == '-' and behind[4] != '-':
                s[4] = behind[4]
            return s
        new = [joined(a, near, b)] + ([joined(b, far, a)] if far is not None else [])
        p, q = a[:2] if near == 5 else a[1::-1]
        if len(new) == 2 and used_from == [tuple(q), tuple(p)]:
            p, q, new = q, p, new[::-1]
        a[:] = [p, q, (a[2] | b[2]) & ~4 | 4 * (len(new) == 2), *action, *new]
        gone.add(id(b))
        report['lines on the same place that became one'] += 1
    return [l for l in lines if id(l) not in gone]


class Scripts:
    """The lumps ZMAPn and ZGLOBAL for p_zdoom.c, which has their layout."""
    def __init__(self, lumps):
        self.code = lumps['BEHAVIOR']
        info = json.loads(lumps['ZINFO'])
        self.said = set(re.findall(rb'\d+', re.sub(rb'//[^\n]*', b'', lumps['SCRIPTS'])))
        self.said = {n.decode() for n in self.said} - {'0'}         # any number in the scripts may be one of a line, a sector or a thing
        self.bit = dict(DOOM_KEYS)
        for name in info['keys']:
            self.bit.setdefault(name, len(self.bit))
        self.item = {n: self.bit[name] + 1 for name, n in info['keys'].items()}
        self.locks = {**{n: [name] for n, name in DOOM_LOCKS.items()}, **{int(n): names for n, names in info['locks'].items()}}
        self.numbers = info['numbers']
        self.ways = set(info.get('ways', ()))          # where the teleporters of the whole map lead
        self.messages = {int(n): m for n, m in info.get('messages', {}).items()}
        self.maps, self.spots = [], []

    def begin(self, lines, things):
        self.lines, self.things, self.sets = [], [], {}
        self.moved = self.said | {b['arg0'] for b in lines + things if int(b.get('special', 0)) in PLANES and 'arg0' in b}

    def sector(self, s, watched):
        """The one number of a sector: with several that something asks for, or an action when one enters, a new one that stands for them."""
        own = [s.get('id', '0')] + s.get('moreids', '').strip('"').split()
        ids = tuple(dict.fromkeys(i for i in own if i in self.moved))
        if len(ids) < 2 and watched is None:
            return int(ids[0] if ids else own[0])
        return self.sets.setdefault((ids, watched), 30000 + len(self.sets))

    def line(self, l):
        """Its record, or None if nothing can be done with it."""
        special, own = int(l.get('special', 0)), l.get('id', '0')
        if special not in ACTIONS:
            special = 0
        if not special and own not in self.said:
            return None
        how = sum(bit for bit, k in ((1, 'playercross'), (2, 'playeruse'), (4, 'repeatspecial')) if l.get(k) == 'true')
        self.lines.append(struct.pack('<HBBH5h', int(own), special, int(l.get('locknumber', 0)), how, *(int(l.get(f'arg{i}', 0)) for i in range(5))))
        return len(self.lines)          # from 1: a line that one crosses does nothing with a tag of 0

    def end(self, things, ways):
        n = len(self.maps) + 1
        for i, t in enumerate(things):
            own, special = int(t.get('id', 0)), int(t.get('special', 0))
            if special not in ACTIONS:
                special = 0
            item = self.item.get(int(t['type']), 0)
            if own or special or item:
                self.things.append(struct.pack('<HHBB5h', i, own, special, item, *(int(float(t.get(f'arg{k}', 0))) for k in range(5))))
            if str(own) in self.said | self.ways | ways:
                self.spots.append(struct.pack('<Hhhhhh', own, n, round(number(t, 'x')), round(number(t, 'y')), int(number(t, 'angle')) % 360, 0))
        same = b''.join(struct.pack('<HH', int(i), tag) for (ids, _), tag in self.sets.items() for i in ids)
        self.maps.append(struct.pack('<4H', len(self.lines), len(self.things), len(same) // 4, 0) + b''.join(self.lines + self.things) + same)

    def lumps(self):
        locks = b''.join(struct.pack('<II', n, sum(1 << self.bit[k] for k in names if k in self.bit)) for n, names in sorted(self.locks.items()))
        counts = b''.join(struct.pack('<HH', int(n), c) for n, c in self.numbers.items() if n in self.said)
        spots = b''.join(self.spots)
        said = b''.join(bytes([self.item[k]]) + v.encode('latin1') + b'\0' for k, v in self.messages.items() if k in self.item)
        return [('BEHAVIOR', self.code), ('ZGLOBAL', struct.pack('<4H', len(locks) // 8, len(spots) // 12, len(counts) // 4, len(said)) + locks + spots + counts + said),
                *((f'ZMAP{i + 1}', b) for i, b in enumerate(self.maps))]


def simpler(lines, sectors):
    """The same map with fewer lines: without those that nobody can see or touch, and with straight runs in one piece."""
    same = list(range(len(sectors)))

    def root(n):
        while same[n] != n:
            same[n] = same[same[n]]
            n = same[n]
        return n
    left = []
    for l in lines:
        if len(l) == 7 and not l[3] and not l[4] and not l[2] & 3 and l[5][4] == l[6][4] == '-':
            f, b = l[5][5], l[6][5]
            if f == b or sectors[f] == sectors[b] and sectors[f][24:] == b'\0\0':
                same[root(f)] = root(b)
                report['lines between equal sectors left out'] += 1
                continue
        left.append(l)
    use = sorted({root(s[5]) for l in left for s in l[5:]})
    index = {n: i for i, n in enumerate(use)}
    for l in left:
        for s in l[5:]:
            s[5] = index[root(s[5])]

    at = collections.defaultdict(list)
    for l in left:
        at[l[0]].append(l)
        at[l[1]].append(l)
    gone = set()
    for v in list(at):
        two = at[v]
        if len(two) != 2 or two[0] is two[1]:
            continue
        a, b = two if two[0][1] == v else two[::-1]
        if a[1] != v or b[0] != v or a[2:5] != b[2:5] or len(a) != len(b):
            continue
        ax, ay, bx, by = v[0] - a[0][0], v[1] - a[0][1], b[1][0] - v[0], b[1][1] - v[1]
        if ax * by != ay * bx or ax * bx + ay * by <= 0:
            continue
        la, lb = (ax * ax + ay * ay) ** .5, (bx * bx + by * by) ** .5
        textured = lambda s: s[2:5] != ['-'] * 3
        if a[5][1:] != b[5][1:] or textured(a[5]) and round(b[5][0] - a[5][0] - la) % 64:
            continue
        if len(a) == 7 and (a[6][1:] != b[6][1:] or textured(a[6]) and round(a[6][0] - b[6][0] - lb) % 64):
            continue
        a[1] = b[1]             # a takes b's part
        if len(a) == 7:
            a[6][0] = b[6][0]
        at[b[1]] = [a if l is b else l for l in at[b[1]]]
        gone.add(id(b))
        report['lines joined to the one before'] += 1
    return [l for l in left if id(l) not in gone], [sectors[n] for n in use]


def numbered(sector):
    return number(sector, 'id') or 'moreids' in sector


def number(block, key, default=0):
    return float(block.get(key, default))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--map', action='append', required=True, help='given again: E1M2 and so on')
    for name in 'base', 'out':
        ap.add_argument('--' + name, required=True)
    ap.add_argument('--art', action='append', default=[], help='a WAD with more walls and flats; may be given again')
    ap.add_argument('--thing', action='append', default=[], help='FROM=SPRITE:TO:OWN: things of type FROM become TO, whose sprite SPRITE gets the picture OWN. FROM=TO: they only become TO')
    ap.add_argument('--game', help='the WAD of the game that the map is for (doom2.wad): walls, flats, sky, sprites, sounds, menus and status bar are its; the base, which has '
                    'the names of the maps, gives only what this one lacks')
    ap.add_argument('--clear', type=float, default=0.5, help='two-sided middles with a lower alpha are left out, the others are opaque')
    ap.add_argument('--shortest', type=float, default=0, help='join the ends of lines shorter than this')
    a = ap.parse_args()

    own, base = [read_wad(m) for m in a.map], read_wad(a.base)
    palette = dict(base)['PLAYPAL'][:768]
    game = read_wad(a.game) if a.game else []
    of_base = Art(base, palette)
    arts = [*(Art(w, palette) for w in own), *([Art(game, palette)] if game else []), of_base, *(Art(read_wad(w), palette) for w in a.art)]

    # ---- pictures, made when first asked for
    walls, flats, missing, cache = {}, {}, [], {}

    def find(name):
        """(picture, whether a wall texture)"""
        if name not in cache:
            for x in arts:
                if name in x.walls:
                    p = x.wall(name)
                    if x not in arts[:len(own)] and sum(c is not None for c in p.px) * 16 < len(p.px):
                        continue        # an old Freedoom has patches of one pixel for those not drawn yet
                    cache[name] = p, True
                    break
                if name in x.flats:
                    cache[name] = Picture(64, 64, list(x.flats[name])), False
                    break
            else:
                missing.append(name)
                cache[name] = Picture(64, 64, [104 + ((x ^ y) >> 5 & 1) * 3 for y in range(64) for x in range(64)]), False
        return cache[name]

    def wall(name, masked):
        name = name.upper()
        if name in ('', '-'):
            return '-'
        p, _ = find(name)
        key = name, masked and p.h < 128
        if key not in walls:
            if p.h > 128:
                report[f'wall {name} cut from {p.h} rows to 128'] += 1
            if p.h < 128 and not masked and 128 % p.h:
                report[f'wall {name}, {p.h} rows, repeats at 128'] += 1
            height = min(p.h, 128) if key[1] else 128
            walls[key] = f'X{len(walls):04}', p.crop(p.w, height)
        return walls[key][0]

    def flat(name, turn):
        name = name.upper()
        if name == 'F_SKY1':
            return name
        quarters = round(turn / 90) % 4
        if turn % 90:
            report['planes turned by other than a quarter'] += 1
            quarters = 0
        raw = next((x.flats[name] for x in arts if name in x.flats), None)
        if raw and not quarters:
            flats[name] = raw
            return name
        key = name, quarters
        if key not in flats:
            flats[key] = f'Y{len(flats):04}', (Picture(64, 64, list(raw)) if raw else find(name)[0]).flat(quarters)
        return flats[key][0]

    def level(m):
        """The lumps of a map, and its size."""
        stepped_slopes(m)
        headroom(m)
        V, L, S, C, T = (m[k] for k in ('vertex', 'linedef', 'sidedef', 'sector', 'thing'))
        inside = {}
        if scripts:
            scripts.begin(L, T)
            ends = [((number(V[int(l['v1'])], 'x'), number(V[int(l['v1'])], 'y')), (number(V[int(l['v2'])], 'x'), number(V[int(l['v2'])], 'y')), l) for l in L]
            for n, t in enumerate(T):
                if t['type'] in WATCHED and int(t.get('special', 0)) in ACTIONS:
                    x, y = number(t, 'x'), number(t, 'y')       # the nearest line to the east has its sector on this side
                    _, down, l = min(((ax + (y - ay) / (by - ay) * (bx - ax), by < ay, l) for (ax, ay), (bx, by), l in ends
                                      if (ay > y) != (by > y) and ax + (y - ay) / (by - ay) * (bx - ax) > x), key=lambda e: e[0])
                    inside[int(S[int(l['sidefront' if down else 'sideback'])]['sector'])] = n

        # ---- vertices: whole units, equal ones joined
        place = [(round(number(v, 'x')), round(number(v, 'y'))) for v in V]
        joined = {}
        uses, hung = collections.defaultdict(list), []          # a picture that hangs just in front of a wall stays in front of it
        for l in L:
            free = 'sideback' in l and S[int(l['sidefront'])]['sector'] == S[int(l['sideback'])]['sector']
            shown = [k for k in ('sidefront', 'sideback') if k in l and S[int(l[k])].get('texturemiddle', '-') != '-']
            for e in 'v1', 'v2':
                uses[int(l[e])].append(free and len(shown) == 1)
            if free and len(shown) == 1:
                hung.append((l, 1 if shown[0] == 'sidefront' else -1))
        for l, towards in hung:
            p, q = int(l['v1']), int(l['v2'])
            if len(uses[p]) == len(uses[q]) == 1:
                (ax, ay), (bx, by) = ((number(V[n], 'x'), number(V[n], 'y')) for n in (p, q))
                for n, x, y in (p, ax, ay), (q, bx, by):
                    step = lambda v, d: math.ceil(v) if d > 0 else math.floor(v) if d < 0 else round(v)
                    place[n] = step(x, (by - ay) * towards), step(y, (ax - bx) * towards)

        def root(p):
            while p in joined:
                p = joined[p]
            return p
        if a.shortest:
            for l in L:
                p, q = (root(place[int(l[k])]) for k in ('v1', 'v2'))
                if p != q and (p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2 < a.shortest ** 2:
                    joined[q] = p
        points, lines = {}, []
        sectors_of = lambda l: [int(S[int(l[k])]['sector']) for k in ('sidefront', 'sideback') if k in l]
        for l in L:
            p, q = (root(place[int(l[k])]) for k in ('v1', 'v2'))
            if p == q:
                report['lines of no length left out'] += 1
                continue
            lines.append((l, p, q))
        doubles = collections.Counter(frozenset((p, q)) for _, p, q in lines)
        report['lines on top of another'] = sum(n - 1 for n in doubles.values())

        # ---- sides
        def side(_, l, front):
            block = S[int(l['sidefront' if front else 'sideback'])]
            here = C[int(block['sector'])]
            there = C[int(S[int(l['sideback' if front else 'sidefront'])]['sector'])] if 'sideback' in l else None
            hf, hc = number(here, 'heightfloor'), number(here, 'heightceiling')
            size = {}
            if there is None:
                size['mid'] = 0 if l.get('special') == '9' else hc - hf
            else:
                of, oc = number(there, 'heightfloor'), number(there, 'heightceiling')
                sky = here['textureceiling'].upper() == there['textureceiling'].upper() == 'F_SKY1'
                size = {'top': 0 if sky else hc - oc, 'bottom': of - hf, 'mid': min(hc, oc) - max(hf, of)}
            names, offsets = {}, {}
            for part, key in (('top', 'texturetop'), ('bottom', 'texturebottom'), ('mid', 'texturemiddle')):
                name = block.get(key, '-')
                if part == 'mid' and there is not None and name != '-' and number(l, 'alpha', 1) < 1:
                    clear = number(l, 'alpha', 1) < a.clear
                    report['translucent sides ' + ('left out' if clear else 'made opaque')] += 1
                    name = '-' if clear else name
                names[part] = name.upper() or '-'
                offsets[part] = tuple(round(number(block, f'offset{c}') + number(block, f'offset{c}_{part}')) for c in 'xy')
                if names[part] == '-' and part != 'mid' and there and size.get(part, 0) > 0:
                    # A step without a wall: a slope that is not here, or zdoom's own filling. The engine would draw nothing, so the plane's picture goes there.
                    filling = there['texturefloor' if part == 'bottom' else 'textureceiling'].upper()
                    if filling != 'F_SKY1':
                        names[part] = filling
                        report['steps without a wall, given the plane\'s picture'] += 1
                if l.get('special') == '9' and there is None:
                    names[part] = '-'
                if names[part] == '-':
                    size[part] = 0
                elif size.get(part, 0) <= 0 and not numbered(here) and not (there and numbered(there)):
                    names[part] = '-'       # never seen: neither sector moves
            seen = [p for p in ('mid', 'top', 'bottom') if size.get(p, 0) > 0]
            best = max(seen, key=lambda p: size[p], default=None) or next((p for p in names if names[p] != '-'), 'mid')
            if len({offsets[p] for p in seen}) > 1:
                report['sides whose parts had different offsets'] += 1
            if 'light' in block:
                report['sides with their own light'] += 1
            x, y = offsets[best] if any(n != '-' for n in names.values()) else (0, 0)
            x = (x + 32768) % 65536 - 32768
            return [x, y, names['top'], names['bottom'], names['mid'], int(block['sector'])]

        # ---- lines
        used = {int(number(s, 'id')) for s in C}
        pair, next_tag = {}, max(used | {20000}) + 1
        for l in L:             # line to line teleporters: Doom's have one number for both ends
            if l.get('special') == '215':
                ends = frozenset((l.get('id'), l.get('arg1')))
                if ends not in pair:
                    pair[ends], next_tag = next_tag, next_tag + 1
        portal, ends, oneway = {}, collections.Counter(), {}
        for l in L:
            if l.get('special') == '156' and 'sideback' in l and l.get('arg2', '0') != '0':
                ends[tuple(sorted((l.get('id', '0'), l.get('arg0', '0'))))] += 1
        for k, n in ends.items():
            if n == 2:
                portal[k], next_tag = next_tag, next_tag + 1
                continue
            source = next(l for l in L if l.get('special') == '156' and tuple(sorted((l.get('id', '0'), l.get('arg0', '0')))) == k)
            target = [l for l in L if l.get('id') == source.get('arg0', '0') != '0' and 'sideback' in l]
            if len(target) == 1 and 'special' not in target[0]:
                oneway[id(source)] = oneway[id(target[0])] = next_tag
                next_tag += 1
                report['portals that one can only go through one way'] += 1
            else:
                report['portals that are not a pair of lines left out'] += n
        report['portals'] += len(portal)
        upper, opened = {}, set()       # Sector_SetPortal(tag, 0, 1): ceilings open to what is above them, a part of the map that is elsewhere
        for l in L:
            if l.get('special') == '57' and l.get('arg1', '0') == '0' and l.get('arg2', '0') == '1':
                upper.setdefault(l['arg0'], {})[l.get('arg3', '0')] = l
        upper = {k: v for k, v in upper.items() if len(v) == 2}
        if len(upper) > 1:
            sys.exit('more than one upper part')
        opened = set(upper)
        kept = []
        for l, p, q in lines:
            two = 'sideback' in l
            flags = sum(bit for bit, keys in ((1, ('blocking', 'blockeverything')), (2, ('blockmonsters',)), (8, ('dontpegtop',)), (16, ('dontpegbottom',)),
                                              (32, ('secret',)), (128, ('dontdraw',))) if any(l.get(k) == 'true' for k in keys)) | 4 * two
            special, tag = 0, 0
            kind = int(l.get('special', 0))
            arg = [int(number(l, f'arg{i}')) for i in range(5)]
            if 'doomspecial' in l:          # tools/doom_to_udmf.py
                special, tag = int(l['doomspecial']), int(l['doomtag'])
            elif kind == 12:    # Door_Raise(tag, speed, delay): SR, the fast one
                special, tag = 114, arg[0]
            elif kind == 62:    # Plat_DownWaitUpStay(tag, speed, delay): SR, the fast one
                special, tag = 123, arg[0]
                report['lifts that no longer need a key'] += 'locknumber' in l
            elif kind == 243:   # Exit_Normal
                special = 52
            elif kind == 156 and tuple(sorted((l.get('id', '0'), l.get('arg0', '0')))) in portal:     # Line_SetPortal, of two lines that show each other
                special, tag = 244, portal[tuple(sorted((l.get('id', '0'), l.get('arg0', '0'))))]
            elif id(l) in oneway:
                special, tag = 244 if kind else 0, oneway[id(l)]
            elif kind == 57 and l.get('arg0') in opened and any(l is m for m in upper[l['arg0']].values()):     # GBADoom of this fork: 300 here, 301 up there
                special = 300 + arg[3]
            elif kind == 9 and not two:
                special = 302
            elif kind == 194 and 0 < arg[0] < 1024 and arg[2] < 32:     # Ceiling_RaiseInstant(tag, -, eighths)
                special, tag = 308, arg[2] << 10 | arg[0]
            elif kind in range(1303, 1308):  # tools/udmf_areas.py --stairs
                special, tag = kind - 1000, arg[0]
            elif kind == 215:   # Teleport_Line(own number, the other's, reversed): Boom's silent one
                special, tag = 263 if arg[2] else 244, pair[frozenset((l.get('id'), l.get('arg1')))]
            elif kind:
                report[{9: 'Line_Horizon', 182: 'Line_Mirror', 209: 'Transfer_Heights'}.get(kind, f'special {kind}') + ' left out'] += 1
            if scripts and 'doomspecial' not in l and (not special and kind not in (9, 156) or 'locknumber' in l or kind == 194):
                n = scripts.line(l)
                if n is not None:
                    special, tag = 309, n
            kept.append([p, q, flags, special, tag, *(side(None, l, k == 0) for k in range(1 + two))])

        kept = without_slivers(cut_where_they_part(kept), C)

        # ---- sectors and things
        sectors = []
        falls = {k for k, n in inside.items() if T[n]['type'] == '9999'}        # whose bottom leads elsewhere: one falls through such water
        for k, s in enumerate(C):
            names = []
            for plane in 'floor', 'ceiling':
                names.append(flat(s['texture' + plane], number(s, 'rotation' + plane)).encode())
                if number(s, 'xpanning' + plane) % 64 or number(s, 'ypanning' + plane) % 64:
                    report['planes that were shifted'] += 1
                if number(s, 'xscale' + plane, 1) != 1 or number(s, 'yscale' + plane, 1) != 1:
                    report['planes that were scaled'] += 1
                if number(s, 'light' + plane):
                    report['planes with their own light'] += 1
            if opened & {s.get('id'), *s.get('moreids', '').strip('"').split()}:
                names[1] = b'F_UPPER'
                flats['F_UPPER'] = bytes(4096)      # never drawn: the engine knows it by its name
                report['ceilings open to what is above'] += 1
            sectors.append(struct.pack('<hh8s8shHH', int(number(s, 'heightfloor')), int(number(s, 'heightceiling')), *names,
                                   min(255, int(number(s, 'lightlevel', 160))), 0x2000 if s.get('swim') and k not in falls else int(s.get('doomspecial', 0)), scripts.sector(s, inside.get(k)) if scripts else int(number(s, 'id'))))
        kept, sectors = simpler(kept, sectors)
        if scripts:
            scripts.end(T, {t.get('arg0') for t in L + T if t.get('special') == '71'})
        things = b''
        for t in T:
            on = lambda k: t.get(k) == 'true'
            flags = (on('skill1') or on('skill2')) | on('skill3') << 1 | (on('skill4') or on('skill5')) << 2 | on('ambush') << 3 | (not on('single')) << 4
            kind = int(t['type'])
            things += struct.pack('<hhHHH', round(number(t, 'x')), round(number(t, 'y')), int(number(t, 'angle')) % 360, change.get(kind, kind), flags)
        linedefs, sidedefs = b'', []
        for p, q, flags, special, tag, *sides in kept:
            nums = [0xffff, 0xffff]
            for k, (x, y, top, bottom, mid, sector) in enumerate(sides):
                nums[k] = len(sidedefs)
                sidedefs.append(struct.pack('<hh8s8s8sH', x, y, wall(top, False).encode(), wall(bottom, False).encode(), wall(mid, len(sides) == 2).encode(), sector))
            ends = [points.setdefault(v, len(points)) for v in (p, q)]
            linedefs += struct.pack('<7H', *ends, flags, special, tag, *nums)
        sector_count, sectors = len(sectors), b''.join(sectors)
        vertexes = b''.join(struct.pack('<hh', *p) for p in points)
        if max(len(sidedefs), len(linedefs) // 14, len(points)) >= 0xffff:
            sys.exit('too many lines, sides or vertices')
        size = f'{len(points)} vertices, {len(linedefs) // 14} lines, {len(sidedefs)} sides, {sector_count} sectors, {len(T)} things'
        return (things, linedefs, b''.join(sidedefs), vertexes, b'', b'', b'', sectors, b'', b''), size

    change, sprites = {}, []
    for t in a.thing:
        old, new = t.split('=')
        if ':' not in new:
            change[int(old)] = int(new)
            continue
        sprite, to, picture = new.split(':')
        change[int(old)] = int(to)
        sprites += [(sprite + n[4:], b) for n, b in own[0] if n[:4] == picture]
    shown = json.loads(dict(own[0]).get('ZINFO', b'{}')).get('shown', {})      # tools/udmf_areas.py: {type: [the type that it becomes, its sprite]}
    for old, (new, name) in shown.items():
        change[int(old)] = new
        p = arts[0].png(dict(own[0])[name])
        b = p.patch()
        sprites.append((name, struct.pack('<4h', p.w, p.h, p.w // 2, p.h) + b[8:]))
    if a.game:      # its sprites, sounds, menus and status bar in place of the base's
        lumps = dict(game)
        w, h = struct.unpack_from('<hh', lumps['STBAR'])
        if w > 320:             # the newer releases have one for wide screens
            bar, middle = Picture(w, h), Picture(320, h)
            draw_patch(bar, lumps['STBAR'], 0, 0)
            middle.px = [bar.px[y * w + x + (w - 320) // 2] for y in range(h) for x in range(320)]
            lumps['STBAR'] = middle.patch()
        s0, s1 = (next(i for i, (n, _) in enumerate(game) if n == m) for m in ('S_START', 'S_END'))
        i0, i1 = (next(i for i, (n, _) in enumerate(base) if n == m) for m in ('S_START', 'S_END'))
        kept = lambda n: n in MAPLUMPS or n in ('TEXTURE1', 'PNAMES') or n[:2] == 'D_'
        front = [(n, b if kept(n) else lumps.get(n, b)) for n, b in base[:i0]]
        there = {n for n, _ in base}
        base = front + [(n, b) for n, b in game if n[:2] in ('DS', 'DP') and n not in there] + game[s0:s1] + base[i1:]
    scripts = Scripts(dict(own[0])) if 'ZINFO' in dict(own[0]) else None
    levels = [level(parse(dict(o)['TEXTMAP'].decode('latin1'))) for o in own]

    # ---- the WAD: the base without its maps, with these pictures
    out, skip = [], 0
    b = dict(base)
    t0 = b['TEXTURE1']
    old = list(struct.unpack_from(f'<{struct.unpack_from("<i", t0)[0]}i', t0, 4))
    entries = [t0[o:o + 22 + 10 * struct.unpack_from('<h', t0, o + 20)[0]] for o in old]
    pn = b['PNAMES']
    patches = [pn[4 + 8 * i:12 + 8 * i] for i in range(struct.unpack_from('<i', pn)[0])]
    new_patches = []
    for name, p in walls.values():
        entries.append(struct.pack('<8sihhihhhhhh', name.encode(), 0, p.w, p.h, 0, 1, 0, 0, len(patches), 1, 0))
        patches.append(('P' + name).encode().ljust(8, b'\0'))
        new_patches.append(('P' + name, p.patch()))
    if game:                    # the engine asks for the sky by its name
        n, p = next(i for i, e in enumerate(entries) if e[:8].rstrip(b'\0') == b'SKY1'), find('SKY1')[0]
        entries[n] = struct.pack('<8sihhihhhhhh', b'SKY1', 0, p.w, p.h, 0, 1, 0, 0, len(patches), 1, 0)
        patches.append(b'PSKY1\0\0\0')
        new_patches.append(('PSKY1', p.patch()))
    at, offsets = 4 + 4 * len(entries), []
    for e in entries:
        offsets.append(at)
        at += len(e)
    b['TEXTURE1'] = struct.pack(f'<{1 + len(entries)}i', len(entries), *offsets) + b''.join(entries)
    b['PNAMES'] = struct.pack('<i', len(patches)) + b''.join(patches)
    new_flats = [v if isinstance(v, tuple) else (k, v) for k, v in flats.items()]
    for group in FLAT_GROUPS:       # a whole animation, in order
        if any(n in group for n, _ in new_flats):
            new_flats = [f for f in new_flats if f[0] not in group] + [(n, next(x.flats[n] for x in arts if n in x.flats)) for n in group]
    replaced = {n for n, b_ in new_flats if of_base.flats.get(n) != b_}
    for name, data in base:
        if re.fullmatch(r'E\dM\d', name):
            if name == 'E1M1':
                for n, (level_lumps, _) in enumerate(levels):
                    out += [(f'E{n // 9 + 1}M{n % 9 + 1}', b'')] + list(zip(MAPLUMPS, level_lumps))
            skip = 10
            continue
        if skip:
            skip -= 1
            continue
        if name == 'P1_END':
            out += new_patches
        if name == 'S_END':
            out += sprites
        if name == 'F1_END':
            out += [f for f in new_flats if f[0] in replaced]
        if name in of_base.flats and name in replaced:
            continue
        out.append((name, b[name] if name in ('TEXTURE1', 'PNAMES') else data))
    write_wad(a.out, out)
    if scripts:                 # apart: tools/pack_map.py --more
        write_wad(a.out + '.more', scripts.lumps())

    report['wall pictures'], report['flats'] = len(walls), len(new_flats)
    for n, (_, size) in enumerate(levels):
        print(f'part {n + 1}: {size}')
    print('not found, a plain picture instead:', *missing or ['none'])
    for k, n in sorted(report.items()):
        print(f'  {k}: {n}')


if __name__ == '__main__':
    main()
