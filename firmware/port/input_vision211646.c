/*
 * input_vision211646.c - key mapping for the Vision Print Camera 211646.
 *
 * All seven keys, POWER included, sit on one ADC resistor ladder, so exactly one key is seen at a time and POWER can never be a
 * modifier. Keys as printed on the camera: UP, DOWN, POWER on the left of the screen; BACK, M, PRINT on the right; SHUTTER on top.
 * (Strafing and weapon selection by direction are not available; the next weapon is a POWER tap.)
 *
 *                    in the game                         in a menu / message
 *   UP               walk forward (hold)                 up
 *   DOWN             walk backward (hold)                down
 *   BACK / M         turn left / right                   back (START) / enter (A)
 *   SHUTTER          fire (B)                            enter (A)
 *   PRINT            use / open doors (A)                value - (LEFT); M and BACK cannot do value +, so SHUTTER enters instead
 *   POWER, tap       next weapon (A+R)                   -
 *   POWER, hold 0.65 s  menu (START)
 *   POWER, hold 3 s     back to the memory card launcher if it started DOOM, or else power off (once the key is released)
 *
 * The SDK names BACK "EXIT" and M "MODE".
 * The meaning of a key is decided when it goes down and kept until it is released, so a key that closes the menu does not turn
 * into a turn the moment the menu is gone.
 */
#include <stdint.h>
#include <stdio.h>

#include <appotech/buttons.h>
#include <appotech/power.h>

#include "doomdef.h"
#include "global_data.h"
#include "launcher.h"
#include "plat.h"
#include "plat_input.h"

static uint32_t power_down_ms;
static unsigned power_state;        /* 0 idle, 1 held (candidate tap), 2 menu sent (counting to power-off) */
static unsigned power_armed;        /* the press that powered the camera on is ignored until it is released */
static uint32_t pulse_until;        /* timed virtual key */
static uint16_t pulse_keys;
static uint32_t last_state;
static int latched_menu;

void plat_input_init(void)
{
    plat_keys_reset();
    power_state = 0;
    power_armed = 0;
    pulse_until = 0;
    pulse_keys = 0;
    last_state = 0;
    latched_menu = 0;
}

void I_ProcessKeyEvents(void)
{
    struct apx_buttons_info bi;
    apx_buttons_get_info(&bi);
    const uint32_t s = bi.state;
    const uint32_t now = plat_ms();
    const int power = (s & APX_BUTTON_POWER) != 0;
    uint16_t keys = 0;

    if (s != last_state) {                  /* a key went down (or up): decide which mapping applies to it */
        latched_menu = _g->menuactive ? 1 : 0;
        last_state = s;
    }
    if (!power) power_armed = 1;

    if (power && power_armed) {
        if (power_state == 0) { power_state = 1; power_down_ms = now; }
        const uint32_t held = now - power_down_ms;
        if (power_state == 1 && held >= BOARD_POWER_MENU_MS) {
            power_state = 2;
            pulse_keys = KBIT(KEYD_START); pulse_until = now + 120u;
        }
        if (power_state == 2 && held >= BOARD_POWER_OFF_MS) {
            launcher_return();
            printf("power off requested\n");
            (void)apx_power_off();          /* waits for the key to be released, then cuts the power */
        }
    } else {
        if (power_state == 1 && power_armed && now - power_down_ms < BOARD_POWER_TAP_MS && !latched_menu) {
            pulse_keys = KBIT(KEYD_A) | KBIT(KEYD_R); pulse_until = now + 120u;     /* next weapon */
        }
        power_state = 0;
        if (latched_menu) {
            if (s & APX_BUTTON_UP)      keys |= KBIT(KEYD_UP);
            if (s & APX_BUTTON_DOWN)    keys |= KBIT(KEYD_DOWN);
            if (s & APX_BUTTON_SHUTTER) keys |= KBIT(KEYD_A);
            if (s & APX_BUTTON_MODE)    keys |= KBIT(KEYD_A);
            if (s & APX_BUTTON_PRINT)   keys |= KBIT(KEYD_LEFT);
            if (s & APX_BUTTON_EXIT)    keys |= KBIT(KEYD_START);
        } else {
            if (s & APX_BUTTON_UP)      keys |= KBIT(KEYD_UP);
            if (s & APX_BUTTON_DOWN)    keys |= KBIT(KEYD_DOWN);
            if (s & APX_BUTTON_EXIT)    keys |= KBIT(KEYD_LEFT);
            if (s & APX_BUTTON_MODE)    keys |= KBIT(KEYD_RIGHT);
            if (s & APX_BUTTON_PRINT)   keys |= KBIT(KEYD_A);
            if (s & APX_BUTTON_SHUTTER) keys |= KBIT(KEYD_B);
        }
    }

    if (pulse_until) {
        if ((int32_t)(now - pulse_until) >= 0) pulse_until = 0, pulse_keys = 0;
        else keys |= pulse_keys;
    }

    keys |= plat_host_keys();
    plat_post_keys(keys);
}
