/* The clock display of the Echo Dot 5 with clock (cheesecake): a matrix of 107 dots in 5 rows behind three LED driver
 * chips of 36 channels, frame_0 = the left block, frame_1 = the middle, frame_2 = the right, as the clock stands
 * upright.  The model is built with one of three drivers (LP5036, IS31FL3246, AW21036: board.display_chips), which the
 * bootloader enables by what it finds; the device tree maps their channels to the dots alike, so one map does for all.
 * Root's main.sh display_frame() gives the daemon the chips' files (device.conf DISPLAY_LEDS) and stops stock's displayd
 * (init.displayd.rc), kept down by its displayd_watch: it draws its own clock and -- the trap of the first port's night
 * (2026-12-08) -- blanks the display when the room goes dark, whatever ours drew, and the UX layer starts it again on
 * its own.  What the writes mean was measured dot by dot on a clock Dot with AW21036s that day, as scripts/led-probe.sh
 * measures the ring:
 *
 *   the walk   the display is one chain of dots the three chips carry in turn, column by column: top to bottom
 *              within a column, left to right across columns.  The chips hand it over mid-column at the seam: the
 *              top dot of the right block's first column is the middle chip's channel 35, the right chip's own run
 *              starts below it (its channels 0..3) and ends on the two dots far right of the minutes (at the top
 *              row's and the bottom row's height), its channels 34 and 35.  The left chip's channel 0 is wired to
 *              nothing (lit alone, nothing shows).  The wiring was first read half a turn around (2026-12-07): the
 *              0, 1, 2, 5 and 8 of that day's font are half-turn symmetric, and they hid that a whole evening -- remeasured
 *              row by row and a column a second across all 22, upright from the top left, 2026-12-08.
 *   the scale  a write comes back 0.9 of itself (255 as 0xe6, 10 as 9): the driver scales what it takes.
 *   the latch  writing brightness re-latches a chip: the level is written only when it changes, a frame only when its
 *              72 digits do.
 *
 * How bright: stock's own table (/system/etc/led_display_config.json), per driver and colour of the cover 133 steps of
 * the frame's value, the brightness file and a global one (AW21036: whitebalance, IS31FL3246: global_current).  The
 * drivers' brightness files are not one scale (half way up the LP5036's stands at 136, the AW21036's at 20), the
 * table's steps are; and no cover gets the full 255 in a frame (111 to 200 at the top step), so neither does it here.
 * Stock also lowers the top step while the Echo is hot (its thermal states: 119, 110 of 132); that is not done here.
 *
 * What the display shows, in order of precedence: a ringing timer's blinking 00:00 (by the second's parity), the
 * countdown of the timer that ends first, once less than an hour of it is left (both the "clock_timers" setting's, on by
 * default), the text of a "clock_show" while its hold lasts, and the face:
 * the time, or -- the "clock_face" setting's temperature mode -- the time and the last text shown taking turns, five
 * seconds each (ROTATE_S), so the clock and the weather alternate; the time alone until one arrives (an automation
 * sends the temperature as it changes; the action's hold 0: kept for this face until another show, not shown with the other).
 *
 * The time and the countdown are stock's (displayd, read out of the firmware 2026-12-27: updateFrameWithTime,
 * updateCurrentFrameLocked, the alert scheduler's 3599999 ms): its font, four dots wide; the colon in the middle column
 * and the digits outward from it, a column apart, so "12:34" fills 20 of the 21 columns; the hour's tens 0 written in the 24-hour clock and
 * left away in the 12-hour one.  A timer's countdown is minutes and seconds, two digits each, never hours: until
 * less than an hour is left the time stays.  The upper of the two dots at the far right is lit while any timer runs
 * (DisplayConfig.json's TimerIndicator); the lower is stock's for alarms, which are Home Assistant's here: never lit.
 * Shown text -- a temperature with its unit, a weather icon's name, both -- is one line of tokens drawn across all 21
 * columns, centered, in stock's font where it fits, else in a narrower one of three columns a digit.
 *
 * The level is the room's when the "clock_auto_brightness" setting is on (on by default; display_auto_level below), never
 * under the "clock_darkest" setting's, else the
 * "clock_brightness" setting's, which going to a level of its own switches auto off, as the ring's.
 * The thread works out the whole picture once a second and writes only what changed from what the chips were last
 * written: a minute's turn, a countdown's second, the hold's end, the blink and a setting's change (signalled, so each
 * lands at once) all fall out of that one compare.  A write that failed, and what somebody else wrote over ours
 * (stolen()), is written again.  The settings persist in state/config (settings.c); the time itself is root's to set
 * (clock.c, Home Assistant's): what is rendered is the system clock's localtime.
 *
 * Locks: core_lock (the timers: read first, let go) and `lock` (the settings, the text) are never held over a write or
 * a fade, which take their time; the settings' functions are called with core_lock held, so the thread never takes it
 * inside `lock`.  `paint_lock` is the writer's: the thread's, and display_shutdown's. */
#include "display.h"
#include "board.h"
#include "clock.h"
#include "core.h"
#include "json.h"
#include "logread.h"
#include "ringlive.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define LIT 255                                     /* a dot that is on, in the picture (less: a pulse's); the frame has the table's value */
#define MAXTOK 16                                   /* the widest line: 21 columns, a token at least a dot wide */
#define ROTATE_S 5                                 /* the temperature face's turns: s the time, s the shown */
#define FADE_MS 350                                /* a frame change dissolves over this, unless it ticks (below) */
#define FADE_STEPS 7                               /* the fade's writes: I2C takes one in a few ms */
#ifndef CHECK_S                                    /* the unit test's own, shorter */
#define CHECK_S 5                                  /* how often to look whether somebody else wrote the chips */
#endif
#define CHECK_TRIES 5                              /* so many looks in a row that found it: */
#define CHECK_REST 12                              /* then only every so many looks' time (a minute) */

