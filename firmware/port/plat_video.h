#ifndef PLAT_VIDEO_H
#define PLAT_VIDEO_H
#include <stdint.h>
void plat_planes(uint8_t **y, uint8_t **vu);     /* the planes to draw the next picture in */
/* The game's pictures, without tearing: the BOARD_VIEW_HEIGHT rows from BOARD_ORIGIN_Y, in the panel's order (platform_screen_planes_turned). */
unsigned plat_view_planes(uint8_t **y, uint8_t **vu);     /* the bytes from a line to the next */
int plat_view_present(void);
int plat_present(void);   /* 1 = frame queued, 0 = dropped (display busy for 100 ms) */
#endif
