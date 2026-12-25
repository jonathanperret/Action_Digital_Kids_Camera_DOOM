/* wad_original.c: the shareware game's doom1.wad, exactly as id Software released it. For wad.c only. */
#ifndef WAD_ORIGINAL_H
#define WAD_ORIGINAL_H
#include <stdint.h>

enum {      /* beside the PLATFORM_CARD_... ones; a file that is damaged or no WAD: PLATFORM_CARD_WRONG */
    WAD_OTHER_GAME = -20,       /* not the shareware episode as it was, or converted already */
    WAD_TOO_LARGE = -21,
};
#define WAD_ORIGINAL_WORK 24368u        /* bytes */

/* The file is open. `room`, aligned to 32, then begins with an ordinary WAD's header and directory, always of the same lumps in the same order; those that
 * are not loaded have no bytes. wad_original_open loads what every map needs, for good; wad_original_load what map 1 to 9 needs, in place of the last one's.
 * They return the end of what is in use, or an error. `work`, aligned to 32, stays theirs. */
int32_t wad_original_open(uint8_t *room, uint32_t size, void *work);
int32_t wad_original_load(int map);
#endif
