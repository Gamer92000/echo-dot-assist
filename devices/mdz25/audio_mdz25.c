/* MDZ-25-DA: SoundAI supplies processed mono through one FIFO; system ALSA
 * supplies independent playback streams through a shared dmix PCM.  Keeping
 * libasound's ABI here avoids installing firmware libraries or headers. */
#define _GNU_SOURCE
#include "audio.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct _snd_pcm snd_pcm_t;
typedef unsigned long snd_pcm_uframes_t;
typedef long snd_pcm_sframes_t;
enum { PCM_PLAYBACK = 0, PCM_NONBLOCK = 1, PCM_S16_LE = 2, PCM_RW_INTERLEAVED = 3 };
static struct {
    void *library;
    int (*open)(snd_pcm_t **, const char *, int, int);
    int (*set_params)(snd_pcm_t *, int, int, unsigned, unsigned, int, unsigned);
    snd_pcm_sframes_t (*writei)(snd_pcm_t *, const void *, snd_pcm_uframes_t);
    int (*recover)(snd_pcm_t *, int, int);
    int (*delay)(snd_pcm_t *, snd_pcm_sframes_t *);
    int (*wait)(snd_pcm_t *, int);
    int (*drain)(snd_pcm_t *);
    int (*drop)(snd_pcm_t *);
    int (*close)(snd_pcm_t *);
    const char *(*strerror)(int);
    int ready;
} alsa;
static pthread_once_t alsa_once = PTHREAD_ONCE_INIT;

static void load_alsa(void)
{
    alsa.library = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!alsa.library) {
        fprintf(stderr, "mdz25 audio: libasound: %s\n", dlerror());
        return;
    }
#define GET(member, symbol) do { *(void **)(&alsa.member) = dlsym(alsa.library, symbol); \
    if (!alsa.member) { fprintf(stderr, "mdz25 audio: missing %s\n", symbol); return; } } while (0)
    GET(open, "snd_pcm_open"); GET(set_params, "snd_pcm_set_params");
    GET(writei, "snd_pcm_writei"); GET(recover, "snd_pcm_recover");
    GET(delay, "snd_pcm_delay"); GET(wait, "snd_pcm_wait");
    GET(drain, "snd_pcm_drain"); GET(drop, "snd_pcm_drop");
    GET(close, "snd_pcm_close"); GET(strerror, "snd_strerror");
#undef GET
    alsa.ready = 1;
}

static long long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int cap_fd = -1;
static unsigned char cap_block[1600];
static size_t cap_used;
static pthread_mutex_t cap_lock = PTHREAD_MUTEX_INITIALIZER;
static const char *capture_path(void)
{
    const char *p = getenv("HASSMIC_CAPTURE_FIFO");
    return p && *p ? p : "/tmp/mdz25-mic.pcm";
}
static int open_capture(void)
{
    struct stat st;
    const char *p = capture_path();
    int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return -1;
    if (fstat(fd, &st) || !S_ISFIFO(st.st_mode)) {
        close(fd); errno = EINVAL; return -1;
    }
    /* The producer holds its FIFO open while the app is stopped. Discard that
     * old audio so wake detection starts at the current microphone time. */
    unsigned char old[4096];
    for (int n = 0; n < 16 && read(fd, old, sizeof old) > 0; n++) {}
    return fd;
}
int cap_open(void)
{
    pthread_mutex_lock(&cap_lock);
    if (cap_fd >= 0) close(cap_fd);
    cap_fd = open_capture(); cap_used = 0;
    int result = cap_fd >= 0 ? 0 : -1;
    if (result) fprintf(stderr, "mdz25 capture: %s: %s\n", capture_path(), strerror(errno));
    pthread_mutex_unlock(&cap_lock);
    return result;
}
int cap_read(const void **data)
{
    int result = 0;
    long long until = mono_ms() + 500;
    pthread_mutex_lock(&cap_lock);
    *data = NULL;
    while (cap_used < sizeof cap_block) {
        if (cap_fd < 0) {
            cap_fd = open_capture();
            if (cap_fd < 0) break; /* producer may recreate its FIFO on restart */
        }
        long long left = until - mono_ms();
        if (left <= 0) break;
        struct pollfd p = { cap_fd, POLLIN, 0 };
        int ready = poll(&p, 1, (int)left);
        if (ready < 0) { if (errno == EINTR) continue; result = -1; break; }
        if (!ready) break;
        if (p.revents & POLLIN) {
            ssize_t n = read(cap_fd, cap_block + cap_used, sizeof cap_block - cap_used);
            if (n > 0) { cap_used += (size_t)n; continue; }
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (n < 0) { result = -1; break; }
        }
        if (p.revents & (POLLHUP | POLLERR | POLLNVAL)) {
            close(cap_fd); cap_fd = -1; cap_used = 0;
            usleep(50000); /* an absent writer makes poll report HUP immediately */
        }
    }
    if (cap_used == sizeof cap_block) {
        *data = cap_block; cap_used = 0; result = sizeof cap_block;
    }
    pthread_mutex_unlock(&cap_lock);
    return result;
}
void cap_close(void)
{
    pthread_mutex_lock(&cap_lock);
    if (cap_fd >= 0) close(cap_fd);
    cap_fd = -1; cap_used = 0;
    pthread_mutex_unlock(&cap_lock);
}

