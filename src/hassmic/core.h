/* What a protocol module (Wyoming, ESPHome native API) sees of the satellite core in main.c. */
#ifndef CORE_H
#define CORE_H
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#ifndef VERSION
#define VERSION "0"            /* the Makefile passes the commit's time in UTC, 2026.10.02.091530 */
#endif
#ifndef BUILD
#define BUILD "dev"            /* the Makefile passes git describe */
#endif
/* What this build reports and what its bundle is called (`make version`, scripts/bundle.sh, the bundle's VERSION):
 * the bare version for a build CI published (Makefile RELEASE), else VERSION+BUILD.  Online updates compare it with
 * the releases (update.c), and the self test names it to root (ota.c ota_healthy), which promotes only the build
 * installed now (main.sh healthy) */
#ifdef RELEASE
#define VERSION_NAME VERSION
#else
#define VERSION_NAME VERSION "+" BUILD
#endif
#ifndef BUILD_TIME
#define BUILD_TIME __DATE__ " " __TIME__   /* the Makefile passes the commit's time: builds repeat byte for byte */
#endif

enum state { IDLE, LISTENING, THINKING, SPEAKING };

struct proto {
    const char *id;
    int port;                                   /* default; the stock firewall admits inbound TCP 16384-32767 only */
    int threaded;                               /* serve() may run for several clients at once, one thread each */
    void (*serve)(int fd);                      /* one client until it disconnects; no lock held */
    /* all below: core_lock held */
    void (*start)(void);                        /* ask the server to run a pipeline; mic audio follows */
    void (*audio)(const void *pcm, size_t len); /* 16 kHz mono s16le while streaming */
    void (*stop)(void);                         /* may be NULL: pipeline given up while the mic was streaming */
    void (*cancel)(void);                       /* may be NULL: the user cancelled the run (action button); have the server
                                                 * abort it and drop what it still sends for it.  The mic is already off */
    void (*played)(void);                       /* may be NULL: queued playback finished (not called after a flush-less error) */
    void (*volume_changed)(int percent);        /* may be NULL */
    void (*mute_changed)(int muted);            /* may be NULL: effective mute (hardware latch or soft mute) changed */
    void (*print_mdns)(void);                   /* avahi service file on stdout */
    void (*bt_device)(const char *name, int on); /* may be NULL: announce a Bluetooth speaker connection (name may be "") */
    /* may be NULL (then no wake word arbitration): have Home Assistant run "esphome.<node>_arbitration_key" (arb.h).
     * -1: no client runs actions for us */
    int  (*arb_send)(const char *node, const char *network, const char *key);
    void (*arb_changed)(void);                  /* may be NULL: arbitration membership or peers changed */
    void (*sound)(const char *event);           /* may be NULL: sound detection heard one of core_sound_events */
    void (*whispered)(int on);                  /* may be NULL: the request just ended was whispered or not (core_whispered) */
    int  (*arb_request)(const char *entity);    /* may be NULL: ask Home Assistant once for an entity's state (arb.h) */
    void (*settings_changed)(void);             /* may be NULL: a setting changed elsewhere (web page): show them all again */
    void (*entities_changed)(void);             /* may be NULL: a feature went on or off: have the client list entities again */
    int  (*arb_scan)(const char *tag_id);       /* may be NULL: report a tag as scanned to Home Assistant (arb.h) */
    void (*timers_changed)(void);               /* may be NULL: a timer started or stopped ringing (core_timers_ringing),
                                                   or the next one to end changed (core_timer_next) */
    void (*dropin_changed)(int state, const char *peer);   /* may be NULL: a Drop In's state (DROPIN_*), each in turn */
    void (*dropin_result)(const char *result);  /* may be NULL: what came of a call this Echo made (dropin_results) */
    void (*button)(const char *event);          /* may be NULL: a button was pressed or held (core_button_events) */
    void (*wake)(const char *event);            /* may be NULL: the wake word heard (core_wake_events) */
    void (*end)(void);                          /* may be NULL: the Echo heard the request end (micend.h): end of audio,
                                                 * the server goes on with what it has (stop() aborts the run) */
    void (*reply_cut)(void);                    /* may be NULL: the reply playing is cut (flush) while the run goes on: stop
                                                 * fetching it now, not at the server's next chunk */
    int (*plugin)(const char *event);           /* may be NULL: a plugin came or went on this Echo (core_plugin_events).
                                                 * How many of Home Assistant's own links it went out on: subscribed,
                                                 * and holding the device key where one is set (core_plugin_event) */
    void (*plugin_entity)(unsigned key, const char *type);  /* may be NULL: a plugin's entity's state (TYPE NULL), or its
                                                 * event (core_plugin_entity) */
    void (*music_changed)(void);                /* may be NULL: a plugin's music plays, pauses or ends: the media player */
    void (*phone_changed)(void);                /* may be NULL: a phone's call over Bluetooth changed (hfp_status), lock held */
    int (*keyed)(void);                         /* may be NULL (no such thing: Wyoming): 1 once Home Assistant set the
                                                 * device key (only its keyed link sets a plugin's entities), else 0 */
    /* may be NULL: the IPv4 addresses (network order) of Home Assistant's links, at most max: the keyed ones where a
     * device key is set, else every subscribed one (radio.c lets these in) */
    int (*peers)(uint32_t *addr, int max);
    void (*alarms_changed)(void);               /* may be NULL: the Echo's alarms (alarms.h) or the next one changed */
    void (*alarm)(const char *event);           /* may be NULL: an alarm rang, was snoozed, stopped, set... (core_alarm_events) */
    void (*say)(const char *text);              /* may be NULL: have the server speak this on the Echo (an alarm request's answer) */
};
extern const struct proto proto_wyoming, proto_esphome;

