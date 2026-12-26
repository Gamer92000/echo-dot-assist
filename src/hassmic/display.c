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
 *              0, 1, 2, 5 and 8 of the font are half-turn symmetric, and they hid that a whole evening -- remeasured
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
 * What the display shows, in order of precedence: a ringing timer's blinking 0:00 (by the second's parity), a running
 * timer's countdown (both the "clock_timers" setting's, on by default: "5:23" under an hour, "1:23:45" above), the
 * text of a "clock_show" while its hold lasts, and the face:
 * the time, or -- the "clock_face" setting's temperature mode -- the time and the last text shown taking turns, five
 * seconds each (ROTATE_S), so the clock and the weather alternate; the time alone until one arrives (an automation
 * sends the temperature as it changes; the action's hold 0: kept for this face until another show, not shown with the other).
 * The time, as stock draws it: the hour's tens and ones in the left block (a "1" a single column mid-slot: four digits
 * fit), the colon alone in the middle block's second column, the minute's tens beside it and its ones in the right
 * block, the minute's ones centered in its slot like the hour's.  Shown text -- a temperature with its unit, a
 * weather icon's name, both -- is one line of tokens drawn across all 21 columns of the three blocks, centered, a
 * digit's slot three columns wide whatever its glyph.
 *
 * The level is the room's when the "clock_auto_brightness" setting is on (on by default; auto_level below), else the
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

#define LIT 1                                       /* a dot that is on, in the picture; the frame has the table's value */
#define MAXTOK 16                                   /* the widest line: 21 columns, a token at least a dot wide */
#define ROTATE_S 5                                 /* the temperature face's turns: s the time, s the shown */
#define FADE_MS 350                                /* a frame change dissolves over this, unless it ticks (below) */
#define FADE_STEPS 7                               /* the fade's writes: I2C takes one in a few ms */
#define CHECK_S 5                                  /* how often to look whether somebody else wrote the chips */

/* ---------------------------------------------------------------- the map */

/* cell[block][row][col] = chip * 36 + the channel that lights the dot, -1 none.  block 0..2 = left, middle, right as
 * the clock stands upright; row 1..5 top->bottom, col 1..7 left->right.  The right block's col 1: its top dot is the
 * seam, the middle chip's channel 35 (the chips hand the grid over there, mid-column).  Col 8 of the right block: the
 * two dots far right of the minutes, the upper the 12-hour face's PM, the lower its AM. */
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
    cell[2][5][8] = 35;                                /* the upper PM, the lower AM */
}

/* ---------------------------------------------------------------- the font, the icons, the face */

/* The settings' values the face and the reply parser read (the thread's own, below): "clock_12h" off by default,
 * "clock_weather_replies" on. */
static int twelve_state, replies_state = 1;

/* Five rows of '#' (a lit dot) and '.', one flat string a glyph (adjacent literals joined; the row walked as row * w).
 * "1" is the single column stock draws too: four digits fit the hour.  The degree sign is a raised dot, one column,
 * beside a digit it reads as "21°"; '.' a single dot at the bottom, so "0.5°" works at one row of height. */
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
    "."   "#"   "."   "#"   ".",                                      /* : */
    "..." "..." "###" "..." "...",                                    /* - */
    "."   "."   "."   "."   "#",                                      /* . */
    "#"   "."   "."   "."   ".",                                      /* °: a raised dot, one column (UTF-8 c2 b0) */
    "###" "#.." "#.." "#.." "###",                                    /* C */
    "###" "#.." "##." "#.." "#..",                                    /* F */
};
enum { F_ONES = 1, F_COLON = 10, F_MINUS, F_DOT, F_DEG, F_C, F_F };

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

/* One glyph into the dots, at block col0 (1..5, a 3-wide slot).  A_CENTER: a narrow glyph mid-slot (the hour's ones,
 * between the tens digit and the colon); A_RIGHT: at the slot's right edge (the tens digits, hugging what follows);
 * A_LEFT: at its left (the minute's ones, the colon -- hugging the block before it). */
enum { A_LEFT, A_CENTER, A_RIGHT };
static void glyph(int block, int col0, int f, int align, unsigned char dots[3][36])
{
    int w = (int)strlen(F[f]) / 5;
    int x0 = col0 + (align == A_RIGHT ? 3 - w : align == A_CENTER ? (3 - w) / 2 : 0);
    for (int r = 0; r < 5; r++)
        for (int c = 0; c < w; c++) {
            if (F[f][r * w + c] != '#') continue;
            int v = cell[block][r + 1][x0 + c];
            if (v >= 0) dots[v / 36][v % 36] = LIT;
        }
}

