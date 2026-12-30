/* The clock display (display.c) on stand-ins of the LED class's files: which driver is taken, stock's brightness table,
 * the map (one dot after another against the walk in display.c's head), levels, a write that fails, another's writing
 * over ours, timers, and no waiting for a fade in the settings' functions.  Linked with stubs of the core. */
#include "../../src/hassmic/board.h"
#include "../../src/hassmic/core.h"
#include "../../src/hassmic/clock.h"
#include "../../src/hassmic/display.h"
#include "../../src/hassmic/ringlive.h"
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int fails;
static void check(int ok, const char *fmt, ...)
{
    va_list a; va_start(a, fmt); printf(ok ? "ok   " : "FAIL "); vprintf(fmt, a); va_end(a); printf("\n"); fflush(stdout); fails += !ok;
}

/* ---- the core's side */
pthread_mutex_t core_lock = PTHREAD_MUTEX_INITIALIZER;
static int ringing, running, unlocked; static long long left; static _Atomic float lux = NAN; static int cap = 1;
#define LOOK (CHECK_S * 1000)                      /* the Makefile's, for display.c too */
static long long ends;                             /* the timer runs: when it ends */
static long long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static void held(void) { if (!pthread_mutex_trylock(&core_lock)) { unlocked = 1; pthread_mutex_unlock(&core_lock); } }
int core_timers_ringing(char *n, size_t c) { (void)n; (void)c; held(); return ringing; }
int core_timer_next(char *n, size_t c, unsigned *t, long long *l) { (void)n; (void)c; (void)t; held(); *l = ends ? ends - ms() : left; return running; }
float core_lux(void) { return lux; }
static _Atomic int synced = 1;
int clock_synced(void) { return synced; }
static _Atomic int zoned = 1;
int clock_zone_set(void) { return zoned; }
int ringlive_capcolor(void) { return cap; }
const struct board board = { .display_chips = (const struct display_chip[]){ { "lp5036", "lp5036_led_class_frame", NULL },
    { "is31fl3246", "is31fl3246", "device/global_current" }, { "aw21036", "aw21036", "device/whitebalance" }, { 0 } } };

/* ---- the files */
static char dir[60];
static void put(const char *p, const char *t) { FILE *f = fopen(p, "w"); if (f) { fputs(t, f); fclose(f); } }
static char *get(const char *p) { static char b[4][128]; static int i; char *o = b[i++ & 3]; FILE *f = fopen(p, "r"); *o = 0; if (f) { if (!fgets(o, 128, f)) *o = 0; fclose(f); } o[strcspn(o, "\n")] = 0; return o; }
static const char *file(const char *led, int frame, const char *what) { static char b[4][200]; static int i; char *o = b[i++ & 3]; snprintf(o, 200, "%s/%s:frame_%d/%s", dir, led, frame, what); return o; }
static void driver(const char *led, const char *global)
{
    for (int i = 0; i < 3; i++) {
        char p[200]; snprintf(p, sizeof p, "%s/%s:frame_%d", dir, led, i); mkdir(p, 0755);
        snprintf(p, sizeof p, "%s/%s:frame_%d/device", dir, led, i); mkdir(p, 0755);
        put(file(led, i, "frame"), "\n"); put(file(led, i, "brightness"), "77\n");
        if (global) put(file(led, i, global), "1 1 1\n");
    }
}

