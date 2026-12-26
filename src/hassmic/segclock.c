/* The Echo Dot 4 with clock's four-digit readout: ported from techo5's segclock.go (MIT, NOTICE).  The frame is 36 bytes,
 * one per LED id, written as 72 uppercase hex digits and a newline; the module brightness is the same byte for each group
 * of three LEDs (12 times) and a newline.  The driver scales what it is given (a write of 60 reads back 58), so a frame
 * is never compared with a read-back. */
#include "segclock.h"
#include "board.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FRAME_NAME       "lp5036-frame"
#define FRAME_DRIVER     "lp5036"
#define FRAME_ATTR       "frame"
#define BRIGHTNESS_ATTR  "brightness"
#define MIN_FRAME        0x10
#define DIM_SEGMENTS     111
#define MIN_MODULE       7
#define DIM_MODULE       180

const char segclock_err_none[] = "segclock: no lp5036 frame clock found";
static volatile sig_atomic_t brightness_controlled;   /* the module brightness was written by us: SIGTERM puts it back */

/* the LED ids, the frame's indices, as walked on one unit: a..g at at+s, 0 and 1 light nothing, nor 34 and 35 */
static const int digit_ids[SEGCLOCK_DIGITS] = { 2, 9, 18, 25 };
static const int colon_ids[2] = { 16, 17 };
enum { TIMER_DOT = 32, ALARM_DOT = 33 };

enum { SEG_A = 1 << 0, SEG_B = 1 << 1, SEG_C = 1 << 2, SEG_D = 1 << 3, SEG_E = 1 << 4, SEG_F = 1 << 5, SEG_G = 1 << 6 };

static int glyph(unsigned char r)
{
    switch (r) {
    case '0': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F;
    case '1': return SEG_B | SEG_C;
    case '2': return SEG_A | SEG_B | SEG_D | SEG_E | SEG_G;
    case '3': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_G;
    case '4': return SEG_B | SEG_C | SEG_F | SEG_G;
    case '5': return SEG_A | SEG_C | SEG_D | SEG_F | SEG_G;
    case '6': return SEG_A | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G;
    case '7': return SEG_A | SEG_B | SEG_C;
    case '8': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G;
    case '9': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G;
    case '-': return SEG_G;
    case ' ': return 0;
    default:  return -1;
    }
}

/* one UTF-8 code point, as Go's []rune; an invalid byte is a code point of its own */
static size_t utf8_next(const unsigned char *s, unsigned *cp)
{
    unsigned char c = s[0];
    if (c < 0x80) { *cp = c; return 1; }
    int n;
    unsigned v;
    if ((c & 0xe0) == 0xc0) { n = 2; v = c & 0x1f; }
    else if ((c & 0xf0) == 0xe0) { n = 3; v = c & 0x0f; }
    else if ((c & 0xf8) == 0xf0) { n = 4; v = c & 0x07; }
    else { *cp = c; return 1; }
    for (int i = 1; i < n; i++) {
        if ((s[i] & 0xc0) != 0x80) { *cp = c; return 1; }
        v = (v << 6) | (s[i] & 0x3f);
    }
    *cp = v;
    return (size_t)n;
}

void segclock_frame_str(const segclock_frame *f, char out[2 * SEGCLOCK_LEDS + 2])
{
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 0; i < SEGCLOCK_LEDS; i++) {
        out[2 * i] = hex[f->v[i] >> 4];
        out[2 * i + 1] = hex[f->v[i] & 15];
    }
    out[2 * SEGCLOCK_LEDS] = '\n';
    out[2 * SEGCLOCK_LEDS + 1] = 0;
}

void segclock_face_frame(const segclock_face *f, unsigned char level, segclock_frame *out)
{
    memset(out, 0, sizeof *out);
    const char *text = f->text ? f->text : "";
    unsigned runes[SEGCLOCK_DIGITS];
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; ) {
        unsigned cp;
        p += utf8_next(p, &cp);
        if (n < SEGCLOCK_DIGITS) runes[n++] = cp;
        else {
            memmove(runes, runes + 1, (SEGCLOCK_DIGITS - 1) * sizeof runes[0]);
            runes[SEGCLOCK_DIGITS - 1] = cp;
        }
    }
    for (size_t i = 0; i < n; i++) {
        int at = digit_ids[SEGCLOCK_DIGITS - n + i];
        int segs = runes[i] < 128 ? glyph((unsigned char)runes[i]) : -1;
        if (segs < 0) segs = 0;                 /* a character with no shape is left dark, as Go's zero font value */
        for (int s = 0; s < 7; s++) if (segs & (1 << s)) out->v[at + s] = level;
    }
    if (f->colon) for (int i = 0; i < 2; i++) out->v[colon_ids[i]] = level;
    if (f->timer) out->v[TIMER_DOT] = level;
    if (f->alarm) out->v[ALARM_DOT] = level;
}

