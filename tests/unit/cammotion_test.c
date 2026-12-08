/* cammotion.c's detector: an empty room stays still, a lamp (the whole picture brighter) is no motion, a person is,
 * held 30 s; the dark is unknown. */
#include "cammotion.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned char f[CM_CELLS];
static void scene(int base, int noise) { for (int i = 0; i < CM_CELLS; i++) { int v = base + (i % 7) * 6 + (noise ? rand() % (2 * noise + 1) - noise : 0); f[i] = v < 0 ? 0 : v > 255 ? 255 : v; } }
static void person(int x0) { for (int y = 4; y < 24; y++) for (int x = x0; x < x0 + 6 && x < CM_GW; x++) f[y * CM_GW + x] = 30; }

int main(void)
{
    struct cm_det d; cm_reset(&d); int n, m; long long t = 0;
    for (int i = 0; i < 60; i++, t += 166) { scene(120, 2); m = cm_feed(&d, f, t, 5, 30000, &n); assert(m == 0); }
    for (int i = 0; i < 12; i++, t += 166) { scene(160, 2); m = cm_feed(&d, f, t, 5, 30000, &n); assert(m == 0); }   /* lamp on */
    for (int i = 0; i < 6; i++, t += 166) { scene(160, 2); person(i * 4); m = cm_feed(&d, f, t, 5, 30000, &n); }
    assert(m == 1 && n > 50);
    for (int i = 0; i < 60; i++, t += 166) { scene(160, 2); m = cm_feed(&d, f, t, 5, 30000, &n); }
    assert(m == 1);                                        /* held: 10 s later */
    for (int i = 0; i < 150; i++, t += 166) { scene(160, 2); m = cm_feed(&d, f, t, 5, 30000, &n); }
    assert(m == 0);
    for (int i = 0; i < CM_CELLS; i++) f[i] = 3;
    assert(cm_feed(&d, f, t, 5, 30000, &n) == -1);
    unsigned char c[CM_CELLS]; char l[2 + 2 * CM_CELLS + 1] = "g "; for (int i = 0; i < CM_CELLS; i++) snprintf(l + 2 + 2 * i, 3, "%02x", i & 255);
    assert(!cm_parse(l, c) && c[255] == 255 && c[256] == 0);
    printf("cammotion: ok\n");
    return 0;
}