struct stream {
    snd_pcm_t *pcm;
    unsigned rate, channels;
    long long queued_us, queue_at_ms;
    pthread_mutex_t lock;
};
#define STREAM_INIT { NULL, 0, 0, 0, 0, PTHREAD_MUTEX_INITIALIZER }
static struct stream speech = STREAM_INIT, music = STREAM_INIT;
static struct stream bluetooth = STREAM_INIT, voip = STREAM_INIT;
static _Atomic float tts_gain = 1, music_gain = 1, call_gain = 1;
static _Atomic int volume_tts = 100, muted;
static _Atomic int volume_main = -1;
static pthread_mutex_t volume_lock = PTHREAD_MUTEX_INITIALIZER;
/* mysoftvol is the firmware's 0..255 software-volume control; its full range
 * must be available so 100% is not capped at less than half its steps. */
#define MIXER_MAX 255
void (*audio_earcon_started)(unsigned lead_ms);

static void s_close_locked(struct stream *s, int drain)
{
    if (!s->pcm) return;
    if (drain) {
        int err;
        long long until = mono_ms() + 1000;
        while ((err = alsa.drain(s->pcm)) == -EAGAIN && mono_ms() < until)
            alsa.wait(s->pcm, 50);
        if (err < 0 && err != -EPIPE) fprintf(stderr, "mdz25 audio: drain: %s\n", alsa.strerror(err));
    } else alsa.drop(s->pcm);
    alsa.close(s->pcm); s->pcm = NULL; s->rate = s->channels = 0;
    s->queued_us = s->queue_at_ms = 0;
}
/* This firmware's dmix delay stays at 235 ms when it has not started; waiting
 * for it to fall prevents Sendspin from writing the first block. Account for
 * accepted frames against monotonic time instead. ALSA still paces writei. */