int segclock_check(const char *text, char *err, size_t cap)
{
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) { unsigned cp; p += utf8_next(p, &cp); n++; }
    if (n > SEGCLOCK_DIGITS) {
        if (err && cap) snprintf(err, cap, "segclock: \"%s\" is %zu characters; the clock has %d", text, n, SEGCLOCK_DIGITS);
        return -1;
    }
    for (p = (const unsigned char *)text; *p; ) {
        unsigned cp;
        p += utf8_next(p, &cp);
        if (cp > 127 || glyph((unsigned char)cp) < 0) {
            if (err && cap) {
                if (cp < 128) snprintf(err, cap, "segclock: the clock cannot show '%c'", cp);
                else snprintf(err, cap, "segclock: the clock cannot show U+%04X", cp);
            }
            return -1;
        }
    }
    return 0;
}

void segclock_drive(unsigned char level, unsigned char *segments, unsigned char *module)
{
    if (level >= MIN_FRAME) {
        if (segments) *segments = level;
        if (module) *module = 255;
        return;
    }
    if (segments) *segments = DIM_SEGMENTS;
    if (module) *module = (unsigned char)(MIN_MODULE + ((int)level - 1) * (DIM_MODULE - MIN_MODULE) / (MIN_FRAME - 1));
}

int segclock_h12(const char *locale)
{
    return locale && (!strncmp(locale, "en-US", 5) || !strncmp(locale, "en-CA", 5) || !strncmp(locale, "en-AU", 5));
}

void segclock_time_text(const struct tm *tm, int h12, char out[SEGCLOCK_DIGITS + 1])
{
    int h = tm->tm_hour, m = tm->tm_min;
    if (h12) {
        h %= 12;
        if (!h) h = 12;
        if (h >= 10) {
            out[0] = (char)('0' + h / 10);
            out[1] = (char)('0' + h % 10);
            out[2] = (char)('0' + m / 10);
            out[3] = (char)('0' + m % 10);
            out[4] = 0;
        } else {
            out[0] = (char)('0' + h);
            out[1] = (char)('0' + m / 10);
            out[2] = (char)('0' + m % 10);
            out[3] = 0;
        }
    } else {
        out[0] = (char)('0' + h / 10);
        out[1] = (char)('0' + h % 10);
        out[2] = (char)('0' + m / 10);
        out[3] = (char)('0' + m % 10);
        out[4] = 0;
    }
}

/* ---------------------------------------------------------------- the readout */

struct segclock_clock {
    char path[512], brightness_path[512], tmp[544], brightness_tmp[544];
    int fake;
    pthread_mutex_t mu;
    int have_last;
    segclock_frame last;
    int have_brightness;
    unsigned char last_brightness, last_segments;
    int writes;
};

static int is_file(const char *p)
{
    struct stat st;
    return !stat(p, &st) && S_ISREG(st.st_mode);
}

static int join_suffix(char *dst, size_t cap, const char *src, const char *suffix)
{
    size_t a = strlen(src), b = strlen(suffix);
    if (a + b >= cap) return -1;
    memcpy(dst, src, a);
    memcpy(dst + a, suffix, b + 1);
    return 0;
}

struct segclock_clock *segclock_new(const char *path)
{
    if (strlen(path) >= sizeof ((struct segclock_clock *)0)->path) return NULL;
    struct segclock_clock *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    pthread_mutex_init(&c->mu, NULL);
    memcpy(c->path, path, strlen(path) + 1);
    join_suffix(c->tmp, sizeof c->tmp, c->path, ".new");
    const char *slash = strrchr(path, '/');
    if (slash) {
        size_t dirlen = (size_t)(slash - path) + 1;
        char b[600];
        if (dirlen + strlen(BRIGHTNESS_ATTR) < sizeof b) {
            memcpy(b, path, dirlen);
            memcpy(b + dirlen, BRIGHTNESS_ATTR, strlen(BRIGHTNESS_ATTR) + 1);
            if (is_file(b) && strlen(b) < sizeof c->brightness_path) {
                memcpy(c->brightness_path, b, strlen(b) + 1);
                join_suffix(c->brightness_tmp, sizeof c->brightness_tmp, c->brightness_path, ".new");
            }
        }
    }
    return c;
}

