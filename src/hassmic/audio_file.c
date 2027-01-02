/* PC backend for protocol tests: capture loops $HASSMIC_CAP (raw 16 kHz mono s16le, silence if unset) at real-time
 * speed; playback is appended to $HASSMIC_PLAY (default /tmp/hassmic_play.raw).
 * HASSMIC_FAKE_ECHO=<ms>:<dB>: our sounds come back in the capture <ms> after they start, <dB> under their level, with
 * two reflections: what Amazon's echo canceller leaves of them on an Echo (earsup.h). */
#include "resample.h"
#include "audio.h"
#include <errno.h>
#include "logread.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static FILE *cap, *play;
static short block[800];
static unsigned play_rate, play_ch;
void (*audio_earcon_started)(unsigned lead_ms);

#define ECHO_LEN (16000 * 4)
static pthread_mutex_t echo_mu = PTHREAD_MUTEX_INITIALIZER;
static float echo[ECHO_LEN];                /* by capture sample, modulo */
static unsigned long long cap_pos;          /* samples cap_read has handed out */

static void echo_add(const short *pcm, size_t samples, unsigned rate)
{
    const char *e = getenv("HASSMIC_FAKE_ECHO"); int ms; float db;
    if (!e || sscanf(e, "%d:%f", &ms, &db) != 2 || !rate) return;
    float g = powf(10, db / 20) / 32768;
    pthread_mutex_lock(&echo_mu);
    unsigned long long at = cap_pos + (unsigned long long)ms * 16;
    size_t n = (size_t)(samples * 16000ULL / rate);
    for (size_t j = 0; j < n && j < ECHO_LEN / 2; j++) {
        float v = pcm[j * rate / 16000] * g;            /* every rate/16000-th sample: the earcons are tones far under 8 kHz */
        echo[(at + j) % ECHO_LEN] += v;
        echo[(at + j + 48) % ECHO_LEN] += 0.5f * v;       /* reflections at 3 and 10 ms */
        echo[(at + j + 160) % ECHO_LEN] += 0.25f * v;
    }
    pthread_mutex_unlock(&echo_mu);
}

/* A microphone's pace, held over the blocks: a sleep per block would run late by every wake-up on a busy computer, and
 * the sound would come later than the clock says.  After a stop (more than 1 s late) from now on */
static void pace(long long *next, long us)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    long long now = (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
    if (now - *next > 1000000) *next = now;
    *next += us;
    if (*next > now) usleep((useconds_t)(*next - now));
}

int cap_open(void)
{
    const char *p = getenv("HASSMIC_CAP");
    cap = p ? fopen(p, "rb") : NULL;
    return p && !cap ? -1 : 0;
}

int cap_read(const void **data)
{
    static long long next;
    size_t n = 0;
    memset(block, 0, sizeof block);
    if (cap) {
        n = fread(block, 2, 800, cap);
        if (n < 800) rewind(cap);
    }
    pace(&next, 50000);
    pthread_mutex_lock(&echo_mu);
    for (int i = 0; i < 800; i++) {
        float *e = &echo[(cap_pos + i) % ECHO_LEN], v = block[i] + *e * 32768;
        block[i] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrintf(v)); *e = 0;
    }
    cap_pos += 800;
    pthread_mutex_unlock(&echo_mu);
    *data = block;
    return sizeof block;
}

void cap_close(void) { if (cap) fclose(cap); cap = NULL; }

int play_open(unsigned rate, unsigned channels)
{
    const char *p = getenv("HASSMIC_PLAY");
    play = fopen(p ? p : "/tmp/hassmic_play.raw", "ab");
    play_rate = rate; play_ch = channels;
    return play ? 0 : -1;
}

static float tts_gain = 1;                  /* tests: as the mixer would get it, and in the log */
void audio_tts_gain(float g)
{
    if (fabsf(g - tts_gain) > 0.0005f) LOGT(LOG_MUSIC, "audio: tts gain %.3f\n", g);
    tts_gain = g;
}

int play_write(const void *data, size_t len)
{
    if (tts_gain < 0.9995f)
        for (size_t i = 0; i + 1 < len; i += 2) { short v; memcpy(&v, (const char *)data + i, 2); v = (short)lrintf(v * tts_gain); fwrite(&v, 2, 1, play); }
    else fwrite(data, 1, len, play);
    usleep((useconds_t)(len * 1e6 / (2.0 * play_ch * play_rate)));
    return 0;
}

