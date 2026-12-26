#!/usr/bin/env python3
"""The renderer's tables that depend on the size of the 3D view, worked out as Doom 1.9 does (R_InitTextureMapping and R_ExecuteSetViewSize of r_main.c):

    python3 tools/view_tables.py [--width COLUMNS] [--height ROWS] [--write]

COLUMNS are those that are drawn: 160, each two dots wide on the 320 of the screen. ROWS are those above the status bar: 208.
Compares them with the ones in firmware/GBADoom/source/tables.c, and with --write puts them there: viewangletox, xtoviewangle, yslope, distscale
and scalelight.
clipangle, xtoviewangle[0], is in r_hotpath.iwram.c, and is only printed.

The vertical scale is 192 for the 160 columns: a dot is then 1.2 times as high as DOOM's own at 320 x 200, which a 4:3 monitor stretched as much.

With --width 120 --height 128 it gives the tables GBADoom came with (scalelight is of another length there), but for the end of xtoviewangle, which GBADoom has at
90 degrees, past the last column: nothing reads it.
"""
import argparse
import re
from pathlib import Path

TABLES = Path(__file__).resolve().parent.parent / 'firmware/GBADoom/source/tables.c'
UNIT = 1 << 16
FINEANGLES = 8192
ANG90 = 1 << 30


def table(text, name):
    body = re.search(r'\b' + name + r'(?:\[\w*\])+\s*=\s*\{(.*?)\};', text, re.S).group(1)
    body = re.sub(r'//.*', '', body)
    return [int(n) for n in re.findall(r'-?\d+', body)]


def divide(a, b):
    """FixedDiv: towards zero."""
    q = abs(a) * UNIT // abs(b)
    return q if (a < 0) == (b < 0) else -q


def view(width, height, tangent, sine):
    centre = width // 2 * UNIT
    focal = divide(centre, tangent[FINEANGLES // 4 + 1024])     # 90 degrees across
    to_x = []
    for t in tangent:
        x = -1 if t > 2 * UNIT else width + 1 if t < -2 * UNIT else (centre - (t * focal >> 16) + UNIT - 1) >> 16
        to_x.append(max(-1, min(width + 1, x)))
    to_angle = [(next(i for i, v in enumerate(to_x) if v <= x) << 19) - ANG90 & 0xffffffff for x in range(width + 1)]
    to_x = [0 if x == -1 else width if x == width + 1 else x for x in to_x]
    # The vertical scale is that of 200 rows on 320 dots: 160 for all 200, status bar included (projectiony in r_hotpath.iwram.c).
    up = (height + 32) * 160 // 200
    slope = [(4 * up * UNIT // abs(2 * y - height + 1) + 1) // 2 for y in range(height)]      # to the nearest
    # The colormap for a light level and a scale >> 10. DOOM's own index is scale >> 12 for 160: this many steps reach its last, 47.
    steps = 47 * 4 * up // 160 + 3 & ~3
    light = [max(0, min(31, (15 - i) * 4 - min(k * 160 // (4 * up), 47) // 2)) for i in range(16) for k in range(steps)]
    scale = [divide(UNIT, abs(sine[(a >> 19) + FINEANGLES // 4])) for a in to_angle[:width]]
    return {'viewangletox': to_x, 'xtoviewangle': to_angle, 'yslope': slope, 'distscale': scale, 'scalelight': light}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--width', type=int, default=160)
    ap.add_argument('--height', type=int, default=208)
    ap.add_argument('--write', action='store_true')
    a = ap.parse_args()
    text = TABLES.read_text()
    new = view(a.width, a.height, table(text, 'finetangent'), table(text, 'finesine'))
    for name, values in new.items():
        dims = f'[16][{len(values) // 16}]' if name == 'scalelight' else f'[{len(values)}]'
        old = table(text, name)
        apart = [(i, x, y) for i, (x, y) in enumerate(zip(old, values)) if x != y]
        print(f'{name}: {len(values)} values, {len(old)} in tables.c, {len(apart)} differ' + (f', the first at {apart[0]}' if apart else '')
              + (f', by {max(abs(x - y) for _, x, y in apart)} at most' if apart else ''))
        if a.write:
            lines = ''.join('    ' + ','.join(map(str, values[i:i + 16])) + ',\n' for i in range(0, len(values), 16))
            if name == 'scalelight':
                n = len(values) // 16
                lines = ''.join(f'    {{   // light level {i}\n' + ''.join('        ' + ','.join(map(str, values[at:min(at + 32, n * (i + 1))])) + ',\n'
                                for at in range(n * i, n * (i + 1), 32)) + '    },\n' for i in range(16))
            text = re.sub(r'(\b' + name + r')(?:\[\w*\])+(\s*=\s*\{\n).*?\};', lambda m: f'{m[1]}{dims}{m[2]}{lines}}};', text, flags=re.S)
    print('clipangle:', new['xtoviewangle'][0])
    if a.write:
        TABLES.write_text(text)


if __name__ == '__main__':
    main()
