/*
 * The local CA for Home Assistant's media (media_ca.h; issue #490).
 *
 * state/media_ca: the host, the port and the certificate's PEM, as the page sent them.  One file, so that a certificate
 * is never there without the one address it is for.  Read anew for each transfer (https.c): a fetch holds its own copy,
 * and replacing the CA pulls nothing away under it.  A file that cannot be read stops HTTPS media instead of leaving
 * the CA out: with "Check HTTPS certificates" off, leaving it out would take any certificate for the address the owner
 * wanted checked.
 */
#include "media_ca.h"
#include "statefile.h"
#include "tls.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_SETTING 16384

static int path(char *p, size_t cap)
{
    const char *dir = getenv("HASSMIC_STATE");
    int n = snprintf(p, cap, "%s/media_ca", dir ? dir : "/data/local/hassmic/state");
    return n < 0 || (size_t)n >= cap;
}

static int valid_host(const char *host)
{
    unsigned char addr[16];
    if (strchr(host, ':')) return inet_pton(AF_INET6, host, addr) == 1;
    if (!host[strspn(host, "0123456789.")]) return inet_pton(AF_INET, host, addr) == 1;
    for (;;) {
        size_t n = strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
        if (!n || n > 63 || *host == '-' || host[n - 1] == '-') return 0;
        if (!host[n]) return 1;
        if (host[n] != '.') return 0;
        host += n + 1;
    }
}

/* (the page's order; the host goes into JSON as it is: valid_host lets nothing through that needs escaping) */
static const char *parse(struct media_ca *out, const char *s, size_t len)
{
    const char *bad = "Give one host name or IP address and a port from 1 to 65535";
    if (!len || len > MAX_SETTING || memchr(s, 0, len)) return "Invalid media CA setting";
    const char *port = memchr(s, '\n', len);
    if (!port || (size_t)(port - s) >= sizeof out->host) return bad;
    memcpy(out->host, s, port - s);
    port++;
    const char *pem = memchr(port, '\n', len - (port - s));
    if (!pem || port == pem || (size_t)(pem - port) >= sizeof out->port || *port == '0') return bad;
    memcpy(out->port, port, pem - port);
    if (!valid_host(out->host) || out->port[strspn(out->port, "0123456789")] || atoi(out->port) > 65535) return bad;
    const char *why;
    out->crt = tls_ca_parse(pem + 1, out->fingerprint, &why);
    return why;
}

const char *media_ca_set(struct media_ca *out, const char *body, size_t len, int save)
{
    char p[320];
    memset(out, 0, sizeof *out);
    if (path(p, sizeof p)) return "Media CA path too long";
    if (len == 6 && !memcmp(body, "remove", 6)) {
        if (save && unlink(p) && errno != ENOENT) return "Could not remove the media CA";
        return NULL;
    }
    const char *err = parse(out, body, len);
    if (!err) err = tls_ca_unusable(out->crt);      /* (here only: a saved CA that expires must not stop other media) */
    if (err || !save) return err;
    if (statefile_write(p, 0600, body, len)) return "Could not save the media CA";
    return NULL;
}

const char *media_ca_load(struct media_ca *out)
{
    char p[320]; struct stat st;
    const char *err = "Cannot read the media CA. Replace or remove it in System.";
    memset(out, 0, sizeof *out);
    if (path(p, sizeof p)) return err;
    int fd = open(p, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? NULL : err;
    char *buf = NULL;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= MAX_SETTING &&
        (buf = malloc((size_t)st.st_size + 1)) && read(fd, buf, st.st_size) == st.st_size) {
        buf[st.st_size] = 0;
        if (!parse(out, buf, st.st_size)) err = NULL;
    }
    free(buf); close(fd);
    return err;
}
