#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <time.h>
#include "clock.h"

static time_t current = 300000;
static int writes;
static int fail_write;
static int fail_boottime;
time_t __wrap___time64(time_t *out) { if (out) *out = current; return current; }
int __wrap___clock_gettime64(clockid_t id, struct timespec *ts)
{
    if (id == CLOCK_BOOTTIME && fail_boottime) { errno = EINVAL; return -1; }
    ts->tv_sec = 100; ts->tv_nsec = 500000000; return 0;
}
int __wrap___clock_settime64(clockid_t id, const struct timespec *ts)
{
    assert(id == CLOCK_REALTIME);
    if (fail_write) { errno = EPERM; return -1; }
    writes++; current = ts->tv_sec; return 0;
}

int main(void)
{
    assert(!clock_synced());
    clock_from_ha(100);
    assert(!writes && !clock_synced());
    fail_write = 1;
    clock_from_ha(1800000000u);
    assert(!writes && !clock_synced());
    fail_write = 0;
    assert(clock_from_ntp(1800000000u, 9900) == 0);
    assert(writes == 1 && current == 1800000001 && clock_synced() && !clock_ha());
    fail_boottime = 1;
    assert(clock_from_ntp(1800000050u, 10000) == 0);
    assert(writes == 2 && current == 1800000050 && !clock_ha());
    clock_from_ha(1800000100u);
    assert(writes == 3 && current == 1800000100 && clock_ha());
    assert(clock_from_ntp(1800000200u, 10000) == 1);
    assert(writes == 3 && current == 1800000100);
    clock_from_ha(1800000101u);
    assert(writes == 3);
    return 0;
}
