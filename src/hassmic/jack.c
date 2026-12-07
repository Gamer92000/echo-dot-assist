/*
 * The audio jack (jack.h).  On the Echo 4 (laser NS6575/8349, 2026-12-07) /proc/bus/input/devices has "ACCDET" as
 * event0 with SW=2080: bit 7, SW_JACK_PHYSICAL_INSERT, and bit 13, SW_LINEIN_INSERT; the driver's own
 * /sys/bus/platform/drivers/Accdet_Driver/accdet_plugged says the same as 0/1 (the stock mixer reads that file).  There
 * is no /sys/class/switch/h2w on that model, unlike the Echo Dot 3's.
 *
 * A thread while the sensor is on: the switch state read whole (EVIOCGSW) at the start and after every batch of events,
 * so a bounce or events dropped from a full queue settle to what the driver holds.  The device gone (an error, a hang
 * up): unknown, opened again every 5 s.  HASSMIC_FAKE_JACK=<file> stands in for the device (tests): "1" a plug, "0"
 * none, anything else or no file the device gone; read every 100 ms.
 */
#include "jack.h"
#include "board.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#ifndef SW_JACK_PHYSICAL_INSERT
#define SW_JACK_PHYSICAL_INSERT 0x07
#endif
#ifndef SW_LINEIN_INSERT
#define SW_LINEIN_INSERT 0x0d
#endif

#define RETRY_MS 5000
#define FAKE_MS  100
#define LONGS    ((SW_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long)))

static pthread_once_t once = PTHREAD_ONCE_INIT;
static int present;                     /* set once by probe() */
static const char *fake;                /* HASSMIC_FAKE_JACK */
/* mu, a leaf (held for no call out): whether it is on and what Home Assistant is told; cv wakes the thread at a switch */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv;
static int enabled = 0, state = -1;     /* off by default: an entity nobody asked for otherwise */
static unsigned ons;                    /* times switched on: the thread looks anew after an off and on however quick */
static void (*on_change)(void);

static int bit(const unsigned long *b, unsigned n) { return (b[n / (8 * sizeof *b)] >> (n % (8 * sizeof *b))) & 1; }

int jack_state_from_bits(const unsigned long *sw, unsigned nbits)
{
    return (SW_LINEIN_INSERT < nbits && bit(sw, SW_LINEIN_INSERT)) ||
           (SW_JACK_PHYSICAL_INSERT < nbits && bit(sw, SW_JACK_PHYSICAL_INSERT));
}

/* As buttons.c's: a device by path, or "name:<its name>" (EVIOCGNAME), the event number depending on the probe order */
static int open_input(const char *spec)
{
    if (strncmp(spec, "name:", 5)) return open(spec, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    const char *dir = getenv("HASSMIC_INPUT_DIR");
    for (int i = 0; i < 32; i++) {
        char path[160], name[128] = "";
        snprintf(path, sizeof path, "%s/event%d", dir ? dir : "/dev/input", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0 && !strcmp(name, spec + 5)) return fd;
        close(fd);
    }
    errno = ENOENT;
    return -1;
}

static int read_switches(int fd)
{
    unsigned long sw[LONGS] = { 0 };
    if (ioctl(fd, EVIOCGSW(sizeof sw), sw) < 0) return -1;
    return jack_state_from_bits(sw, SW_MAX + 1);
}

static int read_fake(void)
{
    char c[2] = "";
    FILE *f = fopen(fake, "r");
    if (!f) return -1;
    size_t n = fread(c, 1, 1, f);
    fclose(f);
    return n == 1 && (c[0] == '0' || c[0] == '1') ? c[0] - '0' : -1;
}

static void probe(void)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &a);
    pthread_condattr_destroy(&a);

    fake = getenv("HASSMIC_FAKE_JACK");
    if (fake) { present = 1; fprintf(stderr, "audio jack: the stand-in %s\n", fake); return; }
    if (!board.jack_input) return;
    int fd = open_input(board.jack_input);
    if (fd < 0) { fprintf(stderr, "audio jack: %s not found\n", board.jack_input); return; }
    unsigned long bits[LONGS] = { 0 };
    present = ioctl(fd, EVIOCGBIT(EV_SW, sizeof bits), bits) >= 0 && jack_state_from_bits(bits, SW_MAX + 1);
    close(fd);
    fprintf(stderr, "audio jack: %s\n", present ? "available" : "the device has no insertion switch");
}

