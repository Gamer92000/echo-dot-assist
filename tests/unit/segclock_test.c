/* segclock.c on the PC: the frame, the font and the brightness scale against techo5's measurements (PLAN.md "The clock
 * of the Echo Dot 4 with clock"), the 12/24-hour rule and the time text, the writer against a stand-in frame file
 * (HASSMIC_FAKE_FRAME) with and without a module brightness, the dark frame and the brightness put back on SIGTERM, a
 * failed write logged and retried, and the lp5036 frame device found on a stand-in /sys tree. */
#define _GNU_SOURCE
#include "segclock.h"
#include "board.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

const struct board board = { .clock_frame = NULL, .clock_brightness = NULL };

static int fails;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

static char dir[256];
static void put(const char *file, const char *text) { FILE *f = fopen(file, "w"); if (f) { fputs(text, f); fclose(f); } }
static void get(const char *file, char *out, size_t cap)
{
    FILE *f = fopen(file, "r");
    size_t k = f ? fread(out, 1, cap - 1, f) : 0;
    if (f) fclose(f);
    out[k] = 0;
}
static void msleep(int ms) { struct timespec t = { ms / 1000, (ms % 1000) * 1000000L }; nanosleep(&t, NULL); }
static int wait_for(const char *file, const char *want, int ms)
{
    char t[128];
    for (int i = 0; i < ms / 10; i++) { get(file, t, sizeof t); if (!strcmp(t, want)) return 1; msleep(10); }
    return 0;
}

