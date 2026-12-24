/*
 * Between the key mapping (input_vision211646.c) and the engine.
 *
 * The mapping turns the keys down into a bit mask of GBADoom's virtual keys (KEYD_A + i) and hands it to
 * plat_post_keys(), which posts the key down / key up events for whatever changed.
 */
#ifndef PLAT_INPUT_H
#define PLAT_INPUT_H
#include <stdint.h>
#include "doomdef.h"

#define KBIT(k) (1u << ((k) - KEYD_A))

/* Called once per I_ProcessKeyEvents with the complete key mask of this moment. */
void plat_post_keys(uint16_t keys);

/* Forget the previous mask (plat_input_init). */
void plat_keys_reset(void);
#endif
