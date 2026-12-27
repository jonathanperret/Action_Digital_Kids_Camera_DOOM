/*
 * tour.c - for tests (make TOUR=8): the game plays itself through the whole episode, TOUR seconds in each map, the secret one included, to the end text.
 * It begins with the first saved game if there is one: several can share the maps.
 * The player cannot die, runs into things, turns, shoots and opens doors.
 */
#if DOOM_TOUR
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "doomstat.h"
#include "g_game.h"
#include "global_data.h"

#include "plat.h"
#include "plat_input.h"

uint16_t tour_keys(void)
{
    static uint32_t since, seed = 1;
    static int state = -1, map, leaving, over;
    const uint32_t now = plat_ms();
    if ((int)_g->gamestate != state || _g->gamemap != map) {
        state = _g->gamestate;
        map = _g->gamemap;
        since = now;
        leaving = 0;
        printf("TOUR: state %d map %d at %u ms\n", state, map, (unsigned)now);
    }
    const uint32_t t = now - since;
    const uint32_t beat = t / 256u;
    switch (state) {
    case GS_DEMOSCREEN:
        if (t > 1500u && !leaving) {
            leaving = 1;
            if (!strcmp(_g->savegamestrings[0], "EMPTY")) G_DeferedInitNew(sk_hard, 1, START_MAP);
            else { G_LoadGame(0); _g->gameaction = ga_nothing; }
        }
        return 0;
    case GS_LEVEL: {
        _g->player.cheats |= CF_GODMODE;
        if (t > DOOM_TOUR * 1000u) {
            if (!leaving) { leaving = 1; if (map == 3) G_SecretExitLevel(); else G_ExitLevel(); }
            return 0;
        }
        const uint32_t r = (seed + beat * 2654435761u) >> 24;
        uint16_t keys = r < 200 ? KBIT(KEYD_UP) : KBIT(KEYD_DOWN);
        if ((r & 7) == 1) keys |= KBIT(KEYD_LEFT);
        if ((r & 7) >= 6) keys |= KBIT(KEYD_RIGHT);
        if (beat & 1) keys |= (r & 16) ? KBIT(KEYD_A) : KBIT(KEYD_B);
        return keys;
    }
    case GS_FINALE:
        if (_g->finalestage == 1 && !over) { over = 1; printf("TOUR: the end\n"); }
        /* fall through */
    default:
        return t > 1500u && (beat & 3) == 0 ? KBIT(KEYD_B) : 0;
    }
}
#endif
