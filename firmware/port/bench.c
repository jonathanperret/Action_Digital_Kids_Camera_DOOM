/*
 * bench.c - for tests (make BENCH=1): the same views of E1M1 drawn many times, and how long that takes. The game stands still meanwhile. One file for two
 * versions of the engine, to compare them.
 */
#if DOOM_BENCH
#include <stdio.h>

#include <platform.h>

#include "doomstat.h"
#include "g_game.h"
#include "global_data.h"
#include "i_video.h"
#include "p_maputl.h"
#include "r_main.h"
#include "st_stuff.h"

#include "plat.h"

static const struct { const char *name; int x, y; unsigned angle; } spots[] = { BENCH_SPOTS };
#define TIMES 100u

static unsigned us(uint32_t ticks) { return (unsigned)((uint64_t)ticks * 1000000u / 32768u / TIMES); }

/* The free bytes of the game's zone (z_zone.c keeps its types to itself). */
struct block { unsigned size : 24, tag : 4; void **user; struct block *next, *prev; };
extern struct block *mainzone;

static unsigned zone_free(void)
{
    unsigned n = 0;
    for (const struct block *b = mainzone->next; b != mainzone; b = b->next) if (!b->user) n += b->size;
    return n;
}

/* 1: it is over, and the game can be played. */
int plat_bench(void)
{
    static int asked, done;
    if (_g->gamestate == GS_DEMOSCREEN && !asked) { asked = 1; G_DeferedInitNew(sk_hard, 1, 1); }
    if (_g->gamestate != GS_LEVEL || _g->leveltime < 40 || done) return done;
    done = 1;
    printf("BENCH zone: %u bytes free\n", zone_free());
    mobj_t *mo = _g->player.mo;
    uint32_t views = 0, frames = 0;
    for (unsigned i = 0; i < sizeof spots / sizeof *spots; i++) {
        P_UnsetThingPosition(mo);
        mo->x = spots[i].x << FRACBITS;
        mo->y = spots[i].y << FRACBITS;
        mo->angle = spots[i].angle * (ANG90 / 90);
        P_SetThingPosition(mo);
        mo->z = mo->sector->floorheight;
        _g->player.viewz = mo->z + (41 << FRACBITS);
        R_RenderPlayerView(&_g->player);
        uint32_t t = 0, all = platform_ticks();
        for (unsigned n = 0; n < TIMES; n++) {
            const uint32_t t0 = platform_ticks();
            R_RenderPlayerView(&_g->player);
            t += platform_ticks() - t0;
            ST_Drawer(true, false);
            I_FinishUpdate();
            plat_poll();
        }
        all = platform_ticks() - all;
        views += t;
        frames += all;
        printf("BENCH %u %s: view %u us, whole picture %u us, at %u ms\n", i, spots[i].name, us(t), us(all), (unsigned)plat_ms());
        const uint32_t t0 = plat_ms();
        while (plat_ms() - t0 < 1000u) plat_poll();
    }
    const unsigned n = sizeof spots / sizeof *spots;
    printf("BENCH mean of %u: view %u us, whole picture %u us\nBENCH end\n", n, us(views) / n, us(frames) / n);
    return 1;
}
#endif