void segclock_free(struct segclock_clock *c)
{
    if (!c) return;
    pthread_mutex_destroy(&c->mu);
    free(c);
}

int segclock_min_level(const struct segclock_clock *c) { return c->brightness_path[0] ? 1 : MIN_FRAME; }
int segclock_writes(const struct segclock_clock *c) { return c->writes; }

static int write_file(struct segclock_clock *c, const char *path, const char *tmp, const char *t, size_t n)
{
    int fd;
    if (c->fake) {
        fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    } else fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t k = write(fd, t, n);
    int e = k < 0 ? errno : (k != (ssize_t)n ? EIO : 0);
    if (close(fd) && k == (ssize_t)n) { k = -1; e = errno; }
    if (c->fake && k == (ssize_t)n && rename(tmp, path)) { k = -1; e = errno; }
    if (k != (ssize_t)n) errno = e ? e : EIO;
    return k == (ssize_t)n ? 0 : -1;
}

static int show_locked(struct segclock_clock *c, const segclock_frame *f)
{
    if (c->have_last && !memcmp(c->last.v, f->v, SEGCLOCK_LEDS)) return 0;
    char t[2 * SEGCLOCK_LEDS + 2];
    segclock_frame_str(f, t);
    if (write_file(c, c->path, c->tmp, t, 2 * SEGCLOCK_LEDS + 1)) {
        c->have_last = 0;                       /* what shows now is unknown: write the next frame whatever it is */
        return -1;
    }
    c->last = *f;
    c->have_last = 1;
    c->writes++;
    return 0;
}

static int set_brightness_locked(struct segclock_clock *c, unsigned char level)
{
    if (c->have_brightness && c->last_brightness == level) return 0;
    char t[2 * (SEGCLOCK_LEDS / 3) + 2], one[3];
    snprintf(one, sizeof one, "%02X", level);
    for (int i = 0; i < SEGCLOCK_LEDS / 3; i++) memcpy(t + 2 * i, one, 2);
    t[2 * (SEGCLOCK_LEDS / 3)] = '\n';
    t[2 * (SEGCLOCK_LEDS / 3) + 1] = 0;
    if (write_file(c, c->brightness_path, c->brightness_tmp, t, 2 * (SEGCLOCK_LEDS / 3) + 1)) {
        c->have_brightness = 0;
        brightness_controlled = 0;
        return -1;
    }
    c->have_brightness = 1;
    c->last_brightness = level;
    brightness_controlled = 1;
    return 0;
}

int segclock_show(struct segclock_clock *c, const segclock_frame *f)
{
    pthread_mutex_lock(&c->mu);
    int r = show_locked(c, f);
    pthread_mutex_unlock(&c->mu);
    return r;
}

int segclock_show_face(struct segclock_clock *c, const segclock_face *f, unsigned char level)
{
    segclock_frame fr;
    if (!c->brightness_path[0] || level == 0) {
        segclock_face_frame(f, level, &fr);
        return segclock_show(c, &fr);
    }
    unsigned char segments, module;
    segclock_drive(level, &segments, &module);
    pthread_mutex_lock(&c->mu);
    /* Whichever of the two goes down is written first, so crossing MIN_FRAME does not flash.  On a dark readout it is
     * the module brightness, whatever the segments last had. */
    segclock_frame z;
    memset(&z, 0, sizeof z);
    int dark = c->have_last && !memcmp(c->last.v, z.v, SEGCLOCK_LEDS);
    int down = !dark && segments < c->last_segments;
    int r = 0;
    if (down) {
        segclock_face_frame(f, segments, &fr);
        if ((r = show_locked(c, &fr))) goto out;
    }
    if ((r = set_brightness_locked(c, module))) goto out;
    c->last_segments = segments;
    if (!down) {
        segclock_face_frame(f, segments, &fr);
        r = show_locked(c, &fr);
    }
out:
    pthread_mutex_unlock(&c->mu);
    return r;
}

int segclock_off(struct segclock_clock *c)
{
    pthread_mutex_lock(&c->mu);
    segclock_frame z;
    memset(&z, 0, sizeof z);
    int r = show_locked(c, &z);
    if (!r && c->have_brightness) r = set_brightness_locked(c, 255);
    pthread_mutex_unlock(&c->mu);
    return r;
}

