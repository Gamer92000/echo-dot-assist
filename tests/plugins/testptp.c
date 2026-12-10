/* A stand-in for hassmic's own tests (tests/fake_plugins_listen.py): what docs/plugins.md 4.6's net.ptp gives a
 * plugin, used the way #206's AirPlay receiver (nqptp) would, against the SDK's client.  It opens PTP's two ports, 319
 * and 320, and answers what it hears on either: "ping" with "echo ping" from the same port to the sender's 320; "out",
 * "own", "port" and "bcast" with a send hassmic must refuse (a host outside the local network, the Echo's own address,
 * a port that is not PTP's, the broadcast).  Its stderr says what it did, line by line, for the test to read in
 * hassmic's log ("plugin testptp: ..."). */
#include "hassmic_plugin.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int fds[2] = { -1, -1 };

static void on_read(void *ctx, int fd)
{
    char b[200], out[220]; struct sockaddr_in a; socklen_t al = sizeof a; int k = fd == fds[1], why = 0, r, n;
    ssize_t got = recvfrom(fd, b, sizeof b - 1, 0, (struct sockaddr *)&a, &al);
    uint32_t from, to; int port = HM_PTP_GENERAL_PORT;
    (void)ctx;
    if (got <= 0) return;
    b[got] = 0; from = to = ntohl(a.sin_addr.s_addr);
    hm_log("heard on %d: %s from %u.%u.%u.%u:%d", k ? HM_PTP_GENERAL_PORT : HM_PTP_EVENT_PORT, b, from >> 24, from >> 16 & 255, from >> 8 & 255, from & 255, ntohs(a.sin_port));
    if (!strcmp(b, "out")) to = 0xC6336407u;                  /* 198.51.100.7 */
    else if (!strcmp(b, "own")) to = 0x0AFA0001u;             /* 10.250.0.1 */
    else if (!strcmp(b, "bcast")) to = 0xFFFFFFFFu;
    else if (!strcmp(b, "port")) port = 9;
    n = snprintf(out, sizeof out, "echo %s", b);
    r = hm_ptp_send(k ? HM_PTP_GENERAL_PORT : HM_PTP_EVENT_PORT, to, port, out, (size_t)n, &why);
    hm_log("send %s: %d (%d)", b, r, why);
}

static void on_tick(void *ctx)
{
    int why = 0;
    (void)ctx;
    for (int k = 0; k < 2; k++) {
        int port = k ? HM_PTP_GENERAL_PORT : HM_PTP_EVENT_PORT;
        if (fds[k] != -1) continue;                          /* (open, or refused: asked once, the test reads the answer) */
        fds[k] = hm_ptp_open(port, &why);
        hm_log("open %d: %s (%d)", port, fds[k] >= 0 ? "ok" : "refused", why);
        if (fds[k] >= 0 && hm_watch(fds[k], on_read)) { hm_log("not watched"); close(fds[k]); fds[k] = -1; }
        if (fds[k] < 0) fds[k] = -2;
    }
}

int main(void)
{
    static const struct hm_callbacks cb = { .tick = on_tick };
    return hm_run(&cb, NULL) ? 1 : 0;
}
