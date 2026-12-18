#define _GNU_SOURCE
#include "remote_misto.h"
#include "msbc.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

void misto_msbc_init(struct misto_msbc *s) { memset(s, 0, sizeof *s); sbc_init(&s->decoder); }

size_t misto_msbc_feed(struct misto_msbc *s, const uint8_t *in, size_t n,
                       int16_t *out, size_t capacity)
{
    size_t written = 0;
    while (n) {
        size_t k = sizeof s->input - s->used;
        if (k > n) k = n;
        if (!k) { s->used = 0; break; }
        memcpy(s->input + s->used, in, k); s->used += k; in += k; n -= k;
        size_t pos = 0;
        while (s->used - pos >= MSBC_PACKET) {
            uint8_t *p = s->input + pos;
            if (p[0] != 1 || (p[1] != 8 && p[1] != 56 && p[1] != 200 && p[1] != 248) || p[2] != 0xad) { pos++; continue; }
            if (capacity - written < MSBC_SAMPLES) break;
            if (msbc_decode(&s->decoder, p + 2, MSBC_FRAME, out + written) != MSBC_FRAME) { s->invalid++; pos++; continue; }
            s->frames++; written += MSBC_SAMPLES; pos += MSBC_PACKET;
        }
        s->used -= pos; memmove(s->input, s->input + pos, s->used);
        if (!pos && s->used == sizeof s->input) break;
    }
    return written;
}

#define REMOTE_QUEUE (16000 * 4)
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int16_t queue[REMOTE_QUEUE];
static size_t read_at, queued;
static int active, held, worker, ready;

static int remote_state(int *is_held)
{
    pthread_mutex_lock(&lock);
    int a = active; *is_held = held;
    pthread_mutex_unlock(&lock);
    return a;
}

static void remote_put(const int16_t *p, size_t n)
{
    pthread_mutex_lock(&lock);
    if (active) {
        for (size_t i = 0; i < n; i++) {
            if (queued == REMOTE_QUEUE) { read_at = (read_at + 1) % REMOTE_QUEUE; queued--; }
            /* The remote's decoded signal is quiet on Echo 1. Saturate, not wrap. */
            int v = (int)p[i] * 4;
            if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
            queue[(read_at + queued++) % REMOTE_QUEUE] = (int16_t)v;
        }
        if (n) ready = 1;
    }
    pthread_mutex_unlock(&lock);
}

static long long mono_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* SIGCHLD is ignored by hassmic: an exited child's PID can be reused at once.
 * Only signal the child while its inherited lifetime pipe is still open, and
 * only while waitpid confirms it is our live child. Never wait indefinitely. */
static void stop_parec(pid_t pid, int done)
{
    if (pid > 0 && done >= 0) {
        struct pollfd p = { done, POLLIN, 0 };
        int r;
        do { r = poll(&p, 1, 0); } while (r < 0 && errno == EINTR);
        if (r == 0 && waitpid(pid, NULL, WNOHANG) == 0) {
            if (kill(-pid, SIGTERM) < 0 && errno == ESRCH && waitpid(pid, NULL, WNOHANG) == 0)
                kill(pid, SIGTERM);
        }
    }
    if (done >= 0) close(done);
}

