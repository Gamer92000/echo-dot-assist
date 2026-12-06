/*
 * Switching Wi-Fi networks from the settings page.  wpa_supplicant's control socket is for root and the wifi group, and
 * hassmic faces the network, so as with adb over Wi-Fi (adbwifi.c) it only asks: state/wifi-request, one line, which
 * root's watcher (main.sh ota_watch, every 2 s) hands to scripts/device/wifi.sh:
 *   scan <id>                          scan, then answer with the networks seen
 *   join <id> <ssid hex> <psk hex|->   switch to that network (- = open), and back if the Echo does not get on it
 *   address <id> auto                  the address by DHCP again (issue #191)
 *   address <id> fixed <ip> <prefix> <gateway> <dns> <dns2|->
 *                                      a fixed address on the network it is on: tried, kept only once a connection
 *                                      reached the Echo there within 2 minutes, else back to what it had
 * The answers are in a directory only root writes (HASSMIC_WIFI, /data/local/hassmic/wifi), as files the daemon reads:
 *   status   what wpa_supplicant says now (wpa_state, id, ssid, ip_address, freq; after each job and when the link comes up),
 *            and the mask, router and DNS servers the Echo has (netmask, gateway, dns: what the page offers to keep)
 *   scan     "id <id>", then wpa_cli scan_results lines: bssid, frequency, signal, flags, [country,] ssid (wpa_supplicant's escapes)
 *   result   the last switch: "<id> switching <hex>", "<id> ok <hex> <ip> <saved 1|0>", "<id> failed <hex> <why> <back ssid>"
 *   address  the fixed address, root's own record: "fixed <ip> <prefix> <gateway> <dns> <dns2|-> <ssid hex>" (the network
 *            it is for); none = DHCP
 *   address-result  the last address request: "<id> applying <ip|->", "<id> waiting <ip>" (on it, waiting to be
 *            reached), "<id> ok <ip>", "<id> failed <why> <ip now|->"
 *   lock/    exists while wifi.sh works: a scan, a switch, an address
 * The id ties an answer to its request: a random number, so that what an earlier run left is never taken for the answer.
 *
 * The password: the page sends it sealed with the browser's key (web.c unseal: the page is plain HTTP), and only the
 * PSK derived from it (PBKDF2-HMAC-SHA1 over the SSID, 4096 rounds, IEEE 802.11i) goes on to root and into
 * wpa_supplicant.conf.  The PSK opens the network as well as the password would, so the request file is 0600 and root
 * removes it as it reads it; but the password, which people use elsewhere too, never leaves this process.
 * WPA2-PSK and open networks only: WPA3-only (SAE), WEP and enterprise networks are shown, not offered.
 */
#include "wifi.h"
#include "logread.h"
#include "hash.h"
#include "ws.h"
#include "statefile.h"
#include "../third_party/monocypher.h"
#include <ctype.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ANSWER_SECS 15          /* the watcher looks every 2 s; a request not taken after this long: nobody is there */
#define MAX_NETS    48

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static time_t asked_at;         /* monotonic: when the request now waiting was written */

static const char *state_dir(void) { const char *e = getenv("HASSMIC_STATE"); return e ? e : "/data/local/hassmic/state"; }
static const char *out_dir(void) { const char *e = getenv("HASSMIC_WIFI"); return e ? e : "/data/local/hassmic/wifi"; }
static time_t mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec; }
static void req_path(char *p, size_t cap) { snprintf(p, cap, "%s/wifi-request", state_dir()); }
static int out_exists(const char *name) { char p[320]; snprintf(p, sizeof p, "%s/%s", out_dir(), name); return access(p, F_OK) == 0; }

static FILE *out_open(const char *name)
{
    char p[320];
    snprintf(p, sizeof p, "%s/%s", out_dir(), name);
    return fopen(p, "r");
}

