/* Device backend: capture micAsr and play on the TTS stream through libmixerAPI, so the AEC reference stays intact. */
#include "resample.h"
#include "audio.h"
#include "board.h"
#include "core.h"
#include "logread.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "mixer_api.h"
#include "mixsteer.h"

static MixerHandle cap, play;
static int cap_held;

int cap_open(void)
{
    cap = MixerOpenRec(MIXER_REC_ASR);
    if (!cap) return -1;
    fprintf(stderr, "audio: micAsr rate=%u ch=%u bits=%u\n", MixerGetRate(cap), MixerGetNumCh(cap), MixerGetSampleSizeBits(cap));
    return 0;
}

/* The micAsr stream never pauses while it is healthy (a block every few ms, silence included).  Seen 2026-09-25 on the
 * installed Echo: hassmic sat for hours on a stream the mixer had given up on ("InCapture-GetReadBuff:
 * reason=EmptyQueueHungUp" in logcat, every read NULL, wake word and capture dump dead, buttons still fine); a restart of
 * hassmic alone brought it back.  So after STALL_READS empty reads in a row (up to 1.5 s each) the stream is reopened. */
#define STALL_READS 3

int cap_read(const void **data)
{
    static int empty;
    int status = 0; unsigned n = 0;
    if (cap_held) { MixerReleaseBufRec(cap); cap_held = 0; }
    void *p = cap ? MixerGetBufRec(cap, &status, &n) : NULL;
    if (!p) {
        if (++empty >= STALL_READS) {
            fprintf(stderr, "audio: micAsr delivers nothing (status %d), reopening\n", status);
            if (cap) MixerClose(cap);
            cap = NULL;
            if (cap_open() < 0) { fprintf(stderr, "audio: micAsr reopen failed, trying again\n"); sleep(1); }
            empty = 0;
        }
        return 0;
    }
    empty = 0; cap_held = 1; *data = p;
    return n;
}

void cap_close(void)
{
    if (cap_held) MixerReleaseBufRec(cap);
    if (cap) MixerClose(cap);
    cap = NULL; cap_held = 0;
}

static atomic_int music_q16 = 65536, tts_q16 = 65536, call_q16 = 65536;     /* audio_*_gain; 1 = 65536 */
static int q16(float g) { return (int)lroundf((g < 0 ? 0 : g > 1 ? 1 : g) * 65536); }
void audio_music_gain(float g) { atomic_store(&music_q16, q16(g)); }
void audio_tts_gain(float g) { atomic_store(&tts_q16, q16(g)); }
void audio_call_gain(float g) { atomic_store(&call_q16, q16(g)); }

/* Every writer hands whole samples (decoders, WAV in whole frames, Home Assistant's and Wyoming's chunks), and the
 * callers cut at whole samples; a lone odd byte (a buffer of 1) passes unscaled rather than as whatever the buffer held.
 * The gain glides (resample.c gain_glide), from the target at each open: a step from one buffer to the next clicked */
static float gain_of(atomic_int *q) { return (float)atomic_load(q) / 65536; }
static float play_g; static unsigned play_per_s;

int play_open(unsigned rate, unsigned channels)
{
    play = MixerOpenPlay(rate, channels, 16, MIXER_PLAY_TTS);
    play_g = gain_of(&tts_q16); play_per_s = rate * channels;
    return play ? 0 : -1;
}

int play_write(const void *data, size_t len)
{
    const char *p = data;
    while (len) {
        int status = 0; unsigned capb = 0;
        char *buf = MixerGetBufPlay(play, &status, &capb);
        if (!buf) return -1;
        unsigned n = (len < capb ? len : capb) & ~1u;              /* whole samples: the gain works on s16 */
        if (!n) n = len < capb ? len : capb;
        gain_glide(buf, p, n, play_per_s, &play_g, gain_of(&tts_q16));
        MixerReleaseBufPlay(play, n);
        p += n; len -= n;
    }
    return 0;
}