/* ---------------------------------------------------------------- the map */

/* cell[block][row][col] = chip * 36 + the channel that lights the dot, -1 none.  block 0..2 = left, middle, right as
 * the clock stands upright; row 1..5 top->bottom, col 1..7 left->right.  The right block's col 1: its top dot is the
 * seam, the middle chip's channel 35 (the chips hand the grid over there, mid-column).  Col 8 of the right block: the
 * two dots far right of the minutes, the upper stock's for timers, the lower its for alarms. */
static int cell[3][6][9];

static void map_build(void)
{
    memset(cell, -1, sizeof cell);
    /* One chain of dots, the three chips carrying it in turn (the walk, above): the left chip (frame_0, chip 2) opens
     * it -- its channel 0 is wired to nothing --, the middle (frame_1, chip 1) hands it to the right (frame_2, chip 0)
     * at the seam, and the right chip ends it on the two dots.  Row by row across all 22 columns and a column a
     * second, upright from the top left (2026-12-08). */
    for (int r = 1; r <= 5; r++) {
        for (int c = 1; c <= 7; c++) {
            cell[0][r][c] = 72 + 5 * (c - 1) + r;       /* the left chip: channels 1..35 */
            cell[1][r][c] = 36 + 5 * (c - 1) + r - 1;   /* the middle chip: channels 0..34 */
        }
        cell[2][r][1] = r == 1 ? 36 + 35 : r - 2;      /* the seam (the middle chip's 35), then the right chip's 0..3 */
        for (int c = 2; c <= 7; c++)
            cell[2][r][c] = 4 + 5 * (c - 2) + r - 1;    /* the right chip: channels 4..33 */
    }
    cell[2][1][8] = 34;                                /* the two dots far right of the minutes: */
    cell[2][5][8] = 35;                                /* the upper timers', the lower alarms' */
}

/* ---------------------------------------------------------------- the font, the icons, the face */

static int twelve_state;                           /* "clock_12h", off by default; under the lock below */

/* Five rows of '#' (a lit dot) and '.', one flat string a glyph (adjacent literals joined; the row walked as row * w).
 * F the narrow font, for text that does not fit in stock's: its "1" is a single column, mid-slot; the degree sign a
 * raised dot, one column, beside a digit it reads as "21°"; '.' a single dot at the bottom, so "0.5°" works at one row
 * of height.  W stock's, character for character (/system/etc/LEDSegmentConfig.json), the "1" three columns with its
 * stroke in the last. */
static const char *const F[] = {
    "###" "#.#" "#.#" "#.#" "###",                                    /* 0 */
    "#"   "#"   "#"   "#"   "#",                                      /* 1 */
    "###" "..#" "###" "#.." "###",                                    /* 2 */
    "###" "..#" "###" "..#" "###",                                    /* 3 */
    "#.#" "#.#" "###" "..#" "..#",                                    /* 4 */
    "###" "#.." "###" "..#" "###",                                    /* 5 */
    "###" "#.." "###" "#.#" "###",                                    /* 6 */
    "###" "..#" "..#" "..#" "..#",                                    /* 7 */
    "###" "#.#" "###" "#.#" "###",                                    /* 8 */
    "###" "#.#" "###" "..#" "###",                                    /* 9 */
    "..." "..." "###" "..." "...",                                    /* - */
    "."   "."   "."   "."   "#",                                      /* . */
    "#"   "."   "."   "."   ".",                                      /* °: a raised dot, one column (UTF-8 c2 b0) */
    "###" "#.." "#.." "#.." "###",                                    /* C */
    "###" "#.." "##." "#.." "#..",                                    /* F */
};
static const char *const W[] = {
    "####" "#..#" "#..#" "#..#" "####",                               /* 0 */
    "..#"  "..#"  "..#"  "..#"  "..#",                                /* 1 */
    "####" "...#" "####" "#..." "####",                               /* 2 */
    "####" "...#" "####" "...#" "####",                               /* 3 */
    "#..#" "#..#" "####" "...#" "...#",                               /* 4 */
    "####" "#..." "####" "...#" "####",                               /* 5 */
    "#..." "#..." "####" "#..#" "####",                               /* 6 */
    "####" "...#" "...#" "...#" "...#",                               /* 7 */
    "####" "#..#" "####" "#..#" "####",                               /* 8 */
    "####" "#..#" "####" "...#" "...#",                               /* 9 */
    "..."  "..."  "###"  "..."  "...",                                /* - */
    "."    "."    "."    "."    "#",                                  /* . */
    "##"   "##"   ".."   ".."   "..",                                 /* ° */
    ".##." "#..#" "#..." "#..#" ".##.",                               /* C */
    "####" "#..." "###." "#..." "#...",                               /* F */
};
enum { F_MINUS = 10, F_DOT, F_DEG, F_C, F_F };
static const char COLON[] = "." "#" "." "#" ".", DASH[] = "...." "...." "####" "...." "....";

/* The weather icons, the same flat five rows (a '#' a lit dot), one line of text apiece: a disc-and-rays sun, a
 * two-bump cloud, and the cloud with what falls or lies under it -- dashes slanting for rain, a zigzag for a storm,
 * dots falling straight for snow, solid bars for fog; "partly" a small sun in the corner of a cloud.  Rain and snow
 * tell apart by the fall: slanted lines against a straight column of dots. */