static void *remote_worker(void *arg)
{
    (void)arg;
    struct misto_msbc dec; misto_msbc_init(&dec);
    long long until = mono_ms() + 5000, released_at = 0;
    const char *tool = getenv("MISTO_PAREC");
    if (!tool) tool = "/usr/bin/parec";
    int child_fd = -1, done_fd = -1; pid_t pid = -1;
    for (;;) {
        int is_held;
        if (!remote_state(&is_held)) break;
        long long now = mono_ms();
        if (!is_held && !released_at) released_at = now;
        if ((!is_held && now - released_at >= 350) || (child_fd < 0 && now >= until)) break;
        if (child_fd < 0) {
            if (!is_held) break;
            int f[2], done[2];
            if (pipe2(f, O_CLOEXEC | O_NONBLOCK)) break;
            if (pipe2(done, O_CLOEXEC)) { close(f[0]); close(f[1]); break; }
            pid = fork();
            if (!pid) {
                setpgid(0, 0);
                prctl(PR_SET_PDEATHSIG, SIGTERM);
                if (getppid() == 1) _exit(127);
                close(done[0]);
                fcntl(done[1], F_SETFD, 0);
                int nullfd = open("/dev/null", O_WRONLY);
                if (nullfd >= 0) { dup2(nullfd, STDERR_FILENO); close(nullfd); }
                dup2(f[1], STDOUT_FILENO); close(f[0]); close(f[1]);
                int flags = fcntl(STDOUT_FILENO, F_GETFL);
                if (flags >= 0) fcntl(STDOUT_FILENO, F_SETFL, flags & ~O_NONBLOCK);
                execl(tool, tool, "--device=lab126-bt-source", "--raw", "--rate=8000",
                      "--format=s16le", "--channels=1", "--latency-msec=100", (char *)NULL);
                _exit(127);
            }
            close(f[1]); close(done[1]);
            if (pid < 0) { close(f[0]); close(done[0]); break; }
            setpgid(pid, pid);
            child_fd = f[0]; done_fd = done[0];
        }
        struct pollfd p = { child_fd, POLLIN, 0 };
        int r = poll(&p, 1, 100);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) break;
        if (r && (p.revents & POLLIN)) {
            uint8_t raw[4096]; int16_t pcm[(4096 / MSBC_PACKET + 3) * MSBC_SAMPLES];
            ssize_t n = read(child_fd, raw, sizeof raw);
            if (n > 0) { size_t k = misto_msbc_feed(&dec, raw, (size_t)n, pcm, sizeof pcm / sizeof *pcm); remote_put(pcm, k); }
        }
        if (r && (p.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            close(child_fd); child_fd = -1;
            stop_parec(pid, done_fd); pid = -1; done_fd = -1;
            usleep(250000);
        }
    }
    if (child_fd >= 0) close(child_fd);
    stop_parec(pid, done_fd);
    pthread_mutex_lock(&lock);
    if (!ready) active = 0;
    worker = 0;
    pthread_mutex_unlock(&lock);
    fprintf(stderr, "remote: capture ended, %u frames, %u invalid\n", dec.frames, dec.invalid);
    return NULL;
}

int misto_remote_begin(void)
{
    pthread_t t;
    pthread_mutex_lock(&lock);
    if (active || worker) { pthread_mutex_unlock(&lock); return 0; }
    active = held = worker = 1; ready = 0; read_at = queued = 0;
    if (pthread_create(&t, NULL, remote_worker, NULL)) { active = held = worker = 0; pthread_mutex_unlock(&lock); return 0; }
    pthread_detach(t);
    pthread_mutex_unlock(&lock);
    fprintf(stderr, "remote: waiting for voice audio\n");
    return 1;
}
void misto_remote_release(void) { pthread_mutex_lock(&lock); held = 0; pthread_mutex_unlock(&lock); }
int misto_remote_ready(void) { pthread_mutex_lock(&lock); int r = active && ready; pthread_mutex_unlock(&lock); return r; }
void misto_remote_take(int16_t *out, size_t n)
{
    pthread_mutex_lock(&lock);
    for (size_t i = 0; i < n; i++) {
        out[i] = queued ? queue[read_at] : 0;
        if (queued) { queue[read_at] = 0; read_at = (read_at + 1) % REMOTE_QUEUE; queued--; }
    }
    pthread_mutex_unlock(&lock);
}
void misto_remote_end(void)
{
    pthread_mutex_lock(&lock);
    active = held = ready = 0; read_at = queued = 0; memset(queue, 0, sizeof queue);
    pthread_mutex_unlock(&lock);
}
