/* Device backend: capture micAsr and play on the TTS stream through libmixerAPI, so the AEC reference stays intact. */
#include "resample.h"
#include "audio.h"
#include "board.h"
#include "core.h"
#include "logread.h"
#include <math.h>
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#if defined(NATIVE_AUDIO_LIPC)
#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#endif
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
    long duration_ms = (long)(samples * 1000ULL / (rate ? rate : 48000));
    for (int attempt = 0; attempt < 4; attempt++) {
        MixerHandle h = NULL; const char *p = (const char *)pcm; size_t len = samples * 2; int tries; long t = 0;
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
        }
        unsigned q0 = MixerGetNumBytes(h);
        while (t < 400 && MixerGetNumBytes(h) >= q0) { usleep(20000); t += 20; }
        if (MixerGetNumBytes(h) >= q0) {
            fprintf(stderr, "earcon: the mixer did not pick up the stream, opening again\n");
            MixerClose(h); usleep(50000);
            continue;
        }
        if (audio_earcon_started) audio_earcon_started(0);
        while (t < duration_ms + 1000 && MixerGetNumBytes(h) > 0 && go()) { usleep(20000); t += 20; }
        if (!go()) MixerFlush(h);
        MixerClose(h);
        return;
    }
    fprintf(stderr, "earcon: giving up\n");
}

/* Mixer volume properties persist across boots; Cheesecake uses LIPC directly with the stock tool as fallback. */
static const char *const vol_props[] = { "MainVolume", "TTSVolume", "Mute" };

#if defined(NATIVE_AUDIO_LIPC)
static const char *const vol_service = "com.doppler.audiod";
static void *vol_lipc_lib;
static void *(*vol_lipc_open)(void);
static void (*vol_lipc_close)(void *);
static int (*vol_lipc_get)(void *, const char *, const char *, int *);
static int (*vol_lipc_set)(void *, const char *, const char *, int);
static int (*vol_lipc_get_string)(void *, const char *, const char *, char **);
static int (*vol_lipc_set_string)(void *, const char *, const char *, const char *);
static void (*vol_lipc_free_string)(char *);
static int (*vol_lipc_set_event_callback)(void *, void (*)(void *, const char *, void *, void *));
static int (*vol_lipc_subscribe)(void *, const char *);
static const char *(*vol_lipc_event_name)(void *);
static const char *(*vol_lipc_event_source)(void *);
static pthread_once_t vol_lipc_once = PTHREAD_ONCE_INIT;
static pthread_once_t vol_event_once = PTHREAD_ONCE_INIT;
static atomic_flag vol_lipc_warned = ATOMIC_FLAG_INIT;
static atomic_flag vol_event_warned = ATOMIC_FLAG_INIT;
static atomic_int vol_event_dirty;
static atomic_flag route_lipc_warned = ATOMIC_FLAG_INIT;
static atomic_flag route_set_lipc_warned = ATOMIC_FLAG_INIT;
static atomic_flag eq_lipc_warned = ATOMIC_FLAG_INIT;

static void vol_lipc_load(void)
{
    vol_lipc_lib = dlopen("liblipc.so", RTLD_NOW);
    if (!vol_lipc_lib) return;
    *(void **)&vol_lipc_open = dlsym(vol_lipc_lib, "LipcOpenNoName");
    *(void **)&vol_lipc_close = dlsym(vol_lipc_lib, "LipcClose");
    *(void **)&vol_lipc_get = dlsym(vol_lipc_lib, "LipcGetIntProperty");
    *(void **)&vol_lipc_set = dlsym(vol_lipc_lib, "LipcSetIntProperty");
    *(void **)&vol_lipc_get_string = dlsym(vol_lipc_lib, "LipcGetStringProperty");
    *(void **)&vol_lipc_set_string = dlsym(vol_lipc_lib, "LipcSetStringProperty");
    *(void **)&vol_lipc_free_string = dlsym(vol_lipc_lib, "LipcFreeString");
    *(void **)&vol_lipc_set_event_callback = dlsym(vol_lipc_lib, "LipcSetEventCallback");
    *(void **)&vol_lipc_subscribe = dlsym(vol_lipc_lib, "LipcSubscribe");
    *(void **)&vol_lipc_event_name = dlsym(vol_lipc_lib, "LipcGetEventName");
    *(void **)&vol_lipc_event_source = dlsym(vol_lipc_lib, "LipcGetEventSource");
}

