/* EchoRoot adapter: preserve Amazon's audio DSP; subprocess boundary avoids
 * linking glibc/PulseAudio stock libraries into the static Linux executable.
 * Native audiod owns the speaker volume; PulseAudio's sink stays at 100%.
 * No BT routing or AFE control. */
#define _GNU_SOURCE
#include "audio.h"
#include "misto_lipc.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int capfd = -1;
static pid_t cappid;
static char capdir[128], fifo[160];
static short pcm[800];
static size_t cap_used;
void (*audio_earcon_started)(unsigned lead_ms);
static void stop_child(pid_t pid) {
    if (pid > 0) { kill(pid, SIGTERM); while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {} }
}
void cap_close(void) {
    if (capfd >= 0) close(capfd);
    capfd = -1; cap_used = 0; stop_child(cappid); cappid = 0;
    if (*fifo) unlink(fifo);
    if (*capdir) rmdir(capdir);
    *fifo = *capdir = 0;
}
int cap_open(void) {
    const char *tool = getenv("MISTO_SHMBUF");
    if (!tool) tool = "/usr/local/bin/shmbuf_tool";
    snprintf(capdir, sizeof capdir, "/tmp/hassmic-mic-XXXXXX");
    if (!mkdtemp(capdir)) return -1;
    snprintf(fifo, sizeof fifo, "%s/audio", capdir);
    if (mkfifo(fifo, 0600)) { cap_close(); return -1; }
    /* RDWR prevents startup EOF and blocking open. cap_read checks child health. */
    capfd = open(fifo, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (capfd < 0) { cap_close(); return -1; }
    cappid = fork();
    if (!cappid) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() == 1) _exit(127);
        dup2(STDERR_FILENO, STDOUT_FILENO);
        execl(tool, tool, "-m", "2", "-s", "1", "-S", "BMicsOut.shm", "-o", fifo, (char *)NULL);
        _exit(127);
    }
    if (cappid < 0) { cappid = 0; cap_close(); return -1; }
    return 0;
}
int cap_read(const void **data) {
    static unsigned char buf[sizeof pcm];

    struct pollfd p = { .fd = capfd, .events = POLLIN };
    int r = poll(&p, 1, 500);
    if (r < 0) return errno == EINTR ? 0 : -1;
    if (!r) return kill(cappid, 0) < 0 ? -1 : 0;
    ssize_t n = read(capfd, buf + cap_used, sizeof buf - cap_used);
    if (n < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
    if (!n) return -1;
    cap_used += (size_t)n;
    if (cap_used < sizeof buf) return 0;
    memcpy(pcm, buf, sizeof pcm); cap_used = 0; *data = pcm;
    return sizeof pcm;
}
struct stream { int fd, done; pid_t pid; unsigned rate, channels; };
static struct stream tts = { .fd = -1, .done = -1 }, music = { .fd = -1, .done = -1 }, call = { .fd = -1, .done = -1 };
static float tts_gain = 1, music_gain = 1, call_gain = 1;
static void s_close(struct stream *s, int drain) {
    if (s->fd >= 0) close(s->fd);
    s->fd = -1;
    if (s->done >= 0) {
        struct pollfd p = { .fd = s->done, .events = POLLIN };
        int alive = poll(&p, 1, 0) == 0;
        if (alive && !drain && s->pid > 0) kill(s->pid, SIGTERM);
        int r;
        do { r = poll(&p, 1, 10000); } while (r < 0 && errno == EINTR);
        if (!r && s->pid > 0) { kill(s->pid, SIGTERM); fprintf(stderr, "misto: playback drain timed out\n"); }
        close(s->done); s->done = -1;
    }
    if (s->pid > 0) while (waitpid(s->pid, NULL, 0) < 0 && errno == EINTR) {}
    s->pid = 0;
}
static int s_open(struct stream *s, unsigned rate, unsigned channels) {
    int f[2], done[2]; char r[32], c[32];
    const char *tool = getenv("MISTO_PAPLAY");
    if (!tool) tool = "/usr/bin/paplay";
    if (!rate || !channels || channels > 2) return -1;
    s_close(s, 0);
    snprintf(r, sizeof r, "--rate=%u", rate);
    snprintf(c, sizeof c, "--channels=%u", channels);
    if (pipe2(f, O_CLOEXEC)) return -1;
    if (pipe2(done, O_CLOEXEC)) { close(f[0]); close(f[1]); return -1; }
    s->pid = fork();
    if (!s->pid) {
        close(done[0]);
        fcntl(done[1], F_SETFD, 0); /* EOF when paplay exits, even with SIGCHLD ignored */
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() == 1) _exit(127);
        dup2(f[0], STDIN_FILENO); close(f[0]); close(f[1]);
        execl(tool, tool, "--raw", "--format=s16le", "--latency-msec=100", r, c, (char *)NULL);
        _exit(127);
    }
    close(f[0]); close(done[1]);
    if (s->pid < 0) { close(f[1]); close(done[0]); s->pid = 0; return -1; }
    s->done = done[0];
    s->fd = f[1]; s->rate = rate; s->channels = channels;
    return 0;
}
static int s_write(struct stream *s, const void *data, size_t n, float gain) {
    if (s->fd < 0 || n % 2) return -1;
    unsigned char buf[4096];
    while (n) {
        size_t z = n < sizeof buf ? n : sizeof buf;
        memcpy(buf, data, z);
        if (gain != 1) for (size_t i = 0; i < z; i += 2) {
            short v; memcpy(&v, buf+i, 2);
            float scaled = v * gain;
            v = (short)lrintf(fmaxf(-32768, fminf(32767, scaled)));
            memcpy(buf+i, &v, 2);
        }
        size_t off = 0;
        while (off < z) {
            struct pollfd p = { .fd = s->fd, .events = POLLOUT };
            int r = poll(&p, 1, 5000);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0 || (p.revents & (POLLHUP|POLLERR|POLLNVAL))) return -1;
            ssize_t w = write(s->fd, buf+off, z-off);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) return -1;
            off += w;
        }
        data = (const char *)data+z; n -= z;
    }
    return 0;
}
int play_open(unsigned r, unsigned c) { return s_open(&tts, r, c); }
int play_write(const void *p, size_t n) { return s_write(&tts, p, n, tts_gain); }
void play_close(int drain) { s_close(&tts, drain); }
void audio_tts_gain(float g) { tts_gain = g; }
/* paplay has no latency query on its stdin. Keep an estimate of submitted PCM
 * versus monotonic playback time, so Sendspin does not repeatedly pad every
 * packet as if the output queue were empty. This is not a DAC measurement. */
