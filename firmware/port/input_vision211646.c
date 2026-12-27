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

#ifdef ROUTE
/* A test that plays by itself, by steps of { what, a, b, c, d }: 'T' to map a at b, c, angle d; 'W' forward and 'B' backward for a tics; 'U' the use key; 'D' waits a
 * tics; 'R' waits until the game has started again. 'G' walks to b, c in map a, and 'X' that way until a line there leads elsewhere: it opens what is in its way, and
 * shoots at the monsters that it sees. With one of these two it cannot die, and has bullets. */
#include "p_mobj.h"
#include "p_map.h"
#include "p_maputl.h"
#include "r_main.h"

bool P_CheckSight(mobj_t *t1, mobj_t *t2);

static uint32_t turn_to(mobj_t *mo, int32_t x, int32_t y, uint32_t *off)
{
    const int32_t by = (int32_t)(R_PointToAngle2(mo->x, mo->y, x, y) - mo->angle), most = ANG45 / 6;
    *off = by < 0 ? -(uint32_t)by : (uint32_t)by;
    mo->angle += by > most ? most : by < -most ? -most : by;
    return *off;
}

static uint32_t route_keys(void)
{
    static const struct { signed char what, a; short b, c; } route[] = { ROUTE };      /* what, then up to three numbers; T looks east */
    static int step, since = -1, last, still, tries;
    static int32_t x, y;
    const int steps = sizeof route / sizeof *route, now = _g->gamestate == GS_LEVEL ? _g->leveltime : 0;
    static uint32_t held;
    mobj_t *mo = _g->player.mo;
    if (step >= steps || !mo || now <= 35 || _g->gameaction != ga_nothing) return 0;
    if (now == last) return held;
    const short r[] = { route[step].what, route[step].a, route[step].b, route[step].c };
    const bool walks = r[0] == 'G' || r[0] == 'X' || r[0] == 'P', again = now < last;
    last = now;
    held = 0;
    static int32_t was_x, was_y;
    static int was_map;
    const bool led = was_map && !again && (was_map != _g->gamemap || P_AproxDistance(mo->x - was_x, mo->y - was_y) >> 16 > 60);
    was_x = mo->x, was_y = mo->y, was_map = _g->gamemap;
    if (led && walks)      /* somewhere else, maybe a step before the one that is for it */
    {
        printf("route: step %d led to map %d at %d %d\n", step, _g->gamemap, (int)(mo->x >> 16), (int)(mo->y >> 16));
        step += r[0] == 'G' && step + 1 < steps && route[step + 1].what == 'X' ? 2 : 1, since = -1;
        for (int i = step; i < steps && i < step + 12; i++)       /* it slid there early: on with the first step for this map */
            if ((route[i].what == 'G' || route[i].what == 'X') && route[i].a == _g->gamemap)
            {
                step = i;
                break;
            }
        return 0;
    }
    if (since < 0)
    {
        since = now;
        still = tries = 0;
        x = mo->x, y = mo->y;
        printf("route: step %d, %c %d %d %d; map %d, at %d %d %d, health %d%s%s\n", step, r[0], r[1], r[2], r[3], _g->gamemap, (int)(mo->x >> 16),
               (int)(mo->y >> 16), (int)(mo->z >> 16), _g->player.health, _g->player.message ? ", " : "", _g->player.message ? _g->player.message : "");
        if (r[0] == 'T') G_TravelTo(r[1], r[2], r[3], 0);
    }
    if (!walks)
    {
        if (again || (r[0] != 'R' && now - since >= (r[0] == 'T' ? 10 : r[0] == 'U' ? 6 : r[1]))) step++, since = -1;
        else held = r[0] == 'W' ? KBIT(KEYD_UP) : r[0] == 'B' ? KBIT(KEYD_DOWN) : r[0] == 'U' && now - since < 3 ? KBIT(KEYD_A) : 0;
        return held;
    }
    _g->player.cheats |= CF_GODMODE;
    if (_g->player.ammo[am_clip] < 20) _g->player.ammo[am_clip] = 50;
    const int moved = P_AproxDistance(mo->x - x, mo->y - y) >> 16;
    x = mo->x, y = mo->y;
    if (again)
    {
        step++, since = -1;
        return 0;
    }
    uint32_t off;
    mobj_t *near = NULL;
    int most = 700;
    for (int i = 0; i < _g->numsectors; i++)
        for (mobj_t *m = _g->sectors[i].thinglist; m; m = m->snext)
            if (m->flags & MF_COUNTKILL && m->health > 0 && P_AproxDistance(m->x - x, m->y - y) >> 16 < most && P_CheckSight(mo, m))
                near = m, most = P_AproxDistance(m->x - x, m->y - y) >> 16;
    if (near && tries < 700)
    {
        tries++;
        if (turn_to(mo, near->x, near->y, &off) < ANG45 / 6) held = KBIT(KEYD_B);
        return held;
    }
    const int32_t tx = r[2] * 65536, ty = r[3] * 65536;
    if (r[0] == 'P')            /* turns to the place, comes close if it can, and presses there */
    {
        if (!still && tries < 50 && ++tries && (P_AproxDistance(tx - x, ty - y) >> 16 > 44 || moved > 1))
            return held = turn_to(mo, tx, ty, &off) <= ANG45 / 6 && P_AproxDistance(tx - x, ty - y) >> 16 > 44 ? KBIT(KEYD_UP) : 0;
        if (turn_to(mo, tx, ty, &off) <= ANG45 / 6) held = ++still > 5 && still < 9 ? KBIT(KEYD_A) : 0;    /* it may still be down from the step before */
        if (still > 16) step++, since = -1;
        return held;
    }
    if (r[0] == 'G' && P_AproxDistance(tx - x, ty - y) >> 16 < (_g->player.bonuscount >= 4 ? 64 : 14))     /* there, or has just taken what is there */
    {
        step++, since = -1;
        return 0;
    }
    const int took = now - since, left = P_AproxDistance(tx - x, ty - y) >> 16;
    if (r[0] == 'G' && took > 180 && left < 48 + took / 20)      /* caught on a corner, but as good as there */
    {
        step++, since = -1;
        return 0;
    }
    if (turn_to(mo, tx, ty, &off) > ANG45 / 4) return 0;    /* turns first, so that it stays on its line */
    held = KBIT(KEYD_UP);
    if (moved > 1 && mo->z <= mo->floorz)       /* goes slowly over an edge: nothing slows it in the air, and it would miss the landing */
    {
        const uint32_t fine = R_PointToAngle2(0, 0, mo->momx, mo->momy) >> ANGLETOFINESHIFT;
        for (int ahead = 8; ahead <= 16 + moved * 10; ahead += 8)
            if (R_PointInSector(mo->x + ahead * finecosine[fine], mo->y + ahead * finesine[fine])->floorheight < mo->floorz - 24 * FRACUNIT) return held = 0;
    }
    if (moved > 3)      /* lets go of the key before a sharp turn: it slides ten times what it does in a tic */
    {
        const uint32_t way = R_PointToAngle2(0, 0, mo->momx, mo->momy);
        int32_t ax = tx, ay = ty;
        int far = left;
        for (int i = step; far < moved * 10; i++)
        {
            const bool more = route[i].what == 'G' && i + 1 < steps && (route[i + 1].what == 'G' || route[i + 1].what == 'X') && route[i + 1].a == r[1];
            const int32_t bx = more ? route[i + 1].b * 65536 : 0, by = more ? route[i + 1].c * 65536 : 0;
            const uint32_t bend = more ? R_PointToAngle2(ax, ay, bx, by) - way : route[i].what == 'X' ? 0 : ANG180;
            if (bend > ANG45 && bend < 0u - ANG45) return held = 0;
            if (!more) break;
            far += P_AproxDistance(bx - ax, by - ay) >> 16;
            ax = bx, ay = by;
        }
    }
    still = moved < 1 || still > 100 ? still + 1 : 0;
    if (still && still % 12 < 2) held = KBIT(KEYD_A);
    static int was_left;
    if (!still && took > 8 && took % 12 < 2 && left + 2 > was_left) held |= KBIT(KEYD_A);       /* slides along something: maybe that opens */
    was_left = left;
    if (still > 100 && still % 40 >= 20 && moved > 3) still = 0;     /* on its way again */
    if (still > 100) held = still % 40 < 8 ? KBIT(KEYD_DOWN) : still % 40 < 20 ? KBIT(still / 40 % 2 ? KEYD_L : KEYD_R) : held;     /* caught on something: back, then to one side */
    if (still > 320 || took > 1400)
    {
        printf("route: STUCK in step %d, map %d at %d %d, for %d %d\n", step, _g->gamemap, (int)(x >> 16), (int)(y >> 16), r[2], r[3]);
        step++, since = -1;
    }
    return held;
}
#endif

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

#if defined ROUTE || defined WALK || defined START_AT   /* tests: no title, no menu */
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
#ifdef ROUTE
    keys |= route_keys();
#endif
#if DOOM_TOUR
    keys = tour_keys();
#endif
    plat_post_keys(keys);
}
