/* procnet.c against stand-in tables of the kernel's (HASSMIC_PROC_NET): who listens on a port; who is at the other
 * end of a real loopback connection (the client's row by its whole four-tuple, ESTABLISHED, a v4-mapped peer) */
#include "procnet.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdint.h>
#include <sys/socket.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static char dir[] = "/tmp/procnet_testXXXXXX";
#define HEAD "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
static void tables(const char *tcp, const char *tcp6)
{
    char p[300]; FILE *f;
    snprintf(p, sizeof p, "%s/tcp", dir); f = fopen(p, "w"); fputs(HEAD, f); fputs(tcp, f); fclose(f);
    snprintf(p, sizeof p, "%s/tcp6", dir); f = fopen(p, "w"); fputs(HEAD, f); fputs(tcp6, f); fclose(f);
}
/* a row as the kernel prints it */
static const char *row(char *b, const char *loc, unsigned port, const char *rem, unsigned rport, const char *st, long uid)
{
    sprintf(b, "   0: %s:%04X %s:%04X %s 00000000:00000000 00:00000000 00000000 %5ld        0 12345 1 0000000000000000 100 0 0 10 0\n", loc, port, rem, rport, st, uid);
    return b;
}
#define Z4 "00000000"
#define Z6 "00000000000000000000000000000000"

