#!/usr/bin/env python3
"""The lumps that GBADoom's engine wants and the original doom1.wad does not have, as C: wad_extras.py doom1_gba.wad doom1.wad OUT.inc

They are GBADoom's own: the lighter colours, a few words of the menu. Everything else is read from the card as id Software made it.
"""
import sys

import wad_trim

NOT_ASKED = {'PLAYPAL2', 'PLAYPAL3', 'PLAYPAL4', 'PLAYPAL5'} | {f'STGANUM{i}' for i in range(10)}       # as in pack_episode.py

converted, original, out = sys.argv[1:]
names = {n for n, _ in wad_trim.read_wad(original)}
extra = [(n, b) for n, b in wad_trim.read_wad(converted) if n not in names and n not in NOT_ASKED and b]
with open(out, 'w') as f:
    for n, b in extra:
        f.write(f'static const unsigned char lump_{n}[] __attribute__((aligned(4))) = {{{",".join(map(str, b))}}};\n')
    f.write('static const struct extra extras[] = {\n')
    f.writelines(f'    {{ "{n}", lump_{n}, sizeof lump_{n} }},\n' for n, _ in extra)
    f.write('};\n')