/* a table as stock's: per driver and colour 133 rows; frame value f, brightness 1 + i, global 100 + i */
static char js[400000]; static size_t jlen;
static void row(const char *color, int f, int global, int last)
{
    jlen += (size_t)sprintf(js + jlen, "\"%s\":[", color);
    for (int i = 0; i < DISPLAY_STEPS; i++) {
        jlen += (size_t)sprintf(js + jlen, "%s{\"intensity\":%d,\"brightness\":%d", i ? "," : "", f, 1 + i);
        if (global) jlen += (size_t)sprintf(js + jlen, ",\"global_br\":%d", 100 + i);
        jlen += (size_t)sprintf(js + jlen, "}");
    }
    jlen += (size_t)sprintf(js + jlen, last ? "]" : "],");
}
static void table(void)
{
    static const char *const d[] = { "lp5036_led_class_frame", "is31fl3246", "aw21036" };
    jlen = (size_t)sprintf(js, "{\"cap_color\":[{\"color\":\"glacier\",\"cap_color_number\":1},{\"color\":\"cloud\",\"cap_color_number\":2}],\"led_driver\":[");
    for (int i = 0; i < 3; i++) {
        jlen += (size_t)sprintf(js + jlen, "%s{\"driver_name\":\"%s\",\"brightness_table\":{", i ? "," : "", d[i]);
        row("glacier", 0xa0 + i, i > 0, 0); row("cloud", 0x60 + i, i > 0, 1);
        jlen += (size_t)sprintf(js + jlen, "}}");
    }
    jlen += (size_t)sprintf(js + jlen, "]}");
    char p[200]; snprintf(p, sizeof p, "%s/led_display_config.json", dir); put(p, js);
}

static int until(int (*f)(void), int ms) { for (int i = 0; i < ms / 10; i++) { if (f()) return 1; usleep(10000); } return f(); }

/* the lit dots as the picture: row 0..4, columns 0..20 and the two at the far right (21), read back out of the frames by
 * the walk as display.c's head words it: one chain, column by column, the left chip from its channel 1 on */
static const char *led; static int value;           /* a lit dot's */
static int dot(int r, int c)
{
    int n = c < 21 ? c * 5 + r : r == 0 ? 105 : r == 4 ? 106 : -1;      /* the dot's place in the chain */
    if (n < 0) return 0;
    n += 1;                                         /* the left chip's channel 0 is wired to nothing */
    char h[3] = { 0 }; const char *t = get(file(led, n / 36, "frame"));
    if (strlen(t) != 72) return -1;
    memcpy(h, t + n % 36 * 2, 2);
    int v = (int)strtol(h, NULL, 16);
    return !v ? 0 : v == value ? 1 : -1;            /* -1: a fade's */
}
static int level_of(int r, int c)                   /* the dot's value as written; -1: no whole frame there */
{
    int n = (c < 21 ? c * 5 + r : 105) + 1; char h[3] = { 0 }; const char *t = get(file(led, n / 36, "frame"));
    if (strlen(t) != 72) return -1;
    memcpy(h, t + n % 36 * 2, 2);
    return (int)strtol(h, NULL, 16);
}
static int only_dot(void) { for (int r = 0; r < 5; r++) for (int c = 0; c < 21; c++) if (dot(r, c)) return 0; return dot(0, 21) == 1; }
static char want_pic[5][23];
static int pic(void)
{
    for (int r = 0; r < 5; r++) for (int c = 0; c < 21; c++) if (dot(r, c) != (want_pic[r][c] == '#')) return 0;
    return 1;
}
static void want(const char *a, const char *b, const char *c, const char *d, const char *e)
{
    const char *l[5] = { a, b, c, d, e }; for (int i = 0; i < 5; i++) snprintf(want_pic[i], 23, "%-21s", l[i]);
}
static int dark(void) { for (int i = 0; i < 3; i++) { const char *t = get(file(led, i, "frame")); if (strlen(t) != 72 || strspn(t, "0") != 72) return 0; } return 1; }
static int bright_want; static int bright(void) { for (int i = 0; i < 3; i++) if (atoi(get(file(led, i, "brightness"))) != bright_want) return 0; return 1; }
static int whole(void) { return strlen(get(file(led, 0, "frame"))) == 72 && strlen(get(file(led, 1, "frame"))) == 72; }

