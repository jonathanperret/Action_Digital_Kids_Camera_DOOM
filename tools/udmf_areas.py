#!/usr/bin/env python3
"""Takes some of the separate areas of a big UDMF map out of a PK3, as a WAD for tools/udmf_to_iwad.py (its --map).

    python3 tools/udmf_areas.py big.pk3 house.wad --list
    python3 tools/udmf_areas.py big.pk3 house.wad --areas 6,22 [--stairs 16:2] [--teleports 18:3] --out part.wad

An area is all that one can reach without a portal, a teleporter or a script. They are numbered from the one with the most lines. An area that
shows above the ceilings of one of them (Sector_SetPortal) comes too, put beside them. The PK3's own pictures come
with the map, at the size at which TEXTURES.txt shows them. (Needs PIL.)

--stairs AREA:MAP: that area is below or above this one (Sector_SetPortal of type 6), and will be map MAP of the same file. The camera has one map in memory at a
time, so both get the whole of the stairs between them, and the game goes from one map to the other in the middle: on lines 1303 here (1304: where one arrives),
which have the same number in both maps.

--teleports AREA:MAP,...: the silent teleporters from line to line (Teleport_Line), and the portals that one can go through (Line_SetPortal), that lead to these areas go to those maps: lines 1305 (1307 if none comes back
there, and 1306 where that one leads).
"""
import argparse
import collections
import io
import json
import math
import re
import struct
import zipfile

from PIL import Image

RISING = 29000          # the numbers of the sectors that become doors
# the gate of the fire house, by sector: there one can jump over it, here nobody can jump and it stands open
OPEN = {28152: -24}
# second floors high above the first, that one walks on: the way round the brutalist house; and in house 2's wing the landing between the door and the stairs, by sector
RAISED = {'224', '225', '226', '227', '228', '289', '290', '291', '292', '499'}
RAISED_SECTORS = {13175, 13193, 13237}
FALL = '1204'           # where falls from the walkways lead
LEFT_OUT = {'21001', '21002', '21003', '21004'}         # a thousand balls: too many for the memory
SHOWN = {'Pop': (30, 'COL1'), 'Milkshake': (31, 'COL2'), 'Ring': (32, 'COL3'), 'TunaCan': (33, 'COL4'), 'Frisbee': (37, 'COL6'), 'Ornament': (48, 'ELEC'), 'Bottle': (47, 'SMIT'),
         'Baseball': (43, 'TRE1'), 'Crayons': (54, 'TRE2'), 'RubberDucky': (28, 'POL2'), 'Medication': (24, 'POL5'), 'Controller': (27, 'POL4'), 'Pumpkin': (25, 'POL1'),
         'Wine': (34, 'CAND'), 'd20': (35, 'CBRA'), 'Puppy': (2028, 'COLU')}      # what one collects: as things of Doom that the map does not have, whose sprites get the pictures


def lumps_of(d):
    _, n, at = struct.unpack_from('<4sii', d)
    for i in range(n):
        p, size, name = struct.unpack_from('<ii8s', d, at + 16 * i)
        yield name.split(b'\0')[0].decode('latin1').upper(), d[p:p + size]


