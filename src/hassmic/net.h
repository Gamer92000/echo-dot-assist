/* Outgoing TCP connections by host name, for URLs that Home Assistant or Music Assistant hand us. */
#ifndef NET_H
#define NET_H
#include <stddef.h>
struct sockaddr;
struct addrinfo;

/* Connected socket or -1.  Every address the name resolves to is tried (net_first), so an unreachable one (a global IPv6
 * address without a route, say) does not hide a working one; when none connects the log names each one's kind and
 * failure (net_addr_kind).  Names ending in ".local" are looked up by mDNS: the
 * system resolver does not do that.  timeout_s applies to each connect() and stays set as send and receive timeout. */
int net_connect(const char *host, const char *port, int timeout_s);

/* The first of LIST's addresses to connect, as a non-blocking socket, or -1 and each one's failure in WHY (net_why_add).
 * An address that says nothing for a quarter second no longer holds up the next: both are waited for from then on, and
 * the first wins ("Happy Eyeballs", RFC 8305).  In turn, a home whose IPv6 is announced but leads nowhere waited out the
 * whole time to connect before every connection */
struct net_try {
    int timeout_s;                                      /* for each address */
    int lan;                                            /* a plain socket(), for the home's network only; else net_socket() */
    const char *(*over)(void *arg);                     /* asked every 250 ms or sooner; words: it is over; may be NULL */
    void *arg;
};
int net_first(const struct addrinfo *list, const struct net_try *t, char *why, size_t cap);

/* What a failed connection's address was, for the log: "IPv4, local" or "IPv6, public", never the address itself (a
 * home's public address; logs are pasted into issues).  Local: loopback, private, link-local, IPv6's unique local
 * (fc00::/7); anything else is public, 100.64/10 (carrier NAT, Tailscale) too: outside the home's network either way.
 * Issue #378: "No route to host" alone did not say the Echo had been handed a public address from inside the network */
const char *net_addr_kind(const struct sockaddr *a);
/* Appends "<kind>: <why>" to BUF (after "; " where BUF is not empty), cut at CAP: one entry per address tried */
void net_why_add(char *buf, size_t cap, const struct sockaddr *a, const char *why);

/* socket() as the group that the egress lock lets out to any address (runas -r); for the sockets http.c opens */
int net_socket(int family, int type, int protocol);

/* IPv4 address of a ".local" name by one-shot mDNS query (RFC 6762 5.1), in network byte order; 0 if nobody answered. */
unsigned mdns_resolve4(const char *name);

/* 1 while an interface other than loopback has an IPv4 address and a carrier (the address alone says nothing: dhcpcd
 * keeps it with the network gone); getifaddrs failing counts as online.  HASSMIC_FAKE_ONLINE (tests): a file, online
 * while it exists.  improv.c's look at the network, and plugin_fetch.c's before it asks the plugin index */
int net_online(void);
#endif
