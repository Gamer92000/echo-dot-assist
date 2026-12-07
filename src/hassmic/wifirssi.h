/* Wi-Fi signal strength: the station interface's receive level, from /proc/net/wireless (wireless extensions; anyone
 * may read it), for Home Assistant's "Wi-Fi signal" sensor (setting wifi_signal, off by default) and the settings page's
 * Wi-Fi row (wifi.c).  Diagnostic only: the value moves with placement, band and neighbours. */
#ifndef WIFIRSSI_H
#define WIFIRSSI_H

#define WIFIRSSI_UNKNOWN (-1000)

int wifirssi_present(void);                 /* the kernel has /proc/net/wireless; looked at once */
void wifirssi_start(void (*changed)(void)); /* poll thread; changed(): wifirssi_dbm() changed, called without locks */
int wifirssi_enable(int set);               /* -1: query */
int wifirssi_dbm(void);                     /* what Home Assistant was last told: dBm, WIFIRSSI_UNKNOWN while off or none */
int wifirssi_read(void);                    /* the level now, read from the file: dBm or WIFIRSSI_UNKNOWN */

/* Pure helpers, tested on their own (tests/unit/wifirssi_test.c).
 * A /proc/net/wireless text and the interface name -> dBm, WIFIRSSI_UNKNOWN where the interface has no row or no
 * reading.  The MediaTek drivers print the level as an unsigned byte (199. = -57, the Dot 2, 2026-11-25; 193. = -63,
 * the Echo 4, 2026-11-26), others signed; a level of 0 or above is no reading (MediaTek's while not associated). */
int wifirssi_parse(const char *text, const char *iface);
/* Whether a new value goes to Home Assistant: a change to or from unknown or by step_db or more at once, any
 * other change once every_ms has passed since the last report (Home Assistant records every state it is sent) */
int wifirssi_due(int shown, int now, long long since_ms, int step_db, long long every_ms);
/* The mean of the last WIFIRSSI_MEAN_N readings (a minute's), rounded to whole dB.  A single WIFIRSSI_UNKNOWN reading
 * is passed over (the mean as it was); a second in a row empties it and is returned.  Start with { .n = 0 } */
#define WIFIRSSI_MEAN_N 6
struct wifirssi_mean { int v[WIFIRSSI_MEAN_N], n, at, miss; };
int wifirssi_mean(struct wifirssi_mean *m, int dbm);

#endif