int main(void)
{
    char a[600], b[200], c[200];
    if (!mkdtemp(dir)) return 1;
    setenv("HASSMIC_PROC_NET", dir, 1);

    /* the app on every address (0.0.0.0, as Kiosk Satellite binds 2324), on loopback, on IPv6's wildcard */
    tables(row(a, Z4, 2324, Z4, 0, "0A", 10042), "");
    CHECK(procnet_listener_is(2324, 10042) && !procnet_listener_is(2324, 10043) && !procnet_listener_is(2325, 10042));
    tables(row(a, "0100007F", 2324, Z4, 0, "0A", 10042), "");
    CHECK(procnet_listener_is(2324, 10042));
    tables("", row(a, Z6, 2324, Z6, 0, "0A", 10042));
    CHECK(procnet_listener_is(2324, 10042));
    tables("", row(a, "0000000000000000FFFF00000100007F", 2324, Z6, 0, "0A", 10042));
    CHECK(procnet_listener_is(2324, 10042));
    /* only on the Wi-Fi's address: 127.0.0.1 does not reach it */
    tables(row(a, "0500000A", 2324, Z4, 0, "0A", 10042), "");
    CHECK(!procnet_listener_is(2324, 10042));
    /* another uid listening on that port as well, on any address: not the app's */
    tables(row(a, Z4, 2324, Z4, 0, "0A", 10042), row(b, Z6, 2324, Z6, 0, "0A", 10050));
    CHECK(!procnet_listener_is(2324, 10042));
    row(c, "0500000A", 2324, Z4, 0, "0A", 10050); strcat(a, c);
    tables(a, "");
    CHECK(!procnet_listener_is(2324, 10042));
    /* connections on that port (accepted ones, a client's) are no listener: neither counted for nor against */
    row(a, Z4, 2324, Z4, 0, "0A", 10042); row(b, "0100007F", 2324, "0100007F", 40000, "01", 10050); strcat(a, b);
    tables(a, "");
    CHECK(procnet_listener_is(2324, 10042));
    /* nothing listening, no tables */
    tables(row(a, "0100007F", 2324, "0100007F", 40000, "01", 10042), "");
    CHECK(!procnet_listener_is(2324, 10042));
    setenv("HASSMIC_PROC_NET", "/nonexistent", 1);
    CHECK(!procnet_listener_is(2324, 10042));

    /* ---- the client of a connection: a real one on loopback, the tables written for it */
    setenv("HASSMIC_PROC_NET", dir, 1);
    int ls = socket(AF_INET, SOCK_STREAM, 0), cl = socket(AF_INET, SOCK_STREAM, 0), sv;
    struct sockaddr_in la = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) }; socklen_t ll = sizeof la;
    if (ls < 0 || cl < 0 || bind(ls, (struct sockaddr *)&la, sizeof la) || listen(ls, 1) || getsockname(ls, (struct sockaddr *)&la, &ll)
        || connect(cl, (struct sockaddr *)&la, sizeof la) || (sv = accept(ls, NULL, NULL)) < 0) { fprintf(stderr, "FAIL: no loopback\n"); return 1; }
    struct sockaddr_in ca; socklen_t cal = sizeof ca; getsockname(cl, (struct sockaddr *)&ca, &cal);
    unsigned sp = ntohs(la.sin_port), cp = ntohs(ca.sin_port);
    char lo[9]; snprintf(lo, sizeof lo, "%08X", (unsigned)la.sin_addr.s_addr);
    char other[9]; struct in_addr oa; inet_pton(AF_INET, "127.0.0.2", &oa); snprintf(other, sizeof other, "%08X", (unsigned)oa.s_addr);
    /* the server's own row first (local = ours, remote = the client: the reverse), then the client's */
    row(a, lo, sp, lo, cp, "01", 1000); row(b, lo, cp, lo, sp, "01", 10042); strcat(a, b);
    tables(a, "");
    CHECK(procnet_peer_uid(sv) == 10042);
    /* the same two ports, another address (a client of 127.0.0.2 to another 127.0.0.2 server): not this connection's */
    row(a, other, cp, other, sp, "01", 10066); row(b, lo, sp, lo, cp, "01", 1000); strcat(a, b);
    tables(a, "");
    CHECK(procnet_peer_uid(sv) == -1);
    row(a, lo, cp, other, sp, "01", 10066); tables(a, "");
    CHECK(procnet_peer_uid(sv) == -1);
    /* the four-tuple right but not ESTABLISHED (a TIME_WAIT's left over, a SYN_SENT): not taken */
    row(a, lo, cp, lo, sp, "06", 0); row(b, lo, cp, lo, sp, "02", 10066); strcat(a, b);
    tables(a, "");
    CHECK(procnet_peer_uid(sv) == -1);
    /* the client's socket a dual-stack one: its row in tcp6, the v4-mapped form */
    uint8_t m[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff }; uint32_t w[4]; char m6[33];
    memcpy(m + 12, &la.sin_addr, 4); memcpy(w, m, 16);
    snprintf(m6, sizeof m6, "%08X%08X%08X%08X", (unsigned)w[0], (unsigned)w[1], (unsigned)w[2], (unsigned)w[3]);
    tables("", row(a, m6, cp, m6, sp, "01", 10043));
    CHECK(procnet_peer_uid(sv) == 10043);
    close(sv); close(cl); close(ls);
    /* our socket a dual-stack listener's (the peer v4-mapped), the client's an IPv4 one: its row in tcp */
    ls = socket(AF_INET6, SOCK_STREAM, 0); cl = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in6 l6 = { .sin6_family = AF_INET6, .sin6_addr = IN6ADDR_ANY_INIT }; socklen_t l6l = sizeof l6; int off = 0;
    if (ls >= 0 && !setsockopt(ls, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off) && !bind(ls, (struct sockaddr *)&l6, sizeof l6) && !listen(ls, 1)
        && !getsockname(ls, (struct sockaddr *)&l6, &l6l)) {
        la.sin_port = l6.sin6_port;
        if (!connect(cl, (struct sockaddr *)&la, sizeof la) && (sv = accept(ls, NULL, NULL)) >= 0) {
            cal = sizeof ca; getsockname(cl, (struct sockaddr *)&ca, &cal);
            sp = ntohs(l6.sin6_port); cp = ntohs(ca.sin_port);
            tables(row(a, lo, cp, lo, sp, "01", 10044), "");
            CHECK(procnet_peer_uid(sv) == 10044);
            tables(row(a, lo, cp + 1, lo, sp, "01", 10044), "");
            CHECK(procnet_peer_uid(sv) == -1);
            close(sv);
        } else fprintf(stderr, "procnet: no dual-stack connection here, its case skipped\n");
    } else fprintf(stderr, "procnet: no IPv6 here, the v4-mapped case skipped\n");
    close(cl); if (ls >= 0) close(ls);

    char cmd[400]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}
    printf(fails ? "procnet: %d FAILED\n" : "procnet: ok\n", fails);
    return fails ? 1 : 0;
}