static void pure(void)
{
    segclock_frame f, g;
    char s[2 * SEGCLOCK_LEDS + 2], err[160];

    memset(&f, 0, sizeof f);
    segclock_frame_str(&f, s);
    char zeros[2 * SEGCLOCK_LEDS + 2];
    memset(zeros, '0', 2 * SEGCLOCK_LEDS); zeros[2 * SEGCLOCK_LEDS] = '\n'; zeros[2 * SEGCLOCK_LEDS + 1] = 0;
    check(!strcmp(s, zeros) && strlen(s) == 73, "frame string: a dark frame is 72 zeros and a newline");
    memset(&f, 0xff, sizeof f);
    segclock_frame_str(&f, s);
    char fs[2 * SEGCLOCK_LEDS + 2];
    memset(fs, 'F', 2 * SEGCLOCK_LEDS); fs[2 * SEGCLOCK_LEDS] = '\n'; fs[2 * SEGCLOCK_LEDS + 1] = 0;
    check(!strcmp(s, fs), "frame string: 255 is FF, uppercase, 72 of them");
    memset(&f, 0, sizeof f); f.v[0] = 0x0a; f.v[35] = 0xf0;
    segclock_frame_str(&f, s);
    check(!strncmp(s, "0A", 2) && !strcmp(s + 70, "F0\n"), "frame string: one byte per LED id, 0 first, 35 last");

    /* "1234", colon, timer and alarm dots at 0x60: the ids and segments as walked on one unit */
    segclock_face face = { "1234", 1, 1, 1 };
    segclock_face_frame(&face, 0x60, &f);
    unsigned char want[SEGCLOCK_LEDS] = {
        0x00, 0x00,
        0x00, 0x60, 0x60, 0x00, 0x00, 0x00, 0x00,       /* 1: b, c */
        0x60, 0x60, 0x00, 0x60, 0x60, 0x00, 0x60,       /* 2: a, b, d, e, g */
        0x60, 0x60,                                     /* the colon */
        0x60, 0x60, 0x60, 0x60, 0x00, 0x00, 0x60,       /* 3: a, b, c, d, g */
        0x00, 0x60, 0x60, 0x00, 0x00, 0x60, 0x60,       /* 4: b, c, f, g */
        0x60, 0x60, 0x00, 0x00,                         /* timer dot, alarm dot */
    };
    check(!memcmp(f.v, want, SEGCLOCK_LEDS), "face frame: 1234 at 0x60 lights the segments and dots at their ids");
    segclock_face_frame(&face, 0x60, &g);
    face.colon = 0; segclock_face_frame(&face, 0x60, &g);
    check(g.v[16] == 0 && g.v[17] == 0 && g.v[2] == want[2], "face frame: no colon, the dots dark");
    face.colon = 1; face.text = "----"; face.timer = face.alarm = 0;
    segclock_face_frame(&face, 0x40, &g);
    check(g.v[2 + 6] == 0x40 && g.v[9 + 6] == 0x40 && g.v[18 + 6] == 0x40 && g.v[25 + 6] == 0x40
          && g.v[16] == 0x40 && g.v[17] == 0x40 && g.v[2] == 0, "face frame: ---- is the middle segment of each digit, the colon lit");
    face.text = "    "; face.colon = 0;
    segclock_face_frame(&face, 0x40, &g);
    check(!memcmp(g.v, (segclock_frame){ 0 }.v, SEGCLOCK_LEDS), "face frame: spaces are dark");

    /* right-aligned, the last four characters, as Go's Face.Frame */
    face = (segclock_face){ "345", 0, 0, 0 };
    segclock_face_frame(&face, 0x20, &f);
    face.text = " 345";
    segclock_face_frame(&face, 0x20, &g);
    check(!memcmp(f.v, g.v, SEGCLOCK_LEDS) && f.v[2] == 0 && f.v[9] != 0, "face frame: 345 sits in the last three digits, the first dark");
    face.text = "12345";
    segclock_face_frame(&face, 0x20, &f);
    face.text = "2345";
    segclock_face_frame(&face, 0x20, &g);
    check(!memcmp(f.v, g.v, SEGCLOCK_LEDS), "face frame: more than four characters keeps the last four");

    check(segclock_check("1234", err, sizeof err) == 0 && segclock_check("----", err, sizeof err) == 0
          && segclock_check(" 1 2", err, sizeof err) == 0 && segclock_check("", err, sizeof err) == 0,
          "check: four digits, dashes, spaces and empty are showable");
    check(segclock_check("12345", err, sizeof err) == -1 && strstr(err, "5 characters"), "check: five characters refused");
    check(segclock_check("1:34", err, sizeof err) == -1 && strstr(err, "cannot show"), "check: a colon refused");
    check(segclock_check("12a4", err, sizeof err) == -1 && strstr(err, "'a'"), "check: a letter refused");
    check(segclock_check("1\xc3\xa9" "34", err, sizeof err) == -1 && strstr(err, "U+00E9"), "check: a non-ASCII rune refused by code point");
    check(segclock_check("\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", err, sizeof err) == -1 && strstr(err, "5 characters"),
          "check: runes, not bytes, are counted");

    unsigned char seg, mod;
    segclock_drive(0x10, &seg, &mod);
    check(seg == 0x10 && mod == 255, "drive: 0x10 is the frame at 0x10, module at 255");
    segclock_drive(255, &seg, &mod);
    check(seg == 255 && mod == 255, "drive: 255 is the frame at 255, module at 255");
    segclock_drive(1, &seg, &mod);
    check(seg == 111 && mod == 7, "drive: level 1 is segments held at 111, module at 7");
    segclock_drive(15, &seg, &mod);
    check(seg == 111 && mod == 168, "drive: level 15 is segments at 111, module at 7 + 14*173/15 = 168");
    segclock_drive(8, &seg, &mod);
    check(seg == 111 && mod == 87, "drive: level 8 is segments at 111, module at 87");

    check(segclock_h12("en-US") && segclock_h12("en-CA") && segclock_h12("en-AU"), "12-hour: en-US, en-CA, en-AU");
    check(!segclock_h12("en-GB") && !segclock_h12("fr-FR") && !segclock_h12("") && !segclock_h12(NULL),
          "24-hour: en-GB, fr-FR, empty and none");

    struct tm tm; memset(&tm, 0, sizeof tm);
    char t[SEGCLOCK_DIGITS + 1];
    tm.tm_hour = 0; tm.tm_min = 0;
    segclock_time_text(&tm, 0, t); check(!strcmp(t, "0000"), "time text: 24-hour midnight is 0000");
    segclock_time_text(&tm, 1, t); check(!strcmp(t, "1200"), "time text: 12-hour midnight is 1200");
    tm.tm_hour = 12; tm.tm_min = 34;
    segclock_time_text(&tm, 1, t); check(!strcmp(t, "1234"), "time text: 12:34 is 1234");
    segclock_time_text(&tm, 0, t); check(!strcmp(t, "1234"), "time text: 24-hour 12:34 is 1234");
    tm.tm_hour = 15; tm.tm_min = 5;
    segclock_time_text(&tm, 1, t); check(!strcmp(t, "305"), "time text: 12-hour 15:05 is 305 (first digit dark)");
    segclock_time_text(&tm, 0, t); check(!strcmp(t, "1505"), "time text: 24-hour 15:05 is 1505");
    tm.tm_hour = 0; tm.tm_min = 5;
    segclock_time_text(&tm, 1, t); check(!strcmp(t, "1205"), "time text: 12-hour 00:05 is 1205");
    tm.tm_hour = 13; tm.tm_min = 0;
    segclock_time_text(&tm, 1, t); check(!strcmp(t, "100"), "time text: 12-hour 13:00 is 100");
    tm.tm_hour = 23; tm.tm_min = 59;
    segclock_time_text(&tm, 0, t); check(!strcmp(t, "2359"), "time text: 24-hour 23:59 is 2359");
    segclock_time_text(&tm, 1, t); check(!strcmp(t, "1159"), "time text: 12-hour 23:59 is 1159");

    check(!strcmp(segclock_err_none, "segclock: no lp5036 frame clock found"), "the no-clock message");
}

