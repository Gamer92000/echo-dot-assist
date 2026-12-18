/* Echo 1: the vendor library is glibc, while hassmic is static musl. A small
 * glibc child owns the vendor library; only framed PCM and results cross pipes. */
#include "wake.h"
#include "../../devices/misto/pryon_protocol.h"
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct slot { int input, output; pthread_t reader; atomic_int running; wake_cb callback; int number; };
static struct slot slots[WAKE_SLOTS] = { { .input = -1, .output = -1 }, { .input = -1, .output = -1 } };

static void *read_results(void *arg) {
    struct slot *s = arg;
    while (atomic_load(&s->running)) {
        struct pollfd p = { .fd = s->output, .events = POLLIN };
        int rc = poll(&p, 1, 200);
        if (rc < 0) continue;
        if (!rc) continue;
        if (!(p.revents & POLLIN)) break;
        struct misto_pryon_event e;
        if (read(s->output, &e, sizeof e) != sizeof e) break;
        e.word[sizeof e.word - 1] = 0;
        if (e.kind == MISTO_PRYON_RESULT && e.word[0]) {
            uint64_t begin = (uint64_t)e.begin_lo | ((uint64_t)e.begin_hi << 32);
            uint64_t end = (uint64_t)e.end_lo | ((uint64_t)e.end_hi << 32);
            if (end >= begin && atomic_load(&s->running)) s->callback(s->number, e.word, begin, end);
        }
    }
    if (atomic_exchange(&s->running, 0)) fprintf(stderr, "misto pryon: helper stopped\n");
    return NULL;
}
static int open_vendor(int slot, const char *manifest, wake_cb cb) {
    int in[2] = { -1, -1 }, out[2] = { -1, -1 };
    struct slot *s = &slots[slot];
    const char *helper = getenv("HASSMIC_PRYON_HELPER");
    if (!helper || !*helper) helper = "/home/root/echo1-assist/misto-pryon-helper";
    if (!manifest || !cb || pipe(in) || pipe(out)) goto fail;
    pid_t pid = fork();
    if (pid < 0) goto fail;
    if (!pid) {
        if (dup2(in[0], 0) < 0 || dup2(out[1], 1) < 0) _exit(126);
        for (int i = 3; i < 4096; i++) close(i);
        execl(helper, helper, manifest, (char *)NULL);
        _exit(127);
    }
    close(in[0]); in[0] = -1; close(out[1]); out[1] = -1;
    struct pollfd p = { .fd = out[0], .events = POLLIN };
    struct misto_pryon_event ready;
    if (poll(&p, 1, 10000) <= 0 || !(p.revents & POLLIN) ||
        read(out[0], &ready, sizeof ready) != sizeof ready ||
        ready.kind != MISTO_PRYON_READY || ready.status) {
        fprintf(stderr, "misto pryon: helper could not load model\n"); goto fail;
    }
    if (fcntl(in[1], F_SETFL, O_NONBLOCK) < 0) goto fail;
    s->input = in[1]; s->output = out[0]; s->callback = cb; s->number = slot;
    atomic_store(&s->running, 1);
    if (pthread_create(&s->reader, NULL, read_results, s)) { atomic_store(&s->running, 0); goto fail; }
    fprintf(stderr, "misto pryon: model ready (slot %d)\n", slot);
    return 0;
fail:
    for (int i = 0; i < 2; i++) { if (in[i] >= 0) close(in[i]); if (out[i] >= 0) close(out[i]); }
    s->input = s->output = -1;
    return -1;
}
static void feed_vendor(int slot, const int16_t *pcm, size_t count) {
    struct slot *s = &slots[slot];
    uint64_t start = wake_fed();
    while (count && atomic_load(&s->running)) {
        struct misto_pryon_audio a;
        size_t n = count > MISTO_PRYON_SAMPLES ? MISTO_PRYON_SAMPLES : count;
        a.count = n; a.start_lo = (uint32_t)start; a.start_hi = (uint32_t)(start >> 32);
        memcpy(a.pcm, pcm, n * 2);
        /* One write smaller than PIPE_BUF; a busy decoder drops a block rather than blocking capture. */
        if (write(s->input, &a, 12 + n * 2) != (ssize_t)(12 + n * 2))
            fprintf(stderr, "misto pryon: dropped audio block\n");
        pcm += n; count -= n; start += n;
    }
}
static void property_vendor(const char *name, int value) { (void)name; (void)value; }
static void close_vendor(int slot) {
    struct slot *s = &slots[slot];
    if (s->input < 0) return;
    atomic_store(&s->running, 0);
    close(s->input); s->input = -1;
    pthread_join(s->reader, NULL);
    close(s->output); s->output = -1;
}
static int afe_times(int slot, long *start, long *end) { (void)slot; (void)start; (void)end; return 0; }
const char *wake_attributes(void) { return NULL; }
const struct wake_engine wake_vendor = { open_vendor, feed_vendor, NULL, property_vendor, close_vendor, afe_times };