extern pthread_mutex_t core_lock;               /* guards state, the client socket (writes) and everything marked "lock held" */
extern const char *core_name;                   /* "Echo Dot 2 5695c4": the model and the MAC's end (main.c name_make) */
const char *core_node_name(void);               /* "echo-dot-2-5695c4": the ESPHome device (host) name */
void core_node_of(const char *name, char node[64]);  /* any Echo's node from its name ("Echo Dot 2 5695c4"); a node stays */
void core_identify(void);                       /* rainbow ring for 10 s and a sound: which Echo is this */
int  core_ha_peers(uint32_t *addr, int max);    /* proto->peers under the lock (radio.c); no lock held */
void core_mdns_refresh(void);                   /* the avahi service file written anew (ESPHome: radio.c's coordinator) */
void core_sound_preview(int s);                 /* sounds.h's sound once (the page's Sounds card), lock or not */
/* Setup (OOBE): 1 from an install or a reset until Home Assistant took the Echo on (its voice assistant subscribed:
 * state/adopted); the ring shows stock's setup spinner meanwhile.  Any thread */
int  core_oobe(void);
/* Forget everything: root wipes state/ and the saved Wi-Fi networks and restarts the satellite, which then starts
 * the setup again (state/reset, main.sh).  why: for the log.  Any thread */
void core_reset(const char *why);
/* Restart the whole Echo, as a power cycle does: root reboots on state/reboot (main.sh).  why: for the log.  Any thread */
void core_reboot(const char *why);
extern int core_local_wake, core_port, core_sendspin_port, core_web_port;
/* -D: the microphone keeps streaming while a reply plays, for a client with its own barge-in (a realtime agent);
 * the echo canceller keeps the reply out of it */
extern int core_duplex;