/* one Echo: a process and a folder of its own, since display.c looks for its driver once; all at once, they mostly wait */
static void echo(void (*f)(void), const char *name, const char *global, const char *without)
{
    static int n; char p[200], top[60]; snprintf(top, sizeof top, "%s", dir);
    snprintf(dir, sizeof dir, "%.40s/%d", top, n++); mkdir(dir, 0755); table();
    if (name) driver(name, global);
    if (without) { snprintf(p, sizeof p, "%s/%s", dir, without); if (unlink(p)) fails++; }
    setenv("HASSMIC_FAKE_DISPLAY", dir, 1); setenv("HASSMIC_LED_ROOT", dir, 1);
    pid_t k = fork();
    if (!k) { fails = 0; f(); _exit(fails > 100 ? 100 : fails); }
    if (k < 0) fails++;
    snprintf(dir, sizeof dir, "%s", top);
}

static void run(const char *name, const char *global, int f)
{
    led = name; value = f; char e[80];
    check(display_present(), "%s: found", name);
    display_auto(0); display_timers(0); display_start();
    check(!display_show("21\u00b0C sun", 60, e, sizeof e), "%s: a text taken", name);
    /* 21°C sun: 3+1+3+1+1+1+3+1+5 = 19 columns, from column 1; the "1" mid-slot */
    want(" ###  #  # ### # # #", "   #  #    #    ###", " ###  #    #   ## ##", " #    #    #    ###", " ###  #    ### # # #");
    check(until(pic, 3000), "%s: 21\u00b0C sun, dot for dot, at the table's frame value %02x", name, f);
    bright_want = 133; check(until(bright, 1000), "%s: level 100: the table's top step in the brightness files", name);
    if (global) check(!strcmp(get(file(name, 0, global)), "232 232 232") && !strcmp(get(file(name, 2, global)), "232 232 232"), "%s: the global value three times, as stock's HAL", name);
    display_level(50); bright_want = 67; check(until(bright, 1500), "%s: level 50: step 66", name);
    check(display_auto(-1) == 0 && display_level(-1) == 50, "%s: a level of its own", name);
    display_level(1); bright_want = 2; check(until(bright, 1500), "%s: level 1: step 1", name);
    display_level(0); check(until(dark, 1500), "%s: level 0: dark", name);
    bright_want = 0; check(until(bright, 500), "%s: level 0: brightness 0", name);
}
static void lp(void) { run("lp5036", NULL, 0xa0); }
static void is31(void) { run("is31fl3246", "device/global_current", 0xa1); }

