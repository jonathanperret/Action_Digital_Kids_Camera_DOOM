/*
 * clocks.c - for tests (make BENCH=1 EXTRA_CFLAGS=-DBENCH_CLOCKS='...'): the last view of the bench drawn at other rates of the CPU's PLL (PLL1) and the RAM's (PLL2).
 * Each for a fraction of a second, then back to 144 and 100 MHz: nothing else, USB and the screen included, ever runs at them. A pair is good if the picture is the same.
 */
#if DOOM_BENCH && defined(BENCH_CLOCKS)
#include <stdio.h>

#include <platform.h>

#include "doomstat.h"
#include "global_data.h"
#include "r_draw.h"
#include "r_main.h"

#include "plat.h"

/* The RAM does not answer while a PLL changes, so this waits in one block of 32 bytes, from the instruction cache (docs/hardware/soc/clocks-power.md). */
#define CHANGE(name, rate, con, value) \
    __asm__(".section .text." #name ",\"ax\"\n.global " #name "\n" #name ":\n l.addi r6, r0, " value "\n l.addi r4, r0, 20000\n .balignl 32, 0x15000000\n" \
            " l.mtspr r0, r3, " rate "\n l.mtspr r0, r6, " con "\n l.addi r4, r4, -1\n l.sfnei r4, 0\n l.bf .-8\n l.nop\n l.jr r9\n l.nop\n.previous"); \
    void name(uint32_t twice_hz)
CHANGE(set_cpu, "0x885c", "0x8858", "0x1123");
CHANGE(set_ram, "0x8864", "0x8860", "0x1623");

static uint32_t picture(void)
{
    uint32_t h = 2166136261u;
    for (int y = 0; y < viewheight; y++) {
        const uint32_t *p = (const uint32_t *)(drawvars.byte_topleft + y * SCREENPITCH);
        for (int x = 0; x < 80; x++) h = (h ^ p[x]) * 16777619u;
    }
    return h;
}

static void rest(uint32_t ms) { const uint32_t t0 = plat_ms(); while (plat_ms() - t0 < ms) plat_poll(); }

static uint32_t draw(uint32_t *ticks)
{
    const uint32_t t0 = platform_ticks();
    for (int i = 0; i < 4; i++) R_RenderPlayerView(&_g->player);
    *ticks = platform_ticks() - t0;
    return picture();
}

void plat_clocks(void)
{
    static const uint16_t pairs[][2] = { BENCH_CLOCKS };       /* CPU, RAM, in MHz */
    uint32_t t, same = 0;
    for (int i = 0; i < 3; i++) { same = draw(&t); printf("CLOCKS 144 100: view %u us, picture %08x\n", (unsigned)(t * 15625u / 2048u), (unsigned)same); rest(200); }
    for (unsigned i = 0; i < sizeof pairs / sizeof *pairs; i++) {
        const uint32_t cpu = pairs[i][0], ram = pairs[i][1];
        printf("CLOCKS %u %u: trying\n", (unsigned)cpu, (unsigned)ram);
        rest(250);
        if (ram != 100u) set_ram(ram * 2000000u);
        if (cpu != 144u) set_cpu(cpu * 2000000u);
        const uint32_t h = draw(&t);
        if (cpu != 144u) set_cpu(288000000u);
        if (ram != 100u) set_ram(200000000u);
        const uint32_t again = picture();
        printf("CLOCKS %u %u: view %u us, picture %s\n", (unsigned)cpu, (unsigned)ram, (unsigned)(t * 15625u / 2048u), h != same ? "WRONG" : again != same ? "wrong when read again" : "good");
        rest(150);
    }
    printf("CLOCKS end\n");
}
#endif