/* JSON string body (no quotes) of N bytes */
static size_t jesc(char *out, size_t cap, const uint8_t *s, size_t n)
{
    size_t o = 0;
    for (size_t i = 0; i < n && o + 7 < cap; i++) {
        if (s[i] == '"' || s[i] == '\\') { out[o++] = '\\'; out[o++] = (char)s[i]; }
        else if (s[i] < 0x20 || s[i] == 0x7f) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", s[i]);
        else out[o++] = (char)s[i];
    }
    out[o] = 0;
    return o;
}
static void hexs(char *out, const uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", b[i]); out[2 * n] = 0; }
static int unhexs(uint8_t *out, size_t cap, const char *s)
{
    size_t n = strlen(s);
    if (n % 2 || n / 2 > cap) return -1;
    for (size_t i = 0; i < n / 2; i++) {
        unsigned v;
        if (!isxdigit((unsigned char)s[2 * i]) || !isxdigit((unsigned char)s[2 * i + 1]) || sscanf(s + 2 * i, "%2x", &v) != 1) return -1;
        out[i] = (uint8_t)v;
    }
    return (int)(n / 2);
}

/* An SSID as wpa_supplicant prints it (printf_encode: \\ \" \e \n \r \t \xHH), back to its bytes */
static size_t wpa_unescape(uint8_t *out, size_t cap, const char *s)
{
    size_t n = 0;
    while (*s && n < cap) {
        if (*s != '\\' || !s[1]) { out[n++] = (uint8_t)*s++; continue; }
        s++;
        switch (*s) {
        case 'n': out[n++] = '\n'; s++; break;
        case 'r': out[n++] = '\r'; s++; break;
        case 't': out[n++] = '\t'; s++; break;
        case 'e': out[n++] = 0x1b; s++; break;
        case 'x': {
            unsigned v;
            if (isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2]) && sscanf(s + 1, "%2x", &v) == 1) { out[n++] = (uint8_t)v; s += 3; }
            else out[n++] = (uint8_t)*s++;
            break;
        }
        default: out[n++] = (uint8_t)*s++;
        }
    }
    return n;
}

/* ---------------------------------------------------------------- the PSK */

static void hmac_sha1(const uint8_t *key, size_t kl, const uint8_t *m, size_t ml, uint8_t out[20])
{
    uint8_t k[64] = { 0 }, buf[64 + 64], ih[20];       /* m: at most the SSID and a block number, or a previous U */
    if (kl > 64) { sha1(key, kl, k); kl = 20; } else memcpy(k, key, kl);
    for (int i = 0; i < 64; i++) buf[i] = k[i] ^ 0x36;
    memcpy(buf + 64, m, ml); sha1(buf, 64 + ml, ih);
    for (int i = 0; i < 64; i++) buf[i] = k[i] ^ 0x5c;
    memcpy(buf + 64, ih, 20); sha1(buf, 84, out);
    crypto_wipe(k, sizeof k); crypto_wipe(buf, sizeof buf);
}

/* IEEE 802.11i: PSK = PBKDF2-HMAC-SHA1(passphrase, SSID, 4096, 32 bytes).  Some 16k SHA-1 blocks: tens of ms on the Echo */
static void wpa_psk(const char *pass, const uint8_t *ssid, size_t sl, uint8_t psk[32])
{
    uint8_t s[36], u[20], t[20];
    for (uint8_t blk = 1; blk <= 2; blk++) {
        memcpy(s, ssid, sl); s[sl] = 0; s[sl + 1] = 0; s[sl + 2] = 0; s[sl + 3] = blk;
        hmac_sha1((const uint8_t *)pass, strlen(pass), s, sl + 4, u); memcpy(t, u, 20);
        for (int i = 1; i < 4096; i++) { hmac_sha1((const uint8_t *)pass, strlen(pass), u, 20, u); for (int j = 0; j < 20; j++) t[j] ^= u[j]; }
        memcpy(psk + 20 * (blk - 1), t, blk == 1 ? 20 : 12);
    }
    crypto_wipe(u, sizeof u); crypto_wipe(t, sizeof t);
}

/* ---------------------------------------------------------------- requests */

struct result { unsigned id; char state[16], hex[72], ip[48], why[24], back[200]; int saved; };

static int read_result(struct result *r)
{
    char line[400]; FILE *f = out_open("result"); int k = 0;
    memset(r, 0, sizeof *r);
    if (!f) return -1;
    if (!fgets(line, sizeof line, f)) { fclose(f); return -1; }
    fclose(f);
    line[strcspn(line, "\r\n")] = 0;
    if (sscanf(line, "%u %15s %71s %n", &r->id, r->state, r->hex, &k) < 3) return -1;
    if (!strcmp(r->state, "ok")) sscanf(line + k, "%47s %d", r->ip, &r->saved);
    else if (!strcmp(r->state, "failed")) { int b = 0; sscanf(line + k, "%23s %n", r->why, &b); if (b) snprintf(r->back, sizeof r->back, "%s", line + k + b); }
    if (!strcmp(r->state, "switching") && !out_exists("lock")) snprintf(r->state, sizeof r->state, "interrupted");   /* that run died (a reboot) */
    return 0;
}

