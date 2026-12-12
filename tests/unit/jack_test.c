/* Unit tests for the audio jack (jack.c): the switch bits (every insertion switch a plug, others not; the Echo 4's
 * ACCDET mask), the files' text (h2w's kinds of plug, accdet_plugged), and the thread against HASSMIC_FAKE_JACK's
 * stand-in: off by default and unknown while off, a plug in and out told, the file gone (unknown) and back, switched
 * off and on (nothing of before told again); which source a kernel's files make it take (HASSMIC_JACK_ROOT, each case
 * in a child of its own: the probe is once a process). */
#include "jack.h"
#include <assert.h>
#include <linux/input.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static void setbit(unsigned long *sw, int b) { sw[b / (8 * sizeof *sw)] |= 1UL << (b % (8 * sizeof *sw)); }

static atomic_int changed_count;
static void on_changed(void) { atomic_fetch_add(&changed_count, 1); }
static char path[] = "/tmp/hm_jack_test_XXXXXX";

static void put(const char *s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (!s) { unlink(path); return; }
    FILE *f = fopen(tmp, "w");
    assert(f);
    fputs(s, f);
    fclose(f);
    assert(rename(tmp, path) == 0);
}

/* Up to 2 s for jack_state() to be `want` */
static int until(int want)
{
    for (int i = 0; i < 200; i++) { if (jack_state() == want) return 1; usleep(10000); }
    return 0;
}

/* Up to 2 s for changed() to have come `want` times: the thread sets the state before it calls changed() */
static int told(int want)
{
    for (int i = 0; i < 200; i++) { if (atomic_load(&changed_count) == want) return 1; usleep(10000); }
    return 0;
}

/* A kernel's files under root: h2w's state, accdet_plugged, and a link in the driver's folder (NULL: none of it) */
static void tree(const char *root, const char *h2w, const char *plugged, const char *link)
{
    char p[512];
    snprintf(p, sizeof p, "mkdir -p %s/sys/class/switch/h2w %s/sys/bus/platform/drivers/Accdet_Driver %s/input", root, root, root);
    assert(system(p) == 0);
    if (h2w) { snprintf(p, sizeof p, "%s/sys/class/switch/h2w/state", root); FILE *f = fopen(p, "w"); fputs(h2w, f); fclose(f); }
    if (plugged) { snprintf(p, sizeof p, "%s/sys/bus/platform/drivers/Accdet_Driver/accdet_plugged", root); FILE *f = fopen(p, "w"); fputs(plugged, f); fclose(f); }
    if (link) { snprintf(p, sizeof p, "%s/sys/bus/platform/drivers/Accdet_Driver/%s", root, link); assert(symlink("/nowhere", p) == 0); }
}

/* In a child: the source the probe takes under root, and what it reads: 0 none, else 1 + the state read (so 1 = present,
 * unknown; 2 none; 3 a plug) */
