/* http.c and tls.c from the command line, for tests/unit/http_test.py: one request, the body into -o, then one
 * line "rc=<http_run's> status=<n> bytes=<n> err=<words>".
 *   http_test [-k] [-n redirects] [-S] [-P] [-L] [-H header]... [-d body] [-c connect_s] [-t total_s]
 *             [-l low_s:low_bytes] [-e end_after_bytes] [-x stop_after_ms] [-D body_file] [-w first_piece_ms] -o file URL
 * -k: no certificate check; -S: redirects to https:// only; -P: http:// only; -L: a plain socket
 *   http_test first PORT MS ADDRESS...: net_first over these addresses, in this order, 2 s each, over after MS (0 never)
 *   http_test kinds ADDRESS...: net_addr_kind of each literal address, one a line (issue #378) */
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "http.h"
#include "media_ca.h"
#include "tls.h"
#include "net.h"

struct out { FILE *f; long long n, end_after; long hold_ms; };

static int on_data(void *arg, const void *d, size_t n)
{
    struct out *o = arg;
    if (o->hold_ms > 0) { usleep((useconds_t)o->hold_ms * 1000); o->hold_ms = 0; }   /* a reader that holds the first piece back */
    fwrite(d, 1, n, o->f); o->n += (long long)n;
    return o->end_after >= 0 && o->n >= o->end_after;
}

static atomic_int stop;
static void *stopper(void *arg) { usleep((useconds_t)(long)arg * 1000); atomic_store(&stop, 1); return NULL; }

/* "localhost." is looked up as "localhost": whether the dot resolves without a DNS server is the machine's (systemd-resolved
 * does it, CI's runners do not), and what http.c makes of the name is what is tested (linked with --wrap=getaddrinfo) */
int __real_getaddrinfo(const char *host, const char *port, const struct addrinfo *hints, struct addrinfo **out);
int __wrap_getaddrinfo(const char *host, const char *port, const struct addrinfo *hints, struct addrinfo **out);
int __wrap_getaddrinfo(const char *host, const char *port, const struct addrinfo *hints, struct addrinfo **out)
{
    return __real_getaddrinfo(host && !strcmp(host, "localhost.") ? "localhost" : host, port, hints, out);
}

static const char *given_up(void *arg) { (void)arg; return stop ? "given up" : NULL; }

