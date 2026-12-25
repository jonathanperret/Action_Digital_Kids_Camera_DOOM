# WAD

The game plays either of two files from the folder `APPS` of the memory card: **the original `doom1.wad`, untouched**, under that name or as `doom.wad`
(next section), or the converted `doom.wad`.

**`doom.wad` has all nine levels of the shareware episode** (4.2 MB). It is made by `make` in `firmware/` (`build/doom.wad`) from the two
files here, and read from the folder `APPS` of the memory card.

| | |
|---|---|
| `doom1_gba.wad` | the shareware IWAD in **GBADoom's processed format**: lumps on multiples of 4 bytes, levels and graphics converted, no sounds, no music |
| `shareware/doom1.wad` | the shareware DOOM IWAD, version 1.9, exactly as id Software released it (md5 `f0cefca49926d00903cf57551d901abe`, sha1 `5b2e249b9c5133ec987b3ea77596381dc0d6bc1d`): the sounds, the music and the instrument table |

`doom1_gba.wad` was made once, on 2026-12-24, by GBADoom's converter: [github.com/doomhack/GBADoom](https://github.com/doomhack/GBADoom) at commit `4ea9f48`
(`GbaWadUtil`, built with Homebrew's Qt 6), with the `gbadoom.wad` of commit `202996b` beside it: `GbaWadUtil -in shareware/doom1.wad -out doom1_gba.wad`.
The converter's current version writes a format that this engine does not read.

## The original, read on the camera

[`firmware/port/wad_original.c`](../firmware/port/wad_original.c) does on the camera all that is described below: it finds out what each level needs, puts four of the
level's tables in the engine's layout, and resamples the sounds. The few lumps that only GBADoom has (the lighter colours, some words of the menu, the red numbers;
18 KB) are in the program ([`tools/wad_extras.py`](../tools/wad_extras.py)). It takes no more RAM for data than the converted file.

Checked in the emulator on 2026-12-26: for all nine levels the same lumps are loaded, byte for byte, as from the converted file (`make WAD_SUMS=1`,
[`tools/wad_sums.py`](../tools/wad_sums.py)); id's three recorded games go the same way at every step. The start takes 1.1 s instead of 0.3, a level about as
long as before (0.16 to 0.26 s). Damaged files, 7000 made at random, were refused or loaded without harm in a build for the Mac that watches memory. **Not run on the camera yet.**

Only the shareware episode, version 1.9 tried: the full game, DOOM II and files already converted by GBADoom are refused ("NOT SHAREWARE DOOM").

## `doom.wad`

[`tools/pack_episode.py`](../tools/pack_episode.py) makes it and describes the file. The camera has room for one level at a time (at most 2.2 MB of 4). For each level,
[`tools/wad_trim.py`](../tools/wad_trim.py) finds out what it needs: the sprites of what is on the level and what they turn into, the textures and flats of its walls and floors
with their animations, the sounds of its monsters. What all nine need (1.3 MB: weapons, status bar, menus, intermission, most sounds) is read once; the
rest, 0.5 to 1 MB, at each change of level ([`firmware/port/wad.c`](../firmware/port/wad.c)). Sounds are resampled to 8 kHz.

Not in it, since the engine never asks for them: the recorded games of the title screen, the help and credit pages, gamma levels above the second, the plasma rifle and the BFG.

Builds with `DOOM_STATS=1` print `EMPTY LUMP requested: NAME` the first time the engine asks for something that is not loaded. `make TOUR=8 BUILD=build-tour` makes a
program that plays itself through all nine levels to the end of the episode, 8 seconds in each: it reported none.

`tools/e1maps/` holds the scripts of the study before this one.

## Licence

The DOOM shareware IWAD is freely redistributable under id Software's shareware terms; it is not GPL. The GPL applies to the engine
source, not to the game data. Retail WADs are not redistributable. The files made here from it remove content and add none (but GBADoom's few menu pictures).
