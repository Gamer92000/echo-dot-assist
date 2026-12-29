#ifndef _GNU_SOURCE
#define _GNU_SOURCE                     /* getresgid on glibc */
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/fsuid.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "logread.h"
#include "net.h"

/* An IPv4 address on an interface with a link (IFF_RUNNING: carrier), other than loopback.  The address alone says
 * nothing: dhcpcd runs with -K and keeps it on wlan0 when the network is gone (Dot 2 after a reset, 2026-10-07: no
 * network in wpa_supplicant, INACTIVE, carrier 0, flags 0x1003, the old address still there).  HASSMIC_FAKE_ONLINE
 * (tests): a file, online while it exists */
int net_online(void)
{
    const char *f = getenv("HASSMIC_FAKE_ONLINE");
    if (f) return access(f, F_OK) == 0;
    struct ifaddrs *ifs, *i; int on = 0;
    if (getifaddrs(&ifs)) return 1;                     /* cannot tell: assume it is fine (improv.c: never advertise for nothing) */
    for (i = ifs; i && !on; i = i->ifa_next)
        on = i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && (i->ifa_flags & IFF_RUNNING) && !(i->ifa_flags & IFF_LOOPBACK);
    freeifaddrs(ifs);
    return on;
}

/* ---------------------------------------------------------------- mDNS */

static int put_name(uint8_t *p, size_t cap, const char *name)
{
    size_t o = 0;
    while (*name) {
        const char *dot = strchr(name, '.'); size_t l = dot ? (size_t)(dot - name) : strlen(name);
        if (!l || l > 63 || o + l + 2 > cap) return -1;
        p[o++] = l; memcpy(p + o, name, l); o += l;
        name += l + (dot ? 1 : 0);
    }
    p[o++] = 0;
    return o;
}

/* Name at *off (compression pointers followed) as dotted text; *off moves past it.  -1 on a malformed packet. */
static int get_name(const uint8_t *m, size_t len, size_t *off, char *out, size_t outsz)
{
    size_t o = *off, n = 0; int jumps = 0, moved = 0;
    for (;;) {
        if (o >= len) return -1;
        uint8_t l = m[o];
        if ((l & 0xc0) == 0xc0) {
            if (o + 1 >= len || ++jumps > 16) return -1;
            if (!moved) { *off = o + 2; moved = 1; }
            o = (l & 0x3f) << 8 | m[o + 1];
            continue;
        }
        if (l & 0xc0) return -1;
        if (!l) { if (!moved) *off = o + 1; break; }
        if (o + 1 + l > len || n + l + 2 > outsz) return -1;
        if (n) out[n++] = '.';
        memcpy(out + n, m + o + 1, l); n += l; o += 1 + l;
    }
    out[n] = 0;
    return 0;
}

static unsigned parse_answer(const uint8_t *m, size_t len, const char *name)
{
    char rn[256]; size_t off = 12;
    if (len < 12 || !(m[2] & 0x80)) return 0;                                  /* responses only */
    unsigned qd = m[4] << 8 | m[5], rr = (m[6] << 8 | m[7]) + (m[8] << 8 | m[9]) + (m[10] << 8 | m[11]);
    for (unsigned i = 0; i < qd; i++) { if (get_name(m, len, &off, rn, sizeof rn)) return 0; off += 4; }
    for (unsigned i = 0; i < rr; i++) {
        if (get_name(m, len, &off, rn, sizeof rn) || off + 10 > len) return 0;
        unsigned type = m[off] << 8 | m[off + 1], cls = (m[off + 2] << 8 | m[off + 3]) & 0x7fff, rdlen = m[off + 8] << 8 | m[off + 9];
        off += 10;
        if (off + rdlen > len) return 0;
        if (type == 1 && cls == 1 && rdlen == 4 && !strcasecmp(rn, name)) { unsigned a; memcpy(&a, m + off, 4); return a; }
        off += rdlen;
    }
    return 0;
}

/* Sent from a port other than 5353, so responders answer by unicast to it (RFC 6762 5.1, 6.7) and the avahi-daemon that
 * owns 5353 on the Echo is not in the way.  Not an ephemeral port: those start at 32768, and the stock firewall admits
 * inbound UDP on 16384-32767 only.  The query goes out on every IPv4 interface: multicast has no route to follow. */
