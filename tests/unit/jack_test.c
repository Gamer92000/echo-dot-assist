/* Unit tests for the audio jack (jack.c): the switch bits (SW_LINEIN_INSERT and SW_JACK_PHYSICAL_INSERT a plug, other
 * switches not; the Echo 4's ACCDET mask), and the thread against HASSMIC_FAKE_JACK's stand-in: off by default and
 * unknown while off, a plug in and out told, the device gone (unknown) and back, switched off and on (nothing of
 * before told again). */
#include "jack.h"
#include "board.h"
#include <assert.h>
#include <linux/input.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const struct board board = { 0 };           /* no device: HASSMIC_FAKE_JACK stands in */

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static void setbit(unsigned long *sw, int b) { sw[b / (8 * sizeof *sw)] |= 1UL << (b % (8 * sizeof *sw)); }

static atomic_int changed_count;
static void on_changed(void) { atomic_fetch_add(&changed_count, 1); }
static char path[] = "/tmp/hm_jack_test_XXXXXX";

static void put(const char *s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (!s) { unlink(path); return; }
    FILE *f = fopen(tmp, "w");
    assert(f);
    fputs(s, f);
    fclose(f);
    assert(rename(tmp, path) == 0);
}

/* Up to 2 s for jack_state() to be `want` */
static int until(int want)
{
    for (int i = 0; i < 200; i++) { if (jack_state() == want) return 1; usleep(10000); }
    return 0;
}

/* Up to 2 s for changed() to have come `want` times: the thread sets the state before it calls changed() */
static int told(int want)
{
    for (int i = 0; i < 200; i++) { if (atomic_load(&changed_count) == want) return 1; usleep(10000); }
    return 0;
}

int main(void)
{
    unsigned long sw[8] = { 0 };
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 0);
    setbit(sw, SW_LINEIN_INSERT);
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 1);
    memset(sw, 0, sizeof sw);
    setbit(sw, SW_JACK_PHYSICAL_INSERT);
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 1);
    CHECK(jack_state_from_bits(sw, SW_JACK_PHYSICAL_INSERT) == 0);     /* bits past nbits are not looked at */
    memset(sw, 0, sizeof sw);
    setbit(sw, SW_MICROPHONE_INSERT);                                   /* other switches are no plug here */
    setbit(sw, SW_HEADPHONE_INSERT);
    setbit(sw, SW_LINEOUT_INSERT);
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 0);
    memset(sw, 0, sizeof sw);
    sw[0] = 0x2080;                                                     /* the Echo 4's ACCDET: SW=2080 */
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 1);

    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    put("0");
    setenv("HASSMIC_FAKE_JACK", path, 1);
    CHECK(jack_present() == 1);
    CHECK(jack_enable(-1) == 0 && jack_state() == -1);                  /* off by default: unknown */
    jack_start(on_changed);
    usleep(300000);
    CHECK(atomic_load(&changed_count) == 0);                            /* nothing looked at while off */

    jack_enable(1);
    CHECK(until(0) && told(1));
    put("1");
    CHECK(until(1) && told(2));
    usleep(300000);
    CHECK(atomic_load(&changed_count) == 2);                            /* no change, nothing told */
    put(NULL);                                                          /* the device gone */
    CHECK(until(-1) && told(3));
    put("1");
    CHECK(until(1) && told(4));
    int n = 4;

    jack_enable(0);
    CHECK(jack_state() == -1);
    put("0");
    usleep(300000);
    CHECK(atomic_load(&changed_count) == n && jack_state() == -1);      /* nothing while off */
    jack_enable(1);
    CHECK(until(0) && told(n + 1));                                     /* looked at anew: 0, told */
    jack_enable(0); jack_enable(1);                                     /* off and on at once: looked at anew */
    CHECK(until(0));

    unlink(path);
    if (!fails) printf("jack: all passed\n");
    return fails != 0;
}
