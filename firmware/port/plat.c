/*
 * plat.c - polling, frame planes and the boot/error text screen.
 *
 * The screen takes NV21 planes: a luma plane and an interleaved V,U plane, rows of BOARD_NV21_PITCH bytes. The platform library has two plane
 * sets and gives them in turn, so the engine can start the next frame while the previous one is still being sent. The engine's 8-bit
 * palette frame is turned into planes in i_system_jt5295.c, in the panel's own order, so that nothing tears; the text screen is sent row by row.
 */
#include <stdio.h>
#include <string.h>

#include <platform.h>

#include "plat.h"
#include "plat_video.h"

#define PITCH   BOARD_NV21_PITCH
#define ROWS    BOARD_LCD_HEIGHT

/* ------------------------------------------------------------------ polling */

void plat_poll(void)
{
    platform_service();          /* plat_audio_poll() too: I_InitSound */
}

uint32_t plat_ms(void)
{
    /* 32768 Hz ticks -> ms without a divide: x * 1000 / 32768 = x * 125 / 4096 */
    const uint32_t t = platform_ticks();
    return (t >> 12) * 125u + (((t & 4095u) * 125u) >> 12);
}

/* ------------------------------------------------------------------ frame planes */

static const uint8_t *view_shown;
const uint8_t *plat_view_shown(void) { return view_shown; }

void plat_planes(uint8_t **y, uint8_t **vu)
{
    view_shown = 0;             /* the same memory */
    if (platform_screen_planes(y, vu)) return;
    printf("the screen did not start\n");
    for (;;) plat_poll();
}

/* The gauge of vision-print-cam's own programs (rust-sdk/apx/src/hold.rs), at the same place: white on dark, the POWER key's symbol and a bar.
 * The engine draws every frame whole, so there is nothing to put back. */
static uint32_t gauge_ms;
void plat_power_gauge(uint32_t held) { gauge_ms = held; }

/* Pixel (x, y) of the screen is at luma[x * across + y * down]. With `chroma`, NV21: its colour, for an even x and y, is at chroma[x + y / 2 * PITCH].
 * Without, colour numbers. */
static void draw_gauge(uint8_t *luma, uint8_t *chroma, int across, int down)
{
    enum { W = 144, H = 32, X = ((BOARD_LCD_WIDTH - W) / 2) & ~1, Y = ((ROWS - H) / 2) & ~1, ICON = 21, BAR_X = 36, BAR_W = 96, BAR_Y = 11, BAR_H = 10 };
    static const uint64_t icon[ICON] = {        /* two bits a pixel, the left one lowest: how light it is */
        0x0001afe9000ull, 0x000bffff800ull, 0x007ffffff40ull, 0x01fff8bffd0ull, 0x03fff8bfff0ull, 0x0bfff8bfff8ull, 0x1ff5f8bd7fdull,
        0x2fe0b8b82feull, 0x2fd2f8be1feull, 0x3fc3f8bf0ffull, 0x3f87f8bf4bfull, 0x3f87ffff4bfull, 0x2fc3ffff0feull, 0x2fd2fffe1feull,
        0x1fe0bff82fdull, 0x0bf41a907f8ull, 0x03fe0002ff0ull, 0x01ffe56ffd0ull, 0x007ffffff40ull, 0x000bffff800ull, 0x0001afe9000ull,
    };
    const unsigned full = (gauge_ms < BOARD_POWER_OFF_MS ? gauge_ms : BOARD_POWER_OFF_MS) * BAR_W / BOARD_POWER_OFF_MS;
    uint8_t grey[256 / 8];      /* what shows a level: every level used below is a multiple of 8 */
    for (int v = 24; v <= 240; v += 8) grey[v / 8] = chroma ? (uint8_t)v : plat_nearest(v, v, v);
    for (int c = 0; c < W; c++)
        for (int r = 0; r < H; r++) {
            const int edge = c == 0 || c == W - 1 || r == 0 || r == H - 1, bar = c >= BAR_X && c < BAR_X + BAR_W && r >= BAR_Y && r < BAR_Y + BAR_H;
            unsigned v = edge ? 240 : bar ? ((unsigned)(c - BAR_X) < full ? 240 : 80) : 24;
            if (c >= 8 && c < 8 + ICON && r >= 5 && r < 5 + ICON) v = 24 + 72 * (icon[r - 5] >> (2 * (c - 8)) & 3);
            luma[(X + c) * across + (Y + r) * down] = grey[v / 8];
            if (chroma && !((c | r) & 1)) {
                uint8_t *vu = chroma + X + c + (Y + r) / 2 * PITCH;
                vu[0] = vu[1] = 128;
            }
        }
}