/* address-result: "<id> <state> <ip|why> [<ip>]" */
struct aresult { unsigned id; char state[16], ip[20], why[16]; };

static int read_aresult(struct aresult *r)
{
    char line[200], a[24] = "", b[24] = ""; FILE *f = out_open("address-result");
    memset(r, 0, sizeof *r);
    if (!f) return -1;
    int ok = fgets(line, sizeof line, f) && sscanf(line, "%u %15s %23s %23s", &r->id, r->state, a, b) >= 3;
    fclose(f);
    if (!ok) return -1;
    if (!strcmp(r->state, "failed")) { snprintf(r->why, sizeof r->why, "%s", a); snprintf(r->ip, sizeof r->ip, "%s", strcmp(b, "-") ? b : ""); }
    else snprintf(r->ip, sizeof r->ip, "%s", strcmp(a, "-") ? a : "");
    if ((!strcmp(r->state, "applying") || !strcmp(r->state, "waiting")) && !out_exists("lock"))
        snprintf(r->state, sizeof r->state, "interrupted");              /* that run died (a reboot) */
    return 0;
}
static int addr_busy(void) { struct aresult a; return !read_aresult(&a) && (!strcmp(a.state, "applying") || !strcmp(a.state, "waiting")); }

/* the request waiting for root, if any: its kind and id */
static int pending(char kind[8], unsigned *id)
{
    char p[300], line[64]; FILE *f;
    req_path(p, sizeof p);
    if (!(f = fopen(p, "r"))) return 0;
    int ok = fgets(line, sizeof line, f) && sscanf(line, "%7s %u", kind, id) == 2;     /* the first two words: not the PSK */
    fclose(f); crypto_wipe(line, sizeof line);
    return ok;
}

/* mu held.  0 if a new request may go now; else -1 with the reason */
static int may_ask(const char *kind, unsigned *id, int *busy, char *err, size_t errsz)
{
    char k[8]; unsigned pid; struct result r;
    *busy = 1;
    if (pending(k, &pid)) {
        if (!strcmp(kind, "scan") && !strcmp(k, "scan")) { *id = pid; return 1; }           /* the same scan, asked twice */
        snprintf(err, errsz, "The Echo has not taken the last request yet: try again in a few seconds"); return -1;
    }
    if (out_exists("lock") && !read_result(&r) && !strcmp(r.state, "switching")) {
        snprintf(err, errsz, "The Echo is switching networks right now"); return -1;
    }
    if (out_exists("lock") && addr_busy()) { snprintf(err, errsz, "The Echo is changing its address right now"); return -1; }
    *busy = 0;
    return 0;
}

static int write_req(const char *line, char *err, size_t errsz)
{
    char p[300];
    req_path(p, sizeof p);
    if (statefile_write(p, 0600, line, strlen(line))) { snprintf(err, errsz, "cannot write the request for root"); fprintf(stderr, "wifi: cannot write %s\n", p); return -1; }
    asked_at = mono();
    return 0;
}

static unsigned new_id(void) { unsigned v; ws_random(&v, sizeof v); return (v & 0x7fffffff) | 1; }

int wifi_scan(unsigned *id, int *busy, char *err, size_t errsz)
{
    char line[40]; int r;
    pthread_mutex_lock(&mu);
    if ((r = may_ask("scan", id, busy, err, errsz))) { pthread_mutex_unlock(&mu); return r > 0 ? 0 : -1; }
    *id = new_id();
    snprintf(line, sizeof line, "scan %u\n", *id);
    r = write_req(line, err, errsz);
    pthread_mutex_unlock(&mu);
    return r;
}

