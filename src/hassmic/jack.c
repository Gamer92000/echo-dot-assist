/*
 * The audio jack (jack.h).  Every model with a 3.5 mm jack has MediaTek's accessory detector, Amazon's build of it
 * (platform driver "Accdet_Driver"; the Echo Dot 5 has no jack, and its kernel no such driver), which tells of a plug in
 * up to three ways, by kernel (strings of each model's boot image, 2026-12-07):
 *
 *   an input device "ACCDET" with insertion switches   laser and brownie (one kernel): SW=2080 on the Echo 4, bits 7
 *       (SW_JACK_PHYSICAL_INSERT) and 13 (SW_LINEIN_INSERT); a cable in sets bit 7 alone (the Echo 4, 2026-12-07), and
 *       where the device has bit 7 only bit 7 counts; events, so no polling
 *   the switch class's /sys/class/switch/h2w/state     biscuit, radar, donut, cupcake, checkers, cronos, crown, athena:
 *       0 none, else the kind of plug (the Echo Dot 3 and the Echo Show 5: 1 with a cable in, 2026-12-07); Android's
 *       WiredAccessoryManager reads the same file on the Shows.  Their "ACCDET" input device has keys only (EV=3)
 *   /sys/bus/platform/drivers/Accdet_Driver/accdet_plugged   all ten, "0\n" without a plug, "1\n" with one (the Echo 4,
 *       0664); the stock mixer of every Dot reads it.  A driver's attribute, there whenever the driver is built in, a
 *       jack or not: taken only with a device bound to the driver (a link in its folder, "accdet" on the Echo 4)
 *
 * taken in that order: the first is the only one with events, the second is the interface Android itself uses, the
 * third is there everywhere, but not right everywhere: the Echo Show 5 said 0 with a cable in (h2w 1).  The two files are read every second (no uevents for them: sysfs attributes without
 * sysfs_notify), a few bytes.
 *
 * A thread while the sensor is on.  The input device: the switch state read whole (EVIOCGSW) at the start and after
 * every batch of events, so a bounce or events dropped from a full queue settle to what the driver holds; the device
 * gone (an error, a hang up): unknown, opened again every 5 s.  A file that cannot be read: unknown, read again at the
 * next second.  HASSMIC_FAKE_JACK=<file> stands in for the files (tests): read as they are, every 100 ms;
 * HASSMIC_JACK_ROOT=<dir> goes in front of both files' paths and the driver's folder, HASSMIC_INPUT_DIR=<dir> stands in
 * for /dev/input (tests: which source is taken).
 */
#include "jack.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef SW_JACK_PHYSICAL_INSERT
#define SW_JACK_PHYSICAL_INSERT 0x07
#endif
#ifndef SW_LINEIN_INSERT
#define SW_LINEIN_INSERT 0x0d
#endif

#define INPUT_NAME "ACCDET"
#define H2W        "/sys/class/switch/h2w/state"
#define DRIVER     "/sys/bus/platform/drivers/Accdet_Driver"
#define PLUGGED    DRIVER "/accdet_plugged"
#define RETRY_MS   5000
#define FILE_MS    1000
#define FAKE_MS    100
#define LONGS      ((SW_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long)))

static pthread_once_t once = PTHREAD_ONCE_INIT;
static int input;                       /* set once by probe(): the input device is the source */
static unsigned long caps[LONGS];       /* its switches (EVIOCGBIT), set with input */
static const char *file;                /* else this file, read every file_ms; NULL: no jack */
static char file_path[256];
static int file_ms = FILE_MS;
/* mu, a leaf (held for no call out): whether it is on and what Home Assistant is told; cv wakes the thread at a switch */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv;
static int enabled = 0, state = -1;     /* off by default: an entity nobody asked for otherwise */
static unsigned ons;                    /* times switched on: the thread looks anew after an off and on however quick */
static void (*on_change)(void);

static int bit(const unsigned long *b, unsigned n) { return (b[n / (8 * sizeof *b)] >> (n % (8 * sizeof *b))) & 1; }

