/* The light ring beyond stock's animations (issue #26): Home Assistant's light, and the listening ring turned towards
 * the talker whatever else the ring shows.  ledcontroller only plays animation files it loaded at its start from
 * /system/etc/led-resources, and only names its layer config lists; root installs ours there (hassmic -G, main.sh
 * leds(), sysinstall.sh leds).  Without them: stock's animations only, and no light in Home Assistant. */
#ifndef RING_H
#define RING_H
#include <stddef.h>

#define RING_LEDS_MAX 24

struct ring_light {
    int on;
    float brightness, color_brightness;     /* 0..1, as Home Assistant sends them */
    float r, g, b;                          /* 0..1, the largest 1 */
    int effect;                             /* index in ring_effects */
    int fill;                               /* 0..100 %: that share of the LEDs lit, the rest dark (issue #57) */
    int nleds;                              /* > 0: LED by LED instead (Home Assistant's action), from the fill's start */
    unsigned char led_rgb[RING_LEDS_MAX][3];        /* as seen, 0..255; black: that LED off */
};
/* The effects only the live ring draws (ringlive.c), after the palette's five in ring.c's list */
#define RING_LIVE_EFFECTS "Breathe", "Color loop", "Comet", "Wave", "Sparkle", "Fire", \
        "Music beat", "Music spectrum", "Music VU meter", "Music orbit", "Music drums", "Music aurora"
#define RING_LIVE_NEFFECTS 12
enum { RING_E_NONE, RING_E_PULSE, RING_E_SPIN, RING_E_BLINK, RING_E_RAINBOW,
       RING_E_BREATHE, RING_E_COLORLOOP, RING_E_COMET, RING_E_WAVE, RING_E_SPARKLE, RING_E_FIRE,
       RING_E_MUSIC_BEAT, RING_E_MUSIC_SPECTRUM, RING_E_MUSIC_VU, RING_E_MUSIC_ORBIT, RING_E_MUSIC_DRUMS, RING_E_MUSIC_AURORA };
#define RING_E_IS_MUSIC(e) ((e) >= RING_E_MUSIC_BEAT && (e) <= RING_E_MUSIC_AURORA)
extern const char *const ring_effects[];    /* "None" first, as ESPHome's own lights */
extern const int ring_neffects;
int  ring_effect_listed(int i);            /* offered to Home Assistant: not "Spin" on one LED (board.ring_leds) */

/* hassmic -G DIR: the animations, the layer config with their names added to stock's, and "digest" (what the running
 * hassmic compares with the installed set); -G - prints only the digest.  Root runs it; stock's files are read from
 * the system partition. */
int  ring_generate(const char *dir);
/* run: plays (op "-s") or stops ("-u") a pattern, ledctrl's options.  Looks whether the installed set is this build's.
 * reloaded: after ring_reload, without the module's lock (custom_changed: ring_custom() or ring_per_led() is not
 * what it was); and with 0 for a ledcontroller that started again by itself (binary sets), which has forgotten its level */
void ring_start(void (*run)(const char *op, const char *name), void (*reloaded)(int custom_changed));
int  ring_custom(void);                     /* ours are in ledcontroller: Home Assistant gets the light */
int  ring_assistant_steps(void);            /* and "hassmic_assist_NN": stock's volume_step-NN in cyan */
int  ring_per_led(void);                    /* and each LED's own layer: the fill, rotation and LED by LED (issue #57) */
/* The Echo's own patterns (stock's names): while one shows, Home Assistant's light is off.  "active-start" and
 * "active-end" are played turned towards the talker (ours) where we can read the beam */
void ring_set(const char *pattern);
/* Where a design (ringdesign.h) can take the place of stock's: one slot per pattern the core plays (RING_VOLUME: each
 * "volume_step-NN", RING_ASSIST: each "hassmic_assist_NN"; both take the colours of the design's first frame through
 * stock's steps).  RING_LISTEN and RING_END are turned towards the talker as stock's are: listening's copies held at
 * its loop when the talker moves */
enum { RING_PLAIN, RING_LISTEN, RING_END, RING_VOLUME, RING_ASSIST };
struct ring_slot { const char *id, *stock; int kind; };
#define RING_SLOTS_MAX 32
extern const struct ring_slot ring_slots[];
extern const int ring_nslots;
int  ring_slot_available(int i);            /* stock's config lists its pattern, so a design can go there */
int  ring_slot_live(int i);                 /* a design shows there now */
int  ring_leds(void);
/* Whether APPLIED (state/ring-applied's text) fits the system partition's share for designs.  0, or -1 and why */
int  ring_check(const char *applied, size_t n, char *err, size_t cap);
/* Root installed a set (ledcontroller started again with it): what plays where from now on, and what showed set
 * again, since the new ledcontroller shows nothing */
void ring_reload(void);
/* The ring draws designs itself (the band): Apply needs no root, state/ring-installed is what it shows from then on
 * (ring_reload).  0: root installs them (the Dots' ledcontroller) */
int  ring_designs_live(void);
/* Stock's animation for slot i as an .animation file has it, where the ring makes its own pictures (the band: its
 * patterns, frame by frame); malloc'd.  NULL: stock's files are the animations (ringdesign.c rd_stock reads them) */
char *ring_stock(int i, size_t *n);
void ring_unset(const char *pattern);
int ring_pattern_active(const char *pattern);   /* set and still within its duration */
/* One of the Echo's own patterns shows now (ring_set and not unset or played out): the live ring (ringlive.h) waits */
int  ring_busy(void);
/* The live ring draws Home Assistant's light (ringlive.h, "Light ring live" on): ring.c plays no palette pattern for it
 * and offers the live ring's effects too.  The light as it should show now, the flash's while one runs (1) */
void ring_light_live(int on);
int  ring_light_now(struct ring_light *l);
/* Binary animations (the Echo Dot 5): the live ring has no frame file there, its frames go through ledcontroller into
 * a slot of ours (ring.c LIVE_SLOT).  ring_live_acs: the installed set has it.  ring_live_put: a frame of ring_leds() x
 * RRGGBB into it (a round trip to the LED manager, without ring.c's lock), -1 failed.  ring_live_show: the slot shown (set
 * once per ledcontroller) or hidden, only queued.  ring_live_on: shown, in the ledcontroller that runs now */
int  ring_live_acs(void);
int  ring_live_put(const char *rgb);
void ring_live_show(int on);
int  ring_live_on(void);
void ring_tick(void);                       /* every 200 ms: the beam while listening, the light back after the Echo's */
int  ring_follows_beam(void);               /* 1: the listening ring turns towards the talker (ring.c); 0: never (the band) */
void ring_light_get(struct ring_light *l);
void ring_light_set(const struct ring_light *l, unsigned flash_ms);  /* flash_ms > 0: blinks that long, then as before */
int  ring_rotation(int set);                /* LEDs the fill's start is turned by, 0..ring_leds()-1; -1 reads */

/* A model without an LED ring draws it as a band along the bottom of its screen (ring_band.c, the Echo Show's; ring.c is
 * the Dots' LEDs).  Designs show there flattened, never turned: the ring cut open opposite the talker of turn 0
 * (RING_TALKER in web/ring.js), so what faces the talker is in the middle, as in the band's own patterns.  ring_level: the talker's level in dBFS x 10 while the pipeline listens, which widens the listening
 * bar as stock's does (capture thread, core_lock held).  ring_band_rows: the band's height in rows, 0 off (the screen
 * all the apps'); -1 where the ring is LEDs.  set < 0 reads. */
void ring_level(int dbfs10);
int  ring_band_rows(int set);
#endif