/* lock held */
enum state core_state(void);
void core_set_state(enum state s);
void core_link(int connected, int ready);       /* client connection / server wants pipelines.  (0,0) ends a running pipeline */
void core_link_pause(void);                     /* the server asked to pause (Wyoming, HA's mute switch): core_link(1, 0), no error */
void core_mic_off(void);                        /* server has heard enough */
int  core_ha_linked(void);                     /* lock held: a client (Home Assistant) is connected */
void core_settings_changed(void);
void core_entities_changed(void);             /* lock held: a feature went on or off: the protocol lists its entities anew */
int  core_whisper_model(void);                 /* a whisper model is loaded */
int  core_sound_failed(void);                  /* sound detection's last start failed (its model did not load); any thread */
void core_whisper_enable(int on);             /* whisper detection runs (with a model) */             /* lock held: settings.c changed one; the protocol shows it */
void core_mic_level(int dbfs);                  /* speech level the pipeline gets: micgain.h */
int  core_wake_sound_removal(int set);           /* our sounds taken out of what the pipeline gets (earsup.h), -1 reads */
int  core_mic_denoise(int set);                 /* noise reduction on what the pipeline gets (micdenoise.h): 0 off .. 3 high, -1 reads */
void core_pipeline_finish(void);
int  core_follow_up(void);                       /* the pipeline being started answers a question: no wake word stage, even with -w remote */
void core_restart_after(void);                  /* start another pipeline once the current one has finished */
int  core_wake_run_ended(int failed);            /* lock held: a run ended during a reply; 1: the one that only listened for the wake word */
void core_run_over(void);                        /* lock held: the run has ended while its reply is (about to be) spoken; with -w remote the wake word may cut it */
int core_error(void);                   /* 1: it ended the run (0: a cancelled run's complaint, a reply plays) */
/* Home Assistant heard no request (stt-no-text-recognized): the turn ends quietly, without core_error's ring */
int core_no_speech(void);               /* 1: it ended the run, as core_error */
/* Mute.  The mute button drives a hardware latch that cuts the mics and lights the button red; software can set that latch
 * but never clear it (privacy guarantee of the gpio-privacy driver, verified on device).  So Home Assistant's switch is a
 * soft mute that can be undone remotely, its state shows latch OR soft mute, and unmuting with the button clears both. */
int  core_soft_mute(int set);                    /* set: 0/1, or -1 to only read */
int  core_muted(void);                           /* effective */
int  core_wake_sound(int set);                   /* same convention: the wake sound only, one's own or Alexa's stays chosen */
int  core_sound_on(int s, int set);              /* sounds.h's sound has its switch on: set 0/1, or -1 to only read */
int  core_wake_in_request(int set);              /* the request's audio from the wake word on, not after it; -1 reads */
int  core_end_of_request(int set);               /* the end of a request heard on the Echo (micend.h: MICEND_*), -1 reads */
int  core_own_voice(int set);                    /* own_voice_replies (main.c core_reply_local), -1 reads */
int  core_own_voice_present(void);               /* a voice of the Echo's own is installed (speech.h) */
int  core_reply_local(const char *text);         /* lock held: 1 = the Echo's own voice says this whole reply, end and all */
/* A reply Home Assistant streams (main.c, "Setting own_voice_replies").  Lock held: tts_start_streaming came; 1 = the
 * core says the reply (do not fetch its URL), 0 = fetch and play it as before.  At its TTS start: 1 = said (sentence
 * by sentence, or now whole: its end ends the run), 0 = nothing says it (end the run as without a reply) */
int  core_reply_stream(void);
int  core_reply_streamed(const char *text);
/* The Echo's own Wyoming TTS server (wyoming_tts.c), lock not held.  A synthesis began: 1 = it is this run's streamed
 * reply, hand its sentences to core_reply_part and give Home Assistant silence; 2 = this run's reply, said already:
 * silence only; 0 = someone else's, render it; -1 = may be this run's reply whose event is still on its way: ask again
 * shortly (and take 0 after a while).  core_reply_part: 0 queued, 1 the voice is busy (again shortly), -1 the reply is
 * gone (cut, a new run): say nothing more.  core_reply_final: the synthesis ended (or its link did) */