void play_close(enum play_end how) { (void)how; if (play) fclose(play); play = NULL; }
int play_queued_ms(void) { return 0; }        /* play_write returns once it has played */

void play_earcon(const short *pcm, size_t samples, unsigned rate)
{
    int peak = 0;                               /* for the tests: how loud (separate volumes turn our sounds down) */
    for (size_t i = 0; i < samples; i++) if (abs(pcm[i]) > peak) peak = abs(pcm[i]);
    /* Publish the start before capture can advance past the point where we place the simulated echo. */
    if (audio_earcon_started) audio_earcon_started(0);
    echo_add(pcm, samples, rate);
    LOGT(LOG_REQUESTS, "earcon: %zu samples @ %u Hz, peak %d\n", samples, rate, peak);
    /* The simulated echo spans the sound. Close its capture span only after that much playback time. */
    uint64_t ns = samples * 1000000000ULL / (rate ? rate : 48000);
    struct timespec left = { .tv_sec = ns / 1000000000, .tv_nsec = ns % 1000000000 };
    while (nanosleep(&left, &left) < 0 && errno == EINTR) {}
}

void play_earcon_while(const short *pcm, size_t samples, unsigned rate, int (*go)(void))
{
    int peak = 0;
    for (size_t i = 0; i < samples; i++) if (abs(pcm[i]) > peak) peak = abs(pcm[i]);
    LOGT(LOG_REQUESTS, "earcon: %zu samples @ %u Hz, until stopped, peak %d\n", samples, rate, peak);
    long ms = 0, len = (long)(samples * 1000ULL / (rate ? rate : 48000));
    for (; ms < len && go(); ms += 20) usleep(20000);
    if (ms < len) LOGT(LOG_REQUESTS, "earcon: cut at %ld ms\n", ms);       /* for the tests: what stopped it stopped it at once */
}

/* Music streams on the PC: files, written at real-time speed through a modelled 200 ms device buffer.  The music's
 * buffer drains HASSMIC_FAKE_MUSIC_PPM faster (or slower: < 0) than real time: an output clock that is off, as the
 * Echo Show 5's (~350 ppm), for Sendspin's sync; HASSMIC_FAKE_MUSIC_BURST_MS of it vanish from the queue at once as it
 * starts and stay hidden: AudioTrack's buffer behind audio_android.c's slots (the Show 5's: ~137 ms). */
struct stream { FILE *f; unsigned bps; long long t0, written; double speed; long long burst_us; float g; };   /* g: the gain now (gliding) */
static struct stream music, bt, voip, plug;
static long long raw_us(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC_RAW, &ts); return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000; }

static int s_open(struct stream *s, const char *env, const char *def, unsigned rate, unsigned channels)
{
    const char *p = getenv(env);
    s->f = fopen(p ? p : def, "ab");
    s->bps = rate * channels * 2; s->t0 = 0; s->written = 0; s->g = -1;      /* -1: the gain of the first write */
    return s->f ? 0 : -1;
}

static long long s_queued_us(struct stream *s)
{
    if (!s->f || !s->t0) return 0;
    long long played = (long long)((double)(raw_us() - s->t0) * (s->speed ? s->speed : 1)), q = s->written * 1000000 / s->bps - played;
    if (q < 0) { s->t0 = 0; s->written = 0; q = 0; }            /* ran dry */
    return q > s->burst_us ? q - s->burst_us : 0;              /* what the track holds is not seen */
}

static int s_write_raw(struct stream *s, const void *data, size_t len);
/* tests: the gain into the file as the mixer would get it, and into the log when it changes */
static float music_gain = 1;
void audio_music_gain(float g)
{
    if (fabsf(g - music_gain) > 0.0005f) LOGT(LOG_MUSIC, "audio: music gain %.3f\n", g);
    music_gain = g;
}
static float call_gain = 1;
void audio_call_gain(float g)
{
    if (fabsf(g - call_gain) > 0.0005f) LOGT(LOG_MUSIC, "audio: call gain %.3f\n", g);
    call_gain = g;
}

