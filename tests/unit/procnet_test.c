/* procnet.c against stand-in tables of the kernel's (HASSMIC_PROC_NET): who listens on a port */
#include "procnet.h"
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

    char cmd[400]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}
    printf(fails ? "procnet: %d FAILED\n" : "procnet: ok\n", fails);
    return fails ? 1 : 0;
}