/* The minute's dots: hour tens 1..3 and ones 5..7 in the left block, the colon at the middle's second column,
 * minute tens 4..6 in the middle, ones 1..3 in the right block (their first column carries the seam's own dot, the
 * middle chip's) -- the gaps one column, save that a narrow "1" mid-slot leaves two, as the hour's does.  A
 * single-digit hour leaves its tens away. */
static void face(struct tm *tm, unsigned char dots[3][36])
{
    memset(dots, 0, 3 * 36);
    int h = tm->tm_hour;
    if (twelve_state) {                              /* the twelve-hour clock: 12 at noon and midnight, and the */
        h = h % 12 ? h % 12 : 12;                   /* pair far right of the minutes says which: the upper dot */
        int v = tm->tm_hour >= 12 ? cell[2][1][8] : cell[2][5][8];
        if (v >= 0) dots[v / 36][v % 36] = LIT;     /* PM, the lower AM, one lit at a time */
    }
    if (h >= 10) glyph(0, 1, h / 10, A_RIGHT, dots);
    glyph(0, 5, h % 10, A_CENTER, dots);
    glyph(1, 2, F_COLON, A_LEFT, dots);              /* the colon one column in: every gap a column wide */
    glyph(1, 4, tm->tm_min / 10, A_RIGHT, dots);
    glyph(2, 1, tm->tm_min % 10, A_CENTER, dots);      /* a narrow "1" mid-slot here too, like the hour's */
}

/* ---------------------------------------------------------------- shown text: tokens, the canvas */

/* A shown line's piece: a font glyph or an icon.  is_icon picks idx's table. */
struct tok { unsigned char is_icon, idx; };

static int tok_width(const struct tok *t)
{
    return t->is_icon ? icons[t->idx].w : (int)strlen(F[t->idx]) / 5;
}

/* What a token takes of the line: a digit three columns whatever its glyph -- a "1" mid-slot, as the face's digits
 * (a narrow one shrinking the line made the countdown jump when it arrived); the rest their own width */
static int tok_slot(const struct tok *t)
{
    return !t->is_icon && t->idx <= 9 ? 3 : tok_width(t);
}

/* Text into tokens: digits, '-', '.', 'C'/'F', the degree (UTF-8 c2 b0) and the icons by name (any case).  An icon's
 * name wins over a unit letter where both could start ("cloud" over "c"), a letter that names no icon is a unit only
 * alone.  -1 and ERR when a run of spaces is all there is, something is not of these, or the line would not fit:
 * tokens one empty column apart, a digit's slot three wide, 21 columns the canvas has. */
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
            else { snprintf(err, cap, "unknown text at \"%s\"", p); return -1; }
        }
        if (n >= max) { snprintf(err, cap, "too many tokens"); return -1; }
        out[n++] = t;
    }
    if (!n) { snprintf(err, cap, "nothing to show"); return -1; }
    int w = 0;
    for (int i = 0; i < n; i++) w += tok_slot(&out[i]) + (i ? 1 : 0);
    if (w > 21) { snprintf(err, cap, "too wide: %d dots where 21 fit", w); return -1; }
    return n;
}

/* The 21 columns of the three blocks as one canvas, row 0..4 top->bottom, column block * 7 + col - 1.  What is drawn
 * here walks into the dots at the end (canvas_flush): the blocks' own columns, never the far-left pair. */
static unsigned char canvas[5][21];

static void compose_tokens(const struct tok *t, int n, unsigned char dots[3][36])
{
    int w = 0, x;
    memset(canvas, 0, sizeof canvas);
    for (int i = 0; i < n; i++) w += tok_slot(&t[i]) + (i ? 1 : 0);
    x = (21 - w) / 2;
    if (x < 0) x = 0;                                   /* parse_text keeps this away; the guard is for the clock's own */
    for (int i = 0; i < n; i++) {
        const char *pat = t[i].is_icon ? icons[t[i].idx].pat : F[t[i].idx];
        int tw = tok_width(&t[i]);
        int x0 = x + (tok_slot(&t[i]) - tw) / 2;        /* the glyph mid-slot: what a digit's narrow "1" leaves, */
        for (int r = 0; r < 5; r++)                     /* the face's digits' own placing */
            for (int c = 0; c < tw && x0 + c < 21; c++)
                if (pat[r * tw + c] == '#' && x0 + c >= 0) canvas[r][x0 + c] = 1;
        x += tok_slot(&t[i]) + 1;
    }
    memset(dots, 0, 3 * 36);
    for (int r = 0; r < 5; r++)
        for (int gc = 0; gc < 21; gc++) {
            if (!canvas[r][gc]) continue;
            int v = cell[gc / 7][r + 1][gc % 7 + 1];
            if (v >= 0) dots[v / 36][v % 36] = LIT;
        }
}

