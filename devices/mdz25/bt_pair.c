#include "bt_pair.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#define PAIR_PATH "/tmp/mdz25-bt/pair-deadline"
static atomic_llong deadline;
static pthread_mutex_t pair_lock = PTHREAD_MUTEX_INITIALIZER;
static void (*notify)(void);
static long long now_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
int mdz_bt_pairing(void) { return atomic_load(&deadline) > now_ms() && access(PAIR_PATH, F_OK) == 0; }
int mdz_bt_pair_set(int on)
{
    pthread_mutex_lock(&pair_lock);
    if (!on) { atomic_store(&deadline, 0); unlink(PAIR_PATH); pthread_mutex_unlock(&pair_lock); return 0; }
    long long until = now_ms() + 120000;
    int fd = open(PAIR_PATH, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) { pthread_mutex_unlock(&pair_lock); return -1; }
    char b[32]; int n = snprintf(b, sizeof b, "%lld", until);
    ssize_t sent = write(fd, b, (size_t)n); int closed = close(fd);
    if (sent != n || closed) { unlink(PAIR_PATH); pthread_mutex_unlock(&pair_lock); return -1; }
    atomic_store(&deadline, until);
    pthread_mutex_unlock(&pair_lock);
    return 0;
}
static void *timer(void *unused)
{
    (void)unused;
    for (;;) {
        sleep(1);
        pthread_mutex_lock(&pair_lock);
        long long old = atomic_load(&deadline);
        int expired = old && (old <= now_ms() || access(PAIR_PATH, F_OK) != 0);
        if (expired) {
            atomic_store(&deadline, 0);
            unlink(PAIR_PATH);
        }
        pthread_mutex_unlock(&pair_lock);
        if (expired && notify) notify();
    }
    return NULL;
}
void mdz_bt_pair_start(void (*changed)(void))
{
    static int started;
    if (started) return;
    started = 1; notify = changed;
    unlink(PAIR_PATH);
    pthread_t t; if (!pthread_create(&t, NULL, timer, NULL)) pthread_detach(t);
}
