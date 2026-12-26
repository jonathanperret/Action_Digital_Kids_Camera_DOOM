#!/usr/bin/env python3
"""Makes wad/portals/portals.wad, a small map of our own that shows line portals (firmware/GBADoom/source/r_hotpath.iwram.c).

    python3 tools/portal_map.py --zdbsp /path/to/zdbsp --out wad/portals/portals.wad        (github.com/ZDoom/zdbsp makes the nodes)
    make -C firmware MAP=../wad/portals/portals.wad

A yard with a hut 192 by 128. The hut's door leads into a corridor 1024 long, with a room at its end. A passage in the yard's east wall leads to a hallway whose
two ends are one: it goes on for ever. The names of the walls and floors are those of the shareware doom1.wad, whose pictures the game loads; none is in here.

A portal is a pair of lines of type 244 with the same tag. Their fronts look at the places that they join, and behind each is a sector 72 deep, because the
player crosses the line with the middle.
"""
import argparse
import struct
import subprocess
import tempfile
from pathlib import Path

# (floor, ceiling, floor's flat, ceiling's flat, light, wall, loops of points with the sector on their right). Of two sectors at a line, the first one has its front.
YARD = (0, 160, 'FLAT10', 'F_SKY1', 192, 'BROWNGRN', [
    [(0, 0), (0, 640), (768, 640), (768, 384), (768, 256), (768, 0)],
    [(288, 256), (336, 256), (432, 256), (480, 256), (480, 384), (288, 384)]])
DOOR = (0, 96, 'FLOOR4_8', 'CEIL3_5', 160, 'STARTAN3', [[(336, 256), (336, 272), (432, 272), (432, 256)]])
PASSAGE = (0, 96, 'FLOOR4_8', 'CEIL3_5', 160, 'STARTAN3', [[(768, 256), (768, 384), (832, 384), (832, 256)]])
HALLWAY = (0, 112, 'FLAT14', 'CEIL5_1', 176, 'STONE2', [[(832, 64), (832, 256), (832, 384), (832, 576), (960, 576), (960, 64)]])
ROOM = (0, 128, 'FLAT5_5', 'CEIL3_5', 208, 'BROWN1', [[(1056, 1024), (1056, 1408), (1440, 1408), (1440, 1024), (1296, 1024), (1200, 1024)]])


def corridor(k):
    y = 256 * k
    return (0, 96, 'FLOOR4_8', 'TLITE6_1' if k % 2 else 'CEIL3_5', 224 if k % 2 else 128, 'STARTAN3',
            [[(1200, y), (1200, y + 256), (1296, y + 256), (1296, y)]])


def behind(x0, y0, x1, y1, height):
    return (0, height, 'FLAT5_4', 'CEIL5_2', 0, 'STONE', [[(x0, y0), (x0, y1), (x1, y1), (x1, y0)]])


SECTORS = [YARD, DOOR, PASSAGE, HALLWAY, *map(corridor, range(4)), ROOM,
           behind(336, 272, 432, 344, 96), behind(1200, -72, 1296, 0, 96), behind(832, 576, 960, 648, 112), behind(832, -8, 960, 64, 112)]
PORTALS = {((336, 272), (432, 272)): 1, ((1296, 0), (1200, 0)): 1, ((832, 576), (960, 576)): 2, ((960, 64), (832, 64)): 2}
THINGS = [(384, 64, 90, 1), (160, 480, 0, 2028), (608, 480, 0, 2028), (852, 100, 0, 2028), (940, 540, 0, 2028), (896, 440, 270, 3004), (1216, 500, 0, 2028),
          (1280, 980, 0, 2015), (1248, 700, 0, 2008), (1120, 1340, 315, 3001), (1380, 1340, 225, 9), (1248, 1300, 0, 2001), (1090, 1060, 0, 2011), (1400, 1060, 0, 2028)]


def lumps():
    name = lambda s: s.encode().ljust(8, b'\0')
    points, lines, sides = [], [], []
    number = lambda p: points.index(p) if p in points else points.append(p) or len(points) - 1
    at = {}
    for s, (*_, wall, loops) in enumerate(SECTORS):
        for loop in loops:
            for a, b in zip(loop, loop[1:] + loop[:1]):
                if (b, a) in at:
                    line = lines[at[b, a]]
                    assert line[6] == 0xffff
                    line[2], line[6] = 4, len(sides)            # two-sided
                    for side in line[5], line[6]:
                        if side < len(sides):
                            sides[side][4] = '-'
                    middle = '-'
                else:
                    at[a, b] = len(lines)
                    lines.append([number(a), number(b), 1, 0, 0, len(sides), 0xffff])
                    middle = wall
                sides.append([0, 0, wall, wall, middle, s])
    for (a, b), tag in PORTALS.items():
        line = lines[at[a, b]]
        assert line[6] != 0xffff
        line[3], line[4] = 244, tag
    yield 'THINGS', b''.join(struct.pack('<hhHhH', x, y, angle, kind, 7) for x, y, angle, kind in THINGS)
    yield 'LINEDEFS', b''.join(struct.pack('<7H', *l) for l in lines)
    yield 'SIDEDEFS', b''.join(struct.pack('<hh8s8s8sH', x, y, name(up), name(low), name(mid), s) for x, y, up, low, mid, s in sides)
    yield 'VERTEXES', b''.join(struct.pack('<hh', *p) for p in points)
    for empty in 'SEGS', 'SSECTORS', 'NODES':
        yield empty, b''
    yield 'SECTORS', b''.join(struct.pack('<hh8s8sHHH', f, c, name(ff), name(cf), light, 0, 0) for f, c, ff, cf, light, *_ in SECTORS)
    yield 'REJECT', b''
    yield 'BLOCKMAP', b''


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--zdbsp', required=True)
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    body, table = b'', struct.pack('<ii8s', 12, 0, b'E1M1')
    for n, b in lumps():
        table += struct.pack('<ii8s', 12 + len(body), len(b), n.encode())
        body += b
    with tempfile.TemporaryDirectory() as t:
        plain = Path(t, 'plain.wad')
        plain.write_bytes(struct.pack('<4sii', b'PWAD', 11, 12 + len(body)) + body + table)
        Path(a.out).parent.mkdir(parents=True, exist_ok=True)
        subprocess.run([a.zdbsp, '-R', '-t', '-o', a.out, plain], check=True)


if __name__ == '__main__':
    main()
