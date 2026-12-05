/* MDZ-25-DA SoundAI C wrapper ABI observed in the factory mipns-sai.
 * The factory VoIP callback opens its FIFO on every block without closing it.
 * Own the callback instead: keep one output descriptor and avoid the cloud SDK.
 * Firmware libraries and the device's licence string are never bundled here. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static int out = -1;
static _Atomic unsigned long long bytes, dropped, blocks;
static void on_signal(int n) { (void)n; stop = 1; }
static void pcm(void *ctx, const void *data, size_t size)
{
    (void)ctx;
    if (!data || !size || (size & 1)) return;
    /* Factory blocks observed at 2048 bytes. Preserve sample alignment if a
     * different firmware supplies an unexpected block size. */
    if (size > 4096) { dropped += size; return; }
    ssize_t n = write(out, data, size);
    blocks++;
    if (n > 0) bytes += (size_t)n;
    if (n < 0 || (size_t)n != size) dropped += size - (n > 0 ? (size_t)n : 0);
}
static void discard(void *c, const void *d, size_t n) { (void)c; (void)d; (void)n; }
static void wake(void *c, int result, float angle) { (void)c; (void)result; (void)angle; }
static void ivw(const void *d, size_t n) { (void)d; (void)n; }
static void oneshot(int n) { (void)n; }
static void energy(float n) { (void)n; }

static char *device_licence(void)
{
    FILE *f = fopen("/usr/bin/mipns-sai", "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n <= 0 || n > 1024*1024) { fclose(f); return NULL; }
    rewind(f);
    char *buf = calloc(1, (size_t)n + 1), *result = NULL;
    if (buf && fread(buf, 1, (size_t)n, f) == (size_t)n) {
        const char prefix[] = "sai_mi2017_";
        for (long i = 0; i + 64 < n; i++) {
            if (!memcmp(buf+i, prefix, sizeof prefix-1)) {
                size_t len = strnlen(buf+i, 64);
                if (len < 64) result = strndup(buf+i, len);
                break;
            }
        }
    }
    free(buf); fclose(f); return result;
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "/tmp/mdz25-mic.pcm";
    int duration = argc > 2 ? atoi(argv[2]) : 0;
    int regular = argc > 3 && !strcmp(argv[3], "file");
    if (!regular && mkfifo(path, 0600) && errno != EEXIST) { perror("mkfifo"); return 1; }
    struct stat st;
    if (!regular && (lstat(path, &st) || !S_ISFIFO(st.st_mode))) {
        fprintf(stderr,"Output path must be a FIFO\n"); return 1;
    }
    out = open(path, (regular ? O_WRONLY|O_CREAT : O_RDWR|O_NONBLOCK) | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (out < 0) { perror("open output"); return 1; }
    if (fstat(out, &st) || (regular ? !S_ISREG(st.st_mode) : !S_ISFIFO(st.st_mode))) {
        fprintf(stderr,"Unexpected output type\n"); close(out); return 1;
    }
    if (regular && ftruncate(out, 0)) { perror("truncate output"); return 1; }
    char *licence = device_licence();
    if (!licence) { fprintf(stderr, "No supported device licence in factory executable\n"); return 1; }
    void *lib = dlopen("/usr/lib/libsai_miAPIs.so", RTLD_NOW|RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "SoundAI: %s\n", dlerror()); return 1; }
    typedef int (*init_fn)(const char *, const char *, double,
        void (*)(void *,const void *,size_t), void (*)(void *,int,float),
        void (*)(const void *,size_t), void (*)(void *,const void *,size_t),
        void (*)(int), void (*)(float), void *, void *, void *);
    init_fn init = (init_fn)dlsym(lib, "init_system");
    int (*start)(void) = (int (*)(void))dlsym(lib, "start_service");
    void (*voip)(int) = (void (*)(int))dlsym(lib, "set_voip_flag");
    void (*finish)(void) = (void (*)(void))dlsym(lib, "terminate_system");
    if (!init || !start || !voip || !finish) { fprintf(stderr,"Unsupported SoundAI API\n"); return 1; }
    signal(SIGTERM, on_signal); signal(SIGINT, on_signal); signal(SIGPIPE, SIG_IGN);
    int rc = init(licence, "/usr/share/sai/", 4.0, discard, wake, ivw, pcm, oneshot, energy, NULL, NULL, NULL);
    free(licence);
    if (rc) { fprintf(stderr, "SoundAI init failed: %d\n", rc); return 1; }
    voip(1);
    rc = start();
    if (rc) { fprintf(stderr,"SoundAI start failed: %d\n",rc); finish(); return 1; }
    fprintf(stderr,"SoundAI bridge started; output=%s\n",path);
    struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
    time_t until = duration > 0 ? now.tv_sec + duration : 0;
    while (!stop && (!until || now.tv_sec < until)) {
        sleep(1); clock_gettime(CLOCK_MONOTONIC, &now);
    }
    finish();
    fprintf(stderr,"SoundAI bridge: blocks=%llu bytes=%llu dropped=%llu\n",blocks,bytes,dropped);
    close(out);
    return bytes ? 0 : 2;
}
