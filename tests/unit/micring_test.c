/* Exercise the reader with synthetic little-endian PCM and no real mixer or microphone. */
#include <assert.h>
#include <string.h>
#include "micring.c"

static unsigned char pcm[WINDOW * 2 + 1];  /* unaligned input */
static void feed(struct detector *d, int sample, int windows, long long *time)
{
    memset(pcm, 0, sizeof pcm);
    pcm[sizeof pcm - 2] = sample & 255;
    pcm[sizeof pcm - 1] = (unsigned short)sample >> 8;
    for (int i = 0; i < windows; i++, *time += 20) {
        consume(d, pcm + 1, 256, *time);
        consume(d, pcm + 257, 384, *time);
    }
}

static atomic_int stop;
static int reads, releases, closes, fail_release;
MixerHandle MixerOpenRecCh(const char *type, unsigned channels)
{
    assert(!strcmp(type, "micRaw") && channels == 4);
    return pcm;
}
void *MixerGetBufRec(MixerHandle h, int *status, unsigned *n)
{
    assert(h == pcm);
    *status = 0;
    ++reads;
    *n = reads == 1 ? 640 : 1;
    if (fail_release || reads == 2) atomic_store(&stop, 1);
    return pcm;
}
int MixerReleaseBufRec(MixerHandle h)
{
    assert(h == pcm);
    ++releases;
    return fail_release ? -1 : 0;
}
int MixerClose(MixerHandle h)
{
    assert(h == pcm);
    ++closes;
    return 0;
}

int main(void)
{
    struct detector d = {0};
    long long t = 5000;
    feed(&d, 0, 100, &t);
    assert(d.confirmed == UNKNOWN);
    feed(&d, 4, 6, &t);
    feed(&d, -4, 6, &t);
    assert(d.confirmed == UNKNOWN);
    feed(&d, -32768, 6, &t);
    assert(d.confirmed == ACTIVE);
    feed(&d, 0, 5, &t);
    assert(d.confirmed == ACTIVE);
    feed(&d, 0, 1, &t);
    assert(d.confirmed == ZERO);
    feed(&d, 5, 5, &t);
    assert(d.confirmed == ZERO);
    feed(&d, 5, 1, &t);
    assert(d.confirmed == ACTIVE);
    /* A backlog has samples but no elapsed time. */
    memset(pcm, 0, sizeof pcm);
    for (int i = 0; i < 50; i++) consume(&d, pcm, 640, t);
    assert(d.confirmed == ACTIVE);
    t += 100;
    feed(&d, 0, 1, &t);
    assert(d.confirmed == ZERO);
    feed(&d, 1, 1, &t);
    feed(&d, 0, 8, &t);
    assert(d.confirmed == UNKNOWN);
    feed(&d, -5, 6, &t);
    feed(&d, 0, 6, &t);
    assert(d.confirmed == ZERO);
    t += GAP_MS;
    feed(&d, 0, 50, &t);
    assert(d.confirmed == UNKNOWN);
    /* The mixer can block. Expire the hint even with no new callback. */
    atomic_store(&red_until, t + GAP_MS);
    assert(micring_red(t) && !micring_red(t + GAP_MS));
    monitor(&stop);
    assert(reads == 2 && releases == 2 && closes == 1 && !micring_red(t));
    atomic_store(&stop, 0);
    fail_release = 1;
    reads = releases = closes = 0;
    monitor(&stop);
    assert(reads == 1 && releases == 1 && closes == 1 && !micring_red(t));
    puts("mic ring: ok");
    return 0;
}
