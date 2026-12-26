/*
 * i_system_jt5295.c - GBADoom's platform layer for the Vision Print Camera 211646.
 *
 * GBADoom keeps everything hardware dependent behind the *_e32 functions declared in i_system_e32.h. They are
 * implemented here, on top of platform.h.
 *
 * Frame format: the engine draws palette numbers in an array of unsigned short, two dots side by side in each, the left one in the low byte. The 3D view
 * writes the same number twice; the menus, the messages and the status bar, a dot at a time. That is Doom's own 320 x 200, and each dot of it is one of the
 * screen, 320 x 240: 20 black rows above and below.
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

/* ------------------------------------------------------------------ framebuffer handed to the engine */

static unsigned short framebuffer[SCREENPITCH * SCREENHEIGHT] DOOM_BUFFER __attribute__((aligned(16)));

/* One buffer: the engine draws in it, and convert_view takes the picture from it. */
unsigned short *I_GetBackBuffer(void)  { return framebuffer; }
unsigned short *I_GetFrontBuffer(void) { return framebuffer; }

int  I_GetVideoWidth_e32(void)  { return SCREENWIDTH; }
int  I_GetVideoHeight_e32(void) { return SCREENHEIGHT; }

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
static void count_frame(void);

/* The picture turned into the panel's order: column x is line 319 - x, from the top down.
 * Number 255 in every fourth row would start a run of equal pixels (platform.h): `last` stands for it there.
 * Most of the time goes to the cache (8 KB, 2 ways, lines of 16 bytes), so the picture is taken by whole columns, four at a time: its 240 rows stay in the
 * cache (SCREENPITCH, doomdef.h) for the 16 columns that a cache line has. */
static void __attribute__((noinline, optimize("O2"))) convert_view(const uint16_t *src, uint8_t *to)
{
    enum { LINE = BOARD_VIEW_HEIGHT / 4, PITCH = SCREENPITCH / 2 };      /* words */
    _Static_assert(BOARD_VIEW_HEIGHT == SCREENHEIGHT && BOARD_LCD_WIDTH == SCREENWIDTH * 2 && SCREENHEIGHT % 4 == 0 && SCREENPITCH % 2 == 0, "one to one");
    const uint32_t mark = 0xff000000u, low = 0x00ff00ffu, instead = (uint32_t)last << 24;
    const uint32_t *from = (const uint32_t *)(const void *)src;
    uint32_t *line = (uint32_t *)(void *)to + (BOARD_LCD_WIDTH - 4) * LINE;     /* of the fourth column */
    for (unsigned x = 0; x < BOARD_LCD_WIDTH; x += 4, from++, line -= 4 * LINE) {
        const uint32_t *s = from;
        uint32_t *l = line;
        for (unsigned y = 0; y < SCREENHEIGHT; y += 4, s += 4 * PITCH, l++) {
            const uint32_t a = s[0], b = s[PITCH], c = s[2 * PITCH], d = s[3 * PITCH];
            /* columns 0 and 2, then 1 and 3, of the upper two rows and of the lower two */
            const uint32_t ab02 = (a & low) | (b & low) << 8, ab13 = (a >> 8 & low) | (b & ~low);
            const uint32_t cd02 = (c & low) | (d & low) << 8, cd13 = (c >> 8 & low) | (d & ~low);
            uint32_t c0 = (ab02 & 0xffffu) | cd02 << 16, c2 = ab02 >> 16 | (cd02 & 0xffff0000u);
            uint32_t c1 = (ab13 & 0xffffu) | cd13 << 16, c3 = ab13 >> 16 | (cd13 & 0xffff0000u);
            if (__builtin_expect((c0 | c1 | c2 | c3) >= mark, 0)) {      /* one of them may be */
                if (c0 >= mark) c0 = (c0 & ~mark) | instead;
                if (c1 >= mark) c1 = (c1 & ~mark) | instead;
                if (c2 >= mark) c2 = (c2 & ~mark) | instead;
                if (c3 >= mark) c3 = (c3 & ~mark) | instead;
            }
            l[0] = c3;
            l[LINE] = c2;
            l[2 * LINE] = c1;
            l[3 * LINE] = c0;
        }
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

    count_frame();
}

static void count_frame(void)
{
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

/* ------------------------------------------------------------------ the melt */

static short melted[SCREENWIDTH];       /* how far down the old picture is on the screen */

void I_StartMelt(void) { memset(melted, 0, sizeof melted); }

/* The old picture is taken from the one sent last, which holds it as far down as `melted` says: the platform library has two pictures, and sends one
 * while the other is drawn. It moves by multiples of 4 rows, so that a byte keeps its place in a word and 255 stays out of every fourth (platform.h). */
int I_FinishMelt(const short *rows)
{
    const uint8_t *old = plat_view_shown();
    if (!old) return 0;
    uint8_t *to = plat_view();
    convert_view(framebuffer, to);
    for (unsigned x = 0; x < BOARD_LCD_WIDTH; x++) {
        const unsigned line = (BOARD_LCD_WIDTH - 1 - x) * SCREENHEIGHT, down = rows[x / 2] < 0 ? 0 : rows[x / 2] & ~3;
        memcpy(to + line + down, old + line + melted[x / 2], SCREENHEIGHT - down);
    }
    if (plat_view_present(palette))
        for (unsigned i = 0; i < SCREENWIDTH; i++) melted[i] = rows[i] < 0 ? 0 : rows[i] & ~3;
    count_frame();
    return 1;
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