/* MixerDrain returns at once (as for earcons, play_earcon_while), and a close right after it had the core go on to the
 * follow-up while the mixer still played the end of the question, which the follow-up then heard (issue #226, a Dot 2:
 * the last frame 549 ms after the switch to listening).  So the queue first, by the mixer's own count: the TTS ring is
 * 16 blocks of 50 ms at every rate (MixerOpenPlayAdv, the same in all six mixer models' libmixerAPI.so), so
 * PLAY_DRAIN_MS is only reached where the mixer takes nothing.
 * With the queue alone a short transient still opened the follow-up in micRaw and micAsr; 200 ms more after the close
 * and it was gone, a "Ja" at the cue still heard (the reporter's Dot 2).  Where it comes from is open: the close
 * itself, or what the mixer and the output still hold once the count is 0 (46-122 ms by model,
 * board.music_latency_ms; the Dot 2's 95).  So the wait comes after the close, as it was tried, and covers both.  Only
 * at a reply's end (PLAY_OUT): between a chime and its message it would be a gap.
 * A wake word, the button or a "stop" meanwhile (core_tts_flushing) ends either wait and drops what is left: its
 * request starts only once this returns, and the reply would play on under it. */
#define PLAY_DRAIN_MS 2000
#define PLAY_TAIL_MS  200
#define PLAY_STEP_MS  10
void play_close(enum play_end how)
{
    if (!play) return;
    if (how != PLAY_CUT) {
        MixerDrain(play);
        for (int t = 0; t < PLAY_DRAIN_MS && MixerGetNumBytes(play) > 0 && !core_tts_flushing(); t += PLAY_STEP_MS) usleep(PLAY_STEP_MS * 1000);
    }
    if (how == PLAY_CUT || core_tts_flushing()) MixerFlush(play);
    MixerClose(play);
    play = NULL;
    for (int t = 0; how == PLAY_OUT && t < PLAY_TAIL_MS && !core_tts_flushing(); t += PLAY_STEP_MS) usleep(PLAY_STEP_MS * 1000);
}

int play_queued_ms(void) { return play && play_per_s ? (int)((long long)MixerGetNumBytes(play) * 500 / play_per_s) : 0; }

/* Music streams (Sendspin, Bluetooth speaker).  The queue is modelled: bytes written minus bytes that real time has
 * consumed since the stream started draining (at the sample rate; MixerGetBufPlay blocks once its ring is full).  The
 * music streams' model is steered towards MixerGetNumBytes (mixsteer.h, issue #225): what the model alone would never
 * see, an output that drains at a rate of its own or stalls, shows there. */
struct stream { MixerHandle h; unsigned bps; long long t0, written; atomic_int *gain; float g; int steer; struct mixsteer ms; const char *name; };   /* g: the glide's now */
static struct stream music = { .gain = &music_q16, .steer = 1, .name = "music" }, bt = { .gain = &music_q16, .steer = 1, .name = "Bluetooth speaker" },
                     voip = { .gain = &call_q16, .name = "Voip" }, plug = { .gain = &music_q16, .steer = 1, .name = "plugin music" };