static void find_test(void)
{
    char root[300], p[340], link[360];
    snprintf(root, sizeof root, "%s/sys", dir); mkdir(root, 0700);
    check(segclock_find_dir(root) == NULL, "find: an empty tree has no clock");

    snprintf(p, sizeof p, "%s/0-0030", root); mkdir(p, 0700);
    snprintf(p, sizeof p, "%s/0-0030/frame", root); put(p, "");
    snprintf(p, sizeof p, "%s/0-0030/name", root); put(p, "  lp5036-frame\n");
    snprintf(p, sizeof p, "%s/0-0030/brightness", root); put(p, "");
    struct segclock_clock *c = segclock_find_dir(root);
    check(c && segclock_min_level(c) == 1, "find: lp5036-frame by name, brightness beside it");
    segclock_free(c);

    snprintf(p, sizeof p, "%s/0-0030/name", root); put(p, "other\n");
    snprintf(link, sizeof link, "%s/lp5036", root); mkdir(link, 0700);
    snprintf(p, sizeof p, "%s/0-0030/driver", root); if (symlink(link, p)) {}
    c = segclock_find_dir(root);
    check(c && segclock_min_level(c) == 1, "find: lp5036-frame by the driver bound to it");
    segclock_free(c);

    snprintf(p, sizeof p, "%s/0-0030/name", root); put(p, "other\n");
    unlink(p);
    snprintf(p, sizeof p, "%s/0-0030/driver", root); unlink(p);
    snprintf(p, sizeof p, "%s/0-0030/frame", root); unlink(p);
    check(segclock_find_dir(root) == NULL, "find: a device with no frame attribute is not the clock");

    snprintf(p, sizeof p, "%s/1-0031", root); mkdir(p, 0700);
    snprintf(p, sizeof p, "%s/1-0031/frame", root); put(p, "");
    snprintf(p, sizeof p, "%s/1-0031/name", root); put(p, "lp5036-frame\n");
    snprintf(p, sizeof p, "%s/2-0032", root); mkdir(p, 0700);
    snprintf(p, sizeof p, "%s/2-0032/frame", root); put(p, "");
    snprintf(p, sizeof p, "%s/2-0032/name", root); put(p, "lp5562\n");
    c = segclock_find_dir(root);
    check(c && segclock_min_level(c) == 0x10, "find: skips the LP5562 at another address, no brightness beside the frame");
    segclock_free(c);
}

/* ---- the writer against a stand-in frame file ---- */

static int level = 100, h12, synced = 1;
static time_t now = 1798194840;   /* whatever: set through struct tm below */
static int level_fn(void) { return level; }
static int h12_fn(void) { return h12; }
static int synced_fn(void) { return synced; }
static time_t now_fn(void) { return now; }
static void noop(int sig) { (void)sig; }

