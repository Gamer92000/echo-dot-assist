/* Apps made for the Echo Show's screen, fetched and installed by the Echo (apkget.h): Echo-Wall (the home app made for
 * hassmic, kiosk.c's contract) and Kiosk Satellite.  scripts/kiosk-install.sh does the same from a PC; this is that
 * without a PC, from the settings page's Apps card.
 *
 * What is trusted and why.  The newest release, not a pinned one: both apps update themselves from there as soon as
 * they run, so a pinned file would only mean a build here per release of theirs.  The asset must be the one the app
 * publishes (its name, an address under its repository's releases, GitHub's SHA-256 of it in the same answer): that
 * catches a broken download and nothing more.  What is pinned is who signed it, the SHA-256 of the signing
 * certificate, read out of the APK's signature block before anything reaches Android (apkget_cert_ok, as
 * scripts/lib/apkcert.py does on the PC; root's kiosk_tick checks the installed app's certificate again, main.sh
 * KIOSK_CERT_DER, before it grants anything), and the home app gets a Home Assistant login.  Android then verifies the
 * signature over these bytes itself (v2 on Android 7.1, v3 then v2 on 9), and an update must carry the installed
 * app's key anyway.  A developer who changes keys on purpose needs a new pin here.
 *
 * The download goes straight into the Apps card's staging file (apps_chunk, piece by piece; a Kiosk Satellite APK is
 * ~100 MB, more than this process should hold), then apps_install hands it to root as a page's upload would be. */
#include "apkget.h"
#include "apps.h"
#include "http.h"
#include "json.h"
#include "update.h"
#include "../third_party/monocypher.h"
#include "mbedtls/sha256.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* each app: id, name, package, what it is (the page's line), its releases (owner/repo), how its asset is told apart
 * (an exact name, or a prefix and a suffix), and its signer's certificate (SHA-256, hex) */
struct known { struct apkget_app app; const char *repo, *exact, *prefix, *suffix, *cert; };
static const struct known known[] = {
    { { "echo-wall", "Echo-Wall", "io.github.nt_f.echowall",
        "Your Home Assistant as a wall of glass: rooms, tiles, your photos. Made for hassmic: as the home app it gets the Echo's login and draws the voice assistant, alarms and timers" },
      "Nt-f/Echo-Wall", "Echo-Wall.apk", NULL, NULL,
      "8970a3b224f119132fe2bce112cc2c86d6ae67c101e1bc27b320f25ec7468389" },      /* v1.1.1, 2026-11-29 */
    { { "kiosk-satellite", "Kiosk Satellite", "me.jxl.kiosk_satellite",
        "A Home Assistant dashboard kiosk with screensavers (clock, weather, photos), set up from Echo Local" },
      "jxlarrea/kiosk-satellite", NULL, "kiosk-satellite-", ".armeabi-v7a.apk",
      "2a77134ce11f65ba9d08bed669fdcb742a25633c5665a6135aeca30040b068fc" },      /* scripts/lib/kiosk.sh KIOSK_CERT, main.sh KIOSK_CERT_DER */
};
#define NKNOWN ((int)(sizeof known / sizeof *known))
const struct apkget_app *apkget_app(int i) { return i >= 0 && i < NKNOWN ? &known[i].app : NULL; }
const int apkget_napps = NKNOWN;

#define LIST_MAX (512 << 10)            /* GitHub's answer for one release */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int busy; char id[24], state[16], version[48], error[320]; int progress; } st = { .state = "idle" };

static void set(const char *state, const char *error)
{
    pthread_mutex_lock(&lock);
    snprintf(st.state, sizeof st.state, "%s", state);
    if (error) snprintf(st.error, sizeof st.error, "%s", error);
    pthread_mutex_unlock(&lock);
}

/* tests: HASSMIC_APKGET_API (instead of https://api.github.com), HASSMIC_APKGET_DL (instead of https://github.com) */
static const char *api_base(void) { const char *e = getenv("HASSMIC_APKGET_API"); return e ? e : "https://api.github.com"; }
static const char *dl_base(void) { const char *e = getenv("HASSMIC_APKGET_DL"); return e ? e : "https://github.com"; }

static int hexval(const char *h, uint8_t *out, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned v; if (sscanf(h + 2 * i, "%2x", &v) != 1) return -1; out[i] = (uint8_t)v;
    }
    return h[2 * n] ? -1 : 0;
}

/* ---------------------------------------------------------------- the signer (scripts/lib/apkcert.py's rules) */

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t le64(const uint8_t *p) { return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32; }