def scripts_and_keys(z, m, things, lines):
    """What tools/udmf_to_iwad.py needs of the whole map: its scripts, which things open which locks, and how many things have each number."""
    if 'BEHAVIOR' not in m:
        return []
    text = lambda name: next((z.read(n).decode('latin1') for n in z.namelist() if n.split('/')[-1].split('.')[0].upper() == name), '')
    kinds = {name: int(n) for name, n in re.findall(r'(?im)^\s*actor\s+(\w+)\s*:\s*key\s+(\d+)', text('DECORATE'))}
    locks = {n: re.findall(r'(?m)^\s*(\w+)\s*$', body) for n, body in re.findall(r'(?is)lock\s+(\d+)\s*\{(.*?)\}', text('LOCKDEFS'))}
    numbers = collections.Counter(t['id'] for t in things if t.get('id', '0') != '0')
    shown, messages, pictures = {}, {}, []
    for name, body in re.findall(r'(?is)actor\s+(\w+)\s*:\s*key\s+\d+\s*\{(.*?States\s*\{.*?)\}', text('DECORATE')):
        says = re.search(r'(?i)PickupMessage\s+"([^"]+)"', body)
        if says:
            messages[kinds[name]] = says[1]
        if name in SHOWN:
            first, letter = re.search(r'(?is)Spawn:\s*(\w{4})\s+(\w)', body).groups()
            by = float((re.search(r'(?i)Scale\s+([\d.]+)', body) or [0, 1])[1])
            im = Image.open(io.BytesIO(z.read(next(n for n in z.namelist() if n.startswith(f'SPRITES/{first}{letter}0')))), formats=['PNG']).convert('RGBA')
            im = im.resize((max(1, round(im.width * by)), max(1, round(im.height * by))), Image.LANCZOS)
            f = io.BytesIO()
            im.save(f, 'PNG')
            kind, sprite = SHOWN[name]
            shown[kinds[name]] = kind, sprite + 'A0'
            pictures.append((sprite + 'A0', f.getvalue()))
    return [*pictures, ('BEHAVIOR', m['BEHAVIOR']), ('SCRIPTS', m.get('SCRIPTS', b'')), ('ZINFO', json.dumps({'keys': kinds, 'locks': locks, 'numbers': numbers, 'shown': shown, 'messages': messages,
                                                                                  'ways': sorted({b['arg0'] for b in things + lines if b.get('special') in ('70', '71') and 'arg0' in b})}).encode())]


def deepen_pockets(L, S, place, lines):
    """zdoom lets one walk through a portal whatever is behind it. Here the player must fit behind the line until they are past it: small pockets get deeper."""
    sector = lambda l, k: int(S[int(l[k])]['sector'])
    around = collections.defaultdict(list)
    for l in lines:
        for k in {sector(l, k) for k in ('sidefront', 'sideback') if k in l}:
            around[k].append(l)
    for l in lines:
        if l.get('special') != '156' or l.get('arg2', '0') == '0' or 'sideback' not in l:
            continue
        a, b = int(l['v1']), int(l['v2'])
        (ax, ay), (bx, by) = place[a], place[b]
        long = ((bx - ax) ** 2 + (by - ay) ** 2) ** .5
        nx, ny = -(by - ay) / long, (bx - ax) / long            # to the left of the line: its back
        pocket = around[sector(l, 'sideback')]
        far = {int(m[e]) for m in pocket for e in ('v1', 'v2')} - {a, b}
        depth = max(((place[v][0] - ax) * nx + (place[v][1] - ay) * ny for v in far), default=99)
        if not 0 < depth < 24:
            continue
        ends = [v for v in far if (place[v][0] - ax) * nx + (place[v][1] - ay) * ny > depth - 1]
        more = 32 - depth
        corners = [place[v] for v in ends] + [(place[v][0] + nx * more, place[v][1] + ny * more) for v in ends]
        x0, x1 = min(p[0] for p in corners), max(p[0] for p in corners)
        y0, y1 = min(p[1] for p in corners), max(p[1] for p in corners)
        other = [m for m in lines if not any(m is k for k in pocket) and max(place[int(m[e])][0] for e in ('v1', 'v2')) >= x0 and min(place[int(m[e])][0] for e in ('v1', 'v2')) <= x1
                 and max(place[int(m[e])][1] for e in ('v1', 'v2')) >= y0 and min(place[int(m[e])][1] for e in ('v1', 'v2')) <= y1]
        if other:
            print(f'behind the portal {l.get("id")}: {depth:.0f} deep, and no room for more')
            continue
        for v in ends:
            place[v] = place[v][0] + nx * more, place[v][1] + ny * more
        print(f'behind the portal {l.get("id")}: {depth:.0f} deep, now 32')