static uint8_t *view;

uint8_t *plat_view(void)
{
    view = platform_screen_colours_turned(BOARD_ORIGIN_Y, BOARD_VIEW_HEIGHT);
    if (!view) {
        printf("the screen did not start\n");
        for (;;) plat_poll();
    }
    return view;
}

int plat_view_present(const uint32_t palette[256])
{
    const int line = BOARD_VIEW_HEIGHT;     /* column x is line 319 - x, from row BOARD_ORIGIN_Y down */
    if (gauge_ms) draw_gauge(view + (BOARD_LCD_WIDTH - 1) * line - BOARD_ORIGIN_Y, 0, -line, 1);
    const int sent = platform_screen_send_colours_turned(BOARD_ORIGIN_Y, BOARD_VIEW_HEIGHT, palette);
    if (sent) view_shown = view;
    return sent;
}

int plat_present(void)
{
    if (gauge_ms) {
        uint8_t *y, *vu;
        plat_planes(&y, &vu);
        draw_gauge(y, vu, 1, PITCH);
    }
    return platform_screen_send();
}

void plat_display_clear(void)
{
    for (unsigned i = 0; i < 2; i++) {
        uint8_t *y, *vu;
        plat_planes(&y, &vu);
        memset(y, 0, PITCH * ROWS);
        memset(vu, 128, PITCH * ROWS / 2u);
        plat_present();
    }
}

/* ------------------------------------------------------------------ text screen */

/* 5x7 glyphs, column-major, bit 0 = top row. ASCII 0x20..0x5A, lower case is folded to upper case. */
static const uint8_t font[59][5] = {
    {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},
    {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x14,0x08,0x3E,0x08,0x14},{0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x00,0x56,0x36,0x00,0x00},
    {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},
    {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},
};

/* Draw at 2x scale into a luma plane. colour: luma value (255 white, 0 black). */
static void draw_text(uint8_t *p, unsigned x, unsigned y, const char *s, uint8_t colour)
{
    for (; *s; s++, x += 12) {
        unsigned c = (unsigned char)*s;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c < 0x20 || c > 0x5A) c = '?';
        const uint8_t *g = font[c - 0x20];
        for (unsigned col = 0; col < 5; col++)
            for (unsigned row = 0; row < 7; row++)
                if (g[col] & (1u << row))
                    for (unsigned dy = 0; dy < 2; dy++)
                        for (unsigned dx = 0; dx < 2; dx++) {
                            unsigned px = x + col * 2 + dx, py = y + row * 2 + dy;
                            if (px < BOARD_LCD_WIDTH && py < ROWS) p[py * PITCH + px] = colour;
                        }
    }
}

void plat_status(const char *l1, const char *l2, const char *l3, int error)
{
    uint8_t *y, *vu;
    plat_planes(&y, &vu);
    memset(y, error ? 0x30 : 0, PITCH * ROWS);
    memset(vu, 128, PITCH * ROWS / 2u);
    if (error) {               /* red-ish tint for errors: V high, U low */
        for (unsigned i = 0; i < PITCH * ROWS / 2u; i += 2) { vu[i] = 200; vu[i + 1] = 100; }
    }
    const char *lines[3] = { l1, l2, l3 };
    for (unsigned i = 0; i < 3; i++)
        if (lines[i]) draw_text(y, BOARD_TEXT_X, BOARD_TEXT_Y + i * BOARD_TEXT_STEP, lines[i], 255);
    plat_present();
}
