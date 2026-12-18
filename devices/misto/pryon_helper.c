/* Echo 1's glibc Pryon in a separate process: no Amazon code is distributed.
 * stdin: framed PCM; stdout: readiness and accepted detections; stderr: diagnostics. */
#define _GNU_SOURCE
#include "pryon_protocol.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Do not use musl's time64 dlsym redirection: this process runs on glibc. */
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern char *dlerror(void);
#define RTLD_NOW 2
#define RTLD_LOCAL 0

typedef struct { const void *data; unsigned size; } blob;
static int (*model_delete)(const char *), (*decoder_delete)(const char *);
static int (*push)(const char *, uint64_t, const int16_t *, unsigned);

static int send_event(const struct misto_pryon_event *e) {
    return write(1, e, sizeof *e) == (ssize_t)sizeof *e ? 0 : -1;
}
static int read_all(void *buf, unsigned n) {
    unsigned char *p = buf;
    while (n) { ssize_t k = read(0, p, n); if (k <= 0) return -1; p += k; n -= (unsigned)k; }
    return 0;
}
/* Echo 1's 2020 library has end at +0x10; the newer library has it at +0x40. */
static void result(const char *id, void *raw) {
    const uint32_t *r = raw;
    struct misto_pryon_event e = { .kind = MISTO_PRYON_RESULT };
    if (!id || strcmp(id, "misto") || !raw || r[9] != 2 || !r[7]) return;
    e.begin_lo = r[2]; e.begin_hi = r[3]; e.end_lo = r[4]; e.end_hi = r[5];
    strncpy(e.word, (const char *)(uintptr_t)r[7], sizeof e.word - 1);
    (void)send_event(&e);
}
int main(int argc, char **argv) {
    struct misto_pryon_event ready = { .kind = MISTO_PRYON_READY, .status = 1 };
    if (argc != 2) { send_event(&ready); return 1; }
    void *h = dlopen("/usr/local/lib/libpryon.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) { dprintf(2, "misto pryon: %s\n", dlerror()); send_event(&ready); return 1; }
    int (*model_new)(const char *, const char *, const char *) = dlsym(h, "PryonModelSet_New");
    int (*decoder_new)(const char *, const char *, const char *, blob, blob) = dlsym(h, "PryonDecoder_NewPcmInt16");
    int (*callback)(void (*)(const char *, void *)) = dlsym(h, "PryonApi_SetEnumeratedResultCallback");
    model_delete = dlsym(h, "PryonModelSet_Delete"); decoder_delete = dlsym(h, "PryonDecoder_Delete");
    push = dlsym(h, "PryonDecoder_PushAudioEventSamples");
    if (!model_new || !decoder_new || !callback || !model_delete || !decoder_delete || !push) {
        dprintf(2, "misto pryon: incompatible library\n"); send_event(&ready); return 1;
    }
    int loaded = 0, opened = 0; blob empty = { 0, 0 };
    if (callback(result) || model_new("misto-model", argv[1], "")) goto done;
    loaded = 1;
    if (decoder_new("misto", "misto-model", "pryon", empty, empty)) goto done;
    opened = 1; ready.status = 0;
    if (send_event(&ready)) goto done;
    for (;;) {
        struct misto_pryon_audio a;
        if (read_all(&a, 12)) break;
        if (!a.count || a.count > MISTO_PRYON_SAMPLES || read_all(a.pcm, a.count * 2)) break;
        uint64_t start = (uint64_t)a.start_lo | ((uint64_t)a.start_hi << 32);
        if (push("misto", start, a.pcm, a.count)) { dprintf(2, "misto pryon: audio refused\n"); break; }
    }
done:
    if (ready.status) send_event(&ready);
    if (opened) decoder_delete("misto");
    if (loaded) model_delete("misto-model");
    return ready.status ? 1 : 0;
}
