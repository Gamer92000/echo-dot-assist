/* stopcheck.h says what and why */
#include "stopcheck.h"
#include <string.h>

#define MS(x) ((uint64_t)(x) * STOPCHECK_RATE / 1000)

float stopcheck_floor(const char *model)
{
    static const struct { const char *model; float floor; } floors[] = {
        { "alexa-de-DE", 0.70f },       /* measured: stopcheck.h */
    };
    for (size_t i = 0; model && i < sizeof floors / sizeof *floors; i++)
        if (!strcmp(model, floors[i].model)) return floors[i].floor;
    return 0;
}

void stopcheck_start(struct stopcheck *c, uint64_t det, float talker_db, float floor_db)
{
    c->det = det; c->voice_end = det; c->talker_db = talker_db; c->floor_db = floor_db;
}

int stopcheck_frame(struct stopcheck *c, uint64_t a, uint64_t n, float db, int vad)
{
    int voice = c->talker_db <= 0 && db >= c->talker_db - STOPCHECK_MARGIN_DB && db >= c->floor_db + STOPCHECK_FLOOR_DB && vad != 0;
    if (voice) {
        if (a >= c->det + MS(STOPCHECK_END_MS)) return STOPCHECK_NO;
        if (a + n > c->voice_end) c->voice_end = a + n;
    }
    return a + n >= c->voice_end + MS(STOPCHECK_QUIET_MS) ? STOPCHECK_YES : STOPCHECK_WAIT;
}