def layers(L, S, C, lines):
    """A sector can have a second floor in zdoom (Sector_Set3dFloor, whose planes are those of a sector elsewhere); here it has one. Over a pit, and where it is a stair, the solid
    one becomes the ground; one that hangs from the ceiling becomes the ceiling; deep water that one swims in becomes shallow."""
    of = lambda c, k: float(c.get('height' + k, 0))
    tagged = collections.defaultdict(list)
    for n in {int(S[int(l[k])]['sector']) for l in lines for k in ('sidefront', 'sideback') if k in l}:
        for i in (C[n].get('id', '0') + ' ' + C[n].get('moreids', '').strip('"')).split():
            tagged[i].append(n)
    for n, floor in OPEN.items():
        C[n]['heightfloor'] = str(floor)
    ground, count, water = {}, collections.Counter(), {}
    for l in L:
        if l.get('special') != '160' or l.get('arg0', '0') == '0':
            continue
        layer, kind = C[int(S[int(l['sidefront'])]['sector'])], int(l.get('arg1', 0)) & 3
        low, top = of(layer, 'floor'), of(layer, 'ceiling')
        for n in tagged[l['arg0']]:
            floor, ceiling = of(C[n], 'floor'), of(C[n], 'ceiling')
            if kind == 1 and floor < top and ceiling - top >= 56 and (low - floor < 56 or low - floor > 500 or l['arg0'] in RAISED or n in RAISED_SECTORS):
                if n not in ground or top > ground[n][0]:
                    ground[n] = top, layer
            elif kind == 1 and top >= ceiling and low - floor >= 16:
                C[n].update(heightceiling=layer['heightfloor'], textureceiling=layer['texturefloor'])
                count['ceilings lower'] += 1
            elif kind == 2 and low == floor and top - floor > 64 and layer.get('id', '0') == '0':
                ground.setdefault(n, (top - 16, layer))
            elif kind == 2 and top - floor >= 56:
                water[n] = top
    for n, (top, layer) in ground.items():
        C[n].update(heightfloor=str(top), texturefloor=layer['textureceiling'])
    for n in water:
        if n not in ground:             # one swims there (SECTOR_WATER of the engine)
            C[n]['swim'] = 'true'
            count['deep water'] += 1
    print(f'second floors: {len(ground)} became the ground', dict(count))
    return set(ground)


def shafts(L, S, C, T, place, area, want, raised, at_point):
    """Floors that are open to an area below that does not come along (Sector_SetPortal of type 6), at whose bottom one is taken elsewhere: here that happens on the floor itself."""
    out = []
    opens = [l for l in L if l.get('special') == '57' and l.get('arg1') == '6' and l.get('arg2', '0') == '0']
    for l in opens:
        below = next((area(m) for m in opens if m['arg0'] == l['arg0'] and m.get('arg3') == '1' and l.get('arg3', '0') == '0' and area(l) in want and area(m) not in want), None)
        if below is None:
            continue
        shaft = [m for m in L if area(m) == below]
        bottom = next((t for t in T if t['type'] == '9999' and t.get('special') == '71' and t.get('strifeally') != 'true' and at_point(float(t['x']), float(t['y']), shaft) is not None), None)
        if bottom is None:
            continue
        for m in (m for m in L if area(m) == area(l)):
            for side in ('sidefront', 'sideback'):
                n = int(S[int(m[side])]['sector']) if side in m else -1
                if n < 0 or n in raised or l['arg0'] not in (C[n].get('id', '0') + ' ' + C[n].get('moreids', '').strip('"')).split() or any(n == k for k, _ in out):
                    continue
                (ax, ay), (bx, by) = place[int(m['v1'])], place[int(m['v2'])]
                long, way = math.hypot(bx - ax, by - ay), 2 if side == 'sidefront' else -2
                x, y = (ax + bx) / 2 + (by - ay) / max(long, 1) * way, (ay + by) / 2 - (bx - ax) / max(long, 1) * way
                if at_point(x, y) == n:
                    out.append((n, dict(bottom, x=str(x), y=str(y))))
        print(f'floors open to area {below}, at whose bottom one goes to {bottom["arg0"]}: {len(out)} sectors')
    return [t for _, t in out]


