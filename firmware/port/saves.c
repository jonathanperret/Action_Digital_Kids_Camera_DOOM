/*
 * saves.c - the saved games and the settings, in APPS/doom.sav on the memory card.
 *
 * GBADoom keeps them in the cartridge's battery-backed RAM (LoadSRAM and SaveSRAM in gba_functions.h). Here that RAM is an array, read from the card at the
 * start and written back when something in it changes. A saved game is the map, the weapons and the ammunition, as on the GBA, not a position in the map.
 */
#include <stdio.h>
#include <string.h>

#include <platform.h>

#include "plat.h"

#define SAVE_FILE "APPS/doom2026.sav"
static unsigned char sram[1024] __attribute__((aligned(32)));

void plat_load_saves(void)
{
    memset(sram, 0, sizeof sram);
    int32_t n = platform_file_open(SAVE_FILE);
    /* The power went during a save, after the old file was removed. */
    if (n == PLATFORM_CARD_NOT_FOUND) n = platform_file_open(SAVE_FILE ".new");
    if (!n) n = platform_file_read(sram, sizeof sram);
    platform_file_close();
    if (n != (int32_t)sizeof sram) memset(sram, 0, sizeof sram);
    printf(SAVE_FILE ": %d\n", (int)n);
}

void plat_sram_read(void *to, unsigned size, unsigned offset)
{
    if (offset > sizeof sram || size > sizeof sram - offset) { memset(to, 0, size); return; }
    memcpy(to, sram + offset, size);
}

void plat_sram_write(const void *from, unsigned size, unsigned offset)
{
    if (offset > sizeof sram || size > sizeof sram - offset || !memcmp(sram + offset, from, size)) return;
    memcpy(sram + offset, from, size);
    int e = platform_card_mount();
    if (!e) e = platform_file_replace(SAVE_FILE, sram, sizeof sram);
    if (e) platform_card_unmount();         /* another card may come */
    printf(SAVE_FILE " written: %d\n", e);
}
