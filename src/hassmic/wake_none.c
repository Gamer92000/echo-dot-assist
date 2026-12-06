/* PC test build. SIGUSR1 simulates a wake in main.c. A test can also drive the vendor callback. */
#include "audio.h"
#include "wake.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static wake_cb test_cb;
static int none_open(int slot, const char *manifest, wake_cb cb)
{
    (void)slot; (void)manifest;
    test_cb = cb;
    return 0;
}

static void none_feed(int slot, const int16_t *samples, size_t count)
{
    (void)samples;
    const char *path = getenv("HASSMIC_FAKE_WAKE_CALLBACK");
    FILE *f;
    if (slot || !path || !(f = fopen(path, "r"))) return;
    int keyword = fgetc(f);
    fclose(f);
    unlink(path);
    uint64_t end = wake_fed() + count;
    if (keyword == 'a' || keyword == 's' || keyword == 'd') {
        if (keyword == 'd') end = end > CAP_RATE / 2 ? end - CAP_RATE / 2 : 0;
        test_cb(slot, keyword == 's' ? "STOP" : "ALEXA", end > 800 ? end - 800 : 0, end);
        fprintf(stderr, "test: vendor callback %c\n", keyword);
    }
}
static void none_property(const char *name, int value) { (void)name; (void)value; }
static void none_close(int slot) { (void)slot; }
/* HASSMIC_FAKE_AFE (audio_file.c): a place on the front end's clock, so that SIGUSR1's wake word asks it */
static int  none_afe_times(int slot, long *start, long *end) { (void)slot; *start = *end = 0; return getenv("HASSMIC_FAKE_AFE") != NULL; }
const char *wake_attributes(void) { return getenv("HASSMIC_FAKE_WAKE_ATTRS"); }
const struct wake_engine wake_vendor = { none_open, none_feed, NULL, none_property, none_close, none_afe_times };