int main(int argc, char **argv)
{
    /* Same preview/save/load as the settings page, one process per operation. */
    if (argc == 2 && (!strcmp(argv[1], "preview") || !strcmp(argv[1], "save"))) {
        char b[16386]; size_t n = fread(b, 1, sizeof b - 1, stdin); b[n] = 0;
        struct media_ca ca;
        const char *why = media_ca_set(&ca, b, n, !strcmp(argv[1], "save"));
        puts(why ? why : ca.fingerprint);
        tls_ca_free(ca.crt);
        return why ? 1 : 0;
    }
    if (argc > 4 && !strcmp(argv[1], "first")) {
        struct addrinfo ai[16] = { 0 }; struct sockaddr_storage sa[16] = { 0 }; int n = 0; char why[400] = "", got[64] = "none";
        for (int i = 4; i < argc && n < 16; i++, n++) {
            struct sockaddr_in *a4 = (struct sockaddr_in *)&sa[n]; struct sockaddr_in6 *a6 = (struct sockaddr_in6 *)&sa[n];
            if (inet_pton(AF_INET, argv[i], &a4->sin_addr) == 1) { a4->sin_family = AF_INET; a4->sin_port = htons((unsigned short)atoi(argv[2])); ai[n].ai_addrlen = sizeof *a4; }
            else if (inet_pton(AF_INET6, argv[i], &a6->sin6_addr) == 1) { a6->sin6_family = AF_INET6; a6->sin6_port = htons((unsigned short)atoi(argv[2])); ai[n].ai_addrlen = sizeof *a6; }
            else return 2;
            ai[n].ai_family = sa[n].ss_family; ai[n].ai_addr = (struct sockaddr *)&sa[n];
            if (n) ai[n - 1].ai_next = &ai[n];
        }
        if (atol(argv[3]) > 0) { pthread_t t; pthread_create(&t, NULL, stopper, (void *)atol(argv[3])); pthread_detach(t); }
        int fd = net_first(ai, &(struct net_try){ .timeout_s = 2, .lan = 1, .over = given_up }, why, sizeof why);
        struct sockaddr_storage to; socklen_t l = sizeof to;
        if (fd >= 0 && !getpeername(fd, (struct sockaddr *)&to, &l)) getnameinfo((struct sockaddr *)&to, l, got, sizeof got, NULL, 0, NI_NUMERICHOST);
        printf("%s|%s\n", got, why);
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "kinds")) {
        for (int i = 2; i < argc; i++) {
            struct sockaddr_in a4 = { .sin_family = AF_INET }; struct sockaddr_in6 a6 = { .sin6_family = AF_INET6 };
            if (inet_pton(AF_INET, argv[i], &a4.sin_addr) == 1) printf("%s\n", net_addr_kind((struct sockaddr *)&a4));
            else if (inet_pton(AF_INET6, argv[i], &a6.sin6_addr) == 1) printf("%s\n", net_addr_kind((struct sockaddr *)&a6));
            else printf("?\n");
        }
        return 0;
    }
    struct http r = { .verify = 1, .connect_s = 10, .agent = "hassmic-test" };
    const char *hdrs[16]; int nh = 0, o; const char *path = NULL; struct out out = { .end_after = -1 }; long stop_ms = -1;
    struct media_ca media = { 0 };
    while ((o = getopt(argc, argv, "Mkn:SPLH:d:c:t:l:e:x:o:D:w:")) != -1) switch (o) {
    case 'M': r.media_ca = &media; break;
    case 'D': {
        FILE *f = fopen(optarg, "rb"); static char *b; long l;
        if (!f || fseek(f, 0, SEEK_END) || (l = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) || !(b = malloc((size_t)l + 1)) || fread(b, 1, (size_t)l, f) != (size_t)l) return 2;
        fclose(f); r.body = b; r.body_len = (size_t)l; break;
    }
    case 'w': out.hold_ms = atol(optarg); break;
    case 'k': r.verify = 0; break;
    case 'n': r.redirects = atoi(optarg); break;
    case 'S': r.redirect_https = 1; break;
    case 'P': r.plain = 1; break;
    case 'L': r.lan = 1; break;
    case 'H': if (nh < 15) hdrs[nh++] = optarg; break;
    case 'd': r.body = optarg; r.body_len = strlen(optarg); break;
    case 'c': r.connect_s = atoi(optarg); break;
    case 't': r.total_s = atoi(optarg); break;
    case 'l': r.low_s = atoi(optarg); r.low_bytes = atol(strchr(optarg, ':') ? strchr(optarg, ':') + 1 : "1"); break;
    case 'e': out.end_after = atoll(optarg); break;
    case 'x': stop_ms = atol(optarg); break;
    case 'o': path = optarg; break;
    default: return 2;
    }
    if (optind >= argc || !path || !(out.f = fopen(path, "wb"))) return 2;
    hdrs[nh] = NULL; if (nh) r.headers = hdrs;
    r.url = argv[optind]; r.data = on_data; r.arg = &out;
    if (stop_ms >= 0) { pthread_t t; r.stop = &stop; pthread_create(&t, NULL, stopper, (void *)stop_ms); pthread_detach(t); }
    char err[300];
    const char *why = r.media_ca ? media_ca_load(&media) : NULL;
    int rc = why ? HTTP_FAILED : http_run(&r, err, sizeof err);
    if (why) snprintf(err, sizeof err, "%s", why);
    tls_ca_free(media.crt);
    fclose(out.f);
    printf("rc=%d status=%d bytes=%lld err=%s\n", rc, r.status, out.n, err);
    return 0;
}