struct icon { const char *name; int w; const char *pat; };
static const struct icon icons[] = {
    { "sun",    5, "#.#.#" ".###." "##.##" ".###." "#.#.#" },
    { "cloud",  7, "..###.." ".#####." "#######" "......." "......." },
    { "partly", 7, "#.#...." ".#....." "#.#.###" "...####" "...####" },
    { "rain",   7, "..###.." ".#####." "#######" ".#.#.#." "#.#.#.." },
    { "storm",  7, "..###.." ".#####." "#######" "...##.." "..##..." },
    { "snow",   7, "..###.." ".#####." "#######" ".#.#.#." ".#.#.#." },
    { "fog",    7, "..###.." ".#####." "#######" ".#####." "#######" },
};
enum { I_SUN, I_CLOUD, I_PARTLY, I_RAIN, I_STORM, I_SNOW, I_FOG };

/* The 21 columns of the three blocks as one canvas, row 0..4 top->bottom, column block * 7 + col - 1; canvas_dots()
 * walks it into the dots: the blocks' own columns, never the pair at the far right.  The thread's, under the lock */
static unsigned char canvas[5][21];

static int pat_width(const char *pat) { return (int)strlen(pat) / 5; }

static void draw(int x0, const char *pat)
{
    int w = pat_width(pat);
    for (int r = 0; r < 5; r++) for (int c = 0; c < w; c++)
        if (pat[r * w + c] == '#' && x0 + c >= 0 && x0 + c < 21) canvas[r][x0 + c] = 1;
}

static void canvas_dots(unsigned char dots[3][36])
{
    memset(dots, 0, 3 * 36);
    for (int r = 0; r < 5; r++) for (int gc = 0; gc < 21; gc++) {
        int v = canvas[r][gc] ? cell[gc / 7][r + 1][gc % 7 + 1] : -1;
        if (v >= 0) dots[v / 36][v % 36] = LIT;
    }
}

/* Two numbers about the colon, as stock places them: the colon in the middle column, each digit a column from its
 * neighbour on the colon's side (the "1", a column narrower, moves what is outside it in by one).  LEFT -1: dashes.  LEAD: a
 * left number under ten with its 0 */
static void pair_dots(int left, int right, int lead, unsigned char dots[3][36])
{
    const char *d[4] = { DASH, DASH, DASH, DASH };
    int x = 21 / 2;
    if (left >= 0) { d[0] = left >= 10 || lead ? W[left / 10] : NULL; d[1] = W[left % 10]; d[2] = W[right / 10]; d[3] = W[right % 10]; }
    memset(canvas, 0, sizeof canvas);
    draw(x, COLON);
    draw(x + 2, d[2]); draw(x + 2 + pat_width(d[2]) + 1, d[3]);
    x -= 1 + pat_width(d[1]); draw(x, d[1]);
    if (d[0]) draw(x - 1 - pat_width(d[0]), d[0]);
    canvas_dots(dots);
}

/* The time.  TM NULL: no time known (time_known), dashes in the digits' places (an owner's clock Dot showed a wrong time
 * after each restart until Home Assistant's came; dark would look broken) */
static void face(struct tm *tm, unsigned char dots[3][36])
{
    if (!tm) pair_dots(-1, -1, 0, dots);
    else if (twelve_state) pair_dots(tm->tm_hour % 12 ? tm->tm_hour % 12 : 12, tm->tm_min, 0, dots);     /* 12 at noon and midnight */
    else pair_dots(tm->tm_hour, tm->tm_min, 1, dots);
}

/* ---------------------------------------------------------------- shown text: tokens, the canvas */

/* A shown line's piece: a font glyph or an icon.  is_icon picks idx's table. */
struct tok { unsigned char is_icon, idx; };

static const char *tok_pat(const struct tok *t, int wide)
{
    return t->is_icon ? icons[t->idx].pat : wide ? W[t->idx] : F[t->idx];
}

static int tok_width(const struct tok *t, int wide) { return t->is_icon ? icons[t->idx].w : pat_width(tok_pat(t, wide)); }

/* What a token takes of the line: its width, but a narrow digit three columns whatever its glyph -- a "1" mid-slot */
static int tok_slot(const struct tok *t, int wide)
{
    return !t->is_icon && t->idx <= 9 && !wide ? 3 : tok_width(t, wide);
}

/* the line's: one empty column between two tokens */
static int line_width(const struct tok *t, int n, int wide)
{
    int w = n - 1;
    for (int i = 0; i < n; i++) w += tok_slot(&t[i], wide);
    return w;
}

/* Text into tokens: digits, '-', '.', 'C'/'F', the degree (UTF-8 c2 b0) and the icons by name (any case).  An icon's
 * name wins over a unit letter where both could start ("cloud" over "c"), a letter that names no icon is a unit only
 * alone.  -1 and ERR when a run of spaces is all there is, something is not of these, or the line would not fit:
 * tokens one empty column apart in the narrow font, 21 columns the canvas has. */
static int parse_text(const char *text, struct tok *out, int max, char *err, size_t cap)
{
    const char *p = text;
    int n = 0;
    if (!text || !*text) { snprintf(err, cap, "nothing to show"); return -1; }
    while (*p) {
        struct tok t;
        if (*p == ' ') { p++; continue; }               /* runs of spaces: the gap between two tokens, no more */
        if (*p >= '0' && *p <= '9') { t.is_icon = 0; t.idx = (unsigned char)(*p - '0'); p++; }
        else if (*p == '-') { t.is_icon = 0; t.idx = F_MINUS; p++; }
        else if (*p == '.') { t.is_icon = 0; t.idx = F_DOT; p++; }
        else if ((unsigned char)p[0] == 0xc2 && (unsigned char)p[1] == 0xb0) { t.is_icon = 0; t.idx = F_DEG; p += 2; }
        else {
            int m = -1;
            for (int i = 0; i < (int)(sizeof icons / sizeof *icons); i++)
                if (!strncasecmp(p, icons[i].name, strlen(icons[i].name))) { m = i; break; }
            if (m >= 0) { t.is_icon = 1; t.idx = (unsigned char)m; p += strlen(icons[m].name); }
            else if ((*p | 32) == 'c') { t.is_icon = 0; t.idx = F_C; p++; }
            else if ((*p | 32) == 'f') { t.is_icon = 0; t.idx = F_F; p++; }
            else { snprintf(err, cap, "nothing it can show from character %d of the text on", (int)(p - text) + 1); return -1; }
        }
        if (n >= max) { snprintf(err, cap, "too many tokens"); return -1; }
        out[n++] = t;
    }
    if (!n) { snprintf(err, cap, "nothing to show"); return -1; }
    int w = line_width(out, n, 0);
    if (w > 21) { snprintf(err, cap, "too wide: %d dots where 21 fit", w); return -1; }
    return n;
}