def rising_doors(L, S, C, place, lines):
    """zdoom's doors that swing or slide are pieces of wall that move (polyobjects). Here what fills the doorway becomes a door of Doom's own kind, with the same picture and
    the same lock on each side. The one that stays open once turned (Polyobj_RotateLeft or Right) is a ceiling that goes up for good."""
    sector = lambda l, k: int(S[int(l[k])]['sector'])
    ends = lambda l: (place[int(l['v1'])], place[int(l['v2'])])
    middle = lambda l: tuple(sum(p) / 2 for p in zip(*ends(l)))
    pictures = collections.defaultdict(collections.Counter)
    for l in L:
        if l.get('special') == '5':             # Polyobj_ExplicitLine(number, ...): the door itself, elsewhere on the map
            pictures[l.get('arg0')][S[int(l['sidefront'])].get('texturemiddle', '"-"')] += math.dist(*ends(l))
    users = collections.Counter(sector(l, k) for l in lines for k in ('sidefront', 'sideback') if k in l)

    def sector_at(x, y):
        best = None
        for l in lines:
            (ax, ay), (bx, by) = ends(l)
            if (ay > y) != (by > y):
                at = ax + (y - ay) / (by - ay) * (bx - ax)
                if at > x and (best is None or at < best[0]):
                    best = at, l, 'sidefront' if by < ay else 'sideback'
        return sector(*best[1:]) if best and best[2] in best[1] else None

    doors = collections.defaultdict(list)
    for l in lines:
        if l.get('special') in ('2', '3', '7', '8') and l.get('playeruse') == 'true':
            doors[l['arg0']].append(l)
    for n, faces in sorted(doors.items(), key=lambda d: int(d[0])):
        stays = faces[0]['special'] in ('2', '3')
        (ax, ay), (bx, by) = ends(faces[0])
        long = math.dist((ax, ay), (bx, by))
        if len(faces) == 2:
            dx, dy = (q - p for p, q in zip(middle(faces[0]), middle(faces[1])))
        elif stays:                             # used from its front only: the door is just behind the line
            dx, dy = -(by - ay) / long, (bx - ax) / long
        else:
            print(f'door {n}: {len(faces)} lines, left out')
            continue
        inner = collections.Counter(sector_at(ax + (bx - ax) * u + dx * w + .003, ay + (by - ay) * u + dy * w + .004) for u in (.1, .3, .5, .7, .9) for w in (.2, .5, .8))
        centre = {sector_at(ax + (bx - ax) * u + dx * .5 + .003, ay + (by - ay) * u + dy * .5 + .004) for u in (.1, .5, .9)}
        door = {s for s in inner if s is not None and (s in centre or users[s] <= 5)}
        if not door or any('id' in C[s] for s in door):
            print(f'door {n}: no place for it, left out')
            continue
        picture = next((p for p, _ in pictures[n].most_common() if p.startswith('"PANEL')), '"PANEL2"')
        height = max(float(C[s]['heightceiling']) - float(C[s]['heightfloor']) for s in door)
        if len({C[s]['heightfloor'] for s in door}) == 1:      # one sector: a door opens as far as the lowest ceiling around it, which its other half would be
            whole = min(door)
            for side in S:
                if int(side['sector']) in door:
                    side['sector'] = str(whole)
            door = {whole}
        else:
            print(f'door {n}: its floor is not level')
        for s in door:
            C[s].update(id=str(RISING + int(n)), heightceiling=C[s]['heightfloor'])
        locks = [(middle(l), l.get('locknumber')) for l in faces]
        for l in faces:
            for k in ('special', 'arg0', 'arg1', 'arg2', 'arg3', 'arg4', 'locknumber', 'playeruse', 'repeatspecial'):
                l.pop(k, None)
        made = []
        for l in lines:
            if 'sideback' not in l or (sector(l, 'sidefront') in door) == (sector(l, 'sideback') in door):
                continue
            (px, py), (qx, qy) = ends(l)
            if abs((qx - px) * (by - ay) - (qy - py) * (bx - ax)) > .1 * long * math.dist((px, py), (qx, qy)):
                continue                        # its edges, in the door frame
            if sector(l, 'sidefront') in door:  # a line is used from its front
                l['v1'], l['v2'], l['sidefront'], l['sideback'] = l['v2'], l['v1'], l['sideback'], l['sidefront']
            S[int(l['sidefront'])].update(texturetop=picture, offsetx='0', offsety='0')
            for k in ('offsetx_top', 'offsety_top'):
                S[int(l['sidefront'])].pop(k, None)
            nearest, lock = min(locks, key=lambda k: math.dist(k[0], middle(l)))
            if stays and (middle(l)[0] - ax) * dx + (middle(l)[1] - ay) * dy > .5:
                continue                        # used from one side only
            l.update(special='41' if stays else '12', arg0=str(RISING + int(n)), arg1='32', arg2=str(round(height)) if stays else '105', playeruse='true')
            if not stays:
                l['repeatspecial'] = 'true'
            if lock:
                l['locknumber'] = lock
            made.append((middle(l), lock))
        print(f'door {n}: {picture}, sectors {sorted(door)}, {height:.0f} high, faces {made}{", stays open" if stays else ""}')
    for l in lines:                             # the two leaves of a double door: one door, for the same reason
        if 'sideback' in l:
            a, b = sorted((sector(l, 'sidefront'), sector(l, 'sideback')))
            one, two = C[a].get('id', '0'), C[b].get('id', '0')
            if one != two and min(int(one), int(two)) >= RISING:
                for side in S:
                    if int(side['sector']) == b:
                        side['sector'] = str(a)
                for m in lines:
                    if m.get('special') == '12' and m['arg0'] == two:
                        m['arg0'] = one
                print(f'doors {int(one) - RISING} and {int(two) - RISING}: one door')