static int is_frame_device(const char *dir)
{
    char p[600], name[128];
    snprintf(p, sizeof p, "%s/%s", dir, FRAME_ATTR);
    if (!is_file(p)) return 0;
    snprintf(p, sizeof p, "%s/name", dir);
    FILE *f = fopen(p, "r");
    if (f) {
        if (fgets(name, sizeof name, f)) {
            char *s = name, *e;
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n' || *s == '\v' || *s == '\f') s++;
            e = s + strlen(s);
            while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n' || e[-1] == '\v' || e[-1] == '\f')) *--e = 0;
            if (!strcmp(s, FRAME_NAME)) { fclose(f); return 1; }
        }
        fclose(f);
    }
    snprintf(p, sizeof p, "%s/driver", dir);
    ssize_t l = readlink(p, name, sizeof name - 1);
    if (l <= 0) return 0;
    name[l] = 0;
    char *base = strrchr(name, '/');
    return !strcmp(base ? base + 1 : name, FRAME_DRIVER);
}

/* the I2C device names Go's filepath.Glob("[0-9]*-*") matches: a digit, then anything, a '-', then anything */
static int device_name(const char *n)
{
    if (!(n[0] >= '0' && n[0] <= '9')) return 0;
    const char *dash = strchr(n, '-');
    return dash && dash != n;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

struct segclock_clock *segclock_find_dir(const char *devices)
{
    DIR *d = opendir(devices);
    if (!d) return NULL;
    char **names = NULL;
    size_t n = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!device_name(e->d_name)) continue;
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 8;
            char **nn = realloc(names, nc * sizeof *nn);
            if (!nn) break;
            names = nn; cap = nc;
        }
        size_t l = strlen(e->d_name) + 1;
        names[n] = malloc(l);
        if (!names[n]) break;
        memcpy(names[n], e->d_name, l);
        n++;
    }
    closedir(d);
    if (n) qsort(names, n, sizeof *names, cmp_str);
    struct segclock_clock *c = NULL;
    for (size_t i = 0; i < n && !c; i++) {
        char p[600];
        snprintf(p, sizeof p, "%s/%s", devices, names[i]);
        if (is_frame_device(p)) {
            snprintf(p, sizeof p, "%s/%s/%s", devices, names[i], FRAME_ATTR);
            c = segclock_new(p);
        }
    }
    for (size_t i = 0; i < n; i++) free(names[i]);
    free(names);
    return c;
}

struct segclock_clock *segclock_find(void) { return segclock_find_dir("/sys/bus/i2c/devices"); }

/* ---------------------------------------------------------------- the display thread */

static struct segclock_clock *volatile clk;
static struct segclock_io io_fn;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int avail, quitting, writer_done;
static pid_t our_pid;
static struct sigaction term_was;

/* async-signal-safe: open, write, close, rename; the dark frame and the module brightness back to full */
static void term_write(const char *path, const char *tmp, int fake, const char *t, size_t n)
{
    int fd = fake ? open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)
                  : open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return;
    ssize_t k = write(fd, t, n);
    close(fd);
    if (fake && k == (ssize_t)n) { int r = rename(tmp, path); (void)r; }
}

static void on_term(int sig)
{
    struct segclock_clock *c = clk;
    if (c && getpid() == our_pid) {
        char t[2 * SEGCLOCK_LEDS + 2];
        segclock_frame z;
        memset(&z, 0, sizeof z);
        segclock_frame_str(&z, t);
        term_write(c->path, c->tmp, c->fake, t, 2 * SEGCLOCK_LEDS + 1);
        if (brightness_controlled && c->brightness_path[0]) {
            char b[2 * (SEGCLOCK_LEDS / 3) + 2];
            for (int i = 0; i < SEGCLOCK_LEDS / 3; i++) memcpy(b + 2 * i, "FF", 2);
            b[2 * (SEGCLOCK_LEDS / 3)] = '\n';
            term_write(c->brightness_path, c->brightness_tmp, c->fake, b, 2 * (SEGCLOCK_LEDS / 3) + 1);
        }
    }
    sigaction(sig, &term_was, NULL);
    raise(sig);
}

