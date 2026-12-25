#!/usr/bin/env python3
"""Compares what the game loads for each map from two data files: wad_sums.py LOG_ONE LOG_OTHER

Each is the log of a program made with WAD_SUMS=1 (firmware/port/wad.c), run with one of the files on its card: the original doom1.wad, and the doom.wad that
tools/pack_episode.py makes. Ends with 0 if both load the same lumps, with the same bytes, for all nine maps.
"""
import re
import sys


def read(path):
    # A set: SW18_7 is in the original twice, the same; the converted file has both, and the engine only ever finds the last.
    text = open(path, errors='replace').read()
    if 'SUM end' not in text:
        sys.exit(f'{path}: not all nine maps')
    return set(re.findall(r'SUM (\d) (\S+) (\d+) ([0-9a-f]{8})', text))


one, other = map(read, sys.argv[1:])
print(f'{len(one)} and {len(other)} lumps in nine maps; {len(one & other)} the same')
for sign, rest in ('<', one - other), ('>', other - one):
    for lump in sorted(rest)[:40]:
        print(sign, 'E1M%s %s: %s bytes, %s' % lump)
sys.exit(one != other)
