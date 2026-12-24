/*
 * Platform glue between GBADoom and the camera's library, platform.h (shared by the files in this directory).
 */
#ifndef PLAT_H
#define PLAT_H

#include <stdint.h>
#include <stddef.h>

/* Build-time board constants (panel, button timing). */
#include "doom_board.h"

#define DOOM_BUFFER __attribute__((aligned(32)))

/* Service everything that is polled: USB debug link, display DMA, audio DMA, watchdog.
 * Cheap to call very often; the engine calls it from I_GetTime. */
void plat_poll(void);

/* Milliseconds since boot (32.768 kHz tick counter, no division). */
uint32_t plat_ms(void);

void plat_display_clear(void);
/* Print up to a few lines of text on a black screen and show it. Used for boot progress and fatal errors. */
void plat_status(const char *line1, const char *line2, const char *line3, int error);

/* POWER held for `held` ms on its way to BOARD_POWER_OFF_MS: a gauge over the frames sent from now on; 0: none. */
void plat_power_gauge(uint32_t held);

/* Input: virtual keys, KEYD_A + i, see i_system_jt5295.c. */
void plat_input_init(void);

/* Times the speaker ran out of blocks. */
unsigned plat_audio_underruns(void);

/* The game data on the memory card (wad.c). Both wait for a card if there is none. plat_load_map: what map 1 to 9 of the episode needs, in place of
 * the last map's. */
void plat_load_wad(void);
void plat_load_map(int map);
/* While nothing else runs: POWER held goes back to the launcher or turns the camera off. Whether it is held, and the gauge is to be shown. */
int plat_input_wait(void);

/* The sounds that play are cut off: their data is about to go. */
void plat_sound_stop(void);

/* The saved games and settings (saves.c). */
void plat_load_saves(void);
void plat_sram_read(void *to, unsigned size, unsigned offset);
void plat_sram_write(const void *from, unsigned size, unsigned offset);

/* The recorded game (demo.c): NULL if there is none. */
void plat_load_demo(void);
const unsigned char *plat_demo(int *size);
void plat_demo_trace(void);
void plat_demo_end(void);

#endif
