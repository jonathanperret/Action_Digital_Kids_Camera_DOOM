# MYHOUSE.WAD on the camera

[MYHOUSE.WAD](https://en.wikipedia.org/wiki/MyHouse.wad) is a map for DOOM II by Steve Nelson, made
for GZDoom. It is much larger than the camera's memory and uses many features that this engine does
not have. Here it is cut into fourteen parts, with one in memory at a time; the player goes from one
to the next through its doors, stairs and teleporters, and all of them stay as they were left.

It can be played from the start to the end: the eight artifacts, then the front door of the second
house, which opens once they are all taken and leads to DOOM II's MAP02, Underhalls.

## To build it

Needed, besides what the ordinary build needs:

- `myhouse.pk3`, the map as its author published it;
- `doom2.wad`, from your own copy of DOOM II;
- [zdbsp](https://github.com/ZDoom/zdbsp), which makes the map's nodes;
- `GbaWadUtil`, the converter of [GBADoom](https://github.com/doomhack/GBADoom) at commit `7763f5f`,
  built with Qt 6, with its `gbadoom.wad` beside it;
- Python with `numpy` and `pillow`.

The data file, and beside it `myhouse.png`, the picture for the launcher (from the repository's folder):

    python3 tools/build_myhouse.py myhouse.pk3 doom2.wad myhouse.wad \
        --zdbsp /path/to/zdbsp --converter /path/to/GbaWadUtil

The program, `firmware/build-myhouse/doom.elf` (`PREFIX` or `CC` and `SIZE` as in the ordinary build;
give full paths):

    make -C firmware MYHOUSE=1 VPC=/path/to/vision-print-cam \
        THUMBNAIL=/path/to/myhouse.png MUSIC_WAD=/path/to/doom2.wad

Both go in the folder `APPS` of the memory card, as `myhouse.elf` and `myhouse.wad`.

**Do not pass on either file**: the data file has textures, sprites, sounds and a map of DOOM II in
it, and the program its table of instruments. DOOM II is not free to redistribute.

## The files

| | |
|---|---|
| `tools/build_myhouse.py` | runs all the steps; its `PARTS` says what each part has |
| `tools/udmf_areas.py`, `udmf_to_iwad.py` | take some areas out of the map, and turn them into an ordinary map |
| `tools/doom_to_udmf.py` | brings MAP02 to the same format |
| `tools/pack_map.py`, `pack_upstream.py`, `wad_trim.py` | keep what each part needs, and make the data file |
| `tools/title_picture.py` | the title and the launcher's picture |
| `firmware/port/wad_packed.c` | loads a part of the data file |
| `firmware/GBADoom/source/p_zdoom.c` | the map's actions and scripts, and the journal of what changed in the parts that are not in memory |

`tools/walk/walk.py` walks from the start to Underhalls by itself in the emulator of
vision-print-cam, and checks that all eight artifacts are taken. It needs the folder that
`build_myhouse.py --work` leaves, takes about six minutes, and is run by hand.

## What is different from the original

- Doors that swing there rise here.
- There are no mirrors.
- Not there: the airport, the burnt house, the gas station and the beach, and with them the other
  endings.
- Pictures have fewer colours and columns, and sounds a lower rate, to fit in memory.

## Credit

MYHOUSE.WAD is by Steve Nelson (2023), under the
[Creative Commons Attribution 4.0 licence](https://creativecommons.org/licenses/by/4.0/), as its
`myhouse.txt` says. Steve Nelson has nothing to do with this version. The makers of the pictures,
sounds and music that it uses are named in the credits inside `myhouse.pk3`.
