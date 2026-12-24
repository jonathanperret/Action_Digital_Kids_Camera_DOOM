#!/usr/bin/env python3
"""Compares two recordings of the same demo, tic by tic: demo_compare.py REFERENCE OURS

OURS is the log of our program made with DEMO_TRACE=1 (firmware/port/demo.c): what the emulator printed. Only the text after "@ " in a line counts.
REFERENCE has a line a tic of the game, in decimal: map, tic of the level, index in the table of random numbers, x, y, z, angle, health of the player.
Chocolate Doom writes it with these lines at the end of P_Ticker (src/doom/p_tick.c) and a file opened as `trace`:

    mobj_t *mo = players[consoleplayer].mo;
    if (gamestate == GS_LEVEL)
        fprintf(trace, "%d %d %d %d %d %d %u %d\\n", gamemap, leveltime, prndindex, mo->x, mo->y, mo->z, mo->angle, mo->health);

Says how far they agree, and shows the lines around the first difference. Ends with 0 if they are the same.
"""
import re
import sys

NAMES = ('map', 'tic', 'random', 'x', 'y', 'z', 'angle', 'health')


def reference(path):
    rows = []
    with open(path) as f:
        for line in f:
            v = [int(w) for w in line.split()[:8]]
            if len(v) == 8:
                rows.append(tuple(n & 0xffffffff for n in v))
    return rows


def ours(path):
    rows, ended = [], False
    with open(path, errors='replace') as f:
        for line in f:
            if '@ end' in line:
                ended = True
            m = re.search(r'@ ((?:[0-9a-f]+ ){7}[0-9a-f]+)\s*$', line)
            if m:
                rows.append(tuple(int(w, 16) for w in m.group(1).split()))
    return rows, ended


def show(row):
    v = [n - (1 << 32) if n >> 31 and i != 6 else n for i, n in enumerate(row)]
    return 'E1M%d tic %5d random %3d  x %10.4f y %10.4f z %9.4f angle %08x health %d' % (
        v[0], v[1], v[2], v[3] / 65536, v[4] / 65536, v[5] / 65536, v[6], v[7])


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    a, (b, ended) = reference(sys.argv[1]), ours(sys.argv[2])
    n = next((i for i, (p, q) in enumerate(zip(a, b)) if p != q), min(len(a), len(b)))
    print('reference: %d tics; ours: %d tics%s; the same: %d' % (len(a), len(b), ', to the end of the demo' if ended else '', n))
    if n == len(a) == len(b):
        return 0
    if n < min(len(a), len(b)):
        print('first difference: ' + ', '.join(w for w, p, q in zip(NAMES, a[n], b[n]) if p != q))
    for i in range(max(0, n - 2), n + 3):
        for who, rows in (('reference', a), ('ours', b)):
            if i < len(rows):
                print('%s %-9s %s' % ('>' if i == n else ' ', who, show(rows[i])))
    return 1


if __name__ == '__main__':
    sys.exit(main())