int jack_present(void)
{
    pthread_once(&once, probe);
    return present;
}

int jack_enable(int set)
{
    pthread_once(&once, probe);
    pthread_mutex_lock(&mu);
    if (set >= 0 && (set != 0) != enabled) {
        /* nothing of before is told again: Home Assistant asks for every state as it comes back, maybe before the
         * thread looked */
        enabled = set != 0;
        state = -1;
        if (enabled) ons++;
        pthread_cond_signal(&cv);
        fprintf(stderr, "audio jack: switched %s\n", enabled ? "on" : "off");
    }
    int on = enabled;
    pthread_mutex_unlock(&mu);
    return on;
}

int jack_state(void)
{
    pthread_mutex_lock(&mu);
    int s = enabled ? state : -1;
    pthread_mutex_unlock(&mu);
    return s;
}

/* What the thread found, for the start it belongs to (a switch since: dropped); changed() when it differs */
static void put(unsigned on, int s)
{
    pthread_mutex_lock(&mu);
    int tell = enabled && ons == on && state != s;
    if (tell) state = s;
    pthread_mutex_unlock(&mu);
    if (!tell) return;
    fprintf(stderr, "audio jack: %s\n", s > 0 ? "a plug in" : s == 0 ? "no plug" : "unknown, the device is gone");
    if (on_change) on_change();
}

/* Waits up to ms (or until a switch: off, or off and on again); 1 while the start `on` still holds */
static int still(unsigned on, int ms)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += ms / 1000; t.tv_nsec += (ms % 1000) * 1000000L;
    if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&mu);
    while (enabled && ons == on && ms > 0 && pthread_cond_timedwait(&cv, &mu, &t) != ETIMEDOUT) {}
    int ok = enabled && ons == on;
    pthread_mutex_unlock(&mu);
    return ok;
}

/* One start's looks at the device, until it is switched off or the device goes */
static void watch(unsigned on)
{
    if (fake) {
        do put(on, read_fake()); while (still(on, FAKE_MS));
        return;
    }
    int fd = open_input(board.jack_input);
    if (fd < 0) { put(on, -1); still(on, RETRY_MS); return; }
    put(on, read_switches(fd));
    for (;;) {
        /* a second at most between looks at the switch: poll() wakes for the device only */
        struct pollfd p = { .fd = fd, .events = POLLIN };
        int r = poll(&p, 1, 1000);
        if (!still(on, 0)) break;
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r == 0) continue;
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) break;
        struct input_event ev[16];
        ssize_t n;
        while ((n = read(fd, ev, sizeof ev)) > 0) {}          /* the batch drained: the state is read whole below */
        if (n < 0 && errno != EAGAIN && errno != EINTR) break;  /* ENODEV: the device went away */
        int s = read_switches(fd);
        if (s < 0) break;
        put(on, s);
    }
    close(fd);
    if (still(on, 0)) { put(on, -1); still(on, RETRY_MS); }
}

static void *thread(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&mu);
        while (!enabled) pthread_cond_wait(&cv, &mu);
        unsigned on = ons;
        pthread_mutex_unlock(&mu);
        watch(on);
    }
    return NULL;
}

void jack_start(void (*changed)(void))
{
    static int started;
    if (started || !jack_present()) return;
    started = 1;
    on_change = changed;
    pthread_t t;
    if (pthread_create(&t, NULL, thread, NULL) == 0) pthread_detach(t);
}
