#include "settings.h"
#include "board.h"
#include "core.h"
#include "plugin.h"
#include "a2dp.h"
#include "arb.h"
#include "dropin.h"
#include "call.h"
#include "audio.h"
#include "duck.h"
#include "https.h"
#include "sntp.h"
#include "ble.h"
#include "btout.h"
#include "micend.h"
#include "micgain.h"
#include "ring.h"
#include "ringlive.h"
#include "ringstop.h"
#include "screen.h"
#include "sendspin.h"
#include "sound.h"
#include "sounds.h"
#include "spkgain.h"
#include "update.h"
#include "wifirssi.h"
#include "ultrasound.h"
#include "ambtemp.h"
#include "jack.h"
#include "wifimotion.h"
#include "statefile.h"
#include "buttons.h"
#include "hfp.h"
#include "radio.h"
#include "logread.h"
#include "clock.h"
#include "wakeclip.h"
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

const char *const denoise_names[4] = { "Off", "Low", "Medium", "High" };
static const char *const denoise_values[4] = { "off", "low", "medium", "high" };
static const char *const arb_modes[2] = { "hassmic", "kiosk" };            /* ARB_HASSMIC, ARB_KIOSK */
static const char *const dropin_answers[2] = { "auto", "ask" };          /* dropin_ask() 0, 1 */
/* off, on, or after a pause only (main.c WAKE_SOUND_*, wakeauto.h).  A switch before 2026-12-07: "on" and "off" are
 * what every export and state/config of then say, still read as such */
static const char *const wake_sounds[3] = { "off", "on", "auto" };
static const char *const timer_sounds[4] = { "timer", "alarm", "beep", "custom" };    /* TIMER_SOUND_* */
static const char *const music_pages[3] = { "off", "face", "home" };    /* screen_music_page(): src/ui MP_OFF, MP_FACE, MP_HOME */
/* the aligner's languages first (tools/wakealign/build.sh; main.c speech_locale), then those it has no model for yet,
 * which it leaves out (the zone's, else the word's own, as before they were listed; issue #176): the screen's date
 * speaks them all (src/ui/lang.c).  Stored by name, so the list may grow */
static const char *const speech_langs[] = { "auto", "de", "en", "fr", "es", "ja", "it", "pt", "nl", "sv", "da", "nb", "fi", "pl", "ro" };
#define SPEECH_LANGS ((int)(sizeof speech_langs / sizeof *speech_langs))
static _Atomic int speech_lang;                         /* read without the lock: the aligner's and the screen's threads */
static int wake_adapt = 1;

const struct bt_lang bt_langs[] = {
    { "en", "English", "Connected to %s", "Disconnected from %s", "Connected to a Bluetooth device", "Disconnected from a Bluetooth device" },
    { "de", "Deutsch", "Verbunden mit %s", "Getrennt von %s", "Verbunden mit einem Bluetooth-Gerät", "Getrennt von einem Bluetooth-Gerät" },
    { "fr", "Français", "Connecté à %s", "Déconnecté de %s", "Connecté à un appareil Bluetooth", "Déconnecté d'un appareil Bluetooth" },
    { "es", "Español", "Conectado a %s", "Desconectado de %s", "Conectado a un dispositivo Bluetooth", "Desconectado de un dispositivo Bluetooth" },
    { "it", "Italiano", "Connesso a %s", "Disconnesso da %s", "Connesso a un dispositivo Bluetooth", "Disconnesso da un dispositivo Bluetooth" },
    { "pt", "Português", "Conectado a %s", "Desconectado de %s", "Conectado a um dispositivo Bluetooth", "Desconectado de um dispositivo Bluetooth" },
    { "nl", "Nederlands", "Verbonden met %s", "Verbinding met %s verbroken", "Verbonden met een Bluetooth-apparaat", "Verbinding met een Bluetooth-apparaat verbroken" },
    { "sv", "Svenska", "Ansluten till %s", "Frånkopplad från %s", "Ansluten till en Bluetooth-enhet", "Frånkopplad från en Bluetooth-enhet" },
    { "da", "Dansk", "Forbundet til %s", "Afbrudt fra %s", "Forbundet til en Bluetooth-enhed", "Afbrudt fra en Bluetooth-enhed" },
    { "nb", "Norsk", "Koblet til %s", "Koblet fra %s", "Koblet til en Bluetooth-enhet", "Koblet fra en Bluetooth-enhet" },
    { "fi", "Suomi", "Yhdistetty laitteeseen %s", "Yhteys laitteeseen %s katkaistu", "Yhdistetty Bluetooth-laitteeseen", "Yhteys Bluetooth-laitteeseen katkaistu" },
    { "pl", "Polski", "Połączono z %s", "Rozłączono z %s", "Połączono z urządzeniem Bluetooth", "Rozłączono z urządzeniem Bluetooth" },
    { "ro", "Română", "Conectat la %s", "Deconectat de la %s", "Conectat la un dispozitiv Bluetooth", "Deconectat de la un dispozitiv Bluetooth" },
};
const int bt_lang_count = (int)(sizeof bt_langs / sizeof bt_langs[0]);
static const char *bt_lang_codes[sizeof bt_langs / sizeof bt_langs[0]];

static int mic_level = MICGAIN_LEVEL, bt_lang;
static _Atomic int duck_db = 16;                        /* music_duck: what the music is turned down by while the assistant listens, thinks or speaks (was a fixed 1/6 = 15.6 dB; 16: about that in whole dB) */
static int bt_audio = 1, bt_speaker, whisper = 1;      /* features kept here; bt_speaker's default: settings_load */
static atomic_int bt_note_name;                       /* Bluetooth threads read it without core_lock */

int settings_bluetooth_note_name(void) { return atomic_load(&bt_note_name); }
static int bt_proxy = 1;                                /* on: what every Echo did before the switch came (issue #152) */
static int light_sensor;                                /* off: auto brightness moved the level in HA's history all day (forum, 2026-10-15) */
#ifndef WIFI_ROAMING
#define WIFI_ROAMING 0                  /* the Makefile's: 1 where device.conf has WIFI_SERVICE (root stops wifisvc, roam.sh roams) */
#endif
static int kiosk_net = 1;                                 /* lockdown.sh reads it from state/config */
static int wifi_roam = 1;                                 /* root's roam.sh reads it from state/config */
static int kiosk_mic;                                     /* off: main.sh keeps RECORD_AUDIO from the app; it reads state/config */
static int kiosk_cam;                                     /* off: and CAMERA */
static int kiosk_dlna;                                    /* off: lockdown.sh admits the app's DLNA renderer only on "=on" */
static int thread_nat64, thread_pd, thread_csl;            /* off: root's main.sh reads them (radio_watch) */
static int radio_program;                                  /* 0 ours (gprcp), 1 Amazon's ot-rcp: main.sh radio_watch */
static const char *const radio_programs[] = { "ours", "amazon" };
static int bt_stay;                                     /* a2dp.c gets it only while the feature is on: off drops the link */
static int plugins;                                     /* off: no plugin runs (plugin.h, docs/plugins.md) */
static int community;                                   /* off: only official plugins are installed and run (plugin_community) */
static int loading;                                     /* settings_load reads state/config (put) */
static int arbitration_ring;                           /* off: keep the current wake word indicator by default */
static int wake_events;                                 /* off: an event per near miss is HA history most homes never read */
static int request_text;                                /* off: what people say kept in HA's history is theirs to choose */
static int ring_live;                                   /* off: thirteen more entities only for those who want them */
/* The Echo Show's backlight, as stock's Display settings have it (KnightSettings: "Adaptive brightness" is Android's
 * screen_brightness_mode, its slider screen_brightness or, adaptive, screen_auto_brightness_adj).  Kept here, applied
 * by root's main.sh backlight from state/config.  Off and 47 % (setting 120 of 255) by default: what every Show ran at
 * since stock's curve held a dim room's backlight at 5/255 (issue #126, PLAN.md) */
static int backlight_auto, backlight_level = 47, backlight_adjust;
/* The Echo Show 8 2nd gen's "Adaptive Color" (stock's Display settings, issue #162): the screen's white follows the
 * room's light, yellow at night.  Applied by root's main.sh backlight through the binder service ambientdisplayinfo.
 * Off by default: dashboard colours stay constant.  The requested value is saved separately from root's readback,
 * so a failed Binder call cannot look successful or change the preference when another setting is saved */
static int adaptive_colour, loading_preset;

static const char *state_dir(void) { const char *e = getenv("HASSMIC_STATE"); return e ? e : "/data/local/hassmic/state"; }
static void path(char *out, size_t cap, const char *file) { snprintf(out, cap, "%s/%s", state_dir(), file); }

/* ---------------------------------------------------------------- the log's detail, off again after a day (issue #363) */

static int log_detail[LOG_TOPICS];                      /* log_requests .. log_lights, as state/config has them */
static int log_words_v;                                 /* log_words as stored: logread.c's own may be forced on (tests) */
/* When the detail goes off: state/log_until, "<boot id> <CLOCK_BOOTTIME ms> <wall s, 0 none>".  Within one boot the
 * boot's own clock (the wall clock jumps when root sets it); after a reboot the wall clock, once it is set (Home
 * Assistant's, NTP's), and until then the detail stays on, a day of this boot at the most: a reboot is often part of
 * the trouble it is on for, and an Echo that never gets the time again must not keep it for good.  A deadline with no
 * wall time (the clock was never set while it ran: Wyoming, no time from anyone) lasts a day of the next boot.  Written on
 * a switch and once more when the clock comes: not per tick, /data is flash */
static struct { char boot[48]; long long boot_ms, wall; int read, mine; } until;
static int settings_write(void);                 /* settings_save's, 0 written */
/* night_mode .. night_screen_brightness, in the table's order.  Ring and screen as by day unless asked: their automatic
 * brightness goes darker in a dark room than most fixed levels */
static int night_set[] = { 0, 22 * 60, 7 * 60, 1, 1, 1, 20, 0, 5, 0, 10 };