/* A countdown: "5:23" under an hour (the minutes unpadded, the seconds two), "1:23:45" above (the hour one or two,
 * the rest two).  Left rounded up: what is left reads as a whole second until it is gone.  Every number is split into
 * digits of the font: a token is a glyph's index, never a number of its own. */
static int countdown_tokens(long long left_ms, struct tok *t)
{
    long long s = (left_ms + 999) / 1000;
    int n = 0;
    if (s >= 3600) {
        int h = (int)(s / 3600), m = (int)(s / 60 % 60), sec = (int)(s % 60);
        if (h >= 100) h = 99;                             /* no timer outlives the display's two hour digits */
        if (h >= 10) { t[n].is_icon = 0; t[n++].idx = (unsigned char)(h / 10); }
        t[n].is_icon = 0; t[n++].idx = (unsigned char)(h % 10);
        t[n].is_icon = 0; t[n++].idx = F_COLON;
        t[n].is_icon = 0; t[n++].idx = (unsigned char)(m / 10);
        t[n].is_icon = 0; t[n++].idx = (unsigned char)(m % 10);
        t[n].is_icon = 0; t[n++].idx = F_COLON;
        t[n].is_icon = 0; t[n++].idx = (unsigned char)(sec / 10);
        t[n].is_icon = 0; t[n++].idx = (unsigned char)(sec % 10);
    } else {
        int m = (int)(s / 60), sec = (int)(s % 60);
        if (m >= 10) { t[n].is_icon = 0; t[n++].idx = (unsigned char)(m / 10); }
        t[n].is_icon = 0; t[n++].idx = (unsigned char)(m % 10);
        t[n].is_icon = 0; t[n++].idx = F_COLON;
        t[n].is_icon = 0; t[n++].idx = (unsigned char)(sec / 10);
        t[n].is_icon = 0; t[n++].idx = (unsigned char)(sec % 10);
    }
    return n;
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
    if (w->fd >= 0 && pwrite(w->fd, text, n, 0) == (ssize_t)n) { w->known = 1; return 0; }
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

static int read_back(struct wfile *w, char out[80])
{
    ssize_t n = w->fd < 0 || w->wronly ? -1 : pread(w->fd, out, 79, 0);
    if (n <= 0) return -1;
    out[n] = 0; out[strcspn(out, "\r\n")] = 0;
    return 0;
}

/* Whether a file no longer reads as it did after our write: displayd drew between its start and root's stop of it (init
 * starts it as the boot is done, the UX layer later).  Everything is then written again.  A file that never reads the
 * same twice must not have us rewrite it all day: after a few in a row the looks stop until a chip is written anew */
static int stolen(void)
{
    char now[80]; int other = 0;
    for (int c = 0; c < 3; c++) for (int i = 0; i < W_FILES; i++)
        if (wf[c][i].known && wf[c][i].back[0] && !read_back(&wf[c][i], now) && strcmp(now, wf[c][i].back)) other = 1;
    if (!other) { steals = 0; return 0; }
    if (++steals > 5) return 0;
    if (steals == 1) fprintf(stderr, "clock display: something else wrote it, ours again\n");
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

/* The picture (LIT or 0 a dot) at level 0..100 onto the chips, where it differs from what they show.  On the way up the
 * level goes first, on the way to dark the dots do: neither shows a flash of the other's */
static void paint(unsigned char dots[3][36], int level, int snap)
{
    static const struct display_duty dark = { 0, 0, 0 };
    const struct display_duty *d = level > 0 ? &duty[(level * (DISPLAY_STEPS - 1) + 50) / 100] : &dark;
    unsigned char to[3][36];
    for (int c = 0; c < 3; c++) for (int s = 0; s < 36; s++) to[c][s] = dots[c][s] ? d->frame : 0;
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

int display_12h(int set)                            /* -1 reads */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { twelve_state = !!set; poke(); set = 0; }
    else set = twelve_state;
    pthread_mutex_unlock(&lock);
    return set;
}

int display_replies(int set)                         /* -1 reads */
{
    pthread_mutex_lock(&lock);
    if (set >= 0) { replies_state = !!set; set = 0; }      /* the thread never waits on it: no signal */
    else set = replies_state;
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

/* The assistant's reply, as it starts to speak: what it says about the weather put on the clock for REPLY_HOLD_S,
 * as a stock clock Dot holds its answer's numbers while it talks.  The words as Home Assistant's English weather
 * intents say them -- "a high of 8 and a low of 3", "21 degrees", "light rain": the first high and the first low,
 * else the number before the first "degree" or "\u00b0"; the first condition names the icon, "partly" before the
 * plain ones.  Nothing of these in it, or another language's words: the clock stands. */
#define REPLY_HOLD_S 15                              /* while it speaks, and a moment to read what it said */

static const char *find_ci(const char *hay, const char *needle)
{                                                    /* the first place NEEDLE stands in HAY, either case, else NULL */
    size_t n = strlen(needle);
    for (; *hay; hay++) {
        size_t i;
        for (i = 0; i < n; i++) if (!hay[i] || (hay[i] | 32) != (needle[i] | 32)) break;
        if (i == n) return hay;
    }
    return NULL;
}

/* A number at AT (spaces skipped): its start, else NULL.  Digits, an optional sign, an optional decimal point */
static const char *number_at(const char *at)
{
    while (*at == ' ') at++;
    if (!((*at >= '0' && *at <= '9') || *at == '-')) return NULL;
    int digits = 0;
    const char *scan = at;
    while ((*scan >= '0' && *scan <= '9') || *scan == '.' || *scan == '-') { if (*scan >= '0' && *scan <= '9') digits++; scan++; }
    return digits ? at : NULL;
}

/* The number ending just before END (BASE the text's start), else NULL: "currently 21 degrees" has it before "degrees" */
static const char *number_before(const char *base, const char *end)
{
    while (end > base && end[-1] == ' ') end--;
    const char *last = end;
    while (end > base && ((end[-1] >= '0' && end[-1] <= '9') || end[-1] == '.' || end[-1] == '-')) end--;
    if (end == last) return NULL;
    int digits = 0, dot = 0;
    for (const char *scan = end; scan < last; scan++) {
        if (*scan >= '0' && *scan <= '9') { digits++; continue; }
        if (*scan == '.' && !dot) { dot = 1; continue; }
        if (*scan == '-' && scan == end && !digits) continue;
        return NULL;
    }
    return digits ? end : NULL;
}

static void copy_number(const char *start, char *out, size_t cap)
{
    size_t n = 0;
    while (n + 1 < cap && ((*start >= '0' && *start <= '9') || *start == '.' || *start == '-')) out[n++] = *start++;
    out[n] = 0;
}

/* P moved back over the word WORD (spaces around it) if it ends there: "degrees " before a unit's name */
static const char *back_over_word(const char *base, const char *p, const char *word)
{
    const char *q = p;
    while (q > base && q[-1] == ' ') q--;
    size_t n = strlen(word);
    if (q - base >= (ptrdiff_t)n && !strncasecmp(q - n, word, n)) {
        q -= n;
        while (q > base && q[-1] == ' ') q--;
        return q;
    }
    return p;
}

/* The numbers just before END ("21 degrees Celsius" has one, "about 8 to 6 Celsius" two), counted; NUM1 the nearest,
 * NUM2 the one before it ("8 to 6": 8 first said, 6 nearest -- a range from high to low as the answer says it) */
static int numbers_before(const char *base, const char *end, char num1[8], char num2[8])
{
    const char *start;
    if (!(start = number_before(base, end))) return 0;
    copy_number(start, num1, 8);
    const char *e2 = start;
    while (e2 > base && (e2[-1] == ' ' || e2[-1] == 'o' || e2[-1] == 't' || e2[-1] == 'r')) e2--;   /* "to", "or" */
    const char *start2 = number_before(base, e2);
    if (!start2 || start2 == start) return 1;
    copy_number(start2, num2, 8);
    return 2;
}

/* A Fahrenheit number written as Celsius, in place (Home Assistant's answer for a metric home that named only it) */
static void convert_f(char num[8])
{
    if (!num[0]) return;
    int f = atoi(num);
    snprintf(num, 8, "%d", (int)lroundf(((float)f - 32.0f) * 5.0f / 9.0f));
}

void display_reply(const char *text)
{
    if (!started || !replies_state || !text || !on_state) return;
    char high[8] = "", low[8] = "", temp[8] = "", deg[8], line[40], e[64];
    const char *p, *icon = NULL;

    static const char *const highs[] = { "high of", "high near" }, *const lows[] = { "low of", "low near" };
    for (int i = 0; i < 2 && !high[0]; i++)
        if ((p = find_ci(text, highs[i])) && (p = number_at(p + strlen(highs[i])))) copy_number(p, high, sizeof high);
    for (int i = 0; i < 2 && !low[0]; i++)
        if ((p = find_ci(text, lows[i])) && (p = number_at(p + strlen(lows[i])))) copy_number(p, low, sizeof low);

    /* Home Assistant's answer may name both units ("47 to 43 degrees Fahrenheit, which is about 8 to 6 Celsius"):
     * the Celsius numbers are what belongs on the clock (its home is metric, core.config's unit_system); Fahrenheit
     * alone is converted to it; numbers with no unit named carry a bare degree, no letter. */
    char num1[8] = "", num2[8] = "";
    int have = 0;
    if ((p = find_ci(text, "celsius"))) have = numbers_before(text, back_over_word(text, back_over_word(text, p, "degrees"), "degree"), num1, num2);
    else if ((p = find_ci(text, "fahrenheit"))) {
        p = back_over_word(text, back_over_word(text, p, "degrees"), "degree");
        have = numbers_before(text, p, num1, num2);
        convert_f(num1);
        convert_f(num2);
    } else if (!high[0] && (p = find_ci(text, "degree")) && (p = number_before(text, p))) copy_number(p, temp, sizeof temp);

    snprintf(deg, sizeof deg, "\u00b0%s", have ? "C" : "");
    if (have == 2 && !high[0] && !low[0]) { copy_number(num2, high, sizeof high); copy_number(num1, low, sizeof low); }
    else if (have && num1[0]) copy_number(num1, temp, sizeof temp);
    if (find_ci(text, "partly")) icon = "partly";
    else if (find_ci(text, "thunder") || find_ci(text, "storm")) icon = "storm";
    else if (find_ci(text, "rain") || find_ci(text, "drizzle") || find_ci(text, "shower")) icon = "rain";
    else if (find_ci(text, "snow")) icon = "snow";
    else if (find_ci(text, "fog") || find_ci(text, "mist") || find_ci(text, "haze")) icon = "fog";
    else if (find_ci(text, "sunny") || find_ci(text, "clear")) icon = "sun";
    else if (find_ci(text, "cloud") || find_ci(text, "overcast")) icon = "cloud";

    /* the widest line first: both numbers and the condition; each narrower one if it does not fit */
    if (high[0] && low[0]) {
        if (icon) { snprintf(line, sizeof line, "%s%s %s%s %s", high, deg, low, deg, icon); if (display_show(line, REPLY_HOLD_S, e, sizeof e) == 0) return; }
        snprintf(line, sizeof line, "%s%s %s%s", high, deg, low, deg);
        if (display_show(line, REPLY_HOLD_S, e, sizeof e) == 0) return;
    } else if (temp[0]) {
        if (icon) { snprintf(line, sizeof line, "%s%s %s", temp, deg, icon); if (display_show(line, REPLY_HOLD_S, e, sizeof e) == 0) return; }
        snprintf(line, sizeof line, "%s%s", temp, deg);
        if (display_show(line, REPLY_HOLD_S, e, sizeof e) == 0) return;
    } else if (icon)
        display_show(icon, REPLY_HOLD_S, e, sizeof e);          /* the condition alone: rain without numbers */
}

/* The room's level for the sensor's lux (NAN: the sensor gives none, the setting's own stands).  The light goes with
 * the logarithm of the lux, from 15 % of the most in the dark to all of it at 300 lux, as it was tried on a clock Dot
 * with the brightness file as a plain scale (2026-12-08).  The table's steps are not light but look even: on that Dot's
 * AW21036 the light goes with their 3.8th power (step 66 of 132: 7.6 %, 100: 33 %), so 15 % of the light is level 61.
 * Moved only by 3 points or more, so dusk does not flicker it per reading; the ends are always reached */
int display_auto_level(float lux, int was)
{
    float light = 0.15f + 0.85f * log10f(1.0f + (lux > 0 ? lux : 0)) / log10f(301.0f);
    int l = (int)lroundf(100.0f * powf(light > 1 ? 1 : light, 1 / 3.8f));
    return was >= 0 && abs(l - was) < 3 && l != 100 ? was : l;
}

/* the timers as the core has them (core_lock) */
struct timers { int ringing, running; long long left; };
static struct timers timers_now(void)
{
    struct timers t = { 0, 0, 0 };
    pthread_mutex_lock(&core_lock);
    t.ringing = core_timers_ringing(NULL, 0) > 0;
    t.running = core_timer_next(NULL, 0, NULL, &t.left) == 1;
    pthread_mutex_unlock(&core_lock);
    return t;
}

/* What the dots should be now, by precedence; under the lock.  The "clock_timers" setting holds off the ringing
 * blink too, as the Shows' "Timers on screen" does (screen.h): one setting for every timer on the display.
 * Returns the picture's kind: 1 the countdown or the blink -- frames that change every second and land at once,
 * so a run of them never fades; 0 the face and the shown text, whose changes dissolve (fade_all). */
static int compose(struct tm *tm, time_t now, const struct timers *tr, unsigned char dots[3][36])
{
    struct tok t[MAXTOK];
    int n;
    if (timers_state && tr->ringing) {
        if (now & 1) { memset(dots, 0, 3 * 36); return 1; }  /* the blink's dark half */
        n = countdown_tokens(0, t);                          /* "0:00" */
    } else if (timers_state && tr->running) {
        n = countdown_tokens(tr->left > 0 ? tr->left : 0, t);
    } else if (held_n && mono_ms() < hold_until) {
        compose_tokens(held, held_n, dots); return 0;
    } else {
        held_n = 0;                                          /* the hold is over */
        if (mode_state == DISPLAY_TEMPERATURE && kept_n && (now / ROTATE_S) & 1) {
            compose_tokens(kept, kept_n, dots); return 0;      /* the face takes turns: five seconds the time */
        }                                                   /* (ROTATE_S), five the last thing shown */
        if (mode_state == DISPLAY_TEMPERATURE && !kept_n
            && !warned_empty) { warned_empty = 1; fprintf(stderr, "clock display: the temperature face has nothing yet, the time stays\n"); }
        face(tm, dots); return 0;
    }
    compose_tokens(t, n, dots);
    return 1;
}

/* The whole picture once: what compose says and the level, onto the chips.  A run of frames that tick lands at once; a
 * change into or out of one, and every change of the face and of the shown text, dissolves */
static void redraw(struct tm *tm, time_t now)
{
    static int last_kind;                          /* the picture before this one ticked too: snap the ticks */
    unsigned char dots[3][36];
    struct timers tr = timers_now();
    float lux = core_lux();                        /* (no lock: a sysfs read) */
    int level, kind = 0;
    pthread_mutex_lock(&lock);
    poked = 0;
    auto_now = isnan(lux) ? -1 : display_auto_level(lux, auto_now);
    level = !on_state ? 0 : auto_state && auto_now >= 0 ? auto_now : level_state;
    if (!on_state) memset(dots, 0, sizeof dots);
    else kind = compose(tm, now, &tr, dots);
    pthread_mutex_unlock(&lock);

    pthread_mutex_lock(&paint_lock);
    if (!atomic_load(&stopping)) {
        static long long looked;
        long long t = mono_ms();
        int again = 0;
        if (t - looked >= CHECK_S * 1000) { looked = t; again = stolen(); }
        paint(dots, level, again || (kind && last_kind));
    }
    pthread_mutex_unlock(&paint_lock);
    last_kind = kind;
}

static void *display_thread(void *arg)
{
    (void)arg;
    int up = 0;                                    /* the first render's word */
    for (;;) {
        time_t now = time(NULL);
        struct tm tm;
        /* localtime_r alone keeps the zone it saw first: Home Assistant's arrives later (clock.c, root's
         * persist.sys.timezone), and the display stayed on UTC until a restart (jwtue, on a clock Dot).  bionic's tzset
         * reads the property again when it changed.  Not setenv("TZ"): the other threads' getenv would race it, and
         * the programs hassmic starts would keep a zone since changed */
        tzset();
        localtime_r(&now, &tm);
        redraw(&tm, now);
        if (!up) { up = 1; fprintf(stderr, "clock display: the time is %02d:%02d\n", tm.tm_hour, tm.tm_min); }
        struct timespec wall, ts;
        clock_gettime(CLOCK_REALTIME, &wall);      /* the wait ends as the wall clock's next second begins, but is the */
        clock_gettime(CLOCK_MONOTONIC, &ts);       /* monotonic clock's (display_start) */
        ts.tv_nsec += 1000000000L - wall.tv_nsec;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_nsec -= 1000000000L; ts.tv_sec++; }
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