unsigned mdns_resolve4(const char *host)
{
    char name[256]; uint8_t q[300], r[1500]; unsigned addr = 0;
    snprintf(name, sizeof name, "%s", host);
    size_t nl = strlen(name); if (nl && name[nl - 1] == '.') name[nl - 1] = 0;
    memset(q, 0, 12); q[1] = 0x42;                                              /* id; flags 0: standard query */
    q[5] = 1;                                                                   /* one question */
    int l = put_name(q + 12, sizeof q - 16, name);
    if (l < 0) return 0;
    size_t qlen = 12 + l;
    q[qlen++] = 0; q[qlen++] = 1;                                               /* type A */
    q[qlen++] = 0x80; q[qlen++] = 1;                                            /* class IN, unicast response wanted */
    int s = socket(AF_INET, SOCK_DGRAM, 0), bound = 0;
    if (s < 0) return 0;
    struct sockaddr_in me = { .sin_family = AF_INET };
    for (int i = 0; i < 20 && !bound; i++) {
        me.sin_port = htons(16384 + ((unsigned)getpid() * 7919u + i * 104729u) % 16384);
        bound = !bind(s, (struct sockaddr *)&me, sizeof me);
    }
    if (!bound) { close(s); return 0; }
    unsigned char ttl = 255; setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(5353) };
    inet_pton(AF_INET, "224.0.0.251", &to.sin_addr);
    static const int wait_ms[] = { 250, 500, 1000 };
    for (int round = 0; round < 3 && !addr; round++) {
        struct ifaddrs *ifs = NULL; int sent = 0;
        if (!getifaddrs(&ifs)) {
            for (struct ifaddrs *i = ifs; i; i = i->ifa_next) {
                if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) ||
                    !(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_MULTICAST)) continue;
                struct in_addr via = ((struct sockaddr_in *)i->ifa_addr)->sin_addr;
                setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, &via, sizeof via);
                if (sendto(s, q, qlen, 0, (struct sockaddr *)&to, sizeof to) == (ssize_t)qlen) sent++;
            }
            freeifaddrs(ifs);
        }
        if (!sent) sendto(s, q, qlen, 0, (struct sockaddr *)&to, sizeof to);
        struct pollfd pfd = { .fd = s, .events = POLLIN };
        while (!addr && poll(&pfd, 1, wait_ms[round]) > 0) {
            ssize_t n = recv(s, r, sizeof r, 0);
            if (n > 0) addr = parse_answer(r, n, name);
        }
    }
    close(s);
    return addr;
}

/* ---------------------------------------------------------------- TCP */

/* A socket owned by the real group, if runas -r gave us one: the egress lock lets that group reach any address, while
 * the effective group stays what the mixer wants.  The filesystem group is per thread and switched back at once. */
static int local4(uint32_t h)            /* host byte order */
{
    return (h >> 24) == 127 || (h >> 24) == 10 || (h >> 20) == (172 << 4 | 1) || (h >> 16) == (192 << 8 | 168)
        || (h >> 16) == (169 << 8 | 254);
}

const char *net_addr_kind(const struct sockaddr *a)
{
    if (a->sa_family == AF_INET)
        return local4(ntohl(((const struct sockaddr_in *)a)->sin_addr.s_addr)) ? "IPv4, local" : "IPv4, public";
    if (a->sa_family == AF_INET6) {
        const unsigned char *b = ((const struct sockaddr_in6 *)a)->sin6_addr.s6_addr;
        static const unsigned char mapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff }, loop[16] = { [15] = 1 };
        if (!memcmp(b, mapped, 12)) return local4((uint32_t)b[12] << 24 | b[13] << 16 | b[14] << 8 | b[15]) ? "IPv6, local" : "IPv6, public";
        int local = !memcmp(b, loop, 16) || (b[0] & 0xfe) == 0xfc || (b[0] == 0xfe && (b[1] & 0xc0) == 0x80);
        return local ? "IPv6, local" : "IPv6, public";
    }
    return "another kind";
}

void net_why_add(char *buf, size_t cap, const struct sockaddr *a, const char *why)
{
    size_t n = strnlen(buf, cap);
    if (n + 1 >= cap) return;
    snprintf(buf + n, cap - n, "%s%s: %s", n ? "; " : "", net_addr_kind(a), why);
}

int net_socket(int family, int type, int protocol)
{
    gid_t r, e, s; int fd;
    if (getresgid(&r, &e, &s) || r == e) return socket(family, type, protocol);
    setfsgid(r);
    fd = socket(family, type, protocol);
    setfsgid(e);
    return fd;
}

/* The address after LAST: the other family's next where there is one, as RFC 8305 (4) orders them: with IPv6 dead, a
 * name of four IPv6 addresses gets to its first IPv4 one second, not fifth */
static const struct addrinfo *next_address(const struct addrinfo *list, unsigned long long begun, int last, int *at)
{
    const struct addrinfo *any = NULL; int i = 0;
    for (const struct addrinfo *p = list; p && i < 64; p = p->ai_next, i++) {
        if (begun >> i & 1) continue;
        if (p->ai_family != last) { *at = i; return p; }
        if (!any) { any = p; *at = i; }
    }
    return any;
}

static long long mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }

#define NEXT_MS 250                     /* RFC 8305 (5): how long an address is waited for alone */
#define AT_ONCE 6

