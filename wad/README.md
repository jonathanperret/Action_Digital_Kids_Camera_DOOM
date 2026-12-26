# WAD

**`doom.wad`, in the folder `APPS` of the memory card, has all nine levels of the shareware episode** (7.0 MB). `make` in `firmware/` makes it (`build/doom.wad`) from the
two files here. A file in another format, `doom1.wad` or the `doom.wad` of an earlier branch included, is refused with a message on the screen.

| | |
|---|---|
| `doom1_converted.wad` | the shareware IWAD converted by GBADoom's `GbaWadUtil`: levels, graphics, sounds and the engine's tables in the layout the engine reads in place |
| `shareware/doom1.wad` | the shareware DOOM IWAD, version 1.9, exactly as id Software released it (md5 `f0cefca49926d00903cf57551d901abe`, sha1 `5b2e249b9c5133ec987b3ea77596381dc0d6bc1d`): the music, the full-screen pictures, the status bar and the instrument table |

`doom1_converted.wad` is kept here because the converter needs Qt, which the build of `doom.wad` then does not. It is made once for a version of the engine: with
[GBADoom](https://github.com/doomhack/GBADoom) at commit `7763f5f`, build `GbaWadUtil` (Homebrew's Qt 6 will do), put its `gbadoom.wad` beside it, and run
`GbaWadUtil -in shareware/doom1.wad -out doom1_converted.wad`. An engine whose `info.h`, `info.c` or `sounds.h` changed needs a new one: `pack_upstream.py` stops if the
tables do not have the engine's sizes.

## `doom.wad`

[`tools/pack_upstream.py`](../tools/pack_upstream.py) makes it and describes the file. The camera has room for one level at a time (2.5 MB of 4 at most, E1M3). For each level,
[`tools/wad_trim.py`](../tools/wad_trim.py) finds out what it needs: the sprites of what is on the level and what they turn into, the wall columns and flats of its walls and floors
with their animations, the sounds of its monsters. What all nine need (1.6 MB: weapons, status bar, menus, intermission, most sounds) is read once; the
rest, 0.5 to 1 MB, at each change of level ([`firmware/port/wad.c`](../firmware/port/wad.c)). Sounds have the converter's 13,379 Hz; `--sound-rate 8000` takes 257 KB less.

Not in it: the recorded games and the credits page.

`make TOUR=5 BUILD=build-tour` makes a program that plays itself through all nine levels to the end of the episode, 5 seconds in each.

`tools/e1maps/` holds the scripts of an earlier study.

## Licence

The DOOM shareware IWAD is freely redistributable under id Software's shareware terms; it is not GPL. The GPL applies to the engine
source, not to the game data. Retail WADs are not redistributable. The files made here from it remove content and add none (but GBADoom's few menu pictures).
