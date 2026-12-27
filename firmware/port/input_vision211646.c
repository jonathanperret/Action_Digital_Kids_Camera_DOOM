/*
 * input_vision211646.c - key mapping for the Vision Print Camera 211646.
 *
 * All seven keys, POWER included, sit on one ADC resistor ladder. platform_keys() tells several held together apart: walking, turning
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
 *   POWER, hold 2 s     back to the memory card launcher if it started DOOM, or else power off (once the key is released); a gauge shows it coming from the menu on
 *
 * The meaning of each key is decided when it goes down and kept until it is released, so a key that closes the menu does not turn
 * into a turn the moment the menu is gone.
 */
#include <stdint.h>

#include <platform.h>

#include "doomdef.h"
#include "global_data.h"
#include "g_game.h"
#include "doomstat.h"
#include "plat.h"
#include "plat_input.h"

#if DOOM_TOUR
uint16_t tour_keys(void);
#endif

static uint32_t power_down_ms;
static unsigned power_state;        /* 0 idle, 1 held (candidate tap), 2 menu sent (counting to power-off) */
static unsigned power_armed;        /* the press that powered the camera on is ignored until it is released */
static uint32_t pulse_until;        /* timed virtual key */
static uint16_t pulse_keys;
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
    menu_keys = last_keys = 0;
    power_in_menu = 0;
}

/* While the game waits for a card. */
int plat_input_wait(void)
{
    static uint32_t since;          /* the last time it was not held */
    const uint32_t now = plat_ms();
    if (!(platform_keys() & PLATFORM_KEY_POWER)) since = now;
    const uint32_t held = now - since;
    plat_power_gauge(held >= BOARD_POWER_MENU_MS ? held : 0);
    if (held >= BOARD_POWER_OFF_MS) platform_exit();
    return held >= BOARD_POWER_MENU_MS;
}

void I_ProcessKeyEvents(void)
{
    const unsigned s = platform_keys();
    const uint32_t now = plat_ms();
    const int power = (s & PLATFORM_KEY_POWER) != 0;
    uint16_t keys = 0;

    const unsigned pressed = s & ~last_keys;        /* the keys that just went down: decide which mapping applies to them */
    menu_keys = (menu_keys & s & ~pressed) | (_g->menuactive ? pressed : 0u);
    if (pressed & PLATFORM_KEY_POWER) power_in_menu = _g->menuactive ? 1 : 0;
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
            platform_exit();        /* waits for the key to be released */
        }
    } else {
        if (power_state == 1 && power_armed && now - power_down_ms < BOARD_POWER_TAP_MS && !power_in_menu) {
            pulse_keys = KBIT(KEYD_A) | KBIT(KEYD_R); pulse_until = now + 120u;     /* next weapon */
        }
        power_state = 0;
        plat_power_gauge(0);
        const unsigned m = menu_keys, g = s & ~menu_keys;
        if (s & PLATFORM_KEY_UP)        keys |= KBIT(KEYD_UP);
        if (s & PLATFORM_KEY_DOWN)      keys |= KBIT(KEYD_DOWN);
        if (m & PLATFORM_KEY_SHUTTER)   keys |= KBIT(KEYD_A);
        if (m & PLATFORM_KEY_M)         keys |= KBIT(KEYD_A);
        if (m & PLATFORM_KEY_PRINT)     keys |= KBIT(KEYD_LEFT);
        if (m & PLATFORM_KEY_BACK)      keys |= KBIT(KEYD_START);
        if (g & PLATFORM_KEY_BACK)      keys |= KBIT(KEYD_LEFT);
        if (g & PLATFORM_KEY_M)         keys |= KBIT(KEYD_RIGHT);
        if (g & PLATFORM_KEY_PRINT)     keys |= KBIT(KEYD_A);
        if (g & PLATFORM_KEY_SHUTTER)   keys |= KBIT(KEYD_B);
    }

    if (pulse_until) {
        if ((int32_t)(now - pulse_until) >= 0) pulse_until = 0, pulse_keys = 0;
        else keys |= pulse_keys;
    }

#if DOOM_ONE_MAP && !DOOM_BENCH
    static int started;
    if (_g->gamestate == GS_DEMOSCREEN && !started) { started = 1; G_DeferedInitNew(sk_medium, 1, START_MAP); }
#endif
#if DOOM_BENCH
    if (!plat_bench()) return;
#endif
#ifdef WALK      /* a test that walks by itself, 3 s after the start of the game: this many tics forward, then after 2 s so many backward */
    {
        static const int walk[] = { WALK };
        const int t = _g->gamestate == GS_LEVEL ? _g->leveltime - 105 : -1;
        if (t >= 0 && t < walk[0]) keys |= KBIT(KEYD_UP);
        if (t >= walk[0] + 70 && t < walk[0] + 70 + walk[1]) keys |= KBIT(KEYD_DOWN);
        static int told;
        if (t >= 0 && t / 10 != told && _g->player.mo)
        {
            told = t / 10;
            printf("walk: tic %d, map %d, at %d %d %d, keys %x\n", t, _g->gamemap, _g->player.mo->x >> 16, _g->player.mo->y >> 16, _g->player.mo->z >> 16, (unsigned)keys);
        }
    }
#endif
#ifdef ROUTE     /* a test that plays by itself: steps of { what, a, b, c, d }; 'T' to map a at b, c, angle d; 'W' forward and 'B' backward for a tics; 'U' the use key; 'D' waits a tics */
    {
        static const short route[][5] = { ROUTE };
        static int step, since = -1, last;
        const int now = _g->gamestate == GS_LEVEL ? _g->leveltime : 0;
        if (now > 35 && step < (int)(sizeof route / sizeof *route) && now != last)
        {
            const short *r = route[step];
            last = now;
            if (since < 0)
            {
                since = now;
                printf("route: step %d, %c %d %d %d %d; map %d, at %d %d %d, health %d%s%s\n", step, r[0], r[1], r[2], r[3], r[4], _g->gamemap, _g->player.mo->x >> 16,
                       _g->player.mo->y >> 16, _g->player.mo->z >> 16, _g->player.health, _g->player.message ? ", " : "", _g->player.message ? _g->player.message : "");
                if (r[0] == 'T') G_TravelTo(r[1], r[2], r[3], r[4]);
            }
            if (now < since || now - since >= (r[0] == 'T' ? 10 : r[0] == 'U' ? 6 : r[1])) step++, since = -1;
        }
        if (step < (int)(sizeof route / sizeof *route) && since >= 0)
            keys |= route[step][0] == 'W' ? KBIT(KEYD_UP) : route[step][0] == 'B' ? KBIT(KEYD_DOWN) : route[step][0] == 'U' && now - since < 3 ? KBIT(KEYD_A) : 0;
    }
#endif
#if DOOM_TOUR
    keys = tour_keys();
#endif
    plat_post_keys(keys);
}
