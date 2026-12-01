/* wifirssi.c's /proc/net/wireless parser. */
#include "wifirssi.h"
#include <stdio.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

/* from a laser on 5 GHz, 2026-11-26 (iw said -63 dBm meanwhile) */
static const char proc_sample[] =
    "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
    " face | tus | link level noise |  nwid  crypt   frag   retry   misc | beacon | 22\n"
    " wlan0: 0000    0.  193.    0.       0      0      0      0      0        0\n"
    "  p2p0: 0000    0   193     0        0      0      0      0      0        0\n"
    "   ap0: 0000    0   193     0        0      0      0      0      0        0\n"
    "  csi0: 0000    0     0     0        0      0      0      0      0        0\n";

/* a driver that reports dBm directly */
static const char proc_dbm[] =
    "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
    " face | tus | link level noise |  nwid  crypt   frag   retry   misc | beacon | 22\n"
    " wlan0: 0000   70.  -63.  -256.     0      0      0      0      0        0\n";

int main(void)
{
    CHECK(wifirssi_parse(proc_sample, "wlan0") == -63);       /* unsigned-byte form: 193 - 256 */
    CHECK(wifirssi_parse(proc_dbm, "wlan0") == -63);          /* negative dBm as printed */
    CHECK(wifirssi_parse(proc_sample, "p2p0") == 193 - 256);  /* other rows parse too */
    CHECK(wifirssi_parse(proc_sample, "wlan1") == WIFIRSSI_UNKNOWN);
    CHECK(wifirssi_parse(proc_sample, "an0") == WIFIRSSI_UNKNOWN);  /* no substring luck */
    CHECK(wifirssi_parse("", "wlan0") == WIFIRSSI_UNKNOWN);
    CHECK(wifirssi_parse(NULL, "wlan0") == WIFIRSSI_UNKNOWN);
    CHECK(wifirssi_parse(proc_sample, NULL) == WIFIRSSI_UNKNOWN);
    /* zero level is a real reading of no signal, not unknown */
    CHECK(wifirssi_parse(" csi0: 0000    0     0     0        0\n", "csi0") == 0);
    if (!fails) printf("wifirssi: all passed\n");
    return fails != 0;
}
