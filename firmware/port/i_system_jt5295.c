/*
 * i_system_jt5295.c - GBADoom's platform layer for the Vision Print Camera 211646.
 *
 * GBADoom keeps everything hardware dependent behind the *_e32 functions declared in i_system_e32.h. They are
 * implemented here, on top of platform.h.
 *
 * Frame format: the engine renders 8-bit palette indices into an array of unsigned short, two identical indices per
 * word, so the 120-word-wide buffer is a 240x160 image. The display is fed NV21 planes (luma + interleaved V,U at half
 * resolution) which suits this engine well: pixels come in identical pairs, so one palette lookup gives the chroma
 * of a whole 2-pixel group and one halfword store writes two luma bytes.
 *
 * The panel is 320x240 landscape. The 120 distinct columns are scaled to 320 pixels (8 out per 3 in) and the 160 rows to 216 (27 per 20),
 * centred with black bars above and below.
 */
#include <stdint.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

#include <platform.h>

#include "doomtype.h"
#include "doomdef.h"
#include "d_event.h"
#include "d_main.h"
#include "i_system_e32.h"

#include "plat.h"
#include "plat_input.h"
#include "plat_video.h"

#define SRC_WORDS   120u                       /* SCREENWIDTH: words per source row */

/* ------------------------------------------------------------------ framebuffer handed to the engine */

#define FB_SHORTS (SRC_WORDS * BOARD_DOOM_HEIGHT)
static unsigned short framebuffer[FB_SHORTS] DOOM_BUFFER;

/* Front and back buffer are the same memory (as in the reference port): the screen melt then looks scruffy, nothing else. */
unsigned short *I_GetBackBuffer(void)  { return framebuffer; }
unsigned short *I_GetFrontBuffer(void) { return framebuffer; }

int  I_GetVideoWidth_e32(void)  { return (int)SRC_WORDS; }
int  I_GetVideoHeight_e32(void) { return (int)BOARD_DOOM_HEIGHT; }

void I_InitScreen_e32(void)       { }
void I_CreateBackBuffer_e32(void) { }
void I_BlitScreenBmp_e32(void)    { }
void I_CreateWindow_e32(void)     { }
void I_ClearWindow_e32(void)      { memset(framebuffer, 0, sizeof framebuffer); }

/* ------------------------------------------------------------------ palette -> luma / chroma tables */

static uint32_t palette[256];    /* as the screen's hardware takes it */
static const unsigned short *lut_source;     /* GBAPAL: 5 bits a colour, red lowest */
#define LEVEL(c, at) (((c) >> (at) & 31) << 3 | ((c) >> (at) & 31) >> 2)
static uint8_t last;             /* the number of the colour nearest to that of 255 */

/* The number of the palette's colour nearest to this one, but not 255 (see convert_view). */
uint8_t plat_nearest(int r, int g, int b)
{
    unsigned best = 0;
    int least = 1 << 30;
    for (unsigned i = 0; i < 255; i++) {
        const int dr = LEVEL(lut_source[i], 0) - r, dg = LEVEL(lut_source[i], 5) - g, db = LEVEL(lut_source[i], 10) - b;
        const int d = dr * dr + dg * dg + db * db;
        if (d < least) { least = d; best = i; }
    }
    return (uint8_t)best;
}

void I_SetPallete_e32(const unsigned short *pallete)
{
    if (!pallete) return;
    lut_source = pallete;
    for (unsigned i = 0; i < 256; i++) palette[i] = PLATFORM_COLOUR(LEVEL(pallete[i], 0), LEVEL(pallete[i], 5), LEVEL(pallete[i], 10));
    last = plat_nearest(LEVEL(pallete[255], 0), LEVEL(pallete[255], 5), LEVEL(pallete[255], 10));
}

#if DOOM_STATS
static uint32_t stat_frames, stat_t0, stat_tics;
#endif

/* 240 source columns -> 320 output columns: column x shows source column floor(x * 3 / 4), so every 3 words (two columns each, a b | c d | e f) become the 8
 * columns a a b c | d d e f. Output row y shows source row floor(y * 20 / 27).
 * The picture is colour numbers in the panel's order: column x is line 319 - x, from the top down. Number 255 in every fourth row would start a run of
 * equal pixels (platform.h): `last` stands for it there.
 * Most of the time goes to the cache (8 KB, 2 ways, lines of 16 bytes), so whole lines are written, and the 160 source rows stay in it from a word to the next.
 * 27 words of output, 108 rows, come from 80 source rows: `from` has where each row's is, in bytes. */