static void aw(void)
{
    char e[80];
    run("aw21036", "device/whitebalance", 0xa2);
    display_level(100); check(until(pic, 3000), "back at level 100");

    /* somebody else draws: ours again at the next look */
    put(file(led, 1, "frame"), "000000000000000000000000000000000000000000000000000000000000000000000000\n"); put(file(led, 1, "device/whitebalance"), "1 1 1\n");
    check(until(pic, 7000) && !strcmp(get(file(led, 1, "device/whitebalance")), "232 232 232"), "another's writing over ours: written again");

    /* and what is written while the dots dissolve after a new level: not taken for ours */
    display_level(70); usleep(150000); put(file(led, 0, "brightness"), "3\n"); bright_want = 1 + (70 * 132 + 50) / 100;
    check(until(bright, 7500), "a level written over in the middle of a fade: found");
    /* and one who keeps at it: not fought at every look, but ours again once they are done */
    display_level(50); bright_want = 1 + (50 * 132 + 50) / 100; check(until(bright, 3000), "level 50");
    int fights = 0; for (long long to = ms() + 9 * LOOK; ms() < to; usleep(10000)) if (atoi(get(file(led, 1, "brightness")))) { put(file(led, 1, "brightness"), "0\n"); fights++; }
    check(fights >= 4 && fights <= 7, "another who keeps writing: ours a few times, then a rest (%d)", fights);
    check(until(bright, 14 * LOOK), "and ours again after it, with no new level");
    display_level(100);

    /* a display off and on */
    display_on(0); check(until(dark, 1500), "off: dark");
    display_on(1); check(until(pic, 3000), "on again");

    /* a setting never waits for a fade, nor for the core's lock taken elsewhere */
    display_show("cloud", 60, e, sizeof e); usleep(50000);
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < 6; i++) { pthread_mutex_lock(&core_lock); display_mode(-1); display_level(100); pthread_mutex_unlock(&core_lock); }
    clock_gettime(CLOCK_MONOTONIC, &b);
    check((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000 < 100, "the settings do not wait for a fade");

    /* stock's font where the text fits in it: 21\u00b0C = 4+1+3+1+2+1+4 = 16 columns from column 2 */
    display_show("21\u00b0C", 60, e, sizeof e);
    want("  ####   # ##  ##", "     #   # ## #  #", "  ####   #    #", "  #      #    #  #", "  ####   #     ##");
    check(until(pic, 3000) && !dot(0, 21), "21\u00b0C alone: stock's wide digits, no timer's dot");

    /* timers, as stock: over the text, minutes and seconds about the colon in the middle, the dot at the top right */
    pthread_mutex_lock(&core_lock); running = 1; left = 64500; pthread_mutex_unlock(&core_lock);
    usleep(1200000); check(pic() && !dot(0, 21), "timers switched off: the text, no dot");
    display_timers(1);
    want(" ####   #   #### ####", " #  #   # # #  # #", " #  #   #   #  # ####", " #  #   # # #  #    #", " ####   #   #### ####");
    check(until(pic, 1500) && dot(0, 21) == 1 && !dot(4, 21), "a running timer counts: 01:05, its dot lit");
    /* counted off by the timer's own seconds: 01:04, 01:03 each a second long, whatever the wall clock's */
    pthread_mutex_lock(&core_lock); ends = ms() + 64500; pthread_mutex_unlock(&core_lock);
    want(" ####   #   #### #  #", " #  #   # # #  # #  #", " #  #   #   #  # ####", " #  #   # # #  #    #", " ####   #   ####    #");
    long long from = until(pic, 2500) ? ms() : 0;
    want(" ####   #   #### ####", " #  #   # # #  #    #", " #  #   #   #  # ####", " #  #   # # #  #    #", " ####   #   #### ####");
    int ok = from && until(pic, 1500); long long took = ms() - from;
    check(ok && llabs(ends - ms() - 63000) < 300 && took > 700 && took < 1300, "each second when the timer's own begins (%lld ms)", took);
    pthread_mutex_lock(&core_lock); ends = 0; left = 3599999; pthread_mutex_unlock(&core_lock);
    want("#### ####   #### ####", "#    #  # # #    #  #", "#### ####   #### ####", "   #    # #    #    #", "####    #   ####    #");
    check(until(pic, 2500), "just under an hour: 59:59");
    pthread_mutex_lock(&core_lock); left = 3600000; pthread_mutex_unlock(&core_lock);
    want("  ####   # ##  ##", "     #   # ## #  #", "  ####   #    #", "  #      #    #  #", "  ####   #     ##");
    check(until(pic, 3000) && dot(0, 21) == 1, "an hour and more: what showed before, and the dot");
    pthread_mutex_lock(&core_lock); running = 0; ringing = 1; pthread_mutex_unlock(&core_lock);
    want("#### ####   #### ####", "#  # #  # # #  # #  #", "#  # #  #   #  # #  #", "#  # #  # # #  # #  #", "#### ####   #### ####");
    /* stock's pulse: 416 ms lit, 617 out, 83 dark, 333 in, the dot steady.  Timed over two rounds, from the end of a dark */
    check(until(pic, 3000) && until(only_dot, 3000) && until(pic, 1500), "a ringing one: 00:00 pulses");
    int lit = 0, off = 0, mid = 0, steady = 1, n = 0, down = 0, up = 0, was = value;
    for (long long at = ms(), last = at, t; (t = ms()) < at + 2 * 1449; usleep(3000), last = t) {
        int v = level_of(0, 0), d = (int)(t - last);
        if (v < 0) continue;                        /* caught in the middle of a write */
        if (v == value) lit += d; else if (!v) off += d; else mid += d;
        if (v < was) down++;
        if (v > was) up++;
        was = v; n++;
        if (level_of(0, 21) != value) steady = 0;
    }
    check(n > 100 && lit > 700 && lit < 1100 && off > 100 && off < 420 && mid > 1500 && mid < 2100, "in stock's times (lit %d ms, dark %d, between %d)", lit, off, mid);
    check(down >= 24 && up >= 12, "in small steps (%d down, %d up)", down, up);
    check(steady, "the dot at the top right stays lit");
    pthread_mutex_lock(&core_lock); ringing = 0; pthread_mutex_unlock(&core_lock);
    check(!unlocked, "the timers are only read with the core's lock held");

    /* auto: the room's level; the owner's stands, and setting one ends auto */
    display_level(40); display_auto(1); lux = 0; bright_want = 1 + (30 * 132 + 50) / 100;
    check(until(bright, 2500) && display_level(-1) == 40 && display_auto(-1) == 1, "auto in the dark: the darkest level, 30, the owner's 40 kept");
    display_least(5); bright_want = 1 + (5 * 132 + 50) / 100; check(until(bright, 2500) && display_least(-1) == 5 && display_auto(-1) == 1, "a darkest level of the owner's: followed, auto stays");
    lux = 5000; bright_want = 133; check(until(bright, 2500), "auto in daylight: 100");
    lux = NAN; bright_want = 1 + (40 * 132 + 50) / 100; check(until(bright, 2500), "no reading: the owner's level");
    display_level(30); check(!display_auto(-1), "setting a level ends auto");

    display_shutdown(); check(dark(), "the end: dark");
    display_level(100); usleep(1300000); check(dark(), "and nothing drawn after it");
}

