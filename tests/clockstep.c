/* A time of day the test can put back or forward (LD_PRELOAD=build/clockstep.so, CLOCKSTEP=<file>: eight bytes, the
 * seconds it is off; tests/fake_clock_step.py), as Home Assistant or NTP do on an Echo.  CLOCK_MONOTONIC stays.  A
 * condition that waits by the time of day follows it while it waits, as Linux has it. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define S 1000000000LL
#define SLICE (20 * 1000000LL)              /* the longest wait at a time: the clock may be put elsewhere meanwhile */
static _Atomic int64_t none, *off = &none;

__attribute__((constructor)) static void start(void)
{
    const char *e = getenv("CLOCKSTEP"); int fd = e ? open(e, O_RDONLY | O_CLOEXEC) : -1;
    if (fd < 0) return;
    void *m = mmap(NULL, sizeof *off, PROT_READ, MAP_SHARED, fd, 0);
    if (m != MAP_FAILED) off = m;
    close(fd);
}
static int64_t real(clockid_t c) { struct timespec t; syscall(SYS_clock_gettime, c, &t); return t.tv_sec * S + t.tv_nsec; }
static int64_t wall(void) { return real(CLOCK_REALTIME) + *off * S; }

int clock_gettime(clockid_t c, struct timespec *t)
{
    if (c != CLOCK_REALTIME && c != CLOCK_REALTIME_COARSE) return (int)syscall(SYS_clock_gettime, c, t);
    int64_t n = wall(); *t = (struct timespec){ n / S, n % S };
    return 0;
}
time_t time(time_t *t) { time_t s = (time_t)(wall() / S); if (t) *t = s; return s; }
int gettimeofday(struct timeval *restrict t, void *restrict z) { (void)z; int64_t n = wall(); t->tv_sec = n / S; t->tv_usec = n % S / 1000; return 0; }

/* Between two slices a signal finds nobody waiting: SIGNALS (by the condition's address) tells that there was one */
static _Atomic unsigned signals[256];
static _Atomic unsigned *signals_of(pthread_cond_t *c) { return &signals[(uintptr_t)c / 16 % 256]; }
#define SIGNAL(name) int name(pthread_cond_t *c) \
{ \
    static int (*next)(pthread_cond_t *); \
    if (!next) next = dlsym(RTLD_NEXT, #name); \
    ++*signals_of(c); \
    return next(c); \
}
SIGNAL(pthread_cond_signal)
SIGNAL(pthread_cond_broadcast)

int pthread_cond_timedwait(pthread_cond_t *restrict c, pthread_mutex_t *restrict m, const struct timespec *restrict t)
{
    static int (*next)(pthread_cond_t *, pthread_mutex_t *, clockid_t, const struct timespec *);
    unsigned before = *signals_of(c); int r;
    if (!next) next = dlsym(RTLD_NEXT, "pthread_cond_clockwait");
    if (c->__data.__wrefs & 2) return next(c, m, CLOCK_MONOTONIC, t);      /* (glibc's mark of pthread_condattr_setclock) */
    for (;;) {
        int64_t left = t->tv_sec * S + t->tv_nsec - wall(), end = real(CLOCK_MONOTONIC) + (left < SLICE ? left : SLICE);
        struct timespec e = { end / S, end % S };
        if ((r = next(c, m, CLOCK_MONOTONIC, &e)) != ETIMEDOUT) return r;
        if (*signals_of(c) != before) return 0;
        if (left <= 0) return ETIMEDOUT;
    }
}