static void *writer(void *arg)
{
    struct segclock_clock *c = arg;
    char last_err[128] = "";
    for (;;) {
        int pct = io_fn.level ? io_fn.level() : 80;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        unsigned char level = pct ? (unsigned char)((pct * 255) / 100) : 0;
        if (pct && !level) level = 1;
        int synced = io_fn.synced ? io_fn.synced() : 0;
        segclock_face face = { "----", 1, 0, 0 };      /* --:-- until the clock is synced */
        char text[SEGCLOCK_DIGITS + 1];
        if (synced) {
            time_t now = io_fn.now ? io_fn.now() : time(NULL);
            struct tm tm;
            tzset();
            localtime_r(&now, &tm);
            segclock_time_text(&tm, io_fn.h12 ? io_fn.h12() : 0, text);
            face.text = text;
        }
        if (segclock_show_face(c, &face, level)) {
            char e[128];
            snprintf(e, sizeof e, "%s", strerror(errno));
            if (strcmp(e, last_err)) { fprintf(stderr, "clock: write failed: %s\n", e); snprintf(last_err, sizeof last_err, "%s", e); }
        } else last_err[0] = 0;
        pthread_mutex_lock(&lock);
        if (quitting) { pthread_mutex_unlock(&lock); break; }
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 1;
        while (!quitting && !pthread_cond_timedwait(&cv, &lock, &ts)) {}
        int q = quitting;
        pthread_mutex_unlock(&lock);
        if (q) break;
    }
    pthread_mutex_lock(&lock);
    writer_done = 1;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&lock);
    return NULL;
}

int segclock_start(const struct segclock_io *io)
{
    const char *fake = getenv("HASSMIC_FAKE_FRAME"), *p = fake ? fake : board.clock_frame;
    if (!p || !*p) return -1;                       /* not on this model: nothing to say */
    if (avail) return 0;
    struct segclock_clock *c = segclock_new(p);
    if (!c) { fprintf(stderr, "clock: out of memory or path too long\n"); return -1; }
    c->fake = fake != NULL;
    if (!fake && board.clock_brightness && *board.clock_brightness && is_file(board.clock_brightness)
        && strlen(board.clock_brightness) < sizeof c->brightness_path) {
        memcpy(c->brightness_path, board.clock_brightness, strlen(board.clock_brightness) + 1);
        join_suffix(c->brightness_tmp, sizeof c->brightness_tmp, c->brightness_path, ".new");
    }
    if (access(c->path, W_OK)) {
        fprintf(stderr, "clock: hassmic may not write the clock's frame (root's main.sh gives it at the satellite's start; an older one does not)\n");
        segclock_free(c);
        return -1;
    }
    if (c->brightness_path[0] && access(c->brightness_path, W_OK)) {
        fprintf(stderr, "clock: %s is not writable; dimming by the frame alone\n", c->brightness_path);
        c->brightness_path[0] = 0;
        c->brightness_tmp[0] = 0;
    }
    if (io) io_fn = *io; else memset(&io_fn, 0, sizeof io_fn);
    fprintf(stderr, "clock: %s%s\n", c->path, c->brightness_path[0] ? ", with module brightness" : "");
    clk = c;
    brightness_controlled = 0;
    quitting = 0;
    writer_done = 0;
    our_pid = getpid();
    struct sigaction cur;
    sigaction(SIGTERM, NULL, &cur);
    if (cur.sa_handler != on_term) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = on_term;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGTERM, &sa, &term_was);
    }
    pthread_t th;
    if (pthread_create(&th, NULL, writer, c)) {
        fprintf(stderr, "clock: no thread\n");
        if (cur.sa_handler != on_term) sigaction(SIGTERM, &term_was, NULL);
        clk = NULL;
        segclock_free(c);
        return -1;
    }
    pthread_detach(th);
    avail = 1;
    return 0;
}

int segclock_available(void) { return avail; }

void segclock_shutdown(void)
{
    if (!avail) return;
    pthread_mutex_lock(&lock);
    quitting = 1;
    pthread_cond_broadcast(&cv);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 1;
    while (!writer_done && !pthread_cond_timedwait(&cv, &lock, &ts)) {}
    int done = writer_done;
    pthread_mutex_unlock(&lock);
    struct segclock_clock *c = clk;
    if (c && done && segclock_off(c)) fprintf(stderr, "clock: off failed: %s\n", strerror(errno));
    brightness_controlled = 0;
    struct sigaction cur;
    if (sigaction(SIGTERM, NULL, &cur) == 0 && cur.sa_handler == on_term) sigaction(SIGTERM, &term_was, NULL);
    clk = NULL;
    if (c && done) segclock_free(c);        /* if the writer did not stop, leave its clock to it */
    avail = 0;
    pthread_mutex_lock(&lock);
    quitting = 0;
    writer_done = 0;
    pthread_mutex_unlock(&lock);
}
