#include "buttons.h"
#include "board.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define SHORT_PRESS_MS 1000            /* shorter is a press, longer a hold (handler.event).  acebuttond sees the holds
                                        * too: 5 s its setup mode, 21 s its factory reset */
static int HOLD_WARN_MS = 5000;        /* action button held: the ring warns ... */
static int HOLD_RESET_MS = 10000;      /* ... and then hassmic's reset (core_reset), long before acebuttond's 21 s.
                                        * HASSMIC_HOLD_TIMES="<warn ms> <reset ms>": tests (tests/fake_improv.py) */
#define COMBO_MS       2000            /* both volume keys: stock gives that no meaning (acebuttond's are action holds) */
#define CHORD_MS        400            /* board.action_combo: the two presses this close count as one */
#define MULTI_MS        450            /* multi press: the next press this soon after the last one belongs to it; a single
                                        * press waits this long to learn it is one */


static struct button_handler handler;

static atomic_int multi_press;
int buttons_multi_press(int set) { if (set >= 0) atomic_store(&multi_press, set != 0); return atomic_load(&multi_press); }

static void taps_done(int n)           /* n presses in a row: 1 is the press itself, 2 and 3 are the handler's multi */
{
    if (n >= 2 && handler.multi) handler.multi(n > 3 ? 3 : n);
    else if (handler.action) handler.action();
}
static int muted_state;                /* latch: what was last reported; no latch: the software toggle */
static pthread_mutex_t muted_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int misto_privacy = -1;  /* -1 on other boards */

/* 1 if the kernel tells the mute state (board.privacy_state).  Without that file the mute key can only be counted, and
 * the count is wrong as soon as the latch moved while nobody counted: radar was run that way, and a daemon restarted
 * with the mics off showed unmuted from then on, every press the wrong way round. */
static int have_latch(void)
{
    static int have = -1;
    if (have < 0) have = board.privacy_latch && board.privacy_state && access(board.privacy_state, R_OK) == 0;
    return have;
}

static atomic_llong early_until;       /* until when early_state is a press's word, not the latch's (set under latch_lock) */
static atomic_int early_state;
static pthread_mutex_t latch_lock = PTHREAD_MUTEX_INITIALIZER;   /* reports leave in the order the state was read */

