/*
 * Media over HTTPS (issue #30).  Home Assistant builds the URLs of TTS replies, announcements and play_media with
 * get_url(): when it serves HTTPS itself (http: ssl_certificate), that prefers the external URL and never hands out a
 * plain http:// one. Both schemes go through http.c, with hassmic's own TLS for HTTPS (tls.c, mbedTLS: TLS 1.2 and 1.3).
 * HTTPS went through the firmware's libcurl until issue #236:
 * that one's BoringSSL (Android 7's) has no TLS 1.3, and a Home Assistant on the "Modern" SSL profile refused every
 * reply's audio.
 * A thread runs the transfer and writes the body into one end of a socketpair; the other end goes to the decoders, so
 * they read both schemes alike. Cancellation wakes a reader waiting for headers and also stops the network transfer.
 *
 * The certificate is checked by default (system CAs, and the name).  With HTTPS on, Home Assistant hands out no URL by
 * IP address (get_url: allow_ip false), so a public certificate passes as long as the Echo reaches that name; a
 * self-signed one does not. A configured media origin always uses its own CA, even with "https_verify" off.
 */
#include "logread.h"
#include "https.h"
#include "http.h"
#include "media_ca.h"
#include "tls.h"
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

static atomic_int verify = 1;
int https_verify(int set) { if (set >= 0) atomic_store(&verify, !!set); return atomic_load(&verify); }

/* ---------------------------------------------------------------- one transfer */

struct https_stream {
    pthread_mutex_t m; pthread_cond_t c;
    int state;                          /* 0 awaiting headers, 1 receiving the body, -1 failed or cancelled */
    int refs;                           /* the reader and the thread: the last one frees it */
    int wfd;                            /* our end of the socketpair */
    int code;                           /* a final answer that was not 200 */
    atomic_int stop;                    /* http_run checks this during its waits */
    long long length;                   /* published with state */
    atomic_int failed;                  /* published before the reader sees EOF */
    char url[HTTP_URL_MAX];
};

static void put(struct https_stream *x)
{
    pthread_mutex_lock(&x->m); int last = !--x->refs; pthread_mutex_unlock(&x->m);
    if (!last) return;
    pthread_mutex_destroy(&x->m); pthread_cond_destroy(&x->c);
    free(x);
}

/* The final response's head (redirects are followed before it) wakes the reader waiting for the body. */
static int on_head(void *arg, int status, long long length)
{
    struct https_stream *x = arg;
    pthread_mutex_lock(&x->m);
    int abort = x->state < 0 || status != 200;
    if (!abort) {
        x->length = length;
        x->state = 1;
        pthread_cond_signal(&x->c);
    } else if (x->state >= 0) x->code = status;
    pthread_mutex_unlock(&x->m);
    return abort;
}

static int on_data(void *arg, const void *d, size_t len)
{
    struct https_stream *x = arg; size_t off = 0;
    while (off < len) {                 /* blocks while the decoders hold back: the TTS queue is full */
        ssize_t w = send(x->wfd, (const char *)d + off, len - off, MSG_NOSIGNAL);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return 1;           /* the reader hung up (cancel, or it played what it wanted): stop */
        off += (size_t)w;
    }
    return 0;
}

int media_wait_s(void)
{
    const char *e = getenv("HASSMIC_MEDIA_WAIT"); int s = e ? atoi(e) : 0;
    return s > 0 ? s : 15;
}