int  core_reply_claim(void);
int  core_reply_part(const char *text);
void core_reply_final(void);
int  core_error_speech(int set);                 /* error_speech: failures said by the Echo's own voice, -1 reads */
void core_error_say(const char *code, const char *message);   /* the failure in words (errsay.h), where it can speak */
int  core_stop_ends_listening(int set);          /* "<wake word>, stop" also ends listening (main.c stop_word), -1 reads */
int  core_answer_by_voice(int set);              /* "<wake word>, answer" also answers a Drop In or a plugin's call (main.c
                                                    core_transcript; a phone's always), -1 reads */
int  core_bt_announce(int set);                  /* same: "Connected to <name>" spoken (the chime: its own sound) */
int  core_bluetooth(int set);                   /* same; -B on the command line: leave the radio to the stock stack */
int  core_dnd(int set);                          /* same: do not disturb, announcements are dropped (the protocol checks) */
int  core_volume(void);
void core_set_volume(int percent);
/* Separate volumes (main.c says how; -1 reads): on/off, and per kind beside the music's (core_volume): its own volume
 * 0..100, whether it follows the music's instead, and by how many points above or below.  Off, all of it is core_volume */
enum { VOL_ASSISTANT, VOL_SOUNDS, VOL_TIMERS, VOL_CALLS, VOL_KINDS };
#define VOL_OFFSET_MAX 100
int  core_separate_volumes(int set);
int  core_even_volume(int set);           /* setting even_volume: the same dB per point (main.c vol_even) */
int  core_kind_volume(int kind, int set);
int  core_kind_linked(int kind, int set);
int  core_kind_offset(int kind);
void core_set_kind_offset(int kind, int offset);    /* -VOL_OFFSET_MAX..VOL_OFFSET_MAX */
/* Not the lock: a call's volume as a phone sets it (hfp.c, +VGS): the volume, the music's moved so that a linked Call
 * volume lands there, or Call volume itself; -1 only reads.  Returns what a call plays at now */
int  core_call_volume(int set);
enum { SPEAKER_NONE, SPEAKER_MIXER, SPEAKER_ABSOLUTE };
void core_speaker_volume(int pct);              /* lock held: a speaker with absolute volume set by its own buttons */
void core_speaker(int mode, int pct);            /* not the lock: playing on the Echo's speaker, a Bluetooth speaker with a
                                                    volume of its own through the mixer, or one with absolute volume (pct:
                                                    its own; the mixer at full scale).  The Echo's own volume comes back */
/* Wake word models: with Amazon's engine the stock "Alexa" plus model sets in the models directory (README, "Another wake
 * word"), with microWakeWord its models (mww.h).  Listed anew when the engine or the models change; Home Assistant
 * picks the active one, and a second one to listen beside it if it likes (its "Wake word 2").  Lock held. */
#define CORE_WAKE_ACTIVE_MAX 2
struct core_wake_word { char id[64], name[64], lang[16], manifest[256]; };
void core_speech_language(char *out, size_t cap);   /* the language spoken here, "ro": the setting, else the time zone's;
                                                       "".  Not the lock: the setting and state/zone only (screen.c's
                                                       writer calls it with its own lock held) */
int  core_wake_words(const struct core_wake_word **list);  /* count */
int  core_wake_word(int set);                    /* index of the (first) active one; set >= 0 makes it the only one and
                                                    keeps it, -1 reads */
int  core_wake_active(int *list);                /* the active ones' indexes, the first first: count (1 or 2) */
int  core_wake_set(const int *list, int n);      /* these active (duplicates and bad indexes dropped, at most 2): -1 if
                                                    none is left (nothing changes) */
