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

/* Input: virtual keys, KEYD_A + i, see i_system_jt5295.c. */
void plat_input_init(void);

/* Times the speaker ran out of blocks. */
unsigned plat_audio_underruns(void);

/* Unpacks the WAD; 0 if it is good. */
int plat_load_wad(void);

#endif