static long long music_end_us;
static long long audio_now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec*1000000LL+t.tv_nsec/1000; }
int music_open(unsigned r, unsigned c) { music_end_us=0; return s_open(&music, r, c); }
int music_write(const void *p, size_t n) {
    long long at=audio_now_us();
    if (music_end_us<at) music_end_us=at;
    if (music.rate && music.channels) music_end_us+=(long long)(n/(2*music.channels))*1000000/music.rate;
    int rc=s_write(&music,p,n,music_gain);
    if (rc) music_end_us=0;
    return rc;
}
void music_close(void) { s_close(&music, 1); music_end_us=0; }
long long music_queued_us(void) { long long q=music_end_us-audio_now_us(); return q>0?q:0; }
long long music_ahead_us(void) { return music_queued_us(); }
long long music_steered_us(void) { return MUSIC_UNSTEERED; }
long long music_prime_us(void) { return 0; }
void audio_music_gain(float g) { music_gain = g; }
/* Pace only Drop In: without this the playout loop fills the pipe and paplay's
 * buffers with silence before incoming packets arrive. This estimates submitted
 * audio, not PulseAudio or the hardware's actual latency. */
static long long call_end_us;
int voip_open(unsigned r, unsigned c) { call_end_us=0; return s_open(&call, r, c); }
int voip_write(const void *p, size_t n) {
    long long at=audio_now_us();
    if (call_end_us<at) call_end_us=at;
    if (call.rate && call.channels) call_end_us+=(long long)(n/(2*call.channels))*1000000/call.rate;
    int rc=s_write(&call,p,n,call_gain);
    if (rc) call_end_us=0;
    return rc;
}
void voip_close(void) { s_close(&call, 0); call_end_us=0; }
long long voip_queued_us(void) { long long q=call_end_us-audio_now_us(); return q>0?q:0; }
void audio_call_gain(float g) { call_gain = g; }
int bt_open(unsigned r, unsigned c) { (void)r; (void)c; return -1; }
int bt_write(const void *p, size_t n) { (void)p; (void)n; return -1; }
void bt_close(void) {}
long long bt_queued_us(void) { return 0; }
int audio_a2dp_route(int on, uint64_t a, const char *n) { (void)on;(void)a;(void)n;return -1; }
int audio_a2dp_lost(uint64_t a) { (void)a; return -1; }
void audio_a2dp_reset(void) {}
int audio_a2dp_aipc(void) { return 0; }
/* EchoRoot has no adapter for the upstream plugin and native SCO streams yet. */
int plug_open(unsigned r, unsigned c) { (void)r; (void)c; return -1; }
int plug_write(const void *p, size_t n) { (void)p; (void)n; return -1; }
long long plug_queued_us(void) { return 0; }
void plug_close(void) {}
/* The shell owns the mode until EOF on its control pipe, even if hassmic
 * crashes. Keep tool diagnostics out of the PCM pipe. Never take over a
 * non-default mode or reset a mode selected by another service. */
