#!/usr/bin/env python3
"""MYHOUSE for the camera, from the files of its author and of DOOM II: the data file that a build with ONE_MAP=1 loads.

    python3 tools/build_myhouse.py myhouse.pk3 doom2.wad myhouse.wad --zdbsp ZDBSP --converter GBAWADUTIL [--work DIR]

The house is in fourteen parts, one of them in the camera's memory at a time; DOOM II's MAP02 follows as the fifteenth map, as in the original. PARTS below says what each part has, by
the numbers that tools/udmf_areas.py --list gives to the areas. zdbsp is github.com/ZDoom/zdbsp, GbaWadUtil the converter of GBADoom, which docs/MYHOUSE.md
tells how to build. The file has material of DOOM II in it: it is for who has that game, and not to be passed on.
Beside it, myhouse.png is the picture for the camera's list of programs. (Needs PIL and numpy.)
"""
import argparse
import concurrent.futures
import subprocess
import sys
import tempfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
PARTS = [
    '--areas 0 --teleports 18:2,5:3',                                       # 1: the first house and its yard
    '--areas 18 --teleports 0:1',                                           # 2: its basement
    '--stretch=-510,-298,-416,-296.75 --areas 5,29 --stairs 13:4 --teleports 0:1,21:5,6:7,74:14',     # 3: the second house, with the exit that needs all the artifacts
    '--areas 13 --stairs 5:3 --teleports 30:6',                             # 4: its basement
    '--areas 21 --teleports 5:3',                                           # 5: its attic
    '--areas 8,30 --teleports 13:4',                                        # 6: the daycare
    '--areas 6 --teleports 5:3,22:8',                                       # 7: the mirror house
    '--areas 22 --teleports 6:7',                                           # 8: its attic
    '--areas 27,28 --teleports 24:12,20:11',                                # 9: the brutalist house, twice
    '--areas 9 --stairs 19:11',                                             # 10: the bath house
    '--areas 19,20 --stairs 9:10 --teleports 27:9,17:13',                   # 11: what is under it, and the walkways
    '--areas 24 --teleports 28:9',                                          # 12: outside the fire house
    '--areas 17 --teleports 20:11',                                         # 13: the pools
    '--areas 7,86,76,84,61,81,74,83,71,78,77,79,80,82,69,70 --teleports 5:3',    # 14: the Backrooms and the stairwells after them, whose door is the way back to the second house
]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in 'pk3', 'game', 'out':
        ap.add_argument(name, type=Path)
    for name in 'zdbsp', 'converter':
        ap.add_argument('--' + name, type=Path, required=True)
    ap.add_argument('--work', type=Path, help='keep what is made on the way in this folder')
    ap.add_argument('--room', type=int, default=2512, help='WAD_KB of the build')
    a = ap.parse_args()
    kept = None if a.work else tempfile.TemporaryDirectory()
    work = (a.work or Path(kept.name)).resolve()
    work.mkdir(parents=True, exist_ok=True)

    def run(*command, cwd=None):
        r = subprocess.run([str(c) for c in command], capture_output=True, text=True, cwd=cwd)
        if r.returncode:
            sys.exit(f'{" ".join(map(str, command))}\n{r.stdout[-2000:]}{r.stderr[-2000:]}')
        return r.stdout

    def tool(name, *arguments):
        return run(sys.executable, TOOLS / name, *arguments)

    maps = [work / f'part{n}.wad' for n in range(1, len(PARTS) + 2)]
    with concurrent.futures.ThreadPoolExecutor(5) as pool:
        list(pool.map(lambda p: tool('udmf_areas.py', a.pk3, 'house.wad', *p[1].split(), '--out', p[0]), zip(maps, PARTS)))
    tool('doom_to_udmf.py', a.game, 'MAP02', maps[-1])
    tool('title_picture.py', a.pk3, a.game, work / 'title.lmp', '--thumbnail', a.out.with_suffix('.png'))
    plain, nodes, converted = (work / f'{n}.wad' for n in ('plain', 'nodes', 'converted'))
    print(tool('udmf_to_iwad.py', *(x for m in maps for x in ('--map', m)), '--base', TOOLS.parent / 'wad/shareware/doom1.wad', '--game', a.game, '--out', plain))
    run(a.zdbsp.resolve(), '-R', '-s', '60', '-t', '-o', nodes, plain)
    run(a.converter.resolve(), '-in', nodes, '-out', converted, cwd=a.converter.resolve().parent)
    print(tool('pack_map.py', '--converted', converted, '--raw', nodes, '--base', a.game, '--engine', TOOLS.parent / 'firmware/GBADoom', '--out', a.out, '--room', a.room * 1024,
               '--sound-rate', '8000', '--bare', '--title', work / 'title.lmp', '--more', str(plain) + '.more', '--music', f'{a.game}:D_RUNNIN', '--last-music', f'{a.game}:D_STALKS'))


if __name__ == '__main__':
    main()
