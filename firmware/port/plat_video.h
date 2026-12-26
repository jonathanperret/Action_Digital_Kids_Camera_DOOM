#ifndef PLAT_VIDEO_H
#define PLAT_VIDEO_H
#include <stdint.h>
void plat_planes(uint8_t **y, uint8_t **vu);     /* the planes to draw the next picture in */
/* The game's pictures, without tearing: the BOARD_VIEW_HEIGHT rows from BOARD_ORIGIN_Y, colour numbers in the panel's order
 * (platform_screen_colours_turned), BOARD_VIEW_HEIGHT bytes from a line to the next. */
uint8_t *plat_view(void);
int plat_view_present(const uint32_t palette[256]);
const uint8_t *plat_view_shown(void);           /* the last of them that was sent, as long as nothing else was drawn; or 0 */
uint8_t plat_nearest(int r, int g, int b);      /* the number of the nearest colour */
int plat_present(void);   /* 1 = frame queued, 0 = dropped (display busy for 100 ms) */
#endif