static void compose_tokens(const struct tok *t, int n, unsigned char dots[3][36])
{
    int wide = line_width(t, n, 1) <= 21, x = (21 - line_width(t, n, wide)) / 2;      /* (parse_text: the narrow one fits) */
    memset(canvas, 0, sizeof canvas);
    for (int i = 0; i < n; i++) {
        int slot = tok_slot(&t[i], wide);
        draw(x + (slot - tok_width(&t[i], wide)) / 2, tok_pat(&t[i], wide));
        x += slot + 1;
    }
    canvas_dots(dots);
}

/* What is left of a timer, "05:23", rounded up to the second: it reads as a whole one until it is gone.  Under an hour
 * (TIMER_SHOWN_MS, stock's); the first second of it is 59:59 */
#define TIMER_SHOWN_MS 3600000
static void countdown(long long left_ms, unsigned char dots[3][36])
{
    int s = left_ms > 0 ? (int)((left_ms + 999) / 1000) : 0;
    if (s > 3599) s = 3599;
    pair_dots(s / 60, s % 60, 1, dots);
}

/* A ringing timer's 00:00 pulses, as stock's (displayd 0x27984: an animation of four times without an end): lit, out,
 * dark, in, the two fades in even steps of 33 ms.  0..LIT at MS since it began to ring; NEXT: ms until it changes */
static int pulse(long long ms, int *next)
{
    enum { HOLD = 416, OUT = 617, DARK = 83, IN = 333, STEP = 33 };
    int t = (int)(ms % (HOLD + OUT + DARK + IN)), left;
    if (t < HOLD) { *next = HOLD - t; return LIT; }
    if ((t -= HOLD) < OUT) { left = OUT - t; *next = left < STEP ? left : STEP; return LIT * left / OUT; }
    if ((t -= OUT) < DARK) { *next = DARK - t; return 0; }
    t -= DARK; left = IN - t; *next = left < STEP ? left : STEP;
    return LIT * t / IN;
}

/* ---------------------------------------------------------------- the chips */

static const struct display_chip *chip_is;         /* the driver this Echo was built with; NULL: none, or not ours */
static char chip_dir[200];                         /* where its LED class devices are */

/* A chip's file.  chip 0..2 as the map counts them: right, middle, left = the class's frame_2, frame_1, frame_0 */
static void chip_path(char *out, size_t cap, const char *led, int chip, const char *file)
{
    snprintf(out, cap, "%s/%s:frame_%d/%s", chip_dir, led, 2 - chip, file);
}

/* The first driver of the board's list whose six files hassmic may write (root's main.sh display_frame() gave them; an
 * older one, or one that could not, leaves stock's clock on: then this Echo has no display of ours, no settings) */
static void find(void)
{
    const char *fake = getenv("HASSMIC_FAKE_DISPLAY");          /* tests: a folder in place of /sys/class/leds */
    snprintf(chip_dir, sizeof chip_dir, "%s", fake ? fake : "/sys/class/leds");
    for (const struct display_chip *d = board.display_chips; d && d->led; d++) {
        char f[300]; int ok = 1;
        chip_path(f, sizeof f, d->led, 2, "frame");
        if (access(f, F_OK)) continue;
        for (int c = 0; c < 3 && ok; c++) {
            chip_path(f, sizeof f, d->led, c, "frame"); ok = !access(f, W_OK);
            if (ok) { chip_path(f, sizeof f, d->led, c, "brightness"); ok = !access(f, W_OK); }
        }
        if (ok) chip_is = d;
        else fprintf(stderr, "clock display: not here: hassmic may not write %s (root's main.sh gives it at the satellite's start)\n", f);
        return;
    }
    if (board.display_chips) fprintf(stderr, "clock display: not here: none of the board's LED drivers is there\n");
}

int display_present(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, find);
    return chip_is != NULL;
}

/* ---------------------------------------------------------------- the brightness table */

static struct display_duty duty[DISPLAY_STEPS];

int display_table(const char *s, size_t n, const char *driver, int capcolor, struct display_duty out[DISPLAY_STEPS])
{
    struct json j = { 0 }; char want[24] = ""; int tabs = -1, ntab = 0;
    if (json_parse(&j, s, n)) { json_free(&j); return -1; }
    int caps = json_get(&j, 0, "cap_color"), list = json_get(&j, 0, "led_driver");
    if (capcolor >= 0 && json_type(&j, caps) == J_ARR)
        JSON_EACH(&j, caps, k) if (json_int(&j, json_get(&j, k, "cap_color_number"), -1) == capcolor) json_str(&j, json_get(&j, k, "color"), want, sizeof want);
    if (json_type(&j, list) == J_ARR)
        JSON_EACH(&j, list, k) if (tabs < 0 && json_streq(&j, json_get(&j, k, "driver_name"), driver)) tabs = json_get(&j, k, "brightness_table");
    if (json_type(&j, tabs) == J_OBJ) {
        for (int i = 0; i < DISPLAY_STEPS; i++) out[i] = (struct display_duty){ 255, 255, 255 };
        for (int t = json_first(&j, tabs); t >= 0 && ntab >= 0; t = json_next(&j, tabs, t)) {
            char key[24] = ""; json_str(&j, t, key, sizeof key);
            t = json_next(&j, tabs, t);             /* an object's key, then its value */
            if (t < 0) break;
            if (want[0] && strcmp(key, want)) continue;
            if (json_type(&j, t) != J_ARR || json_len(&j, t) != DISPLAY_STEPS) { ntab = -1; break; }
            int i = 0;
            JSON_EACH(&j, t, e) {
                /* (the LP5036's rows have no global_br: 255 stands, never written) */
                long long f = json_int(&j, json_get(&j, e, "intensity"), -1), b = json_int(&j, json_get(&j, e, "brightness"), -1),
                          g = json_int(&j, json_get(&j, e, "global_br"), 255);
                if (f < 1 || f > 255 || b < 1 || b > 255 || g < 1 || g > 255) { ntab = -1; break; }
                if (f < out[i].frame) out[i].frame = (unsigned char)f;      /* the cap colour unknown: the dimmer */
                if (b < out[i].bright) out[i].bright = (unsigned char)b;    /* of the tables */
                if (g < out[i].global) out[i].global = (unsigned char)g;
                i++;
            }
            if (ntab >= 0) ntab++;
        }
    }
    json_free(&j);
    return ntab > 0 ? 0 : -1;
}

