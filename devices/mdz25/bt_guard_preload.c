#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

/* Only the matching patched, non-PIE executable has this reserved BSS word.
 * The patch loads it for the SSP confirmation: zero denies new pairing.
 * A missing guard or unavailable /tmp therefore leaves pairing closed. */
#define POLICY_ADDR ((volatile uint32_t *)0x4b76e0)
#define PATCH_ADDR ((const uint32_t *)0x4093c4)
#define POLICY_PATH "/tmp/mdz25-bt/pair-deadline"
static long long monotonic_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static void *guard(void *unused)
{
    (void)unused;
    for (;;) {
        long long until = 0, now = monotonic_ms();
        int fd = open(POLICY_PATH, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd >= 0) {
            char buf[32] = {0}; ssize_t n = read(fd, buf, sizeof buf - 1); close(fd);
            if (n > 0) sscanf(buf, "%lld", &until);
        }
        *POLICY_ADDR = until > now && until <= now + 120000;
        usleep(100000);
    }
    return NULL;
}
__attribute__((constructor)) static void start_guard(void)
{
    uint32_t expected = 0x18000002u | ((((0x4b76e0 - 0x4093c4) / 4) & 0x7ffff) << 5);
    if (*PATCH_ADDR != expected) return;
    *POLICY_ADDR = 0;
    pthread_t t;
    if (!pthread_create(&t, NULL, guard, NULL)) pthread_detach(t);
}
