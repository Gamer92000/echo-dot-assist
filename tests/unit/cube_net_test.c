#define _GNU_SOURCE
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include "cube_net.h"

static struct ifaddrs interfaces[3];
static struct sockaddr_storage addresses[3], masks[3];
static int inspect_error, bind_error, binds, frees;
static char bound[IFNAMSIZ];

static void address(struct sockaddr_storage *out, const char *s)
{
    memset(out, 0, sizeof *out);
    if (strchr(s, ':')) {
        struct sockaddr_in6 *a = (void *)out; a->sin6_family = AF_INET6;
        assert(inet_pton(AF_INET6, s, &a->sin6_addr) == 1);
    } else {
        struct sockaddr_in *a = (void *)out; a->sin_family = AF_INET;
        assert(inet_pton(AF_INET, s, &a->sin_addr) == 1);
    }
}

/* Exercise the real binding wrapper without privileges or host interface changes. */
int getifaddrs(struct ifaddrs **out)
{
    if (inspect_error) { errno = EIO; return -1; }
    *out = interfaces; return 0;
}
void freeifaddrs(struct ifaddrs *p) { assert(p == interfaces); frees++; }
int setsockopt(int fd, int level, int opt, const void *data, socklen_t len)
{
    assert(fd == 42 && level == SOL_SOCKET && opt == SO_BINDTODEVICE);
    assert(len == strlen(data) + 1 && len <= sizeof bound);
    memcpy(bound, data, len); binds++;
    if (bind_error) { errno = EPERM; return -1; }
    return 0;
}
static void iface(int n, const char *name, const char *ip, const char *mask)
{
    address(&addresses[n], ip); address(&masks[n], mask);
    interfaces[n] = (struct ifaddrs){ .ifa_name = (char *)name, .ifa_flags = IFF_UP | IFF_RUNNING,
        .ifa_addr = (void *)&addresses[n], .ifa_netmask = (void *)&masks[n],
        .ifa_next = n < 2 ? &interfaces[n + 1] : NULL };
}
static void check(const char *ip, const char *want)
{
    struct sockaddr_storage dst; address(&dst, ip);
    const char *got = cube_net_interface((void *)&dst, interfaces);
    assert(want ? got && !strcmp(got, want) : !got);
    int before = binds;
    assert(!cube_net_bind(42, (void *)&dst));
    assert(binds == before + !!want);
    if (want) assert(!strcmp(bound, want));
}
int main(void)
{
    iface(0, "tun0", "100.96.1.72", "255.192.0.0");
    iface(1, "eth0", "192.168.1.210", "255.255.255.0");
    iface(2, "wlan0", "192.168.2.20", "255.255.255.0");
    check("192.168.1.129", "eth0"); check("192.168.2.129", "wlan0");
    check("192.168.3.129", NULL); check("10.0.0.1", NULL); check("8.8.8.8", NULL);
    check("100.96.1.1", NULL); check("127.0.0.1", NULL); check("224.0.0.251", NULL);
    check("192.168.1.255", NULL); check("0.0.0.0", NULL);
    interfaces[1].ifa_flags = IFF_UP; check("192.168.1.129", NULL);
    interfaces[1].ifa_flags = IFF_RUNNING; check("192.168.1.129", NULL);
    interfaces[1].ifa_flags = IFF_UP | IFF_RUNNING;
    interfaces[1].ifa_netmask = NULL; check("192.168.1.129", NULL);
    iface(1, "eth0", "192.168.1.210", "0.0.0.0"); check("8.8.8.8", NULL);
    iface(1, "eth0", "192.168.1.210", "255.0.255.0"); check("192.168.1.129", NULL);
    iface(1, "eth0", "192.168.1.210", "255.255.255.0");
    iface(2, "wlan0", "192.168.1.20", "255.255.0.0"); check("192.168.1.129", "eth0");
    iface(2, "wlan0", "192.168.1.20", "255.255.255.0"); check("192.168.1.129", "eth0");
    iface(1, "eth0", "192.168.4.210", "255.255.255.0"); check("192.168.1.129", "wlan0");
    iface(1, "eth0", "fd12:3456::210", "ffff:ffff:ffff:ffff::");
    check("fd12:3456::129", "eth0"); check("fd12:3457::129", NULL);
    check("::1", NULL); check("::", NULL); check("ff02::1", NULL); check("::ffff:192.168.1.129", NULL);
    iface(1, "eth0", "fe80::210", "ffff:ffff:ffff:ffff::");
    ((struct sockaddr_in6 *)&addresses[1])->sin6_scope_id = 7;
    struct sockaddr_storage dst; address(&dst, "fe80::129");
    ((struct sockaddr_in6 *)&dst)->sin6_scope_id = 8;
    assert(!cube_net_interface((void *)&dst, interfaces));
    ((struct sockaddr_in6 *)&dst)->sin6_scope_id = 7;
    assert(!strcmp(cube_net_interface((void *)&dst, interfaces), "eth0"));
    bind_error = 1; int before = frees;
    assert(cube_net_bind(42, (void *)&dst) == -1 && errno == EPERM && frees == before + 1);
    inspect_error = 1; before = binds;
    assert(cube_net_bind(42, (void *)&dst) == -1 && errno == EIO && binds == before);
    puts("PASS: Cube LAN-only IPv4/IPv6 binding, VPN/off-link isolation, interface changes and failure handling");
}
