/* Unit tests for the ambient temperature (ambtemp.c): its worker against the stand-in atsd of HASSMIC_FAKE_AMBTEMP
 * (a temperature in a file, "down" or "gone"): the first reading at registration, changes by poll, small jitter not
 * passed on, atsd gone (unknown after two polls, registered again once it is back; also when the library kept its
 * registration through a restart of atsd, as on the Echo 4, or registered again by itself, as after a lost connection),
 * a registration answered without an id (not counted, ended), switched off (unknown, deregistered, nothing after; a
 * registration the library makes by itself after that ended too). */
#include "ambtemp.h"
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static atomic_int changed_count;
static void on_changed(void) { atomic_fetch_add(&changed_count, 1); }
static char path[] = "/tmp/hm_ambtemp_test_XXXXXX";

static void put(const char *s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    assert(f);
    fputs(s, f);
    fclose(f);
    assert(rename(tmp, path) == 0);                 /* never a half-written file for the worker */
}

static int near(float a, float b) { return fabsf(a - b) < 0.01f; }

/* up to 2 s for the worker (polls every 50 ms here) */
#define UNTIL(cond) do { for (int i_ = 0; i_ < 200 && !(cond); i_++) usleep(10000); assert(cond); } while (0)

int main(void)
{
    assert(ambtemp_valid(22.5) && ambtemp_valid(-49.9) && ambtemp_valid(99.9));
    assert(!ambtemp_valid(-50.0) && !ambtemp_valid(100.0) && !ambtemp_valid(NAN) && !ambtemp_valid(INFINITY));

    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    put("21.5\n");
    setenv("HASSMIC_FAKE_AMBTEMP", path, 1);
    setenv("HASSMIC_AMBTEMP_TIMES", "50:50", 1);

    assert(ambtemp_present() == 1);
    assert(isnan(ambtemp_celsius()));
    ambtemp_enable(1);                              /* before the start, as settings_load does */
    ambtemp_start(on_changed);
    UNTIL(near(ambtemp_celsius(), 21.5f));          /* registration's own reading */

    int n = atomic_load(&changed_count);
    put("23.2\n");                                  /* the count too: changed() comes just after the value is stored */
    UNTIL(near(ambtemp_celsius(), 23.2f) && atomic_load(&changed_count) > n);
    n = atomic_load(&changed_count);
    put("23.22\n");                                 /* under half a tenth: no new state */
    usleep(300000);
    assert(near(ambtemp_celsius(), 23.2f) && atomic_load(&changed_count) == n);

    put("down\n");                                  /* atsd gone: the client dropped, unknown after two polls */
    UNTIL(isnan(ambtemp_celsius()));
    int regs = ambtemp_fake_registrations();
    put("19.0\n");                                  /* back: registered again, by the worker or by the library itself */
    ambtemp_fake_library_registers();               /* whichever is first, the other takes it: one registration */
    UNTIL(near(ambtemp_celsius(), 19.0f));
    usleep(300000);
    assert(ambtemp_fake_registered() && ambtemp_fake_registrations() == regs + 1);

    regs = ambtemp_fake_registrations();
    put("gone\n");                                  /* atsd stopped: calls fail, the library keeps its registration */
    UNTIL(isnan(ambtemp_celsius()));
    assert(ambtemp_fake_registrations() == regs);
    ambtemp_fake_library_callback(18.0);            /* the library registered by itself with an atsd now gone again: */
    usleep(200000);                                 /* failures after it, so it does not stand for the next atsd */
    put("19.5\n");                                  /* a new atsd: the value again, and registered anew (callbacks) */
    UNTIL(near(ambtemp_celsius(), 19.5f) && ambtemp_fake_registrations() == regs + 1);

    put("150\n");                                   /* nothing atsd could mean: unknown after two polls */
    UNTIL(isnan(ambtemp_celsius()));
    put("20.0\n");
    UNTIL(near(ambtemp_celsius(), 20.0f));

    put("silent\n");                                /* dropped, then registered without an id: not counted */
    UNTIL(isnan(ambtemp_celsius()));
    regs = ambtemp_fake_registrations();
    UNTIL(ambtemp_fake_registrations() > regs);
    ambtemp_enable(0);                              /* off while the library holds it without an id: ended too */
    UNTIL(!ambtemp_fake_registered());
    ambtemp_enable(1);
    regs = ambtemp_fake_registrations();
    UNTIL(ambtemp_fake_registrations() > regs);
    put("20.5\n");                                  /* the registration without an id ended (-3 three times), anew */
    UNTIL(near(ambtemp_celsius(), 20.5f));

    n = atomic_load(&changed_count);
    ambtemp_enable(0);
    UNTIL(isnan(ambtemp_celsius()) && atomic_load(&changed_count) > n);
    UNTIL(!ambtemp_fake_registered());              /* deregistered */
    n = atomic_load(&changed_count);
    put("25.0\n");
    ambtemp_fake_library_registers();               /* the library's own registration after "off": ended, no value */
    UNTIL(!ambtemp_fake_registered());
    usleep(300000);
    assert(isnan(ambtemp_celsius()) && atomic_load(&changed_count) == n && !ambtemp_fake_registered());

    ambtemp_enable(1);                              /* on again: registers anew */
    UNTIL(near(ambtemp_celsius(), 25.0f));
    ambtemp_enable(0);
    ambtemp_enable(1);                              /* off and on before the worker looked */
    usleep(200000);
    assert(near(ambtemp_celsius(), 25.0f) || isnan(ambtemp_celsius()));
    UNTIL(near(ambtemp_celsius(), 25.0f));

    unlink(path);
    printf("ambtemp: all passed\n");
    return 0;
}