/* the brightness file cannot be written at first (a full device), then can: written again without another change */
static void later(void)
{
    led = "aw21036"; value = 0xa2; char b[200], g[200], e[80];
    snprintf(b, sizeof b, "%s", file(led, 1, "brightness")); snprintf(g, sizeof g, "%s", file(led, 1, "frame"));
    check(display_present(), "found");
    unlink(b); unlink(g); if (symlink("/dev/full", b) || symlink("/dev/full", g)) fails++;
    display_auto(0); display_timers(0); display_start(); display_show("8", 60, e, sizeof e);
    usleep(1500000);
    unlink(b); unlink(g); put(b, "77\n"); put(g, "\n");
    want("        ####", "        #  #", "        ####", "        #  #", "        ####");
    bright_want = 133; check(until(pic, 3000) && until(bright, 1000), "writes that failed are tried again");
}
static void nofile(void) { check(!display_present(), "a chip's file missing: no display of ours"); display_start(); }
static void none(void) { check(!display_present(), "no driver there: no display"); }
static void notable(void)
{
    led = "aw21036"; value = 111; char e[80];
    display_auto(0); display_timers(0); display_start(); display_show("8", 60, e, sizeof e);
    want("        ####", "        #  #", "        ####", "        #  #", "        ####");
    bright_want = 255; check(until(pic, 3000) && until(bright, 500), "no table: 111 a dot, brightness the plain scale");
}
/* the time as the face draws it, in a zone and out of another.  Read back by the digits' own table, two spellings of
 * the font (here from stock's LEDSegmentConfig.json: column * 5 + row of each lit dot) */
