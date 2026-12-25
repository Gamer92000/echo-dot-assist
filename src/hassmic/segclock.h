/* The four-digit LED clock of the Echo Dot 4 with clock (ganache): a 36-LED frame on the lp5036 frame driver's I2C device
 * (0-0030, "lp5036-frame"), written whole through its frame attribute, and a module brightness beside it.  Ported from
 * techo5's segclock.go (MIT, NOTICE); the LED ids, the frame's format and the brightness scale are as measured there on
 * one unit.  Only where the board names the frame file (board.clock_frame, root's main.sh gives hassmic that file and its
 * brightness) and the clock is synced: "--:--" until then, the time after, written only when the frame changes.  A write
 * that fails is logged and tried again; it never holds hassmic up. */
#ifndef SEGCLOCK_H
#define SEGCLOCK_H
#include <stddef.h>
#include <time.h>

#define SEGCLOCK_LEDS   36
#define SEGCLOCK_DIGITS 4

typedef struct { unsigned char v[SEGCLOCK_LEDS]; } segclock_frame;   /* 0 dark to 255 at the driver's full scale */
typedef struct { const char *text; int colon, timer, alarm; } segclock_face;

/* Pure parts, for the unit test (the Go package's exported API) */
void segclock_frame_str(const segclock_frame *f, char out[2 * SEGCLOCK_LEDS + 2]);   /* 72 uppercase hex + "\n" + NUL */
void segclock_face_frame(const segclock_face *f, unsigned char level, segclock_frame *out);
int  segclock_check(const char *text, char *err, size_t cap);   /* 0, or -1 with the reason in err */
/* what a level 1..255 is written as: the lit segments' value and the module brightness (below 0x10 the module dims) */
void segclock_drive(unsigned char level, unsigned char *segments, unsigned char *module);
int  segclock_h12(const char *locale);                          /* en-US, en-CA, en-AU: 12-hour, as the UI's clock */
void segclock_time_text(const struct tm *tm, int h12, char out[SEGCLOCK_DIGITS + 1]);   /* "0345" or "345" */

struct segclock_clock;
struct segclock_clock *segclock_new(const char *path);          /* detects brightness beside frame */
void segclock_free(struct segclock_clock *c);
int  segclock_show(struct segclock_clock *c, const segclock_frame *f);   /* skips a frame already shown */
int  segclock_show_face(struct segclock_clock *c, const segclock_face *f, unsigned char level);
int  segclock_min_level(const struct segclock_clock *c);
int  segclock_off(struct segclock_clock *c);                    /* dark, module brightness back to 255 if ours */
int  segclock_writes(const struct segclock_clock *c);           /* frames written (the tests' count) */
struct segclock_clock *segclock_find(void);
struct segclock_clock *segclock_find_dir(const char *devices);
extern const char segclock_err_none[];                          /* "segclock: no lp5036 frame clock found" */

/* The display thread: level 0..100 (0 dark, auto included), h12, synced, now; NULL uses 80/24-hour/unsynced/time(). */
struct segclock_io {
    int (*level)(void);
    int (*h12)(void);
    int (*synced)(void);
    time_t (*now)(void);
};
int  segclock_start(const struct segclock_io *io);   /* 0 started, -1 not here (board.clock_frame unset, or not writable) */
int  segclock_available(void);
void segclock_shutdown(void);                        /* the dark frame, the module brightness back, the thread ended */
#endif