int wifi_join(const uint8_t *ssid, size_t n, const char *pass, unsigned *id, int *busy, char *err, size_t errsz)
{
    char line[200], sh[65], ph[65], name[140]; uint8_t psk[32]; size_t pl = strlen(pass); int r;
    *busy = 0;
    if (!n || n > 32) { snprintf(err, errsz, "A network name has 1 to 32 bytes"); return -1; }
    if (pl == 64 && strspn(pass, "0123456789abcdefABCDEF") == 64) {                     /* the PSK itself */
        for (int i = 0; i < 64; i++) ph[i] = (char)tolower((unsigned char)pass[i]);
        ph[64] = 0;
    } else if (pl) {
        if (pl < 8 || pl > 63) { snprintf(err, errsz, "A Wi-Fi password has 8 to 63 characters"); return -1; }
        for (size_t i = 0; i < pl; i++) if ((unsigned char)pass[i] < 0x20 || (unsigned char)pass[i] > 0x7e) {
            snprintf(err, errsz, "A Wi-Fi password has only the characters of an English keyboard (ASCII)"); return -1; }
        wpa_psk(pass, ssid, n, psk); hexs(ph, psk, 32); crypto_wipe(psk, sizeof psk);
    } else snprintf(ph, sizeof ph, "-");
    hexs(sh, ssid, n);
    pthread_mutex_lock(&mu);
    if (may_ask("join", id, busy, err, errsz)) { pthread_mutex_unlock(&mu); crypto_wipe(ph, sizeof ph); return -1; }
    *id = new_id();
    snprintf(line, sizeof line, "join %u %s %s\n", *id, sh, ph);
    r = write_req(line, err, errsz);
    pthread_mutex_unlock(&mu);
    crypto_wipe(line, sizeof line); crypto_wipe(ph, sizeof ph);
    jesc(name, sizeof name, ssid, n);
    if (!r) log_private("wifi: asked root to switch to \"%s\" (%s)", name, pl ? "with a password" : "open");
    return r;
}

/* ---------------------------------------------------------------- a fixed address (issue #191) */

/* a.b.c.d, decimal, no leading zeros (root's quad() takes nothing else either); its value in *v */
static int quad(const char *s, uint32_t *v)
{
    uint32_t x = 0;
    for (int i = 0; i < 4; i++) {
        const char *b = s; unsigned o = 0;
        while (*s >= '0' && *s <= '9' && s - b < 3) o = o * 10 + (unsigned)(*s++ - '0');
        if (s == b || o > 255 || (s - b > 1 && *b == '0')) return -1;
        x = x << 8 | o;
        if (i < 3 && *s++ != '.') return -1;
    }
    if (*s) return -1;
    *v = x;
    return 0;
}
/* an address a host may have: not 0/8, loopback, multicast or above */
static int unicast(uint32_t a) { return (a >> 24) != 0 && (a >> 24) != 127 && (a >> 24) < 224; }

/* SPEC: "auto", or "fixed <ip> <prefix> <gateway> <dns> <dns2|->".  The checks root makes again (wifi.sh fixed_ok),
 * here with words for the page */
static int addr_check(const char *spec, char *line, size_t cap, char *err, size_t errsz)
{
    char w[7][24]; int n = 0; uint32_t ip, gw, d1, d2 = 0;
    for (const char *p = spec; n < 7 && *p;) {
        while (*p == ' ') p++;
        size_t k = strcspn(p, " ");
        if (!k) break;
        if (k >= sizeof w[0]) { snprintf(err, errsz, "bad request"); return -1; }
        memcpy(w[n], p, k); w[n++][k] = 0; p += k;
    }
    if (n == 1 && !strcmp(w[0], "auto")) { snprintf(line, cap, "auto"); return 0; }
    if (n != 6 || strcmp(w[0], "fixed")) { snprintf(err, errsz, "bad request"); return -1; }
    char *e; long pre = strtol(w[2], &e, 10);
    if (quad(w[1], &ip) || !unicast(ip)) { snprintf(err, errsz, "The address is not one a device can have (four numbers 0 to 255, as 192.168.1.50)"); return -1; }
    if (*e || e == w[2] || pre < 8 || pre > 30) { snprintf(err, errsz, "The subnet mask is not one of a home network (255.0.0.0 to 255.255.255.252)"); return -1; }
    if (quad(w[3], &gw) || !unicast(gw)) { snprintf(err, errsz, "The router's address is not one a device can have"); return -1; }
    if (quad(w[4], &d1) || !unicast(d1) || (strcmp(w[5], "-") && (quad(w[5], &d2) || !unicast(d2)))) {
        snprintf(err, errsz, "A DNS server's address is not one a device can have"); return -1; }
    uint32_t m = 0xffffffffu << (32 - pre), host = ~m;
    if ((ip & m) != (gw & m)) { snprintf(err, errsz, "The router is not in the Echo's network: with that subnet mask the two addresses must begin alike"); return -1; }
    if (ip == gw) { snprintf(err, errsz, "That is the router's own address"); return -1; }
    if (!(ip & host) || (ip & host) == host) { snprintf(err, errsz, "That address is the network's own (the first or the last of it): no device can have it"); return -1; }
    if (!(gw & host) || (gw & host) == host) { snprintf(err, errsz, "The router's address is the network's own (the first or the last of it)"); return -1; }
    snprintf(line, cap, "fixed %s %ld %s %s %s", w[1], pre, w[3], w[4], w[5]);
    return 0;
}

