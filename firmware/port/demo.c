/*
 * demo.c - a recorded game, APPS/doom.lmp on the memory card, which plays after the title. It is a demo of Doom 1.9, as its -record option makes them:
 * 13 bytes, then 4 for each tic of 1/35 s. Without the file the title stays, as before.
 *
 * With make DEMO_TRACE=1, for tests, the program plays it at once, as fast as it can and without drawing, and prints one line a tic of the game:
 *   @ map tic random-index x y z angle health
 * in hexadecimal. tools/demo_compare.py compares them with those of another port.
 */
#include <stdio.h>
#include <string.h>

#include <platform.h>

#include "doomstat.h"
#include "global_data.h"

#include "plat.h"

#define DEMO_FILE "APPS/doom.lmp"
#define DEMO_ROOM (64u * 1024u)

static unsigned char demo[DEMO_ROOM] __attribute__((section(".noinit"), aligned(32)));
static int length;

void plat_load_demo(void)
{
    int32_t n = platform_file_open(DEMO_FILE);
    if (!n) n = platform_file_length() > sizeof demo ? PLATFORM_CARD_WRONG : platform_file_read(demo, sizeof demo);
    platform_file_close();
    if (n > 13 && demo[0] != 109) n = PLATFORM_CARD_WRONG;
    length = n > 13 ? (int)n : 0;
    printf(DEMO_FILE ": %d\n", (int)n);
}

const unsigned char *plat_demo(int *size)
{
    if (size) *size = length;
    return length ? demo : NULL;
}

#if DOOM_DEMO_TRACE
/* Quicker than printf. */
static char *hex(char *to, uint32_t value)
{
    int digits = 1;
    while (digits < 8 && value >> (4 * digits)) digits++;
    while (digits--) *to++ = "0123456789abcdef"[(value >> (4 * digits)) & 15u];
    *to++ = ' ';
    return to;
}

void plat_demo_trace(void)
{
    if (_g->gamestate != GS_LEVEL || !_g->demoplayback) return;
    const mobj_t *mo = _g->player.mo;
    char line[80] = "@ ", *p = line + 2;
    p = hex(p, _g->gamemap);
    p = hex(p, _g->leveltime);
    p = hex(p, _g->prndindex);
    p = hex(p, mo->x);
    p = hex(p, mo->y);
    p = hex(p, mo->z);
    p = hex(p, mo->angle);
    p = hex(p, mo->health);
    p[-1] = '\n';
    platform_log(line, p - line);
}

void plat_demo_end(void)
{
    printf("@ end\n");
    for (;;) plat_poll();
}
#endif