static void __attribute__((noinline, optimize("O2"))) convert_view(const uint16_t *src, uint8_t *to)
{
    enum { LINE = BOARD_VIEW_HEIGHT / 4 };      /* words */
    _Static_assert(BOARD_DOOM_HEIGHT == 160 && BOARD_VIEW_HEIGHT == 216, "the steps below");
    static uint16_t from[27 * 4];
    if (!from[27 * 4 - 1])
        for (unsigned r = 0; r < 27 * 4; r++) from[r] = (uint16_t)(r * 20 / 27 * SRC_WORDS * sizeof *src);
    const uint32_t mark = 0xff000000u, low = 0x00ff00ffu, instead = (uint32_t)last << 24;
    uint32_t *line = (uint32_t *)to + (BOARD_LCD_WIDTH - 1) * LINE;     /* of the word's first column */
    for (unsigned w = 0, which = 0; w < SRC_WORDS; w++) {
        /* its left pixel goes to l0 and l1, the right one to r0 and r1: three lines, or two for every third word */
        uint32_t *l0 = line, *l1 = which == 0 ? line - LINE : line;
        uint32_t *r0 = which == 0 ? line - 2 * LINE : line - LINE, *r1 = which == 1 ? line - 2 * LINE : r0;
        line -= which == 2 ? 2 * LINE : 3 * LINE;
        which = which == 2 ? 0 : which + 1;
        const byte *s = (const byte *)(src + w);
#define ROW(n) (*(const uint16_t *)(const void *)(s + f[n]))
        for (unsigned half = 0; half < 2; half++) {
            const uint16_t *f = from;
            for (unsigned r = 0; r < 27; r++, f += 4) {
                const uint32_t ac = ROW(0) | (uint32_t)ROW(2) << 16, bd = ROW(1) | (uint32_t)ROW(3) << 16;
                uint32_t left = (ac & low) | (bd & low) << 8, right = (ac >> 8 & low) | (bd & ~low);
                if (__builtin_expect((left | right) >= mark, 0)) {      /* one of them may be */
                    if (left >= mark) left = (left & ~mark) | instead;
                    if (right >= mark) right = (right & ~mark) | instead;
                }
                *l0++ = left;
                *l1++ = left;
                *r0++ = right;
                *r1++ = right;
            }
            s += 80 * SRC_WORDS * sizeof *src;
        }
#undef ROW
    }
}

void I_FinishUpdate_e32(const byte *srcBuffer, const unsigned short *pallete, const unsigned int width, const unsigned int height)
{
    if (!srcBuffer) return;
    if (pallete && pallete != lut_source) I_SetPallete_e32(pallete);

    const uint16_t *src = (const uint16_t *)srcBuffer;
    (void)height;
    (void)width;
    convert_view(src, plat_view());
    plat_view_present(palette);

#if DOOM_STATS
    stat_frames++;
    const uint32_t now = plat_ms();
    if (now - stat_t0 >= 5000u) {
        printf("stats: %u frames in %u ms (%u fps*10), %u tics, audio underruns %u\n", (unsigned)stat_frames,
               (unsigned)(now - stat_t0), (unsigned)(stat_frames * 10000u / (now - stat_t0)), (unsigned)stat_tics,
               plat_audio_underruns());
        stat_frames = 0; stat_t0 = now;
    }
#endif
}

/* ------------------------------------------------------------------ time: 35 tics per second from the 32.768 kHz counter */

int I_GetTime_e32(void)
{
    static uint32_t last, acc;
    static int tics;
    static uint32_t last_poll;

    const uint32_t now = platform_ticks();
    /* Poll about once a millisecond: USB, display DMA, sound. */
    if (now - last_poll >= 33u) { last_poll = now; plat_poll(); }

    acc += (now - last) * 35u;        /* ticks * 35; one tic = 32768 */
    last = now;
    while (acc >= 32768u) { acc -= 32768u; tics++; }
#if DOOM_STATS
    stat_tics = (uint32_t)tics;
#endif
    return tics;
}

/* ------------------------------------------------------------------ input
 *
 * The key mapping (input_vision211646.c) builds a mask of GBADoom's virtual keys and passes it to
 * plat_post_keys(), which posts the events for what changed since the previous call.
 */
static uint16_t keys_prev;

void plat_keys_reset(void) { keys_prev = 0; }

void plat_post_keys(uint16_t keys)
{
    const uint16_t changed = keys ^ keys_prev;
    if (!changed) return;
    for (unsigned k = KEYD_A; k <= KEYD_SELECT; k++) {
        if (changed & KBIT(k)) {
            event_t ev;
            ev.type = (keys & KBIT(k)) ? ev_keydown : ev_keyup;
            ev.data1 = (int)k;
            D_PostEvent(&ev);
        }
    }
    keys_prev = keys;
}

void I_StartWServEvents_e32(void) { }
void I_PollWServEvents_e32(void)  { }

/* ------------------------------------------------------------------ errors and exit */

void I_Error(const char *error, ...)
{
    char msg[96];
    va_list ap;
    va_start(ap, error);
    vsnprintf(msg, sizeof msg, error, ap);
    va_end(ap);
    printf("I_Error: %s\n", msg);

    /* Show the message on screen in 3 lines of up to 17 characters. */
    char l[3][18];
    memset(l, 0, sizeof l);
    for (unsigned i = 0; i < 51 && msg[i]; i++) l[i / 17][i % 17] = msg[i];
    plat_status(l[0], l[1][0] ? l[1] : 0, l[2][0] ? l[2] : 0, 1);
    for (;;) plat_poll();      /* never wfi: keeps USB alive so the camera can still be recovered */
}

void I_Quit_e32(void)
{
    for (;;) plat_poll();
}

/* ------------------------------------------------------------------ zone memory (GBADoom/source/z_zone.c) */
unsigned char doom_zone_storage[256 * 1024] DOOM_BUFFER;