int wifi_address(const char *spec, unsigned *id, int *busy, char *err, size_t errsz)
{
    char line[160], req[200]; int r;
    *busy = 0;
    if (addr_check(spec, line, sizeof line, err, errsz)) return -1;
    pthread_mutex_lock(&mu);
    if (may_ask("address", id, busy, err, errsz)) { pthread_mutex_unlock(&mu); return -1; }
    *id = new_id();
    snprintf(req, sizeof req, "address %u %s\n", *id, line);
    r = write_req(req, err, errsz);
    pthread_mutex_unlock(&mu);
    if (!r) fprintf(stderr, "wifi: asked root for %s\n", !strcmp(line, "auto") ? "an address by DHCP" : "a fixed address");
    return r;
}

/* ---------------------------------------------------------------- answers */

/* root's record of the fixed address, if it is for the network of SSID hex H */
static int fixed_for(const char *hx)
{
    char line[300], sh[80]; FILE *f = out_open("address");
    int ok = f && fgets(line, sizeof line, f) && sscanf(line, "fixed %*s %*s %*s %*s %*s %79s", sh) == 1 && !strcasecmp(sh, hx);
    if (f) fclose(f);
    return ok;
}

static size_t current(char *o, size_t cap, int full)
{
    char line[300], st[32] = "", ip[48] = "", e[140], mask[20] = "", gw[20] = "", dns[64] = ""; uint8_t ssid[32]; size_t sl = 0; int have = 0;
    FILE *f = out_open("status");
    if (!f) return (size_t)snprintf(o, cap, "null");
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "wpa_state=", 10)) snprintf(st, sizeof st, "%.31s", line + 10);
        else if (!strncmp(line, "ssid=", 5)) { sl = wpa_unescape(ssid, sizeof ssid, line + 5); have = 1; }
        else if (!strncmp(line, "ip_address=", 11)) snprintf(ip, sizeof ip, "%.47s", line + 11);
        else if (!strncmp(line, "netmask=", 8)) snprintf(mask, sizeof mask, "%.19s", line + 8);
        else if (!strncmp(line, "gateway=", 8)) snprintf(gw, sizeof gw, "%.19s", line + 8);
        else if (!strncmp(line, "dns=", 4)) snprintf(dns, sizeof dns, "%.63s", line + 4);
    }
    fclose(f);
    if (!have || strcmp(st, "COMPLETED")) return (size_t)snprintf(o, cap, full ? "{\"state\":\"%s\"}" : "null", st);
    jesc(e, sizeof e, ssid, sl);
    char h[65], dl[96] = ""; size_t dn = 0; uint32_t v;
    hexs(h, ssid, sl);
    if (!full) return (size_t)snprintf(o, cap, "{\"ssid\":\"%s\",\"ip\":\"%s\",\"fixed\":%s}", e, ip, fixed_for(h) ? "true" : "false");
    if (quad(mask, &v)) mask[0] = 0;                    /* root's words, but only addresses go into the JSON */
    if (quad(gw, &v)) gw[0] = 0;
    for (char *t = strtok(dns, " "); t && dn + 20 < sizeof dl; t = strtok(NULL, " "))
        if (!quad(t, &v)) dn += (size_t)snprintf(dl + dn, sizeof dl - dn, "%s\"%s\"", dn ? "," : "", t);
    return (size_t)snprintf(o, cap, "{\"ssid\":\"%s\",\"hex\":\"%s\",\"state\":\"%s\",\"ip\":\"%s\",\"netmask\":\"%s\",\"gateway\":\"%s\",\"dns\":[%s]}",
                            e, h, st, ip, mask, gw, dl);
}

/* ---------------------------------------------------------------- roaming (issue #234) */

/* a BSSID as wpa_supplicant prints it: six pairs of lower-case hex digits */
static int bssid_ok(const char *s)
{
    for (int i = 0; i < 17; i++) if (i % 3 == 2 ? s[i] != ':' : !isxdigit((unsigned char)s[i]) || isupper((unsigned char)s[i])) return 0;
    return s[17] == 0;
}

/* The signal now, from /proc/net/wireless (anyone may read it): the interface's level in dBm, which the MediaTek drivers
 * give as an unsigned byte (199. = -57; the Dot 2, 2026-11-25), others signed.  0 when there is none */
