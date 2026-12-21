/* On some Crumpet units gpio-privacy/state stays low with the button lit. As observed in
 * echo-dot-assist#332, micRaw goes digitally silent. This is a visual hint only. A mixer
 * fault can look the same, so the result must never control access to a microphone. */
#include "micring.h"
#include "mixer_api.h"
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

enum signal_level { UNKNOWN, ACTIVE, ZERO };
enum { WINDOW = 320, MIN_WINDOWS = 6, HOLD_MS = 100, GAP_MS = 250 };

struct detector {
    enum signal_level candidate, confirmed, window;
    unsigned samples, count;
    long long since, last, complete;
};

/* The LED thread checks this even when MixerGetBufRec blocks for up to 1.5 s. */
static atomic_llong red_until;
int micring_red(long long now_ms) { return now_ms < atomic_load(&red_until); }

static void observe(struct detector *d, enum signal_level level, long long now)
{
    if (level == UNKNOWN) {
        d->candidate = d->confirmed = UNKNOWN;
        d->count = 0;
        return;
    }
    if (level != d->candidate) {
        d->candidate = level;
        d->since = now;
        d->count = 0;
    }
    if (d->count < MIN_WINDOWS) d->count++;
    /* Require both elapsed time and samples. A silent start or queued burst cannot arm
     * the indicator. After a gap, establish a fresh active baseline before showing red. */
    if (d->count >= MIN_WINDOWS && now - d->since >= HOLD_MS &&
        (level == ACTIVE || d->confirmed != UNKNOWN)) d->confirmed = level;
}

/* Measured output was ~32 kB/s despite the four-channel request. Carry only the
 * classification and sample count across mixer buffers, never a copy of the PCM. */
static void consume(struct detector *d, const unsigned char *p, unsigned bytes, long long now)
{
    if (now - d->last >= GAP_MS || (d->complete && now - d->complete >= GAP_MS)) *d = (struct detector){0};
    d->last = now;
    for (unsigned i = 0; i < bytes; i += 2) {
        if (!d->samples) d->window = ZERO;
        int v = p[i] | (p[i + 1] << 8);
        if (v >= 32768) v -= 65536;
        if (v < -4 || v > 4) d->window = ACTIVE;
        else if (v && d->window == ZERO) d->window = UNKNOWN;
        if (++d->samples == WINDOW) {
            d->complete = now;
            observe(d, d->window, now);
            d->samples = 0;
        }
    }
}

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* One owner for this stream. No blocking mixer call on micAsr or under core_lock. */
static void *monitor(void *arg)
{
    atomic_int *quit = arg;
    int delay = 1;
    while (!atomic_load(quit)) {
        MixerHandle raw = MixerOpenRecCh(MIXER_REC_RAW, 4);
        struct detector d = {0};
        while (raw && !atomic_load(quit)) {
            int status = 0;
            unsigned bytes = 0;
            const unsigned char *p = MixerGetBufRec(raw, &status, &bytes);
            if (!p) break;
            long long now = now_ms();
            int valid = bytes && !(bytes & 1);
            if (valid) consume(&d, p, bytes, now);
            if (MixerReleaseBufRec(raw) < 0 || !valid) break;
            atomic_store(&red_until, d.confirmed == ZERO ? d.complete + GAP_MS : 0);
            if (d.confirmed != UNKNOWN) delay = 1;
        }
        atomic_store(&red_until, 0);
        if (raw) MixerClose(raw);
        if (atomic_load(quit)) break;
        if (delay == 1) fprintf(stderr, "mic ring: micRaw unavailable, retrying\n");
        sleep(delay);
        if (delay < 16) delay *= 2;
    }
    return NULL;
}

void micring_start(atomic_int *quit)
{
    pthread_t t;
    if (pthread_create(&t, NULL, monitor, quit)) fprintf(stderr, "mic ring: cannot start reader\n");
    else {
        pthread_detach(t);
        fprintf(stderr, "mic ring: local micRaw indicator enabled\n");
    }
}
