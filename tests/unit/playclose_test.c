/* audio_mixer.c's play_close (issue #226) before a mixer of the test's, on the test's clock: MixerDrain returns at
 * once, as on the device, MixerGetNumBytes falls as the mixer takes the stream, and what it took sounds LATENCY later
 * (the Dot 2's 95 ms, board.music_latency_ms).  A follow-up listens as soon as play_close returns: the speaker has to
 * be silent by then, and the close itself PLAY_TAIL_MS past (the order the reporter tried).  A chime before its
 * message waits for the queue alone, and a wake word, the button or a "stop" meanwhile (core_tts_flushing) ends either
 * wait at once and drops what is left. */
#include <stdio.h>
#include <string.h>
#include <time.h>

static int t_usleep(unsigned us);
#define usleep t_usleep
#include "../../src/hassmic/audio_mixer.c"
#undef usleep

static int fails;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

#define BPMS 96                     /* 48 kHz mono s16: bytes a millisecond */
#define RING (800 * BPMS)           /* 16 blocks of 50 ms */
#define LATENCY 95

static long now_ms, pickup, cut_at, silent_at, closed_at;
static int stuck, queued, flushed, closed, drained;
static char block[50 * BPMS];

/* one millisecond of the mixer's */
static void tick(void)
{
    now_ms++;
    if (stuck || now_ms < pickup || !queued) return;
    queued -= queued < BPMS ? queued : BPMS;
    silent_at = now_ms + LATENCY;
}
static int t_usleep(unsigned us) { for (unsigned i = 0; i < us / 1000; i++) tick(); return 0; }

MixerHandle MixerOpenPlay(unsigned r, unsigned c, unsigned b, const char *type) { (void)r; (void)c; (void)b; (void)type; return block; }
void *MixerGetBufPlay(MixerHandle h, int *status, unsigned *n)
{
    (void)h; *status = 0; *n = sizeof block;
    while (queued + (int)sizeof block > RING) tick();       /* full: waits for a block */
    return block;
}
int MixerReleaseBufPlay(MixerHandle h, unsigned n) { (void)h; queued += (int)n; return 0; }
int MixerDrain(MixerHandle h) { (void)h; drained++; return 0; }
int MixerFlush(MixerHandle h) { (void)h; flushed++; queued = 0; return 0; }
int MixerClose(MixerHandle h) { (void)h; closed++; closed_at = now_ms; return 0; }
unsigned MixerGetNumBytes(MixerHandle h) { (void)h; return (unsigned)queued; }
int core_tts_flushing(void) { return cut_at && now_ms >= cut_at; }

/* the rest of audio_mixer.c's calls, not used here */
MixerHandle MixerOpenRec(const char *t) { (void)t; return NULL; }
void *MixerGetBufRec(MixerHandle h, int *s, unsigned *n) { (void)h; (void)s; (void)n; return NULL; }
int MixerReleaseBufRec(MixerHandle h) { (void)h; return 0; }
unsigned MixerGetRate(MixerHandle h) { (void)h; return 0; }
unsigned MixerGetNumCh(MixerHandle h) { (void)h; return 0; }
unsigned MixerGetSampleSizeBits(MixerHandle h) { (void)h; return 0; }
void core_run(char *const argv[], char *out, size_t n) { (void)argv; if (n) out[0] = 0; }
void core_spawn(char *const argv[]) { (void)argv; }
const struct board board;

/* ms of a reply written, then closed; returns how long the close took.  cut: that long into the close */
static long reply(int ms, enum play_end how, long cut)
{
    static char pcm[3000 * BPMS];
    now_ms = 1000; queued = flushed = closed = drained = 0; cut_at = 0; silent_at = 0; pickup = now_ms + 20;
    play_open(48000, 1);
    play_write(pcm, (size_t)ms * BPMS);
    long t = now_ms;
    if (cut >= 0) cut_at = t + cut;
    play_close(how);
    play_close(how);                                        /* closed already: nothing */
    return now_ms - t;
}

int main(void)
{
    long t = reply(2500, PLAY_OUT, -1);
    printf("     a reply of 2.5 s: closed after %ld ms, the speaker silent %ld ms before\n", t, now_ms - silent_at);
    check(!queued && silent_at && now_ms >= silent_at, "a reply's end: the speaker is silent before the close returns");
    check(t <= 800 + PLAY_TAIL_MS + 2 * PLAY_STEP_MS, "... within the ring and the tail");
    check(drained == 1 && closed == 1 && !flushed, "... drained, closed once, nothing dropped");
    check(now_ms - closed_at >= PLAY_TAIL_MS, "... the tail after the close, not before it");

    t = reply(120, PLAY_OUT, -1);
    check(!queued && silent_at && now_ms >= silent_at && t < 400, "a reply of 120 ms, not picked up yet at the close: heard out too");

    t = reply(400, PLAY_NEXT, -1);
    check(!queued && !flushed && t >= 400 && t <= 400 + 20 + PLAY_STEP_MS, "a chime before its message: the queue alone, no tail");

    t = reply(2500, PLAY_OUT, 100);
    check(t <= 100 + PLAY_STEP_MS && flushed == 1 && closed == 1 && !queued, "a wake word while the queue drains: the rest dropped, at once");
    t = reply(2500, PLAY_OUT, 0);
    check(t == 0 && flushed == 1 && closed == 1, "... cut as the close begins: no wait at all");
    t = reply(400, PLAY_NEXT, 50);
    check(t <= 50 + PLAY_STEP_MS && flushed == 1, "... during a chime");
    t = reply(120, PLAY_OUT, 200);
    check(t <= 200 + PLAY_STEP_MS && closed == 1 && now_ms > closed_at && now_ms - closed_at < PLAY_TAIL_MS, "... in the tail: the tail ends");

    t = reply(700, PLAY_CUT, -1);
    check(t == 0 && flushed == 1 && !drained && closed == 1, "a cut: dropped and closed without a wait");

    stuck = 1;
    t = reply(700, PLAY_OUT, -1);
    check(t == PLAY_DRAIN_MS + PLAY_TAIL_MS && closed == 1, "a mixer that takes nothing: given up after PLAY_DRAIN_MS");

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
