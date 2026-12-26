# WAD

**The game data is `doom1.wad`, in the folder `APPS` of the memory card: the shareware DOOM IWAD, version 1.9, exactly as id Software released it** (4.2 MB, md5
`f0cefca49926d00903cf57551d901abe`, sha1 `5b2e249b9c5133ec987b3ea77596381dc0d6bc1d`). It is here, in [`shareware/`](shareware/doom1.wad). Its nine levels are all in the game. Another file
is refused with a message on the screen; the program knows the right one by its length and the CRC-32 of its directory. No other file is needed.

The build takes the table of musical instruments from it (`GENMIDI`), and nothing else.

## What the program makes of it

GBADoom's engine reads its data in place, in layouts that upstream's converter, `GbaWadUtil`, makes on a computer. Here the camera does that while it loads
([`firmware/port/wad.c`](../firmware/port/wad.c), [`wad_convert.c`](../firmware/port/wad_convert.c)):

| | |
|---|---|
| Lines, segs, sides, blockmap | the engine's records: coordinates in the lines and segs, textures by number, equal sides and equal lists of lines once. The list of each sector's lines is added |
| Wall textures | composed of their patches into columns of 128 bytes, equal columns once; each level has those of its own walls only |
| Palettes | 15-bit colours for each of the five gamma levels |
| Sounds | signed samples, without the padding; at the rate they have in the file, 11,025 Hz (one 22,050) |
| Music, sprites, flats, full-screen pictures, status bar, menus | as they are |

The engine's tables of things, states and weapons, and its texts, which `GbaWadUtil` puts in the WAD, are in the program: `GBADoom/source/infotables.c` is upstream's
`tools/GbaWadUtil/infotables.cpp`. So are two pictures of the options menu that the original game lacks (`firmware/port/menu_pictures.inc`).

What all nine levels need (1.4 MB: weapons, status bar, menus, sounds, common monsters) is read once; the rest, at each change of level: the sprites of what is on the level and what they turn
into, the textures and flats of its walls and floors with their animations and switches, its music. The largest, E1M3, takes 2424.3 KB in all. The recorded games and the credits page are never read.

`make check` in `firmware/` runs the loader on the computer: the nine levels against the checksums in [`tools/tests/wad_host.expected`](../tools/tests/wad_host.expected), then damaged files, under
the address sanitizer. `make TOUR=5 BUILD=build-tour` makes a program that plays itself through all nine levels to the end of the episode, 5 seconds in each.

## Licence

The DOOM shareware IWAD is freely redistributable under id Software's shareware terms; it is not GPL. The GPL applies to the engine
source, not to the game data. Retail WADs are not redistributable.
