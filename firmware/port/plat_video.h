#ifndef PLAT_VIDEO_H
#define PLAT_VIDEO_H
#include <stdint.h>
void plat_planes(uint8_t **y, uint8_t **vu);     /* the planes to draw the next picture in */
int plat_present(void);   /* 1 = frame queued, 0 = dropped (display busy for 100 ms) */
#endif