static const char voip_guard[] =
    "mode() { /usr/local/bin/lipc-get-prop com.doppler.audio mode; }\n"
    "setmode() { /usr/local/bin/lipc-set-prop -s com.doppler.audio mode \"$1\" >&2; }\n"
    "[ \"$(mode)\" = default ] || exit 1\n"
    "reader=\n"
    "cleanup() {\n"
    "  if [ -n \"$reader\" ]; then kill \"$reader\" 2>/dev/null; fi\n"
    "  if [ \"$(mode)\" = asr_voip ]; then setmode default; fi\n"
    "}\n"
    "trap cleanup EXIT\n"
    "trap 'exit 1' TERM INT HUP\n"
    "setmode asr_voip || exit 1\n"
    "/usr/local/bin/shmbuf_tool -m 2 -s 1 -p 0 -S BVoIPMic.shm -o /proc/self/fd/3 3>&1 >&2 </dev/null &\n"
    "reader=$!\n"
    "read -r stop || :\n";

static int voice_fd = -1, voice_ctl = -1;
static int16_t voice_block[800];
static size_t voice_used;
int callmic_present(void) {
    const char *enable = getenv("MISTO_VOIP_MIC");
    return (!enable || strcmp(enable, "0")) && !access("/dev/shm/BVoIPMic.shm", R_OK);
}
float callmic_echo_cap(void) { return 0; }
void callmic_close(void) {
    if (voice_ctl >= 0) close(voice_ctl);
    if (voice_fd >= 0) {
        /* Wait briefly for the guard to restore default before another call. */
        struct pollfd p = { voice_fd, 0, 0 };
        poll(&p, 1, 1000);
        close(voice_fd);
    }
    voice_ctl = voice_fd = -1;
    voice_used = 0;
}
int callmic_open(void) {
    int data[2], ctl[2];
    if (voice_fd >= 0 || pipe2(data, O_CLOEXEC)) return -1;
    if (pipe2(ctl, O_CLOEXEC)) { close(data[0]); close(data[1]); return -1; }
    pid_t pid = fork();
    if (!pid) {
        signal(SIGCHLD, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        if (dup2(ctl[0], 0) < 0 || dup2(data[1], 1) < 0) _exit(127);
        for (int i = 3; i < 4096; ++i) close(i);
        execl("/bin/sh", "sh", "-c", voip_guard, (char *)NULL);
        _exit(127);
    }
    close(ctl[0]); close(data[1]);
    voice_ctl = ctl[1]; voice_fd = data[0];
    struct pollfd p = { voice_fd, POLLIN, 0 };
    if (pid < 0 || poll(&p, 1, 1500) <= 0 || !(p.revents & POLLIN)) {
        callmic_close(); return -1;
    }
    fprintf(stderr, "misto: BVoIPMic active\n");
    return 0;
}
int callmic_read(const void **out) {
    while (voice_used < sizeof voice_block) {
        struct pollfd p = { voice_fd, POLLIN, 0 };
        int ready = poll(&p, 1, 150);
        if (!ready) { voice_used = 0; return 0; }
        if (ready < 0 || !(p.revents & POLLIN)) return -1;
        ssize_t n = read(voice_fd, (char *)voice_block + voice_used, sizeof voice_block - voice_used);
        if (n <= 0) return -1;
        voice_used += (size_t)n;
    }
    voice_used = 0;
    *out = voice_block;
    return sizeof voice_block;
}
int audio_sco_native(void) { return 0; }
/* EchoRoot has one shared MainVolume (0..100), not the Dots' TTSVolume.
 * Its rawVolume is a different internal control and must not be driven here.
 * VOL_MUTE is speaker mute, not buttond's physical microphone latch. */
int vol_read(enum vol which, int fallback) {
    int v;
    if (which != VOL_MAIN) return fallback;
    return !misto_lipc_int("com.doppler.audiod", "MainVolume", NULL, &v) && v >= 0 && v <= 100 ? v : fallback;
}
void vol_write(enum vol which, int v) {
    if (which != VOL_MAIN) return;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (!misto_lipc_int("com.doppler.audiod", "MainVolume", &v, NULL))
        fprintf(stderr, "misto: MainVolume=%d\n", v);
}
void afe_listening(int on) { (void)on; }
void afe_stream_stopped(void) {}
int afe_arbitration(long a,long b,char *j,size_t n) { (void)a;(void)b; if(n) *j=0;return 0; }
/* audioproxyd owns this file and rewrites it on the DSP's reply. */
#ifndef MISTO_EQ_TOOL
#define MISTO_EQ_TOOL "/usr/local/bin/lipc-hash-prop"
#endif
#ifndef MISTO_EQ_PATH
#define MISTO_EQ_PATH "/var/local/userEq.cfg"
#endif
static int eq_valid(const char *s, size_t len) {
    static const char *names[] = { "BASS", "MIDRANGE", "TREBLE" };
    const char *p = s;
    unsigned seen = 0;
    if (strncmp(p, "{\"bands\":[", 10)) return 0;
    p += 10;
    for (int i = 0; i < 3; i++) {
        char name[10];
        int used = 0;
        if (sscanf(p, "{\"name\":\"%9[A-Z]\",\"level\":%n", name, &used) != 1 || !used) return 0;
        p += used;
        for (int k = 0; k < 3; k++) if (!strcmp(name, names[k])) seen |= 1u << k;
        if (*p == '-') p++;
        if (*p < '0' || *p > '6') return 0;
        p++;
        if (*p++ != '}' || (i < 2 && *p++ != ',')) return 0;
    }
    return seen == 7 && !strcmp(p, "]}") && (size_t)(p - s) + 2 == len;
}
int afe_eq_get(char *j, size_t n) {
    if (n < 2) return -1;
    j[0] = 0;
    int fd = open(MISTO_EQ_PATH, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    struct stat st;
    ssize_t len = -1;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 && (size_t)st.st_size < n)
        len = read(fd, j, n - 1);
    close(fd);
    if (len > 0 && len == st.st_size) {
        j[len] = 0;
        if (eq_valid(j, len)) return (int)len;
    }
    j[0] = 0;
    return -1;
}
/* The audio daemon has its own local LIPC endpoint even without alexad.
 * The CLI may exit successfully for a rejected message. Confirm via readback. */
static int send_eq(const char *j) {
    char escaped[320], msg[896];
    size_t n = 0;
    for (; *j; j++) {
        if (*j == '"') escaped[n++] = '\\';
        escaped[n++] = *j;
    }
    escaped[n] = 0;
    int len = snprintf(msg, sizeof msg,
        "{protocolVersion = \"1.0\", identifier = \"local-eq-%lld\", namespace = \"EqualizerController\", "
        "type = \"SetBands\", bodyHeader = \"{\\\"value\\\":{\\\"contentType\\\":\\\"application/json\\\"}}\", "
        "body = \"%s\", attachment = \"{\\\"value\\\":{\\\"contentType\\\":\\\"application/octet-stream\\\",\\\"contentLength\\\":0}}\", "
        "voiceRequest = \"\", streamName = \"\", streamOriginService = \"\", requestReplyReconciliationId = (0), priority = (0)}\n",
        audio_now_us(), escaped);
    if (len <= 0 || (size_t)len >= sizeof msg) return -1;
    int in[2];
    if (pipe2(in, O_CLOEXEC)) return -1;
    /* One small message in an empty pipe, before the child can close it. */
    ssize_t written = write(in[1], msg, len);
    close(in[1]);
    if (written != len) { close(in[0]); return -1; }
    pid_t pid = fork();
    if (!pid) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() == 1 || dup2(in[0], 0) < 0) _exit(127);
        execl(MISTO_EQ_TOOL, MISTO_EQ_TOOL, "com.doppler.audio.alexa", "alexaMessage", (char *)NULL);
        _exit(127);
    }
    close(in[0]);
    if (pid < 0) return -1;
    /* hassmic ignores SIGCHLD. ECHILD here means the tool already exited. */
    for (int i = 0; i < 100; i++) {
        int status;
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) return WIFEXITED(status) && !WEXITSTATUS(status) ? 0 : -1;
        if (r < 0 && errno != EINTR) return errno == ECHILD ? 0 : -1;
        usleep(10000);
    }
    if (!waitpid(pid, NULL, WNOHANG)) kill(pid, SIGKILL);
    return -1;
}
void afe_eq_set(const char *j) {
    char prev[160];
    if (strlen(j) >= sizeof prev || !eq_valid(j, strlen(j)) || afe_eq_get(prev, sizeof prev) < 0) {
        fprintf(stderr, "misto: unknown EQ profile, leaving it untouched\n");
        return;
    }
    if (!strcmp(prev, j)) return;
    if (!send_eq(j)) {
        for (int i = 0; i < 50; i++) {
            if (afe_eq_get(prev, sizeof prev) > 0 && !strcmp(prev, j)) {
                fprintf(stderr, "misto: live DSP EQ confirmed\n");
                return;
            }
            usleep(10000);
        }
    }
    fprintf(stderr, "misto: DSP EQ change not confirmed\n");
}
void play_earcon(const short *p,size_t n,unsigned r) {
    struct stream s = { .fd = -1, .done = -1 };
    if (s_open(&s,r,1)) return;
    if (audio_earcon_started) audio_earcon_started(0);
    s_write(&s,p,n*2,1); s_close(&s,1);
}
void play_earcon_while(const short *p,size_t n,unsigned r,int (*go)(void)) {
    struct stream s = { .fd = -1, .done = -1 };
    if (s_open(&s,r,1)) return;
    while (n && go()) { size_t z=n<r/50?n:r/50; if(s_write(&s,p,z*2,1)) break; p+=z;n-=z; }
    s_close(&s,n==0);
}