static long long raw_us(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static int s_open(struct stream *s, unsigned rate, unsigned channels, const char *type)
{
    s->h = MixerOpenPlay(rate, channels, 16, type);
    s->bps = rate * channels * 2; s->t0 = 0; s->written = 0; s->g = gain_of(s->gain);
    return s->h ? 0 : -1;
}

static long long s_queued_us(struct stream *s)
{
    if (!s->h || !s->t0) return 0;
    long long now = raw_us(), q = s->written * 1000000 / s->bps - (now - s->t0);
    if (q < 0) { s->t0 = 0; s->written = 0; return 0; }         /* ran dry: the model restarts with the next write */
    if (s->steer && ms_due(&s->ms, now)) {
        int was = s->ms.locked;
        long long d = ms_update(&s->ms, (long long)MixerGetNumBytes(s->h) * 1000000 / s->bps, q, now);
        s->t0 += d; q += d;
        if (s->ms.locked > 0 && !was)
            LOGT(LOG_MUSIC, "audio: %s stream: the mixer counts %+.1f ms against the model, the model steered onto the count\n",
                    s->name, s->ms.base / 1000);
        else if (s->ms.locked < 0 && !was)
            fprintf(stderr, "audio: %s stream: the mixer's count never moved, the model alone\n", s->name);
        if (q < 0) { s->t0 = 0; s->written = 0; return 0; }
    }
    return q;
}

static int s_write(struct stream *s, const void *data, size_t len)
{
    const char *p = data;
    if (!s->h) return -1;
    s_queued_us(s);
    if (!s->t0) { s->t0 = raw_us(); ms_reset(&s->ms, s->t0, 1); }        /* onto the mixer's count, every model (mixsteer.h) */
    while (len) {
        int status = 0; unsigned capb = 0;
        char *buf = MixerGetBufPlay(s->h, &status, &capb);
        if (!buf) return -1;
        unsigned n = (len < capb ? len : capb) & ~1u;              /* whole samples: the gain works on s16 */
        if (!n) n = len < capb ? len : capb;
        gain_glide(buf, p, n, s->bps / 2, &s->g, gain_of(s->gain));
        MixerReleaseBufPlay(s->h, n);
        p += n; len -= n; s->written += n;
    }
    return 0;
}

static void s_close(struct stream *s)
{
    if (!s->h) return;
    MixerFlush(s->h); MixerClose(s->h);
    s->h = NULL;
}

int       music_open(unsigned rate, unsigned channels) { return s_open(&music, rate, channels, MIXER_PLAY_MUSIC); }
long long music_queued_us(void) { return s_queued_us(&music); }
int       music_write(const void *data, size_t len) { return s_write(&music, data, len); }
void      music_close(void) { s_close(&music); }
long long music_prime_us(void) { return 0; }                /* the queue is a model at playback speed: no burst */
long long music_steered_us(void) { return music.h && music.ms.locked > 0 ? music.ms.shift : MUSIC_UNSTEERED; }
long long music_ahead_us(void) { return music_queued_us(); }
int       bt_open(unsigned rate, unsigned channels) { return s_open(&bt, rate, channels, MIXER_PLAY_MUSIC); }
/* a music plugin's (plugin.c): a third stream of the music type, as the phone's beside Sendspin's.  Untried on a Dot */
int       plug_open(unsigned rate, unsigned channels) { return s_open(&plug, rate, channels, MIXER_PLAY_MUSIC); }
long long plug_queued_us(void) { return s_queued_us(&plug); }
int       plug_write(const void *data, size_t len) { return s_write(&plug, data, len); }
void      plug_close(void) { s_close(&plug); }
long long bt_queued_us(void) { return s_queued_us(&bt); }
int       bt_write(const void *data, size_t len) { return s_write(&bt, data, len); }
void      bt_close(void) { s_close(&bt); }
int       voip_open(unsigned rate, unsigned channels) { return s_open(&voip, rate, channels, MIXER_PLAY_VOIP); }
long long voip_queued_us(void) { return s_queued_us(&voip); }
int       voip_write(const void *data, size_t len) { return s_write(&voip, data, len); }
void      voip_close(void) { s_close(&voip); }

/* micHfp: a stream of its own beside micAsr (the mixer gives each type to one client), where the board says it carries
 * the call path (board.call_mic: the Dot 2, 3 and 5 measured, the Echo 2 from its firmware) */
static MixerHandle callmic; static int callmic_held;
int callmic_present(void) { return board.call_mic; }
float callmic_echo_cap(void) { return board.call_echo_cap_db; }
int callmic_open(void)
{
    if (callmic) return 0;
    callmic = MixerOpenRec("micHfp");
    if (!callmic) return -1;
    /* record streams answer -1 to the getters (mixcap.c); micHfp was measured at 16 kHz mono pcm16 (2026-11-13).  Only a
     * format it does report, and another one, is refused */
    int rate = (int)MixerGetRate(callmic), ch = (int)MixerGetNumCh(callmic), bits = (int)MixerGetSampleSizeBits(callmic);
    if ((rate > 0 && rate != CAP_RATE) || (ch > 0 && ch != 1) || (bits > 0 && bits != 16)) {
        fprintf(stderr, "audio: micHfp is %d Hz, %d ch, %d bits: not ours\n", rate, ch, bits);
        MixerClose(callmic); callmic = NULL; return -1;
    }
    return 0;
}
int callmic_read(const void **data)
{
    int status = 0; unsigned n = 0;
    if (!callmic) return -1;
    if (callmic_held) { MixerReleaseBufRec(callmic); callmic_held = 0; }
    void *p = MixerGetBufRec(callmic, &status, &n);
    if (!p) return 0;
    callmic_held = 1; *data = p;
    return (int)n;
}
void callmic_close(void)
{
    if (callmic_held) MixerReleaseBufRec(callmic);
    if (callmic) MixerClose(callmic);
    callmic = NULL; callmic_held = 0;
}

static int always(void) { return 1; }
void (*audio_earcon_started)(unsigned lead_ms);

void play_earcon(const short *pcm, size_t samples, unsigned rate) { play_earcon_while(pcm, samples, rate, always); }

void play_earcon_while(const short *pcm, size_t samples, unsigned rate, int (*go)(void))
{
    /* MixerDrain returns at once, it does not wait for the queue.  Closing right after it unlinks the ring while the mixer's
     * discovery thread (inotify on /data/mixer_streams) may not have opened it yet: the mixer then logs shmOpenFailed and the
     * sound is lost (seen on ~40 % of button sounds).  So wait for the mixer to start consuming, then for the queue to run
     * out, and only then close.  A stream the mixer never picks up is closed and opened again. */
    if (!samples) return;
    long duration_ms = (long)(samples * 1000ULL / (rate ? rate : 48000));
    for (int attempt = 0; attempt < 4; attempt++) {
        MixerHandle h = NULL; const char *p = (const char *)pcm;
        size_t bytes = samples * sizeof *pcm, len = bytes;
        int tries, started = 0;
        long t = 0;
        for (tries = 0; tries < 25 && !(h = MixerOpenPlay(rate, 1, 16, MIXER_PLAY_EARCON)); tries++) usleep(20000);
        if (!h) { fprintf(stderr, "earcon: MixerOpenPlay failed\n"); return; }
        while (len) {
            int status = 0; unsigned capb = 0;
            if (!go()) { MixerFlush(h); MixerClose(h); return; }
            char *buf = MixerGetBufPlay(h, &status, &capb);
            if (!buf) { fprintf(stderr, "earcon: MixerGetBufPlay failed, status %d\n", status); MixerClose(h); return; }
            unsigned n = len < capb ? len : capb;
            memcpy(buf, p, n);
            MixerReleaseBufPlay(h, n);
            p += n; len -= n;
            /* The ring can drain while we write a long sound. Report its first consumption, not the last write. */
            if (!started && MixerGetNumBytes(h) < bytes - len) {
                started = 1;
                if (audio_earcon_started) audio_earcon_started(0);
            }
        }
        if (!started) {
            /* A short sound may fit before the mixer opens the ring. It may also drain in one read. */
            while (t < 400 && MixerGetNumBytes(h) >= bytes && go()) { usleep(20000); t += 20; }
            if (!go()) { MixerFlush(h); MixerClose(h); return; }
            if (MixerGetNumBytes(h) >= bytes) {
                fprintf(stderr, "earcon: the mixer did not pick up the stream, opening again\n");
                MixerClose(h); usleep(50000);
                continue;
            }
            if (audio_earcon_started) audio_earcon_started(0);
        }
        while (t < duration_ms + 1000 && MixerGetNumBytes(h) > 0 && go()) { usleep(20000); t += 20; }
        if (!go()) MixerFlush(h);
        MixerClose(h);
        return;
    }
    fprintf(stderr, "earcon: giving up\n");
}

/* Volumes: the mixer's own per stream type, set and read through the stock tools (it keeps them across reboots) */
static const char *const vol_props[] = { "MainVolume", "TTSVolume", "Mute" };

int vol_read(enum vol which, int fallback)
{
    char out[1024], *line, *save; int v = fallback, x;
    char *argv[] = { "/system/bin/audio_manager_get_prop", (char *)vol_props[which], NULL };
    core_run(argv, out, sizeof out);
    for (line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
        if (sscanf(line, "%d", &x) == 1 && x >= 0 && x <= 100) v = x;
    return v;
}

void vol_write(enum vol which, int v)
{
    char val[8];
    snprintf(val, sizeof val, "%d", v);
    char *argv[] = { "/system/bin/audio_manager_set_prop", (char *)vol_props[which], val, NULL };
    core_spawn(argv);
}

/* The front end: LIPC properties of com.doppler.lasp, through the stock tools (FINDINGS.md "Listening mode") */
void afe_listening(int on)
{
    char *argv[] = { "/system/bin/lipc-set-prop", "-i", "com.doppler.lasp", "LASP_CMD_SET_LISTENING_MODE", on ? "1" : "0", NULL };
    core_spawn(argv);
}

void afe_stream_stopped(void)
{
    char *argv[] = { "/system/bin/lipc-set-prop", "-i", "com.doppler.lasp", "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED", "1", NULL };
    core_spawn(argv);
}

/* both tools in one shell: 150 ms on the device */
int afe_arbitration(long ts, long te, char *json, size_t n)
{
    char cmd[400];
    snprintf(cmd, sizeof cmd, "/system/bin/lipc-set-prop -s com.doppler.lasp LASP_CMD_SET_WAKEWORD_METADATA "
             "'{\"timestamp_before_ww_start\":%ld,\"timestamp_before_ww_end\":%ld}' && "
             "/system/bin/lipc-get-prop -s com.doppler.lasp LASP_CMD_REQUEST_ARBITRATION_JSON", ts, te);
    char *argv[] = { "/system/bin/sh", "-c", cmd, NULL };
    core_run(argv, json, n);
    return json[0] != 0;
}

int afe_eq_get(char *json, size_t n)
{
    char *argv[] = { "/system/bin/lipc-get-prop", "-s", "com.doppler.lasp", "LASP_CMD_GET_USER_EQ_INFO", NULL };
    core_run(argv, json, n);
    return json[0] != 0;
}

void afe_eq_set(const char *json)
{
    char *argv[] = { "/system/bin/lipc-set-prop", "-s", "com.doppler.lasp", "LASP_CMD_SET_USER_EQ_INFO", (char *)json, NULL };
    core_spawn(argv);
}

/* The Bluetooth speaker's route (btout.c, docs/re-a2dp-source.md): "1:<address>" in the LIPC string property
 * com.doppler.audiod A2DPSourceConnect moves the mixer's single output from the Echo's speaker to its A2DP HAL, "0:..."
 * back.  Everything mixed goes there (music, replies, earcons), with the Echo's volume and equalizer applied, as with
 * stock.  On every change the mixer asks btmanagerd's AIPC service for the speaker's name (btout.c answers). */
static long long mono_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000; }

int audio_a2dp_route(int on, uint64_t addr, const char *name)
{
    char v[16], out[64];
    (void)name;
    snprintf(v, sizeof v, "%d:%012llx", on, (unsigned long long)addr);     /* exactly 12 digits: the mixer copies 6 bytes */
    char *set[] = { "/system/bin/lipc-set-prop", "-s", "com.doppler.audiod", "A2DPSourceConnect", v, NULL };
    char *get[] = { "/system/bin/lipc-get-prop", "-s", "com.doppler.audiod", "OutputDevice", NULL };
    long long t = mono_us();
    core_run(set, out, sizeof out);
    /* the mixer's playback thread switches a moment later.  Asked once at least (the line below logs its answer), then
     * until 5 s from the start of the set: a lipc that hangs takes core_run's 20 s each time */
    for (int i = 0; i < 20 && (i == 0 || mono_us() - t < 5000000); i++) {
        core_run(get, out, sizeof out);
        if (!strncmp(out, on ? "BT##" : "SPEAKER##", on ? 4 : 9)) break;
        usleep(100000);
    }
    out[strcspn(out, "\r\n")] = 0;
    fprintf(stderr, "btout: mixer output %s (%s, %lld ms)\n", on ? "to the speaker" : "to the Echo", out, (mono_us() - t) / 1000);
    return 0;
}

int audio_a2dp_lost(uint64_t addr) { (void)addr; return 0; }   /* the mixer keeps its route */
int audio_a2dp_aipc(void) { return 1; }

/* left on the speaker by a hassmic that is gone: back to the Echo (core_volume has the mixer's level back already) */
void audio_a2dp_reset(void)
{
    char out[64]; char *get[] = { "/system/bin/lipc-get-prop", "-s", "com.doppler.audiod", "OutputDevice", NULL };
    core_run(get, out, sizeof out);
    if (!strncmp(out, "BT##", 4)) audio_a2dp_route(0, 0, "");
}

int audio_sco_native(void) { return 1; }
