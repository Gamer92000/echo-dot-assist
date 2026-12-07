/* wifirssi.c: the /proc/net/wireless parser, the mean of a minute's readings and when it goes to Home Assistant. */
#include "wifirssi.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

/* from an Echo 4 on 5 GHz, 2026-11-26 (iw said -63 dBm meanwhile) */
static const char laser[] =
    "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
    " face | tus | link level noise |  nwid  crypt   frag   retry   misc | beacon | 22\n"
    " wlan0: 0000    0.  193.    0.       0      0      0      0      0        0\n"
    "  p2p0: 0000    0   193     0        0      0      0      0      0        0\n"
    "   ap0: 0000    0   193     0        0      0      0      0      0        0\n"
    "  csi0: 0000    0     0     0        0      0      0      0      0        0\n";

/* a driver that prints dBm signed */
static const char signed_dbm[] =
    "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
    " face | tus | link level noise |  nwid  crypt   frag   retry   misc | beacon | 22\n"
    " wlan0: 0000   70.  -63.  -256.     0      0      0      0      0        0\n";

int main(void)
{
    CHECK(wifirssi_parse(laser, "wlan0") == -63);            /* the unsigned byte: 193 - 256 */
    CHECK(wifirssi_parse(" wlan0: 0000 0. 199. 0.\n", "wlan0") == -57);   /* the Dot 2's, 2026-11-25 */
    CHECK(wifirssi_parse(signed_dbm, "wlan0") == -63);       /* signed as printed */
    CHECK(wifirssi_parse(laser, "p2p0") == -63);             /* other rows read too */
    CHECK(wifirssi_parse(laser, "wlan1") == WIFIRSSI_UNKNOWN);
    CHECK(wifirssi_parse(laser, "an0") == WIFIRSSI_UNKNOWN); /* a name that ends the same is another interface */
    CHECK(wifirssi_parse(" xwlan0: 0000 0. 150. 0.\n wlan0: 0000 0. 199. 0.\n", "wlan0") == -57);
    CHECK(wifirssi_parse(laser, "csi0") == WIFIRSSI_UNKNOWN); /* 0: no reading (MediaTek's while not associated), not 0 dBm */
    CHECK(wifirssi_parse(" wlan0: 0000 0. 63. 0.\n", "wlan0") == WIFIRSSI_UNKNOWN);   /* a relative level, no dBm */
    CHECK(wifirssi_parse(" wlan0: 0000 0. 128. 0.\n", "wlan0") == WIFIRSSI_UNKNOWN);  /* -128: none */
    CHECK(wifirssi_parse(" wlan0: 0000 0. 129. 0.\n", "wlan0") == -127);
    CHECK(wifirssi_parse(" wlan0: 0000 0. 255. 0.\n", "wlan0") == -1);
    CHECK(wifirssi_parse(" wlan0: 0000 0.\n", "wlan0") == WIFIRSSI_UNKNOWN);        /* cut short */
    CHECK(wifirssi_parse(" wlan0: 0000 0. 199. 0.", "wlan0") == -57);               /* no newline at the end */
    CHECK(wifirssi_parse("", "wlan0") == WIFIRSSI_UNKNOWN);
    CHECK(wifirssi_parse(NULL, "wlan0") == WIFIRSSI_UNKNOWN);
    CHECK(wifirssi_parse(laser, NULL) == WIFIRSSI_UNKNOWN);
    { char big[600]; snprintf(big, sizeof big, " wlan0: %0450d 0. 199. 0.\n wlan0: 0000 0. 190. 0.\n", 0);
      CHECK(wifirssi_parse(big, "wlan0") == -66); }        /* a line too long for the reader is passed over */

    const int U = WIFIRSSI_UNKNOWN;
    CHECK(!wifirssi_due(-60, -60, 999999, 3, 60000));       /* no change: nothing, however long */
    CHECK(wifirssi_due(U, -60, 0, 3, 60000));               /* the first reading at once */
    CHECK(wifirssi_due(-60, U, 0, 3, 60000));               /* gone at once */
    CHECK(wifirssi_due(-60, -63, 0, 3, 60000));             /* 3 dB at once */
    CHECK(wifirssi_due(-60, -57, 0, 3, 60000));
    CHECK(!wifirssi_due(-60, -62, 59999, 3, 60000));        /* less: waits for the minute */
    CHECK(wifirssi_due(-60, -62, 60000, 3, 60000));
    CHECK(!wifirssi_due(-60, -59, 10000, 3, 60000));

    struct wifirssi_mean m = { .n = 0 };
    CHECK(wifirssi_mean(&m, -60) == -60);                   /* the first reading alone */
    CHECK(wifirssi_mean(&m, -63) == -62);                   /* -61.5 rounded away from zero */
    for (int i = 0; i < 20; i++) wifirssi_mean(&m, i % 2 ? -63 : -60);
    { int lo = 0, hi = -1000;                               /* a level swinging 3 dB: the mean stays within 1 dB */
      for (int i = 0; i < 20; i++) { int v = wifirssi_mean(&m, i % 2 ? -63 : -60); if (v < lo) lo = v; if (v > hi) hi = v; }
      CHECK(lo >= -62 && hi <= -61); }
    { int v = 0; for (int i = 0; i < WIFIRSSI_MEAN_N; i++) v = wifirssi_mean(&m, -70);
      CHECK(v == -70); }                                    /* a minute at a new level: that level */
    CHECK(wifirssi_mean(&m, U) == -70 && m.n == WIFIRSSI_MEAN_N);   /* one reading without a level: passed over */
    CHECK(wifirssi_mean(&m, -70) == -70);
    CHECK(wifirssi_mean(&m, U) == -70);                     /* not twice in a row: again passed over */
    CHECK(wifirssi_mean(&m, U) == U);                       /* twice: unknown, and the mean starts anew */
    CHECK(m.n == 0 && wifirssi_mean(&m, U) == U);           /* and stays unknown */
    CHECK(wifirssi_mean(&m, -50) == -50);
    { struct wifirssi_mean e = { .n = 0 };                  /* none before: unknown at once */
      CHECK(wifirssi_mean(&e, U) == U); }
    { struct wifirssi_mean z = { .n = 0 }; int v = 0;       /* the most negative levels: no overflow, rounded */
      for (int i = 0; i < 10; i++) v = wifirssi_mean(&z, -127);
      CHECK(v == -127); }

    /* the file as read: a row past a line too long for the reader, a last line without its newline, none */
    const char *path = "build/wifirssi_test.wireless";
    setenv("HASSMIC_PROC_WIRELESS", path, 1);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s %0300d wlan0: 0000 0. 150. 0.\n wlan0: 0000 0. 199. 0.", laser, 0); fclose(f); }
    CHECK(wifirssi_read() == -63);                           /* the first wlan0 row */
    f = fopen(path, "w");
    /* 255 characters, as much as one fgets of the reader takes, then what would read as a row on its own */
    if (f) { fprintf(f, " x: %0251d wlan0: 0000 0. 150. 0.\n wlan0: 0000 0. 199. 0.", 0); fclose(f); }
    CHECK(wifirssi_read() == -57);                           /* a long line's tail is no row; the last one counts */
    CHECK(wifirssi_present() == 1);
    unlink(path);
    CHECK(wifirssi_read() == U);
    if (!fails) printf("wifirssi: all passed\n");
    return fails != 0;
}
