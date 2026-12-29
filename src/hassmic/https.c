/*
 * Media over HTTPS (issue #30).  Home Assistant builds the URLs of TTS replies, announcements and play_media with
 * get_url(): when it serves HTTPS itself (http: ssl_certificate), that prefers the external URL and never hands out a
 * plain http:// one.  proto_esphome.c's own HTTP/1.0 client stays for http://; https:// goes through http.c on
 * hassmic's own TLS (tls.c, mbedTLS: TLS 1.2 and 1.3).  It went through the firmware's libcurl until issue #236:
 * that one's BoringSSL (Android 7's) has no TLS 1.3, and a Home Assistant on the "Modern" SSL profile refused every
 * reply's audio.
 * A thread runs the transfer and writes the body into one end of a socketpair; the other end goes to the decoders, so
 * they read it as they read a plain fetch, and the media player's cancel, a shutdown() of that socket, ends the
 * transfer too (the next write fails, and the data callback ends http_run).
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
#include <sys/socket.h>
#include <unistd.h>

static atomic_int verify = 1;
int https_verify(int set) { if (set >= 0) atomic_store(&verify, !!set); return atomic_load(&verify); }

/* ---------------------------------------------------------------- one transfer */

struct xfer {
    pthread_mutex_t m; pthread_cond_t c;
    int state;                          /* 0 connecting, 1 the body comes (https_open returns), -1 failed */
    int refs;                           /* https_open and the thread: the last one frees it */
    int wfd;                            /* our end of the socketpair */
    int code;                           /* a final answer that was not 2xx */
    char url[HTTP_URL_MAX];
};

static void set_state(struct xfer *x, int s)
{
    pthread_mutex_lock(&x->m);
    if (!x->state) { x->state = s; pthread_cond_signal(&x->c); }
    pthread_mutex_unlock(&x->m);
}

static void put(struct xfer *x)
{
    pthread_mutex_lock(&x->m); int last = !--x->refs; pthread_mutex_unlock(&x->m);
    if (!last) return;
    pthread_mutex_destroy(&x->m); pthread_cond_destroy(&x->c);
    free(x);
}

/* The final response's head (redirects are followed before it): a 2xx one is the body's, and https_open may return.
 * The caller learns of a failure before it has a socket, as with a plain fetch. */
static int on_head(void *arg, int status, long long length)
{
    struct xfer *x = arg; (void)length;
    if (status < 200 || status >= 300) { x->code = status; return 1; }
    set_state(x, 1);
    return 0;
}

static int on_data(void *arg, const void *d, size_t len)
{
    struct xfer *x = arg; size_t off = 0;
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
    struct xfer *x = arg; char err[700];                    /* (http.c names every address it tried) */
    /* as the plain fetch: 4 s per connect there (TLS adds its handshake here), 15 s without data (TTS may still be
     * rendering); no limit on the whole: play_media may be a long file */
    struct http r = { .url = x->url, .agent = "hassmic/" VERSION, .redirects = 5, .verify = https_verify(-1),
                      .connect_s = 10, .low_s = media_wait_s(), .low_bytes = 1, .head = on_head, .data = on_data, .arg = x };
    struct media_ca ca;
    const char *why = media_ca_load(&ca);
    int rc = HTTP_FAILED;
    if (why) snprintf(err, sizeof err, "%s", why);
    else { r.media_ca = &ca; rc = http_run(&r, err, sizeof err); }
    tls_ca_free(ca.crt);
    pthread_mutex_lock(&x->m); int began = x->state == 1; pthread_mutex_unlock(&x->m);
    if (x->code)                                    /* (an address with its token: logread.h) */
        log_private("media: %.900s: HTTP %d", x->url, x->code);     /* (cut: the log's line holds 1900 bytes, the
                                                                       * reason after the address must stay in it) */
    else if (rc && !(rc == HTTP_ENDED && began))    /* ended by the reader once the body came: it stopped it */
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
    set_state(x, -1);
    if (rc == HTTP_OK) {                 /* take https_open's byte only after the whole body went through */
        char c;
        while (recv(x->wfd, &c, 1, MSG_DONTWAIT) < 0 && errno == EINTR) {}
    }
    close(x->wfd);
    put(x);
    return NULL;
}

int https_open(const char *url)
{
    int sv[2]; struct xfer *x = calloc(1, sizeof *x); pthread_t t; pthread_attr_t at;
    if (!x) return -1;
    /* (proto_esphome.c refuses a longer one before it gets here: its buffers are this size) */
    if (strlen(url) >= sizeof x->url) { log_private("media: an address of %zu bytes, longer than the %d taken: %.200s...", strlen(url), HTTP_URL_MAX - 1, url); free(x); return -1; }
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv)) { free(x); return -1; }
    /* Leave a byte unread on failure: Linux (unix_release_sock) then gives the decoder ECONNRESET after the
     * buffered body, so it can tell a failed transfer from EOF even seconds later (proto_esphome.c body_read) */
    ssize_t w;
    do w = send(sv[0], "", 1, MSG_NOSIGNAL); while (w < 0 && errno == EINTR);
    if (w != 1) { close(sv[0]); close(sv[1]); free(x); return -1; }
    pthread_mutex_init(&x->m, NULL); pthread_cond_init(&x->c, NULL);
    x->refs = 2; x->wfd = sv[1];
    snprintf(x->url, sizeof x->url, "%s", url);
    pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &at, run, x)) {
        pthread_attr_destroy(&at); close(sv[0]); close(sv[1]);
        pthread_mutex_destroy(&x->m); pthread_cond_destroy(&x->c); free(x);
        return -1;
    }
    pthread_attr_destroy(&at);
    pthread_mutex_lock(&x->m);
    while (!x->state) pthread_cond_wait(&x->c, &x->m);
    int ok = x->state == 1;
    pthread_mutex_unlock(&x->m);
    put(x);
    if (!ok) { close(sv[0]); return -1; }
    return sv[0];
}
