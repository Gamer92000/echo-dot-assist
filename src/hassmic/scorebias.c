/* scorebias.h says what and why */
#include "scorebias.h"
#include "statefile.h"
#include <math.h>
#include <pthread.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SB_DOWN     0.3     /* a quieter room taken quickly ... */
#define SB_DOWN_MAX 3.0     /* ... but at most this many dB a wake word: one reading of nothing is no room */
#define SB_UP       0.05    /* a louder one slowly: a talker or the TV before one wake word is not the room */
#define SB_SAVE_MS  60000   /* the file at most once a minute (state/arbitration's pace): it is flash */

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static double quiet_db[SB_SOURCES];                 /* under mu: the quiet room's energy, dB */
static int quiet_n[SB_SOURCES];                     /* under mu: the wake words it was learnt from */
static int dirty, writing;                          /* under mu: changed since written; a writer runs */
static long save_ms = SB_SAVE_MS;                   /* HASSMIC_SCOREBIAS_SAVE_MS for tests */
static char file[512];

static const char *const names[SB_SOURCES] = { "afe", "ring" };

static int text(char *b, size_t cap)                /* mu held */
{
    int n = 0;
    for (int i = 0; i < SB_SOURCES; i++)
        if (quiet_n[i]) n += snprintf(b + n, cap - (size_t)n, "%s %ld %d\n", names[i], lround(quiet_db[i] * 100), quiet_n[i]);
    return n;
}

/* Never on the caller's thread: the capture thread scores the mic stream, and an fsync there stalls the capture
 * (issue #77).  A thread of its own while there is something to write: the latest values at once, then again a minute
 * later for as long as they changed meanwhile (a write that failed counts as a change).  What changed in the last
 * minute before a power cut is lost: a few wake words' worth of learning */
static void *writer(void *arg)
{
    char b[128]; int n;
    (void)arg;
    pthread_mutex_lock(&mu);
    while (dirty) {
        n = text(b, sizeof b); dirty = 0;
        pthread_mutex_unlock(&mu);
        int bad = statefile_write(file, 0600, b, (size_t)n) != 0;
        if (bad) fprintf(stderr, "wake: %s not written\n", file);
        struct timespec w = { save_ms / 1000, (save_ms % 1000) * 1000000 };
        while (nanosleep(&w, &w) && errno == EINTR) {}
        pthread_mutex_lock(&mu);
        if (bad) dirty = 1;
    }
    writing = 0;
    pthread_mutex_unlock(&mu);
    return NULL;
}

static void save_soon(void)                         /* mu held */
{
    pthread_t t;
    dirty = 1;
    if (!file[0] || writing) return;
    writing = 1;
    if (pthread_create(&t, NULL, writer, NULL)) writing = 0;   /* the next change tries again */
    else pthread_detach(t);
}

static int number(const char *s, char **end, long lo, long hi, long *out)
{
    errno = 0;
    long v = strtol(s, end, 10);
    if (errno || *end == s || v < lo || v > hi) return 0;
    *out = v;
    return 1;
}

void scorebias_load(const char *path)
{
    char line[128], *e; long db, n;
    const char *env = getenv("HASSMIC_SCOREBIAS_SAVE_MS");
    FILE *f = NULL;
    pthread_mutex_lock(&mu);
    if (env) save_ms = atol(env) > 0 ? atol(env) : 0;
    snprintf(file, sizeof file, "%s", path);
    /* a regular file only, never waited for: a FIFO there would hold main() at start (plugin_store.c open_reg) */
    struct stat st; int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0 && (fstat(fd, &st) || !S_ISREG(st.st_mode))) { close(fd); fd = -1; }
    if (fd >= 0 && !(f = fdopen(fd, "r"))) close(fd);
    if (fd >= 0 && f) {                             /* "<source> <dB x 100> <n>": anything else is no line */
        while (fgets(line, sizeof line, f))
            for (int i = 0; i < SB_SOURCES; i++) {
                size_t k = strlen(names[i]);
                if (strncmp(line, names[i], k) || line[k] != ' ') continue;
                if (number(line + k, &e, -1999, 19999, &db) && number(e, &e, 1, 1000000, &n) && strspn(e, " \r\n") == strlen(e)) {
                    quiet_db[i] = db / 100.0; quiet_n[i] = (int)n;
                }
            }
        fclose(f);
    }
    pthread_mutex_unlock(&mu);
}

int scorebias_score(int src, double voice, double ambient, int playing, int *heard)
{
    double v = voice + 1, a = ambient + 1;          /* +1: energies of 0 (the front end's, digital silence) */
    int as_heard = isfinite(v) && isfinite(a) && v > 0 && a > 0 ? (int)lround(1000 * log10(v / a)) : 0, score = as_heard;
    if (heard) *heard = as_heard;
    if (src < 0 || src >= SB_SOURCES || !isfinite(v) || !isfinite(a) || voice < 0 || ambient < 0) return as_heard;
    pthread_mutex_lock(&mu);
    double adb = 10 * log10(a);
    if (!playing) {
        if (ambient > 0) {                          /* none at all: a reading of nothing, not a room */
            if (!quiet_n[src]) quiet_db[src] = adb;
            else if (adb < quiet_db[src]) { double d = SB_DOWN * (quiet_db[src] - adb); quiet_db[src] -= d > SB_DOWN_MAX ? SB_DOWN_MAX : d; }
            else quiet_db[src] += SB_UP * (adb - quiet_db[src]);
            if (quiet_n[src] < 1000000) quiet_n[src]++;
            save_soon();
        }
    } else if (quiet_n[src] >= SB_LEARN_N && as_heard >= SB_MIN_HEARD) {
        /* the music's share of the voice window as SB_MARGIN times what it was before the word: it is not the same
         * half second, and what it varies by would otherwise pass for voice (multiplied by how far it is over the
         * quiet room) */
        double q = pow(10, quiet_db[src] / 10), excess = a - q, left = v - SB_MARGIN * excess;
        if (excess > 0 && left > 0) {
            int s = (int)lround(1000 * log10(left / q));
            score = s < as_heard ? as_heard : s > as_heard + SB_CAP ? as_heard + SB_CAP : s;
        }
    }
    pthread_mutex_unlock(&mu);
    return score;
}
