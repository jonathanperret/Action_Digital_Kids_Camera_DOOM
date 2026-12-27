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
extern unsigned bench_drawsegs, bench_vissprites, bench_openings;
#ifndef TIMES
#define TIMES 100u
#endif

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

#ifdef BENCH_SCAN
#ifndef BENCH_SCAN_IF
#define BENCH_SCAN_IF 1    /* which x and y, to leave out places outside the walls */
#endif
/* One view in each of 8 directions from points BENCH_SCAN units apart all over the map: the most of everything that a view needs. */
static void scan(mobj_t *mo)
{
    unsigned most_segs = 0, most_sprites = 0, most_openings = 0, least_zone = ~0u, views = 0, over = 0, slowest = 0;
    uint64_t all = 0;
    const int x0 = _g->bmaporgx >> FRACBITS, y0 = _g->bmaporgy >> FRACBITS;
    for (int y = y0; y < y0 + _g->bmapheight * 128; y += BENCH_SCAN) for (int x = x0; x < x0 + _g->bmapwidth * 128; x += BENCH_SCAN) {
        if (!(BENCH_SCAN_IF)) continue;
        P_UnsetThingPosition(mo);
        mo->x = x << FRACBITS;
        mo->y = y << FRACBITS;
        P_SetThingPosition(mo);
        const sector_t *s = mo->sector;
        if (s->ceilingheight - s->floorheight < 56 << FRACBITS || !P_CheckPosition(mo, mo->x, mo->y)) continue;
        mo->z = s->floorheight;
        _g->player.viewz = mo->z + (41 << FRACBITS);
        for (unsigned a = 0; a < 8; a++) {
            mo->angle = a * ANG45;
            bench_drawsegs = bench_vissprites = bench_openings = 0;
            const uint32_t t0 = platform_ticks();
            R_RenderPlayerView(&_g->player);
            const unsigned t = platform_ticks() - t0;
            all += t;
            if (t > slowest) slowest = t;
            const unsigned z = zone_free();
            if (z < least_zone) least_zone = z;
            views++;
            over += bench_drawsegs > 192;
            if (bench_drawsegs > most_segs || bench_vissprites > most_sprites || bench_openings > most_openings)
                printf("SCAN %d,%d,%u: %u drawsegs, %u vissprites, %u openings\n", x, y, a * 45, bench_drawsegs, bench_vissprites, bench_openings);
            if (bench_drawsegs > most_segs) most_segs = bench_drawsegs;
            if (bench_vissprites > most_sprites) most_sprites = bench_vissprites;
            if (bench_openings > most_openings) most_openings = bench_openings;
            plat_poll();
        }
    }
    printf("SCAN end: %u views, at most %u drawsegs (%u views over 192), %u vissprites, %u openings; zone at least %u bytes free; view %u us, slowest %u us\n",
           views, most_segs, over, most_sprites, most_openings, least_zone, (unsigned)(all * 1000000u / 32768u / views), (unsigned)((uint64_t)slowest * 1000000u / 32768u));
}
#endif

/* 1: it is over, and the game can be played. */
int plat_bench(void)
{
    static int asked, done;
    if (_g->gamestate == GS_DEMOSCREEN && !asked) { asked = 1; G_DeferedInitNew(sk_hard, 1, START_MAP); }
    if (_g->gamestate != GS_LEVEL || _g->leveltime < 40 || done) return done;
    done = 1;
    {   /* the speaker's rate: 1024 samples a block */
        extern unsigned plat_audio_blocks;
        const unsigned b0 = plat_audio_blocks;
        const uint32_t t0 = platform_ticks();
        while (platform_ticks() - t0 < 3u * 32768u) plat_poll();
        printf("BENCH speaker: %u blocks in 3 s\n", plat_audio_blocks - b0);
    }
    printf("BENCH zone: %u bytes free\n", zone_free());
    mobj_t *mo = _g->player.mo;
#ifdef BENCH_SCAN
    scan(mo);
    return 1;
#endif
#ifdef BENCH_HIGH
    _g->highDetail = true;
#endif
    uint32_t views = 0, frames = 0;
    for (unsigned i = 0; i < sizeof spots / sizeof *spots; i++) {
        P_UnsetThingPosition(mo);
        mo->x = spots[i].x << FRACBITS;
        mo->y = spots[i].y << FRACBITS;
        mo->angle = spots[i].angle * (ANG90 / 90);
        P_SetThingPosition(mo);
        mo->z = mo->floorz = mo->sector->floorheight;
        mo->ceilingz = mo->sector->ceilingheight;
        _g->player.viewz = mo->z + (41 << FRACBITS);
        bench_drawsegs = bench_vissprites = bench_openings = 0;
        R_RenderPlayerView(&_g->player);
        printf("BENCH %u %s: %u drawsegs, %u vissprites, %u openings, zone %u bytes free\n", i, spots[i].name, bench_drawsegs, bench_vissprites, bench_openings, zone_free());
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
