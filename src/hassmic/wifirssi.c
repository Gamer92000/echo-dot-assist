/*
 * Wi-Fi signal strength (wifirssi.h).  A thread reads /proc/net/wireless every 10 s while the sensor is on.  Home
 * Assistant's recorder writes every state it is sent, so what it gets is the mean of the last minute's readings (one
 * reading against the last told, a level swinging 3 dB either side of it would be told at every other reading), told
 * at once when it moved 3 dB or more, smaller moves once a minute at most (ESPHome's own wifi_signal sensor: every
 * 60 s).  No reading twice in a row is told at once, and the mean starts anew after it.
 */
#include "wifirssi.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define IFACE "wlan0"                   /* every model's (device.conf WLAN) */
#define STEP_DB 3

static int poll_ms = 10000, every_ms = 60000;   /* HASSMIC_WIFIRSSI_MS=<poll>:<every> for tests */
static atomic_int present = -1;
/* mu, a leaf (held for no call out): whether it is on, what Home Assistant was told, and how often it was switched on,
 * so the poll thread begins anew after an off and on however soon, and a mean of before is never told after it */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int enabled = 0, shown = WIFIRSSI_UNKNOWN;    /* off by default: an entity nobody asked for otherwise */
static unsigned ons;
static void (*on_change)(void);

static long long mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }

static int level_dbm(float level)
{
    int v = (int)level;
    if (v > 63) v -= 256;               /* the unsigned byte: 199. = -57 */
    return v < 0 && v > -128 ? v : WIFIRSSI_UNKNOWN;
}

int wifirssi_parse(const char *text, const char *iface)
{
    if (!text || !iface) return WIFIRSSI_UNKNOWN;
    for (const char *p = text; *p; ) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char line[200], ifn[24]; unsigned st; float link, level;
        if (n < sizeof line) {
            memcpy(line, p, n); line[n] = 0;
            /* " wlan0: 0000    0.  193.    0.  ...": status, link, level, noise */
            if (sscanf(line, " %23[^: ]: %x %f %f", ifn, &st, &link, &level) == 4 && !strcmp(ifn, iface)) return level_dbm(level);
        }
        p += n + (e != NULL);
    }
    return WIFIRSSI_UNKNOWN;
}

int wifirssi_due(int shown_db, int now, long long since_ms, int step_db, long long every)
{
    if (now == shown_db) return 0;
    if (now == WIFIRSSI_UNKNOWN || shown_db == WIFIRSSI_UNKNOWN) return 1;
    return abs(now - shown_db) >= step_db || since_ms >= every;
}

static int mean_of(const struct wifirssi_mean *m)
{
    int sum = 0;
    for (int i = 0; i < m->n; i++) sum += m->v[i];
    /* rounded half away from zero, in whole dB as the driver gives them */
    return sum < 0 ? -((-sum + m->n / 2) / m->n) : (sum + m->n / 2) / m->n;
}

int wifirssi_mean(struct wifirssi_mean *m, int dbm)
{
    if (dbm == WIFIRSSI_UNKNOWN) {
        /* one reading without a level (a reassociation, a scan) is passed over: told, it would be two states in Home
         * Assistant's history and the mean begun anew; two in a row are the Wi-Fi gone */
        if (m->n && ++m->miss < 2) return mean_of(m);
        m->n = m->at = m->miss = 0;
        return WIFIRSSI_UNKNOWN;
    }
    m->miss = 0;
    m->v[m->at] = dbm; m->at = (m->at + 1) % WIFIRSSI_MEAN_N;
    if (m->n < WIFIRSSI_MEAN_N) m->n++;
    return mean_of(m);
}

static const char *file(void) { const char *p = getenv("HASSMIC_PROC_WIRELESS"); return p ? p : "/proc/net/wireless"; }  /* tests */

int wifirssi_read(void)
{
    FILE *f = fopen(file(), "r");
    if (!f) return WIFIRSSI_UNKNOWN;
    char line[256]; int v = WIFIRSSI_UNKNOWN, whole = 1;    /* a row is ~90 characters */
    while (fgets(line, sizeof line, f)) {
        int ends = strchr(line, '\n') != NULL;
        /* a piece of a line too long for the buffer is no row: the rest of it is passed over too */
        if (whole && (ends || feof(f)) && (v = wifirssi_parse(line, IFACE)) != WIFIRSSI_UNKNOWN) break;
        whole = ends;
    }
    fclose(f);
    return v;
}

/* The file, not the interface's row: the row comes and goes with the Wi-Fi driver (on the Android models the framework
 * loads it, possibly after hassmic started), the file is the kernel's for good */
int wifirssi_present(void)
{
    int p = atomic_load(&present);
    if (p >= 0) return p;
    FILE *f = fopen(file(), "r");
    p = f != NULL;
    if (f) fclose(f);
    int was = -1;
    if (atomic_compare_exchange_strong(&present, &was, p))
        fprintf(stderr, "wifi signal: %s\n", p ? "from /proc/net/wireless" : "no /proc/net/wireless: no sensor");
    return atomic_load(&present);
}

int wifirssi_enable(int set)
{
    pthread_mutex_lock(&mu);
    if (set >= 0 && (set != 0) != enabled) {
        /* nothing of before is told again: Home Assistant asks for every state as it comes back, which may be before
         * the poll thread looked */
        shown = WIFIRSSI_UNKNOWN;
        if (set) ons++;
        enabled = set != 0;
    }
    int on = enabled;
    pthread_mutex_unlock(&mu);
    return on;
}

int wifirssi_dbm(void)
{
    pthread_mutex_lock(&mu);
    int v = enabled ? shown : WIFIRSSI_UNKNOWN;
    pthread_mutex_unlock(&mu);
    return v;
}

static void *poll_thread(void *arg)
{
    (void)arg;
    long long told = 0;
    struct wifirssi_mean m = { .n = 0 };
    pthread_mutex_lock(&mu);
    unsigned seen = ons;
    pthread_mutex_unlock(&mu);
    for (;;) {
        pthread_mutex_lock(&mu);
        int on = enabled, fresh = ons != seen;
        seen = ons;
        pthread_mutex_unlock(&mu);
        /* off, its entity is not listed; on again (also between two looks), the mean begins anew */
        if (!on || fresh) m.n = m.at = m.miss = 0;
        if (!on) { usleep(1000 * 1000); continue; }
        int v = wifirssi_mean(&m, wifirssi_read());
        long long now = mono_ms();
        int tell = 0;
        pthread_mutex_lock(&mu);
        /* not if it was switched while the file was read: then this mean is of before (shown was cleared) */
        if (enabled && ons == seen && wifirssi_due(shown, v, now - told, STEP_DB, every_ms)) { shown = v; told = now; tell = 1; }
        pthread_mutex_unlock(&mu);
        /* the callback sends what wifirssi_dbm() says then, never v: a switch after the unlock is not undone */
        if (tell && on_change) on_change();
        usleep((useconds_t)poll_ms * 1000);
    }
    return NULL;
}

void wifirssi_start(void (*changed)(void))
{
    if (!wifirssi_present()) return;
    const char *t = getenv("HASSMIC_WIFIRSSI_MS");
    int a, b;
    if (t && sscanf(t, "%d:%d", &a, &b) == 2 && a > 0 && b > 0) { poll_ms = a; every_ms = b; }
    on_change = changed;
    pthread_t th;
    if (pthread_create(&th, NULL, poll_thread, NULL) == 0) pthread_detach(th);
}
