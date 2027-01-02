#include "audio.h"
#include "mixer_api.h"
#include <assert.h>
#include <unistd.h>

/* A 200 ms ring holding 10 ms chunks. Both the writer and the pickup poll advance the same simulated clock. */
enum { RATE = 48000, BYTES_MS = RATE * 2 / 1000, BLOCK = 10 * BYTES_MS, CAPACITY = 200 * BYTES_MS };
static unsigned clock_ms, pickup_ms, skip_attempts, opens, written, callbacks, first_consumed;

int earcon_test_sleep(useconds_t us)
{
    clock_ms += us / 1000;
    return 0;
}

static unsigned consumed(void)
{
    if (opens <= skip_attempts || clock_ms < pickup_ms) return 0;
    unsigned played = (clock_ms - pickup_ms) * BYTES_MS;
    return played < written ? played : written;
}

MixerHandle MixerOpenPlay(unsigned rate, unsigned channels, unsigned bits, const char *type)
{
    (void)rate; (void)channels; (void)bits; (void)type;
    opens++;
    written = 0;
    clock_ms = 0;
    return &written;
}

unsigned MixerGetNumBytes(MixerHandle h) { (void)h; return written - consumed(); }

void *MixerGetBufPlay(MixerHandle h, int *status, unsigned *n)
{
    static char buf[BLOCK];
    while (MixerGetNumBytes(h) + BLOCK > CAPACITY) clock_ms += 10;
    *status = 0;
    *n = sizeof buf;
    return buf;
}

int MixerReleaseBufPlay(MixerHandle h, unsigned n) { (void)h; written += n; return 0; }
int MixerFlush(MixerHandle h) { (void)h; written = 0; return 0; }
int MixerClose(MixerHandle h) { (void)h; return 0; }

static void started(unsigned lead_ms)
{
    assert(!lead_ms && !callbacks++);
    first_consumed = consumed();
    assert(first_consumed > 0);
}

static void check(unsigned duration_ms, unsigned pickup, unsigned missed)
{
    static short pcm[2 * RATE];
    opens = callbacks = first_consumed = 0;
    pickup_ms = pickup;
    skip_attempts = missed;
    play_earcon(pcm, duration_ms * (RATE / 1000), RATE);
    assert(opens == missed + 1 && callbacks == 1);
    assert(first_consumed <= 20 * BYTES_MS && !MixerGetNumBytes(NULL));
}

int main(void)
{
    audio_earcon_started = started;
    check(120, 0, 0);
    check(650, 0, 0);
    check(2000, 0, 0);
    check(10, 200, 1);  /* missed pickup, then a short sound drained all at once */
}