static long long detail_ms(void) { const char *e = getenv("HASSMIC_LOG_DETAIL_MS"); return e ? atoll(e) : 24LL * 3600 * 1000; }  /* tests */
static long long boottime_ms(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static const char *this_boot(void)
{
    static char id[48];
    if (!id[0]) {
        const char *e = getenv("HASSMIC_BOOT_ID"); FILE *f = fopen(e ? e : "/proc/sys/kernel/random/boot_id", "r");
        if (!f || !fgets(id, sizeof id, f)) snprintf(id, sizeof id, "-");
        if (f) fclose(f);
        id[strcspn(id, "\n ")] = 0;
        if (!id[0]) snprintf(id, sizeof id, "-");
    }
    return id;
}
static void until_write(void)
{
    char p[300], t[120]; path(p, sizeof p, "log_until");
    int n = snprintf(t, sizeof t, "%s %lld %lld\n", until.boot, until.boot_ms, until.wall);
    if (statefile_write(p, 0666, t, (size_t)n)) fprintf(stderr, "log: cannot write %s\n", p);
}
static void log_arm(void)
{
    snprintf(until.boot, sizeof until.boot, "%s", this_boot());
    until.boot_ms = boottime_ms() + detail_ms();
    until.wall = clock_synced() ? (long long)time(NULL) + detail_ms() / 1000 : 0;
    until.read = 1; until.mine = 1; until_write();
}
/* the deadline's boot is this one: by the boot id, or, where none can be read ("-" in every boot), only one this run
 * armed itself (CLOCK_BOOTTIME starts again at a reboot: another boot's would last as long as that one had been up) */
/* No boot id ("-": none readable) is this boot's only where its uptime is past the moment it was armed (a day before
 * its deadline): a plain restart of hassmic keeps its day, a deadline armed further on in uptime is another boot's.
 * One that only looks this boot's (a later boot up longer than that) goes off by the wall clock too (settings_log_tick) */
static int same_boot(void)
{
    if (until.mine) return 1;
    if (strcmp(until.boot, "-")) return !strcmp(until.boot, this_boot());
    return !strcmp(this_boot(), "-") && boottime_ms() >= until.boot_ms - detail_ms();
}
static void until_read(void)
{
    char p[300]; path(p, sizeof p, "log_until"); FILE *f = fopen(p, "r");
    until.read = 1; until.mine = 0;
    if (!f || fscanf(f, "%47s %lld %lld", until.boot, &until.boot_ms, &until.wall) != 3) until.boot[0] = 0, until.boot_ms = until.wall = 0;
    if (f) fclose(f);
}

/* core_lock held: main.c's volume_led_thread, every 10 s */
void settings_log_tick(void)
{
    int any = 0;
    for (int i = 0; i < LOG_TOPICS; i++) any |= log_detail[i];
    if (!any || log_topics_forced()) return;
    if (!until.read) until_read();
    /* on with no deadline (state/config by hand, or its write failed): a day from now, armed here only (never by a
     * look at the page), and in memory too where the flash refuses the file */
    if (!until.boot[0]) log_arm();
    long long now = boottime_ms(); const char *why = NULL;
    if (same_boot()) {
        if (now >= until.boot_ms) why = "a day after it was switched on";
        else if (!strcmp(until.boot, "-") && until.wall && clock_synced() && (long long)time(NULL) >= until.wall) why = "a day after it was switched on";
        else if (!until.wall && clock_synced()) { until.wall = (long long)time(NULL) + (until.boot_ms - now) / 1000; until_write(); }
    } else if (until.wall && clock_synced()) { if ((long long)time(NULL) >= until.wall) why = "a day after it was switched on"; }
    else if (now >= detail_ms())                        /* (no clock now, or none when it was armed: a day of this boot) */
        why = until.wall ? "after a restart, a day up without the time: its day is over for sure"
            : "a day up since a restart, switched on before the Echo knew the time";
    if (!why) return;
    for (int i = 0; i < LOG_TOPICS; i++) { log_detail[i] = 0; log_topic_set((enum log_topic)i, 0); }
    fprintf(stderr, "log: detail switched off again, %s\n", why);
    /* the deadline goes only once state/config says off: with it gone and the config still on (a full flash, a kill
     * in between), the next start armed a new day, again and again */
    if (!settings_write()) { char p[300]; path(p, sizeof p, "log_until"); unlink(p); until.read = 0; }
    core_settings_changed();
}

/* seconds until the detail goes off (the page), -1 when none is on, -2 not known until the clock is set (another
 * boot's deadline: the tick keeps it on until then) */
long settings_log_left(void)
{
    int any = 0;
    for (int i = 0; i < LOG_TOPICS; i++) any |= log_detail[i];
    if (!any || log_topics_forced()) return -1;
    if (!until.read) until_read();                      /* (only read: the tick arms one that is missing) */
    if (!until.boot[0]) return (long)(detail_ms() / 1000);
    if (same_boot()) { long long l = (until.boot_ms - boottime_ms()) / 1000; return l > 0 ? (long)l : 0; }
    if (!until.wall) { long long up = (detail_ms() - boottime_ms()) / 1000; return up > 0 ? (long)up : 0; }   /* (armed without the time: a day of this boot) */
    if (!clock_synced()) return -2;                     /* on until the clock is set, then as long as is left (a day up at most) */
    long long l = until.wall - (long long)time(NULL); return l > 0 ? (long)l : 0;
}

static int colour_supported(void) { return board.adaptive_colour || getenv("HASSMIC_FAKE_ADAPTIVE_COLOUR"); }

static int colour_actual(void)
{
    const char *p = getenv("HASSMIC_FAKE_ADAPTIVE_COLOUR");
    if (!colour_supported()) return -1;
    FILE *f = fopen(p ? p : "/data/local/hassmic/adaptive-colour", "r");
    if (!f) return -1;
    char v[8]; int n = fread(v, 1, sizeof v, f); fclose(f);
    return n == 2 && v[1] == '\n' && (v[0] == '0' || v[0] == '1') ? v[0] - '0' : -1;
}

/* ---------------------------------------------------------------- the table */

enum id { WAKE_ENGINE, SPEECH_LANG, WAKE_ADAPT, WAKE_CLIPS, MIC_LEVEL, DENOISE, WAKE_SOUND, SOUND_TOUCH, SOUND_MICS_OFF, SOUND_MICS_ON, SOUND_VOLUME, SOUND_BT_ON, SOUND_BT_OFF, WAKE_SOUND_REMOVAL, MUTE, DND, TIMER_RING, TIMER_SOUND, TIMER_STOP_ANY, TIMER_STOP_OTHERS, STOP_ENDS, STOP_CHECK, ANSWER_VOICE, MULTI_PRESS, BUTTON_RESET, WAKE_IN_REQ, END_REQ, BT_ANNOUNCE, BT_LANG, LED_AUTO, LED_LEVEL, RING_ROT, BAND, MUSIC_PAGE, SCR_AUTO, SCR_LEVEL, SCR_ADJUST, SCR_COLOUR, SCREEN_TEXT, SCREEN_HOLD, SCREEN_TIMERS, SCR_SLEEP, SCR_CLOCK, SCR_MOTION_KEEP, SCR_MOTION_WAKE, ARB, ARB_RING, ARB_MODE, ARB_AUTO, ARB_WINDOW, ARB_OFFSET, SOUND, WHISPER, WAKE_EVENTS, PLUGINS, COMMUNITY, REQUEST_TEXT, RING_LIVE, WIFI_MOTION,
          WIFI_SENS, ULTRASOUND_MOTION, ULTRASOUND_RANGE, ULTRASOUND_SENS, WIFI_SIGNAL, AMBIENT_TEMP, AUDIO_JACK, LIGHT_SENSOR, BT_PROXY, BT_AUDIO, BT_RECONNECT, BT_SPEAKER, BT_OUT_DELAY, BT_OUT_AWAKE, BT_OUT_STAY, DROPIN, DROPIN_ANSWER, BT_CALLS, UPDATES, HTTPS_VERIFY, NTP_ON, WIFI_ROAM, KIOSK_NET, KIOSK_MIC, KIOSK_CAM, KIOSK_DLNA, RADIO, THREAD_ROLE, ZIGBEE_ROLE, THREAD_NAT64, THREAD_PD, THREAD_CSL, RADIO_PROGRAM, SS_UNPAIRED, EQ_BASS, EQ_MID, EQ_TREBLE, SPK_GAIN, DUCK, DUCK_OTHERS, VOLUME, VOL_SPLIT,
          ASSIST_LINK, ASSIST_LEVEL, ASSIST_OFFSET, SOUNDS_LINK, SOUNDS_LEVEL, SOUNDS_OFFSET, TIMER_LINK, TIMER_LEVEL, TIMER_OFFSET,
          CALL_LINK, CALL_LEVEL, CALL_OFFSET,
          VOL_EVEN, VOL_STEP, BT_NOTE_NAME,
          NIGHT_MODE, NIGHT_FROM, NIGHT_UNTIL, NIGHT_DND, NIGHT_WAKE, NIGHT_VOL, NIGHT_VOL_AT, NIGHT_RING, NIGHT_RING_AT, NIGHT_SCREEN, NIGHT_SCREEN_AT,
          LOG_WORDS, LOG_REQ, LOG_ARB, LOG_MUS, LOG_BT, LOG_NET, LOG_PLUG, LOG_LIGHT, NSET };

/* Features ("Features" group, feature = 1): Home Assistant lists their entities only while they are on (proto_esphome.c
 * listed()); everything else here is on the settings page only, except what Home Assistant always shows (wake sound,
 * mute, do not disturb, LEDs, equalizer). */
static const struct setting table[NSET] = {
    /* main.c keeps it; microWakeWord's models are in state/mww (mww_store.c), not in an export */
    [WAKE_ENGINE] = { "wake_engine", "Wake word engine", "Wake word", NULL, S_CHOICE, 0, 0, 1, 0 },
    /* which language's aligner finds the wake word's end (wakealign.h, main.c align_resolve): the speakers', not the wake
     * word model's (German voices saying the English "Alexa": 48 of 75 right with German aligners, 23 with English) */
    [SPEECH_LANG] = { "speech_language", "Language you speak", "Wake word", NULL, S_CHOICE, 0, 0, 1, 0 },
    /* the aligner's speaker adaptation (wakealign.h, main.c align_thread): learnt from this home's requests */
    [WAKE_ADAPT]  = { "wake_word_adaptation", "Learn how the wake word is said here", "Wake word", NULL, S_BOOL, 0, 1, 1, 0 },
    /* wakeclip.c (issue #356): what the engine heard before each wake word, kept on the Echo for the owner to train
     * false wakes away.  Off; not exported (seconds of the room's sound before every wake word: each Echo's owner
     * switches it there); no entity */
    [WAKE_CLIPS]  = { "wake_clips", "Keep wake word clips", "Wake word", NULL, S_BOOL, 0, 1, 0, 0 },
    [MIC_LEVEL]   = { "mic_level", "Mic level", "Voice", "dBFS", S_INT, MICGAIN_LEVEL_MIN, MICGAIN_LEVEL_MAX, 1, 0 },
    [DENOISE]     = { "noise_reduction", "Noise reduction", "Voice", NULL, S_CHOICE, 0, 0, 1, 0 },
    [WAKE_SOUND]  = { "wake_sound", "Wake sound", "Voice", NULL, S_CHOICE, 0, 0, 1, 0 },
    /* the page's Sounds card, a switch per sound beside Home Assistant's "Wake sound" (main.c sound_request); until
     * these came that switch stood for all of them, as settings_load still reads it once */
    [SOUND_TOUCH]    = { "sound_touch", "Action button sound", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    [SOUND_MICS_OFF] = { "sound_mics_off", "Microphone off sound", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    [SOUND_MICS_ON]  = { "sound_mics_on", "Microphone on sound", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    [SOUND_VOLUME]   = { "sound_volume", "Volume keys sound", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    [SOUND_BT_ON]    = { "sound_bluetooth_on", "Bluetooth connected sound", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    [SOUND_BT_OFF]   = { "sound_bluetooth_off", "Bluetooth disconnected sound", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    /* earsup.c; experimental: a card of the page's Features, but no feature: it has no entities, and switching a
     * feature makes Home Assistant reconnect */
    [WAKE_SOUND_REMOVAL] = { "wake_sound_removal", "Wake sound removal (experimental)", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    [MUTE]        = { "mute", "Mute", "Voice", NULL, S_BOOL, 0, 1, 0, 0 },            /* what the Echo is doing right now */
    [DND]         = { "do_not_disturb", "Do not disturb", "Voice", NULL, S_BOOL, 0, 1, 0, 0 },
    [TIMER_RING]  = { "timer_ring", "Timers ring for", "Voice", "s", S_INT, 0, 600, 1, 0 },     /* 0: until stopped */
    /* main.c keeps it (default: stock's timer tone, core_timer_sound_default); an uploaded sound stays on its Echo
     * (state/timer_sound.wav), an export says only "custom" */
    [TIMER_SOUND] = { "timer_sound", "Timer sound", "Voice", NULL, S_CHOICE, 0, 0, 1, 0 },
    [TIMER_STOP_ANY] = { "timer_stop_any", "Any request stops a ringing timer", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    /* ringstop.c keeps it (issue #161): this Echo's ring ends on a "stop" another Echo of the network heard */
    [TIMER_STOP_OTHERS] = { "timer_stop_from_others", "A stop another Echo heard ends the ring", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    /* buttons.c keeps it: double press of the action button = next, triple = previous; a single press waits 450 ms */
    [MULTI_PRESS] = { "multi_press", "Double and triple press of the action button", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    /* issue #429: off, the action button held resets nothing; root reads the line too and stops Amazon's own reset at
     * 21 s (main.sh stock_reset), so the name and "off" are its as well */
    [BUTTON_RESET] = { "button_reset", "Factory reset by holding the action button", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    [STOP_ENDS]   = { "stop_ends_listening", "Stop after the wake word ends listening", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    /* main.c stop_keyword (issue #395): on, a "stop" only counts once the voice ended right after it (and alexa-de-DE's
     * score was high enough); off, every one at once, as before */
    [STOP_CHECK]  = { "stop_check", "Check that stop was said alone", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    /* main.c core_transcript (issue #240): "<wake word>, answer" answers a ringing Drop In or plugin's call too, in a run
     * this Echo's own wake word began.  No entity in Home Assistant (the page, an import, a preset set it): Home
     * Assistant may not grant itself what it lets it do (SECURITY.md) */
    [ANSWER_VOICE] = { "answer_by_voice", "Answer calls by voice", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    /* main.c: the request's audio from the wake word on (replay_whole); not with Home Assistant's wake word */
    [WAKE_IN_REQ] = { "wake_word_in_request", "Wake word in the request", "Voice", NULL, S_BOOL, 0, 1, 1, 0 },
    /* micend.c, issue #66: ESPHome only (Wyoming has no end of audio here) */
    [END_REQ]     = { "end_of_request", "End of request heard on the Echo (experimental)", "Voice", NULL, S_CHOICE, 0, 0, 1, 0 },
    [BT_ANNOUNCE] = { "bluetooth_announcements", "Bluetooth announcements", "Bluetooth", NULL, S_BOOL, 0, 1, 1, 0 },
    [BT_LANG]     = { "bluetooth_announcement_language", "Announcement language", "Bluetooth", NULL, S_CHOICE, 0, 0, 1, 0 },
    [LED_AUTO]    = { "led_auto_brightness", "LED auto brightness", "Lights", NULL, S_BOOL, 0, 1, 1, 0 },
    [LED_LEVEL]   = { "led_brightness", "LED brightness", "Lights", "%", S_INT, 0, 100, 1, 0 },
    /* ring.c keeps it: where the light's fill starts.  Not exported: it is for how this Echo stands */
    [RING_ROT]    = { "ring_rotation", "Light ring rotation", "Lights", "LEDs", S_INT, 0, 23, 0, 0 },   /* settings_max() */
    /* screen.c tells the UI (src/ui/scene.c music_page_tick): the Playing tab in place of the face, or of the home app
     * too, while a track plays; only where the model has the UI */
    [MUSIC_PAGE]  = { "music_on_screen", "Music on the screen while it plays", "Lights", NULL, S_CHOICE, 0, 0, 1, 0 },
    /* ring_band.c: the screen's rows kept for the light band (stock's attention line is 10) */
    [BAND]        = { "light_band", "Light band", "Lights", "px", S_INT, 0, 40, 1, 0 },
    /* the backlight (backlight_auto above): the level with adaptive off, the shift of Amazon's lux curve with it on
     * (-100..100 = screen_auto_brightness_adj -1..1) */
    [SCR_AUTO]    = { "screen_brightness_auto", "Adaptive brightness", "Lights", NULL, S_BOOL, 0, 1, 1, 0 },
    [SCR_LEVEL]   = { "screen_brightness", "Screen brightness", "Lights", "%", S_INT, 1, 100, 1, 0 },
    [SCR_ADJUST]  = { "screen_brightness_adjust", "Adaptive brightness adjustment", "Lights", NULL, S_INT, -100, 100, 1, 0 },
    [SCR_COLOUR]  = { "screen_adaptive_colour", "Adaptive colour", "Lights", NULL, S_BOOL, 0, 1, 1, 0 },     /* adaptive_colour above */
    /* screen.c, the UI's words.c: what was said and the reply over the screen.  Off: words people say are shown only
     * where someone wants them shown */
    [SCREEN_TEXT] = { "screen_text", "Speech on screen", "Lights", NULL, S_BOOL, 0, 1, 1, 0 },
    /* how long the words stay once the Echo is idle again; 0 until the next request */
    [SCREEN_HOLD] = { "screen_text_seconds", "Speech stays for", "Lights", "s", S_INT, 0, 120, 1, 0 },
    /* running timers counted down, a ringing one pulsing, on the same layer */
    [SCREEN_TIMERS] = { "screen_timers", "Timers on screen", "Lights", NULL, S_BOOL, 0, 1, 1, 0 },
    /* screen.c, the UI's face.c: a screen saver, the time and date across the screen where it went dark */
    [SCR_CLOCK]   = { "screen_clock", "Clock when idle", "Lights", NULL, S_BOOL, 0, 1, 1, 0 },
    /* the screen's timeout in place of stock's 5 min (mic off and Do not disturb: 1 min at most); 0 never: ring_band.c
     * sets it, or with the clock on over our own screen, the UI counts it */
    [SCR_SLEEP]   = { "screen_sleep_minutes", "Screen sleeps after", "Lights", "min", S_INT, 0, 120, 1, 0 },
    /* screen.c, ring_band.c, the UI's face.c: Wi-Fi motion (wifimotion.c) as activity for that timeout, and a dark
     * screen woken by motion; listed where the Echo has both, the page shows them while Wi-Fi motion is on */
    [SCR_MOTION_KEEP] = { "screen_motion_keep", "Motion keeps the screen on", "Lights", NULL, S_BOOL, 0, 1, 1, 0 },
    [SCR_MOTION_WAKE] = { "screen_motion_wake", "Motion wakes the screen", "Lights", NULL, S_BOOL, 0, 1, 1, 0 },
    [ARB]         = { "arbitration", "Wake word arbitration with other Echos", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [ARB_RING]    = { "arbitration_ring", "Show the ring while choosing an Echo", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    /* arb.c keeps them in memory, state/config on disk: lockdown.sh admits Kiosk Satellite's port by it */
    [ARB_MODE]    = { "arbitration_mode", "Arbitration mode", "Features", NULL, S_CHOICE, 0, 0, 1, 0 },
    [ARB_AUTO]    = { "arbitration_window_auto", "Learn the wait from the network", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    [ARB_WINDOW]  = { "arbitration_window", "Arbitration window", "Features", "ms", S_INT, 100, 1000, 1, 0 },
    [ARB_OFFSET]  = { "arbitration_offset", "Kiosk Satellite loudness offset", "Features", "dB", S_INT, -20, 20, 1, 0 },
    [SOUND]       = { "sound_detection", "Sound detection", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [WHISPER]     = { "whisper_detection", "Whisper detection", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    /* proto_esphome.c's "Wake word" event entity (core_wake_events, issue #48) */
    [WAKE_EVENTS] = { "wake_events", "Wake word events", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    /* plugin.c: programs beside hassmic, in a sandbox.  Exported, copied by Compare & copy and taken from an import
     * and a preset (the owner's decision, 2026-11-24): switched on, it runs what this Echo has installed, which its
     * owner accepted there with its action button, and installs nothing by itself: every install still takes that
     * Echo's button.  A feature: proto_esphome.c's "Plugin" event entity is listed while it is on (docs/plugins.md 5.4) */
    [PLUGINS]     = { "plugins", "Plugins", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    /* plugin.c, plugin_store.c: plugins the plugin index does not list as official (its community listings, files)
     * installed and run at all (docs/plugins.md 2.7, 3.3).  Off by default; a setting of the page's as any other, on
     * and off from an approved browser (no press: every such plugin is installed with the action button all the
     * same, W_PLUGIN), so exported, copied by Compare & copy and taken from a preset: what it lets in on another Echo
     * still takes that Echo's button at each install.  No entity: Home Assistant does not say what this Echo runs */
    [COMMUNITY]   = { "plugins_community", "Community plugins", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    /* proto_esphome.c's "Last heard" and "Last reply" text sensors (issue #53) */
    [REQUEST_TEXT] = { "request_text", "Request and reply text", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    /* ringlive.c: the ring's LEDs from Home Assistant, written by hassmic itself (12 lights, frames, animations, designs) */
    [RING_LIVE]   = { "ring_live", "Light ring live", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [WIFI_MOTION] = { "wifi_motion", "Wi-Fi motion (experimental)", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [WIFI_SENS]         = { "wifi_motion_sensitivity", "Wi-Fi motion sensitivity", "Features", NULL, S_INT, WIFIMOTION_SENS_MIN, WIFIMOTION_SENS_MAX, 1, 0 },
    [ULTRASOUND_MOTION] = { "ultrasound_motion", "Ultrasound motion", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [ULTRASOUND_RANGE]  = { "ultrasound_motion_range", "Ultrasound detection range", "Features", NULL, S_CHOICE, 0, 0, 1, 0 },
    [ULTRASOUND_SENS]   = { "ultrasound_motion_sensitivity", "Ultrasound detection sensitivity", "Features", NULL, S_CHOICE, 0, 0, 1, 0 },
    [WIFI_SIGNAL]       = { "wifi_signal", "Wi-Fi signal", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [AMBIENT_TEMP]      = { "ambient_temperature", "Ambient temperature", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [AUDIO_JACK]        = { "audio_jack", "Audio jack", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [LIGHT_SENSOR] = { "light_sensor", "Light sensor", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    /* proto_esphome.c bt_proxy(): off, the device info names no proxy, so Home Assistant sets up no scanner, and
     * subscriptions and GATT requests are refused (issue #152).  Disabling the entities in Home Assistant leaves the
     * scanner running: the proxy is no entity.  Phones, the speaker and Improv keep the controller */
    [BT_PROXY]    = { "bluetooth_proxy", "Bluetooth proxy", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [BT_AUDIO]    = { "bluetooth_audio", "Bluetooth audio from phones", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    /* a2dp.c keeps it: phones and other sources paged again after a link loss or a restart, as stock did (issue
     * #324); a choice about how the house's phones behave, so exported */
    [BT_RECONNECT] = { "bluetooth_reconnect", "Reconnect to phones", "Bluetooth", NULL, S_BOOL, 0, 1, 1, 0 },
    [BT_NOTE_NAME] = { "bluetooth_note_name", "Use the note as the Bluetooth name", "Bluetooth", NULL, S_BOOL, 0, 1, 0, 0 },
    [BT_SPEAKER]  = { "bluetooth_speaker", "Play on a Bluetooth speaker", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    /* what the speaker adds to the Echo's latency, for Sendspin's sync: a2dp.c keeps it (state/bt_speaker), per speaker
     * and Echo, so not exported */
    [BT_OUT_DELAY] = { "bluetooth_speaker_delay", "Bluetooth speaker delay", "Features", "ms", S_INT, 0, 1000, 0, 0 },
    /* btout.c keeps it; a fix for one speaker, so not exported either */
    [BT_OUT_AWAKE] = { "bluetooth_speaker_keep_awake", "Keep the speaker awake", "Features", NULL, S_BOOL, 0, 1, 0, 0 },
    /* a2dp.c keeps it; a battery speaker or a mains one, so per speaker as well */
    [BT_OUT_STAY] = { "bluetooth_speaker_stay_connected", "Stay connected when off", "Features", NULL, S_BOOL, 0, 1, 0, 0 },
    /* dropin.c keeps them in memory, state/config on disk */
    [DROPIN]      = { "drop_in", "Drop In", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [DROPIN_ANSWER] = { "drop_in_answer", "Drop In answers", "Features", NULL, S_CHOICE, 0, 0, 1, 0 },
    /* hfp.c keeps it: the Echo as a phone's hands-free unit (issue #233).  A feature: Home Assistant's "Phone call"
     * entities; off by default, as the hands-free record makes every phone paired after it send its calls here */
    [BT_CALLS]    = { "bluetooth_calls", "Phone calls over Bluetooth", "Features", NULL, S_BOOL, 0, 1, 1, 1 },
    [UPDATES]     = { "online_updates", "Online updates", "System", NULL, S_CHOICE, 0, 0, 1, 0 },
    /* https.c keeps it: media from a Home Assistant that serves HTTPS itself (issue #30) */
    [HTTPS_VERIFY] = { "https_verify", "Check HTTPS certificates", "System", NULL, S_BOOL, 0, 1, 1, 0 },
    /* sntp.c keeps it: an NTP server's time while Home Assistant gives none (Wyoming, no link; discussion #268).  Off
     * by default: NTP is unauthenticated.  Exported: a choice about the network, which the Echos share, and with it its
     * server (state/ntp_server, the page's /api/time): a name, not a row of the table, so settings_text and
     * settings_apply_text carry it as the line SNTP_SERVER_KEY */
    [NTP_ON]      = { "internet_time", "Time from the internet", "System", NULL, S_BOOL, 0, 1, 1, 0 },
    /* stored on/off: root's scripts/device/roam.sh moves the Echo to a stronger access point of its network unless
     * state/config says off (issue #234; where wifisvc is stopped, device.conf WIFI_SERVICE: Android's framework roams
     * on the others).  Exported: a choice about the network, which the Echos share */
    [WIFI_ROAM]   = { "wifi_roaming", "Move to a stronger access point", "System", NULL, S_BOOL, 0, 1, 1, 0 },
    /* stored on/off; root's lockdown.sh lets Kiosk Satellite's uid out unless state/config says off (screen models) */
    [KIOSK_NET]   = { "kiosk_internet", "Kiosk Satellite internet access", "System", NULL, S_BOOL, 0, 1, 0, 0 },
    /* stored on/off: root's main.sh grants or revokes the app's RECORD_AUDIO (screen models; not exported:
     * it lets an app record, so one Echo does not hand it to another) */
    [KIOSK_MIC]   = { "kiosk_mic", "Kiosk Satellite microphone", "System", NULL, S_BOOL, 0, 1, 0, 0 },
    [KIOSK_CAM]   = { "kiosk_camera", "Kiosk Satellite camera", "System", NULL, S_BOOL, 0, 1, 0, 0 },
    /* stored on/off: root's lockdown.sh admits the app's DLNA renderer (its TCP port, SSDP) from the LAN (issue #109;
     * not exported: it opens ports, so each Echo's owner switches it there) */
    [KIOSK_DLNA]  = { "kiosk_dlna", "Kiosk Satellite DLNA renderer", "System", NULL, S_BOOL, 0, 1, 0, 0 },
    /* radio.c, root's main.sh radio_watch from state/config: Thread or Zigbee on the Echo's 802.15.4 radio, and in
     * which role.  Not exported: a network has one coordinator, and its border routers and routers are placed one by
     * one, so one Echo's role is never another's.  No entity: Home Assistant does not move its own network's radio */
    [RADIO]       = { "radio", "Thread and Zigbee radio", "Radio", NULL, S_CHOICE, 0, 0, 0, 0 },
    [THREAD_ROLE] = { "thread_role", "Thread role", "Radio", NULL, S_CHOICE, 0, 0, 0, 0 },
    [ZIGBEE_ROLE] = { "zigbee_role", "Zigbee role", "Radio", NULL, S_CHOICE, 0, 0, 0, 0 },
    /* the border router's (main.sh radio_watch: ot-ctl, and for NAT64 the Echo's MASQUERADE and IPv4 forwarding).
     * Off by default: NAT64 lets Thread devices reach the internet through the Echo; prefix delegation gives the
     * Thread network a prefix of the home router's, routable from wherever that router routes.  Not exported */
    [THREAD_NAT64] = { "thread_nat64", "Thread devices reach IPv4 (NAT64)", "Radio", NULL, S_BOOL, 0, 1, 0, 0 },
    [THREAD_PD]   = { "thread_pd", "Thread network's prefix from your router", "Radio", NULL, S_BOOL, 0, 1, 0, 0 },
    /* CSL, sleepy devices on a schedule of their own (PLAN.md "Thread 1.4" 2.1, 2b.3; experimental, off): root loads
     * hassmic_gptime (the chip's clock for timed transmit, and its filter patched for 2015 frames and Enh-Acks) and
     * runs the border router built with the CSL transmitter, where the module took both (main.sh radio_csl) */
    [THREAD_CSL]  = { "thread_csl", "Sleepy devices on a schedule (CSL)", "Radio", NULL, S_BOOL, 0, 1, 0, 0 },
    /* the radio program under all of it (main.sh radio_watch): ours (gprcp: OpenThread's RCP on Qorvo's library,
     * PLAN.md "Thread 1.4") or Amazon's ot-rcp; root falls back to Amazon's for the boot where ours keeps failing */
    [RADIO_PROGRAM] = { "radio_program", "Radio program", "Radio", NULL, S_CHOICE, 0, 0, 0, 0 },
    [SS_UNPAIRED] = { "sendspin_unpaired", "Music Assistant without pairing", "Music", NULL, S_BOOL, 0, 1, 1, 0 },
    [EQ_BASS]     = { "equalizer_bass", "Equalizer bass", "Sound", "dB", S_INT, -6, 6, 1, 0 },
    [EQ_MID]      = { "equalizer_mid", "Equalizer mid", "Sound", "dB", S_INT, -6, 6, 1, 0 },
    [EQ_TREBLE]   = { "equalizer_treble", "Equalizer treble", "Sound", "dB", S_INT, -6, 6, 1, 0 },
    /* over stock (spkgain.c); not exported: speakers of one model differ (one Dot 2 is clean where another is too loud) */
    [SPK_GAIN]    = { "speaker_gain", "Speaker gain", "Sound", "dB", S_INT, 0, SPKGAIN_MAX, 0, 0 },  /* settings_max() */
    /* sendspin.c and a2dp.c read it through settings_duck_gain(); exported: how much the music gives way is about the household's taste, not the room */
    [DUCK]        = { "music_duck", "Music ducking", "Sound", "dB", S_INT, 0, 60, 1, 0 },
    /* duck.c keeps it: the music also goes down while another Echo answers a wake word this one heard (issue #165) */
    [DUCK_OTHERS] = { "duck_for_others", "Duck for other Echos", "Sound", NULL, S_BOOL, 0, 1, 1, 0 },
    /* the page draws these as one card of its own (web/app.js buildVolumes).  The volume itself (music's, with separate
     * volumes) is the mixer's or main.c's, not state/config's, and no export's: a volume is for the room it is in */
    [VOLUME]      = { "volume", "Volume", "Sound", "%", S_INT, 0, 100, 0, 0 },
    /* main.c keeps them (issue #32), three per kind in VOL_* order.  Each after what switches it: separate volumes on
     * starts the levels at the volume, following the music starts the offset where the level was and leaving it the
     * level where it played; saved or imported values then win.  Following the music is a feature: the kind's own
     * number leaves Home Assistant, the media player's volume moves it.  Exported: the switches and the offsets, how
     * the volumes relate; not a kind's own volume, which like the volume is for the room it is in */
    [VOL_SPLIT]   = { "separate_volumes", "Separate volumes", "Sound", NULL, S_BOOL, 0, 1, 1, 1 },
    /* main.c vol_even: what each volume sounds like, so exported (two Echos of a room at one number sound alike) */
    [VOL_EVEN]    = { "even_volume", "Even volume steps", "Sound", NULL, S_BOOL, 0, 1, 1, 0 },
    /* main.c vol_step: a press of a volume button, for the main volume and a kind's own alike (issue #425) */
    [VOL_STEP]    = { "volume_button_step", "Volume button step", "Sound", "%", S_INT, 1, VOL_STEP_MAX, 1, 0 },
    [ASSIST_LINK] = { "assistant_volume_linked", "Voice replies follow the music volume", "Sound", NULL, S_BOOL, 0, 1, 1, 1 },
    [ASSIST_LEVEL] = { "assistant_volume", "Voice replies volume", "Sound", "%", S_INT, 0, 100, 0, 0 },
    [ASSIST_OFFSET] = { "assistant_volume_offset", "Voice replies above the music", "Sound", NULL, S_INT, -VOL_OFFSET_MAX, VOL_OFFSET_MAX, 1, 0 },
    [SOUNDS_LINK] = { "sounds_volume_linked", "Echo sounds follow the music volume", "Sound", NULL, S_BOOL, 0, 1, 1, 1 },
    [SOUNDS_LEVEL] = { "sounds_volume", "Echo sounds volume", "Sound", "%", S_INT, 0, 100, 0, 0 },
    [SOUNDS_OFFSET] = { "sounds_volume_offset", "Echo sounds above the music", "Sound", NULL, S_INT, -VOL_OFFSET_MAX, VOL_OFFSET_MAX, 1, 0 },
    [TIMER_LINK]  = { "timer_volume_linked", "Timers follow the music volume", "Sound", NULL, S_BOOL, 0, 1, 1, 1 },
    [TIMER_LEVEL] = { "timer_volume", "Timer volume", "Sound", "%", S_INT, 0, 100, 0, 0 },
    [TIMER_OFFSET] = { "timer_volume_offset", "Timers above the music", "Sound", NULL, S_INT, -VOL_OFFSET_MAX, VOL_OFFSET_MAX, 1, 0 },
    [CALL_LINK]   = { "call_volume_linked", "Calls follow the music volume", "Sound", NULL, S_BOOL, 0, 1, 1, 1 },
    [CALL_LEVEL]  = { "call_volume", "Call volume", "Sound", "%", S_INT, 0, 100, 0, 0 },
    [CALL_OFFSET] = { "call_volume_offset", "Calls above the music", "Sound", NULL, S_INT, -VOL_OFFSET_MAX, VOL_OFFSET_MAX, 1, 0 },
    /* night_tick below (issue #237).  No feature (feature = 0) though its card is among them: Home Assistant always has
     * the switch, to switch it on with, and switching it must not close the links */
    [NIGHT_MODE]  = { "night_mode", "Night mode", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    [NIGHT_FROM]  = { "night_from", "Night starts at", "Features", NULL, S_TIME, 0, 1439, 1, 0 },
    [NIGHT_UNTIL] = { "night_until", "Night ends at", "Features", NULL, S_TIME, 0, 1439, 1, 0 },
    [NIGHT_DND]   = { "night_do_not_disturb", "Do not disturb at night", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    [NIGHT_WAKE]  = { "night_wake_sound_off", "No wake sound at night", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    [NIGHT_VOL]   = { "night_quieter", "Quieter at night", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    [NIGHT_VOL_AT] = { "night_volume", "Volume at night", "Features", "%", S_INT, 0, 100, 1, 0 },
    [NIGHT_RING]  = { "night_ring", "Dim the ring at night", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    [NIGHT_RING_AT] = { "night_ring_brightness", "Ring brightness at night", "Features", "%", S_INT, 0, 100, 1, 0 },
    [NIGHT_SCREEN] = { "night_screen", "Dim the screen at night", "Features", NULL, S_BOOL, 0, 1, 1, 0 },
    [NIGHT_SCREEN_AT] = { "night_screen_brightness", "Screen brightness at night", "Features", "%", S_INT, 1, 100, 1, 0 },
    /* What boot.log keeps (logread.h, issue #363).  The words: off by default, so what was said and answered is not
     * kept on the Echo; exported, a household's choice.  The detail of each topic: off, and off again detail_ms() (a day)
     * after the last was switched on (settings_log_tick): a switch left on from one evening's trouble wrote the flash for
     * months.  Not exported: for one Echo's trouble.  In LOG_REQ.. order = enum log_topic's */
    [LOG_WORDS]   = { "log_words", "Words and names in the log", "Log", NULL, S_BOOL, 0, 1, 1, 0 },
    [LOG_REQ]     = { "log_requests", "Requests and wake words in detail", "Log", NULL, S_BOOL, 0, 1, 0, 0 },
    [LOG_ARB]     = { "log_arbitration", "Arbitration and Drop In in detail", "Log", NULL, S_BOOL, 0, 1, 0, 0 },
    [LOG_MUS]     = { "log_music", "Music and volume in detail", "Log", NULL, S_BOOL, 0, 1, 0, 0 },
    [LOG_BT]      = { "log_bluetooth", "Bluetooth in detail", "Log", NULL, S_BOOL, 0, 1, 0, 0 },
    [LOG_NET]     = { "log_network", "Network and links in detail", "Log", NULL, S_BOOL, 0, 1, 0, 0 },
    [LOG_PLUG]    = { "log_plugins", "Plugins in detail", "Log", NULL, S_BOOL, 0, 1, 0, 0 },
    [LOG_LIGHT]   = { "log_lights", "Lights, screen and sensors in detail", "Log", NULL, S_BOOL, 0, 1, 0, 0 },
};

static int present(enum id i)
{
    switch (i) {
    case BT_ANNOUNCE: case BT_LANG: case BT_PROXY: case BT_AUDIO: case BT_RECONNECT: case BT_SPEAKER: case BT_OUT_DELAY: case BT_OUT_AWAKE: case BT_OUT_STAY: return ble_present();
    case WHISPER: return core_whisper_model();
    case SOUND: return sound_model() != SOUND_NONE;               /* the firmware has one on every model so far */
    case LIGHT_SENSOR: return core_lux() == core_lux();          /* a light sensor: not NAN */
    case LED_AUTO: return core_led_has_auto();
    case WIFI_MOTION: case WIFI_SENS: return wifimotion_present();
    case WIFI_SIGNAL: return wifirssi_present();
    case ULTRASOUND_MOTION: case ULTRASOUND_RANGE: case ULTRASOUND_SENS: return ultrasound_present();
    case AMBIENT_TEMP: return ambtemp_present();
    case AUDIO_JACK: return jack_present();
    case RING_LIVE: return ringlive_available();
    case ARB: case ARB_RING: case ARB_MODE: case ARB_AUTO: case ARB_WINDOW: case ARB_OFFSET: case DUCK_OTHERS: case TIMER_STOP_OTHERS: return arb_running();
    case DROPIN: case DROPIN_ANSWER: return dropin_running();
    case BT_CALLS: return ble_present() && hfp_present();
    case BT_NOTE_NAME: return ble_present();
    case SS_UNPAIRED: return core_sendspin_port != 0;
    case SPK_GAIN: return spkgain_present();
    case MULTI_PRESS: case BUTTON_RESET: return !board.action_combo;               /* the Shows: no action key, the volume pair stands in */
    case BAND: return ring_band_rows(-1) >= 0;
    case MUSIC_PAGE: return screen_ui();
    case KIOSK_NET: case KIOSK_MIC: case KIOSK_CAM: case KIOSK_DLNA: return board.kiosk;
    case RADIO: case THREAD_ROLE: case ZIGBEE_ROLE: case THREAD_NAT64: case THREAD_PD: case THREAD_CSL: case RADIO_PROGRAM: return radio_present();
    case WIFI_ROAM: { const char *e = getenv("HASSMIC_WIFI_ROAMING"); return e ? *e == '1' : WIFI_ROAMING; }     /* tests */
    case SCR_AUTO: case SCR_LEVEL: case SCR_ADJUST: case NIGHT_SCREEN: case NIGHT_SCREEN_AT: return board.backlight || getenv("HASSMIC_FAKE_BACKLIGHT");   /* tests */
    case SCR_COLOUR: return colour_actual() >= 0;
    case SCREEN_TEXT: return screen_words_on(-1) >= 0;
    case SCREEN_HOLD: return screen_words_hold(-1) >= 0;
    case SCREEN_TIMERS: return screen_timers_on(-1) >= 0;
    case SCR_CLOCK: return screen_clock(-1) >= 0;
    case SCR_SLEEP: return screen_sleep_min(-1) >= 0;
    case SCR_MOTION_KEEP: return screen_motion_keep(-1) >= 0 && wifimotion_present();
    case SCR_MOTION_WAKE: return screen_motion_wake(-1) >= 0 && wifimotion_present();
    case RING_ROT: return ring_band_rows(-1) < 0;                 /* LEDs to turn: the Dots' ring, not the band */
    case WAKE_CLIPS: return core_local_wake;                      /* -w remote: no engine here, no ring */
    default: return 1;
    }
}

float settings_duck_gain(void) { return powf(10.0f, -(float)duck_db / 20.0f); }

static int ids[NSET], nids = -1;
static void index_table(void)
{
    /* Root's backlight helper starts beside hassmic: a service discovered after the first page read still appears. */
    static int colour_present = -1;
    int colour = present(SCR_COLOUR);
    if (nids < 0 || colour != colour_present) {
        colour_present = colour; nids = 0;
        for (int i = 0; i < NSET; i++) if (i == SCR_COLOUR ? colour : present(i)) ids[nids++] = i;
    }
}
int settings_count(void) { index_table(); return nids; }
/* settings_count takes a snapshot: root may remove its readback while web.c iterates that count under core_lock. */
const struct setting *settings_at(int i) { if (nids < 0) index_table(); return i >= 0 && i < nids ? &table[ids[i]] : NULL; }
const struct setting *settings_find(const char *name)
{
    index_table();
    for (int i = 0; i < nids; i++) if (!strcmp(table[ids[i]].name, name)) return &table[ids[i]];
    return NULL;
}

/* the speaker gain's top is the control's: +12 dB on an Echo Dot 2, +2 on an Echo Dot 3; the rotation's, the ring's last LED */
int settings_min(const struct setting *s) { return s - table == SPK_GAIN ? spkgain_min() : s->min; }
int settings_max(const struct setting *s)
{
    return s - table == SPK_GAIN ? spkgain_max() : s - table == RING_ROT ? ring_leds() - 1 : s->max;
}

int settings_choices(const struct setting *s, const char *const **names)
{
    switch (s - table) {
    case DENOISE: *names = denoise_values; return 4;
    case WAKE_SOUND: *names = wake_sounds; return 3;
    case BT_LANG:
        for (int i = 0; i < bt_lang_count; i++) bt_lang_codes[i] = bt_langs[i].code;
        *names = bt_lang_codes; return bt_lang_count;
    case UPDATES: *names = update_channels; return 3;
    case ARB_MODE: *names = arb_modes; return 2;
    case RADIO: *names = radio_modes; return RADIO_MODES;
    case THREAD_ROLE: *names = radio_thread_roles; return THREAD_ROLES;
    case ZIGBEE_ROLE: *names = radio_zigbee_roles; return ZIGBEE_ROLES;
    case RADIO_PROGRAM: *names = radio_programs; return 2;
    case WAKE_ENGINE: return core_wake_engines(names);        /* the fixed three and the wake plugins (main.c) */
    case SPEECH_LANG: *names = speech_langs; return SPEECH_LANGS;
    case DROPIN_ANSWER: *names = dropin_answers; return 2;
    case MUSIC_PAGE: *names = music_pages; return 3;
    case TIMER_SOUND: *names = timer_sounds; return 4;
    case END_REQ: *names = micend_names; return MICEND_MODES;
    case ULTRASOUND_RANGE: case ULTRASOUND_SENS: *names = ultrasound_level_values; return ULTRASOUND_LEVELS;
    default: *names = NULL; return 0;
    }
}

static int switched_sound(int i)
{
    switch (i) {
    case SOUND_TOUCH: return SND_TOUCH;
    case SOUND_MICS_OFF: return SND_MICS_OFF;
    case SOUND_MICS_ON: return SND_MICS_ON;
    case SOUND_VOLUME: return SND_VOLUME;
    case SOUND_BT_ON: return SND_BT_ON;
    default: return SND_BT_OFF;
    }
}

int settings_get(const struct setting *s)
{
    switch (s - table) {
    case WAKE_ENGINE: return core_wake_engine(-1);
    case SPEECH_LANG: return speech_lang;
    case WAKE_ADAPT: return wake_adapt;
    case WAKE_CLIPS: return wakeclip_enable(-1);
    case MIC_LEVEL: return mic_level;
    case DENOISE: return core_mic_denoise(-1);
    case WAKE_SOUND: return core_wake_sound(-1);
    case SOUND_TOUCH: case SOUND_MICS_OFF: case SOUND_MICS_ON: case SOUND_VOLUME: case SOUND_BT_ON: case SOUND_BT_OFF:
        return core_sound_on(switched_sound(s - table), -1);
    case WAKE_SOUND_REMOVAL: return core_wake_sound_removal(-1);
    case MUTE: return core_soft_mute(-1);
    case DND: return core_dnd(-1);
    case TIMER_RING: return core_timer_ring(-1);
    case TIMER_SOUND: return core_timer_sound(-1);
    case TIMER_STOP_ANY: return core_timer_stop_any(-1);
    case TIMER_STOP_OTHERS: return ringstop_from_others(-1);
    case STOP_ENDS: return core_stop_ends_listening(-1);
    case STOP_CHECK: return core_stop_check(-1);
    case ANSWER_VOICE: return core_answer_by_voice(-1);
    case MULTI_PRESS: return buttons_multi_press(-1);
    case BUTTON_RESET: return buttons_hold_reset(-1);
    case WAKE_IN_REQ: return core_wake_in_request(-1);
    case END_REQ: return core_end_of_request(-1);
    case BT_ANNOUNCE: return core_bt_announce(-1);
    case BT_LANG: return bt_lang;
    case LED_AUTO: return core_led_auto(-1);
    case LED_LEVEL: return core_led_brightness(-1);
    case RING_ROT: return ring_rotation(-1);
    case SOUND: return core_sound(-1);
    case WIFI_MOTION: return wifimotion_enable(-1);
    case WIFI_SENS: return wifimotion_sensitivity(-1);
    case WIFI_SIGNAL: return wifirssi_enable(-1);
    case ULTRASOUND_MOTION: return ultrasound_enable(-1);
    case ULTRASOUND_RANGE: return ultrasound_range(-1);
    case ULTRASOUND_SENS: return ultrasound_sensitivity(-1);
    case AMBIENT_TEMP: return ambtemp_enable(-1);
    case AUDIO_JACK: return jack_enable(-1);
    case UPDATES: return update_channel(-1);
    case HTTPS_VERIFY: return https_verify(-1);
    case NTP_ON: return sntp_enabled(-1);
    case ARB: return arb_arbitrate(-1);
    case ARB_RING: return arbitration_ring;
    case ARB_MODE: return arb_mode(-1);
    case ARB_AUTO: return arb_window_auto(-1);
    case ARB_WINDOW: return arb_window(-1);
    case ARB_OFFSET: return arb_offset(INT_MIN);
    case WIFI_ROAM: return wifi_roam;
    case KIOSK_NET: return kiosk_net;
    case KIOSK_MIC: return kiosk_mic;
    case KIOSK_CAM: return kiosk_cam;
    case KIOSK_DLNA: return kiosk_dlna;
    case RADIO: return radio_mode(-1);
    case THREAD_ROLE: return radio_thread_role(-1);
    case ZIGBEE_ROLE: return radio_zigbee_role(-1);
    case THREAD_NAT64: return thread_nat64;
    case THREAD_PD: return thread_pd;
    case THREAD_CSL: return thread_csl;
    case RADIO_PROGRAM: return radio_program;
    case SS_UNPAIRED: return sendspin_unpaired(-1);
    case EQ_BASS: case EQ_MID: case EQ_TREBLE: return core_eq((int)(s - table) - EQ_BASS);
    case BT_PROXY: return bt_proxy;
    case BT_AUDIO: return bt_audio;
    case BT_RECONNECT: return a2dp_reconnect(-1);
    case BT_NOTE_NAME: return settings_bluetooth_note_name();
    case BT_SPEAKER: return bt_speaker;
    case BT_OUT_DELAY: return a2dp_out_delay(-1);
    case BT_OUT_AWAKE: return btout_keep_awake(-1);
    case BT_OUT_STAY: return bt_stay;
    case WHISPER: return whisper;
    case LIGHT_SENSOR: return light_sensor;
    case WAKE_EVENTS: return wake_events;
    case PLUGINS: return plugins;
    case COMMUNITY: return community;
    case REQUEST_TEXT: return request_text;
    case RING_LIVE: return ring_live;
    case DROPIN: return dropin_enable(-1);
    case DROPIN_ANSWER: return dropin_ask(-1);
    case BT_CALLS: return hfp_enable(-1);
    case SPK_GAIN: return spkgain_get();
    case DUCK: return duck_db;
    case DUCK_OTHERS: return duck_for_others(-1);
    case VOLUME: return core_volume();
    case VOL_SPLIT: return core_separate_volumes(-1);
    case VOL_EVEN: return core_even_volume(-1);
    case VOL_STEP: return core_volume_step(-1);
    case NIGHT_MODE: case NIGHT_FROM: case NIGHT_UNTIL: case NIGHT_DND: case NIGHT_WAKE: case NIGHT_VOL: case NIGHT_VOL_AT:
    case NIGHT_RING: case NIGHT_RING_AT: case NIGHT_SCREEN: case NIGHT_SCREEN_AT: return night_set[s - table - NIGHT_MODE];
    case ASSIST_LINK: case SOUNDS_LINK: case TIMER_LINK: case CALL_LINK: return core_kind_linked((int)(s - table - ASSIST_LINK) / 3, -1);
    case ASSIST_LEVEL: case SOUNDS_LEVEL: case TIMER_LEVEL: case CALL_LEVEL: return core_kind_volume((int)(s - table - ASSIST_LINK) / 3, -1);
    case ASSIST_OFFSET: case SOUNDS_OFFSET: case TIMER_OFFSET: case CALL_OFFSET: return core_kind_offset((int)(s - table - ASSIST_LINK) / 3);
    case BAND: return ring_band_rows(-1);
    case MUSIC_PAGE: return screen_music_page(-1);
    case SCR_AUTO: return backlight_auto;
    case SCR_LEVEL: return backlight_level;
    case SCR_ADJUST: return backlight_adjust;
    case SCR_COLOUR: { int v = colour_actual(); return v >= 0 ? v : adaptive_colour; }
    case SCREEN_TEXT: return screen_words_on(-1);
    case SCREEN_HOLD: return screen_words_hold(-1);
    case SCREEN_TIMERS: return screen_timers_on(-1);
    case SCR_CLOCK: return screen_clock(-1);
    case SCR_SLEEP: return screen_sleep_min(-1);
    case SCR_MOTION_KEEP: return screen_motion_keep(-1);
    case SCR_MOTION_WAKE: return screen_motion_wake(-1);
    case LOG_WORDS: return log_words_v;
    case LOG_REQ: case LOG_ARB: case LOG_MUS: case LOG_BT: case LOG_NET: case LOG_PLUG: case LOG_LIGHT: return log_detail[s - table - LOG_REQ];
    default: return 0;
    }
}

/* the module's own setter; saving and telling the protocol is the caller's */
static void put(enum id i, int v)
{
    switch (i) {
    case WAKE_ENGINE: core_wake_engine(v); break;
    case SPEECH_LANG: speech_lang = v; screen_language_changed(); break;
    case WAKE_ADAPT: wake_adapt = v; break;
    case WAKE_CLIPS: wakeclip_enable(v); break;
    case MIC_LEVEL: mic_level = v; core_mic_level(v); break;
    case DENOISE: core_mic_denoise(v); break;
    case WAKE_SOUND: core_wake_sound(v); break;
    case SOUND_TOUCH: case SOUND_MICS_OFF: case SOUND_MICS_ON: case SOUND_VOLUME: case SOUND_BT_ON: case SOUND_BT_OFF:
        core_sound_on(switched_sound(i), v); break;
    case WAKE_SOUND_REMOVAL: core_wake_sound_removal(v); break;
    case MUTE: core_soft_mute(v); break;
    case DND: core_dnd(v); break;
    case TIMER_RING: core_timer_ring(v); break;
    case TIMER_SOUND: core_timer_sound(v); break;              /* refused without its file: settings_set says so */
    case TIMER_STOP_ANY: core_timer_stop_any(v); break;
    case TIMER_STOP_OTHERS: ringstop_from_others(v); break;
    case STOP_ENDS: core_stop_ends_listening(v); break;
    case STOP_CHECK: core_stop_check(v); break;
    case ANSWER_VOICE: core_answer_by_voice(v); break;
    case MULTI_PRESS: buttons_multi_press(v); break;
    case BUTTON_RESET: buttons_hold_reset(v); break;
    case WAKE_IN_REQ: core_wake_in_request(v); break;
    case END_REQ: core_end_of_request(v); break;
    case BT_ANNOUNCE: core_bt_announce(v); break;
    case BT_LANG: bt_lang = v; break;
    case LED_AUTO: core_led_auto(v); break;
    case LED_LEVEL: core_led_brightness(v); break;              /* a level of its own: auto off, or it moves */
    case RING_ROT: ring_rotation(v); break;
    case SOUND: core_sound(v); break;
    case WIFI_MOTION: if (!loading && v && !wifimotion_enable(-1)) { wifimotion_enable(v); wifimotion_switched_on(); } else wifimotion_enable(v); break;
    case WIFI_SENS: wifimotion_sensitivity(v); break;
    case WIFI_SIGNAL: wifirssi_enable(v); break;
    case ULTRASOUND_MOTION: ultrasound_enable(v); break;
    case ULTRASOUND_RANGE: ultrasound_range(v); break;
    case ULTRASOUND_SENS: ultrasound_sensitivity(v); break;
    case AMBIENT_TEMP: ambtemp_enable(v); break;
    case AUDIO_JACK: jack_enable(v); break;
    case UPDATES: update_channel(v); break;
    case HTTPS_VERIFY: https_verify(v); break;
    case NTP_ON: sntp_enabled(v); break;
    case ARB: arb_arbitrate(v); break;                          /* arb.c keeps it */
    case ARB_RING: arbitration_ring = v; break;
    case ARB_MODE: arb_mode(v); break;
    case ARB_AUTO: arb_window_auto(v); break;
    case ARB_WINDOW: arb_window(v); break;
    case ARB_OFFSET: arb_offset(v); break;
    case WIFI_ROAM: wifi_roam = v; break;
    case KIOSK_NET: kiosk_net = v; break;
    case KIOSK_MIC: kiosk_mic = v; break;
    case KIOSK_CAM: kiosk_cam = v; break;
    case KIOSK_DLNA: kiosk_dlna = v; break;
    case RADIO: radio_mode(v); break;
    case THREAD_ROLE: radio_thread_role(v); break;
    case ZIGBEE_ROLE: radio_zigbee_role(v); break;
    case THREAD_NAT64: thread_nat64 = v; break;
    case THREAD_PD: thread_pd = v; break;
    case THREAD_CSL: thread_csl = v; break;
    case RADIO_PROGRAM: radio_program = v; break;
    case SS_UNPAIRED: sendspin_unpaired(v); break;              /* sendspin.c keeps it */
    case EQ_BASS: case EQ_MID: case EQ_TREBLE: core_set_eq(i - EQ_BASS, v); break;     /* the mixer keeps it */
    case BT_PROXY: bt_proxy = v; break;                    /* the links close (feature): proto_esphome.c ends scan and links */
    case BT_AUDIO: bt_audio = v; if (!v) a2dp_pair(0); break;                        /* paired phones still connect */
    case BT_RECONNECT: a2dp_reconnect(v); break;
    case BT_NOTE_NAME: atomic_store(&bt_note_name, v); a2dp_name_changed(); break;
    case BT_SPEAKER:                                            /* back on the Echo, and the link goes */
        bt_speaker = v; a2dp_out_stay(bt_stay && v); if (!v && a2dp_out_enabled()) a2dp_out_enable(0); break;
    case WHISPER: whisper = v; core_whisper_enable(v); break;
    case LIGHT_SENSOR: light_sensor = v; break;
    case WAKE_EVENTS: wake_events = v; break;
    /* (settings_load only notes these two: main.c told plugin.c and the store already, as this start ends up with
     * them, a preset's included, and settings_preset tells them once more at its end.  Told here, state/config's
     * value went to them in between where a preset says otherwise, and the broker could start or stop what the
     * preset keeps off; a review of 00d492a, 4) */
    case PLUGINS: if (plugins != v) { plugins = v; if (!loading) plugin_feature(v); } break;
    case COMMUNITY: community = v; if (!loading) plugin_community(v); break;
    case REQUEST_TEXT: request_text = v; break;
    case RING_LIVE: ring_live = v; ringlive_enable(v); break;    /* off: the ring back to ledcontroller, the palette's light */
    case BT_OUT_DELAY: a2dp_out_delay(v); break;                    /* a2dp.c saves it */
    case BT_OUT_AWAKE: btout_keep_awake(v); break;
    case BT_OUT_STAY: bt_stay = v; a2dp_out_stay(v && bt_speaker); break;
    case DROPIN: dropin_enable(v); break;
    case DROPIN_ANSWER: dropin_ask(v); break;
    case BT_CALLS: hfp_enable(v); break;
    case SPK_GAIN: spkgain_set(v); break;
    case DUCK: duck_db = v; break;
    case DUCK_OTHERS: duck_for_others(v); break;
    case VOLUME: core_set_volume(v); break;
    case VOL_SPLIT: core_separate_volumes(v); break;
    case VOL_EVEN: core_even_volume(v); break;
    case VOL_STEP: core_volume_step(v); break;
    case NIGHT_MODE: case NIGHT_FROM: case NIGHT_UNTIL: case NIGHT_DND: case NIGHT_WAKE: case NIGHT_VOL: case NIGHT_VOL_AT:
    case NIGHT_RING: case NIGHT_RING_AT: case NIGHT_SCREEN: case NIGHT_SCREEN_AT: night_set[i - NIGHT_MODE] = v; break;
    case ASSIST_LINK: case SOUNDS_LINK: case TIMER_LINK: case CALL_LINK: core_kind_linked((i - ASSIST_LINK) / 3, v); break;
    case ASSIST_LEVEL: case SOUNDS_LEVEL: case TIMER_LEVEL: case CALL_LEVEL: core_kind_volume((i - ASSIST_LINK) / 3, v); break;
    case ASSIST_OFFSET: case SOUNDS_OFFSET: case TIMER_OFFSET: case CALL_OFFSET: core_set_kind_offset((i - ASSIST_LINK) / 3, v); break;
    case BAND: ring_band_rows(v); break;
    case MUSIC_PAGE: screen_music_page(v); break;
    case SCR_AUTO: backlight_auto = v; break;                   /* root's main.sh sees state/config change */
    case SCR_LEVEL: backlight_level = v; break;
    case SCR_ADJUST: backlight_adjust = v; break;
    case SCR_COLOUR: adaptive_colour = v; break;                /* main.sh as well */
    case SCREEN_TEXT: screen_words_on(v); break;
    case SCREEN_HOLD: screen_words_hold(v); break;
    case SCREEN_TIMERS: screen_timers_on(v); break;
    case SCR_CLOCK: screen_clock(v); break;
    case SCR_SLEEP: screen_sleep_min(v); break;
    case SCR_MOTION_KEEP: screen_motion_keep(v); break;
    case SCR_MOTION_WAKE: screen_motion_wake(v); break;
    case LOG_WORDS: log_words_v = v; log_words_set(v); break;
    case LOG_REQ: case LOG_ARB: case LOG_MUS: case LOG_BT: case LOG_NET: case LOG_PLUG: case LOG_LIGHT:
        /* switched on (not read from the file): the 24 h begin again for all of them */
        if (v && !log_detail[i - LOG_REQ] && !loading) log_arm();
        log_detail[i - LOG_REQ] = v; log_topic_set((enum log_topic)(i - LOG_REQ), v);
        if (!v && !loading) {                           /* the last one off: its deadline gone too (never a stale one for the next) */
            int any = 0; for (int k = 0; k < LOG_TOPICS; k++) any |= log_detail[k];
            if (!any) { char p[300]; path(p, sizeof p, "log_until"); unlink(p); until.read = 0; until.boot[0] = 0; }
        }
        break;
    default: break;
    }
}

/* text to a value: -1 if it is not one of s's */
static int parse(const struct setting *s, const char *v, int *out)
{
    const char *const *names; char *end; long n;
    switch (s->type) {
    case S_BOOL:
        if (!strcmp(v, "on") || !strcmp(v, "1") || !strcmp(v, "true")) { *out = 1; return 0; }
        if (!strcmp(v, "off") || !strcmp(v, "0") || !strcmp(v, "false")) { *out = 0; return 0; }
        return -1;
    case S_INT:
        n = strtol(v, &end, 10);
        if (!*v || *end || n < settings_min(s) || n > settings_max(s)) return -1;
        *out = (int)n; return 0;
    case S_TIME: {
        int h = -1, m = -1, k = 0;
        if (sscanf(v, "%2d:%2d%n", &h, &m, &k) != 2 || v[k] || h < 0 || h > 23 || m < 0 || m > 59) return -1;
        *out = h * 60 + m; return 0;
    }
    case S_CHOICE:
        for (int i = 0, k = settings_choices(s, &names); i < k; i++) if (!strcasecmp(v, names[i])) { *out = i; return 0; }
        if (s - table == WAKE_SOUND) {      /* a switch's other words, as S_BOOL took them before it had three values */
            if (!strcmp(v, "1") || !strcmp(v, "true")) { *out = 1; return 0; }
            if (!strcmp(v, "0") || !strcmp(v, "false")) { *out = 0; return 0; }
        }
        if (s - table == DENOISE) for (int i = 0; i < 4; i++) if (!strcasecmp(v, denoise_names[i])) { *out = i; return 0; }
        if (s - table == BT_LANG) for (int i = 0; i < bt_lang_count; i++) if (!strcmp(v, bt_langs[i].name)) { *out = i; return 0; }
        return -1;
    }
    return -1;
}

static size_t format(const struct setting *s, int v, char *out, size_t cap)
{
    const char *const *names;
    if (s->type == S_TIME) return (size_t)snprintf(out, cap, "%02d:%02d", v / 60, v % 60);
    if (s->type == S_BOOL) return (size_t)snprintf(out, cap, "%s", v ? "on" : "off");
    if (s->type == S_CHOICE) { int k = settings_choices(s, &names); return (size_t)snprintf(out, cap, "%s", v >= 0 && v < k ? names[v] : ""); }
    return (size_t)snprintf(out, cap, "%d", v);
}

/* ---------------------------------------------------------------- night mode (issue #237)
 * From night_from to night_until, by the Echo's local time, some settings have another value, each if its owner wants it;
 * afterwards they are back where they were, but for what somebody changed meanwhile.  The night's values go where the
 * day's do, through the settings' own setters: root (the screen's backlight), the mixer, ledcontroller and Home
 * Assistant each read them there, none of them has to know of a night.  state/night keeps the day's beside them, from
 * before the first of them changes until they are back, so neither a restart nor a crash takes one for the other.
 * Changed by hand is what no longer has the value the night gave it, however it was changed: a volume that Music
 * Assistant raises for an announcement and puts back is the night's again.
 * While the clock is not set (after a power cut, until Home Assistant or NTP says) everything stays as it is. */
static struct { enum id id, on, with; int held, day, night, lifted; } nights[] = {   /* with: changed by hand as one */
    { .id = DND, .on = NIGHT_DND, .with = DND }, { .id = WAKE_SOUND, .on = NIGHT_WAKE, .with = WAKE_SOUND },
    { .id = VOLUME, .on = NIGHT_VOL, .with = VOLUME },
    /* replies and sounds with a volume of their own: no louder than the night's.  Not timers' and calls' */
    { .id = ASSIST_LEVEL, .on = NIGHT_VOL, .with = ASSIST_LEVEL }, { .id = SOUNDS_LEVEL, .on = NIGHT_VOL, .with = SOUNDS_LEVEL },
    /* the level before the switch, since setting it switches auto off */
    { .id = LED_LEVEL, .on = NIGHT_RING, .with = LED_LEVEL }, { .id = LED_AUTO, .on = NIGHT_RING, .with = LED_LEVEL },
    { .id = SCR_LEVEL, .on = NIGHT_SCREEN, .with = SCR_LEVEL }, { .id = SCR_AUTO, .on = NIGHT_SCREEN, .with = SCR_LEVEL },
};
#define NIGHTS ((int)(sizeof nights / sizeof *nights))
static int loaded, night_active, importing;

static int night_get(int k) { return nights[k].id == VOLUME ? core_own_volume(-1) : settings_get(&table[nights[k].id]); }
static void night_put(int k, int v)                     /* without the ring's volume steps or its pulse: people sleep */
{
    if (nights[k].id == VOLUME) core_own_volume(v);
    else if (nights[k].id == DND) core_dnd_quiet(v);
    else put(nights[k].id, v);
}
static int night_wants(int k)
{
    enum id i = nights[k].id;
    return night_set[nights[k].on - NIGHT_MODE] && present(i) &&
           ((i != ASSIST_LEVEL && i != SOUNDS_LEVEL) || (core_separate_volumes(-1) && !core_kind_linked((i - ASSIST_LINK) / 3, -1)));
}
static int night_value(int k)
{
    int v = night_set[NIGHT_VOL_AT - NIGHT_MODE];
    switch (nights[k].id) {
    case DND: return 1;
    case VOLUME: return v;
    case ASSIST_LEVEL: case SOUNDS_LEVEL: return nights[k].day < v ? nights[k].day : v;
    case LED_LEVEL: return night_set[NIGHT_RING_AT - NIGHT_MODE];
    case SCR_LEVEL: return night_set[NIGHT_SCREEN_AT - NIGHT_MODE];
    default: return 0;                                  /* the wake sound and the automatic brightnesses: off */
    }
}
static int by_hand(int k)
{
    for (int j = 0; j < NIGHTS; j++)
        if (nights[j].with == nights[k].with && nights[j].held && !nights[j].lifted && night_get(j) != nights[j].night) return 1;
    return 0;
}
/* what a setting is by day: what an export and a copy to another Echo say */
static int by_day(enum id i)
{
    for (int k = 0; k < NIGHTS; k++) if (nights[k].id == i && nights[k].held && !by_hand(k)) return nights[k].day;
    return settings_get(&table[i]);
}

/* state/night, there while it is night: "<setting> <by day> <at night>" lines */
static void night_write(void)
{
    char p[300], t[512]; size_t n = (size_t)snprintf(t, sizeof t, "# night mode: <setting> <by day> <now>\n");
    path(p, sizeof p, "night");
    for (int k = 0; k < NIGHTS; k++) if (nights[k].held)
        n += (size_t)snprintf(t + n, sizeof t - n, "%s %d %d\n", table[nights[k].id].name, nights[k].day, nights[k].night);
    if (statefile_write(p, 0666, t, n)) fprintf(stderr, "night mode: cannot write %s\n", p);
}
static int night_read(enum id only, int *night, int *day)       /* NSET: all of them, into nights */
{
    char p[300], line[120], name[64]; int d, v, r = -1; path(p, sizeof p, "night");
    FILE *f = fopen(p, "r"); if (!f) return -1;
    if (only == NSET) r = 0;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "%63s %d %d", name, &d, &v) == 3)
        for (int k = 0; k < NIGHTS; k++) if (!strcmp(table[nights[k].id].name, name)) {
            if (only == NSET) { nights[k].held = 1; nights[k].day = d; nights[k].night = v; }
            else if (nights[k].id == only) { *day = d; *night = v; r = 0; }
        }
    fclose(f);
    return r;
}
int settings_night_volume(int *night, int *day) { return night_read(VOLUME, night, day); }

int settings_night_active(void) { return night_active; }
int settings_night_minute(void)
{
    const char *e = getenv("HASSMIC_NIGHT_CLOCK"); time_t t = time(NULL); struct tm tm; long long at;       /* tests: a file with the time in it */
    if (!clock_synced()) return -1;
    if (e) { FILE *f = fopen(e, "r"); if (!f) return -1; if (fscanf(f, "%lld", &at) == 1) t = (time_t)at; fclose(f); }
    tzset();                                            /* the zone as root has it now: bionic reads it here only */
    return localtime_r(&t, &tm) ? tm.tm_hour * 60 + tm.tm_min : -1;
}
/* From after until: over midnight.  The same: never */
static int night_now(void)
{
    int m = settings_night_minute(), from = night_set[NIGHT_FROM - NIGHT_MODE], until = night_set[NIGHT_UNTIL - NIGHT_MODE];
    if (!night_set[0]) return 0;
    if (m < 0) return night_active;
    return from <= until ? m >= from && m < until : m >= from || m < until;
}

/* The day's values in place again for a moment, for what is worked out from them (switching which volumes follow the
 * music, an import); the next tick lays the night's over what they are then.  Not Do not disturb and the volume: neither
 * depends on that, and Home Assistant would see them come and go */
static void night_lift(void)
{
    int up[NIGHTS];
    for (int k = 0; k < NIGHTS; k++) up[k] = nights[k].held && nights[k].id != DND && nights[k].id != VOLUME && !by_hand(k);
    for (int k = 0; k < NIGHTS; k++) if (up[k]) { nights[k].lifted = 1; night_put(k, nights[k].day); }
}

void settings_night_tick(void)
{
    if (!loaded || importing) return;
    int now = night_now(), want[NIGHTS], back[NIGHTS], change = now != night_active;
    for (int k = 0; k < NIGHTS; k++) {
        want[k] = now && night_wants(k);
        back[k] = nights[k].held && !want[k] && !nights[k].lifted && !by_hand(k);
        if (want[k] && (!nights[k].held || nights[k].lifted)) nights[k].day = night_get(k);
        /* new, lifted, or its value for the night changed: that goes for this night too */
        want[k] = want[k] && (!nights[k].held || nights[k].lifted || night_value(k) != nights[k].night);
        change |= want[k] || (nights[k].held && !(now && night_wants(k)));
    }
    if (!change) return;
    if (now != night_active) fprintf(stderr, "night mode: %s\n", now ? "on" : "over");
    for (int k = 0; k < NIGHTS; k++) if (want[k]) { nights[k].held = 1; nights[k].lifted = 0; nights[k].night = night_value(k); }
    if (now) night_write();                             /* first: from here on the day's values are only there */
    for (int k = 0; k < NIGHTS; k++) {
        if (want[k]) night_put(k, nights[k].night);
        else if (back[k]) night_put(k, nights[k].day);
        if (!(now && night_wants(k))) nights[k].held = nights[k].lifted = 0;
        if (nights[k].id == VOLUME) core_night_volume(nights[k].held ? nights[k].night : -1, nights[k].held ? nights[k].day : -1);
    }
    night_active = now;
    int bad = settings_write();
    if (now) night_write();
    else if (!bad) { char p[300]; path(p, sizeof p, "night"); unlink(p); }
    core_settings_changed();
}

void settings_night_day_volume(int v)
{
    for (int k = 0; k < NIGHTS; k++) if (nights[k].id == VOLUME && nights[k].held) { nights[k].day = v; core_night_volume(nights[k].night, v); }
    night_write();
}

/* ---------------------------------------------------------------- file */

/* Applied before the rest, whatever order a file has them in (state/config by hand, an import): switching seeds what
 * comes after it (separate volumes the levels, following the music the offset), and the saved values must then win.
 * Community plugins too: the wake word engine is judged by that switch (plugin_store.c ps_engine_refused), and the
 * table lists the engine first, so an import, "make like this Echo" or a preset that switches them on and chooses a
 * community plugin as the engine had the engine refused (a review of 00d492a, 1); first, one request ends the same
 * whatever order its lines come in.  And plugins themselves before all of them (rank 0): the community switch and the
 * engine are about plugins, and an Echo with plugins off that takes plugins=on, plugins_community=on and
 * wake_engine=plugin:<id> in one request ends as one that took them one by one in that order.  An export lists the two
 * plugin switches first as well (settings_text), so the file reads in the order it is applied */
static int switches(int i) { return i == VOL_SPLIT || i == ASSIST_LINK || i == SOUNDS_LINK || i == TIMER_LINK || i == CALL_LINK || i == COMMUNITY; }
#define RANKS 3
static int rank(int i) { return i == PLUGINS ? 0 : switches(i) ? 1 : 2; }

/* What state/config holds: the settings no other module keeps */
static int ours(enum id i) { return i != ARB && i != SS_UNPAIRED && i != EQ_BASS && i != EQ_MID && i != EQ_TREBLE && i != BT_OUT_DELAY && i != VOLUME; }

static int peek_in(const char *rel, const char *name, const struct setting *s, char *out, size_t cap);
void settings_save(void) { settings_write(); }
/* 0 written, -1 not (said) */
static int settings_write(void)
{
    char p[300], v[48]; struct statefile s;
    path(p, sizeof p, "config");
    if (statefile_open(&s, p, 0666)) { fprintf(stderr, "settings: cannot write %s.tmp\n", p); return -1; }
    fprintf(s.f, "# hassmic settings: name=value; the web page and Home Assistant write it\n");
    for (int i = 0; i < NSET; i++) if (ours(i)) {
        /* Keep the requested colour even while the service is down, and never save a video's temporary override. */
        if (i == SCR_COLOUR) {
            if (!colour_supported()) continue;
            snprintf(v, sizeof v, "%s", adaptive_colour ? "on" : "off");
        } else if (i == WAKE_ENGINE && core_wake_engine_forced()) {
            /* -w remote in hassmic.conf's ARGS: the engine reads "homeassistant" while it is there, and written so, the
             * owner's own choice was gone once ARGS lost it (any setting saved meanwhile wrote it: the mute switch,
             * the volume).  What the file says stays, or nothing (found by a review of b294fa0's tests) */
            char own[64];
            if (!peek_in("config", table[i].name, NULL, own, sizeof own)) fprintf(s.f, "%s=%s\n", table[i].name, own);
            continue;
        } else { if (!present(i)) continue; format(&table[i], settings_get(&table[i]), v, sizeof v); }
        fprintf(s.f, "%s=%s\n", table[i].name, v);
    }
    if (statefile_commit(&s)) { fprintf(stderr, "settings: cannot write %s\n", p); return -1; }
    return 0;
}

/* The file before names (one line of numbers): 5 fields (before Bluetooth announcements), 6 (before do not disturb), 7
 * (before their language), 8 (before the mic level: the first three fields held noise suppression, auto gain and volume
 * multiplier for Home Assistant, which ignored them; unused since), 9 (before LED brightness: auto, as stock), 11 (before
 * sound detection: off), 12 (before Wi-Fi motion: off, default sensitivity), 14 (before online updates: off). */
static int load_old(void)
{
    int n, g, m, w, a = 1, d = 0, fmt = 0, la = 1, lb = -1, sd = 0, wm = 0, ws = WIFIMOTION_SENS_DEFAULT, uc = UPDATE_OFF; float v; char l[8] = "", p[300];
    FILE *f; path(p, sizeof p, "settings");
    if (getenv("HASSMIC_SETTINGS")) snprintf(p, sizeof p, "%s", getenv("HASSMIC_SETTINGS"));      /* tests */
    if (!(f = fopen(p, "r"))) return 0;
    if (fscanf(f, "%d %d %f %d %d %d %d %7s %d %d %d %d %d %d %d", &n, &g, &v, &m, &w, &a, &d, l, &fmt, &la, &lb, &sd, &wm, &ws, &uc) >= 5) {
        if (fmt == 2) { mic_level = g < MICGAIN_LEVEL_MIN ? MICGAIN_LEVEL_MIN : g > MICGAIN_LEVEL_MAX ? MICGAIN_LEVEL_MAX : g; core_mic_denoise(n < 0 ? 0 : n > 3 ? 3 : n); }
        core_soft_mute(m != 0); core_wake_sound(w != 0); core_bt_announce(a != 0); core_dnd(d != 0);
        for (int i = 0; i < bt_lang_count; i++) if (!strcmp(l, bt_langs[i].code)) bt_lang = i;     /* the code, not the index: the list may grow */
        if (!la) { if (lb >= 0) core_led_brightness(lb); else core_led_auto(0); }  /* ledcontroller started its auto at boot */
        core_sound(sd != 0);
        wifimotion_enable(wm != 0); wifimotion_sensitivity(ws);
        update_channel(uc);
    }
    fclose(f);
    return 1;
}

/* "Wake sound" off used to silence the button, microphone and volume sounds too (never Bluetooth's).  An Echo that had
 * it off stays as quiet: called while its config has none of the sounds' own switches yet, and for an export of then
 * (settings_apply_text).  How many it turned off (those still on) */
static const enum id wake_sound_covered[] = { SOUND_TOUCH, SOUND_MICS_OFF, SOUND_MICS_ON, SOUND_VOLUME };
static int wake_sound_was_all(void)
{
    if (core_wake_sound(-1)) return 0;
    int n = 0;
    for (size_t i = 0; i < sizeof wake_sound_covered / sizeof *wake_sound_covered; i++) {
        const int snd = switched_sound(wake_sound_covered[i]);
        if (core_sound_on(snd, -1)) { core_sound_on(snd, 0); n++; }     /* one already off is no change to count */
    }
    if (n) fprintf(stderr, "settings: \"Wake sound\" was off: the button, microphone and volume sounds now off on their own switches\n");
    return n;
}

/* the next line of f into buf, as fgets; one longer than buf is skipped whole (its tail, read as a line of its own,
 * could look like a setting).  NULL at the end */
static char *line_of(char *buf, int n, FILE *f)
{
    while (fgets(buf, n, f)) {
        size_t l = strlen(buf);
        if (l && buf[l - 1] != '\n' && !feof(f)) { int c; while ((c = fgetc(f)) != EOF && c != '\n') {} continue; }
        return buf;
    }
    return NULL;
}

static int peek_in(const char *rel, const char *name, const struct setting *s, char *out, size_t cap);

void settings_load(void)
{
    char p[300], line[160]; FILE *f; int led_auto = 1, led_level = -1;
    if (loaded) return;
    loaded = 1;
    night_active = !night_read(NSET, NULL, NULL);       /* went away in the night: settings_night_tick goes on from there */
    path(p, sizeof p, "config");
    if (!(f = fopen(p, "r"))) {
        /* an Echo from before features: what it showed in Home Assistant stays (the speaker if one played) */
        bt_speaker = ble_present() && a2dp_out_enabled();
        loading = 1;
        if (load_old()) { wake_sound_was_all(); settings_save(); fprintf(stderr, "settings: moved to %s\n", p); }
        loading = 0;
        core_mic_level(mic_level);
        return;
    }
    loading = 1;
    for (int pass = 0; pass < RANKS; pass++, rewind(f)) while (line_of(line, sizeof line, f)) {
        char *eq = strchr(line, '='), *v; int x;
        if (line[0] == '#' || !eq) continue;
        *eq = 0; v = eq + 1; v[strcspn(v, "\r\n")] = 0;
        for (int i = 0; i < NSET; i++) {
            if (strcmp(table[i].name, line) || !ours(i) || rank(i) != pass || parse(&table[i], v, &x)) continue;
            /* the ring's level only counts with auto off: ledcontroller started its own auto at boot.  The band's
             * height main.c set before the band started (settings_peek: a preset not applied yet included); the
             * config's here would flip it to that and back to the preset's */
            if (i == LED_AUTO) led_auto = x; else if (i == LED_LEVEL) led_level = x; else if (i != BAND) put(i, x);
        }
    }
    fclose(f);
    loading = 0;
    if (!led_auto) { if (led_level >= 0) core_led_brightness(led_level); else core_led_auto(0); }
    core_mic_level(mic_level);
    char own[8];
    if (peek_in("config", table[SOUND_TOUCH].name, NULL, own, sizeof own) && !core_wake_sound(-1)) { wake_sound_was_all(); settings_save(); }
}

/* A preset (an export from another Echo's settings page) that scripts/setup.sh left in state/preset: applied once, at
 * start, as an import would be, then kept as state/preset.applied */
static void preset_apply(void);
void settings_preset(void)
{
    preset_apply();
    /* plugins and community plugins as this start ends up with them, told once: settings_load only noted state/config's
     * (put), and the preset's went through settings_set to plugin.c and the store, which had it already from main.c
     * (settings_peek: config, then the preset).  Nothing changes here then, but where the preset could not be applied
     * after all (unreadable), state/config's value is the one that stands, and they follow it now, once.  The store's
     * community switch before plugin.c's own: plugin_feature starts what may run (start_all), and the store has the
     * switch it judges that by.  The order an import applies them in (rank: plugins, then community) is the engine's
     * concern (settings_set's wake_engine, judged by the switch as it is then), and the engine is chosen by now */
    plugin_community(community);
    plugin_feature(plugins);
}
static void preset_apply(void)
{
    char p[300], done[310], err[2048]; FILE *f; long n; char *t;
    path(p, sizeof p, "preset"); snprintf(done, sizeof done, "%s.applied", p);
    if (!(f = fopen(p, "r"))) return;
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    if (n < 0 || n > 65536 || !(t = calloc(1, (size_t)n + 1))) { fclose(f); fprintf(stderr, "settings: preset %s unreadable, ignored\n", p); return; }
    if (fread(t, 1, (size_t)n, f) != (size_t)n) n = 0;
    fclose(f);
    /* Root starts beside us and may still be waiting for Android. A supported preference must survive that gap,
     * while the page continues to hide the switch until root has a confirmed readback. */
    loading_preset = 1;
    int k = settings_apply_text(t, err, sizeof err);
    loading_preset = 0;
    fprintf(stderr, "settings: preset applied, %d setting%s%s%s", k, k == 1 ? "" : "s", err[0] ? "; not taken:\n" : "\n", err);
    free(t);
    if (rename(p, done)) remove(p);                     /* once only, whatever happened */
}

/* name's value in a "name=value" file of state/ into out: the last one it takes, as applying the file ends up with (a
 * line added by hand; one it refuses changes nothing).  0, -1: none (out as it was) */
static int peek_in(const char *rel, const char *name, const struct setting *s, char *out, size_t cap)
{
    char p[300], line[200]; FILE *f; size_t k = strlen(name); int r = -1, x;
    path(p, sizeof p, rel);
    if (!(f = fopen(p, "r"))) return -1;
    while (line_of(line, sizeof line, f)) {
        char *l = line; while (isspace((unsigned char)*l)) l++;     /* an export may indent (settings_apply_text) */
        if (!strncmp(l, name, k) && l[k] == '=') {
            l[strcspn(l, "\r\n")] = 0;
            if (!s || !parse(s, l + k + 1, &x)) { snprintf(out, cap, "%s", l + k + 1); r = 0; }
        }
    }
    fclose(f);
    return r;
}

int settings_peek(const char *name, char *out, size_t cap)
{
    const struct setting *s = NULL;
    for (int i = 0; i < NSET; i++) if (!strcmp(table[i].name, name)) s = &table[i];
    /* state/config, then a preset not applied yet over it: settings_preset applies it after the config, so what it says
     * is what this start ends up with */
    int r = peek_in("config", name, s, out, cap);
    return !peek_in("preset", name, s, out, cap) ? 0 : r;
}

/* The same without asking whether the value is one the setting takes now.  The wake word engine's "plugin:<id>" is
 * one only while that plugin is installed or already known as the chosen one (main.c wake_engines_scan): at start
 * neither holds for a plugin whose package is gone or is for a newer hassmic (a fall back), and the owner's choice
 * read as no value */
int settings_peek_raw(const char *name, char *out, size_t cap)
{
    int r = peek_in("config", name, NULL, out, cap);
    return !peek_in("preset", name, NULL, out, cap) ? 0 : r;
}

int settings_mic_level(void) { return mic_level; }
const char *settings_speech_language(void) { int l = speech_lang; return l > 0 && l < SPEECH_LANGS ? speech_langs[l] : ""; }
int settings_bt_proxy(void) { return bt_proxy; }
int settings_on(const char *name) { const struct setting *s = settings_find(name); return s && s->type == S_BOOL && settings_get(s); }
const struct bt_lang *settings_bt_lang(void) { return &bt_langs[bt_lang]; }
int settings_bt_lang_index(int set) { if (set >= 0 && set < bt_lang_count) bt_lang = set; return bt_lang; }

/* ---------------------------------------------------------------- by name */

int settings_set(const char *name, const char *value, char *err, size_t errsz)
{
    const struct setting *s = settings_find(name); int v;
    if (!s && loading_preset && colour_supported() && !strcmp(name, table[SCR_COLOUR].name)) s = &table[SCR_COLOUR];
    if (!s) { snprintf(err, errsz, "%s: no such setting on this Echo", name); return -1; }
    /* (a wake word engine not among the choices may be a plugin installed a moment ago: the list read anew, the store's
     * folder first, before it is refused; P4 of a review of 7be9343) */
    if (parse(s, value, &v) && (s - table != WAKE_ENGINE || (core_wake_engines_fresh(), parse(s, value, &v)))) { snprintf(err, errsz, "%s: \"%s\" is not a value it takes", name, value); return -1; }
    int was = settings_get(s);
    if (switches((int)(s - table)) && !importing) night_lift();
    put((enum id)(s - table), v);
    if (importing) for (int k = 0; k < NIGHTS; k++) if (nights[k].id == s - table) nights[k].day = v;
    if (s - table == WAKE_ENGINE && settings_get(s) != v) { snprintf(err, errsz, "%s: %s", name, core_wake_refused()); return -1; }
    if (s - table == TIMER_SOUND && settings_get(s) != v) {
        snprintf(err, errsz, "%s: %s", name, v == TIMER_SOUND_CUSTOM ? "no sound of its own on this Echo: upload one on its page first"
                                                                    : "this Echo's firmware has no such sound");
        return -1;
    }
    if (ours((enum id)(s - table))) settings_save();
    if (s - table == SCR_COLOUR) {
        char p[300]; path(p, sizeof p, "adaptive-colour-request");
        if (statefile_write(p, 0666, "", 0)) { snprintf(err, errsz, "%s: could not ask root to apply the setting", name); return -1; }
    }
    settings_night_tick();                              /* its own settings at once; the night's over what was lifted */
    if (!importing) core_settings_changed();
    if (s->feature && was != v) core_entities_changed();          /* Home Assistant reads the list again */
    return 0;
}

size_t settings_text(char *out, size_t cap, int export_only)
{
    size_t n = 0; char v[48];
    index_table();
    /* an export: the two plugin switches first, in the order settings_apply_text applies them (rank), then the table's
     * (the wake word engine its first row) */
    for (int pass = 0; pass < (export_only ? 2 : 1); pass++) for (int i = 0; i < nids && n < cap; i++) {
        const struct setting *s = &table[ids[i]];
        if (export_only && (ids[i] == PLUGINS || ids[i] == COMMUNITY) != !pass) continue;
        if (export_only && !s->export_) continue;
        /* a level fixes it (auto off): with auto on, the level is only what the room made it */
        if (export_only && ids[i] == LED_LEVEL && present(LED_AUTO) && by_day(LED_AUTO)) continue;
        if (export_only && ids[i] == SCR_COLOUR) snprintf(v, sizeof v, "%s", adaptive_colour ? "on" : "off");
        else format(s, export_only ? by_day(ids[i]) : settings_get(s), v, sizeof v);
        n += (size_t)snprintf(out + n, cap - n, "%s=%s\n", s->name, v);
        /* the switch's server right after it: not a row of the table (a name, not a value of a kind), exported with it
         * (sntp.c; empty: the default) */
        if (ids[i] == NTP_ON && n < cap) { char sv[260]; sntp_server_get(sv, sizeof sv); n += (size_t)snprintf(out + n, cap - n, SNTP_SERVER_KEY "=%s\n", sv); }
    }
    return n < cap ? n : cap;
}

/* past key on the last of text's lines that starts with it (indented or not, as settings_apply_text reads them): what
 * applying text ends up with.  NULL: none */
static const char *text_line(const char *text, const char *key)
{
    const char *hit = NULL; size_t k = strlen(key);
    for (const char *p = text; *p; ) {
        while (isspace((unsigned char)*p)) p++;
        if (!strncmp(p, key, k)) hit = p + k;
        p += strcspn(p, "\n"); p += *p == '\n';
    }
    return hit;
}

/* An export from before the sounds had switches of their own (f95d9f9, #87, 2026-11-02): its "Wake sound" off also
 * stood for the button, microphone and volume sounds, which it has no lines for (exports came with adaa7d8, after
 * 29c86e0 put those sounds under that switch, so every such export meant all four) */
static int export_from_before_switches(const char *text)
{
    char v[8], key[40]; const char *w; int x;
    snprintf(key, sizeof key, "%s=", table[WAKE_SOUND].name);
    if (!text_line(text, SETTINGS_EXPORT_HEAD) || !(w = text_line(text, key))) return 0;
    snprintf(v, sizeof v, "%.*s", (int)strcspn(w, "\r\n"), w);
    if (parse(&table[WAKE_SOUND], v, &x) || x) return 0;
    for (size_t i = 0; i < sizeof wake_sound_covered / sizeof *wake_sound_covered; i++) {
        snprintf(key, sizeof key, "%s=", table[wake_sound_covered[i]].name);
        if (text_line(text, key)) return 0;
    }
    return 1;
}

/* Settings that are gone: an export or a config of an older build may still have them.  Passed over without a word
 * (a model that lacks a setting says "no such setting on this Echo"; these no Echo has) */
static const char *const retired[] = {
    "call_mic",                 /* 2026-11-26: Amazon's call processing wherever a model has it, no choice (issue #233) */
};
static int retired_name(const char *k)
{
    for (size_t i = 0; i < sizeof retired / sizeof *retired; i++) if (!strcmp(k, retired[i])) return 1;
    return 0;
}

int settings_apply_text(const char *text, char *err, size_t errsz)
{
    int applied = 0; size_t en = 0;
    if (errsz) err[0] = 0;
    importing = text_line(text, SETTINGS_EXPORT_HEAD) || text_line(text, SETTINGS_COPY_HEAD);
    if (importing) night_lift();
    for (int pass = 0; pass < RANKS; pass++) for (const char *p = text; *p; ) {
        char line[SETTINGS_LINE_MAX], *eq, *v; size_t l = strcspn(p, "\n");
        snprintf(line, sizeof line, "%.*s", (int)(l < sizeof line - 1 ? l : sizeof line - 1), p);
        p += l + (p[l] == '\n');
        line[strcspn(line, "\r")] = 0;
        char *k = line; while (isspace((unsigned char)*k)) k++;
        if (!*k || *k == '#' || !(eq = strchr(k, '='))) continue;
        *eq = 0; v = eq + 1;
        const struct setting *s = settings_find(k);
        if (!s && retired_name(k)) continue;
        if (!s && !strcmp(k, SNTP_SERVER_KEY)) {        /* the switch's server (settings_text): with the rest, last pass */
            char e[160], ee[200];
            if (pass != RANKS - 1) continue;
            if (!sntp_server_set(v, e, sizeof e)) applied++;
            else if (en < errsz) { snprintf(ee, sizeof ee, "%s: %s", SNTP_SERVER_KEY, e); en += (size_t)snprintf(err + en, errsz - en, "%s\n", ee); }
            continue;
        }
        if ((s ? rank((int)(s - table)) : RANKS - 1) != pass) continue;   /* plugins, the switches, then the rest */
        char e[160];
        if (!settings_set(k, v, e, sizeof e)) applied++;
        else if (en < errsz) en += (size_t)snprintf(err + en, errsz - en, "%s\n", e);
    }
    /* imported (the page's Import, setup.sh --preset), such an export leaves this Echo as quiet as the one it came from,
     * as settings_load does for a config of then.  A wake_sound line sent alone (the page's switch, Compare & copy's
     * changed rows) has no export's first line, and a newer export lists the four */
    if (export_from_before_switches(text)) { int n = wake_sound_was_all(); if (n) { applied += n; settings_save(); } }
    if (importing) { importing = 0; settings_night_tick(); core_settings_changed(); }
    return applied;
}

/* before the first lines of a start (main()): the switches as state/config has them, which settings_load sets again
 * later; until then every detail line was dropped and every private line cut, the start's own included */
void settings_log_early(void)
{
    char v[8]; int x;           /* as settings_load reads them: "1" and "true" are on too */
    log_words_set(!settings_peek(table[LOG_WORDS].name, v, sizeof v) && !parse(&table[LOG_WORDS], v, &x) && x);
    for (int i = 0; i < LOG_TOPICS; i++)
        log_topic_set((enum log_topic)i, !settings_peek(table[LOG_REQ + i].name, v, sizeof v) && !parse(&table[LOG_REQ + i], v, &x) && x);
}