static int signal_now(void)
{
    const char *p = getenv("HASSMIC_PROC_WIRELESS");          /* tests */
    char line[200], ifn[24]; float link, level; unsigned st;
    FILE *f = fopen(p ? p : "/proc/net/wireless", "r");
    if (!f) return 0;
    int dbm = 0;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, " %23[^:]: %x %f %f", ifn, &st, &link, &level) == 4 && !strcmp(ifn, "wlan0")) {
            int v = (int)level;
            if (v > 63) v -= 256;
            if (v < 0 && v > -128) dbm = v;
            break;
        }
    fclose(f);
    return dbm;
}

/* root's record (scripts/device/roam.sh): "ap <bssid> <freq> <since>", then "moved <epoch> <how> <from> <freq> <dBm>
 * <to> <freq> <dBm> <ms|->" lines, newest last.  Only what reads as that goes into the JSON */
static size_t roam_json(char *o, size_t cap)
{
    char line[200], b[24], tb[24], how[8], ms[12]; long long at; int fq, tf, fs, ts; size_t n = 0, moves = 0;
    FILE *f = out_open("roam");
    if (!f) return (size_t)snprintf(o, cap, ",\"ap\":null,\"moves\":[]");
#define PUT(...) do { if (n < cap) n += (size_t)snprintf(o + n, cap - n, __VA_ARGS__); } while (0)
    PUT(",\"ap\":");
    if (fgets(line, sizeof line, f) && sscanf(line, "ap %23s %d %lld", b, &fq, &at) == 3 && bssid_ok(b) && fq > 2000 && fq < 8000) {
        int sig = signal_now();
        PUT("{\"bssid\":\"%s\",\"freq\":%d,\"since\":%lld", b, fq, at);
        if (sig) PUT(",\"signal\":%d", sig);
        PUT("}");
    } else PUT("null");
    PUT(",\"moves\":[");
    while (n < cap && fgets(line, sizeof line, f))
        if (sscanf(line, "moved %lld %7s %23s %d %d %23s %d %d %11s", &at, how, b, &fq, &fs, tb, &tf, &ts, ms) == 9 && bssid_ok(b) && bssid_ok(tb)
            && (!strcmp(how, "roam") || !strcmp(how, "ap") || !strcmp(how, "self")) && fs > -128 && fs < 0 && ts > -128 && ts < 0)
            PUT("%s{\"at\":%lld,\"how\":\"%s\",\"from\":\"%s\",\"from_freq\":%d,\"from_signal\":%d,"
                                  "\"to\":\"%s\",\"to_freq\":%d,\"to_signal\":%d,\"ms\":%d}", moves++ ? "," : "", at, how, b, fq, fs, tb, tf, ts,
                                  strcmp(ms, "-") ? atoi(ms) : -1);
    fclose(f);
    PUT("]");
#undef PUT
    return n;
}

size_t wifi_current_json(char *out, size_t cap)
{
    size_t n = current(out, cap, 0);
    /* on a network: the access point and the last moves between those of the network, closing the object current() made */
    if (n < cap && n > 1 && out[n - 1] == '}') { n--; n += roam_json(out + n, cap - n); if (n < cap) n += (size_t)snprintf(out + n, cap - n, "}"); }
    return n < cap ? n : cap - 1;
}


/* what the network asks of a client, from wpa_supplicant's flags: [WPA2-PSK-CCMP][ESS], [RSN-SAE-CCMP], [WEP], ... */
static const char *security(const char *fl)
{
    if (strstr(fl, "PSK")) return "psk";                /* WPA2 (or WPA2 and WPA3 side by side, "PSK+SAE") */
    if (strstr(fl, "SAE")) return "sae";                /* WPA3 only: wpa_supplicant here takes a PSK network */
    if (strstr(fl, "EAP")) return "eap";
    if (strstr(fl, "WEP")) return "wep";
    if (strstr(fl, "OWE")) return "owe";
    return "open";
}

/* The last scan's networks, one per name (the strongest access point speaks for it), strongest first: their number,
 * -1 if there is no scan.  *sid: the scan's id */