static void *run(void *arg)
{
    struct https_stream *x = arg; char err[700];
    /* TTS may still be rendering. There is no total deadline for play_media. */
    int plain = !strncasecmp(x->url, "http://", 7);
    struct http r = { .url = x->url, .agent = "hassmic/" VERSION, .plain = plain, .redirects = plain ? 0 : 5,
                      .verify = https_verify(-1), .connect_s = plain ? 4 : 10, .low_s = media_wait_s(), .low_bytes = 1,
                      .stop = &x->stop, .head = on_head, .data = on_data, .arg = x };
    struct media_ca ca = { .crt = NULL };
    const char *why = plain ? NULL : media_ca_load(&ca);
    int rc = HTTP_FAILED;
    if (why) snprintf(err, sizeof err, "%s", why);
    else { if (!plain) r.media_ca = &ca; rc = http_run(&r, err, sizeof err); }
    tls_ca_free(ca.crt);
    pthread_mutex_lock(&x->m);
    int cancelled = rc == HTTP_CANCELLED || (rc == HTTP_ENDED && atomic_load(&x->stop));
    int began = x->state == 1;
    pthread_mutex_unlock(&x->m);
    if (!cancelled && x->code)                                    /* (an address with its token: logread.h) */
        log_private("media: %.900s: HTTP %d", x->url, x->code);     /* (cut: the log's line holds 1900 bytes, the
                                                                       * reason after the address must stay in it) */
    else if (!cancelled && rc && !(rc == HTTP_ENDED && began))    /* ended by the reader once the body came: it stopped it */
    {   /* (http.c's and tls.c's errors name the host: kept out, the reason kept; a redirect's other host aside) */
        char h[256] = "", e2[800]; const char *u = strstr(x->url, "://"); size_t n = 0;
        if (u) {                                    /* the authority's host: past user:pass@, an [IPv6] without its brackets
                                                     * (the errors name the address bare) */
            u += 3; size_t a = strcspn(u, "/?#");
            for (size_t i = 0; i < a; i++) if (u[i] == '@') { u += i + 1; a -= i + 1; i = (size_t)-1; }
            if (a && u[0] == '[') for (u++, a--; n < a && u[n] != ']' && n + 1 < sizeof h; n++) h[n] = u[n];
            else for (; n < a && u[n] != ':' && n + 1 < sizeof h; n++) h[n] = u[n];
        }
        h[n] = 0;
        log_private("media: %.900s: %-s%-s", x->url, log_unnamed(e2, sizeof e2, err, h),
                !http_cert_refused(err) ? "" : r.media_local ? " (this address is always checked: \"Home Assistant media\" on the settings page)"
                : " (the settings page's \"Check HTTPS certificates\" off accepts it; a CA of your own: \"Home Assistant media\" there)");
    }
    pthread_mutex_lock(&x->m);
    if (!x->state) { x->state = -1; pthread_cond_signal(&x->c); }
    atomic_store(&x->failed, !cancelled && rc != 0 && rc != HTTP_ENDED);
    close(x->wfd);                      /* the reader's EOF */
    x->wfd = -1;
    pthread_mutex_unlock(&x->m);
    put(x);
    return NULL;
}

int https_open(const char *url, struct https_stream **out)
{
    int sv[2]; struct https_stream *x = calloc(1, sizeof *x); pthread_t t; pthread_attr_t at;
    if (!x) return -1;
    /* (proto_esphome.c refuses a longer one before it gets here: its buffers are this size) */
    if (strlen(url) >= sizeof x->url) { log_private("media: an address of %zu bytes, longer than the %d taken: %.200s...", strlen(url), HTTP_URL_MAX - 1, url); free(x); return -1; }
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv)) { free(x); return -1; }
    pthread_mutex_init(&x->m, NULL); pthread_cond_init(&x->c, NULL);
    atomic_init(&x->stop, 0);
    atomic_init(&x->failed, 0);
    x->refs = 2; x->wfd = sv[1];
    snprintf(x->url, sizeof x->url, "%s", url);
    pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &at, run, x)) {
        pthread_attr_destroy(&at); close(sv[0]); close(sv[1]);
        pthread_mutex_destroy(&x->m); pthread_cond_destroy(&x->c); free(x);
        return -1;
    }
    pthread_attr_destroy(&at);
    *out = x;
    return sv[0];
}

int https_wait(struct https_stream *x, long long *length)
{
    pthread_mutex_lock(&x->m);
    while (!x->state) pthread_cond_wait(&x->c, &x->m);
    int ok = x->state == 1;
    if (ok) *length = x->length;
    pthread_mutex_unlock(&x->m);
    return ok ? 0 : -1;
}

void https_cancel(struct https_stream *x)
{
    pthread_mutex_lock(&x->m);
    atomic_store(&x->stop, 1);
    if (!x->state) { x->state = -1; pthread_cond_signal(&x->c); }
    if (x->wfd >= 0) shutdown(x->wfd, SHUT_RDWR);
    pthread_mutex_unlock(&x->m);
}

int https_close(struct https_stream *stream)
{
    int failed = atomic_load(&stream->failed);
    https_cancel(stream);
    put(stream);
    return failed ? -1 : 0;
}