static long long now_ms(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* the latch itself */
static int latch_read(void)
{
    char c = '0'; int f = open(board.privacy_state, O_RDONLY);
    if (f < 0) return 0;
    if (read(f, &c, 1) != 1) c = '0';
    close(f);
    return c == '1';
}

int buttons_muted(void)
{
    int privacy = atomic_load(&misto_privacy);
    if (privacy >= 0) return privacy;
    if (!have_latch()) {               /* no sysfs truth: what we last toggled to */
        pthread_mutex_lock(&muted_lock);
        int m = muted_state;
        pthread_mutex_unlock(&muted_lock);
        return m;
    }
    long long until = atomic_load(&early_until);    /* a press ahead of the driver counts for whoever asks, too (no lock: */
    return until && now_ms() < until ? atomic_load(&early_state) : latch_read();   /* mute_changed asks from inside) */
}

/* Reports the latch when it is not what was last reported.  Input events only say when to look, and latch_poll looks
 * without one, so a lost or early event (the state read before the driver changed it) is put right a second later. */
static void latch_check(void)
{
    pthread_mutex_lock(&latch_lock);
    int now = have_latch() ? latch_read() : buttons_muted();
    if (atomic_load(&early_until)) {   /* a press was reported ahead of the driver: not taken back before it had its time */
        if (now == muted_state || now_ms() >= atomic_load(&early_until)) atomic_store(&early_until, 0);
        else { pthread_mutex_unlock(&latch_lock); return; }
    }
    if (now != muted_state) {
        muted_state = now;
        if (handler.mute_changed) handler.mute_changed(now);
    }
    pthread_mutex_unlock(&latch_lock);
}

/* board.privacy_button: the press says what the driver will report in a second, as the opposite of the state reported.
 * Presses that come while that is still due do not count (the driver does not toggle twice at once either). */
static void early_press(void)
{
    pthread_mutex_lock(&latch_lock);
    if (!atomic_load(&early_until)) {
        muted_state = !muted_state;
        atomic_store(&early_state, muted_state);
        atomic_store(&early_until, now_ms() + board.privacy_settle_ms);
        if (handler.mute_changed) handler.mute_changed(muted_state);
    }
    pthread_mutex_unlock(&latch_lock);
}

static void *button_reader(void *arg)
{
    struct input_event ev; int fd = (int)(long)arg;
    while (read(fd, &ev, sizeof ev) == sizeof ev) if (ev.type == EV_KEY && ev.value == 1) early_press();
    fprintf(stderr, "buttons: privacy button reader stopped\n");
    return NULL;
}

static void *latch_poll(void *arg)
{
    (void)arg;
    for (;;) { sleep(1); latch_check(); }
    return NULL;
}

/* An input device a reader takes over: grabbed by the reader itself (grab() may wait), named for the log */
struct input { int fd; const char *dev; };
static struct input keypads[2], privacy;
static void grab(const struct input *in);

static void *reader(void *arg)
{
    const struct input *in = arg; int rfd = in->fd;
    struct input_event ev; long long action_down = 0, vol_down[2] = { 0, 0 }; int combo_done = 0, held = 0;
    int action_told = 0, vol_told[2] = { 0, 0 };   /* this press went to handler.event already, or must not (a pair) */
    grab(in);
    int taps = 0; long long tap_at = 0;             /* short presses waiting to be told whether more follow (multi press) */
    for (;;) {
        /* Keys held: their stages are due by the clock, not by events.  The keys repeat only as long as acebuttond's
         * configuration says, not something to count on */
        long long now = now_ms(), next = -1;
        if (taps && !action_down) {
            if (now >= tap_at + MULTI_MS) { int n = taps; taps = 0; taps_done(n); continue; }
            next = tap_at + MULTI_MS;
        }
        if (action_down) {
            long long t = now - action_down;
            if (!action_told && t >= SHORT_PRESS_MS) {
                if (taps) { int n = taps; taps = 0; taps_done(n); }      /* presses, then a hold: the presses first */
                action_told = 1; if (!(handler.held && handler.held(action_down)) && handler.event) handler.event(BUTTON_ACTION, 1);
            }
            if (handler.hold && held < 2 && t >= (held ? HOLD_RESET_MS : HOLD_WARN_MS)) { held++; handler.hold(held); }
            if (!action_told) next = action_down + SHORT_PRESS_MS;
            else if (handler.hold && held < 2) next = action_down + (held ? HOLD_RESET_MS : HOLD_WARN_MS);
        }
        for (int k = 0; k < 2; k++) if (vol_down[k] && !vol_told[k]) {
            if (now - vol_down[k] >= SHORT_PRESS_MS) { vol_told[k] = 1; if (handler.event) handler.event(BUTTON_VOLUME_UP + k, 1); }
            else if (next < 0 || vol_down[k] + SHORT_PRESS_MS < next) next = vol_down[k] + SHORT_PRESS_MS;
        }
        if (next >= 0) {
            struct pollfd p = { rfd, POLLIN, 0 };
            int r = poll(&p, 1, next > now ? (int)(next - now) : 0);
            if (r == 0 || (r < 0 && errno == EINTR)) continue;             /* woke for a stage: looked at above */
        }
        if (read(rfd, &ev, sizeof ev) != sizeof ev) break;
        if (ev.type != EV_KEY) continue;
        now = now_ms();
        switch (ev.code) {
        case KEY_HELP:
            if (ev.value == 1) { action_down = now; held = 0; action_told = 0; }
            else if (ev.value == 0) {
                if (action_down && now - action_down < SHORT_PRESS_MS) {
                    if (atomic_load(&multi_press) || taps) { taps++; tap_at = now; if (taps >= 3) { taps = 0; taps_done(3); } }
                    else if (handler.action) handler.action();
                }
                else if (action_down && !action_told && !(handler.held && handler.held(action_down)) && handler.event) handler.event(BUTTON_ACTION, 1);   /* the event came first */
                if (held == 1 && handler.hold) handler.hold(0);
                action_down = 0; held = 0;
            }
            break;
        case KEY_MUTE:
            if (ev.value == 0 && handler.mute_changed) {
                if (have_latch()) { usleep(100000); latch_check(); }
                else {                  /* a plain key: toggle and report */
                    pthread_mutex_lock(&muted_lock);
                    muted_state = !muted_state;
                    int m = muted_state;
                    pthread_mutex_unlock(&muted_lock);
                    handler.mute_changed(m);
                }
            }
            break;
        case KEY_VOLUMEUP:
        case KEY_VOLUMEDOWN: {
            /* The volume steps when the key is let go within the second, as the action button acts: a hold is
             * Home Assistant's alone (volume_*_hold), and a pair changes nothing.  ~0.1 s later than on the press
             * for a tap; key repeat (2) is never a step */
            int k = ev.code == KEY_VOLUMEDOWN;
            if (ev.value == 1) {
                vol_down[k] = now; vol_told[k] = 0;
                if (vol_down[!k]) vol_told[0] = vol_told[1] = 1;            /* both down: a pair, not presses */
            } else if (ev.value == 0) {
                /* board.action_combo: the first of the two let go, both pressed together and short of the pairing
                 * hold: the action button's press.  A pair, so no volume step and no event of its own */
                long long a = vol_down[0], b = vol_down[1];
                if (board.action_combo && a && b && !combo_done && llabs(a - b) <= CHORD_MS &&
                    now - (a > b ? a : b) < SHORT_PRESS_MS && handler.action) handler.action();
                /* ... and held longer, let go before the pairing hold: the action button's 1 s hold, for what waits
                 * for one (handler.held: a copied plugin's note).  No event of its own.  Before COMBO_MS by the
                 * clock, not by combo_done alone: that is set from the keys' repeats, which come only as acebuttond's
                 * configuration has them (the comment above), and without them a pair held for five seconds, meant
                 * for pairing, was "let go before the pairing hold" and took a note off */
                else if (board.action_combo && a && b && !combo_done && llabs(a - b) <= CHORD_MS &&
                         now - (a > b ? a : b) >= SHORT_PRESS_MS && now - (a > b ? a : b) < COMBO_MS && handler.held) handler.held(a > b ? a : b);
                if (vol_down[k] && !vol_told[k]) {
                    int held = now - vol_down[k] >= SHORT_PRESS_MS;     /* the hold's deadline had not run yet */
                    if (!held && handler.volume) handler.volume(k ? -1 : 1);
                    if (handler.event) handler.event(BUTTON_VOLUME_UP + k, held);
                }
                vol_down[k] = 0; combo_done = 0;
            }
            /* both held: the repeats of the later one (every 150 ms) tell us when 2 s have passed */
            long long later = vol_down[0] > vol_down[1] ? vol_down[0] : vol_down[1];
            if (vol_down[0] && vol_down[1] && !combo_done && now - later >= COMBO_MS && handler.pair) { combo_done = 1; handler.pair(); }
        } break;
        }
    }
    fprintf(stderr, "buttons: reader stopped\n");
    return NULL;
}

/* The mute button is not on the keypad: it toggles a hardware latch, and the gpio-privacy driver reports the latch through
 * its own input device.  Whatever event arrives there, the truth is the sysfs state. */
static void *privacy_reader(void *arg)
{
    struct input_event ev; int pfd = privacy.fd;
    (void)arg;
    /* grabbed as well: the Echo Show's gating device reports KEY_POWER, and Android's framework played a stock sound
     * (a fallback ringtone, at the ring stream's level) for every press when it got the key (2026-10-13) */
    grab(&privacy);
    while (read(pfd, &ev, sizeof ev) == sizeof ev) {
        if (ev.type == EV_SYN) continue;
        usleep(50000);
        latch_check();
    }
    fprintf(stderr, "buttons: privacy reader stopped\n");
    return NULL;
}

/* An input device by path, or "name:<its name>" (EVIOCGNAME) where the event number depends on the probe order: the
 * first /dev/input/eventN of that name (HASSMIC_INPUT_DIR for tests). */
static int open_input(const char *spec)
{
    if (strncmp(spec, "name:", 5)) return open(spec, O_RDONLY);
    const char *dir = getenv("HASSMIC_INPUT_DIR");
    for (int i = 0; i < 32; i++) {
        char path[160], name[128] = ""; int fd;
        snprintf(path, sizeof path, "%s/event%d", dir ? dir : "/dev/input", i);
        if ((fd = open(path, O_RDONLY)) < 0) continue;
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0 && !strcmp(name, spec + 5)) {
            fprintf(stderr, "buttons: %s is %s\n", spec + 5, path);
            return fd;
        }
        close(fd);
    }
    errno = ENOENT;
    return -1;
}