def shared_stairs(L, S, C, place, area, want, other, to_map):
    """Gives the stairs of these areas the steps and walls that they have in the area `other`, and the lines where the game goes there. Returns a place on them."""
    ends = lambda l: (place[int(l['v1'])], place[int(l['v2'])])
    names = lambda s: {s.get('id'), *s.get('moreids', '').strip('"').split()}
    sides = lambda l: [k for k in ('sidefront', 'sideback') if k in l]
    sector = lambda l, k: int(S[int(l[k])]['sector'])
    number = lambda s, k: float(s.get(k, 0))
    joints = [l for l in L if l.get('special') == '57' and l.get('arg1') == '6']
    old_sides, old = [dict(s) for s in S], [dict(s) for s in C]
    mine, theirs = [l for l in L if area(l) in want], {}
    for l in L:
        if area(l) == other:
            theirs[ends(l)] = l, False
            theirs[ends(l)[::-1]] = l, True

    match, shift, plane = {}, None, None                # my sector: theirs
    for l in joints:
        if l.get('arg3', '0') != '0' or area(l) not in want:
            continue
        for m in joints:
            if m.get('arg3', '0') == '1' and m['arg0'] == l['arg0'] and area(m) == other:
                shift = tuple(q - p for p, q in zip(ends(l)[0], ends(m)[0]))
                plane = ('floor', 'ceiling')[int(l.get('arg2', '0'))]
                votes = collections.defaultdict(collections.Counter)
                for k in mine:
                    t = theirs.get(tuple((x + shift[0], y + shift[1]) for x, y in ends(k)))
                    for side in sides(k) if t else ():
                        if l['arg0'] in names(old[sector(k, side)]):
                            facing = side if not t[1] else {'sidefront': 'sideback', 'sideback': 'sidefront'}[side]
                            if facing in t[0]:
                                votes[sector(k, side)][sector(t[0], facing)] += 1
                match.update({s: v.most_common(1)[0][0] for s, v in votes.items()})
    if not match:
        raise SystemExit(f'no stairs to area {other}')
    for s, t in match.items():
        for key in 'height' + plane, 'texture' + plane, 'rotation' + plane:
            C[s].pop(key, None)
            if key in old[t]:
                C[s][key] = old[t][key]

    part = {'floor': 'texturebottom', 'ceiling': 'texturetop'}[plane]
    used = collections.Counter(s['texturemiddle'] for l in L if area(l) == other and 'sideback' not in l and sector(l, 'sidefront') in match.values()
                               for s in [old_sides[int(l['sidefront'])]] if 'texturemiddle' in s)
    plain = used.most_common(1)[0][0] if used else '"-"'
    filled = collections.Counter()
    for l in mine:
        if 'sideback' not in l or not any(sector(l, k) in match for k in sides(l)):
            continue
        t = theirs.get(tuple((x + shift[0], y + shift[1]) for x, y in ends(l)))
        for k, back in (('sidefront', 'sideback'), ('sideback', 'sidefront')):
            here, there = C[sector(l, k)], C[sector(l, back)]
            step = number(there, 'heightfloor') - number(here, 'heightfloor') if plane == 'floor' else number(here, 'heightceiling') - number(there, 'heightceiling')
            was = old[sector(l, k)], old[sector(l, back)]
            if step <= 0 or here['height' + plane] == was[0].get('height' + plane) and there['height' + plane] == was[1].get('height' + plane):
                continue
            facing = k if not (t and t[1]) else back
            wall = old_sides[int(t[0][facing])] if t and facing in t[0] else {}
            picture = next((wall[p] for p in ((part, 'texturemiddle') if 'sideback' in (t[0] if t else ()) else ('texturemiddle', part)) if wall.get(p, '"-"') != '"-"'), None)
            filled['as in the other area' if picture else 'with the commonest wall'] += 1
            S[int(l[k])][part] = picture or plain

    # The steps are the same in both areas: those at the middle of a flight are where the game changes maps.
    lower = old if plane == 'ceiling' else C
    steps = {}
    for l in mine:
        if 'sideback' in l and all(sector(l, k) in match for k in sides(l)):
            t = theirs.get(tuple((x + shift[0], y + shift[1]) for x, y in ends(l)))
            floors = sorted(number(lower[sector(l, k)], 'heightfloor') for k in sides(l))
            if t and 0 < floors[1] - floors[0] <= 24:
                below = ends(l) if plane == 'ceiling' else ends(t[0])
                steps[tuple(sorted(below))] = l, floors
    flights = []                    # steps that follow one another
    for key, (l, floors) in sorted(steps.items(), key=lambda s: -s[1][1][1]):
        for f in flights:
            if f[-1][2][0] == floors[1] and max(abs(p - q) for a, b in zip(f[-1][0], key) for p, q in zip(a, b)) <= 32:
                f.append((key, l, floors))
                break
        else:
            flights.append([(key, l, floors)])
    flights = sorted((f for f in flights if len(f) >= 6), key=lambda f: f[0][0])
    where = None
    for n, f in enumerate(flights):
        for down, (key, l, floors) in ((1, f[len(f) * 3 // 5]), (0, f[len(f) * 2 // 5])):
            leaves = down == (plane == 'floor')
            l.update(special='1303' if leaves else '1304', arg0=str(to_map << 12 | (not down) << 11 | n * 2 + down + 1 if leaves else n * 2 + down + 1))
            if not leaves:
                where = tuple(str(sum(p) / 2) for p in zip(*ends(l)))
            print(f'stairs {n}, {len(f)} steps: {"to map %d" % to_map if leaves else "arrives"} at {ends(l)}, floors {floors}')
    print(f'{len(match)} sectors of stairs shared with area {other}; their walls:', dict(filled))
    return where


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('pk3')
    ap.add_argument('wad', help='the WAD in it that has the map')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--areas', default='')
    ap.add_argument('--stairs', help='AREA:MAP')
    ap.add_argument('--teleports', help='AREA:MAP,...')
    ap.add_argument('--stretch', action='append', default=[], help='X0,Y0,X1,Y1: layers closer than a unit in this box, one behind the other in y, get a unit each: four times their distance from Y1')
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

    for box in a.stretch:
        x0, y0, x1, y1 = map(float, box.split(','))
        for n in {int(l[e]) for l in lines for e in ('v1', 'v2')}:
            x, y = place[n]
            if x0 <= x <= x1 and y0 <= y <= y1:
                place[n] = x, y1 - 4 * (y1 - y)
    deepen_pockets(L, S, place, lines)
    raised = layers(L, S, C, lines)
    rising_doors(L, S, C, place, lines)
    landing = shared_stairs(L, S, C, place, area, want, *map(int, a.stairs.split(':'))) if a.stairs else None
    parts = dict(map(int, p.split(':')) for p in a.teleports.split(',')) if a.teleports else {}
    leads = lambda l: l['arg1'] if l.get('special') == '215' else l['arg0'] if l.get('special') == '156' and l.get('arg2', '0') != '0' else None
    number_of = lambda l: min(int(l['id']), int(leads(l) or l['id']))      # the same for both of a pair
    changed = []
    for l in L if parts else ():
        for m in L if leads(l) and area(l) in want else ():
            if m.get('id') == leads(l) and area(m) in parts:
                back = leads(m) is not None and leads(m) == l.get('id')
                if number_of(m) > 0x7ff:
                    raise SystemExit(f'the number of the line is too high: {number_of(m)}')
                changed.append((l, dict(special='1305' if back else '1307', arg0=str(parts[area(m)] << 12 | number_of(m)), arg1='0')))
                if back:
                    landing = landing or tuple(str(sum(p) / 2) for p in zip(place[int(l['v1'])], place[int(l['v2'])]))
                break
    for m in L if parts else ():            # where one arrives from there and cannot go back
        if area(m) in want and m.get('id') and 'special' not in m and any(leads(l) == m['id'] and area(l) in parts for l in L):
            changed.append((m, dict(special='1306', arg0=m['id'])))
            landing = landing or tuple(str(sum(p) / 2) for p in zip(place[int(m['v1'])], place[int(m['v2'])]))
    for l, new in changed:
        l.update(new)
        print(f'teleporter to another map: {place[int(l["v1"])]} {place[int(l["v2"])]}, {new}')

    def at_point(x, y, among=None):
        """The sector at a point, if it is in one of the areas (or among these lines): the side of the nearest line to its east."""
        best = None
        for l in among or lines:
            (ax, ay), (bx, by) = place[int(l['v1'])], place[int(l['v2'])]
            if (ay > y) != (by > y):
                at = ax + (y - ay) / (by - ay) * (bx - ax)
                if at > x and (best is None or at < best[0]):
                    best = at, l.get('sidefront' if by < ay else 'sideback')
        return int(S[int(best[1])]['sector']) if best and best[1] is not None else None
    things = []
    for t in T:
        here = at_point(float(t['x']), float(t['y'])) if t['type'] not in LEFT_OUT else None
        if here is None or int(t['type']) in (9998, 9999) and t.get('strifeally') == 'true':       # for monsters only
            continue
        if not (here in raised and t.get('special') == '71' and t.get('arg0') == FALL):     # a fall below what is now the ground
            things.append(t)
    things += shafts(L, S, C, T, place, area, want | {int(a.stairs.split(':')[0])} if a.stairs else want, raised, at_point)
    landing = landing or next(((t['x'], t['y']) for t in things if int(t['type']) < 9000), None)       # the engine wants a start, whether or not one starts there
    if landing and not any(t['type'] == '1' for t in things):
        things.append(dict(type='1', x=landing[0], y=landing[1], angle='0', **{k: 'true' for k in ('skill1', 'skill2', 'skill3', 'skill4', 'skill5', 'single')}))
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
    scale = {}
    for name, body in re.findall(r'(?im)^\s*(?:wall)?texture\s+"?([^",\s]+)"?[^{]*\{(.*?)\n\}', z.read('TEXTURES.txt').decode('latin1'), re.S):
        f = dict((k.lower(), float(v)) for k, v in re.findall(r'(?i)([xy]scale)\s+([\d.]+)', body))
        scale[name.upper()] = f.get('xscale', 1), f.get('yscale', 1)
    for s in sides:
        for part in 'top', 'middle', 'bottom':          # zdoom counts offsets in pixels of the picture, which is scaled below
            by = scale.get(s.get('texture' + part, '-').strip('"').upper(), (1, 1))
            for c, n in zip('xy', by):
                key = f'offset{c}_{part[:3] if part != "bottom" else part}'
                whole = float(s.get('offset' + c, 0))
                if n != 1 and whole + float(s.get(key, 0)):
                    s[key] = str((whole + float(s.get(key, 0))) / n - whole)
        write('sidedef', s)
    for n in numbers['vertex']:
        write('vertex', dict(zip('xy', moved.get(n, place[n]))))
    for n in numbers['sector']:
        write('sector', C[n])
    for t in things:
        write('thing', t)

    names = {v.strip('"').upper() for b in sides + [C[n] for n in numbers['sector']] for k, v in b.items() if k.startswith('texture')}
    files = {i.filename.partition('/')[2].split('.')[0].upper() for i in z.infolist() if i.filename.startswith(('TEXTURES/', 'FLATS/'))}
    called = {}             # a texture whose picture has another name
    for name, patch in re.findall(r'(?im)^\s*(?:wall)?texture\s+"?([^",\s]+)"?[^{]*\{[^}]*?patch\s+"?([^",\s]+)', z.read('TEXTURES.txt').decode('latin1')):
        if name.upper() in names and name.upper() not in files:
            called[patch.upper()] = name.upper()
    walls, flats = [], []
    for i in z.infolist():
        folder, _, name = i.filename.partition('/')
        name = name.split('.')[0].upper()
        name = called.get(name, name) if name not in names else name
        if folder not in ('TEXTURES', 'FLATS') or name not in names:
            continue
        b = z.read(i)
        if folder == 'FLATS' and len(b) == 4096:
            flats.append((name, b))
            continue
        if b[:4] != b'\x89PNG':
            w, h = struct.unpack_from('<hh', b) if len(b) > 8 else (0, 0)
            if 0 < w <= 1024 and 0 < h <= 256 and 8 + 4 * w < len(b) and max(struct.unpack_from(f'<{w}I', b, 8)) < len(b):
                walls.append((name, b))         # as Doom has them
            else:
                lost['own pictures of an unknown kind: ' + name] += 1
            continue
        im = Image.open(io.BytesIO(b), formats=['PNG']).convert('RGBA')
        sx, sy = scale.get(name, (1, 1))
        w, h = max(1, round(im.width / sx)), max(1, round(im.height / sy))
        im = im.resize((w, h), Image.LANCZOS)
        f = io.BytesIO()
        im.save(f, 'PNG')
        walls.append((name, f.getvalue()))
    lumps = [('MAP01', b''), ('TEXTMAP', ''.join(out).encode('latin1')), ('ENDMAP', b''), ('TX_START', b''), *walls, ('TX_END', b''),
             ('F_START', b''), *flats, ('F_END', b''), *scripts_and_keys(z, dict(lumps_of(z.read(a.wad))), T, L)]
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
