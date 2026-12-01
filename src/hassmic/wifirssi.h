/* Wi-Fi signal strength: the station interface's receive level, from
 * /proc/net/wireless (wireless extensions), polled while the sensor is on.
 * Diagnostic only: the value moves with placement, band and neighbours. */
#ifndef WIFIRSSI_H
#define WIFIRSSI_H

int wifirssi_present(void);                /* /proc/net/wireless lists the interface; probed once */
void wifirssi_start(void (*changed)(void)); /* poll thread; changed(): wifirssi_dbm() changed, no locks */
int wifirssi_enable(int set);              /* -1: query */
int wifirssi_dbm(void);                    /* dBm, WIFIRSSI_UNKNOWN while off or unread */

#define WIFIRSSI_UNKNOWN (-1000)

/* Pure helper, tested on its own (tests/unit/wifirssi_test.c): a
 * /proc/net/wireless text and the interface name -> dBm, WIFIRSSI_UNKNOWN when
 * the interface has no row.  Levels over 100 are the unsigned-byte dBm form
 * (193 = -63). */
int wifirssi_parse(const char *text, const char *iface);

#endif
