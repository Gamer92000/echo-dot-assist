/* Cube only: keep directly attached LAN destinations reachable with an Android VPN.
 * Bind individual outgoing sockets, never the process or the system routing table.
 * Off-link destinations (including other private subnets) retain Android's routing.
 */
#ifndef CUBE_NET_H
#define CUBE_NET_H
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>

/* Matching prefix length, or 0. Reject missing/default/non-contiguous netmasks. */
static inline int cube_net_prefix(const unsigned char *dst, const unsigned char *addr,
                                  const unsigned char *mask, unsigned len)
{
    int bits = 0, zero = 0;
    for (unsigned i = 0; i < len; i++) {
        if ((dst[i] & mask[i]) != (addr[i] & mask[i])) return 0;
        for (unsigned b = 128; b; b >>= 1) {
            if (mask[i] & b) { if (zero) return 0; bits++; }
            else zero = 1;
        }
    }
    return bits;
}

static inline const char *cube_net_interface(const struct sockaddr *dst, const struct ifaddrs *ifs)
{
    const char *best = NULL; int longest = 0;
    for (const struct ifaddrs *i = ifs; i; i = i->ifa_next) {
        if (!i->ifa_name || (strcmp(i->ifa_name, "eth0") && strcmp(i->ifa_name, "wlan0")) ||
            (i->ifa_flags & (IFF_UP | IFF_RUNNING)) != (IFF_UP | IFF_RUNNING) ||
            !i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != dst->sa_family ||
            i->ifa_netmask->sa_family != dst->sa_family) continue;
        int prefix = 0;
        if (dst->sa_family == AF_INET) {
            const struct sockaddr_in *d = (const void *)dst, *a = (const void *)i->ifa_addr, *m = (const void *)i->ifa_netmask;
            unsigned long host = ntohl(d->sin_addr.s_addr);
            if (!host || (host >> 24) == 127 || host >= 0xe0000000UL) continue;
            prefix = cube_net_prefix((const void *)&d->sin_addr, (const void *)&a->sin_addr, (const void *)&m->sin_addr, 4);
            if (prefix && prefix < 31 && (host | ntohl(m->sin_addr.s_addr)) == 0xffffffffUL) continue;
        } else if (dst->sa_family == AF_INET6) {
            const struct sockaddr_in6 *d = (const void *)dst, *a = (const void *)i->ifa_addr, *m = (const void *)i->ifa_netmask;
            if (IN6_IS_ADDR_UNSPECIFIED(&d->sin6_addr) || IN6_IS_ADDR_LOOPBACK(&d->sin6_addr) ||
                IN6_IS_ADDR_MULTICAST(&d->sin6_addr) || IN6_IS_ADDR_V4MAPPED(&d->sin6_addr) ||
                (d->sin6_scope_id && d->sin6_scope_id != a->sin6_scope_id)) continue;
            prefix = cube_net_prefix(d->sin6_addr.s6_addr, a->sin6_addr.s6_addr, m->sin6_addr.s6_addr, 16);
        }
        if (prefix > longest || (prefix && prefix == longest && !strcmp(i->ifa_name, "eth0"))) {
            longest = prefix; best = i->ifa_name;
        }
    }
    return best;
}

/* 0: bound or no LAN match; -1: inspection/binding failed. Do not silently send a
 * matched LAN connection into the VPN if binding fails. Re-evaluate on every new
 * connection, so Ethernet/Wi-Fi and address changes need no persisted state. */
static inline int cube_net_bind(int fd, const struct sockaddr *dst)
{
    struct ifaddrs *ifs = NULL;
    if (getifaddrs(&ifs)) return -1;
    const char *name = cube_net_interface(dst, ifs);
    int result = name ? setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, name, strlen(name) + 1) : 0;
    int saved = errno;
    freeifaddrs(ifs);
    errno = saved;
    return result;
}
#endif