static void writer_test(void)
{
    char frame[300], bright[300], t[200], b[200], p[300];
    snprintf(frame, sizeof frame, "%s/frame", dir);
    snprintf(bright, sizeof bright, "%s/brightness", dir);
    setenv("HASSMIC_FAKE_FRAME", frame, 1);
    put(frame, "000000000000000000000000000000000000000000000000000000000000000000000000\n");
    put(bright, "FF");

    struct segclock_clock *c = segclock_new(frame);
    check(c && segclock_min_level(c) == 1, "new: brightness beside frame detected, min level 1");
    segclock_face face = { "1234", 1, 0, 0 };
    segclock_frame f;
    segclock_face_frame(&face, 255, &f);
    check(segclock_show(c, &f) == 0 && segclock_writes(c) == 1, "show: a frame written once");
    check(segclock_show(c, &f) == 0 && segclock_writes(c) == 1, "show: the same frame again is skipped");
    get(frame, t, sizeof t);
    char want[2 * SEGCLOCK_LEDS + 2];
    segclock_frame_str(&f, want);
    check(!strcmp(t, want), "show: the file holds the frame, 72 uppercase hex and a newline");

    check(segclock_show_face(c, &face, 255) == 0 && segclock_writes(c) == 1, "show_face: same frame at 255 skipped");
    get(bright, b, sizeof b);
    check(!strcmp(b, "FFFFFFFFFFFFFFFFFFFFFFFF\n"), "show_face: module brightness is FF twelve times and a newline");
    check(segclock_show_face(c, &face, 8) == 0 && segclock_writes(c) == 2, "show_face: below 0x10 the frame changes to 111");
    get(frame, t, sizeof t);
    check(!strncmp(t + 6, "6F", 2) && !strncmp(t + 18, "6F", 2), "  segments held at 111 (6F)");
    get(bright, b, sizeof b);
    check(!strcmp(b, "575757575757575757575757\n"), "  module brightness 87 (57) twelve times");
    check(segclock_show_face(c, &face, 255) == 0 && segclock_writes(c) == 3, "show_face: back to 255, the frame written again");
    check(segclock_show_face(c, &face, 255) == 0 && segclock_writes(c) == 3, "show_face: unchanged, nothing written");
    get(frame, t, sizeof t);
    check(!strncmp(t + 6, "FF", 2), "  segments back at FF");
    get(bright, b, sizeof b);
    check(!strcmp(b, "FFFFFFFFFFFFFFFFFFFFFFFF\n"), "  module brightness back at FF");
    check(segclock_show_face(c, &face, 0) == 0, "show_face: level 0 dark");
    get(frame, t, sizeof t);
    check(!strncmp(t, "000000000000000000000000000000000000000000000000000000000000000000000000", 72), "  the dark frame written");
    check(segclock_off(c) == 0, "off: the dark frame and the module brightness back");
    get(bright, b, sizeof b);
    check(!strcmp(b, "FFFFFFFFFFFFFFFFFFFFFFFF\n"), "  brightness FF");
    int w = segclock_writes(c);
    check(segclock_off(c) == 0 && segclock_writes(c) == w, "off again: nothing written");
    segclock_free(c);

    /* a clock with no brightness beside it: dimmed by the frame alone, minimum 0x10 */
    unlink(bright);
    c = segclock_new(frame);
    check(c && segclock_min_level(c) == 0x10, "new: no brightness beside frame, min level 0x10");
    check(segclock_show_face(c, &face, 8) == 0, "show_face: no brightness, level 8 written into the frame");
    get(frame, t, sizeof t);
    check(!strncmp(t + 6, "08", 2), "  the frame at 8");
    segclock_free(c);

    /* the thread: synced time, 12-hour, unsynced, level, a failed write, SIGTERM, shutdown, restart */
    put(frame, "000000000000000000000000000000000000000000000000000000000000000000000000\n");
    put(bright, "FF");
    struct tm tm; memset(&tm, 0, sizeof tm);
    tm.tm_year = 126; tm.tm_mon = 11; tm.tm_mday = 25; tm.tm_hour = 12; tm.tm_min = 34;
    now = mktime(&tm);
    struct segclock_io io = { level_fn, h12_fn, synced_fn, now_fn };
    signal(SIGTERM, noop);
    check(segclock_start(&io) == 0 && segclock_available(), "thread: started");
    char want345[2 * SEGCLOCK_LEDS + 2];
    segclock_face f1234 = { "1234", 1, 0, 0 };
    segclock_face_frame(&f1234, 255, &f);
    segclock_frame_str(&f, want345);
    check(wait_for(frame, want345, 1500), "thread: synced 12:34 shown at level 100 (FF)");
    struct stat st0, st1;
    stat(frame, &st0); msleep(1200); stat(frame, &st1);
    check(st0.st_ino == st1.st_ino, "thread: the same minute is not written again");

    tm.tm_min = 35; now = mktime(&tm);
    segclock_face f1235 = { "1235", 1, 0, 0 };
    segclock_face_frame(&f1235, 255, &f);
    segclock_frame_str(&f, want345);
    check(wait_for(frame, want345, 1500), "thread: the next minute is written");

    h12 = 1; tm.tm_hour = 15; tm.tm_min = 5; now = mktime(&tm);
    segclock_face f305 = { "305", 1, 0, 0 };
    segclock_face_frame(&f305, 255, &f);
    segclock_frame_str(&f, want345);
    check(wait_for(frame, want345, 1500), "thread: 12-hour 15:05 is 305 (first digit dark)");

    synced = 0;
    segclock_face fdash = { "----", 1, 0, 0 };
    segclock_face_frame(&fdash, 255, &f);
    segclock_frame_str(&f, want345);
    check(wait_for(frame, want345, 1500), "thread: unsynced shows --:--");

    level = 0;
    segclock_frame z; memset(&z, 0, sizeof z);
    segclock_frame_str(&z, want345);
    check(wait_for(frame, want345, 1500), "thread: level 0 is dark");

    level = 5;   /* 5 % of 255 is 12, below 0x10: segments held at 111, module at 7 + 11*173/15 = 133 */
    segclock_face_frame(&fdash, 111, &f);
    segclock_frame_str(&f, want345);
    check(wait_for(frame, want345, 1500), "thread: level 5 shows the segments held at 111 (6F)");
    get(bright, b, sizeof b);
    check(!strcmp(b, "858585858585858585858585\n"), "  module brightness 85 twelve times");

    raise(SIGTERM);
    get(frame, t, sizeof t);
    check(!strncmp(t, "000000000000000000000000000000000000000000000000000000000000000000000000", 72),
          "SIGTERM: the dark frame written before the signal goes on");
    get(bright, b, sizeof b);
    check(!strcmp(b, "FFFFFFFFFFFFFFFFFFFFFFFF\n"), "  module brightness put back at FF");
    segclock_shutdown();
    check(!segclock_available(), "shutdown: the thread ended, the clock freed");
    get(frame, t, sizeof t);
    check(!strncmp(t, "000000000000000000000000000000000000000000000000000000000000000000000000", 72), "  dark after shutdown");

    level = 100; synced = 1; h12 = 0; tm.tm_hour = 12; tm.tm_min = 35; now = mktime(&tm);
    check(segclock_start(&io) == 0 && segclock_available(), "start again after a shutdown");
    segclock_face_frame(&f1235, 255, &f);
    segclock_frame_str(&f, want345);
    check(wait_for(frame, want345, 1500), "  the time shown again");
    segclock_shutdown();

    /* a write that fails: logged, tried again, hassmic not held up */
    unlink(frame); unlink(bright);
    snprintf(p, sizeof p, "%s/notwritable", dir); mkdir(p, 0700);
    snprintf(frame, sizeof frame, "%s/notwritable/frame", dir); mkdir(frame, 0700);
    setenv("HASSMIC_FAKE_FRAME", frame, 1);
    check(segclock_start(&io) == 0 && segclock_available(), "a frame that cannot be written: started anyway");
    msleep(150);
    check(segclock_available(), "  the writer still alive after the failed write");
    segclock_shutdown();
    check(!segclock_available(), "  shut down cleanly");
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    snprintf(dir, sizeof dir, "/tmp/segclock_test.%d", (int)getpid());
    mkdir(dir, 0700);
    pure();
    find_test();
    writer_test();
    char cmd[320]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}
    printf("%s\n", fails ? "segclock: FAILED" : "segclock: all ok");
    return fails ? 1 : 0;
}
