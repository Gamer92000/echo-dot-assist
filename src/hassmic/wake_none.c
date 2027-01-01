/* PC test build. SIGUSR1 simulates a wake in main.c. A test can also drive the vendor callback. */
#include "audio.h"
#include "wake.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static wake_cb test_cb[WAKE_SLOTS];
static int emit_second;
static int none_open(int slot, const char *manifest, wake_cb cb)
{
    (void)manifest;
    test_cb[slot] = cb;
    return 0;
}

static void none_feed(int slot, const int16_t *samples, size_t count)
{
    (void)samples;
    const char *path = getenv("HASSMIC_FAKE_WAKE_CALLBACK");
    FILE *f;
    int keyword;
    if (slot == 0) {
        if (!path || !(f = fopen(path, "r"))) return;
        keyword = fgetc(f);
        fclose(f);
        unlink(path);
        emit_second = keyword == 'b' && test_cb[1];
    } else {
        if (!emit_second) return;
        emit_second = 0;
        keyword = 'e';
    }
    uint64_t end = wake_fed() + count;
    if (keyword == 'a' || keyword == 'b' || keyword == 'd' || keyword == 'e' || keyword == 's') {
        if (keyword == 'd') end = end > CAP_RATE / 2 ? end - CAP_RATE / 2 : 0;
        struct wake_afe afe = { 100 + 100 * slot, 115 + 100 * slot };
        const char *word = keyword == 's' ? "STOP" : keyword == 'e' ? "ECHO" : "ALEXA";
        test_cb[slot](slot, word, end > 800 ? end - 800 : 0, end, getenv("HASSMIC_FAKE_AFE") ? &afe : NULL);
        fprintf(stderr, "test: vendor callback %c\n", keyword);
    }
}
static void none_property(const char *name, int value) { (void)name; (void)value; }
static void none_close(int slot) { test_cb[slot] = NULL; emit_second = 0; }
const char *wake_attributes(void) { return getenv("HASSMIC_FAKE_WAKE_ATTRS"); }
const struct wake_engine wake_vendor = { none_open, none_feed, NULL, none_property, none_close, NULL };