int  core_wake_max(void);                        /* how many may listen at once */
const char *core_wake_phrase(void);              /* the name of the one that started the run (the button: the first) */
/* The engine (lock held): Amazon's (the model's own), microWakeWord (models in state/mww, mww.h), or Home Assistant's
 * (the mic streams, it listens: needs a restart either way, asked for here); the wake word list is the engine's.  -1
 * reads; microWakeWord without a model, or a change while hassmic.conf says -w remote, is refused (the engine stays) */
enum { WAKE_AMAZON, WAKE_MWW, WAKE_HA,         /* WAKE_HA: Home Assistant listens in the stream (-w remote) */
       WAKE_PLUGIN };                           /* and on: the wake plugins installed, in core_wake_engines' order */
int  core_wake_engine(int set);
int  core_wake_engine_forced(void);              /* -w remote on the command line: the setting reads Home Assistant's, not the owner's */
/* lock held: the engine setting's values: "amazon", "microwakeword", "homeassistant", then "plugin:<id>" for every
 * plugin installed that can be one, and for the one chosen whether it is here or not (the setting keeps what the
 * owner chose: docs/plugins.md 4.13).  The count */
int  core_wake_engines(const char *const **names);
/* lock held: the same list read anew, the plugin store's scanned first: a value not in core_wake_engines' list may be a
 * plugin installed a moment ago, whose list the broker has not told the core of yet (settings_set) */
void core_wake_engines_fresh(void);
/* not the lock: the chosen engine is a plugin that does not listen.  0: all is well; 1: the plugin is missing and
 * Amazon's wake word stands in; 2: it is installed and down, and nothing listens for a wake word.  why: for the page */
int  core_wake_problem(char *why, size_t cap);
int  core_ha_keyed(void);                       /* proto->keyed, takes the lock: 1 keyed, 0 not yet, -1 no such thing */
int  core_wake_plugin(char *id, size_t cap);           /* the engine is a plugin: 1 and which; no lock held */
int  core_wake_problem_held(char *why, size_t cap);     /* the same with the lock held */
const char *core_wake_refused(void);             /* lock held: why the last core_wake_engine(set) did not take */
void core_remote_wake(void);                     /* lock held: Home Assistant heard the wake word (WAKE_HA) */
void core_wake_models_changed(void);         /* not the lock: a model was added, changed or deleted (mww_store.c) */
/* lock held: ENGINE (a value of the wake_engine setting with words of its own: "microwakeword", "plugin:<id>") with
 * IDS (1 or 2) as its wake words, in their slots: that engine's pick written first, then the setting (saved, told to
 * Home Assistant).  0, or -1 and why (the engine stays) */
int  core_wake_switch(const char *engine, char (*ids)[64], int n, char *err, size_t cap);
int  core_eq(int band);                          /* speaker equalizer, 0 bass / 1 mid / 2 treble: -6..+6 dB */
void core_set_eq(int band, int db);              /* the mixer keeps it across reboots */
int  core_led_auto(int set);                     /* LED ring follows the light sensor (stock's own engine, the default); -1 reads */
int  core_led_brightness(int set);               /* 0..100; set >= 0 fixes the level (auto off); -1 reads what the ring shows */
float core_lux(void);                            /* light sensor in lux as stock reads it (no lock needed); NAN: none */
int  core_led_has_auto(void);                    /* a light sensor and an engine that follows it: auto brightness offered */
/* Sound detection (sound.h): off by default.  The events Home Assistant may get, one per sound the model tells apart. */
int  core_sound(int set);                        /* set: 0/1, or -1 to only read */
int  core_whispered(void);                       /* the last request: 1 whispered, 0 not, -1 none scored yet, -2 no model
                                                  * (whisper.h; no lock needed) */
extern const char *const core_sound_events[];
extern const int core_sound_nevents;
/* The buttons for Home Assistant: a press and a hold (1 s) of each, in buttons.h's order (BUTTON_* * 2 + hold) */
extern const char *const core_button_events[];
extern const int core_button_nevents;
/* The wake word for Home Assistant's "Wake word" event entity (issue #48): accepted, almost (a near miss), answered by
 * another Echo, nothing said after it */
