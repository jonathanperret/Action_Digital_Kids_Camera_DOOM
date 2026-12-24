/* Random key presses on a simulated ladder:   cc -O2 -Wall -o /tmp/ladder_test tools/ladder_test.c && /tmp/ladder_test
 * The model adds conductances, as measured, with noise; it does not show how the real contacts behave. */
#include <stdio.h>
#include <stdlib.h>
#include "../firmware/port/ladder_vision211646.h"

static const double single[7] = { 131.4, 913.8, 513.8, 705.0, 254.3, 787.0, 6.0 };     /* UP DOWN BACK M SHUTTER PRINT POWER */

static double value(unsigned keys, double shutter)
{
    double g = 1;
    for (int i = 0; i < 7; i++) if (keys >> i & 1) g += 1023 / (i == 4 ? shutter : single[i]) - 1;
    return keys ? 1023 / g : 1022.8;
}
static unsigned feed(struct ladder *l, double v)
{
    /* a held key's readings span 3 to 7 counts; how fast they wander is not known: half of it is taken as the same for a whole burst */
    const double slow = 2.0 * rand() / RAND_MAX - 1.0;
    unsigned sum = 0, lo = 9999, hi = 0;
    for (unsigned i = 0; i < LADDER_BURST; i++) {
        double r = v + slow + 2.0 * rand() / RAND_MAX - 1.0;
        unsigned n = r < 0 ? 0 : r > 1023 ? 1023 : (unsigned)(r + 0.5);
        sum += n; if (n < lo) lo = n; if (n > hi) hi = n;
    }
    return ladder_feed(l, sum, hi - lo);
}
int main(void)
{
    static const unsigned sets[] = { 0, K_UP, K_DOWN, K_BACK, K_M, K_SHUTTER, K_PRINT, K_POWER, K_UP|K_BACK, K_UP|K_M, K_UP|K_SHUTTER,
        K_UP|K_SHUTTER|K_BACK, K_UP|K_SHUTTER|K_M, K_SHUTTER|K_BACK, K_SHUTTER|K_M, K_DOWN|K_BACK, K_DOWN|K_M, K_DOWN|K_PRINT,
        K_BACK|K_M, K_BACK|K_PRINT, K_M|K_PRINT, K_DOWN|K_SHUTTER };
    enum { N = sizeof sets / sizeof sets[0] };
    int failed = 0;
    for (int day = 0; day < 2; day++) {
        const double shutter = day ? 240 : 254.3;
        unsigned wrong[N] = {0}, seen[N] = {0}, total = 0, bad = 0;
        struct ladder l = {0};
        for (int i = 0; i < 5; i++) feed(&l, value(K_UP, shutter));
        unsigned now = 0;
        for (int n = 0; n < 200000; n++) {
            unsigned i = rand() % N, next = sets[i];
            /* one key at a time goes down or up */
            if (__builtin_popcount(next ^ now) != 1) { if (rand() % 8) continue; next = 0; i = 0; for (int k = 0; k < 4; k++) feed(&l, value(0, shutter)); }
            now = next;
            unsigned got = 0;
            for (int k = 0; k < 4; k++) got = feed(&l, value(now, shutter));
            seen[i]++; total++;
            if (got != now) { wrong[i]++; bad++; }
        }
        printf("SHUTTER at %.0f: %u of %u states wrong\n", shutter, bad, total);
        for (int i = 0; i < N; i++) if (wrong[i]) printf("  keys %02x: %u of %u\n", sets[i], wrong[i], seen[i]);
        if (!day && bad * 100 > total) failed = 1;
    }
    return failed;
}