int net_first(const struct addrinfo *list, const struct net_try *t, char *why, size_t cap)
{
    struct { int fd; const struct addrinfo *a; long long until; } on[AT_ONCE];
    int n = 0, won = -1, last = AF_UNSPEC, at = 0; unsigned long long begun = 0; long long next = 0; char e[80];
    const char *over = NULL;
    while (won < 0 && !over) {
        long long now = mono_ms(), wake = now + NEXT_MS;            /* (also how often OVER is asked) */
        const struct addrinfo *p = n < AT_ONCE ? next_address(list, begun, last, &at) : NULL;
        if (!p && !n) break;
        if (p && (!n || now >= next)) {                             /* none under way, or they have had their time alone */
            begun |= 1ull << at; last = p->ai_family;
            int fd = t->lan ? socket(p->ai_family, SOCK_STREAM | SOCK_CLOEXEC, 0) : net_socket(p->ai_family, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (fd >= 0) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
            if (fd < 0) { snprintf(e, sizeof e, "socket: %s", strerror(errno)); net_why_add(why, cap, p->ai_addr, e); continue; }
            if (connect(fd, p->ai_addr, p->ai_addrlen) && errno != EINPROGRESS) {
                snprintf(e, sizeof e, "connect: %s", strerror(errno)); net_why_add(why, cap, p->ai_addr, e); close(fd); continue;
            }
            on[n].fd = fd; on[n].a = p; on[n++].until = now + t->timeout_s * 1000LL;
            next = now + NEXT_MS;
        }
        struct pollfd pf[AT_ONCE];
        if (p && next < wake) wake = next;
        for (int i = 0; i < n; i++) {
            pf[i] = (struct pollfd){ .fd = on[i].fd, .events = POLLOUT };
            if (on[i].until < wake) wake = on[i].until;
        }
        if (poll(pf, (nfds_t)n, wake > now ? (int)(wake - now) : 0) < 0) for (int i = 0; i < n; i++) pf[i].revents = 0;   /* a signal */
        now = mono_ms();
        for (int i = n - 1; i >= 0 && won < 0; i--) {
            int err = 0; socklen_t el = sizeof err;
            if (pf[i].revents) {
                if (getsockopt(on[i].fd, SOL_SOCKET, SO_ERROR, &err, &el)) err = errno;
                if (!err) won = on[i].fd;
                else snprintf(e, sizeof e, "connect: %s", strerror(err));
            }
            else if (now >= on[i].until) snprintf(e, sizeof e, "connect: no answer within %d s", t->timeout_s);
            else continue;
            if (won < 0) { net_why_add(why, cap, on[i].a->ai_addr, e); close(on[i].fd); next = now; }     /* failed: the next at once */
            on[i] = on[--n];
        }
        if (won < 0 && t->over) over = t->over(t->arg);
    }
    for (int i = 0; i < n; i++) { if (over) net_why_add(why, cap, on[i].a->ai_addr, over); close(on[i].fd); }
    return won;
}

int net_connect(const char *host, const char *port, int timeout_s)
{
    struct addrinfo hints = { 0 }, *ai = NULL, local = { 0 }, *list = NULL; struct sockaddr_in sin = { 0 };
    size_t hl = strlen(host);
    if (hl > 6 && !strcasecmp(host + hl - 6, ".local")) {
        unsigned a = mdns_resolve4(host);
        if (a) {
            sin.sin_family = AF_INET; sin.sin_port = htons(atoi(port)); sin.sin_addr.s_addr = a;
            local.ai_family = AF_INET; local.ai_addr = (struct sockaddr *)&sin; local.ai_addrlen = sizeof sin;
            list = &local;
        }
    }
    hints.ai_socktype = SOCK_STREAM;
    if (!list) {                                        /* also for ".local" that nobody answered: some DNS servers serve it */
        /* private: the host of a media or server address may be the household's own name (a DDNS name) */
        if (getaddrinfo(host, port, &hints, &ai)) { log_private("net: cannot resolve %s", host); return -1; }
        list = ai;
    }
    char why[400] = "";
    int fd = net_first(list, &(struct net_try){ .timeout_s = timeout_s }, why, sizeof why);
    if (fd >= 0) {
        struct timeval tv = { timeout_s, 0 };
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }
    if (ai) freeaddrinfo(ai);
    /* each address tried and what it answered (issue #378).  The egress lock lets hassmic's own sockets
     * (net_socket) reach any address; if it ever dropped one, a TCP connect would read "no answer within", the same as a
     * router that drops it: the kernel ignores the DROP's EPERM on a SYN and sends it again (measured on a PC, issue
     * #430).  What tells them apart is the packet count of lockdown.sh's rule for group 3990 (iptables -vnL hassmic_out) */
    if (fd < 0) log_private("net: cannot connect to %s:%s: %-s", host, port, why[0] ? why : "no address");
    return fd;
}