static int vol_lipc_ready(void)
{
    pthread_once(&vol_lipc_once, vol_lipc_load);
    return vol_lipc_open && vol_lipc_close && vol_lipc_get && vol_lipc_set;
}

static void vol_lipc_warn(const char *operation, int status)
{
    if (!atomic_flag_test_and_set(&vol_lipc_warned))
        fprintf(stderr, "audio: native LIPC %s failed (%d); using the stock audio-manager wrapper\n", operation, status);
}

static void route_lipc_warn(int status)
{
    if (!atomic_flag_test_and_set(&route_lipc_warned))
        fprintf(stderr, "audio: native LIPC OutputDevice getter failed (%d); using the stock lipc CLI\n", status);
}

static void route_set_lipc_warn(int status)
{
    if (!atomic_flag_test_and_set(&route_set_lipc_warned))
        fprintf(stderr, "audio: native LIPC A2DPSourceConnect setter failed (%d); using the stock lipc CLI\n", status);
}

static int lipc_int_call(const char *service, const char *property, int write, int *value)
{
    void *client;
    int status;
    if (!vol_lipc_ready()) return -1;
    client = vol_lipc_open();
    if (!client) return -1;
    status = write ? vol_lipc_set(client, service, property, *value)
                   : vol_lipc_get(client, service, property, value);
    vol_lipc_close(client);
    return status;
}

static int vol_lipc_call(enum vol which, int write, int *value)
{
    return lipc_int_call(vol_service, vol_props[which], write, value);
}

static int lipc_string_call(const char *service, const char *property, char *out, size_t size)
{
    void *client;
    char *value = NULL;
    int status;
    size_t length;
    if (!out || !size) return -1;
    out[0] = 0;
    pthread_once(&vol_lipc_once, vol_lipc_load);
    if (!vol_lipc_open || !vol_lipc_close || !vol_lipc_get_string || !vol_lipc_free_string) return -1;
    client = vol_lipc_open();
    if (!client) return -1;
    status = vol_lipc_get_string(client, service, property, &value);
    if (!status && value && value[0]) {
        length = strlen(value);
        if (length >= size) status = -2;
        else memcpy(out, value, length + 1);
    } else if (!status) status = -1;
    if (value) vol_lipc_free_string(value);
    vol_lipc_close(client);
    return status;
}

static int lipc_string_set_call(const char *service, const char *property, const char *value)
{
    void *client;
    int status;
    pthread_once(&vol_lipc_once, vol_lipc_load);
    if (!vol_lipc_open || !vol_lipc_close || !vol_lipc_set_string) return -1;
    client = vol_lipc_open();
    if (!client) return -1;
    status = vol_lipc_set_string(client, service, property, value);
    vol_lipc_close(client);
    return status;
}

static int output_device_lipc(char *out, size_t size)
{
    return lipc_string_call(vol_service, "OutputDevice", out, size);
}

static pthread_mutex_t vol_queue_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t vol_queue_cv = PTHREAD_COND_INITIALIZER;
static pthread_once_t vol_worker_once = PTHREAD_ONCE_INIT;
static int vol_worker_ready;
static int vol_queued[3];
static int vol_queue_value[3];
static enum vol vol_queue_next;

static void vol_write_stock(enum vol which, int value, int wait)
{
    char val[8];
    snprintf(val, sizeof val, "%d", value);
    char *argv[] = { "/system/bin/audio_manager_set_prop", (char *)vol_props[which], val, NULL };
    if (wait) { char out[4096]; core_run(argv, out, sizeof out); } /* shortcut: 8349 output is short; enlarge if future setters near 4095 bytes */
    else core_spawn(argv);
}

