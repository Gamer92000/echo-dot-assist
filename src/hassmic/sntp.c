/*
 * The time from an NTP server (setting "internet_time", off by default; discussion #268).
 *
 * A Dot has no battery for its clock: after a power cut it starts at 1970, and nothing but Home Assistant gives it the
 * time (clock.c; stock's sntpd is one of the cloud services main.sh stops).  Over ESPHome that comes within seconds of
 * the link.  Over Wyoming it never comes, nor while Home Assistant cannot reach the Echo: then every certificate looks
 * "not yet valid" (online updates, the plugin index, Download from Amazon, HTTPS media, Music Assistant over wss://),
 * and the log counts seconds since boot.  This asks an NTP server instead, as the owner chose: pool.ntp.org unless the
 * page names another (a router on a network kept off the internet).
 *
 * Home Assistant first: nothing is asked while the clock is Home Assistant's (clock_ha: root set it from Home
 * Assistant's keyed link since boot), and root's main.sh takes an NTP time only while it is not.  NTP has no
 * authentication: anyone on the path could answer.  An answer counts only from the address asked (a connected
 * socket), to the 64 random bits sent as our transmit time (RFC 4330's originate check: someone off the path cannot
 * guess them), as a server's reply (mode 4, stratum 1 to 15, a clock that is synchronised), and from 2026 on.  Someone
 * on the path can still move the clock, and with it what tls.c takes as a valid certificate: said on the page and in
 * docs/SECURITY.md.  The plugin index's serials still go by Home Assistant's time alone (main.c pi_clock(clock_ha)).
 *
 * One question at a time, in a thread of its own (the name lookup blocks): every address the name gives, 2 s each, at
 * most 4.  A time goes to root as Home Assistant's does (clock.c clock_from_ntp: state/clock with "ntp" after it), and
 * root's netwatch sets it within 10 s.  Asked again every 6 h, as Home Assistant's link asks; after a failure 15 s,
 * doubling to 30 min.  The socket is net_socket's: the egress lock lets hassmic's real group out (the server is on the
 * internet by default), and the firewall's RELATED,ESTABLISHED rule lets the answer in.
 */
#include "sntp.h"
#include "clock.h"
#include "net.h"
#include "logread.h"
#include "statefile.h"
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define NTP_UNIX 2208988800u            /* 1900-01-01 to 1970-01-01 in seconds: NTP's era 0 */
#define EPOCH_MIN 1767225600u           /* 2026-01-01: as clock.c takes Home Assistant's */
#define ANSWER_MS 2000                  /* per address */
#define ADDRS_MAX 4                     /* pool.ntp.org gives 4 */
#define AGAIN_MS (6LL * 3600 * 1000)    /* as Home Assistant's link asks */
#define FAIL_FIRST_MS 15000LL
#define FAIL_MAX_MS (30LL * 60 * 1000)
#define ROOT_MS 30000LL                 /* root's netwatch looks every 10 s: a time not taken by then was not taken */
#define GRACE_MS 120000LL               /* the page's warning: Home Assistant's time usually comes within seconds of start */

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv;
static atomic_int on;
static int poked, started;
static char server[254];                /* "" the default */
enum { ST_OFF, ST_HA, ST_ASKING, ST_SET, ST_FAILED };
static const char *const st_names[] = { "off", "ha", "asking", "set", "failed" };
static int st = ST_OFF;
static char err[400];
static long long start_ms;

static const char *state_dir(void) { const char *e = getenv("HASSMIC_STATE"); return e ? e : "/data/local/hassmic/state"; }
static long long mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static long long boot_ns(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return (long long)t.tv_sec * 1000000000LL + t.tv_nsec; }
static long long env_ms(const char *name, long long def) { const char *e = getenv(name); return e && *e ? atoll(e) : def; }

static void poke(void) { pthread_mutex_lock(&mu); poked = 1; pthread_cond_signal(&cv); pthread_mutex_unlock(&mu); }

int sntp_enabled(int set)
{
    if (set >= 0) { int was = atomic_exchange(&on, !!set); if (was != !!set) poke(); }
    return atomic_load(&on);
}

/* a host name (letters, digits, '-', '.'; labels not empty, none starting or ending with '-') or a dotted IPv4
 * address, which is the same set of characters: nothing root's shell or the JSON would need quoted */
