/* The screen UI of a model with a screen (the Echo Show: screen.c, which runs src/ui/ as a process of its own;
 * screen_none.c elsewhere).  Every call returns at once, whatever the UI process does: the state is kept here and
 * a thread of screen.c writes what changed (src/ui/scene.h has the protocol). */
#ifndef SCREEN_H
#define SCREEN_H
#include <stddef.h>

int  screen_present(void);                               /* this model has one: Sendspin asks for metadata and artwork */
void screen_start(void);
void screen_led(const char *op, const char *pattern);    /* main.c led(): the core's patterns, "-s" on, "-u" off */
void screen_level(int dbfs10);                           /* the talker (listening) or the reply (speaking), dBFS x 10 */
void screen_language_changed(void);                     /* the setting speech_language: the date's language again */
void screen_tz(const char *posix_tz);                    /* Home Assistant's time zone (GetTimeResponse) */
/* Sendspin (Music Assistant): what the group plays, and what its controller allows.  state: 0 stopped, 1 playing,
 * 2 paused; pos_ms where it is now; speed x1000 */
void screen_music_meta(const char *title, const char *artist, const char *album);
void screen_music_progress(int state, long long pos_ms, long long dur_ms, int speed);
/* repeat "off"/"one"/"all" (NULL: not told), shuffle -1 not told */
void screen_music_controller(int volume, int muted, const char *commands, const char *repeat, int shuffle);
void screen_music_art(const void *image, size_t n);      /* JPEG; n 0: none */
void screen_music_gone(void);                            /* no Music Assistant any more */
/* Music Assistant's API (mass.c): a line for the UI as it is (scene.h), and one followed by bytes (an image); queued,
 * the UI's restart drops what it had not read (mass_replay sends the state again) */
void screen_line(const char *line);
size_t screen_status_json(char *o, size_t cap);         /* the settings page's Screen page: {"apps","home","kiosk"} */
int  screen_set_home(const char *pkg);                   /* a package, "" the face, "@music" the music page, NULL none chosen: 0 set */
int  screen_music_page(int set);                         /* setting music_on_screen: the music page while a track plays, 0 off, 1 in place of the face, 2 of the home app too; -1 reads */
void screen_bin(const char *line, const void *data, size_t n);
/* The light band (ring_band.c) drawn by the UI process as one more layer: whether that process can run here (no more
 * once it was given up), its width once it is up (0 before, and again while it is started anew), and a row of it (w
 * pixels, 0xAARRGGBB little-endian; every row of the band the same; -1: the UI was given up, the band draws itself) */
int  screen_ui(void);
int  screen_width(void);
int  screen_band(const void *argb, int w);

/* Words and timers over the screen (the UI's words.c; issue #104): what was said and Home Assistant's reply, and the
 * running and ringing timers, on a see-through layer over the face and any app (never over the drawer or the band).
 * SCREEN_WORDS_RUN: a request starts (the last one's words go), _HEARD: what was said (a follow-up's: the reply goes
 * too), _REPLY: the reply, _IDLE: the satellite is idle again (the words stay screen_words_hold seconds, then fade).
 * Any thread, core_lock or not.  Nothing is kept while "Speech on screen" is off.
 * screen_words_on, _hold, screen_timers_on: the settings "Speech on screen", "Speech stays for" (s, 0 until the next
 * request), "Timers on screen"; -1 where there is no screen; set < 0 reads.
 * screen_timers_changed (lock held): the core's running or ringing timers changed (core_timers_running); told now, not
 * at the next once-a-second look.  screen_keep_on: a timer runs (not paused) or rings and timers show, or the UI
 * shows Music Assistant's party QR code (its "keep 1"): the screen stays on (ring_band.c's timeout) */
enum { SCREEN_WORDS_RUN, SCREEN_WORDS_HEARD, SCREEN_WORDS_REPLY, SCREEN_WORDS_IDLE };
void screen_words(int what, const char *text);
int  screen_words_on(int set);
int  screen_words_hold(int set);
int  screen_timers_on(int set);
void screen_timers_changed(void);
int  screen_keep_on(void);

/* The idle screen: screen_sleep_min, "Screen sleeps after" (minutes, 0 never; stock's 5 by default, ring_band.c's
 * timeout), and screen_clock, "Clock when idle": once that timeout is up, the time and date across the screen in place
 * of the screen going dark (the UI's face.c keeps the time; a touch wakes the face).  -1 where there is no screen;
 * set < 0 reads.  screen_saver: the clock is on and the UI says its face is in front (no app, music page, drawer or
 * setup screen: "front 1"), so the screen itself stays on and the UI does the timeout. */
int  screen_clock(int set);
int  screen_sleep_min(int set);
int  screen_saver(void);
/* Wi-Fi motion for the screen (wifimotion.c, the feature on): screen_motion_keep, "Motion keeps the screen on": while it
 * moves the timeout above does not run out (ring_band.c tells PowerManager of activity, the UI holds back the clock),
 * so idle is that long without motion (plus the sensor's own 30 s); screen_motion_wake, "Motion wakes the screen": a
 * dark screen comes on when motion starts (ring_band.c), the clock gives way to the face (the UI).  Neither in Do not
 * disturb: the night's screen stays dark.  -1 where there is no screen.  screen_motion: moving now (Wi-Fi motion on and
 * moving: 1, else 0), read by ring_band.c once a second; a change goes to the UI ("mo") */
int  screen_motion_keep(int set);
int  screen_motion_wake(int set);
/* screen_request_wake, "Requests wake the screen" (on): the ring's patterns (listening, thinking, the reply) and the light bring a
 * dark screen on (ring_band.c).  Off: it stays dark through a request, a reply or a "good night"; a touch, a timer or
 * motion still wake it.  -1 where there is no screen (nothing to wake); set < 0 reads */
int  screen_request_wake(int set);
int  screen_motion(void);
/* the drawer's Screen off put the screen out and it has not been on since (the UI's "slept"): "Motion wakes the
 * screen" leaves it dark, a person's choice; a touch, the power button or a pattern's wake ends it.  Kept in memory
 * only: a UI that ends takes it along (none left to say "slept 0"), and so does a restart of hassmic (the docs say so) */
int  screen_slept(void);
#endif
