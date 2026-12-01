/*
 * Wi-Fi signal strength (wifirssi.h).  A thread reads /proc/net/wireless every
 * 10 s while enabled and reports a change of a dB or more.
 */
#include "wifirssi.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define IFACE "wlan0"
#define POLL_SECS 10

static atomic_int present = -1, enabled = 1, dbm = WIFIRSSI_UNKNOWN;
static void (*on_change)(void);

int wifirssi_parse(const char *text, const char *iface)
{
    if (!text || !iface) return WIFIRSSI_UNKNOWN;
    size_t il = strlen(iface);
    for (const char *p = text; (p = strstr(p, iface)); p += il) {
        if (p != text && p[-1] != ' ' && p[-1] != '\n') continue;   /* a longer name that ends the same */
        if (p[il] != ':') continue;
        /* " wlan0: 0000    0.  193.    0.  ...": status, link, level, noise */
        double link, level;
        if (sscanf(p + il + 1, " %*x %lf %lf", &link, &level) != 2) return WIFIRSSI_UNKNOWN;
        (void)link;
        int raw = (int)level;
        return raw > 100 ? raw - 256 : raw;
    }
    return WIFIRSSI_UNKNOWN;
}

static const char *fake_file(void) { return getenv("HASSMIC_FAKE_WIFIRSSI"); }   /* a /proc/net/wireless text */

static int read_dbm(void)
{
    const char *path = fake_file();
    FILE *f = fopen(path ? path : "/proc/net/wireless", "r");
    if (!f) return WIFIRSSI_UNKNOWN;
    char buf[2048]; size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[n] = 0;
    return wifirssi_parse(buf, IFACE);
}

int wifirssi_present(void)
{
    if (present >= 0) return present;
    present = read_dbm() != WIFIRSSI_UNKNOWN;
    fprintf(stderr, "wifi signal: %s\n", present ? "available, on unless switched off" : "/proc/net/wireless has no wlan0 row");
    return present;
}

int wifirssi_enable(int set)
{
    if (set >= 0) atomic_store(&enabled, set != 0);
    return atomic_load(&enabled);
}

int wifirssi_dbm(void)
{
    return atomic_load(&enabled) ? atomic_load(&dbm) : WIFIRSSI_UNKNOWN;
}

static void *poll_thread(void *arg)
{
    (void)arg;
    for (;;) {
        while (!atomic_load(&enabled)) { atomic_store(&dbm, WIFIRSSI_UNKNOWN); sleep(1); }
        int v = read_dbm();
        if (v != WIFIRSSI_UNKNOWN && atomic_exchange(&dbm, v) != v && on_change) on_change();
        sleep(POLL_SECS);
    }
    return NULL;
}

void wifirssi_start(void (*changed)(void))
{
    if (!wifirssi_present()) return;
    on_change = changed;
    pthread_t t;
    if (pthread_create(&t, NULL, poll_thread, NULL) == 0) pthread_detach(t);
}