/* The code of a key of the device that is down now (EVIOCGKEY), 0 if none is, -1 if it cannot say (not an input device:
 * the tests' FIFOs) */
static int key_down(int fd)
{
    unsigned char keys[KEY_MAX / 8 + 1];
    memset(keys, 0, sizeof keys);
    if (ioctl(fd, EVIOCGKEY(sizeof keys), keys) < 0) return -1;
    for (int i = 0; i < (int)sizeof keys; i++) if (keys[i]) return i * 8 + __builtin_ctz(keys[i]);
    return 0;
}

/* the events waiting to be read: from before the grab, so Android had them as well.  A latch change among them
 * (SW_MUTE_DEVICE on athena and cronos) is still seen: latch_poll reads the state every second */
static void drain(int fd)
{
    struct input_event ev; struct pollfd p = { fd, POLLIN, 0 };
    while (poll(&p, 1, 0) > 0 && (p.revents & POLLIN) && read(fd, &ev, sizeof ev) == sizeof ev) {}
}

/* board.grab_keys: the keys are ours alone.  A grab is the input device's, so it ends with our process.  Never with a
 * key down (issue #140): Android saw it go down, its key-up would reach us alone, and Android's input dispatcher
 * repeats a key it thinks held every 50 ms for as long as the grab lasts (volume down held while an Echo Show 5
 * started: the volume went to 0 and stayed there).  So the grab waits for every key to be up, however long, in the
 * reader's thread: until then the keys are Android's as on stock, and nothing read meanwhile is acted on.  A time limit
 * would only bring the endless repeat back for a key held longer.  Looked at again once grabbed: a key that went down
 * between the look and the grab reached Android too, so the grab is let go until it is up (a key-up without its
 * down, which may still reach us, is ignored by the readers; a whole press inside those two ioctls is not possible). */