/* The table of this Echo's driver and cover.  Without one (a file that is not stock's): the lowest frame value any
 * cover has, the brightness files taken as a plain scale */
static void table_load(void)
{
    char path[300], *js = NULL; size_t n = 0; int rc = -1, cc = ringlive_capcolor();
    const char *root = getenv("HASSMIC_LED_ROOT");
    snprintf(path, sizeof path, "%s/led_display_config.json", root ? root : "/system/etc");
    FILE *f = fopen(path, "r");
    if (f) {
        if ((js = malloc(1 << 18))) { n = fread(js, 1, 1 << 18, f); if (n < 1 << 18) rc = display_table(js, n, chip_is->table, cc, duty); }
        free(js); fclose(f);
    }
    if (rc) for (int i = 0; i < DISPLAY_STEPS; i++)
        duty[i] = (struct display_duty){ 111, (unsigned char)(1 + 254 * i / (DISPLAY_STEPS - 1)), 255 };
    fprintf(stderr, "clock display: %s, cap colour %d%s\n", chip_is->led, cc, rc ? ", no brightness table (led_display_config.json)" : "");
}

/* ---------------------------------------------------------------- the writer (all of it: paint_lock held) */

static pthread_mutex_t paint_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int stopping;                        /* display_shutdown: nothing is drawn any more, a fade ends */

/* Each chip's three files: open, whether what we last wrote stands (known), and what the file read right after that:
 * a write comes back scaled, so ours is only told from another's by what ours read as */
enum { W_FRAME, W_BRIGHT, W_GLOBAL, W_FILES };
static struct wfile { int fd, known, wronly; char back[80]; } wf[3][W_FILES];
static unsigned char shown[3][36];                 /* what each chip's frame was last written */
static struct display_duty shown_duty[3];          /* and its level */
static int failing;                                /* a write failed: said once, until everything is written again */
static int steals;                                 /* looks in a row that found another's writing */

static int read_back(struct wfile *w, char out[80])
{
    ssize_t n = w->fd < 0 || w->wronly ? -1 : pread(w->fd, out, 79, 0);
    if (n <= 0) return -1;
    out[n] = 0; out[strcspn(out, "\r\n")] = 0;
    return 0;
}

static int put(int chip, int what, const char *text, size_t n)
{
    struct wfile *w = &wf[chip][what];
    const char *file = what == W_FRAME ? "frame" : what == W_BRIGHT ? "brightness" : chip_is->global;
    char path[300]; int e;
    w->known = 0; w->back[0] = 0;
    chip_path(path, sizeof path, chip_is->led, chip, file);
    if (w->fd < 0) {
        w->wronly = 0;
        if ((w->fd = open(path, O_RDWR | O_CLOEXEC)) < 0) { w->wronly = 1; w->fd = open(path, O_WRONLY | O_CLOEXEC); }
    }
    if (w->fd >= 0 && pwrite(w->fd, text, n, 0) == (ssize_t)n) {
        w->known = 1;
        /* read back at once: after the fade that follows, another's writing would pass for ours.  A frame's in paint(),
         * once, right behind the last of its fade's writes */
        if (what != W_FRAME && read_back(w, w->back)) w->back[0] = 0;
        return 0;
    }
    e = errno;
    if (w->fd >= 0) { close(w->fd); w->fd = -1; }
    if (!failing) { failing = 1; fprintf(stderr, "clock display: cannot write %s: %s; tried again every second\n", path, strerror(e)); }
    return -1;
}

static int write_frame(int chip, const unsigned char dots[36])
{
    static const char hex[] = "0123456789abcdef";
    char out[73];
    for (int s = 0; s < 36; s++) { out[s * 2] = hex[dots[s] >> 4]; out[s * 2 + 1] = hex[dots[s] & 15]; }
    out[72] = '\n';
    if (put(chip, W_FRAME, out, sizeof out)) return -1;
    memcpy(shown[chip], dots, 36);
    return 0;
}

/* a chip's level: the global value as stock's HAL writes it, once per colour, then the brightness.  Bright 0: dark, the
 * global value left as it is */
static void write_duty(int chip, const struct display_duty *d)
{
    char out[24]; int n;
    if (chip_is->global && d->bright && (!wf[chip][W_GLOBAL].known || shown_duty[chip].global != d->global)) {
        n = snprintf(out, sizeof out, "%d %d %d\n", d->global, d->global, d->global);
        if (!put(chip, W_GLOBAL, out, (size_t)n)) shown_duty[chip].global = d->global;
    }
    if (!wf[chip][W_BRIGHT].known || shown_duty[chip].bright != d->bright) {
        n = snprintf(out, sizeof out, "%d\n", d->bright);
        if (!put(chip, W_BRIGHT, out, (size_t)n)) shown_duty[chip].bright = d->bright;
    }
}

