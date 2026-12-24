/*
 * Everything specific to the Vision Print Camera 211646 (Action article 3222538, AppoTech JT5295) that the DOOM port needs
 * to know. The printer is not driven.
 */
#ifndef BOARD_VISION_211646_H
#define BOARD_VISION_211646_H

/* Panel (NV3030B, 240x320 native, mounted landscape): logical 320x240. */
#define BOARD_LCD_WIDTH   320u
#define BOARD_LCD_HEIGHT  240u

/* The display DMA wants NV21 planes with a 32-byte aligned pitch: 320 qualifies as it is. */
#define BOARD_NV21_PITCH  320u

/* GBADoom renders 240x160, but only as 120 distinct columns (every pixel is doubled in the engine's frame buffer).
 * They are scaled to 320x216 (8 output pixels per 3 source columns, 27 output rows per 20 source rows: 1.35x vertically,
 * 1.3% off the exact aspect ratio, so every row offset stays even for the NV21 chroma rows) and centred with 12 black rows above and below. */
#define BOARD_DOOM_WIDTH  240u
#define BOARD_DOOM_HEIGHT 160u
#define BOARD_VIEW_HEIGHT 216u
#define BOARD_ORIGIN_Y    ((BOARD_LCD_HEIGHT - BOARD_VIEW_HEIGHT) / 2u)

/* Name used in the boot banner. */
#define BOARD_NAME        "Vision print camera"

/* Boot / error text screen (port/plat.c): top-left of line 0, line pitch. */
#define BOARD_TEXT_X      16u
#define BOARD_TEXT_Y      70u
#define BOARD_TEXT_STEP   24u

/* POWER button gestures (milliseconds). POWER shares the key ladder here, so it never combines with another key. */
#define BOARD_POWER_TAP_MS      350u   /* released sooner than this = next weapon */
#define BOARD_POWER_MENU_MS     650u   /* held this long = menu key */
#define BOARD_POWER_OFF_MS     3000u   /* held this long = the end: the launcher, or off */

/* Key handling: input_vision211646.c (several keys at once: ladder_vision211646.h). */

#endif
