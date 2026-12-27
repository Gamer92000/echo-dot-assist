/* Waits by the clock that never jumps.  An Echo without a battery clock starts with a wrong time, and Home Assistant or
 * NTP put it right, forwards or back, while everything runs.  A condition as PTHREAD_COND_INITIALIZER makes it waits
 * until a time of day (Android 7.1's and 9's libc and the PC's alike): put back by 20 minutes meanwhile, a wait of a
 * second lasts 20 minutes; put forward, it is over at once.  For every pthread_cond_timedwait of a length of time. */
#ifndef MONOCOND_H
#define MONOCOND_H
#include <pthread.h>
#include <time.h>

static inline void mono_cond(pthread_cond_t *c)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a); pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(c, &a); pthread_condattr_destroy(&a);
}

/* a file's own condition, ready before main as PTHREAD_COND_INITIALIZER's is */
#define MONO_COND(name) \
    static pthread_cond_t name; \
    __attribute__((constructor)) static void name##_mono(void) { mono_cond(&name); }

/* MS from now, for a condition of the above */
static inline struct timespec mono_in(long ms)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += ms / 1000; t.tv_nsec += ms % 1000 * 1000000L;
    if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
    return t;
}
#endif