static long long queue_now(struct stream *s)
{
    long long now = mono_ms();
    if (s->queue_at_ms) {
        long long elapsed = (now - s->queue_at_ms) * 1000;
        if (elapsed > 0) s->queued_us = elapsed >= s->queued_us ? 0 : s->queued_us - elapsed;
    }
    s->queue_at_ms = now;
    return s->queued_us;
}
static int s_open(struct stream *s, unsigned rate, unsigned channels)
{
    pthread_once(&alsa_once, load_alsa);
    if (!alsa.ready || !rate || rate > 192000 || !channels || channels > 2) return -1;
    const char *device = getenv("HASSMIC_PLAYBACK_PCM");
    if (!device || !*device) device = "default";
    pthread_mutex_lock(&s->lock);
    s_close_locked(s, 0);
    int err = alsa.open(&s->pcm, device, PCM_PLAYBACK, PCM_NONBLOCK);
    if (err >= 0) err = alsa.set_params(s->pcm, PCM_S16_LE, PCM_RW_INTERLEAVED,
                                       channels, rate, 1, 80000);
    if (err < 0) {
        fprintf(stderr, "mdz25 audio: %s %u Hz/%u ch: %s\n", device, rate, channels, alsa.strerror(err));
        if (s->pcm) alsa.close(s->pcm);
        s->pcm = NULL;
    } else { s->rate = rate; s->channels = channels; }
    pthread_mutex_unlock(&s->lock);
    return err < 0 ? -1 : 0;
}
static int s_write(struct stream *s, const void *data, size_t len, float gain)
{
    const int16_t *input = data;
    int16_t buffer[2048];
    int result = 0;
    pthread_mutex_lock(&s->lock);
    if (!s->pcm || !data || len % (s->channels * 2)) { result = -1; goto done; }
    if (atomic_load(&muted)) gain = 0;
    while (len) {
        size_t count = len / 2;
        if (count > sizeof buffer / sizeof *buffer) count = sizeof buffer / sizeof *buffer;
        count -= count % s->channels;
        for (size_t i = 0; i < count; i++) {
            float v = input[i] * gain;
            buffer[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        size_t frames = count / s->channels, offset = 0;
        unsigned recoveries = 0;
        long long stall_since = mono_ms();
        while (offset < frames) {
            snd_pcm_sframes_t n = alsa.writei(s->pcm, buffer + offset * s->channels, frames - offset);
            if (n > 0) {
                queue_now(s);
                s->queued_us += (long long)n * 1000000 / s->rate;
                offset += (size_t)n; recoveries = 0; stall_since = mono_ms(); continue;
            }
            if (n == -EINTR) continue;
            if (n == 0 || n == -EAGAIN) {
                int ready = alsa.wait(s->pcm, 100);
                if ((ready >= 0 || ready == -EINTR) && mono_ms() - stall_since < 500) continue;
                if (ready < 0 && ready != -EINTR && alsa.recover(s->pcm, ready, 1) >= 0 && ++recoveries <= 3) continue;
                fprintf(stderr, "mdz25 audio: playback stalled\n"); result = -1; goto done;
            }
            if (++recoveries > 3 || alsa.recover(s->pcm, (int)n, 1) < 0) {
                fprintf(stderr, "mdz25 audio: write: %s\n", alsa.strerror((int)n)); result = -1; goto done;
            }
        }
        input += count; len -= count * 2;
    }
done:
    pthread_mutex_unlock(&s->lock);
    return result;
}
static void s_close(struct stream *s, int drain)
{
    pthread_mutex_lock(&s->lock); s_close_locked(s, drain); pthread_mutex_unlock(&s->lock);
}
static long long s_queued(struct stream *s)
{
    long long result = 0;
    pthread_mutex_lock(&s->lock);
    if (s->pcm) result = queue_now(s);
    pthread_mutex_unlock(&s->lock);
    return result;
}
static float safe_gain(float v) { return isfinite(v) && v >= 0 ? (v > 4 ? 4 : v) : 0; }
void audio_tts_gain(float v) { atomic_store(&tts_gain, safe_gain(v)); }
void audio_music_gain(float v) { atomic_store(&music_gain, safe_gain(v)); }
void audio_call_gain(float v) { atomic_store(&call_gain, safe_gain(v)); }
int play_open(unsigned r, unsigned c) { return s_open(&speech, r, c); }
int play_write(const void *d, size_t n) { return s_write(&speech, d, n, atomic_load(&tts_gain) * atomic_load(&volume_tts) / 100.0f); }
void play_close(int drain) { s_close(&speech, drain); }
int music_open(unsigned r, unsigned c) { return s_open(&music, r, c); }
int music_write(const void *d, size_t n) { return s_write(&music, d, n, atomic_load(&music_gain)); }
long long music_queued_us(void) { return s_queued(&music); }
long long music_ahead_us(void) { return music_queued_us(); }
long long music_steered_us(void) { return MUSIC_UNSTEERED; }
/* Plugin output and native SCO are not adapted for this backend yet. */
int plug_open(unsigned r, unsigned c) { (void)r; (void)c; return -1; }
int plug_write(const void *p, size_t n) { (void)p; (void)n; return -1; }
long long plug_queued_us(void) { return 0; }
void plug_close(void) {}
int audio_sco_native(void) { return 0; }
long long music_prime_us(void) { return 0; }
void music_close(void) { s_close(&music, 0); }
int bt_open(unsigned r, unsigned c) { return s_open(&bluetooth, r, c); }
int bt_write(const void *d, size_t n) { return s_write(&bluetooth, d, n, atomic_load(&music_gain)); }
long long bt_queued_us(void) { return s_queued(&bluetooth); }
void bt_close(void) { s_close(&bluetooth, 0); }
int voip_open(unsigned r, unsigned c) { return s_open(&voip, r, c); }
int voip_write(const void *d, size_t n) { return s_write(&voip, d, n, atomic_load(&call_gain)); }
long long voip_queued_us(void) { return s_queued(&voip); }
void voip_close(void) { s_close(&voip, 0); }
/* The core already fans the processed capture out to calls.  Opening a second
 * FIFO reader would divide the bytes between consumers rather than duplicate. */
int callmic_present(void) { return 0; }
float callmic_echo_cap(void) { return 0; }
int callmic_open(void) { return -1; }
int callmic_read(const void **data) { if (data) *data = NULL; return -1; }
void callmic_close(void) {}
int audio_a2dp_route(int on, uint64_t a, const char *n) { (void)on; (void)a; (void)n; return -1; }
int audio_a2dp_lost(uint64_t a) { (void)a; return -1; }
void audio_a2dp_reset(void) {}
int audio_a2dp_aipc(void) { return 0; }

static int read_mixer(int fallback)
{
    FILE *f = popen("amixer -D hw:0 cget name=mysoftvol 2>/dev/null", "r");
    if (!f) return fallback;
    char line[256]; int left = -1;
    while (fgets(line, sizeof line, f)) {
        char *values = strstr(line, ": values=");
        if (values && sscanf(values + 9, "%d", &left) == 1) break;
    }
    pclose(f);
    if (left < 0 || left > 255) return fallback;
    if (left > MIXER_MAX) left = MIXER_MAX;
    return (left * 100 + MIXER_MAX / 2) / MIXER_MAX;
}
int vol_read(enum vol which, int fallback)
{
    if (which == VOL_MAIN) {
        pthread_mutex_lock(&volume_lock);
        int old = atomic_load(&volume_main);
        int v = read_mixer(old >= 0 ? old : fallback);
        atomic_store(&volume_main, v);
        pthread_mutex_unlock(&volume_lock);
        return v;
    }
    return which == VOL_TTS ? atomic_load(&volume_tts) : atomic_load(&muted);
}
void vol_write(enum vol which, int value)
{
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    if (which == VOL_MAIN) {
        int raw = (value * MIXER_MAX + 50) / 100;
        char cmd[128];
        snprintf(cmd, sizeof cmd, "amixer -q -D hw:0 cset name=mysoftvol %d,%d >/dev/null 2>&1", raw, raw);
        pthread_mutex_lock(&volume_lock);
        (void)system(cmd); /* hassmic ignores SIGCHLD, so ECHILD need not mean failure */
        int actual = read_mixer(-1);
        if (actual >= 0) atomic_store(&volume_main, actual);
        else fprintf(stderr, "mdz25 audio: cannot confirm mysoftvol setting\n");
        pthread_mutex_unlock(&volume_lock);
    } else if (which == VOL_TTS) atomic_store(&volume_tts, value);
    else atomic_store(&muted, !!value);
}
void afe_listening(int on) { (void)on; }
int afe_arbitration(long s, long e, char *json, size_t n) { (void)s; (void)e; if (n) *json = 0; return 0; }
void afe_stream_stopped(void) {}
int afe_eq_get(char *json, size_t n) { if (n) *json = 0; return 0; }
void afe_eq_set(const char *json) { (void)json; }

void play_earcon(const short *pcm, size_t samples, unsigned rate)
{
    struct stream s = STREAM_INIT;
    if (!s_open(&s, rate, 1)) {
        if (audio_earcon_started) audio_earcon_started(0);
        s_write(&s, pcm, samples * 2, atomic_load(&tts_gain));
        s_close(&s, 1);
    }
    pthread_mutex_destroy(&s.lock);
}
void play_earcon_while(const short *pcm, size_t samples, unsigned rate, int (*go)(void))
{
    struct stream s = STREAM_INIT;
    if (!s_open(&s, rate, 1)) {
        if (audio_earcon_started) audio_earcon_started(0);
        for (size_t p = 0; p < samples && go();) {
            size_t n = samples - p;
            unsigned chunk = rate / 50;
            if (!chunk) chunk = 1;
            if (n > chunk) n = chunk;
            if (s_write(&s, pcm + p, n * 2, atomic_load(&tts_gain))) break;
            p += n;
        }
        s_close(&s, 0);
    }
    pthread_mutex_destroy(&s.lock);
}
