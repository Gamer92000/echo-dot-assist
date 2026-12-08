/* The clock display of the Echo Dot 5 with clock (cheesecake): a matrix of 107 dots in 5 rows behind three AW21036
 * LED drivers, the LED class "aw21036".  See display.c for what was measured; display_none.c where a model has none.
 *
 * The settings reach it (settings.c, Home Assistant's entities and the settings page): "clock_display" on or off,
 * "clock_brightness" its level, "clock_face" what it shows when idle (the time, or the last thing shown -- a
 * temperature an automation sends), "clock_timers" whether a running timer counts on it, "clock_auto_brightness"
 * whether the room's light sets the level, "clock_12h" the twelve-hour clock (the far-left dots its AM and
 * PM), "clock_weather_replies" whether a weather answer's numbers go on it as it speaks.  The "clock_show" action (proto_esphome.c) puts text on it: a
 * temperature with its unit, a weather icon's name, or both. */
#ifndef DISPLAY_H
#define DISPLAY_H
#include <stddef.h>

enum { DISPLAY_CLOCK = 0, DISPLAY_TEMPERATURE };   /* what the face shows when nothing else does */

int  display_present(void);               /* this Echo has the display */
void display_start(void);                /* after settings can change it (main.c); writes nothing before */
void display_shutdown(void);             /* the last minute's dots off (main.c's exit path, as ringlive's) */
int  display_on(int set);                /* "clock_display", on by default; -1 reads */
int  display_level(int set);              /* "clock_brightness" 0..100 -- the level shown, auto included; -1 reads */
int  display_mode(int set);              /* "clock_face": DISPLAY_*; -1 reads */
int  display_timers(int set);            /* "clock_timers", on by default; -1 reads */
int  display_auto(int set);              /* "clock_auto_brightness", on by default; -1 reads */
/* "clock_show": TEXT (space-separated tokens: digits, '-', '.', 'C', 'F', the degree as "°", and an icon's
 * name -- sun, cloud, partly, rain, storm, snow, fog) drawn across the whole matrix, centred.  HOLD_S seconds,
 * then the face again; 0: until another show or a setting's change -- what the temperature face keeps showing.
 * 0 ok, -1: ERR says why. */
int  display_show(const char *text, int hold_s, char *err, size_t cap);
int  display_12h(int set);             /* "clock_12h": the twelve-hour clock, the far-left dots its AM and PM; -1 reads */
int  display_replies(int set);         /* "clock_weather_replies": a weather answer's numbers on the clock; -1 reads */
/* The assistant's reply as it starts to speak (proto's TTS start): what it says about the weather -- a high and a
 * low, a temperature, a condition -- put on the clock while it talks (display.c parses; English replies) */
void display_reply(const char *text);
#endif