extern const char *const core_wake_events[];
extern const int core_wake_nevents;
/* Plugins for Home Assistant's "Plugin" event entity (docs/plugins.md 5.4): one came, a newer version of one, one
 * went, one came from another Echo on a voucher, without this Echo's button.  The types are a promise to the
 * automations: these four stay, another kind of thing is another type.
 * core_plugin_event: any thread, no lock held (not the core's, the store's or the broker's); ID for the log, the
 * event carries its type only, as every ESPHome event.
 * `synced` is the announcement that stands in for a press, so it is not left to whether a link happened to be up:
 * one that reached no link of Home Assistant's own (proto->plugin 0: none subscribed, none with the device key, or
 * the "Plugin" entity not listed) is held, PLUGIN_HELD of them (as many as web.c keeps notes, standing and
 * dismissed-but-untold together: every note's event has a place), and sent when such a link subscribes
 * (core_plugin_held_flush, the protocol's, lock held).  Within the run: what is held is in memory.  Over a restart
 * the settings page's note carries it (web.c: a note Home Assistant has not heard of is given to core_plugin_event
 * again at start; core_plugin_told hands web.c the ids that went out, one a call, 0 none; any thread, no lock held) */
enum { PLUGIN_INSTALLED, PLUGIN_UPDATED, PLUGIN_REMOVED, PLUGIN_SYNCED };
#define PLUGIN_HELD 32
extern const char *const core_plugin_events[];
extern const int core_plugin_nevents;
void core_plugin_event(int what, const char *id);
void core_plugin_held_flush(void);
int  core_plugin_told(char *id, size_t cap);

/* no lock needed */
/* lock held for this one: switches to SPEAKING.  media: Home Assistant's media, which plays at the main volume (not a
 * reply or an announcement: the Assistant's, with separate volumes) */
void   core_tts_begin(unsigned rate, unsigned channels, int media);
void   core_tts_data(const void *pcm, size_t len);
void   core_tts_end(void);                                  /* drains, then played() and core_pipeline_finish() */
void   core_tts_abandoned(void);                            /* lock held: a reply that began ends without core_tts_end() */
int    core_tts_flushing(void);                             /* barge-in: drop audio until core_tts_end() */
void   core_tts_flush(void);
size_t core_tts_queued(void);                               /* bytes not yet played: for back pressure */
/* Timers (lock held): Home Assistant's finished and cancelled events, by its timer id; a finished one rings until
 * stopped (button, "<wake word>, stop", media stop, HA's "Stop ringing", any request with core_timer_stop_any; not the
 * wake word alone) or the ring time (core_timer_ring) is up */
void   core_timer_finished(const char *id, const char *name, unsigned total);
void   core_timer_cancelled(const char *id);
/* Running timers (lock held): Home Assistant's started and updated events (a pause, a resume, time added) with the
 * seconds left, so the Echo can say which ends next; finished and cancelled ones go, and so does one Home Assistant
 * never finished (it restarted and forgot it) a while after its end.  core_timer_next: 1 and the one that ends first
 * among those not paused (left_ms: until it ends; total: the length it was set for, without time added; name: "" for
 * "a timer for 5 minutes"); 0 when none runs */
void   core_timer_running(const char *id, const char *name, unsigned total, unsigned left, int active);
int    core_timer_next(char *name, size_t cap, unsigned *total, long long *left_ms);
/* every running timer (lock held), up to max, for the screen (screen.c): its name, or its length where it has none
 * ("5 min", as a ringing one is called), its length, paused or not, and its end on the monotonic clock (ms, active)
 * or what is left (paused).  The count */
