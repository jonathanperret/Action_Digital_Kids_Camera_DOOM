#!/usr/bin/env python3
"""Walks MYHOUSE from the start to Underhalls in the emulator, by itself, and says whether all eight artifacts were picked up on the way.

    python3 walk.py WORK myhouse.wad --cc or1k-appotech-elf-gcc --doom2 doom2.wad [--vpc vision-print-cam] [--shots DIR]

WORK is the folder of build_myhouse.py --work. It takes about six minutes, so it is run by hand: it is not one of the tests of tools/tests.
Needs numpy. The program that walks is made in firmware/build-walk, and stays there: it also shows the walk on the emulator's page."""
import argparse, os, re, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent.parent / 'firmware'
ARTIFACTS = {1: 'Pop', 2: 'milkshake', 5: 'ornament', 6: 'bottle', 8: 'Frisbee', 10: 'Tuna Can', 11: 'Ring', 17: 'baseball'}   # by the script of each


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('work', type=Path)
    ap.add_argument('wad', type=Path)
    ap.add_argument('--cc', type=Path, required=True)
    ap.add_argument('--size', type=Path, help='or1k-appotech-elf-size, if it is not beside the compiler')
    ap.add_argument('--doom2', type=Path, required=True)
    ap.add_argument('--vpc', type=Path, default=HERE.parents[2] / 'vision-print-cam')
    ap.add_argument('--shots', type=Path, help='a picture every 4 s in this folder')
    ap.add_argument('--seconds', type=int, default=800, help='of emulated time')
    a = ap.parse_args()
    vpc, work = a.vpc.resolve(), a.work.resolve()
    build = FIRMWARE / 'build-walk'
    build.mkdir(exist_ok=True)

    steps = work / 'walk.steps'
    subprocess.run([sys.executable, HERE / 'plan.py', work / 'plain.wad', steps], check=True)
    header = build / 'route.h'
    header.write_text('#define ROUTE ' + ' '.join((HERE / 'start.steps').read_text().split()) + ',' + steps.read_text() + '\n')

    # The steps take some of the room that the game's own build must leave for the heap
    script, asked = build / 'walk.ld', '__heap_end - __heap_start >= 64K'
    text = (vpc / 'rust-sdk/apx/apx.ld').read_text()
    if asked not in text:
        sys.exit(f'apx.ld no longer has "{asked}"')
    script.write_text(text.replace(asked, asked.replace('64K', '48K')))
    elf = build / 'doom.elf'
    for old in (elf, build / 'doom/input_vision211646.c.o'):
        old.unlink(missing_ok=True)
    cc = a.cc.resolve()
    subprocess.run(['make', '-j6', '-C', FIRMWARE, f'VPC={vpc}', f'CC={cc}', f'SIZE={a.size.resolve() if a.size else cc.with_name(cc.name[:-3] + "size")}', 'BUILD=build-walk', 'ONE_MAP=1', 'CLOSING=0', 'WAD_KB=2512',
                    'DRAWSEGS=768', f'MUSIC_WAD={a.doom2.resolve()}', f'SCRIPT={script}',
                    f'EXTRA_CFLAGS=-DWAD_FILE=\\"APPS/myhouse.wad\\" -DMAXOPENINGS=3520 -include {header}', 'build-walk/doom.elf'], check=True, stdout=subprocess.DEVNULL)

    card = work / 'walk.img'
    subprocess.run([sys.executable, vpc / 'emu/tools/mkfat32.py', card, f'APPS/myhouse.wad={a.wad.resolve()}', 'CAMERA.CFG=@volume=1'], check=True, stdout=subprocess.DEVNULL)
    shots = []
    if a.shots:
        a.shots.mkdir(parents=True, exist_ok=True)
        shots = ['--shot-every', f'4:{a.shots.resolve()}/w']
    log = work / 'walk.log'
    lost = 0
    with open(log, 'w') as out:
        emulator = subprocess.Popen([vpc / 'emu/target/release/vpcemu', elf, '--sd', card, '--seconds', str(a.seconds), *shots], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    text=True, errors='replace')
        for line in emulator.stdout:
            out.write(line)
            lost = lost + 1 if 'route: STUCK' in line else 0 if 'route: step' in line and 'led to' in line else lost
            if 'zdoom: map 15,' in line or lost == 3:       # there, or it will not get there any more
                emulator.kill()
                break
        emulator.wait()
    said = log.read_text(errors='replace')

    for line in re.findall(r'route: (STUCK.*)', said):
        print(line)
    ran = {int(n) for n in re.findall(r'zdoom: script (\d+)\s*$', said, re.M)}
    missing = [name for n, name in ARTIFACTS.items() if n not in ran]
    left = 'zdoom: the exit' in said and re.search(r'zdoom: map 15,', said)
    print('artifacts:', 'all eight' if not missing else 'without ' + ', '.join(missing))
    print('the exit:', 'led to Underhalls' if left else 'not reached', f'(log: {log})')
    return 0 if left and not missing else 1


if __name__ == '__main__':
    sys.exit(main())