static void grab(const struct input *in)
{
    if (!board.grab_keys) return;
    long long waited = 0;
    for (;;) {
        drain(in->fd);
        int k = key_down(in->fd);
        if (k <= 0) {                                           /* -1: grabbed as it is, as before */
            if (ioctl(in->fd, EVIOCGRAB, 1) < 0) { perror("buttons: EVIOCGRAB"); return; }
            if ((k = key_down(in->fd)) <= 0) break;
            if (ioctl(in->fd, EVIOCGRAB, 0) < 0) perror("buttons: EVIOCGRAB 0");
        }
        if (!waited) {
            waited = now_ms();
            fprintf(stderr, "buttons: %s: key %d is down, grabbed once every key is up (Android has them until then)\n", in->dev, k);
        }
        struct pollfd p = { in->fd, POLLIN, 0 };
        poll(&p, 1, 1000);                                      /* its key-up, else another look in a second */
    }
    if (waited) fprintf(stderr, "buttons: %s grabbed after %lld ms of a key down: its keys reach nothing else\n", in->dev, now_ms() - waited);
    else fprintf(stderr, "buttons: %s grabbed: its keys reach nothing else\n", in->dev);
}

static int misto_key_level(int fd, unsigned key)
{
    unsigned long keys[(KEY_MAX + 1 + 8 * sizeof(unsigned long) - 1) / (8 * sizeof(unsigned long))] = {0};
    if (ioctl(fd, EVIOCGKEY(sizeof keys), keys) < 0) return -1;
    return !!(keys[key / (8 * sizeof *keys)] & (1UL << (key % (8 * sizeof *keys))));
}

