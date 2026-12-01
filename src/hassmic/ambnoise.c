/*
 * Ambient noise level (ambnoise.h).  The records sit at every 128 samples from
 * the stream's start; the phase is found by scanning, and found again when
 * frames stop decoding (a reopened stream).  Reporting: at most every 3 s when
 * the level moved a dB, else a 60 s heartbeat.
 */
#include "ambnoise.h"
#include "afemeta.h"
#include "board.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define ALPHA        0.01f    /* EMA per 8 ms frame: tau about 0.8 s */
#define REPORT_MS    3000
#define HEARTBEAT_MS 60000
#define REPORT_DB    1.0f
#define RESCAN_FAILS 3        /* this many bad frames in a row: the stream's phase is looked for again */

static atomic_int present = -1, enabled = 1;
static atomic_int level_mdb;            /* the filtered level, milli-dB, INT_MIN while none */
static void (*on_change)(void);

float ambnoise_filter(float ema, int valid, float rms_db)
{
    if (!valid) return ema;
    return isnan(ema) ? rms_db : ema + (rms_db - ema) * ALPHA;
}

static long long mono_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

int ambnoise_present(void)
{
    if (present >= 0) return present;
    present = board.afe_meta || getenv("HASSMIC_FAKE_AMBNOISE") ? 1 : 0;
    fprintf(stderr, "ambient noise: %s\n", present ? "available (AFE frame metadata), on unless switched off"
                                                  : "no frame metadata on this model");
    return present;
}

int ambnoise_enable(int set)
{
    if (set >= 0) atomic_store(&enabled, set != 0);
    return atomic_load(&enabled);
}

float ambnoise_db(void)
{
    if (!atomic_load(&enabled)) return NAN;
    const char *fake = getenv("HASSMIC_FAKE_AMBNOISE");
    if (fake) { FILE *f = fopen(fake, "r"); float v = NAN; if (f) { if (fscanf(f, "%f", &v) != 1) v = NAN; fclose(f); } return v; }
    int mdb = atomic_load(&level_mdb);
    return mdb == INT32_MIN ? NAN : mdb / 1000.0f;
}

void ambnoise_feed(const int16_t *s, int n)
{
    static int phase = -1, fails;
    static float ema = NAN, reported = NAN;
    static long long last_at;
    if (!atomic_load(&enabled)) { phase = -1; ema = reported = NAN; atomic_store(&level_mdb, INT32_MIN); return; }
    if (phase < 0) {                                     /* look for the records in the first two frames */
        for (int k = 0; k < AFEMETA_FRAME && k + AFEMETA_FRAME <= n; k++) {
            struct afemeta m;
            if (afemeta_frame(s + k, &m)) { phase = k; break; }
        }
        if (phase < 0) return;
    }
    for (int i = phase; i + AFEMETA_FRAME <= n; i += AFEMETA_FRAME) {
        struct afemeta m;
        if (!afemeta_frame(s + i, &m)) { if (++fails >= RESCAN_FAILS) { phase = -1; fails = 0; } continue; }
        fails = 0;
        ema = ambnoise_filter(ema, !m.playback && !m.muted, m.rms_db);
    }
    if (isnan(ema)) return;
    long long now = mono_ms();
    float v = roundf(ema);
    atomic_store(&level_mdb, (int)lrintf(ema * 1000));
    if ((fabsf(v - reported) >= REPORT_DB && now - last_at >= REPORT_MS) || now - last_at >= HEARTBEAT_MS) {
        reported = v; last_at = now;
        if (on_change) on_change();
    }
}

void ambnoise_start(void (*changed)(void))
{
    if (!ambnoise_present()) return;
    on_change = changed;    /* no thread: the capture thread feeds */
}