static int face_is(int h, int m, int lead)
{
    static const char *const seg[10] = { "0,1,2,3,4,5,9,10,14,15,16,17,18,19", "10,11,12,13,14", "0,2,3,4,5,7,9,10,12,14,15,16,17,19",
        "0,2,4,5,7,9,10,12,14,15,16,17,18,19", "0,1,2,7,12,15,16,17,18,19", "0,1,2,4,5,7,9,10,12,14,15,17,18,19", "0,1,2,3,4,7,9,12,14,17,18,19",
        "0,5,10,15,16,17,18,19", "0,1,2,3,4,5,7,9,10,12,14,15,16,17,18,19", "0,1,2,5,7,10,12,15,16,17,18,19" };
    int d[4] = { h >= 10 || lead ? h / 10 : -1, h % 10, m / 10, m % 10 }, x[4];
    #define WIDE(n) ((n) == 1 ? 3 : 4)
    x[1] = 9 - WIDE(d[1]); x[0] = d[0] < 0 ? 0 : x[1] - 1 - WIDE(d[0]); x[2] = 12; x[3] = 13 + WIDE(d[2]);
    for (int r = 0; r < 5; r++) memset(want_pic[r], ' ', 21);
    want_pic[1][10] = want_pic[3][10] = '#';
    for (int i = 0; i < 4; i++) for (const char *p = d[i] < 0 ? "" : seg[d[i]]; *p; p += strspn(p, ",")) { int n = (int)strtol(p, (char **)&p, 10); want_pic[n % 5][x[i] + n / 5] = '#'; }
    return pic();
}
static int twelve;
static int face_now(void);
static int face_dot(void) { return face_now() && dot(0, 21) == 1 && !dot(4, 21); }
static int face_now(void)
{
    time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    return twelve ? face_is(tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min, 0) : face_is(tm.tm_hour, tm.tm_min, 1);
}
/* TZ to the zone in which it is H o'clock now */
static void hour(int h)
{
    time_t t = time(NULL); struct tm u; gmtime_r(&t, &u); char z[20];
    snprintf(z, sizeof z, "AAA%d", (u.tm_hour - h + 36) % 24 - 12); setenv("TZ", z, 1); tzset();
}
static void clockface(void)
{
    led = "aw21036"; value = 0xa2; hour(8);
    display_auto(0); display_timers(1); display_start();
    check(until(face_now, 3000) && !dot(0, 21) && !dot(4, 21), "24-hour face: 08 with its 0, no dot at the right");
    /* a zone that arrives while it runs (on an Echo bionic's tzset reads root's property; here TZ) */
    hour(21); check(until(face_now, 3000), "a time zone that arrives later: taken without a restart");
    twelve = 1; display_12h(1); check(until(face_now, 3000) && !dot(0, 21) && !dot(4, 21), "12-hour face: 9, no 0, no dot");
    hour(0); check(until(face_now, 3000), "12-hour face: 12 at midnight");
    pthread_mutex_lock(&core_lock); running = 1; left = 7200000; pthread_mutex_unlock(&core_lock);
    /* the dot waited for (the face is there before it), and both there still later.  Waited for that time too: display.c
     * looks once a second, so a look right after the minute changed finds the last one's face (CI, 2026-12-30) */
    check(until(face_dot, 3000) && (usleep(1500000), until(face_dot, 1500)), "a timer of two hours: the time, and the dot");
    pthread_mutex_lock(&core_lock); running = 0; pthread_mutex_unlock(&core_lock);
    /* nobody set the clock: dashes; the time as soon as it is set */
    synced = 0; want("", "          #", "#### ####   #### ####", "          #", "");
    check(until(pic, 2500) && !dot(0, 21) && !dot(4, 21), "the clock not set yet: dashes, no time");
    zoned = 0; synced = 1; usleep(2200000); check(pic(), "the clock set, no zone yet: dashes still");
    zoned = 1; check(until(face_now, 3000), "both set: the time");
}