static void misto_report_privacy(int muted)
{
    if (atomic_exchange(&misto_privacy, muted) != muted && handler.mute_changed)
        handler.mute_changed(muted);
}

static void misto_privacy_sync(int fd)
{
    /* The Echo 1 privacy input holds low while muted. */
    misto_report_privacy(misto_key_level(fd, KEY_MUTE) != 1);
}

/* Echo 1 keeps buttond in charge of mute/volume. KEY_HELP's polarity is
 * board-specific: sample its idle bit at start, while the key is released.
 * Observe without EVIOCGRAB; never open the rotary encoder's event1. */
static void *misto_reader(void *arg)
{
    const struct input *in = arg;
    int idle = misto_key_level(in->fd, KEY_HELP);
    if (idle < 0) { idle = 1; fprintf(stderr, "buttons: misto cannot read idle state, default released=1\n"); }
    const char *override = getenv("HASSMIC_MISTO_ACTION_IDLE");
    if (override && (!strcmp(override, "0") || !strcmp(override, "1"))) idle = override[0] - '0';
    fprintf(stderr, "buttons: misto %s KEY_HELP=138, released=%d; observing, no grab\n", in->dev, idle);
    int down = 0; long long since = 0, last = 0;
    struct input_event ev;
    for (;;) {
        struct pollfd input = { .fd = in->fd, .events = POLLIN };
        int ready = poll(&input, 1, 1000);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || (input.revents & (POLLERR | POLLHUP | POLLNVAL))) break;
        if (!ready) { misto_privacy_sync(in->fd); continue; }
        if (read(in->fd, &ev, sizeof ev) != sizeof ev) break;
        if ((ev.type == EV_KEY && ev.code == KEY_MUTE) || (ev.type == EV_SYN && ev.code == SYN_DROPPED)) {
            misto_privacy_sync(in->fd);
            continue;
        }
        if (ev.type != EV_KEY || ev.code != KEY_HELP || (ev.value != 0 && ev.value != 1)) continue;
        long long now = now_ms();
        if (ev.value != idle) {
            if (!down) { down = 1; since = now; }
        } else if (down) {
            down = 0;
            if (now - since < SHORT_PRESS_MS && (!last || now - last >= 150)) {
                last = now;
                fprintf(stderr, "buttons: misto short action\n");
                if (handler.action) handler.action();
            }
        }
    }
    misto_report_privacy(1);
    close(in->fd);
    fprintf(stderr, "buttons: misto reader stopped\n");
    return NULL;
}

/* The original Echo voice remote is a Bluetooth HID keyboard, not the GPIO
 * keypad. It appears and disappears as it wakes and sleeps. Observe only its
 * Amazon vendor/product pair; do not grab the device from other services. */
