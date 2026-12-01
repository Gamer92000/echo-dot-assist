/* procnet.h.  The tables' rows: "sl local rem st tx:rx tr:when retrnsmt uid ...", addresses as the kernel's 32-bit words
 * in hex (each in the host's byte order: 127.0.0.1 is 0100007F on the Echos and the PC), the port in hex after a colon,
 * the state in hex (01 ESTABLISHED, 0A LISTEN). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "procnet.h"
#include <netinet/in.h>
#include <stdint.h>
#include <sys/socket.h>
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

/* an end of a connection as the tables print it: the IPv4 form (a v4 or v4-mapped address) and the IPv6 one (a v6
 * address, or the v4-mapped form of a v4 one: a client's dual-stack socket shows it so), each word as the kernel prints
 * it, %08X of the 32-bit word as it lies in memory (the same host, the same order); "" where there is none */
struct ep { char v4[9], v6[33]; unsigned port; };
static int ep_of(const struct sockaddr_storage *a, struct ep *e)
{
    uint32_t w[4];
    e->v4[0] = e->v6[0] = 0;
    if (a->ss_family == AF_INET) {
        const struct sockaddr_in *s = (const struct sockaddr_in *)a;
        uint8_t m[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
        memcpy(m + 12, &s->sin_addr, 4); memcpy(w, m, 16);
        snprintf(e->v4, sizeof e->v4, "%08X", (unsigned)s->sin_addr.s_addr);
        snprintf(e->v6, sizeof e->v6, "%08X%08X%08X%08X", (unsigned)w[0], (unsigned)w[1], (unsigned)w[2], (unsigned)w[3]);
        e->port = ntohs(s->sin_port);
        return 0;
    }
    if (a->ss_family == AF_INET6) {
        const struct sockaddr_in6 *s = (const struct sockaddr_in6 *)a;
        memcpy(w, &s->sin6_addr, 16);
        snprintf(e->v6, sizeof e->v6, "%08X%08X%08X%08X", (unsigned)w[0], (unsigned)w[1], (unsigned)w[2], (unsigned)w[3]);
        if (IN6_IS_ADDR_V4MAPPED(&s->sin6_addr)) snprintf(e->v4, sizeof e->v4, "%08X", (unsigned)w[3]);
        e->port = ntohs(s->sin6_port);
        return 0;
    }
    return -1;
}

/* "ADDR:PORT" of a row against an end, in the table's family (v6: tcp6) */
static int same(const char *col, const struct ep *e, int v6)
{
    const char *c = strrchr(col, ':'), *want = v6 ? e->v6 : e->v4;
    if (!c || !want[0] || strtoul(c + 1, NULL, 16) != e->port) return 0;
    return (size_t)(c - col) == strlen(want) && !strncasecmp(col, want, strlen(want));
}

long procnet_peer_uid(int fd)
{
    struct sockaddr_storage a, b; socklen_t na = sizeof a, nb = sizeof b; struct ep peer, own;
    if (getpeername(fd, (struct sockaddr *)&a, &na) || getsockname(fd, (struct sockaddr *)&b, &nb)) return -1;
    if (ep_of(&a, &peer) || ep_of(&b, &own)) return -1;
    static const char *const tabs[] = { "tcp", "tcp6" };
    for (int i = 0; i < 2; i++) {
        FILE *f = table(tabs[i]); char line[512];
        if (!f) continue;
        if (!fgets(line, sizeof line, f)) { fclose(f); continue; }          /* the header */
        while (fgets(line, sizeof line, f)) {
            char loc[64], rem[64]; unsigned st; long uid;
            /* sl local rem st tx:rx tr:when retrnsmt uid */
            if (sscanf(line, "%*s %63s %63s %x %*s %*s %*s %ld", loc, rem, &st, &uid) != 4 || st != 0x01) continue;
            if (same(loc, &peer, i) && same(rem, &own, i)) { fclose(f); return uid; }
        }
        fclose(f);
    }
    return -1;
}
