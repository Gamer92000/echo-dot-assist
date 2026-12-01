/* apkget.c apkget_cert_ok against hand-made APKs: the APK Signing Block before an empty central directory and its end
 * record, a v2 block (and v3 where asked) with signers made of a certificate of ours.  What Android would take from
 * another signer, or read where this does not, is refused (scripts/lib/apkcert.py's rules) */
#include "apkget.h"
#include "mbedtls/sha256.h"
#include <assert.h>
#include <stdio.h>
void screen_line(const char *l);
void screen_line(const char *l) { (void)l; }      /* (apps.c tells the screen UI to list the apps again) */
void appcfg_forget(const char *pkg);
void appcfg_forget(const char *pkg) { (void)pkg; }   /* (and an app removed has its settings deleted) */
#include <stdlib.h>
#include <string.h>

static unsigned char buf[1 << 16]; static size_t n;
static void u32(unsigned char *p, unsigned v) { for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> 8 * i); }
static void u64(unsigned char *p, unsigned long long v) { for (int i = 0; i < 8; i++) p[i] = (unsigned char)(v >> 8 * i); }
static size_t lp(unsigned char *o, const void *d, size_t k) { u32(o, (unsigned)k); memcpy(o + 4, d, k); return 4 + k; }

/* a block's value: one signer whose certificate is cert (v3: minSdk and maxSdk after the signed data) */
static size_t block(unsigned char *o, const char *cert, int v3)
{
    unsigned char certs[256], data[512], signer[1024], outer[1100]; size_t c = 0, d = 0, s = 0;
    c = lp(certs, cert, strlen(cert));
    unsigned char inner[300]; size_t ci = lp(inner, certs, c);          /* certificates: a sequence of them */
    d += lp(data, "", 0);                                              /* digests */
    memcpy(data + d, inner, ci); d += ci;
    d += lp(data + d, "", 0);                                          /* attributes */
    s += lp(signer, data, d);
    if (v3) { u32(signer + s, 24); u32(signer + s + 4, 0x7fffffff); s += 8; }
    s += lp(signer + s, "sig", 3); s += lp(signer + s, "key", 3);
    size_t on = lp(outer, signer, s);
    return lp(o, outer, on);
}

/* the APK: [signing block][central directory: empty][end record] */
static void apk(const char *v2cert, const char *v3cert, int comment)
{
    unsigned char pairs[4096]; size_t p = 0;
    if (v2cert) { unsigned char v[2048]; size_t k = block(v, v2cert, 0); u64(pairs + p, k + 4); u32(pairs + p + 8, 0x7109871a); memcpy(pairs + p + 12, v, k); p += 12 + k; }
    if (v3cert) { unsigned char v[2048]; size_t k = block(v, v3cert, 1); u64(pairs + p, k + 4); u32(pairs + p + 8, 0xf05368c0); memcpy(pairs + p + 12, v, k); p += 12 + k; }
    n = 0;
    memcpy(buf, "PK\3\4junk", 8); n = 8;                               /* (an entry's bytes, never looked at) */
    unsigned long long size = p + 24;                                   /* the pairs, the size again, the magic */
    u64(buf + n, size); n += 8; memcpy(buf + n, pairs, p); n += p; u64(buf + n, size); n += 8;
    memcpy(buf + n, "APK Sig Block 42", 16); n += 16;
    size_t cd = n;
    memset(buf + n, 0, 22); memcpy(buf + n, "PK\5\6", 4); u32(buf + n + 12, 0); u32(buf + n + 16, (unsigned)cd);
    if (comment) { buf[n + 20] = 2; n += 22; memcpy(buf + n, "hi", 2); n += 2; } else n += 22;
}

static int check(const char *pinned, char *why)
{
    unsigned char pin[32]; mbedtls_sha256((const unsigned char *)pinned, strlen(pinned), pin, 0);
    FILE *f = fopen("build/apkget_test.apk", "wb"); fwrite(buf, 1, n, f); fclose(f);
    return apkget_cert_ok("build/apkget_test.apk", pin, why, 200);
}

int main(void)
{
    char why[200];
    apk("ours", NULL, 0); assert(check("ours", why) == 0);
    apk("ours", "ours", 0); assert(check("ours", why) == 0);
    apk("theirs", NULL, 0); assert(check("ours", why) == -1 && strstr(why, "not the certificate pinned"));
    apk("ours", "theirs", 0); assert(check("ours", why) == -1 && strstr(why, "v3 signed"));
    apk(NULL, "ours", 0); assert(check("ours", why) == -1 && strstr(why, "no v2"));
    apk("ours", NULL, 1); assert(check("ours", why) == -1 && strstr(why, "does not end with its directory"));
    apk("ours", NULL, 0); n -= 30; memmove(buf + n, buf + n + 30, 0); assert(check("ours", why) == -1);   /* cut short */
    apk("ours", NULL, 0); buf[n - 22 - 16] ^= 1; assert(check("ours", why) == -1 && strstr(why, "no APK Signing Block"));
    for (int i = 0; i < 2000; i++) {                                    /* bytes changed at random: never a crash */
        apk("ours", "ours", 0); size_t at = (size_t)rand() % n; buf[at] ^= (unsigned char)(1 + rand() % 255); check("ours", why);
    }
    printf("apkget: all ok\n");
    return 0;
}