struct core_timer { char name[64]; unsigned total; int active; long long end_ms, left_ms; };
int    core_timers_running(struct core_timer *t, int max);
/* Lock held.  A "stop" another Echo heard ends the ring here (ringstop.c): as stop_word would, a run this Echo's own wake
 * word opened over the ring is dropped (listening) or starts none (its round still runs) */
void   core_alarm_stop_elsewhere(const char *why);
void   core_alarm_stop(const char *why);                    /* every ringing timer and alarm; why: for the log */
/* The Echo's own alarms (alarms.h) ring with the timers.  Snooze (lock held): the alarms ringing come back in their
 * snooze time, timers ringing with them ring on; 0 if no alarm rang */
int    core_alarm_snooze(const char *why);
void   core_ring_tap(int stop);                               /* not the lock: the home app's ring tapped (snooze, a timer
                                                                 stopped) or held (stop) */
int    core_alarm_ringing(void);                            /* no lock needed: an alarm (not only timers) rings */
/* their settings (lock held): CORE_ALARM_RING minutes a ring lasts (0 until stopped), _SNOOZE minutes, _RAMP seconds to
 * full volume, _LOUDER points of volume a minute it gets louder after that (0, the default: never), _KEYS 0 the volume keys snooze / 1 they set the volume, _VOICE answer alarm requests here, _SOUND a
 * TIMER_SOUND_* (refused without its file).  set INT_MIN (or < 0 for the sound) reads */
enum { CORE_ALARM_RING, CORE_ALARM_SNOOZE, CORE_ALARM_RAMP, CORE_ALARM_KEYS, CORE_ALARM_VOICE, CORE_ALARM_SOUND, CORE_ALARM_LOUDER };
int    core_alarm_setting(int which, int set);
void   core_alarms_changed(void);                           /* any thread, any lock: the alarms' list or their wording changed */
extern const char *const core_alarm_events[];               /* the "Alarm" event entity's types */
extern const int core_alarm_nevents;
int    core_transcript(const char *text);                   /* speech to text's result: 1 if it stopped a ring ("stop",
                                                               or anything with core_timer_stop_any), a Drop In or music
                                                               ("stop"); run cancelled: drop the rest of it */
int    core_timers_ringing(char *names, size_t cap);        /* count; names: "tea, 5 min", in the order they finished */
int    core_timer_ring(int set);                            /* seconds a ring lasts, 0 until stopped; -1 reads */
int    core_timer_stop_any(int set);                        /* 1: any recognised speech stops a ring; -1 reads */
/* What a ring plays (issue #63): the built-in blip (as loud as stock's timer tone), stock's timer or alarm tone (looped),
 * or the page's upload (sounds.h SND_CUSTOM).  One this Echo has no file for is refused (it stays); -1 reads.  The
 * default: stock's timer tone, the blip where the firmware has none (also after the upload chosen is deleted) */
enum { TIMER_SOUND_TIMER, TIMER_SOUND_ALARM, TIMER_SOUND_BEEP, TIMER_SOUND_CUSTOM };
int    core_timer_sound(int set);
void   core_timer_sound_default(void);
void   core_timer_sound_preview(void);                      /* not the lock: one ring of it, 10 s at most (the page's "Play") */
/* The music sources (docs/plugins.md 4.7): Sendspin, a phone over Bluetooth, and any that comes (a plugin's).  Each says
 * what it does when the core needs it to, and the core keeps "the newest source wins" in one place (main.c) instead
 * of a call to each source at every place that needed one (nine of them, before).  The table's order is the action
 * button's: Bluetooth first (a phone is closest at hand), then Sendspin, then the rest in the order they came.
 * Every function may be NULL; any thread, as the places that call them (core_lock held for stop and volume_changed,
 * as for Sendspin's before: its adm_lock nests inside core_lock; never for the rest).
 *   pause           another source started, or a call: pause what plays (no automatic resume after)
 *   stop            "<wake word>, stop": pause what plays; 1 = something played and is paused (the button resumes it)
 *   button          the action button, in two rounds: RESUME 0 pauses what plays, RESUME 1 resumes what the button or
 *                   a stop paused; 1 = taken (a single press goes to the first source that takes it, in both rounds)
 *   skip            pressed twice (+1: next) or three times (-1: previous): 1 = sent
 *   volume_changed  the Echo's volume moved (from wherever): tell the source's remote
 *   unyield         every other source is off again: a source made silent for another one is heard again */