static void *misto_remote_reader(void *arg)
{
    (void)arg;
    for (;;) {
        int fd = -1;
        for (int i = 0; i < 32; i++) {
            char path[40]; struct input_id id;
            snprintf(path, sizeof path, "/dev/input/event%d", i);
            int f = open(path, O_RDONLY | O_NONBLOCK);
            if (f < 0) continue;
            if (ioctl(f, EVIOCGID, &id) == 0 && id.bustype == BUS_BLUETOOTH &&
                id.vendor == 0x1949 && id.product == 0x0405) { fd = f; break; }
            close(f);
        }
        if (fd < 0) { sleep(2); continue; }
        fprintf(stderr, "buttons: Echo voice remote connected\n");
        for (;;) {
            struct pollfd p = { fd, POLLIN, 0 };
            int r = poll(&p, 1, 2000);
            if (r < 0 && errno == EINTR) continue;
            if (r < 0 || (p.revents & (POLLERR | POLLHUP | POLLNVAL))) break;
            if (!r || !(p.revents & POLLIN)) continue;
            struct input_event ev;
            ssize_t n = read(fd, &ev, sizeof ev);
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (n != sizeof ev) break;
            if (ev.type != EV_KEY) continue;
            if (ev.code == KEY_SEARCH) {
                if ((ev.value == 0 || ev.value == 1) && handler.remote_voice) handler.remote_voice(ev.value);
                continue;
            }
            if (ev.value != 1) continue;
            switch (ev.code) {
            case KEY_UP: if (handler.remote_volume) handler.remote_volume(1); break;
            case KEY_DOWN: if (handler.remote_volume) handler.remote_volume(-1); break;
            case KEY_KPENTER: if (handler.remote_media) handler.remote_media(0); break;
            case KEY_LEFT: if (handler.remote_media) handler.remote_media(-1); break;
            case KEY_RIGHT: if (handler.remote_media) handler.remote_media(1); break;
            }
        }
        /* A sleeping or disconnected remote may never send the key-up. */
        if (handler.remote_voice) handler.remote_voice(0);
        close(fd);
        fprintf(stderr, "buttons: Echo voice remote disconnected\n");
        sleep(1);
    }
    return NULL;
}

int buttons_start(const char *device, const struct button_handler *h)
{
    pthread_t t; int pfd, f2;
    const char *times = getenv("HASSMIC_HOLD_TIMES");
    handler = *h;
    if (times) sscanf(times, "%d %d", &HOLD_WARN_MS, &HOLD_RESET_MS);
    int misto = board.codename && !strcmp(board.codename, "misto");
    if (misto) atomic_store(&misto_privacy, 1);
    int f1 = open_input(device);
    if (f1 < 0) return -1;
    keypads[0] = (struct input){ f1, device };
    if (misto) {
        /* Fail closed until the keypad supplies a state. */
        atomic_store(&misto_privacy, misto_key_level(f1, KEY_MUTE) != 1);
        if (pthread_create(&t, NULL, misto_reader, &keypads[0])) {
            atomic_store(&misto_privacy, 1);
            close(f1);
            return -1;
        }
        pthread_detach(t);
        if (!pthread_create(&t, NULL, misto_remote_reader, NULL)) pthread_detach(t);
        else fprintf(stderr, "buttons: cannot start Echo voice remote reader\n");
        return 0;
    }
    if (board.keypad2 && (f2 = open_input(board.keypad2)) >= 0) {   /* keys split over two nodes (biscuit) */
        keypads[1] = (struct input){ f2, board.keypad2 };
        if (pthread_create(&t, NULL, reader, &keypads[1])) close(f2);
        else pthread_detach(t);
    } else if (board.keypad2) {
        fprintf(stderr, "buttons: %s not available, its keys go unnoticed\n", board.keypad2);
    }
    if (have_latch()) {
        muted_state = buttons_muted();                  /* the caller asks for the state at start itself */
        if (!pthread_create(&t, NULL, latch_poll, NULL)) pthread_detach(t);
    } else if (board.privacy_latch) {
        fprintf(stderr, "buttons: %s not readable, counting presses of the mute key instead\n", board.privacy_state);
    }
    if (have_latch() && board.privacy_button && board.privacy_settle_ms > 0) {   /* not grabbed: Android's own handling stays */
        int bfd = open_input(board.privacy_button);
        if (bfd < 0) fprintf(stderr, "buttons: %s not available, the mute button is noticed with the latch\n", board.privacy_button);
        else if (pthread_create(&t, NULL, button_reader, (void *)(long)bfd)) close(bfd);
        else pthread_detach(t);
    }
    if (!board.privacy_input) pfd = -1;
    else if ((pfd = open_input(board.privacy_input)) < 0) fprintf(stderr, "buttons: %s not available, mute button changes go unnoticed\n", board.privacy_input);
    else if (privacy = (struct input){ pfd, board.privacy_input }, pthread_create(&t, NULL, privacy_reader, NULL)) close(pfd);
    else pthread_detach(t);
    if (pthread_create(&t, NULL, reader, &keypads[0])) return -1;
    pthread_detach(t);
    return 0;
}
