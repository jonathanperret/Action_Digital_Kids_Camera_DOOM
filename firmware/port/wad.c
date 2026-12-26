/*
 * wad.c - the game data, from the memory card: for now a WAD as GbaWadUtil writes it, with one level (tools/one_level.py), read whole at the start.
 */
#include <stdio.h>
#include <string.h>

#include <platform.h>

#include "plat.h"

#define PIECE       (32u * 1024u)       /* between two pieces USB, the watchdog and the speaker are served */
#define WAD_ROOM    (2432u * 1024u)
#ifndef WAD_FILE
#define WAD_FILE    "APPS/upstream.wad"
#endif

/* Not cleared at the start. */
static unsigned char wad[WAD_ROOM] __attribute__((section(".noinit"), aligned(32)));
const unsigned char *const doom_iwad = wad;
const unsigned int doom_iwad_len = WAD_ROOM;

static int read_start(void)
{
    int e = platform_card_mount();
    if (!e) e = platform_file_open(WAD_FILE);
    if (e) return e;
    const uint32_t length = platform_file_length();
    if (length > WAD_ROOM) return PLATFORM_CARD_WRONG;
    for (uint32_t at = 0; at < length;) {
        const uint32_t n = length - at < PIECE ? length - at : PIECE;
        const int32_t got = platform_file_read(wad + at, n);
        if (got < 0) return got;
        if ((uint32_t)got != n) return PLATFORM_CARD_FAILED;
        at += n;
        plat_poll();
    }
    platform_file_close();
    return memcmp(wad, "IWAD", 4) ? PLATFORM_CARD_WRONG : 0;
}

/* After an error: says so, and gives time to put a card in. POWER goes on working. */
static void wait_for_card(int e)
{
    const char *what = e == PLATFORM_CARD_NONE ? "NO MEMORY CARD" : e == PLATFORM_CARD_UNREADABLE ? "CARD NOT READABLE"
                     : e == PLATFORM_CARD_NOT_FOUND ? "DOOM.WAD MISSING" : e == PLATFORM_CARD_WRONG ? "WRONG DOOM.WAD"
                     : "CARD READ ERROR";
    printf("%s: %s (%d)\n", WAD_FILE, what, e);
    platform_card_unmount();
    const uint32_t t0 = plat_ms();
    int shown = 0, held;
    /* The picture again while the gauge moves, and once after it. */
    while ((held = plat_input_wait()) || plat_ms() - t0 < 2000u) {
        if (!shown || held) plat_status(what, "COPY DOOM.WAD TO", "APPS ON THE CARD", 1);
        shown = 1;
        plat_poll();
    }
}

void plat_load_wad(void)
{
    plat_status("DOOM", "LOADING", "", 0);
    const uint32_t t0 = plat_ms();
    int e;
    while ((e = read_start()) != 0) wait_for_card(e);
    printf("WAD: %u lumps, read in %u ms\n", (unsigned)((const uint32_t *)wad)[1], (unsigned)(plat_ms() - t0));
}

/* All there already. */
void plat_load_map(int map) { (void)map; }
