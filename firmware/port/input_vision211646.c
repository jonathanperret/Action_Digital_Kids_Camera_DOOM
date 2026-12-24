/*
 * input_vision211646.c - key mapping for the Vision Print Camera 211646.
 *
 * All seven keys, POWER included, sit on one ADC resistor ladder. ladder_vision211646.h tells several held together apart: walking, turning
 * and firing at once, among others. POWER hides every other key, so it can never be a modifier. Keys as printed on the camera: UP, DOWN,
 * POWER on the left of the screen; BACK, M, PRINT on the right; SHUTTER on top.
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
 *   POWER, hold 3 s     back to the memory card launcher if it started DOOM, or else power off (once the key is released); a gauge shows it coming from the menu on
 *
 * The meaning of each key is decided when it goes down and kept until it is released, so a key that closes the menu does not turn
 * into a turn the moment the menu is gone.
 */
#include <stdint.h>
#include <stdio.h>

#include <appotech/adc.h>
#include <appotech/buttons.h>
#include <appotech/power.h>
#include <appotech/soc.h>

#include "board.h"

#include "doomdef.h"
#include "global_data.h"
#include "ladder_vision211646.h"
#include "launcher.h"
#include "plat.h"
#include "plat_input.h"

static uint32_t power_down_ms;
static unsigned power_state;        /* 0 idle, 1 held (candidate tap), 2 menu sent (counting to power-off) */
static unsigned power_armed;        /* the press that powered the camera on is ignored until it is released */
static uint32_t pulse_until;        /* timed virtual key */
static uint16_t pulse_keys;
static struct ladder ladder;
static uint32_t last_burst;         /* ticks */
static unsigned menu_keys;          /* the keys that went down in a menu */
static unsigned last_keys;
static int power_in_menu;

void plat_input_init(void)
{
    plat_keys_reset();
    power_state = 0;
    power_armed = 0;
    pulse_until = 0;
    pulse_keys = 0;
    ladder = (struct ladder){0};
    last_burst = apx_ticks();
    menu_keys = last_keys = 0;
    power_in_menu = 0;
}

/* One reading of the ladder, about 0.1 ms; -1 if it did not end. The SDK's own reading, if one is under way, is ended first. */
static int read_ladder(void)
{
    const uint32_t start = apx_ticks();
    uint16_t value;
    int r;
    while ((r = apx_adc_begin(APX_ADC_BUTTONS, APX_BUTTON_ADC_CHANNEL)) > 0) {
        if (apx_ticks() - start > 16u) return -1;
        apx_buttons_poll();
    }
    if (r < 0) return -1;
    while ((r = apx_adc_result(APX_ADC_BUTTONS, &value)) == 0) { }      /* gives up by itself after 5 ms */
    return r > 0 ? value : -1;
}

/* The keys down. This is called about once per frame, too seldom for the SDK's one reading at a time: it takes a burst instead. */
static unsigned read_keys(void)
{
    if (apx_ticks() - last_burst < 328u) return ladder.keys;            /* 10 ms */
    last_burst = apx_ticks();
    uint32_t sum = 0, low = 0xffffu, high = 0;
    for (unsigned i = 0; i < LADDER_BURST; i++) {
        const int v = read_ladder();
        if (v < 0) return ladder.keys;
        sum += (uint32_t)v;
        if ((uint32_t)v < low) low = (uint32_t)v;
        if ((uint32_t)v > high) high = (uint32_t)v;
    }
    return ladder_feed(&ladder, sum, high - low);
}

void I_ProcessKeyEvents(void)
{
    const unsigned s = read_keys();
    const uint32_t now = plat_ms();
    const int power = (s & K_POWER) != 0;
    uint16_t keys = 0;

    const unsigned pressed = s & ~last_keys;        /* the keys that just went down: decide which mapping applies to them */
    menu_keys = (menu_keys & s & ~pressed) | (_g->menuactive ? pressed : 0u);
    if (pressed & K_POWER) power_in_menu = _g->menuactive ? 1 : 0;
    last_keys = s;
    if (!power) power_armed = 1;

    if (power && power_armed) {
        if (power_state == 0) { power_state = 1; power_down_ms = now; }
        const uint32_t held = now - power_down_ms;
        if (power_state == 1 && held >= BOARD_POWER_MENU_MS) {
            power_state = 2;
            pulse_keys = KBIT(KEYD_START); pulse_until = now + 120u;
        }
        if (power_state == 2) plat_power_gauge(held);
        if (power_state == 2 && held >= BOARD_POWER_OFF_MS) {
            launcher_return();
            printf("power off requested\n");
            (void)apx_power_off();          /* waits for the key to be released, then cuts the power */
        }
    } else {
        if (power_state == 1 && power_armed && now - power_down_ms < BOARD_POWER_TAP_MS && !power_in_menu) {
            pulse_keys = KBIT(KEYD_A) | KBIT(KEYD_R); pulse_until = now + 120u;     /* next weapon */
        }
        power_state = 0;
        plat_power_gauge(0);
        const unsigned m = menu_keys, g = s & ~menu_keys;
        if (s & K_UP)      keys |= KBIT(KEYD_UP);
        if (s & K_DOWN)    keys |= KBIT(KEYD_DOWN);
        if (m & K_SHUTTER) keys |= KBIT(KEYD_A);
        if (m & K_M)       keys |= KBIT(KEYD_A);
        if (m & K_PRINT)   keys |= KBIT(KEYD_LEFT);
        if (m & K_BACK)    keys |= KBIT(KEYD_START);
        if (g & K_BACK)    keys |= KBIT(KEYD_LEFT);
        if (g & K_M)       keys |= KBIT(KEYD_RIGHT);
        if (g & K_PRINT)   keys |= KBIT(KEYD_A);
        if (g & K_SHUTTER) keys |= KBIT(KEYD_B);
    }

    if (pulse_until) {
        if ((int32_t)(now - pulse_until) >= 0) pulse_until = 0, pulse_keys = 0;
        else keys |= pulse_keys;
    }

    keys |= plat_host_keys();
    plat_post_keys(keys);
}