int jack_state_from_bits(const unsigned long *sw, const unsigned long *caps, unsigned nbits)
{
    /* a device with the physical switch: that switch alone.  The others say what kind of plug the driver takes it for,
     * and the Echo 4's line in is a mode (stock's app chose it), never seen set without a plug but not known not to be */
    if (caps && SW_JACK_PHYSICAL_INSERT < nbits && bit(caps, SW_JACK_PHYSICAL_INSERT))
        return bit(sw, SW_JACK_PHYSICAL_INSERT);
    /* else any insertion switch: the device is the jack's alone (headphones, a headset's mic, line out or in) */
    static const unsigned plug[] = { SW_HEADPHONE_INSERT, SW_MICROPHONE_INSERT, SW_LINEOUT_INSERT, SW_JACK_PHYSICAL_INSERT,
                                     SW_LINEIN_INSERT };
    for (size_t i = 0; i < sizeof plug / sizeof plug[0]; i++)
        if (plug[i] < nbits && bit(sw, plug[i])) return 1;
    return 0;
}

int jack_state_from_text(const char *s, size_t n)
{
    /* a whole number, then a newline or the end: 0 none, more a plug of some kind (h2w: 1 headset, 2 headphones) */
    size_t i = 0;
    long v = 0;
    if (!n || s[0] < '0' || s[0] > '9') return -1;
    for (; i < n && s[i] >= '0' && s[i] <= '9' && i < 6; i++) v = v * 10 + (s[i] - '0');
    if (i < n && s[i] != '\n') return -1;
    return v > 0;
}

static int open_input(void)
{
    const char *dir = getenv("HASSMIC_INPUT_DIR");
    for (int i = 0; i < 32; i++) {
        char path[160], name[128] = "";
        snprintf(path, sizeof path, "%s/event%d", dir ? dir : "/dev/input", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0 && !strcmp(name, INPUT_NAME)) return fd;
        close(fd);
    }
    errno = ENOENT;
    return -1;
}

static int read_switches(int fd)
{
    unsigned long sw[LONGS] = { 0 };
    if (ioctl(fd, EVIOCGSW(sizeof sw), sw) < 0) return -1;
    return jack_state_from_bits(sw, caps, SW_MAX + 1);
}

static int read_file(const char *path)
{
    char b[16];
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, b, sizeof b);
    close(fd);
    return n > 0 ? jack_state_from_text(b, (size_t)n) : -1;
}

/* A device bound to the driver: a link in its folder (but "module", the driver's own) */
static int driver_bound(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    int bound = 0;
    struct dirent *e;
    while (!bound && (e = readdir(d))) {
        struct stat st;
        if (!strcmp(e->d_name, "module")) continue;
        bound = fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(st.st_mode);
    }
    closedir(d);
    return bound;
}

static void probe(void)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &a);
    pthread_condattr_destroy(&a);

    const char *fake = getenv("HASSMIC_FAKE_JACK");
    if (fake) { file = fake; file_ms = FAKE_MS; fprintf(stderr, "audio jack: the stand-in %s\n", fake); return; }
    int fd = open_input();
    if (fd >= 0) {
        input = ioctl(fd, EVIOCGBIT(EV_SW, sizeof caps), caps) >= 0 && jack_state_from_bits(caps, NULL, SW_MAX + 1);
        close(fd);
    }
    if (!input) {
        const char *root = getenv("HASSMIC_JACK_ROOT");
        char dir[256];
        if (!root) root = "";
        snprintf(dir, sizeof dir, "%s" DRIVER, root);
        snprintf(file_path, sizeof file_path, "%s" H2W, root);
        if (access(file_path, R_OK) == 0) file = file_path;
        else {
            snprintf(file_path, sizeof file_path, "%s" PLUGGED, root);
            if (access(file_path, R_OK) == 0 && driver_bound(dir)) file = file_path;
        }
    }
    if (input) fprintf(stderr, "audio jack: input device %s\n", INPUT_NAME);
    else if (file) fprintf(stderr, "audio jack: %s\n", file);
    else fprintf(stderr, "audio jack: none on this model\n");
}

int jack_present(void)
{
    pthread_once(&once, probe);
    return input || file;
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
    fprintf(stderr, "audio jack: %s\n", s > 0 ? "a plug in" : s == 0 ? "no plug" : "unknown (the device gone or the file unreadable)");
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

/* One start's looks, until it is switched off or the input device goes */
static void watch(unsigned on)
{
    if (!input) {
        /* a file: one that cannot be read or says nothing known is unknown, and read again at the next look */
        do put(on, read_file(file)); while (still(on, file_ms));
        return;
    }
    int fd = open_input();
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