static void *vol_write_worker(void *arg)
{
    (void)arg;
    for (;;) {
        enum vol which = vol_queue_next;
        int value, status, step;
        pthread_mutex_lock(&vol_queue_mu);
        while (!vol_queued[VOL_MAIN] && !vol_queued[VOL_TTS] && !vol_queued[VOL_MUTE])
            pthread_cond_wait(&vol_queue_cv, &vol_queue_mu);
        for (step = 0; step < 3; step++) {
            which = (enum vol)((vol_queue_next + step) % 3);
            if (vol_queued[which]) break;
        }
        value = vol_queue_value[which];
        vol_queued[which] = 0;
        vol_queue_next = (enum vol)((which + 1) % 3);
        pthread_mutex_unlock(&vol_queue_mu);
        status = vol_lipc_call(which, 1, &value);
        if (status != 0) {
            vol_lipc_warn("setter", status);
            vol_write_stock(which, value, 1);
        }
    }
    return NULL;
}

static void vol_write_worker_start(void)
{
    pthread_t thread;
    if (!pthread_create(&thread, NULL, vol_write_worker, NULL)) {
        pthread_detach(thread);
        vol_worker_ready = 1;
    }
}

static void vol_event_callback(void *client, const char *callback_name, void *event, void *user_data)
{
    const char *name = vol_lipc_event_name ? vol_lipc_event_name(event) : NULL;
    const char *source = vol_lipc_event_source ? vol_lipc_event_source(event) : NULL;
    (void)client;
    (void)user_data;
    if (!name) name = callback_name;
    if (!name || (source && strcmp(source, vol_service))) return;
    if (strcmp(name, "MainVolumeChanged") && strcmp(name, "DebouncedMainVolumeChanged") &&
        strcmp(name, "TTSVolumeChanged") && strcmp(name, "MuteChanged")) return;
    atomic_store_explicit(&vol_event_dirty, 1, memory_order_release);
}

static void *vol_event_subscriber(void *arg)
{
    (void)arg;
    if (!vol_lipc_ready() || !vol_lipc_set_event_callback || !vol_lipc_subscribe || !vol_lipc_event_name) {
        if (!atomic_flag_test_and_set(&vol_event_warned))
            fprintf(stderr, "audio: native LIPC audiod event symbols unavailable; using volume polling\n");
        return NULL;
    }
    for (;;) {
        void *client = vol_lipc_open();
        int status = client ? vol_lipc_set_event_callback(client, vol_event_callback) : -1;
        if (!status) status = vol_lipc_subscribe(client, vol_service);
        if (!status) {
            fprintf(stderr, "audio: subscribed to native audiod change events\n");
            for (;;) sleep(60);
        }
        if (client) vol_lipc_close(client);
        if (!atomic_flag_test_and_set(&vol_event_warned))
            fprintf(stderr, "audio: native LIPC audiod subscription failed (%d); retrying while volume polling remains active\n", status);
        sleep(5);
    }
}

static void vol_event_worker_start(void)
{
    pthread_t thread;
    if (pthread_create(&thread, NULL, vol_event_subscriber, NULL)) {
        if (!atomic_flag_test_and_set(&vol_event_warned))
            fprintf(stderr, "audio: native LIPC audiod subscriber could not start; using volume polling\n");
        return;
    }
    pthread_detach(thread);
}

int audio_volume_event_pending(void)
{
    pthread_once(&vol_event_once, vol_event_worker_start);
    return atomic_exchange_explicit(&vol_event_dirty, 0, memory_order_acq_rel);
}
#endif

