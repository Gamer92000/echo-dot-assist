/* The list of the settings this Echo has (settings.c index_get), asked by threads without core_lock while the colour's
 * readback comes and goes, which has it made again each time: a setting that is there must be there at every look, and
 * a walk of the list (web.c's) must not run off its end.  The PC's hassmic but for its main(). */
#include "../../src/hassmic/settings.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static atomic_int stop, missed;
static atomic_long looks;

static void *ask(void *arg)
{
    (void)arg;
    while (!atomic_load(&stop)) {       /* the table's first, one of its middle, its last: every Echo has them */
        if (!settings_find("wake_engine") || !settings_find("request_text") || !settings_find("log_lights")) atomic_fetch_add(&missed, 1);
        atomic_fetch_add(&looks, 1);
    }
    return NULL;
}

int main(void)
{
    char path[] = "/tmp/hm_settings_index_XXXXXX", off[64];
    int fd = mkstemp(path); assert(fd >= 0);
    ssize_t w = write(fd, "1\n", 2); assert(w == 2); close(fd);
    snprintf(off, sizeof off, "%s.off", path);
    setenv("HASSMIC_FAKE_ADAPTIVE_COLOUR", path, 1);

    pthread_t t[4];
    for (int i = 0; i < 4; i++) { int e = pthread_create(&t[i], NULL, ask, NULL); assert(!e); }     /* the first look is theirs too */
    int gone = 0;
    for (int r = 0; r < 1000; r++) {
        int k = settings_count();                       /* the colour goes or comes in the middle of the walk */
        int e = r & 1 ? rename(off, path) : rename(path, off); assert(!e);
        usleep(300);
        for (int i = 0; i < k; i++) if (!settings_at(i)) gone++;
    }
    atomic_store(&stop, 1);
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    printf("%s settings every Echo has: missing at %d of %ld looks\n", atomic_load(&missed) ? "FAIL" : "ok  ", atomic_load(&missed), atomic_load(&looks));
    printf("%s a walk of the list: %d rows gone under it\n", gone ? "FAIL" : "ok  ", gone);

    int n = settings_count();                           /* the readback is there: so is the colour, and only then */
    int with = settings_find("screen_adaptive_colour") != NULL;
    unlink(path);
    int without = !settings_find("screen_adaptive_colour") && settings_count() == n - 1;
    printf("%s the colour is listed while its readback is there\n", with && without ? "ok  " : "FAIL");
    int none = !settings_find("no_such_setting") && !settings_at(-1) && !settings_at(n);
    printf("%s no setting by another name or past the end\n", none ? "ok  " : "FAIL");
    return atomic_load(&missed) || gone || !with || !without || !none;
}