int main(void)
{
    struct display_duty d[DISPLAY_STEPS];
    snprintf(dir, sizeof dir, "/tmp/displayXXXXXX"); if (!mkdtemp(dir)) return 1;
    table();
    check(!display_table(js, jlen, "aw21036", 1, d) && d[0].frame == 0xa2 && d[0].bright == 1 && d[132].bright == 133 && d[132].global == 232, "table: the driver's, glacier");
    check(!display_table(js, jlen, "aw21036", 2, d) && d[5].frame == 0x62, "table: cloud");
    check(!display_table(js, jlen, "aw21036", -1, d) && d[5].frame == 0x62 && !display_table(js, jlen, "aw21036", 9, d) && d[5].frame == 0x62, "table: a colour not known: the dimmer");
    check(!display_table(js, jlen, "lp5036_led_class_frame", 1, d) && d[9].global == 255, "table: no global value there");
    check(display_table(js, jlen, "aw", 1, d) && display_table(js, jlen / 2, "aw21036", 1, d) && display_table("{}", 2, "aw21036", 1, d) && display_table("[1]", 3, "aw21036", 1, d), "table: not one refused");
    char *z = strstr(strstr(js, "aw21036"), "\"brightness\":9"); if (z) memcpy(z, "\"brightness\":0", 14);
    check(display_table(js, jlen, "aw21036", 1, d), "table: a value out of range refused");
    if (access("firmware/cheesecake/rootfs/system/etc/led_display_config.json", R_OK) == 0) {
        FILE *f = fopen("firmware/cheesecake/rootfs/system/etc/led_display_config.json", "r"); size_t n = fread(js, 1, sizeof js, f); fclose(f);
        for (int i = 0; board.display_chips[i].led; i++) {
            int rc = display_table(js, n, board.display_chips[i].table, 1, d);
            check(!rc && d[132].bright == 255 && d[132].global == 255 && d[132].frame >= 111 && d[132].frame < 255 && d[1].bright < d[132].bright, "stock's own table: %s", board.display_chips[i].led);
        }
    } else printf("skip stock's own table: no unpacked firmware here\n");
    /* stock's steps of 132 (displayd's formula, slider 50): 16 at 10 lux, 53 at 50, 69 at 100, 95 at 300, 132 from 1460 */
    check(display_auto_level(10, -1, 1) == 12 && display_auto_level(50, -1, 1) == 41 && display_auto_level(100, -1, 1) == 53 && display_auto_level(300, -1, 1) == 72
          && display_auto_level(1470, -1, 1) == 100 && display_auto_level(90000, 50, 1) == 100, "auto: stock's curve");
    check(display_auto_level(0, -1, 30) == 30 && display_auto_level(5, -1, 1) == 1 && display_auto_level(-1, -1, 30) == 30 && display_auto_level(10, 32, 30) == 30
          && display_auto_level(0, 20, 21) == 21 && display_auto_level(2000, 100, 100) == 100 && display_auto_level(0, -1, 100) == 100, "auto: never under the darkest level, and down to it");
    int l = display_auto_level(100, -1, 30); check(display_auto_level(105, l, 30) == l && display_auto_level(130, l, 30) > l + 2 && display_auto_level(80, l, 30) < l - 2 && display_auto_level(1500, 99, 30) == 100, "auto: moved by 3 points or more");
    int bad = 0; for (float x = 0; x < 2000; x++) if (display_auto_level(x + 1, -1, 30) < display_auto_level(x, -1, 30)) bad = 1;
    check(!bad, "auto: never dimmer in more light");

    fflush(stdout);
    echo(lp, "lp5036", NULL, NULL);
    echo(is31, "is31fl3246", "device/global_current", NULL);
    echo(aw, "aw21036", "device/whitebalance", NULL);
    echo(later, "aw21036", "device/whitebalance", NULL);
    echo(nofile, "aw21036", "device/whitebalance", "aw21036:frame_2/brightness");
    echo(none, NULL, NULL, NULL);
    echo(notable, "aw21036", "device/whitebalance", "led_display_config.json");
    echo(clockface, "aw21036", "device/whitebalance", NULL);
    for (int st; wait(&st) > 0; ) fails += WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    char c[100]; snprintf(c, sizeof c, "rm -rf %s", dir); if (system(c)) fails++;
    printf("display_test: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