static int s_write(struct stream *s, const void *data, size_t len)
{
    if (!s->f) return -1;
    char buf[8192]; float gain = s == &voip ? call_gain : music_gain;
    if (s->g < 0) s->g = gain;
    if (s->g == 1 && gain == 1) return s_write_raw(s, data, len);
    for (size_t off = 0; off < len; ) {                          /* as the mixer would get it: gliding (resample.c) */
        size_t n = len - off < sizeof buf ? len - off : sizeof buf;
        gain_glide(buf, (const char *)data + off, n, s->bps / 2, &s->g, gain);
        if (s_write_raw(s, buf, n)) return -1;
        off += n;
    }
    return 0;
}

static int s_write_raw(struct stream *s, const void *data, size_t len)
{
    if (!s->f) return -1;
    s_queued_us(s);
    if (!s->t0) s->t0 = raw_us();
    fwrite(data, 1, len, s->f); fflush(s->f); s->written += len;
    while (s_queued_us(s) > 200000) usleep(2000);
    return 0;
}

static void s_close(struct stream *s) { if (s->f) fclose(s->f); s->f = NULL; }

int       music_open(unsigned rate, unsigned channels)
{
    const char *ppm = getenv("HASSMIC_FAKE_MUSIC_PPM"), *burst = getenv("HASSMIC_FAKE_MUSIC_BURST_MS");
    int r = s_open(&music, "HASSMIC_MUSIC", "/tmp/hassmic_music.raw", rate, channels);
    music.speed = ppm ? 1 + atof(ppm) * 1e-6 : 1;
    music.burst_us = burst ? atoll(burst) * 1000 : 0;
    return r;
}
long long music_prime_us(void) { return music.burst_us ? 150000 : 0; }   /* as audio_android.c's, where there is a burst */
long long music_steered_us(void) { return MUSIC_UNSTEERED; }   /* no mixer to ask */
long long music_ahead_us(void) { return music_queued_us(); }
long long music_queued_us(void) { return s_queued_us(&music); }
int       music_write(const void *data, size_t len) { return s_write(&music, data, len); }
void      music_close(void) { s_close(&music); }
int       bt_open(unsigned rate, unsigned channels) { return s_open(&bt, "HASSMIC_BT", "/tmp/hassmic_bt.raw", rate, channels); }
/* a music plugin's: what it plays into $HASSMIC_PLUG_MUSIC, as the music's (tests/fake_plugins_music.py reads it) */
int       plug_open(unsigned rate, unsigned channels) { LOGT(LOG_MUSIC, "audio: plugin stream %u Hz, %u ch\n", rate, channels); return s_open(&plug, "HASSMIC_PLUG_MUSIC", "/tmp/hassmic_plug.raw", rate, channels); }
long long plug_queued_us(void) { return s_queued_us(&plug); }
int       plug_write(const void *data, size_t len) { return s_write(&plug, data, len); }
void      plug_close(void) { s_close(&plug); LOGT(LOG_MUSIC, "audio: plugin stream closed\n"); }   /* (the tests see a stream's end) */
long long bt_queued_us(void) { return s_queued_us(&bt); }
int       bt_write(const void *data, size_t len) { return s_write(&bt, data, len); }
void      bt_close(void) { s_close(&bt); }
int       voip_open(unsigned rate, unsigned channels) { return s_open(&voip, "HASSMIC_VOIP", "/tmp/hassmic_voip.raw", rate, channels); }
long long voip_queued_us(void) { return s_queued_us(&voip); }
/* $HASSMIC_VOIP_FAIL: while that file exists the Voip stream fails, as a mixer stream can (call.c drops micHfp then) */
int       voip_write(const void *data, size_t len)
{
    const char *fail = getenv("HASSMIC_VOIP_FAIL");
    if (fail && access(fail, F_OK) == 0) return -1;
    return s_write(&voip, data, len);
}
void      voip_close(void) { s_close(&voip); }

/* A call's microphone: $HASSMIC_CALL_CAP looped at real-time speed, as the capture (none without it, as on Android).
 * While the file $HASSMIC_CALL_CAP_STALL exists, each read waits 1.5 s and brings nothing, as the mixer's does when the
 * stream stalls (audio_mixer.c) */