static int scan_read(struct wifi_net *nets, int max, unsigned *sid)
{
    char line[400]; int k = 0; FILE *f = out_open("scan");
    *sid = 0;
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        /* bssid, frequency, signal, flags, then the SSID as the LAST field: the Dot 5's wpa_supplicant prints a
         * country_code column ("US ") before it (issue #252: every name picked there was "US \tname").  The SSID
         * itself never holds a tab: wpa_cli writes one as \t, and so does wifictl.dex (the Android models) */
        char *fld[8], *s = line; int i;
        line[strcspn(line, "\r\n")] = 0;
        if (sscanf(line, "id %u", sid) == 1) continue;
        for (i = 0; i < 8 && s; i++) { fld[i] = s; s = strchr(s, '\t'); if (s) *s++ = 0; }
        if (i < 5 || s) continue;
        struct wifi_net x = { .signal = atoi(fld[2]), .sec = security(fld[3]) };
        int freq = atoi(fld[1]);
        x.n = wpa_unescape(x.ssid, sizeof x.ssid, fld[i - 1]);
        if (!x.n || !x.ssid[0]) continue;                /* hidden: no name to show (typed by hand instead) */
        int j;
        for (j = 0; j < k && (nets[j].n != x.n || memcmp(nets[j].ssid, x.ssid, x.n)); j++) ;
        if (j == k) { if (k == max) continue; nets[k++] = x; }
        else if (x.signal > nets[j].signal) { nets[j].signal = x.signal; nets[j].sec = x.sec; }     /* the strongest access point speaks */
        if (freq >= 4900) nets[j].b5 = 1; else nets[j].b24 = 1;
    }
    fclose(f);
    for (int a = 1; a < k; a++) for (int b = a; b > 0 && nets[b].signal > nets[b - 1].signal; b--) { struct wifi_net t = nets[b]; nets[b] = nets[b - 1]; nets[b - 1] = t; }
    return k;
}

int wifi_seen(const uint8_t *ssid, size_t n)
{
    unsigned sid; struct wifi_net *nets = calloc(MAX_NETS, sizeof *nets); int k, seen = 0;
    if (!nets || (k = scan_read(nets, MAX_NETS, &sid)) < 0) { free(nets); return -1; }
    for (int i = 0; i < k && !seen; i++) seen = nets[i].n == n && !memcmp(nets[i].ssid, ssid, n);
    free(nets);
    return seen;
}

int wifi_scan_result(unsigned id, struct wifi_net *nets, int max)
{
    unsigned sid; int k = scan_read(nets, max, &sid);
    return k < 0 || sid != id ? -1 : k;
}

static size_t scan_json(char *o, size_t cap)
{
    unsigned sid; size_t n; struct wifi_net *nets = calloc(MAX_NETS, sizeof *nets); int k;
    if (!nets || (k = scan_read(nets, MAX_NETS, &sid)) < 0) { free(nets); return (size_t)snprintf(o, cap, "null"); }
    n = (size_t)snprintf(o, cap, "{\"id\":%u,\"networks\":[", sid);
    for (int j = 0; j < k && n + 300 < cap; j++) {
        char e[140], h[65];
        jesc(e, sizeof e, nets[j].ssid, nets[j].n); hexs(h, nets[j].ssid, nets[j].n);
        n += (size_t)snprintf(o + n, cap - n, "%s{\"ssid\":\"%s\",\"hex\":\"%s\",\"signal\":%d,\"band\":\"%s\",\"sec\":\"%s\"}", j ? "," : "", e, h,
                              nets[j].signal, nets[j].b24 && nets[j].b5 ? "both" : nets[j].b5 ? "5" : "2.4", nets[j].sec);
    }
    free(nets);
    return n + (size_t)snprintf(o + n, cap - n, "]}");
}

int wifi_join_result(unsigned id, char *ip, size_t cap, char *why, size_t wcap)
{
    struct result r;
    if (read_result(&r) || r.id != id) {                /* not taken yet, or root's watcher is not there */
        char kind[8]; unsigned pid; int waiting;
        pthread_mutex_lock(&mu); waiting = pending(kind, &pid) && pid == id && mono() - asked_at <= ANSWER_SECS + 5; pthread_mutex_unlock(&mu);
        if (waiting || out_exists("lock")) return 0;    /* waits, or taken: wifi.sh writes "switching" first thing */
        snprintf(why, wcap, "unanswered");
        return -1;
    }
    if (!strcmp(r.state, "switching")) return 0;
    if (!strcmp(r.state, "ok")) { snprintf(ip, cap, "%s", r.ip); return 1; }
    snprintf(why, wcap, "%s", r.why[0] ? r.why : r.state);
    return -1;
}

/* root's words that go into the JSON as they are: an address, or a reason of letters */
static const char *ip_or_empty(const char *s)
{
    uint32_t v;
    if (!quad(s, &v)) return s;
    for (const char *p = s; *p; p++) if (*p < 'a' || *p > 'z') return "";
    return s;
}

/* {"mode":"auto"}, or {"mode":"fixed","ip","prefix","gateway","dns":[..],"ssid","here"}: root's record; "here" when
 * it is for the network the Echo is on now */
