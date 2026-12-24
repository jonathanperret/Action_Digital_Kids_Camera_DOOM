/*
 * ladder_vision211646.h - several keys at once from the one key ladder of the Vision Print Camera 211646.
 *
 * Each key joins the line to ground through its own resistor, so keys held together read v = 1023 / (1 + sum(1023 / v_i - 1)). Singles and
 * pairs were measured on the camera (re/keys/README.md in github.com/jonathanperret/vision-print-cam); UP + SHUTTER + a turn and SHUTTER +
 * DOWN + a turn are computed from them. Arithmetic only: tools/ladder_test.c runs it on a computer.
 *
 * Told apart: UP, SHUTTER, or both, each with BACK or M; SHUTTER with DOWN; DOWN, BACK, M, PRINT up to two at once. Not told: DOWN and
 * PRINT beside UP, PRINT beside SHUTTER (the first key counts), and anything beside POWER, which hides all the others.
 */
#ifndef LADDER_VISION211646_H
#define LADDER_VISION211646_H
#include <stdint.h>

enum { K_UP = 1, K_DOWN = 2, K_BACK = 4, K_M = 8, K_SHUTTER = 16, K_PRINT = 32, K_POWER = 64 };

#define LADDER_BURST 4u             /* readings per call of ladder_feed */
#define LV(count) ((uint32_t)((count) * 8.0 + 0.5))     /* sums of two bursts are compared: eighths of a count */

struct ladder {
    unsigned keys;                  /* down now */
    uint32_t last;                  /* sum of the burst before, 0 = none */
    unsigned up_seen;               /* UP alone has read its usual value: only then are the 7 counts to UP + M believed */
    unsigned shutter_seen;          /* the same for SHUTTER alone, during this press: DOWN is 7 counts below */
};

/* The turn beside UP or SHUTTER: below `back` it is BACK, below `m` it is M. */
static inline unsigned ladder_turn(uint32_t v, uint32_t back, uint32_t m)
{
    return v < back ? K_BACK : v < m ? K_M : 0u;
}

static inline unsigned ladder_decode(struct ladder *l, uint32_t v)
{
    static const struct { uint16_t value; uint8_t keys; } far_apart[] = {
        { LV(371.8), K_BACK | K_M | K_PRINT }, { LV(418.2), K_BACK | K_M },    { LV(445.9), K_BACK | K_PRINT },
        { LV(483.6), K_BACK | K_DOWN },        { LV(513.8), K_BACK },          { LV(583.5), K_M | K_PRINT },
        { LV(650.8), K_M | K_DOWN },           { LV(705.0), K_M },             { LV(719.6), K_PRINT | K_DOWN },
        { LV(787.0), K_PRINT },                { LV(913.8), K_DOWN },          { LV(1022.8), 0 },
    };
    if (v < LV(40)) return K_POWER;
    if (v < LV(105)) {              /* UP + SHUTTER 94; with M 91, with BACK 87 (both computed). A turn already found holds on a little */
        const unsigned turn = l->keys & (K_BACK | K_M);
        return K_UP | K_SHUTTER | ladder_turn(v, turn == K_BACK ? LV(89.5) : turn == K_M ? LV(88) : LV(88.75), turn == K_M ? LV(92.25) : LV(91.75));
    }
    if (v < LV(140)) {              /* UP 131; with PRINT 126.5 (not read), M 124, BACK 116 */
        if (v >= LV(130)) l->up_seen = 1;
        const unsigned turn = ladder_turn(v, LV(120.5), (l->keys & K_M) ? LV(126) : LV(125.25));
        return K_UP | (turn == K_M && !l->up_seen ? 0u : turn);
    }
    if (v >= LV(175) && v < LV(280)) {      /* SHUTTER 254 (240 one day); with DOWN 247, PRINT 236 (not read), M 228, BACK 203 */
        const unsigned turn = ladder_turn(v, LV(210), LV(233));
        if (!(l->keys & K_SHUTTER)) l->shutter_seen = 0;
        if (!turn && v >= LV(251.5)) l->shutter_seen = 1;
        unsigned down;
        if (l->keys & K_DOWN)       /* it was down already: until the reading is back at the one without it */
            down = v < (turn == K_BACK ? LV(201) : turn == K_M ? LV(225.25) : LV(250.5));
        else
            down = !turn && l->shutter_seen && v >= LV(243) && v < LV(249.5);
        return K_SHUTTER | turn | (down ? K_DOWN : 0u);
    }
    for (unsigned i = 0; i < sizeof far_apart / sizeof far_apart[0]; i++) {
        const uint32_t at = far_apart[i].value;
        const uint32_t next = i + 1 < sizeof far_apart / sizeof far_apart[0] ? far_apart[i + 1].value : 0xffffu;
        if (v <= (at + next) / 2u) {
            if ((v > at ? v - at : at - v) <= LV(14)) return far_apart[i].keys;
            break;
        }
    }
    return l->keys;                 /* fits nothing: no change */
}

/* One burst: the sum of LADDER_BURST readings, and how far apart they were. Call it with bursts at least 10 ms apart: two in a row have to
 * agree, so that a contact on its way down or up is not taken for another key. Returns the keys down. */
static inline unsigned ladder_feed(struct ladder *l, uint32_t sum, uint32_t spread)
{
    const uint32_t last = l->last;
    if (spread > 8u) { l->last = 0; return l->keys; }
    l->last = sum + 1u;
    if (!last) return l->keys;
    const uint32_t before = last - 1u;
    if ((sum > before ? sum - before : before - sum) > 5u * LADDER_BURST) return l->keys;
    return l->keys = ladder_decode(l, sum + before);
}
#endif
