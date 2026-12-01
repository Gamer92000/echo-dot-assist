/* procnet.h.  The tables' rows: "sl local rem st tx:rx tr:when retrnsmt uid ...", addresses as the kernel's 32-bit words
 * in hex (each in the host's byte order: 127.0.0.1 is 0100007F on the Echos and the PC), the port in hex after a colon,
 * the state in hex (01 ESTABLISHED, 0A LISTEN). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "procnet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static FILE *table(const char *name)
{
    const char *e = getenv("HASSMIC_PROC_NET");
    char p[300]; snprintf(p, sizeof p, "%s/%s", e ? e : "/proc/net", name);
    return fopen(p, "r");
}

/* an address 127.0.0.1 reaches when bound to it: a wildcard or loopback, IPv4 or IPv6 (::1, and the v4-mapped forms of
 * 0.0.0.0 and 127.0.0.1 a dual-stack socket shows) */
static int serves_loopback(const char *a)
{
    static const char *const ok[] = { "00000000", "0100007F", "00000000000000000000000000000000",
                                      "00000000000000000000000001000000", "0000000000000000FFFF000000000000",
                                      "0000000000000000FFFF00000100007F" };
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) if (!strcasecmp(a, ok[i])) return 1;
    return 0;
}

int procnet_listener_is(unsigned port, long uid)
{
    static const char *const tabs[] = { "tcp", "tcp6" };
    int reached = 0, other = 0;
    for (int i = 0; i < 2; i++) {
        FILE *f = table(tabs[i]); char line[512];
        if (!f) continue;
        if (!fgets(line, sizeof line, f)) { fclose(f); continue; }          /* the header */
        while (fgets(line, sizeof line, f)) {
            char loc[64]; unsigned st; long u;
            if (sscanf(line, "%*s %63s %*s %x %*s %*s %*s %ld", loc, &st, &u) != 3 || st != 0x0A) continue;
            char *c = strrchr(loc, ':');
            if (!c || strtoul(c + 1, NULL, 16) != port) continue;
            *c = 0;
            if (u != uid) other = 1;
            else if (serves_loopback(loc)) reached = 1;
        }
        fclose(f);
    }
    return reached && !other;
}