static size_t address_json(char *o, size_t cap)
{
    char line[300], ip[20], gw[20], d1[20], d2[20], sh[80], st[400], cur[65] = "", e[140]; int pre; uint32_t v;
    FILE *f = out_open("address");
    int ok = f && fgets(line, sizeof line, f) && sscanf(line, "fixed %19s %d %19s %19s %19s %79s", ip, &pre, gw, d1, d2, sh) == 6
             && !quad(ip, &v) && !quad(gw, &v) && !quad(d1, &v) && (!strcmp(d2, "-") || !quad(d2, &v)) && pre >= 8 && pre <= 30;
    if (f) fclose(f);
    if (!ok) return (size_t)snprintf(o, cap, "{\"mode\":\"auto\"}");
    uint8_t b[32]; int sl = unhexs(b, sizeof b, sh);
    jesc(e, sizeof e, b, sl > 0 ? (size_t)sl : 0);
    /* the network it is on: status's "hex" */
    current(st, sizeof st, 1);
    char *h = strstr(st, "\"hex\":\"");
    if (h) { h += 7; size_t l = strcspn(h, "\""); if (l < sizeof cur) { memcpy(cur, h, l); cur[l] = 0; } }
    return (size_t)snprintf(o, cap, "{\"mode\":\"fixed\",\"ip\":\"%s\",\"prefix\":%d,\"gateway\":\"%s\",\"dns\":[\"%s\"%s%s%s],\"ssid\":\"%s\",\"here\":%s}",
                            ip, pre, gw, d1, strcmp(d2, "-") ? ",\"" : "", strcmp(d2, "-") ? d2 : "", strcmp(d2, "-") ? "\"" : "", e,
                            cur[0] && fixed_for(cur) ? "true" : "false");
}

size_t wifi_status_json(char *o, size_t cap)
{
    size_t n = 0; char kind[8]; unsigned pid; struct result r;
    pthread_mutex_lock(&mu);
    int busy = out_exists("lock"), waiting = pending(kind, &pid), stale = waiting && !busy && mono() - asked_at > ANSWER_SECS;
    pthread_mutex_unlock(&mu);
    if (stale) fprintf(stderr, "wifi: root has not taken the request (is the hassmic_fw service running?)\n");
    n += (size_t)snprintf(o + n, cap - n, "{\"current\":");
    if (n < cap) n += current(o + n, cap - n, 1);
    if (n < cap) n += (size_t)snprintf(o + n, cap - n, ",\"busy\":%s,\"pending\":", busy ? "true" : "false");
    if (n < cap) n += waiting ? (size_t)snprintf(o + n, cap - n, "{\"kind\":\"%s\",\"id\":%u,\"stale\":%s}", kind, pid, stale ? "true" : "false")
                              : (size_t)snprintf(o + n, cap - n, "null");
    if (n < cap) n += (size_t)snprintf(o + n, cap - n, ",\"scan\":");
    if (n < cap) n += scan_json(o + n, cap - n);
    if (n < cap) n += (size_t)snprintf(o + n, cap - n, ",\"result\":");
    if (n < cap) {
        if (read_result(&r)) n += (size_t)snprintf(o + n, cap - n, "null");
        else {
            uint8_t b[32], bb[32]; char e[140], be[400]; int sl = unhexs(b, sizeof b, r.hex);
            jesc(e, sizeof e, b, sl > 0 ? (size_t)sl : 0);
            jesc(be, sizeof be, bb, wpa_unescape(bb, sizeof bb, r.back));
            n += (size_t)snprintf(o + n, cap - n, "{\"id\":%u,\"state\":\"%s\",\"ssid\":\"%s\",\"hex\":\"%s\",\"ip\":\"%s\",\"saved\":%s,\"reason\":\"%s\",\"back\":\"%s\"}",
                                  r.id, r.state, e, r.hex, r.ip, r.saved ? "true" : "false", r.why, be);
        }
    }
    if (n < cap) n += (size_t)snprintf(o + n, cap - n, ",\"address\":");
    if (n < cap) n += address_json(o + n, cap - n);
    struct aresult a;
    if (n < cap) n += read_aresult(&a) ? (size_t)snprintf(o + n, cap - n, ",\"address_result\":null")
        : (size_t)snprintf(o + n, cap - n, ",\"address_result\":{\"id\":%u,\"state\":\"%s\",\"ip\":\"%s\",\"reason\":\"%s\"}",
                           a.id, a.state, ip_or_empty(a.ip), ip_or_empty(a.why));
    if (n < cap) n += (size_t)snprintf(o + n, cap - n, "}");
    return n < cap ? n : cap - 1;
}