/* the length-prefixed piece at *at in [b, b+n): its start and length, *at after it; -1 cut short */
static int lp(const uint8_t *b, size_t n, size_t *at, const uint8_t **p, size_t *len)
{
    if (*at + 4 > n) return -1;
    uint32_t k = le32(b + *at);
    if (k > n - *at - 4) return -1;
    *p = b + *at + 4; *len = k; *at += 4 + k;
    return 0;
}

#define REFUSE(...) do { snprintf(why, cap, __VA_ARGS__); return -1; } while (0)

/* every certificate of every signer of one block, each to be want; the block read to its last byte */
static int block_certs(const uint8_t *v, size_t vn, int v2, const uint8_t want[32], char *why, size_t cap)
{
    const uint8_t *outer; size_t on, at = 0;
    if (lp(v, vn, &at, &outer, &on) || at != vn) REFUSE("bytes after the signers");
    size_t sat = 0; int signers = 0;
    while (sat < on) {
        const uint8_t *s, *data, *x; size_t sn, dn, xn, a = 0;
        if (lp(outer, on, &sat, &s, &sn)) REFUSE("cut short");
        signers++;
        if (lp(s, sn, &a, &data, &dn)) REFUSE("cut short");
        if (!v2) { if (a + 8 > sn) REFUSE("cut short"); a += 8; }        /* v3: minSdk, maxSdk */
        if (lp(s, sn, &a, &x, &xn) || lp(s, sn, &a, &x, &xn)) REFUSE("cut short");   /* signatures, public key */
        if (a != sn) REFUSE("bytes after a signer");
        size_t d = 0; const uint8_t *certs; size_t cn;
        if (lp(data, dn, &d, &x, &xn) || lp(data, dn, &d, &certs, &cn)) REFUSE("cut short");   /* digests, certificates */
        size_t c = 0; int n = 0;
        while (c < cn) {
            const uint8_t *cert; size_t certn; uint8_t h[32];
            if (lp(certs, cn, &c, &cert, &certn)) REFUSE("cut short");
            mbedtls_sha256(cert, certn, h, 0); n++;
            if (crypto_verify32(h, want)) {
                char hx[65]; for (int i = 0; i < 32; i++) sprintf(hx + 2 * i, "%02x", h[i]);
                REFUSE("%s signed by %.16s..., not the certificate pinned for it", v2 ? "v2" : "v3", hx);
            }
        }
        if (!n) REFUSE("a signer without a certificate");
    }
    if (!signers) REFUSE("no signer");
    return 0;
}

int apkget_cert_ok(const char *path, const uint8_t want[32], char *why, size_t cap)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) REFUSE("cannot read the APK");
    struct stat sb; uint8_t eocd[22], foot[24], z[4]; uint8_t *b = NULL; int r = -1;
    if (fstat(fd, &sb) || sb.st_size < 22) { snprintf(why, cap, "not a zip"); goto out; }
    off_t size = sb.st_size;
    /* the end of central directory record in the last 22 bytes and nowhere else (no zip comment: two readers could
     * take two records, and so two signing blocks); no zip64 */
    if (pread(fd, eocd, 22, size - 22) != 22 || memcmp(eocd, "PK\5\6", 4) || eocd[20] || eocd[21]) { snprintf(why, cap, "the zip does not end with its directory"); goto out; }
    if (size >= 42 && pread(fd, z, 4, size - 42) == 4 && !memcmp(z, "PK\6\7", 4)) { snprintf(why, cap, "zip64"); goto out; }
    uint32_t cdsize = le32(eocd + 12), cd = le32(eocd + 16);
    if ((off_t)cd + cdsize != size - 22) { snprintf(why, cap, "the directory is not where the zip says"); goto out; }
    if (cd < 32 || pread(fd, foot, 24, cd - 24) != 24 || memcmp(foot + 8, "APK Sig Block 42", 16)) { snprintf(why, cap, "no APK Signing Block"); goto out; }
    uint64_t n = le64(foot);
    if (n + 8 > cd || n < 24 || n > (64u << 20)) { snprintf(why, cap, "bad APK Signing Block"); goto out; }
    size_t bn = (size_t)n - 16;                         /* the size, then the pairs: not the size again and the magic */
    if (!(b = malloc(bn)) || pread(fd, b, bn, (off_t)(cd - n - 8)) != (ssize_t)bn || le64(b) != n) { snprintf(why, cap, "bad APK Signing Block"); goto out; }
    struct { uint32_t id; const uint8_t *v; size_t n; } seen[16]; int ns = 0, v2 = 0;
    size_t at = 8;
    while (at + 8 <= bn) {
        uint64_t k = le64(b + at);
        if (k < 4 || k > bn - at - 8) { snprintf(why, cap, "bad APK Signing Block"); goto out; }
        uint32_t id = le32(b + at + 8);
        for (int i = 0; i < ns; i++) if (seen[i].id == id) { snprintf(why, cap, "a block twice"); goto out; }
        if (ns == 16) { snprintf(why, cap, "bad APK Signing Block"); goto out; }
        seen[ns].id = id; seen[ns].v = b + at + 12; seen[ns].n = (size_t)k - 4; ns++;
        at += 8 + (size_t)k;
    }
    if (at != bn) { snprintf(why, cap, "bad APK Signing Block"); goto out; }
    for (int i = 0; i < ns; i++) {
        int is_v2 = seen[i].id == 0x7109871a, is_v3 = seen[i].id == 0xf05368c0 || seen[i].id == 0x1b93ad61;
        v2 |= is_v2;
        if ((is_v2 || is_v3) && block_certs(seen[i].v, seen[i].n, is_v2, want, why, cap)) goto out;
    }
    if (!v2) { snprintf(why, cap, "no v2 signature"); goto out; }
    r = 0;