struct music_source {
    const char *id;
    void (*pause)(void);
    int  (*stop)(void);
    int  (*button)(int resume);
    int  (*skip)(int dir);
    void (*volume_changed)(int percent);
    void (*unyield)(void);
};
#define MUSIC_SOURCES 14              /* Sendspin, Bluetooth, the PC's stand-in (HASSMIC_FAKE_SOURCE), plugin.c's LANES
                                         * (a lane for each plugin that may run and two more), one spare */
/* a source joins the table (before it plays): its number, -1 when the table is full.  Never left: a source that goes
 * away says through its own functions that nothing plays */
int    music_register(const struct music_source *s);
void   core_music(int source, int on);                      /* source N's stream runs: the others pause, the wake word's
                                                               threshold follows */
/* Plugins in Home Assistant (plugin.c, docs/plugins.md 4.10), no lock held: an entity's state changed (TYPE NULL) or an
 * event entity fired TYPE; something listed came or went (the links close, as for a feature); a plugin's music
 * changed (the media player's state) */
void   core_plugin_entity(unsigned key, const char *type);
void   core_plugin_entities_changed(void);
void   core_plugin_music_changed(void);
void   core_bt_device(const char *name, int on);            /* a Bluetooth speaker source connected / went (not the lock) */
void   core_bt_pairing(int on);                             /* the Bluetooth speaker's pairing window opened / closed (not the lock) */
/* Calls (call.h: Drop In's and a plugin's, one at a time by call.c's claim), not the lock.  core_call: the call WHO
 * carries changed state (CALL_*; peer: what the log and the screen name the other side by, a node for Drop In; outgoing:
 * this Echo called): ring, sounds, the LED patterns, the front end's listening mode, the music paused; Home Assistant's
 * "Drop In" sensors for Drop In's alone (a plugin's calls are its own entities', docs/plugins.md 4.8).
 * core_dropin_result: what came of a Drop In call this Echo made (DROPIN_R_*; here: refused before it started, nothing
 * else told).  core_call_refusal: why a call cannot run right now (muted; incoming: do not disturb too), NULL if it can.
 * What a person here does to the call that runs, whoever carries it: core_call_button (the action button: answers a
 * ringing one, ends any other; 1 if there was one), core_call_answer (the screen's Answer: a ringing one only; a
 * spoken "answer" is core_transcript's),
 * core_call_hangup (a "stop", "hang up", the screen; 1 if there was one).  core_call_status: the state shown, PEER */
void   core_call(int who, int state, const char *peer, int outgoing);
void   core_dropin_result(int result, const char *peer, int here);
void   core_call_listen(int on);                            /* the front end's listening mode: this side of a call talks */
int    core_own_sound(void);                                /* our sounds or a reply play (or are still in the mic): any thread */
const char *core_call_refusal(int incoming);
int    core_call_button(void);
int    core_call_answer(void);
int    core_call_hangup(const char *why);
int    core_call_status(char *peer, size_t cap);
void   core_phone_changed(void);                            /* hfp.c: what Home Assistant's "Phone" entities show changed
                                                               (not the lock) */
void   core_spawn(char *const argv[]);                      /* the same, without waiting for it or its output */
void   core_run(char *const argv[], char *out, size_t n);   /* runs a stock tool the way the core does, until it closes its
                                                               stdout, which lands in out, or 20 s have passed (then it is
                                                               killed; any thread, not the lock) */
#endif