int vol_read(enum vol which, int fallback)
{
    char out[1024], *line, *save; int v = fallback, x;
#if defined(NATIVE_AUDIO_LIPC)
    int native_value, status;
    if (which >= VOL_MAIN && which <= VOL_MUTE) {
        status = vol_lipc_call(which, 0, &native_value);
        if (status == 0 && native_value >= 0 && native_value <= (which == VOL_MUTE ? 1 : 100))
            return native_value;
        vol_lipc_warn("getter", status == 0 ? -2 : status);
    }
#endif
    char *argv[] = { "/system/bin/audio_manager_get_prop", (char *)vol_props[which], NULL };
    core_run(argv, out, sizeof out);
    for (line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
        if (sscanf(line, "%d", &x) == 1 && x >= 0 && x <= 100) v = x;
    return v;
}

void vol_write(enum vol which, int v)
{
#if defined(NATIVE_AUDIO_LIPC)
    if (which < VOL_MAIN || which > VOL_MUTE) return;
    if (vol_lipc_ready()) {
        pthread_once(&vol_worker_once, vol_write_worker_start);
        if (vol_worker_ready) {
            pthread_mutex_lock(&vol_queue_mu);
            vol_queue_value[which] = v;
            vol_queued[which] = 1;
            pthread_cond_signal(&vol_queue_cv);
            pthread_mutex_unlock(&vol_queue_mu);
            return;
        }
        vol_lipc_warn("worker start", -1);
    }
    vol_write_stock(which, v, 0);
#else
    char val[8];
    snprintf(val, sizeof val, "%d", v);
    char *argv[] = { "/system/bin/audio_manager_set_prop", (char *)vol_props[which], val, NULL };
    core_spawn(argv);
#endif
}

/* LASP LIPC properties use the native client where validated, with stock-tool fallbacks (FINDINGS.md "Listening mode"). */
#if defined(NATIVE_AUDIO_LIPC)
/* One FIFO avoids blocking main.c's core-lock-held caller and keeps LASP state and EQ writes ordered. */
enum afe_lasp_operation { AFE_LASP_SET_LISTENING, AFE_LASP_STREAM_STOPPED, AFE_LASP_SET_EQ, AFE_LASP_ARBITRATION };
struct afe_lasp_request {
    struct afe_lasp_request *next;
    enum afe_lasp_operation operation;
    int value, synchronous, done, result, attempted;
    char *text, *output;
    size_t output_size;
    pthread_cond_t done_cv;
};
static pthread_mutex_t afe_lasp_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t afe_lasp_cv = PTHREAD_COND_INITIALIZER;
static pthread_once_t afe_lasp_once = PTHREAD_ONCE_INIT;
static struct afe_lasp_request *afe_lasp_head, *afe_lasp_tail;
static int afe_lasp_worker_ready;
static atomic_flag afe_lasp_warned = ATOMIC_FLAG_INIT;
static atomic_flag afe_arbitration_warned = ATOMIC_FLAG_INIT;

static int afe_arbitration_json_number(const char *json, const char *key)
{
    const char *p, *end;
    char *tail;
    double value;
    if (!json || !key) return 0;
    end = json + strlen(json);
    p = strstr(json, key);
    if (!p || p >= end || !(p = strchr(p, ':')) || p >= end) return 0;
    p++;
    while (isspace((unsigned char)*p)) p++;
    value = strtod(p, &tail);
    if (tail == p || tail > end || !isfinite(value) || value < 0) return 0;
    while (isspace((unsigned char)*tail)) tail++;
    return *tail == ',' || *tail == '}';
}

static int afe_arbitration_json_valid(const char *json)
{
    const char *end;
    if (!json || json[0] != '{') return 0;
    end = json + strlen(json);
    while (end > json && isspace((unsigned char)end[-1])) end--;
    if (end == json || end[-1] != '}') return 0;
    return afe_arbitration_json_number(json, "\"voiceEnergy\"") &&
           afe_arbitration_json_number(json, "\"ambientEnergy\"");
}

/* 1 = valid JSON, 0 = attempted getter failed or returned unusable data, -1 = native setup unavailable,
 * -2 = metadata setter failed before the side-effectful getter was attempted. */
static int afe_lasp_arbitration_native(struct afe_lasp_request *request)
{
    void *client;
    char *value = NULL;
    int status;
    size_t length;
    pthread_once(&vol_lipc_once, vol_lipc_load);
    if (!vol_lipc_open || !vol_lipc_close || !vol_lipc_set_string || !vol_lipc_get_string || !vol_lipc_free_string)
        return -1; /* No getter has run: the worker may safely use the stock wrapper. */
    client = vol_lipc_open();
    if (!client) return -1;
    status = vol_lipc_set_string(client, "com.doppler.lasp", "LASP_CMD_SET_WAKEWORD_METADATA", request->text);
    if (status) {
        vol_lipc_close(client);
        return -2; /* Metadata is idempotent and the side-effectful getter has not been called. */
    }
    request->attempted = 1; /* A failed LIPC getter can still have started AFE diagnostics. */
    status = vol_lipc_get_string(client, "com.doppler.lasp", "LASP_CMD_REQUEST_ARBITRATION_JSON", &value);
    if (!status && value && request->output && request->output_size) {
        length = strlen(value);
        if (length < request->output_size) {
            memcpy(request->output, value, length + 1);
            status = afe_arbitration_json_valid(request->output) ? 0 : -1;
        } else {
            request->output[0] = 0;
            status = -1;
        }
    } else status = -1;
    if (value) vol_lipc_free_string(value);
    vol_lipc_close(client);
    if (status && !atomic_flag_test_and_set(&afe_arbitration_warned))
        fprintf(stderr, "audio: native LASP arbitration getter failed or returned unusable JSON; stream cleanup remains queued\n");
    if (status)
        LOGT(LOG_REQUESTS, "LASP arbitration: native getter failed or returned unusable JSON; cleanup will be sent, no CLI retry\n");
    return status ? 0 : 1;
}

static int afe_lasp_arbitration_stock(struct afe_lasp_request *request)
{
    char cmd[400];
    char *argv[] = { "/system/bin/sh", "-c", cmd, NULL };
    int length;
    if (!request->output || !request->output_size) return 0;
    request->output[0] = 0;
    length = snprintf(cmd, sizeof cmd, "/system/bin/lipc-set-prop -s com.doppler.lasp LASP_CMD_SET_WAKEWORD_METADATA '%s' && "
                      "/system/bin/lipc-get-prop -s com.doppler.lasp LASP_CMD_REQUEST_ARBITRATION_JSON", request->text);
    if (length < 0 || (size_t)length >= sizeof cmd) return 0;
    request->attempted = 1; /* Do not retry this side-effectful getter after it is dispatched. */
    core_run(argv, request->output, request->output_size);
    return afe_arbitration_json_valid(request->output);
}

static void afe_lasp_run(struct afe_lasp_request *request)
{
    char value[8], out[1024] = "";
    char *argv[6];
    if (request->operation == AFE_LASP_SET_LISTENING) {
        int set_value = request->value;
        if (!lipc_int_call("com.doppler.lasp", "LASP_CMD_SET_LISTENING_MODE", 1, &set_value)) {
            LOGT(LOG_REQUESTS, "LASP listening: native LIPC setter succeeded (%d)\n", request->value);
            return;
        }
        LOGT(LOG_REQUESTS, "LASP listening: native setter failed; dispatching lipc CLI fallback\n");
        if (!atomic_flag_test_and_set(&afe_lasp_warned))
            fprintf(stderr, "audio: native LIPC LASP setter failed; using lipc-set-prop\n");
        snprintf(value, sizeof value, "%d", request->value);
        argv[0] = "/system/bin/lipc-set-prop"; argv[1] = "-i";
        argv[2] = "com.doppler.lasp"; argv[3] = "LASP_CMD_SET_LISTENING_MODE";
        argv[4] = value; argv[5] = NULL;
    } else if (request->operation == AFE_LASP_SET_EQ) {
        if (!lipc_string_set_call("com.doppler.lasp", "LASP_CMD_SET_USER_EQ_INFO", request->text)) {
            LOGT(LOG_REQUESTS, "LASP user EQ: native LIPC setter succeeded\n");
            return;
        }
        LOGT(LOG_REQUESTS, "LASP user EQ: native setter failed; dispatching lipc CLI fallback\n");
        if (!atomic_flag_test_and_set(&afe_lasp_warned))
            fprintf(stderr, "audio: native LIPC LASP setter failed; using lipc-set-prop\n");
        argv[0] = "/system/bin/lipc-set-prop"; argv[1] = "-s";
        argv[2] = "com.doppler.lasp"; argv[3] = "LASP_CMD_SET_USER_EQ_INFO";
        argv[4] = request->text; argv[5] = NULL;
    } else if (request->operation == AFE_LASP_STREAM_STOPPED) {
        int set_value = request->value;
        snprintf(value, sizeof value, "%d", request->value);
        if (!lipc_int_call("com.doppler.lasp", "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED", 1, &set_value)) {
            LOGT(LOG_REQUESTS, "LASP stream-stopped: native LIPC setter succeeded\n");
            return;
        }
        LOGT(LOG_REQUESTS, "LASP stream-stopped: native setter failed; dispatching lipc CLI fallback\n");
        if (!atomic_flag_test_and_set(&afe_lasp_warned))
            fprintf(stderr, "audio: native LIPC LASP stream-stopped setter failed; using lipc-set-prop\n");
        argv[0] = "/system/bin/lipc-set-prop"; argv[1] = "-i";
        argv[2] = "com.doppler.lasp"; argv[3] = "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED";
        argv[4] = value; argv[5] = NULL;
    } else {
        int result = afe_lasp_arbitration_native(request);
        if (result < 0) {
            LOGT(LOG_REQUESTS, result == -2 ?
                 "LASP arbitration: native metadata setter failed before getter; dispatching CLI sequence\n" :
                 "LASP arbitration: native LIPC unavailable before getter; dispatching CLI sequence\n");
            if (!atomic_flag_test_and_set(&afe_arbitration_warned))
                fprintf(stderr, "audio: native LASP arbitration setup failed before getter; using lipc CLI sequence\n");
            result = afe_lasp_arbitration_stock(request);
            LOGT(LOG_REQUESTS, "LASP arbitration: stock CLI sequence %s\n", result ? "returned valid data" : "returned unusable data");
        } else if (result) {
            LOGT(LOG_REQUESTS, "LASP arbitration: native metadata and getter succeeded\n");
        }
        request->result = result;
        return;
    }
    core_run(argv, out, sizeof out);
    LOGT(LOG_REQUESTS, "LASP %s: CLI fallback %s\n",
         request->operation == AFE_LASP_SET_LISTENING ? "listening" :
         request->operation == AFE_LASP_SET_EQ ? "user EQ" : "stream-stopped",
         strstr(out, "Success") ? "reported success" : "returned no success text");
}

static void *afe_lasp_worker(void *arg)
{
    (void)arg;
    for (;;) {
        struct afe_lasp_request *request;
        pthread_mutex_lock(&afe_lasp_mu);
        while (!afe_lasp_head) pthread_cond_wait(&afe_lasp_cv, &afe_lasp_mu);
        request = afe_lasp_head;
        afe_lasp_head = request->next;
        if (!afe_lasp_head) afe_lasp_tail = NULL;
        pthread_mutex_unlock(&afe_lasp_mu);
        afe_lasp_run(request);
        if (request->synchronous) {
            pthread_mutex_lock(&afe_lasp_mu);
            request->done = 1;
            pthread_cond_signal(&request->done_cv);
            pthread_mutex_unlock(&afe_lasp_mu);
        } else {
            free(request->text);
            free(request);
        }
    }
    return NULL;
}

static void afe_lasp_worker_start(void)
{
    pthread_t thread;
    if (!pthread_create(&thread, NULL, afe_lasp_worker, NULL)) {
        pthread_detach(thread);
        afe_lasp_worker_ready = 1;
    }
}

static void afe_lasp_enqueue(enum afe_lasp_operation operation, int value, const char *text, char *const fallback[])
{
    struct afe_lasp_request *request = calloc(1, sizeof *request);
    if (request && text) request->text = strdup(text);
    else if (request) request->text = NULL;
    if (request && text && !request->text) { free(request); request = NULL; }
    if (!request) {
        /* shortcut: allocator exhaustion falls back to the old async path and can bypass queued ordering; use a fixed pool if observed. */
        fprintf(stderr, "audio: LASP queue allocation failed; using the stock asynchronous command\n");
        core_spawn(fallback);
        return;
    }
    request->next = NULL;
    request->operation = operation;
    request->value = value;
    pthread_once(&afe_lasp_once, afe_lasp_worker_start);
    if (!afe_lasp_worker_ready) {
        free(request->text);
        free(request);
        core_spawn(fallback);
        return;
    }
    pthread_mutex_lock(&afe_lasp_mu);
    if (afe_lasp_tail) afe_lasp_tail->next = request;
    else afe_lasp_head = request;
    afe_lasp_tail = request;
    pthread_cond_signal(&afe_lasp_cv);
    pthread_mutex_unlock(&afe_lasp_mu);
}

static int afe_lasp_arbitration_enqueue(const char *metadata, char *json, size_t size, int *attempted)
{
    /* Stack storage is safe because this synchronous caller waits until the worker has finished with the request. */
    struct afe_lasp_request request = { .operation = AFE_LASP_ARBITRATION, .synchronous = 1, .text = (char *)metadata,
                                        .output = json, .output_size = size };
    if (pthread_cond_init(&request.done_cv, NULL)) return 0;
    if (json && size) json[0] = 0;
    pthread_once(&afe_lasp_once, afe_lasp_worker_start);
    if (!afe_lasp_worker_ready) {
        /* No FIFO worker exists, so the established synchronous wrapper is the only usable path. */
        int result = afe_lasp_arbitration_stock(&request);
        if (attempted) *attempted = request.attempted;
        pthread_cond_destroy(&request.done_cv);
        return result;
    }
    pthread_mutex_lock(&afe_lasp_mu);
    if (afe_lasp_tail) afe_lasp_tail->next = &request;
    else afe_lasp_head = &request;
    afe_lasp_tail = &request;
    pthread_cond_signal(&afe_lasp_cv);
    while (!request.done) pthread_cond_wait(&request.done_cv, &afe_lasp_mu);
    int result = request.result;
    if (attempted) *attempted = request.attempted;
    pthread_mutex_unlock(&afe_lasp_mu);
    pthread_cond_destroy(&request.done_cv);
    return result;
}
#endif

void afe_listening(int on)
{
    char *argv[] = { "/system/bin/lipc-set-prop", "-i", "com.doppler.lasp", "LASP_CMD_SET_LISTENING_MODE", on ? "1" : "0", NULL };
#if defined(NATIVE_AUDIO_LIPC)
    afe_lasp_enqueue(AFE_LASP_SET_LISTENING, !!on, NULL, argv);
#else
    core_spawn(argv);
#endif
}

void afe_stream_stopped(void)
{
    char *argv[] = { "/system/bin/lipc-set-prop", "-i", "com.doppler.lasp", "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED", "1", NULL };
#if defined(NATIVE_AUDIO_LIPC)
    afe_lasp_enqueue(AFE_LASP_STREAM_STOPPED, 1, NULL, argv);
#else
    core_spawn(argv);
#endif
}

/* Wakeword arbitration is synchronous only on afe_thread and shares the LASP FIFO with its asynchronous state writes. */
int afe_arbitration(long ts, long te, char *json, size_t n, int *attempted)
{
    char metadata[128];
    if (attempted) *attempted = 0;
    if (!json || !n) return 0;
    json[0] = 0;
    snprintf(metadata, sizeof metadata, "{\"timestamp_before_ww_start\":%ld,\"timestamp_before_ww_end\":%ld}", ts, te);
#if defined(NATIVE_AUDIO_LIPC)
    return afe_lasp_arbitration_enqueue(metadata, json, n, attempted);
#else
    char cmd[400];
    snprintf(cmd, sizeof cmd, "/system/bin/lipc-set-prop -s com.doppler.lasp LASP_CMD_SET_WAKEWORD_METADATA '%s' && "
             "/system/bin/lipc-get-prop -s com.doppler.lasp LASP_CMD_REQUEST_ARBITRATION_JSON", metadata);
    char *argv[] = { "/system/bin/sh", "-c", cmd, NULL };
    if (attempted) *attempted = 1;
    core_run(argv, json, n);
    return json[0] != 0;
#endif
}

int afe_eq_get(char *json, size_t n)
{
    if (!json || !n) return 0;
    json[0] = 0;
#if defined(NATIVE_AUDIO_LIPC)
    int status = lipc_string_call("com.doppler.lasp", "LASP_CMD_GET_USER_EQ_INFO", json, n);
    if (!status) return 1;
    if (!atomic_flag_test_and_set(&eq_lipc_warned))
        fprintf(stderr, "audio: native LIPC LASP EQ getter failed (%d); using lipc-get-prop\n", status);
#endif
    char *argv[] = { "/system/bin/lipc-get-prop", "-s", "com.doppler.lasp", "LASP_CMD_GET_USER_EQ_INFO", NULL };
    core_run(argv, json, n);
    return json[0] != 0;
}

void afe_eq_set(const char *json)
{
#if defined(NATIVE_AUDIO_LIPC)
    char *argv[] = { "/system/bin/lipc-set-prop", "-s", "com.doppler.lasp", "LASP_CMD_SET_USER_EQ_INFO", (char *)json, NULL };
    afe_lasp_enqueue(AFE_LASP_SET_EQ, 0, json, argv);
#else
    char *argv[] = { "/system/bin/lipc-set-prop", "-s", "com.doppler.lasp", "LASP_CMD_SET_USER_EQ_INFO", (char *)json, NULL };
    core_spawn(argv);
#endif
}

/* The Bluetooth speaker's route (btout.c, docs/re-a2dp-source.md): "1:<address>" in the LIPC string property
 * com.doppler.audiod A2DPSourceConnect moves the mixer's single output from the Echo's speaker to its A2DP HAL, "0:..."
 * back.  Everything mixed goes there (music, replies, earcons), with the Echo's volume and equalizer applied, as with
 * stock.  On every change the mixer asks btmanagerd's AIPC service for the speaker's name (btout.c answers). */
static long long mono_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000; }

