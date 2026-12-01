/* ambnoise.c's filter: the EMA takes a frame's level, skips playback/mute frames. */
#include "ambnoise.h"
#include "board.h"
#include <math.h>
#include <stdio.h>

const struct board board = { 0 };           /* ambnoise_present is not exercised here */

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

int main(void)
{
    /* from nothing, the first valid frame is the level */
    float ema = ambnoise_filter(NAN, 1, -70.0f);
    CHECK(ema == -70.0f);

    /* it moves towards the new level and converges */
    for (int i = 0; i < 2000; i++) ema = ambnoise_filter(ema, 1, -40.0f);
    CHECK(fabsf(ema - -40.0f) < 0.5f);

    /* skipped frames (the Echo plays, the mics are off) leave it alone */
    float before = ema;
    for (int i = 0; i < 100; i++) ema = ambnoise_filter(ema, 0, -10.0f);
    CHECK(ema == before);

    /* and a NAN start with only skipped frames stays NAN: unknown, not zero */
    CHECK(isnan(ambnoise_filter(NAN, 0, -30.0f)));

    if (!fails) printf("ambnoise: all passed\n");
    return fails != 0;
}
