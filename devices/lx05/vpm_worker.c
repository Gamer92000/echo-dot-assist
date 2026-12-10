/* LX05 stock voice front end, isolated from hassmic in its own process.
 * libvpm and its models are supplied by the speaker firmware, not this project.
 * The callback ABI was reconstructed from ROM 1.46.2 and tested on one unit.
 * Processed 16 kHz mono S16_LE PCM is written to inherited descriptor 3. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <unistd.h>

static volatile sig_atomic_t pipe_failed;
static unsigned dropped;
static int capture_asr(void *ctx, const void *pcm, unsigned bytes) {
    (void)ctx; (void)pcm; (void)bytes; return 0;
}
static void capture_wake(float angle, int status, unsigned result) {
    (void)angle; (void)status; (void)result;
}
static void capture_dump(const void *pcm, unsigned bytes, unsigned a, unsigned b) {
    (void)pcm; (void)bytes; (void)a; (void)b;
}
static void capture_voip(void *ctx, const void *pcm, unsigned bytes) {
    (void)ctx;
    if (!pcm || !bytes || bytes > 4096 || (bytes & 1)) { pipe_failed = 1; return; }
    ssize_t n = write(3, pcm, bytes);
    if (n == (ssize_t)bytes) return;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        if (++dropped == 1 || !(dropped % 100))
            fprintf(stderr, "lx05 vpm: dropped %u audio blocks\n", dropped);
        return;
    }
    pipe_failed = 1;
}
static void capture_event(int event) { (void)event; }
static void capture_volume(float value) { (void)value; }
typedef int (*init_fn)(double, int, const char *,
                       int (*)(void *, const void *, unsigned),
                       void (*)(float, int, unsigned),
                       void (*)(const void *, unsigned, unsigned, unsigned),
                       void (*)(void *, const void *, unsigned),
                       void (*)(int), void (*)(float), void *, void *, void *);

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() == 1) return 2;
    int flags = fcntl(3, F_GETFL);
    if (flags < 0 || fcntl(3, F_SETFL, flags | O_NONBLOCK) < 0) return 3;
    void *lib = dlopen("/usr/lib/libvpm.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "lx05 vpm: dlopen: %s\n", dlerror()); return 4; }
    init_fn init = (init_fn)dlsym(lib, "init_system");
    int (*start)(void) = dlsym(lib, "start_service");
    void (*voip)(int) = dlsym(lib, "set_voip_flag");
    if (!init || !start || !voip) { fprintf(stderr, "lx05 vpm: missing symbol\n"); return 5; }
    int ctx = 1;
    int rc = init(0.4, 0, "/usr/share/horizon", capture_asr, capture_wake,
                  capture_dump, capture_voip, capture_event, capture_volume,
                  &ctx, &ctx, &ctx);
    if (rc) { fprintf(stderr, "lx05 vpm: init failed: %d\n", rc); return 6; }
    rc = start();
    if (rc) { fprintf(stderr, "lx05 vpm: start failed: %d\n", rc); return 7; }
    voip(1);
    fprintf(stderr, "lx05 vpm: voice processing started\n");
    while (!pipe_failed) sleep(1);
    fprintf(stderr, "lx05 vpm: PCM output failed\n");
    /* Its termination routine faulted on this firmware; OS process cleanup
     * releases the hardware when this worker exits or its parent dies. */
    _exit(8);
}