/* Whether a file no longer reads as it did after our write: displayd drew between its start and root's stop of it (init
 * starts it as the boot is done, the UX layer later).  Everything is then written again.  A file that never reads the
 * same twice must not have us rewrite it every look all day: after a few in a row the looks are a minute apart.  They
 * never stop: a brightness somebody else left at 0 stayed so for good, since a new minute writes the frame alone */
static int stolen(void)
{
    char now[80]; int other = 0;
    for (int c = 0; c < 3; c++) for (int i = 0; i < W_FILES; i++)
        if (wf[c][i].known && wf[c][i].back[0] && !read_back(&wf[c][i], now) && strcmp(now, wf[c][i].back)) other = 1;
    if (!other) { steals = 0; return 0; }
    if (steals <= CHECK_TRIES) steals++;
    static int said;                                /* once a run: one that writes now and then would fill the log */
    if (!said++) fprintf(stderr, "clock display: something else wrote it, ours again\n");
    static int rests;                               /* and what the first line does not tell: it goes on */
    if (steals > CHECK_TRIES && !rests++) fprintf(stderr, "clock display: still written over, or a chip's file does not read back what was written: looked at once a minute while it goes on\n");
    for (int c = 0; c < 3; c++) for (int i = 0; i < W_FILES; i++) wf[c][i].known = 0;
    return 1;
}

/* A frame change that dissolves: FADE_STEPS writes from what the chips were last written to TO over FADE_MS, the
 * three chips stepping together (chips one after another swept the display, the right block a fade ahead of the
 * left, 2026-12-08; a run of frames that tick skips this).  A chip whose frame is not known (the first, one that
 * failed) gets its frame at once; one that fails here is left to the next second */
static void fade_all(unsigned char to[3][36])
{
    unsigned char from[3][36]; int go[3], any = 0;
    memcpy(from, shown, sizeof from);
    for (int c = 0; c < 3; c++) {
        go[c] = wf[c][W_FRAME].known && memcmp(from[c], to[c], 36);
        if (!wf[c][W_FRAME].known) write_frame(c, to[c]);
        any |= go[c];
    }
    for (int step = 1; any && step <= FADE_STEPS; step++) {
        for (int c = 0; c < 3; c++) {
            unsigned char mix[36];
            if (!go[c]) continue;                       /* this chip has nothing to dissolve */
            for (int s = 0; s < 36; s++)
                mix[s] = (unsigned char)((int)from[c][s] + ((int)to[c][s] - (int)from[c][s]) * step / FADE_STEPS);
            if (write_frame(c, mix)) go[c] = 0;
        }
        if (atomic_load(&stopping)) return;
        if (step < FADE_STEPS) usleep(FADE_MS * 1000 / FADE_STEPS);
    }
}

/* The picture (0..LIT a dot) at level 0..100 onto the chips, where it differs from what they show.  On the way up the
 * level goes first, on the way to dark the dots do: neither shows a flash of the other's */
static void paint(unsigned char dots[3][36], int level, int snap)
{
    static const struct display_duty dark = { 0, 0, 0 };
    const struct display_duty *d = level > 0 ? &duty[(level * (DISPLAY_STEPS - 1) + 50) / 100] : &dark;
    unsigned char to[3][36];
    for (int c = 0; c < 3; c++) for (int s = 0; s < 36; s++) to[c][s] = (unsigned char)((d->frame * dots[c][s] + LIT / 2) / LIT);
    if (d->bright) for (int c = 0; c < 3; c++) write_duty(c, d);
    if (!snap) fade_all(to);
    else for (int c = 0; c < 3; c++)
        if (!wf[c][W_FRAME].known || memcmp(to[c], shown[c], 36)) write_frame(c, to[c]);
    if (!d->bright) for (int c = 0; c < 3; c++) write_duty(c, d);
    int bad = 0;
    for (int c = 0; c < 3; c++) for (int i = 0; i < W_FILES; i++) {
        struct wfile *w = &wf[c][i];
        if (w->known && !w->back[0] && read_back(w, w->back)) w->back[0] = 0;
        if (!w->known && (i != W_GLOBAL || (chip_is->global && d->bright))) bad = 1;
    }
    if (failing && !bad) { failing = 0; fprintf(stderr, "clock display: written again\n"); }
}

/* ---------------------------------------------------------------- the state and the thread */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t tick = PTHREAD_COND_INITIALIZER;
static int on_state = 1, level_state = 100;        /* "clock_display", "clock_brightness": on and full */
static int mode_state = DISPLAY_CLOCK, timers_state = 1, auto_state = 1;
static int least_state = 30;                       /* "clock_darkest": auto goes no lower */
static int auto_now = -1;                          /* the level auto shows, -1 none yet */
static int poked;                                  /* a setting or a text changed: the thread draws now */
static struct tok kept[MAXTOK]; static int kept_n;   /* "clock_show" hold 0: the temperature face's line */
static struct tok held[MAXTOK]; static int held_n;   /* a hold's line, while it lasts */
static long long hold_until;                       /* when the hold ends, on the monotonic clock (ms) */
static int started, warned_empty;

static long long mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static void poke(void) { poked = 1; pthread_cond_signal(&tick); }      /* lock held */

int display_on(int set)                            /* -1 reads */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { on_state = set; poke(); set = 0; }
    else set = on_state;
    pthread_mutex_unlock(&lock);
    return set;
}

int display_level(int set)                         /* -1 reads: the owner's level, whatever auto shows */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { level_state = set > 100 ? 100 : set; auto_state = 0; poke(); set = 0; }      /* auto off, or it moves */
    else set = level_state;
    pthread_mutex_unlock(&lock);
    return set;
}