out:
    free(b); close(fd);
    return r;
}

/* ---------------------------------------------------------------- the download */

struct dl { long off; int fail; long long total; mbedtls_sha256_context sha; crypto_blake2b_ctx b2; };

static int on_head(void *arg, int status, long long length)
{
    struct dl *d = arg;
    if (status != 200) { d->fail = status; return 1; }
    d->total = length;
    if (length > APPS_APK_MAX) { d->fail = 413; return 1; }
    return 0;
}

static int on_data(void *arg, const void *p, size_t n)
{
    struct dl *d = arg;
    if (apps_chunk(d->off, p, n)) { d->fail = -1; return 1; }       /* (too big, a page's upload meanwhile, disk full) */
    d->off += (long)n;
    mbedtls_sha256_update(&d->sha, p, n); crypto_blake2b_update(&d->b2, p, n);
    if (d->total > 0) { pthread_mutex_lock(&lock); st.progress = (int)(100 * d->off / d->total); pthread_mutex_unlock(&lock); }
    return 0;
}

static void *run(void *arg)
{
    const struct known *k = arg;
    char url[400], err[300], name[128] = "", dig[80] = "", asset[400] = "", tag[48] = "";
    unsigned char *list = NULL; size_t ln = 0; struct json j = { 0 };
    set("looking", "");
    snprintf(url, sizeof url, "%s/repos/%s/releases/latest", api_base(), k->repo);
    if (update_fetch(url, LIST_MAX, 20, NULL, &list, &ln, err, sizeof err)) { set("failed", err); goto done; }
    if (json_parse(&j, (const char *)list, ln) || json_type(&j, 0) != J_OBJ) { set("failed", "GitHub's answer is no release"); goto done; }
    json_str(&j, json_get(&j, 0, "tag_name"), tag, sizeof tag);
    int assets = json_get(&j, 0, "assets");
    if (json_type(&j, assets) == J_ARR) JSON_EACH(&j, assets, a) {
        char n[128] = "", d[80] = "", u[400] = "";
        json_str(&j, json_get(&j, a, "name"), n, sizeof n);
        size_t nl = strlen(n);
        int match = k->exact ? !strcmp(n, k->exact)
                  : !strncmp(n, k->prefix, strlen(k->prefix)) && nl > strlen(k->suffix) && !strcmp(n + nl - strlen(k->suffix), k->suffix);
        if (!match) continue;
        for (size_t i = 0; i < nl; i++) if (!strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._+-", n[i])) match = 0;
        if (!match) { set("failed", "an odd asset name in the release"); goto done; }
        json_str(&j, json_get(&j, a, "digest"), d, sizeof d);
        json_str(&j, json_get(&j, a, "browser_download_url"), u, sizeof u);
        snprintf(name, sizeof name, "%s", n); snprintf(dig, sizeof dig, "%s", d); snprintf(asset, sizeof asset, "%s", u);
        break;
    }
    if (!name[0]) { set("failed", "no APK for this Echo in the newest release"); goto done; }
    uint8_t want_sha[32], pin[32], got_sha[32], b2[32];
    if (strncmp(dig, "sha256:", 7) || hexval(dig + 7, want_sha, 32)) { set("failed", "GitHub lists no SHA-256 for the APK"); goto done; }
    char prefix[200]; snprintf(prefix, sizeof prefix, "%s/%s/releases/download/", dl_base(), k->repo);
    if (strncmp(asset, prefix, strlen(prefix)) || strpbrk(asset + strlen(prefix), " \"'<>\\")) { set("failed", "the APK is not at the address its repository's releases have"); goto done; }
    pthread_mutex_lock(&lock); snprintf(st.version, sizeof st.version, "%s", tag); st.progress = 0; pthread_mutex_unlock(&lock);
    set("downloading", "");
    fprintf(stderr, "apps: %s %s from GitHub\n", k->app.name, tag);
    struct dl d = { 0 };
    mbedtls_sha256_init(&d.sha); mbedtls_sha256_starts(&d.sha, 0); crypto_blake2b_init(&d.b2, 32);
    struct http r = { .url = asset, .agent = "hassmic", .verify = 1, .redirects = 5, .redirect_https = 1,
                      .connect_s = 20, .total_s = 1800, .low_s = 60, .low_bytes = 1024, .head = on_head, .data = on_data, .arg = &d };
    int rc = http_run(&r, err, sizeof err);
    mbedtls_sha256_finish(&d.sha, got_sha); mbedtls_sha256_free(&d.sha); crypto_blake2b_final(&d.b2, b2);
    if (d.fail == -1) { set("failed", "the APK could not be staged (another upload meanwhile, or the Echo is full)"); goto done; }
    if (d.fail) { char e[80]; snprintf(e, sizeof e, "GitHub answered %d for the APK", d.fail); set("failed", e); goto done; }
    if (rc || d.off <= 0) { set("failed", err[0] ? err : "the download ended early"); goto done; }
    if (crypto_verify32(got_sha, want_sha)) { set("failed", "the APK is not what GitHub lists (its SHA-256 differs)"); goto done; }
    set("checking", "");
    char sp[300], why[200]; const char *e = getenv("HASSMIC_STATE");
    snprintf(sp, sizeof sp, "%s/apps-staged.apk", e ? e : "/data/local/hassmic/state");
    /* HASSMIC_APKGET_PIN (tests): the pin in place of the app's, for a stand-in APK whose certificate is the test's */
    const char *tp = getenv("HASSMIC_APKGET_PIN");
    if (hexval(tp && strlen(tp) == 64 ? tp : k->cert, pin, 32)) { set("failed", "no pin"); goto done; }
    if (apkget_cert_ok(sp, pin, why, sizeof why)) {
        char m[260]; snprintf(m, sizeof m, "refused: %s", why); set("failed", m);
        fprintf(stderr, "apps: %s %s refused: %s\n", k->app.name, tag, why);
        goto done;
    }
    char hex[65]; for (int i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", b2[i]);
    int ir = apps_install(d.off, hex);
    if (ir == -2) set("failed", "an install or removal is under way");
    else if (ir) set("failed", "it could not be handed to the installer");
    else { set("installing", ""); fprintf(stderr, "apps: %s %s checked (its signer is the one pinned), handed to the installer\n", k->app.name, tag); }
done:
    json_free(&j); free(list);
    pthread_mutex_lock(&lock); st.busy = 0; pthread_mutex_unlock(&lock);
    return NULL;
}

int apkget_start(const char *id, char *err, size_t cap)
{
    const struct known *k = NULL;
    for (int i = 0; i < NKNOWN; i++) if (!strcmp(known[i].app.id, id)) k = &known[i];
    if (!k) { snprintf(err, cap, "no such app"); return -1; }
    pthread_mutex_lock(&lock);
    if (st.busy) { pthread_mutex_unlock(&lock); snprintf(err, cap, "already fetching %s", st.id); return -1; }
    st.busy = 1; snprintf(st.id, sizeof st.id, "%s", id); st.version[0] = 0; st.error[0] = 0; st.progress = 0;
    snprintf(st.state, sizeof st.state, "looking");
    pthread_mutex_unlock(&lock);
    pthread_t t;
    if (pthread_create(&t, NULL, run, (void *)k)) {
        pthread_mutex_lock(&lock); st.busy = 0; snprintf(st.state, sizeof st.state, "failed"); pthread_mutex_unlock(&lock);
        snprintf(err, cap, "no thread"); return -1;
    }
    pthread_detach(t);
    return 0;
}

size_t apkget_json(char *out, size_t cap)
{
    char e[420], v[100];
    pthread_mutex_lock(&lock);
    json_esc(e, sizeof e, st.error); json_esc(v, sizeof v, st.version);
    int n = snprintf(out, cap, "{\"state\":\"%s\",\"id\":\"%s\",\"version\":%s,\"progress\":%d,\"error\":%s}", st.state, st.id, v, st.progress, e);
    pthread_mutex_unlock(&lock);
    return n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
}