static FILE *callcap; static short callblock[800];
int  callmic_present(void) { return getenv("HASSMIC_CALL_CAP") != NULL; }
float callmic_echo_cap(void) { return -30; }             /* (the Dots' measured cap: the tests' micHfp is theirs) */
int  callmic_open(void) { const char *p = getenv("HASSMIC_CALL_CAP"); if (!callcap && p) callcap = fopen(p, "rb"); return callcap ? 0 : -1; }
int  callmic_read(const void **data)
{
    if (!callcap) return -1;
    const char *stall = getenv("HASSMIC_CALL_CAP_STALL");
    if (stall && access(stall, F_OK) == 0) { usleep(1500000); return 0; }
    size_t n = fread(callblock, 2, 800, callcap);
    if (n < 800) { memset(callblock + n, 0, (800 - n) * 2); rewind(callcap); }
    usleep(50000);
    *data = callblock;
    return sizeof callblock;
}
void callmic_close(void) { if (callcap) fclose(callcap); callcap = NULL; }

/* The Bluetooth speaker's route: nothing to move on the PC; btout.c's sockets and encoder run as on the device */
int  audio_a2dp_route(int on, uint64_t addr, const char *name) { (void)addr; (void)name; fprintf(stderr, "btout: output %s\n", on ? "to the speaker" : "to the Echo"); return 0; }
int  audio_a2dp_lost(uint64_t addr) { (void)addr; return 0; }
void audio_a2dp_reset(void) {}
int  audio_a2dp_aipc(void) { return 0; }

/* Volumes: in memory; unset = what the caller expects (as a mixer that cannot be asked).  Tests: the mixer's volumes
 * as files in HASSMIC_FAKE_MIXER instead, one per property as audio_mixer.c names them */
static int vols[3] = { -1, -1, -1 };
static const char *const vol_props[] = { "MainVolume", "TTSVolume", "Mute" };

static const char *fake_mixer(enum vol which, char *file, size_t n)
{
    const char *d = getenv("HASSMIC_FAKE_MIXER");
    if (!d) return NULL;
    snprintf(file, n, "%s/%s", d, vol_props[which]);
    return file;
}

int vol_read(enum vol which, int fallback)
{
    char file[300]; int v = fallback, x;
    if (fake_mixer(which, file, sizeof file)) {
        FILE *f = fopen(file, "r");
        if (f) { if (fscanf(f, "%d", &x) == 1 && x >= 0 && x <= 100) v = x; fclose(f); }
        return v;
    }
    return vols[which] < 0 ? fallback : vols[which];
}

void vol_write(enum vol which, int v)
{
    char file[300];
    if (fake_mixer(which, file, sizeof file)) { FILE *f = fopen(file, "w"); if (f) { fprintf(f, "%d\n", v); fclose(f); } return; }
    vols[which] = v;
}

/* No front end on the PC.  HASSMIC_FAKE_AFE=<ms>:<voice>:<ambient> plays one that answers the wake word's energies
 * after <ms> (an Echo Show 5's took 240 and 380 ms, issue #77), for SIGUSR1's wake word too (wake_none.c) */
void afe_listening(int on) { if (getenv("HASSMIC_FAKE_LISTEN")) fprintf(stderr, "front end: listening %d\n", on); }
void afe_stream_stopped(void) { if (getenv("HASSMIC_FAKE_AFE")) fprintf(stderr, "front end: stream stopped\n"); }
int  afe_arbitration(long ts, long te, char *json, size_t n)
{
    const char *e = getenv("HASSMIC_FAKE_AFE"); int ms; double voice, ambient;
    if (n) json[0] = 0;
    if (!e || sscanf(e, "%d:%lf:%lf", &ms, &voice, &ambient) != 3) return 0;
    fprintf(stderr, "test: front end reading score (%ld-%ld)\n", ts, te);
    usleep((useconds_t)ms * 1000);
    snprintf(json, n, "{\"voiceEnergy\":%.0f,\"ambientEnergy\":%.0f}", voice, ambient);
    return 1;
}
int  afe_eq_get(char *json, size_t n) { if (n) json[0] = 0; return 0; }
void afe_eq_set(const char *json) { (void)json; }

int audio_sco_native(void) { return 0; }