int display_mode(int set)                          /* -1 reads */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { mode_state = set ? DISPLAY_TEMPERATURE : DISPLAY_CLOCK; poke(); set = 0; }
    else set = mode_state;
    pthread_mutex_unlock(&lock);
    return set;
}

int display_timers(int set)                        /* -1 reads */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { timers_state = !!set; poke(); set = 0; }
    else set = timers_state;
    pthread_mutex_unlock(&lock);
    return set;
}

int display_auto(int set)                          /* -1 reads */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { auto_state = !!set; poke(); set = 0; }
    else set = auto_state;
    pthread_mutex_unlock(&lock);
    return set;
}

int display_least(int set)                         /* -1 reads */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { least_state = set < 1 ? 1 : set > 100 ? 100 : set; poke(); set = 0; }
    else set = least_state;
    pthread_mutex_unlock(&lock);
    return set;
}

int display_12h(int set)                            /* -1 reads */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { twelve_state = !!set; poke(); set = 0; }
    else set = twelve_state;
    pthread_mutex_unlock(&lock);
    return set;
}

int display_show(const char *text, int hold_s, char *err, size_t cap)
{
    char why[64];
    struct tok t[MAXTOK];
    if (!err || !cap) { err = why; cap = sizeof why; }
    int n = parse_text(text, t, MAXTOK, err, cap);
    if (n < 0) return -1;
    pthread_mutex_lock(&lock);
    held_n = 0;                                    /* any show ends the one before, hold or face */
    if (hold_s > 0) {
        memcpy(held, t, (size_t)n * sizeof *t); held_n = n;
        hold_until = mono_ms() + hold_s * 1000LL;
    } else {
        memcpy(kept, t, (size_t)n * sizeof *t); kept_n = n;
    }
    poke();
    pthread_mutex_unlock(&lock);
    LOGT_PRIVATE(LOG_LIGHTS, "clock display: shown \"%s\", hold %d s", text, hold_s);
    return 0;
}

/* The room's level for the sensor's lux (NAN: the sensor gives none, the setting's own stands): stock's own curve, out of
 * displayd (BrightnessManager::adjustBrightnessLocked), the lux from the same HAL's sums: step = ln(lux / 5) / (0.053 -
 * 0.0002 x its slider), cut to 0..132, the slider 50 until somebody moves it.  53 at 100 lux, 72 at 300, all of it from
 * ~1460.  At 5 lux and less stock is at its lowest step, next to nothing: LEAST is the owner's floor.
 * Moved only by 3 points or more (a sixth more or less light), so dusk does not flicker it per reading; the ends are
 * always reached */
int display_auto_level(float lux, int was, int least)
{
    float step = lux > 5 ? logf(lux / 5) / 0.043f : 0;
    int l = step >= DISPLAY_STEPS - 1 ? 100 : (int)lroundf(step * 100 / (DISPLAY_STEPS - 1));
    if (l < least) l = least;
    return was >= least && abs(l - was) < 3 && l != 100 && l != least ? was : l;
}

/* the timers as the core has them (core_lock) */
struct timers { int ringing, running; long long left, at; };    /* left: at the monotonic time at (ms); ringing: 1 + how lit its 00:00 is */
static struct timers timers_now(void)
{
    struct timers t = { 0, 0, 0, 0 };
    pthread_mutex_lock(&core_lock);
    t.ringing = core_timers_ringing(NULL, 0) > 0;
    t.running = core_timer_next(NULL, 0, NULL, &t.left) == 1;
    t.at = mono_ms();
    pthread_mutex_unlock(&core_lock);
    return t;
}

/* What the dots should be now, by precedence; under the lock.  The "clock_timers" setting holds off the ringing
 * pulse and the timers' dot too, as the Shows' "Timers on screen" does (screen.h): one setting for every timer on the
 * display.  Returns the picture's kind: 1 the countdown or the pulse -- frames that follow a clock of their own and land at
 * once, so a run of them never fades; 0 the face and the shown text, whose changes dissolve (fade_all). */
static int compose(struct tm *tm, time_t now, const struct timers *tr, unsigned char dots[3][36])
{
    int kind = 0;
    if (timers_state && tr->ringing) {
        countdown(0, dots); kind = 1;
        for (int c = 0; c < 3; c++) for (int s = 0; s < 36; s++) if (dots[c][s]) dots[c][s] = (unsigned char)(tr->ringing - 1);
    } else if (timers_state && tr->running && tr->left < TIMER_SHOWN_MS) {
        countdown(tr->left, dots); kind = 1;
    } else if (held_n && mono_ms() < hold_until) {
        compose_tokens(held, held_n, dots);
    } else {
        held_n = 0;                                          /* the hold is over */
        if (mode_state == DISPLAY_TEMPERATURE && !kept_n
            && !warned_empty) { warned_empty = 1; fprintf(stderr, "clock display: the temperature face has nothing yet, the time stays\n"); }
        if (mode_state == DISPLAY_TEMPERATURE && kept_n && (now / ROTATE_S) & 1)
            compose_tokens(kept, kept_n, dots);              /* the face takes turns: five seconds the time */
        else face(tm, dots);                                 /* (ROTATE_S), five the last thing shown */
    }
    /* (steady while the digits pulse: a group of LEDs of its own in stock's DisplayConfig.json, and a ringing timer counts) */
    if (timers_state && (tr->ringing || tr->running)) dots[cell[2][1][8] / 36][cell[2][1][8] % 36] = LIT;
    return kind;
}

/* A time to show: the clock set since boot, and a time zone.  Root sets the two in one look every 10 s, but the zone's
 * file may come after the clock's; none within ZONE_WAIT_MS (Wyoming gives none): the time in UTC.  The thread's */
