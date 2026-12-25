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

static uint8_t lut_y[256];       /* luma */
static uint16_t lut_vu[256];     /* V in the low byte, U in the high byte (this panel's NV21 is V,U) */
static const byte *lut_source;

static inline uint8_t clamp8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

void I_SetPallete_e32(const byte *pallete)
{
    if (!pallete) return;
    lut_source = pallete;
    for (unsigned i = 0; i < 256; i++) {
        const int r = pallete[i * 3 + 0], g = pallete[i * 3 + 1], b = pallete[i * 3 + 2];
        /* full-range BT.601 */
        const uint8_t y = clamp8((77 * r + 150 * g + 29 * b) >> 8);
        const uint8_t u = clamp8(128 + ((-43 * r - 85 * g + 128 * b) >> 8));
        const uint8_t v = clamp8(128 + ((128 * r - 107 * g - 21 * b) >> 8));
        lut_y[i] = y;
        lut_vu[i] = (uint16_t)(v | (u << 8));
    }
}

#if DOOM_STATS
static uint32_t stat_frames, stat_t0, stat_tics;
#endif

/* 120 source words -> 320 output columns: column x shows source word floor(x * 3 / 8), so every 3 words (w0 w1 w2) become the 8 columns
 * w0 w0 w0 w1 | w1 w1 w2 w2, with the colours of the even ones, w0 w0 w1 w2. Output row y shows source row y * 20 / 27.
 * The planes are in the panel's order: column x is line 319 - x, from the top down. In bands of 32 rows, so that a line gets a whole
 * line of the cache at a time; a word's column is made once and stored in the 2 or 3 lines that show it. */
#define BAND 32u

static void convert_view(const uint16_t *src, unsigned width, uint8_t *py, uint8_t *pvu, unsigned pitch)
{
    static const uint8_t first[3] = { 0, 3, 6 }, columns[3] = { 3, 3, 2 };
    for (unsigned top = 0; top < BOARD_VIEW_HEIGHT; top += BAND) {
        const unsigned rows = BOARD_VIEW_HEIGHT - top < BAND ? BOARD_VIEW_HEIGHT - top : BAND;       /* 32 or 24 */
        unsigned at[BAND];
        for (unsigned r = 0; r < rows; r++) at[r] = (top + r) * BOARD_DOOM_HEIGHT / BOARD_VIEW_HEIGHT * width;
        for (unsigned w = 0; w < SRC_WORDS; w++) {
            const uint16_t *s = src + w;
            const unsigned x = w / 3 * 8 + first[w % 3], n = columns[w % 3];
            uint32_t *dy = (uint32_t *)(py + (BOARD_LCD_WIDTH - 1 - x) * pitch + top);
            uint32_t *dc = (uint32_t *)(pvu + (BOARD_LCD_WIDTH / 2 - 1 - (x + 1) / 2) * pitch + top);
            for (unsigned r = 0; r < rows; r += 4) {
                const unsigned a = s[at[r]] & 0xffu, b = s[at[r + 1]] & 0xffu, c = s[at[r + 2]] & 0xffu, d = s[at[r + 3]] & 0xffu;
                const uint32_t luma = lut_y[a] | lut_y[b] << 8 | lut_y[c] << 16 | (uint32_t)lut_y[d] << 24;
                const uint32_t chroma = lut_vu[a] | (uint32_t)lut_vu[c] << 16;
                uint32_t *p = dy + r / 4;
                p[0] = luma;
                p -= pitch / 4;
                p[0] = luma;
                if (n == 3) p[-(int)(pitch / 4)] = luma;
                dc[r / 4] = chroma;
                if (w % 3 == 0) dc[(int)(r / 4) - (int)(pitch / 4)] = chroma;
            }
        }
    }
}

void I_FinishUpdate_e32(const byte *srcBuffer, const byte *pallete, const unsigned int width, const unsigned int height)
{
    if (!srcBuffer) return;
    if (pallete && pallete != lut_source) I_SetPallete_e32(pallete);

    const uint16_t *src = (const uint16_t *)srcBuffer;
    uint8_t *py, *pvu;
    const unsigned pitch = plat_view_planes(&py, &pvu);
    (void)height;
    convert_view(src, width, py, pvu, pitch);
    plat_view_present();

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
