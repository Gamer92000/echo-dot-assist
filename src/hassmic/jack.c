/*
 * Line-out jack detection (jack.h).  A poll thread watches the insertion
 * switch; after any event the whole switch state is read again (EVIOCGSW), so
 * a bounce or a batch of events settles to what the driver reports.
 */
#include "jack.h"
#include "board.h"
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#ifndef SW_JACK_PHYSICAL_INSERT
#define SW_JACK_PHYSICAL_INSERT 0x07
#endif
#ifndef SW_LINEIN_INSERT
#define SW_LINEIN_INSERT 0x0d
#endif

static atomic_int present = -1, enabled = 1, state = -1;
static void (*on_change)(void);

int jack_state_from_bits(const unsigned long *sw, unsigned nbits)
{
    int plugged = 0;
    for (unsigned b = 0; b < nbits; b++)
        if ((b == SW_LINEIN_INSERT || b == SW_JACK_PHYSICAL_INSERT) && (sw[b / (8 * sizeof *sw)] >> (b % (8 * sizeof *sw))) & 1)
            plugged = 1;
    return plugged;
}

/* 1 when the supported-switches bits (EVIOCGBIT(EV_SW)) name an insertion switch */
static int bits_have_switch(const unsigned long *bits)
{
    return ((bits[SW_LINEIN_INSERT / (8 * sizeof *bits)] >> (SW_LINEIN_INSERT % (8 * sizeof *bits))) & 1) ||
           ((bits[SW_JACK_PHYSICAL_INSERT / (8 * sizeof *bits)] >> (SW_JACK_PHYSICAL_INSERT % (8 * sizeof *bits))) & 1);
}

/* As buttons.c open_input: a device by path, or "name:<its name>" */
static int open_input(const char *spec)
{
    if (strncmp(spec, "name:", 5)) return open(spec, O_RDONLY);
    for (int i = 0; i < 64; i++) {
        char path[64], name[128];
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0 && !strcmp(name, spec + 5)) return fd;
        close(fd);
    }
    return -1;
}

static int read_state(int fd)
{
    unsigned long sw[(SW_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long))] = { 0 };
    if (ioctl(fd, EVIOCGSW(sizeof sw), sw) < 0) return -1;
    return jack_state_from_bits(sw, SW_MAX + 1);
}

int jack_present(void)
{
    if (present >= 0) return present;
    present = 0;
    if (getenv("HASSMIC_FAKE_JACK")) { present = 1; return present; }
    if (!board.jack_input) return 0;
    int fd = open_input(board.jack_input);
    if (fd < 0) return 0;
    unsigned long bits[(SW_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long))] = { 0 };
    if (ioctl(fd, EVIOCGBIT(EV_SW, sizeof bits), bits) >= 0 && bits_have_switch(bits))
        present = 1;
    close(fd);
    fprintf(stderr, "line-out jack: %s\n", present ? "available, on unless switched off" : "no insertion switch on this model");
    return present;
}

int jack_enable(int set)
{
    if (set >= 0) atomic_store(&enabled, set != 0);
    return atomic_load(&enabled);
}

int jack_state(void)
{
    if (!atomic_load(&enabled)) return -1;
    const char *fake = getenv("HASSMIC_FAKE_JACK");
    if (fake) { FILE *f = fopen(fake, "r"); char c = '0'; if (f) { if (fread(&c, 1, 1, f) != 1) c = '0'; fclose(f); } return c == '1'; }
    return atomic_load(&state);
}

static void *poll_thread(void *arg)
{
    (void)arg;
    for (;;) {
        while (!atomic_load(&enabled)) { sleep(1); }
        int fd = open_input(board.jack_input);
        if (fd < 0) { sleep(5); continue; }
        int was = read_state(fd);
        if (atomic_exchange(&state, was) != was && on_change) on_change();
        struct pollfd p = { .fd = fd, .events = POLLIN };
        while (atomic_load(&enabled) && poll(&p, 1, 1000) >= 0) {
            if (!(p.revents & POLLIN)) continue;
            struct input_event ev[16];
            ssize_t n = read(fd, ev, sizeof ev);
            if (n < (ssize_t)sizeof ev[0]) break;               /* device went away: open it anew */
            int now = read_state(fd);
            if (now >= 0 && atomic_exchange(&state, now) != now && on_change) on_change();
        }
        close(fd);
        if (atomic_load(&enabled)) sleep(5);
    }
    return NULL;
}

void jack_start(void (*changed)(void))
{
    if (!jack_present()) return;
    on_change = changed;
    pthread_t t;
    if (pthread_create(&t, NULL, poll_thread, NULL) == 0) pthread_detach(t);
}
