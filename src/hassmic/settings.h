/* The satellite's settings by name: one table for Home Assistant's entities, the web page (web.c) and exports.
 * Settings kept here persist in state/config ("name=value" lines); the others (arbitration, Sendspin, equalizer) stay
 * where their module keeps them and are only reached through this table.  All functions: core_lock held,
 * but for settings_find and settings_on, which any thread may ask. */
#ifndef SETTINGS_H
#define SETTINGS_H
#include <stddef.h>

enum stype { S_BOOL, S_INT, S_CHOICE, S_TEXT };

struct setting {
    const char *name, *label, *group, *unit;
    enum stype type;
    int min, max;                       /* S_INT */
    int export_;                        /* goes into an export: not tied to this one Echo (its name, keys, pairings) */
    int feature;                        /* its entities are in Home Assistant only while it is on */
};

/* The Bluetooth announcement words.  Home Assistant speaks them with the satellite's pipeline voice, but tells neither us
 * nor a template that pipeline's language, so the user picks it to match.  Four whole sentences each rather than one "a
 * device" to slot in: articles and cases differ between "connected to" and "disconnected from" in most languages. */
struct bt_lang { const char *code, *name, *on, *off, *on_any, *off_any; };
extern const struct bt_lang bt_langs[];
extern const int bt_lang_count;
extern const char *const denoise_names[4];      /* "Off", "Low", "Medium", "High": Home Assistant's select */

void settings_load(void);               /* state/config, or the older state/settings once; then applied.  Once only */
void settings_save(void);
void settings_preset(void);             /* state/preset (scripts/setup.sh --preset): applied once at start, then .applied */
/* one value as this start will have it, before settings_load (main.c: the wake word engine, the band's height): state/config's,
 * or a preset's not applied yet (settings_preset, after it).  No lock needed.  0, -1: none */
int  settings_peek(const char *name, char *out, size_t cap);
int  settings_peek_raw(const char *name, char *out, size_t cap);     /* the same, the value as written: not checked against the setting's choices */
int  settings_kiosk_mic(void);          /* Kiosk Satellite may record; any thread */
int  settings_mic_level(void);
const char *settings_speech_language(void);    /* "de", "en", ...; "" for automatic (main.c speech_locale) */
const char *settings_date_language(void);      /* the same for the screen's date; "": as the language spoken (core_speech_language) */
int  settings_on(const char *name);     /* a bool setting's value; 0 if this Echo has no such setting */
int  settings_bt_proxy(void);           /* "bluetooth_proxy", whether or not the controller was there when the list was made */
const struct bt_lang *settings_bt_lang(void);
int  settings_bt_lang_index(int set);   /* -1 reads */
float settings_duck_gain(void);         /* linear gain music gets while the assistant is not idle (setting music_duck); any thread */
int settings_bluetooth_note_name(void); /* whether the note may be broadcast; any thread */
/* the log's detail (logread.h, issue #363): off again a day after it was switched on (main.c, every 10 s); and the
 * seconds left of that day for the page, -1 when no detail is on, -2 not known until the clock is set */
void settings_log_tick(void);
long settings_log_left(void);
void settings_log_early(void);                  /* main(): the log's switches before the first lines */

/* The table: settings this Echo has (no Wi-Fi motion setting without the module, ...), in display order */
int  settings_count(void);                              /* core_lock held from here through the settings_at that go with it */
const struct setting *settings_at(int i);               /* of the list settings_count last took */
const struct setting *settings_find(const char *name);  /* any thread */
int  settings_min(const struct setting *s);                     /* S_INT: s->min, or below 0 where the speaker gain goes down */
int  settings_max(const struct setting *s);                     /* S_INT: s->max, or less where this Echo has less */
int  settings_get(const struct setting *s);                     /* S_CHOICE: the index; S_TEXT: always 0 (format() reads the string) */
const char *settings_text_of(const struct setting *s);          /* S_TEXT: the value as a string ("" otherwise) */
int  settings_choices(const struct setting *s, const char *const **names);   /* S_CHOICE: count and the value names */
/* Set from text ("on"/"off"/"1"/"0", a number, a choice's value name).  0 ok, -1 unknown or out of range: err says why.
 * Saves, and has the protocol show it (proto->settings_changed). */
int  settings_set(const char *name, const char *value, char *err, size_t errsz);
/* "name=value" lines: every setting (or only the exportable ones); returns the length written (truncated to cap) */
size_t settings_text(char *out, size_t cap, int export_only);
/* an export's first line (web.c /api/export), the Echo's name, model and version after it: settings_apply_text tells an
 * export by it, unchanged since exports came (adaa7d8) */
#define SETTINGS_EXPORT_HEAD "# hassmic settings, exported from "
/* Apply "name=value" lines (an export, a preset); # comments and blank lines skipped.  Errors are listed in err, one
 * per line; returns how many settings were applied.  Of a line it reads the first SETTINGS_LINE_MAX - 1 bytes (web.c's
 * updates_gate reads them as it does) */
#define SETTINGS_LINE_MAX 200
int  settings_apply_text(const char *text, char *err, size_t errsz);
#endif