#define ZONE_WAIT_MS 30000
static int time_known(void)
{
    static long long since;
    if (!clock_synced()) { since = 0; return 0; }
    if (clock_zone_set()) return 1;
    if (!since) since = mono_ms();
    return mono_ms() - since >= ZONE_WAIT_MS;
}

/* The lux through stock's low pass (displayd's AmbientLightFilter: 99 % of a change within 3 s), or somebody passing a
 * lamp moves the level.  NAN: begins anew */
static float lux_smooth(float lux)
{
    static float is = NAN; static long long at;
    long long t = mono_ms();
    is = isnan(lux) || isnan(is) ? lux : is + (lux - is) * (1 - expf(-4.605f / 3000 * (float)(t - at)));
    at = t;
    return is;
}

/* The whole picture once: what compose says and the level, onto the chips.  A run of frames that tick lands at once; a
 * change into or out of one, and every change of the face and of the shown text, dissolves.  Returns when a countdown's
 * next second begins (monotonic ms; at the wall clock's, one that changes beside it showed a second twice or skipped
 * one) or the pulse's next step, 0: neither shows */
static long long redraw(struct tm *tm, time_t now)      /* TM NULL: no time known */
{
    static int last_kind;                          /* the picture before this one ticked too: snap the ticks */
    unsigned char dots[3][36];
    struct timers tr = timers_now();
    static long long rang, lux_at; static float lux;     /* since when it rings; the room's light, once a second in a pulse */
    int level, kind = 0, step = 0;
    if (!tr.ringing) rang = 0;
    else { if (!rang) rang = tr.at; tr.ringing = 1 + pulse(tr.at - rang, &step); }
    if (!step || tr.at - lux_at >= 1000) { lux_at = tr.at; lux = lux_smooth(core_lux()); }      /* (no lock: a sysfs read) */
    pthread_mutex_lock(&lock);
    poked = 0;
    auto_now = isnan(lux) ? -1 : display_auto_level(lux, auto_now, least_state);
    level = !on_state ? 0 : auto_state && auto_now >= 0 ? auto_now : level_state;
    if (!on_state) memset(dots, 0, sizeof dots);
    else kind = compose(tm, now, &tr, dots);
    pthread_mutex_unlock(&lock);

    pthread_mutex_lock(&paint_lock);
    if (!atomic_load(&stopping)) {
        static long long looked;
        long long t = mono_ms();
        int again = 0;
        if (t - looked >= (steals > CHECK_TRIES ? CHECK_REST : 1) * CHECK_S * 1000) { looked = t; again = stolen(); }
        paint(dots, level, again || (kind && last_kind));
    }
    pthread_mutex_unlock(&paint_lock);
    last_kind = kind;
    if (kind && tr.ringing) return tr.at + step;
    return kind && tr.left > 0 ? tr.at + (tr.left - 1) % 1000 + 5 : 0;      /* (the second is rounded up) */
}

static void *display_thread(void *arg)
{
    (void)arg;
    int up = 0;                                    /* the word on the first render, and on the first with a time */
    for (;;) {
        time_t now = time(NULL);
        struct tm tm;
        /* localtime_r alone keeps the zone it saw first: Home Assistant's arrives later (clock.c, root's
         * persist.sys.timezone), and the display stayed on UTC until a restart (jwtue, on a clock Dot).  bionic's tzset
         * reads the property again when it changed.  Not setenv("TZ"): the other threads' getenv would race it, and
         * the programs hassmic starts would keep a zone since changed */
        tzset();
        localtime_r(&now, &tm);
        int known = time_known();
        long long next = redraw(known ? &tm : NULL, now);
        if (up < 2 && known) { up = 2; fprintf(stderr, "clock display: the time is %02d:%02d\n", tm.tm_hour, tm.tm_min); }
        else if (!up) { up = 1; fprintf(stderr, "clock display: the clock or its time zone is not set yet: dashes in place of the time\n"); }
        struct timespec wall, ts;
        clock_gettime(CLOCK_REALTIME, &wall);      /* the wait ends as the wall clock's next second begins, but is the */
        clock_gettime(CLOCK_MONOTONIC, &ts);       /* monotonic clock's (display_start) */
        ts.tv_nsec += 1000000000L - wall.tv_nsec;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_nsec -= 1000000000L; ts.tv_sec++; }
        if (next) { ts.tv_sec = (time_t)(next / 1000); ts.tv_nsec = (long)(next % 1000) * 1000000L; }
        pthread_mutex_lock(&lock);
        while (!poked && pthread_cond_timedwait(&tick, &lock, &ts) == 0) ;     /* a setting's signal before it */
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}

void display_start(void)
{
    pthread_t th;
    pthread_condattr_t ca;
    if (!display_present() || started) return;
    pthread_condattr_init(&ca);                        /* the tick waits the monotonic clock: a step of the wall clock */
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);   /* (Home Assistant sets it) leaves the next second a second away, */
    pthread_cond_destroy(&tick);                       /* not the step's own length away -- a backward step froze the */
    pthread_cond_init(&tick, &ca);                     /* display for as long as the clock was moved back (2026-12-08) */
    pthread_condattr_destroy(&ca);
    for (int c = 0; c < 3; c++) for (int i = 0; i < W_FILES; i++) wf[c][i].fd = -1;
    map_build();
    table_load();
    if (pthread_create(&th, NULL, display_thread, NULL)) { fprintf(stderr, "clock display: the thread did not start\n"); return; }
    pthread_detach(th);
    started = 1;
}

void display_shutdown(void)                        /* the last minute's dots off; the level stands for what wrote it */
{
    static const unsigned char dark[36];
    if (!started) return;
    atomic_store(&stopping, 1);
    pthread_mutex_lock(&paint_lock);
    for (int c = 0; c < 3; c++) write_frame(c, dark);
    pthread_mutex_unlock(&paint_lock);
}
