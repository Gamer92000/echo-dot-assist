/* Use a fake lipc-hash-prop. Never send test levels to the device. */
#include "audio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <signal.h>

int main(void) {
    char out[160], buf[160];
    assert(!strcmp(MISTO_EQ_PATH, "eq-test.json"));
    assert(!strcmp(MISTO_EQ_TOOL, "./fake-eq"));
    signal(SIGCHLD, SIG_IGN);
    assert(access(MISTO_EQ_PATH, F_OK) != 0);
    assert(afe_eq_get(out, sizeof out) == 0 && !*out);
    for (int i = -6; i <= 6; i++) {
        snprintf(buf, sizeof buf, "{\"bands\":[{\"name\":\"BASS\",\"level\":%d},{\"name\":\"MIDRANGE\",\"level\":%d},{\"name\":\"TREBLE\",\"level\":%d}]}", i, -i, i);
        afe_eq_set(buf);
        assert(afe_eq_get(out, sizeof out) > 0 && !strcmp(buf, out));
    }
    afe_eq_set("{\"bands\":[{\"name\":\"BASS\",\"level\":7},{\"name\":\"MIDRANGE\",\"level\":0},{\"name\":\"TREBLE\",\"level\":0}]}");
    assert(afe_eq_get(out, sizeof out) > 0 && !strcmp(buf, out));
    setenv("EQ_NO_REPLY", "1", 1);
    afe_eq_set("{\"bands\":[{\"name\":\"BASS\",\"level\":0},{\"name\":\"MIDRANGE\",\"level\":0},{\"name\":\"TREBLE\",\"level\":0}]}");
    assert(afe_eq_get(out, sizeof out) > 0 && !strcmp(buf, out));
    unsetenv("EQ_NO_REPLY");
    FILE *f = fopen(MISTO_EQ_PATH, "w");
    assert(f && fputs("unknown", f) >= 0 && !fclose(f));
    afe_eq_set(buf);
    assert(afe_eq_get(out, sizeof out) < 0 && !*out);
    f = fopen(MISTO_EQ_PATH, "r");
    assert(f && fgets(out, sizeof out, f) && !strcmp(out, "unknown") && !fclose(f));
    puts("ok: EQ defaults, all levels, invalid input and unknown existing file");
}