static int source(const char *h2w, const char *plugged, const char *link)
{
    char root[] = "/tmp/hm_jack_root_XXXXXX";
    assert(mkdtemp(root));
    tree(root, h2w, plugged, link);
    pid_t pid = fork();
    if (pid == 0) {
        char in[600];
        snprintf(in, sizeof in, "%s/input", root);
        setenv("HASSMIC_JACK_ROOT", root, 1);
        setenv("HASSMIC_INPUT_DIR", in, 1);                 /* no ACCDET there: the files decide */
        if (!jack_present()) _exit(0);
        jack_enable(1);
        jack_start(on_changed);
        for (int i = 0; i < 300 && jack_state() < 0; i++) usleep(10000);
        _exit(1 + (jack_state() >= 0 ? 1 + jack_state() : 0));
    }
    int st;
    waitpid(pid, &st, 0);
    char rm[64];
    snprintf(rm, sizeof rm, "rm -rf %s", root);
    assert(system(rm) == 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int main(void)
{
    /* which source: nothing (the Echo Dot 5); the driver's attribute alone, no device bound (a kernel with the driver and
     * no jack) or only its module link; bound (the Echo 4's "accdet"); h2w before it (the Dot 3, the Shows) */
    CHECK(source(NULL, NULL, NULL) == 0);
    CHECK(source(NULL, "0\n", NULL) == 0);
    CHECK(source(NULL, "0\n", "module") == 0);
    CHECK(source(NULL, "0\n", "accdet") == 2);
    CHECK(source(NULL, "1\n", "accdet") == 3);
    CHECK(source("2\n", "0\n", "accdet") == 3);                     /* h2w taken: a plug, though accdet_plugged says none */
    CHECK(source("0\n", NULL, NULL) == 2);
    CHECK(source("x", NULL, NULL) == 1);                              /* there, unreadable as a state: unknown */

    unsigned long sw[8] = { 0 };
    CHECK(jack_state_from_bits(sw, NULL, SW_MAX + 1) == 0);
    setbit(sw, SW_LINEIN_INSERT);
    CHECK(jack_state_from_bits(sw, NULL, SW_MAX + 1) == 1);
    memset(sw, 0, sizeof sw);
    setbit(sw, SW_JACK_PHYSICAL_INSERT);
    CHECK(jack_state_from_bits(sw, NULL, SW_MAX + 1) == 1);
    CHECK(jack_state_from_bits(sw, NULL, SW_JACK_PHYSICAL_INSERT) == 0);     /* bits past nbits are not looked at */
    memset(sw, 0, sizeof sw);
    setbit(sw, SW_HEADPHONE_INSERT);                                    /* any insertion switch: a plug */
    CHECK(jack_state_from_bits(sw, NULL, SW_MAX + 1) == 1);
    memset(sw, 0, sizeof sw);
    setbit(sw, SW_LINEOUT_INSERT);
    CHECK(jack_state_from_bits(sw, NULL, SW_MAX + 1) == 1);
    memset(sw, 0, sizeof sw);
    setbit(sw, SW_MICROPHONE_INSERT);
    CHECK(jack_state_from_bits(sw, NULL, SW_MAX + 1) == 1);
    memset(sw, 0, sizeof sw);
    setbit(sw, SW_LID);                                                 /* other switches are no plug */
    setbit(sw, SW_MUTE_DEVICE);
    setbit(sw, SW_CAMERA_LENS_COVER);
    CHECK(jack_state_from_bits(sw, NULL, SW_MAX + 1) == 0);

    CHECK(jack_state_from_text("0\n", 2) == 0);                         /* accdet_plugged, h2w: none */
    CHECK(jack_state_from_text("1\n", 2) == 1);                         /* h2w: a headset */
    CHECK(jack_state_from_text("2", 1) == 1);                           /* h2w: headphones */
    CHECK(jack_state_from_text("10\n", 3) == 1);
    CHECK(jack_state_from_text("", 0) == -1);
    CHECK(jack_state_from_text("\n", 1) == -1);
    CHECK(jack_state_from_text("gone", 4) == -1);
    CHECK(jack_state_from_text("1x", 2) == -1);
    CHECK(jack_state_from_text("-1\n", 3) == -1);
    CHECK(jack_state_from_text("1234567\n", 8) == -1);                  /* no number of that length */
    memset(sw, 0, sizeof sw);
    sw[0] = 0x2080;                                                     /* the Echo 4's ACCDET: SW=2080 */
    CHECK(jack_state_from_bits(sw, NULL, SW_MAX + 1) == 1);             /* a jack's device */
    unsigned long caps[8] = { 0x2080 }, st[8] = { 0 };
    CHECK(jack_state_from_bits(st, caps, SW_MAX + 1) == 0);
    st[0] = 0x80;                                                       /* a cable in: bit 7 alone (measured) */
    CHECK(jack_state_from_bits(st, caps, SW_MAX + 1) == 1);
    st[0] = 0x2000;                                                     /* line in without the plug's switch: none */
    CHECK(jack_state_from_bits(st, caps, SW_MAX + 1) == 0);
    caps[0] = 0x2000;                                                   /* no physical switch: line in counts */
    CHECK(jack_state_from_bits(st, caps, SW_MAX + 1) == 1);

    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    put("0");
    setenv("HASSMIC_FAKE_JACK", path, 1);
    CHECK(jack_present() == 1);
    CHECK(jack_enable(-1) == 0 && jack_state() == -1);                  /* off by default: unknown */
    jack_start(on_changed);
    usleep(300000);
    CHECK(atomic_load(&changed_count) == 0);                            /* nothing looked at while off */

    jack_enable(1);
    CHECK(until(0) && told(1));
    put("1");
    CHECK(until(1) && told(2));
    usleep(300000);
    CHECK(atomic_load(&changed_count) == 2);                            /* no change, nothing told */
    put(NULL);                                                          /* the device gone */
    CHECK(until(-1) && told(3));
    put("1");
    CHECK(until(1) && told(4));
    int n = 4;

    jack_enable(0);
    CHECK(jack_state() == -1);
    put("0");
    usleep(300000);
    CHECK(atomic_load(&changed_count) == n && jack_state() == -1);      /* nothing while off */
    jack_enable(1);
    CHECK(until(0) && told(n + 1));                                     /* looked at anew: 0, told */
    jack_enable(0); jack_enable(1);                                     /* off and on at once: looked at anew */
    CHECK(until(0));

    unlink(path);
    if (!fails) printf("jack: all passed\n");
    return fails != 0;
}