static int name_ok(const char *n)
{
    size_t l = strlen(n);
    if (!l || l > 253 || strspn(n, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.") != l) return 0;
    for (const char *p = n; *p; ) {
        size_t k = strcspn(p, ".");
        if (!k || k > 63 || p[0] == '-' || p[k - 1] == '-') return 0;
        p += k; if (*p) { p++; if (!*p) return 0; }     /* no empty label, no dot at the end */
    }
    return 1;
}

int sntp_server_set(const char *name, char *e, size_t cap)
{
    char p[300], v[260]; size_t l;
    while (*name == ' ' || *name == '\t') name++;
    l = strcspn(name, " \t\r\n");
    if (l >= sizeof v) { snprintf(e, cap, "too long"); return -1; }
    if (name[l + strspn(name + l, " \t\r\n")]) { snprintf(e, cap, "one name only"); return -1; }
    memcpy(v, name, l); v[l] = 0;
    if (!strcmp(v, SNTP_DEFAULT)) v[0] = 0;
    if (v[0] && !name_ok(v)) { snprintf(e, cap, "not a host name or IPv4 address"); return -1; }
    snprintf(p, sizeof p, "%s/ntp_server", state_dir());
    if (!v[0]) { if (unlink(p) && errno != ENOENT) { snprintf(e, cap, "cannot remove %s", p); return -1; } }
    else { char line[264]; int n = snprintf(line, sizeof line, "%s\n", v);
           if (statefile_write(p, 0644, line, (size_t)n)) { snprintf(e, cap, "cannot write %s", p); return -1; } }
    pthread_mutex_lock(&mu);
    if (strcmp(server, v)) { snprintf(server, sizeof server, "%s", v); poked = 1; pthread_cond_signal(&cv); }
    pthread_mutex_unlock(&mu);
    log_private("time: server %s%-s", v[0] ? v : SNTP_DEFAULT, v[0] ? "" : " (the default)");     /* one the owner entered */
    return 0;
}

void sntp_server_get(char *out, size_t cap)
{
    pthread_mutex_lock(&mu); snprintf(out, cap, "%s", server); pthread_mutex_unlock(&mu);
}

static size_t jstr(char *o, size_t cap, const char *s)      /* s as a JSON string's inside: quotes, backslashes, controls */
{
    size_t n = 0;
    for (; *s && n + 7 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { o[n++] = '\\'; o[n++] = (char)c; }
        else if (c < 0x20) n += (size_t)snprintf(o + n, cap - n, "\\u%04x", c);
        else o[n++] = (char)c;
    }
    if (cap) o[n < cap ? n : cap - 1] = 0;
    return n;
}

size_t sntp_json(char *o, size_t cap)
{
    char s[260], e[820]; int t;
    pthread_mutex_lock(&mu);
    jstr(s, sizeof s, server); t = st; jstr(e, sizeof e, err);
    long long since = started ? mono_ms() - start_ms : 0;
    pthread_mutex_unlock(&mu);
    if (!atomic_load(&on)) t = ST_OFF;
    else if (clock_ha()) t = ST_HA;
    int warn = !clock_synced() && started && since >= env_ms("HASSMIC_CLOCK_GRACE_MS", GRACE_MS);
    int n = snprintf(o, cap, "{\"on\":%s,\"server\":\"%s\",\"default\":\"" SNTP_DEFAULT "\",\"state\":\"%s\",\"error\":\"%s\",\"from\":\"%s\",\"warn\":%s}",
                     atomic_load(&on) ? "true" : "false", s, st_names[t], t == ST_FAILED ? e : "",
                     clock_ha() ? "ha" : clock_synced() ? "ntp" : "", warn ? "true" : "false");
    return n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap ? cap - 1 : 0;
}

/* NTP's 64-bit time (seconds since 1900 in era 0 or 1, and a 32-bit fraction) as Unix nanoseconds: seconds below 2^31
 * are taken as era 1 (2036 to 2104), as RFC 4330 3 says */
static long long ntp_ns(const uint8_t *p)
{
    uint32_t s = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    uint32_t f = (uint32_t)p[4] << 24 | (uint32_t)p[5] << 16 | (uint32_t)p[6] << 8 | p[7];
    long long u = (long long)(uint32_t)(s - NTP_UNIX);          /* wraps into era 1 where it must */
    return u * 1000000000LL + (long long)(((uint64_t)f * 1000000000u) >> 32);
}

/* one address asked: 0 and the time at boot_at (Unix ns), else -1 and why in e.  The packet's checks: see the head */
static int ask(const struct sockaddr *sa, socklen_t sl, long long *unix_ns, long long *boot_at, char *e, size_t cap)
{
    uint8_t q[48] = { 0x23 }, a[68], nonce[8];                  /* LI 0, version 4, mode 3 (client) */
    int fd = -1, r = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (r < 0 || read(r, nonce, sizeof nonce) != (ssize_t)sizeof nonce) { if (r >= 0) close(r); snprintf(e, cap, "no random bits"); return -1; }
    close(r);
    memcpy(q + 40, nonce, 8);                                   /* our transmit time: 64 random bits, echoed back as the originate */
    if ((fd = net_socket(AF_INET, SOCK_DGRAM, 0)) < 0) { snprintf(e, cap, "socket: %s", strerror(errno)); return -1; }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (connect(fd, sa, sl)) { snprintf(e, cap, "%s", strerror(errno)); close(fd); return -1; }
    long long t1 = boot_ns();
    if (send(fd, q, sizeof q, 0) != (ssize_t)sizeof q) { snprintf(e, cap, "send: %s", strerror(errno)); close(fd); return -1; }
    long long until = mono_ms() + ANSWER_MS;
    for (;;) {
        long long left = until - mono_ms();
        struct pollfd pf = { fd, POLLIN, 0 };
        if (left <= 0) { snprintf(e, cap, "no answer in %d s", ANSWER_MS / 1000); break; }
        int pr = poll(&pf, 1, (int)left);
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) { snprintf(e, cap, "no answer in %d s", ANSWER_MS / 1000); break; }
        ssize_t n = recv(fd, a, sizeof a, 0);
        long long t4 = boot_ns();
        if (n < 0) { if (errno == EINTR) continue; snprintf(e, cap, "%s", strerror(errno)); break; }  /* ICMP: refused */
        if (n < 48 || memcmp(a + 24, q + 40, 8)) continue;    /* not the answer to this question: wait on */
        int li = a[0] >> 6, vn = (a[0] >> 3) & 7, mode = a[0] & 7, stratum = a[1];
        if (mode != 4 || vn < 3 || vn > 4) { snprintf(e, cap, "not an NTP server's answer"); break; }
        if (stratum == 0) {                                     /* Kiss-o'-Death: the code in the reference id */
            char code[5] = { 0 }; for (int i = 0; i < 4; i++) code[i] = a[12 + i] >= 'A' && a[12 + i] <= 'Z' ? (char)a[12 + i] : '?';
            snprintf(e, cap, "the server refused (%s)", code); break;
        }
        if (li == 3 || stratum > 15) { snprintf(e, cap, "the server's own clock is not synchronised"); break; }
        static const uint8_t zero[8];
        if (!memcmp(a + 40, zero, 8)) { snprintf(e, cap, "not an NTP server's answer"); break; }
        /* the time at t4: the server's transmit time plus half the way back, the way there and back less the
         * server's own time between receiving and sending */
        long long t2 = ntp_ns(a + 32), t3 = ntp_ns(a + 40), delay = (t4 - t1) - (t3 - t2);
        if (delay < 0) delay = 0;
        *unix_ns = t3 + delay / 2; *boot_at = t4;
        close(fd);
        return 0;
    }
    close(fd);
    return -1;
}

/* the server asked, each of its addresses until one answers: 0 and the time handed to root, else -1 */
static int query(const char *host, char *e, size_t cap)
{
    struct addrinfo hints = { 0 }, *ai = NULL; char port[8], why[160] = "";
    snprintf(port, sizeof port, "%d", (int)env_ms("HASSMIC_NTP_PORT", 123));      /* tests: a server of their own */
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    int g = getaddrinfo(host, port, &hints, &ai);
    if (g || !ai) { snprintf(e, cap, "cannot find %s", host); if (ai) freeaddrinfo(ai); return -1; }
    int k = 0, ok = -1; long long un = 0, at = 0;
    for (struct addrinfo *p = ai; p && k < ADDRS_MAX && ok; p = p->ai_next, k++) ok = ask(p->ai_addr, p->ai_addrlen, &un, &at, why, sizeof why);
    freeaddrinfo(ai);
    if (ok) { snprintf(e, cap, "%s: %s", host, why); return -1; }
    long long secs = un / 1000000000LL, frac = un % 1000000000LL;
    /* (no floor at the build's time: a commit made on a clock that ran ahead would refuse every true answer)  Later
     * than 2038 root's mksh cannot count */
    if (secs < EPOCH_MIN || secs > 0x7fffffffLL) { snprintf(e, cap, "%s says %lld, not a time of ours", host, secs); return -1; }
    /* whole seconds at the moment the fraction is taken off the boot clock: root adds what passed since */
    long long boot_whole = at - frac;
    if (boot_whole < 0) boot_whole = 0;
    int c = clock_from_ntp((uint32_t)secs, boot_whole / 10000000LL);
    if (c < 0) { snprintf(e, cap, "cannot hand the time to root (state/clock)"); return -1; }
    if (c == 2) { snprintf(e, cap, "Home Assistant's time is waiting for root to set it"); return -1; }   /* asked again soon */
    if (c > 0) { snprintf(e, cap, "Home Assistant's time came first"); return 1; }
    return 0;
}

static void *thread(void *arg)
{
    (void)arg;
    long long due = 0, backoff = FAIL_FIRST_MS, handed = 0;
    pthread_mutex_lock(&mu);
    for (;;) {
        long long now = mono_ms(), wait = 60000;               /* a minute at most: whether the clock is Home Assistant's now */
        int asked = poked; poked = 0;                           /* (a poke while Home Assistant's time stands is spent here) */
        if (atomic_load(&on) && !clock_ha() && (asked || now >= due)) {
            char host[254], e[400] = "";
            snprintf(host, sizeof host, "%s", server[0] ? server : SNTP_DEFAULT);
            st = ST_ASKING;
            pthread_mutex_unlock(&mu);
            int r = query(host, e, sizeof e);
            pthread_mutex_lock(&mu);
            now = mono_ms();
            if (!r) {
                st = ST_SET; err[0] = 0; due = now + AGAIN_MS; backoff = FAIL_FIRST_MS; handed = now;
                LOGT_PRIVATE(LOG_NETWORK, "time: %s's time handed to root", host);
            } else if (r > 0) { st = ST_HA; due = now + AGAIN_MS; handed = 0; }
            else {
                handed = 0;                                     /* (else its 30 s, long gone, made every wait 0: a spin) */
                if (st != ST_FAILED || strcmp(err, e)) { char e2[300]; log_private("time: no time from the internet: %-s (asked again in %lld s)", log_unnamed(e2, sizeof e2, e, host), backoff / 1000); }
                st = ST_FAILED; snprintf(err, sizeof err, "%s", e); due = now + backoff;
                backoff = backoff * 2 > FAIL_MAX_MS ? FAIL_MAX_MS : backoff * 2;
            }
        }
        /* handed to root and not set since: root's main.sh did not take it (an older one reads two words only) */
        if (handed && st == ST_SET && !clock_synced() && now - handed >= ROOT_MS) {
            handed = 0; st = ST_FAILED; due = now + backoff;
            snprintf(err, sizeof err, "root did not set the clock: the installed root script may be older than hassmic (an update brings it)");
            fprintf(stderr, "time: %s\n", err);
        }
        if (handed && clock_synced()) handed = 0;
        if (atomic_load(&on) && !clock_ha() && due - now < wait) wait = due - now < 0 ? 0 : due - now;
        if (handed && st == ST_SET && ROOT_MS - (now - handed) < wait) wait = ROOT_MS - (now - handed) < 0 ? 0 : ROOT_MS - (now - handed);
        if (poked) continue;                                    /* came while it asked: the server or the switch changed */
        struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_sec += wait / 1000; ts.tv_nsec += (wait % 1000) * 1000000; if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
        pthread_cond_timedwait(&cv, &mu, &ts);
    }
    return NULL;
}

void sntp_start(void)
{
    char p[300], v[260] = ""; FILE *f; pthread_condattr_t ca; pthread_t t;
    snprintf(p, sizeof p, "%s/ntp_server", state_dir());
    /* opened without waiting and only if it is a plain file (a FIFO there would hold the start: as plugin_store.c's) */
    int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC); struct stat sb;
    if (fd >= 0 && !fstat(fd, &sb) && S_ISREG(sb.st_mode) && (f = fdopen(fd, "r"))) { fd = -1; if (fgets(v, sizeof v, f)) v[strcspn(v, "\r\n")] = 0; fclose(f); }
    if (fd >= 0) close(fd);
    if (v[0] && !name_ok(v)) { fprintf(stderr, "time: %s does not name a server, the default stands\n", p); v[0] = 0; }
    pthread_condattr_init(&ca); pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &ca); pthread_condattr_destroy(&ca);
    pthread_mutex_lock(&mu);
    snprintf(server, sizeof server, "%s", v);
    start_ms = mono_ms(); started = 1;
    pthread_mutex_unlock(&mu);
    if (pthread_create(&t, NULL, thread, NULL)) { fprintf(stderr, "time: no thread for NTP\n"); return; }
    pthread_detach(t);
}