static void output_device_read(char *out, size_t size)
{
    if (!size) return;
    out[0] = 0;
#if defined(NATIVE_AUDIO_LIPC)
    int status = output_device_lipc(out, size);
    if (!status) return;
    route_lipc_warn(status);
#endif
    char *get[] = { "/system/bin/lipc-get-prop", "-s", "com.doppler.audiod", "OutputDevice", NULL };
    core_run(get, out, size);
    out[strcspn(out, "\r\n")] = 0;
}

int audio_a2dp_route(int on, uint64_t addr, const char *name)
{
    char v[16], out[64] = "";
    (void)name;
    snprintf(v, sizeof v, "%d:%012llx", on, (unsigned long long)addr);     /* exactly 12 digits: the mixer copies 6 bytes */
    char *set[] = { "/system/bin/lipc-set-prop", "-s", "com.doppler.audiod", "A2DPSourceConnect", v, NULL };
    long long t = mono_us();
#if defined(NATIVE_AUDIO_LIPC)
    int status = lipc_string_set_call("com.doppler.audiod", "A2DPSourceConnect", v);
    if (status) { route_set_lipc_warn(status); core_run(set, out, sizeof out); }
#else
    core_run(set, out, sizeof out);
#endif
    /* the mixer's playback thread switches a moment later; poll before reporting success so btout can retry a missed connect */
    for (int i = 0; i < 20 && (i == 0 || mono_us() - t < 5000000); i++) {
        output_device_read(out, sizeof out);
        if (!strncmp(out, on ? "BT##" : "SPEAKER##", on ? 4 : 9)) break;
        usleep(100000);
    }
    if (strncmp(out, on ? "BT##" : "SPEAKER##", on ? 4 : 9)) {
        fprintf(stderr, "btout: mixer output did not reach %s (%s, %lld ms)\n",
                on ? "the speaker" : "the Echo", out, (mono_us() - t) / 1000);
        return -1;
    }
    fprintf(stderr, "btout: mixer output %s (%s, %lld ms)\n", on ? "to the speaker" : "to the Echo", out, (mono_us() - t) / 1000);
    return 0;
}

int audio_a2dp_lost(uint64_t addr) { (void)addr; return 0; }   /* the mixer keeps its route */
int audio_a2dp_aipc(void) { return 1; }

/* left on the speaker by a hassmic that is gone: back to the Echo (core_volume has the mixer's level back already) */
void audio_a2dp_reset(void)
{
    char out[64] = "";
    output_device_read(out, sizeof out);
    if (!strncmp(out, "BT##", 4)) audio_a2dp_route(0, 0, "");
}

int audio_sco_native(void) { return 1; }
