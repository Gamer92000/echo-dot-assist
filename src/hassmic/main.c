/*
 * hassmic - Home Assistant voice satellite for Amazon Echo devices (first: Echo Dot 3, donut; see devices/).
 *
 * Replaces PuffinApp as the client of Amazon's `mixer` daemon: reads the post-AEC/beamformer stream,
 * runs the stock "Alexa" wake word locally, and speaks the ESPHome native API or Wyoming to Home Assistant.
 *
 *   hassmic [-P esphome|wyoming] [-p port] [-n name] [-w local|remote] [-m pryon.manifest] [-b input-device] [-L] [-E] [-V] [-S] [-Y ip[/mask]]
 *   hassmic -G dir     the light ring's own animations into dir (ring.h), for root to install
 *     -o port  push update port (default 28929, 0 = off; see scripts/ota-push.sh)
 *     -a port  wake word arbitration between Echos, UDP (default 28930, 0 = off; see arb.c)
 *     -i port  Drop In audio between Echos, UDP (default 28932, 0 = off; needs -a; see dropin.c)
 *     -z port  Sendspin player port (default 28928, 0 = off)
 *     -T       print the Sendspin pairing token (paste it into Music Assistant to pair) and exit
 *     -Y ip[/mask]  keep ESPHome and offer Wyoming to this IPv4 host or network
 *     -y local|remote  override wake detection for Wyoming
 *     -L no LED ring   -E no earcon on wake   -V leave the volume buttons alone   -S print the avahi service file and exit
 *
 * Default ports 26053 (ESPHome) and 16700 (Wyoming): the stock firewall only admits inbound TCP 16384-32767.
 */
#define _GNU_SOURCE                     /* pipe2 on glibc (the PC builds) */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif
#include "audio.h"
#include "logread.h"
#include "a2dp.h"
#include "arb.h"
#include "ble.h"
#include "instance.h"
#include "improv.h"
#include "buttons.h"
#include "ring.h"
#include "display.h"
#include "ringlive.h"
#include "musiclight.h"
#include "ringdesign.h"
#include "ledq.h"
#include "screen.h"
#include "wifimotion.h"
#include "ultrasound.h"
#include "davs.h"
#include "dropin.h"
#include "call.h"
#include "duck.h"
#include "ringstop.h"
#include "micdenoise.h"
#include "earsup.h"
#include "afemeta.h"
#include "micend.h"
#include "wakeauto.h"
#include "pausemove.h"
#include "micgain.h"
#include "wordtail.h"
#include "scorebias.h"
#include "wakealign.h"
#include "netaddr.h"
#include "netio.h"
#include "lux.h"
#include "wake.h"
#include "wakeclip.h"
#include "mww.h"
#include "core.h"
#include "ota.h"
#include "plugin.h"
#include "hfp.h"
#include "plugmsg.h"
#include "plugin_fetch.h"
#include "plugin_index.h"
#include "plugin_store.h"
#include "sendspin.h"
#include "sounds.h"
#include "sound.h"
#include "whisper.h"
#include "settings.h"
#include "sources.h"
#include "stopcheck.h"
#include "update.h"
#include "web.h"
#include "board.h"
#include "clock.h"
#include "sntp.h"
#include "statefile.h"
#include "radio.h"

#define PIPELINE_TIMEOUT 30         /* seconds in LISTENING or THINKING before giving up */
#define TTS_RATE         22050      /* assumed when audio-start carries no rate */

static const char *const state_names[] = { "idle", "listening", "thinking", "speaking" };
static int use_led = 1, use_earcon = 2, no_earcons, use_volume = 1, use_bt_announce = 1, use_bt = 1;
static unsigned sounds_off;               /* bit per sound: its own switch on the Sounds card; SND_WAKE's is use_earcon */
static atomic_int sounds_pending;
#define AUTO_WAKE_SOUND (1u << SND_COUNT)             /* same chime as SND_WAKE, with its own microphone span */
static void sound_queue(enum sound s) { atomic_fetch_or(&sounds_pending, 1 << s); }                          /* played by the earcon thread */
/* The sounds with a switch.  Not Identify or Drop In's: the one was asked for, the others say a microphone is open to
 * someone else; nor what only borrows a Bluetooth sound (web_approved, improv_authorized, arb_paired): those call sound_queue */
static void sound_request(enum sound s) { if (!no_earcons && (s == SND_WAKE ? use_earcon : !(sounds_off >> s & 1))) sound_queue(s); }
/* Setting wake_sound: off, on, or auto (issue #313): a wake word's run starts without the sound, which plays only when
 * nothing is said within the wait after the word (wakeauto.h).  Auto is what a new Echo has (use_earcon; until
 * 2026-12-31 "on"): with "on" the sound's echo lands in the request, over the first words of a command said in one breath
 * (issue #82), and in a pause it can pass for speech and end the request.  The button's sound, a follow-up's and a barge-in by
 * the button play as with "on": only a wake word has a word to go straight on from */
enum { WAKE_SOUND_OFF, WAKE_SOUND_ON, WAKE_SOUND_AUTO };
static struct wakeauto wake_auto;                   /* under lock: this run's wait for a pause after its wake word */
static int wake_auto_next;                          /* under lock: the run about to start waits (pipeline_start takes it) */
static int wake_auto_armed;                         /* under lock: this run waits from its first audio (mic_begin) */
static void wake_sound_word(void)                   /* lock held: a wake word's run is about to start */
{
    if (use_earcon != WAKE_SOUND_AUTO) sound_request(SND_WAKE);
    else if (!no_earcons) wake_auto_next = 1;
}
static void wake_sound_drop(void)                   /* lock held: what the wake word's sound was for is over */
{
    atomic_fetch_and(&sounds_pending, ~(1 << SND_WAKE | 1 << SND_TOUCH | AUTO_WAKE_SOUND));
    wake_auto.state = WAKEAUTO_OFF; wake_auto_armed = wake_auto_next = 0;
}

const char *core_name;                  /* name_make(), or -n (the PC) */

/* The name is UTF-8.  Latin-1 letters (U+00C0..U+00FF, lead byte 0xC3) are spelled out, the German way for the umlauts
 * ("Küchen Echo" -> "kuechen-echo"); anything else that is not a letter or digit separates words.  Each byte of "ü"
 * used to become a dash ("k--chen-echo"), which Home Assistant showed as the host name next to the friendly name. */
static const char *latin1_ascii(unsigned char c)        /* second byte after 0xC3, upper and lower case alike */
{
    static const char *const t[32] = {
        "a", "a", "a", "a", "ae", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",        /* À..Ï */
        "d", "n", "o", "o", "o", "o", "oe", NULL, "o", "u", "u", "u", "ue", "y", "th", "ss" };    /* Ð..ß (× is no letter) */
    if (c == 0xBF) return "y";                                                                  /* ÿ */
    if (c == 0xB7) return NULL;                                                                 /* ÷ */
    return c >= 0x80 && c <= 0xBF ? t[(c - 0x80) & 0x1F] : NULL;
}

static void node_of(const char *name, char n[64])
{
    size_t j = 0; int dash = 0;
    for (const unsigned char *s = (const unsigned char *)name; *s; s++) {
        const char *add = NULL; char one[2] = { 0, 0 };
        if (isalnum(*s)) { one[0] = (char)tolower(*s); add = one; }
        else if (*s == 0xC3 && s[1]) add = latin1_ascii(*++s);
        else while ((s[1] & 0xC0) == 0x80) s++;          /* other UTF-8 characters: skip their continuation bytes */
        if (!add) { dash = j > 0; continue; }            /* separators collapse to one dash, none at the start */
        if (dash && j < 63) n[j++] = '-';
        dash = 0;
        for (; *add && j < 63; add++) n[j++] = *add;
    }
    n[j] = 0;
    if (!j) snprintf(n, 64, "echo");                    /* a name with no Latin letter at all ("日本") */
}

void core_node_of(const char *name, char n[64]) { node_of(name, n); }

const char *core_node_name(void)
{
    static char n[64];
    if (!n[0]) node_of(core_name, n);
    return n;
}

/* ---------------------------------------------------------------- the name */

/* One name, made at start and kept nowhere: the model's (board.default_name: "Echo Dot 3") and the last three bytes of
 * the Wi-Fi MAC address, as ESPHome's name_add_mac_suffix and the Voice PE do ("Echo Dot 2 5695c4", node
 * "echo-dot-2-5695c4"): two Echos of a model never share it, and a reset never changes it.  What people call it is
 * Home Assistant's business (the name given when adding the device), not the Echo's.  -n sets another: for the PC,
 * which has no Echo's MAC address.  radar brings wlan0 up late in the boot: the address is waited for. */
static void name_make(void)
{
    static char name[64];
    char mac[24] = "";
    for (int i = 0; i < 120; i++) {
        FILE *f = fopen("/sys/class/net/wlan0/address", "r");
        if (f) { if (fscanf(f, "%23s", mac) != 1) mac[0] = 0; fclose(f); }
        if (strlen(mac) == 17 && strcmp(mac, "00:00:00:00:00:00")) break;
        mac[0] = 0;
#ifndef __ANDROID__
        break;                                          /* the PC: no Echo's address to wait for */
#endif
        if (!i) fprintf(stderr, "name: waiting for the Wi-Fi MAC address\n");
        sleep(1);
    }
    if (mac[0]) snprintf(name, sizeof name, "%s %.2s%.2s%.2s", board.default_name, mac + 9, mac + 12, mac + 15);
    else snprintf(name, sizeof name, "%s", board.default_name);
    core_name = name;
}

static void state_file(char *out, size_t cap, const char *file)
{
    const char *d = getenv("HASSMIC_STATE");
    snprintf(out, cap, "%s/%s", d ? d : "/data/local/hassmic/state", file);
}

static int write_state(const char *file, const char *text)
{
    char p[300];
    state_file(p, sizeof p, file);
    return statefile_write(p, 0666, text, strlen(text));
}

/* ---------------------------------------------------------------- setup (OOBE) and reset */

/* From an install or a reset until Home Assistant took the Echo on: stock's setup spinner (setup-mode: orange, what
 * uxconfig.json shows for oobe-setup-mode-on and state-boot-up-oobe, on every model), and Improv advertises while there is no
 * network (improv.c).  "Took it on" = its voice assistant subscribed (core_link ready): Home Assistant does that once the
 * device is added, not while its discovery merely looks.  An Echo that has Home Assistant's encryption key was added
 * before this existed. */
static void led(const char *op, const char *pattern);
static atomic_int oobe;
int core_oobe(void) { return atomic_load(&oobe); }

static void oobe_load(void)
{
    char p[300];
    state_file(p, sizeof p, "adopted");
    if (!access(p, F_OK)) return;
    state_file(p, sizeof p, "api_key");
    if (!access(p, F_OK)) { write_state("adopted", "key\n"); return; }
    atomic_store(&oobe, 1);
}

static void adopted(void)
{
    if (!atomic_load(&oobe)) return;
    if (write_state("adopted", "ha\n")) { fprintf(stderr, "setup: cannot write state/adopted\n"); return; }
    atomic_store(&oobe, 0);
    led("-u", "setup-mode");
    fprintf(stderr, "setup: Home Assistant took this Echo on, setup done\n");
}

void core_reset(const char *why)
{
    char line[48];
    snprintf(line, sizeof line, "%s\n", why);
    if (write_state("reset", line)) { fprintf(stderr, "reset: cannot ask root for it\n"); return; }
    led("-s", "factory-reset");
    fprintf(stderr, "reset (%s): root forgets the settings and Wi-Fi networks, then the setup starts again\n", why);
}

/* What a power cycle does, for an Echo that is stuck where only that helps (issue #17: Home Assistant lost it after
 * the router handed out new addresses, and the settings page was all that still reached it).  Root reboots on
 * state/reboot (main.sh ota_watch); hassmic itself may not. */
void core_reboot(const char *why)
{
    char line[48];
    snprintf(line, sizeof line, "%s\n", why);
    if (write_state("reboot", line)) { fprintf(stderr, "reboot: cannot ask root for it\n"); return; }
    fprintf(stderr, "reboot (%s): root restarts the Echo\n", why);
}
static int ota_port = 28929;                        /* 0 = no push updates */
static int arb_port = 28930;                        /* 0 = no wake word arbitration */
static int dropin_port = 28932;                     /* 0 = no Drop In (needs the arbitration network) */
int core_web_port = 28931;                           /* 0 = no settings page */
static int duplex;
static int duplex_paused;                            /* lock held: mute or pause interrupted duplex capture during a reply */
static int wyoming_secondary;
static uint32_t wyoming_net, wyoming_mask;
static int wyoming_local_wake = -1;                 /* inherit the primary setting unless -y is given */
int core_local_wake = 1, core_port, core_sendspin_port = 28928;       /* primary's wake mode; 0 = Sendspin off */
static const struct proto *proto = &proto_esphome;   /* management and the primary listener */
static const struct proto *voice = &proto_esphome;   /* lock held: the voice and TTS owner */

pthread_mutex_t core_lock = PTHREAD_MUTEX_INITIALIZER;
static int connected, primary_ready;                /* only the primary protocol drives Home Assistant's entities */
static int satellite_running;                       /* the selected voice protocol is ready to run a pipeline */
static int wyoming_ready;                            /* the peer may be waiting for a turn to finish */
static atomic_int wyoming_draining;                 /* the player can discard its mixer buffer as well as the queue */
static int link_paused;                 /* lock held: Home Assistant told the satellite to pause (core_link_pause) */
static enum state state;
static long long state_since;           /* mono_ms */
static long long mono_ms(void);
/* lock held: what SPEAKING plays is Home Assistant's media (play_media), for duck.c: no run of ours.  Set as it is
 * asked for when nothing plays yet, else as its stream starts (tts_kind): a reply still playing is still a reply */
static int speak_media;
static atomic_int streaming, trigger_pending, button_pending, pair_pending, held_pending, stop_pending, quit;
int core_quitting(void) { return atomic_load(&quit); }
static atomic_int flush_playback, alarm_on;   /* barge-in: drop queued TTS; a finished timer rings */
static atomic_int busy;                             /* state != IDLE, for threads without the lock */
static atomic_int run_busy;                         /* run_open(), the same way: a timer's ring pauses for it */
/* lock held: a request, a reply or an announcement.  Home Assistant's media is SPEAKING too, but no run of ours: a radio
 * plays for hours, and a ring that waited for its end would come hours late */
static int run_open(void) { return state != IDLE && !(state == SPEAKING && speak_media); }
static atomic_int tts_on, music_on;                 /* something plays: the wake word model lowers its threshold then.
                                                    * music_on: a bit per music source (1 << its number) */
static atomic_llong tts_active_ms;                  /* accepted PCM or a completed speaker write */

/* The music sources (core.h struct music_source), in the order they joined: main() has Bluetooth's join first, then
 * Sendspin's, which is the action button's order.  A slot is written once, before the count that makes it visible: a
 * reader on any thread walks [0, count) without a lock, and a source never leaves (a plugin's slot stays its entry's,
 * whose functions say that nothing plays while none does) */
static const struct music_source *sources[MUSIC_SOURCES];
static atomic_int nsources;
static pthread_mutex_t sources_mu = PTHREAD_MUTEX_INITIALIZER;

static void music_pause_all(int except);
static void tell_plugins(void);
static void music_unyield(int except);
static void music_volume_changed(int v);
static int  music_button(void);
static int  music_skip(int dir);
/* 64 bits: a long is 32 on the Echo, and 32 000 bytes/s pass 2^31 after 18.6 h.  It went negative, cap_clock() made
 * ~9.2e18 of it, and the first wake word after that streamed the ring for ever under core_lock (issue #31) */
static atomic_llong cap_bytes;                      /* capture thread adds: micAsr bytes read since the start */
static uint64_t cap_clock(void) { return (uint64_t)atomic_load(&cap_bytes) / 2; }   /* the ring's sample index, -w remote too */
static atomic_int dump_toggle;                      /* SIGTTIN: start / stop writing the processed mic stream to a file */
static int soft_mute;                               /* under lock: mute switch from Home Assistant */
static int dnd;                                     /* under lock: do not disturb */
static int barge_in;                                /* under lock: start a new pipeline once the current one has ended
                                                      * (wake word during a reply, or the server asked to continue the conversation) */
struct wake_identity { char phrase[64], id[64], spoken[64]; };
/* A detection's audio and model stay together through arbitration, barge-in and replay. Lock held. */
struct wake_detection {
    uint64_t begin, end;
    long long heard_at;
    int slot;
    float db;
    struct wake_identity word;
    struct wake_afe afe;
    int afe_known;
};
static struct wake_detection barge_wake, run_word;
static uint64_t replay_from;                        /* under lock: the pipeline just started from a wake word that ended
                                                      * here; the capture thread sends the ring from the end of the word's
                                                      * tail (word_tail_end) ahead of the live stream, which waits until
                                                      * that is known (tx_pump).  0: nothing to send */
static int tx_on;                                   /* under lock, local wake word: the pipeline's audio goes from the
                                                      * ring (tx_pump), tx_pos the next sample it gets */
static uint64_t tx_pos;
static uint64_t warm_pos, warm_end;                 /* under lock: what of the ring RNNoise has yet to hear first */
static long long tx_behind_ms;                      /* under lock: since when the stream is behind the ring, 0 not */
static int tx_far_said;                             /* under lock: this run said it fell TX_FAR behind */
/* -D: until when the reply's audio so far is heard, the output's latency and the room after it included.  A client that
 * drives the replies itself keeps one stream open for the conversation (audio-stop ends the run), so tts_on alone says
 * nothing about its pauses: the talker's gain stood still for all of it, and a peak's cut in it (micgain.h limit_stays)
 * stayed until the end */
#define TTS_TAIL_MS 300
static atomic_llong tts_heard_until;                /* mono_ms */
static struct micgain mic_gain;                     /* under lock: gain of what the pipeline hears (micgain.h) */
static int mic_fresh;                               /* under lock: a pipeline started, the gain has not seen it yet */
static float keyword_db = 1;                        /* under lock: rms of the last wake word, dBFS */
/* Setting wake_word_in_request: the request's audio starts at the wake word, not after it.  Off by default: Home
 * Assistant's own sentences ("turn on the light") do not take "Alexa, turn on the light"; an LLM agent does, and
 * speech-to-text gets the whole utterance (nothing of the command cut, no stray end of the word: issue #72) */
static int wake_in_request;                         /* under lock */
static uint64_t last_wake_begin, last_wake_end;                       /* under lock: the last detector callback, for vendor STOP */
static int replay_whole;                            /* under lock: this pipeline's replay starts at the wake word */
static uint64_t talker_from;                        /* under lock: where the command starts (the word's tail end), micend */
static struct micend mic_end;                       /* under lock: the end of the request heard here (micend.h) */
/* under lock: the word in the request and Home Assistant not told its length: a pause after it is shortened
 * (pausemove.h, issue #349).  Armed by pipeline_start, started at the run's first audio (mic_begin), as wake_auto */
static struct pausemove pause_mv;
static int pause_armed;
static float pause_word_db = 1;                     /* lock held: keyword_db of the run's word, at pipeline_start */
static int pause_said;                              /* under lock: what came of it is in the log */
static float pause_lo_db;                           /* under lock: confidence 0 at or under it, 100 from 6 dB over */
#define PAUSE_FLOOR_LOOK (CAP_RATE * 3 / 2)          /* the room's floor: the quietest 10 ms of this before the replay */
#define PAUSE_AFTER_SOUND (CAP_RATE * 5)             /* "auto"'s wake sound in the pause: shortened this far past its start */
#define PAUSE_UNDER_WORD 23                         /* dB: confidence 50 never nearer than this under the wake word's level */
static int pause_off;                               /* HASSMIC_PAUSE_MOVE=0: never (tests, a reporter's comparison) */
static int end_mode;                                /* under lock: setting end_of_request, MICEND_* */
static int mic_denoise;                             /* under lock: noise reduction ahead of the gain (micdenoise.h):
                                                      * 0 off, 1 low, 2 medium, 3 high */
static long long denoise_ns; static unsigned denoise_frames;   /* under lock: its cost in the running pipeline */
/* HASSMIC_FAKE_DENOISE_US: microseconds every 10 ms frame of RNNoise takes on top, for tests: a Dot 2's ~1.8 ms
 * (2755 ms of CPU for 15.1 s of audio, PLAN.md "Noise reduction") on a PC that takes 0.1 */
static int fake_denoise_us = -1;
static size_t denoise_run(const int16_t *in, size_t n, float *out)
{
    if (fake_denoise_us < 0) { const char *e = getenv("HASSMIC_FAKE_DENOISE_US"); fake_denoise_us = e ? atoi(e) : 0; }
    static size_t part;                             /* samples towards the next whole frame */
    part += n;
    if (fake_denoise_us > 0 && part >= MICDENOISE_FRAME) usleep((useconds_t)(fake_denoise_us * (part / MICDENOISE_FRAME)));
    part %= MICDENOISE_FRAME;
    return micdenoise_run_f(in, n, out);
}
static atomic_int earcon_sounding;                  /* one of our sounds plays ... */
static atomic_llong earcon_heard_until;             /* ... and is still in the mic stream until then (mono_ms) */
/* the last ones as spans of the capture clock in the mic stream (to: LLONG_MAX while it plays), one sound starting
 * inside the last one's tail going on in its span: a held volume key takes one */
static struct { atomic_llong from, to; } sound_spans[8];
static int sound_span, sound_taken;                 /* earcon thread: the newest, the mixer took it */
/* An automatic wake sound comes after the lead-in, where its echo can trigger the server's VAD. Silence just this
 * chime and its echo tail, separately from the spans that hold gain for all sounds. */
static struct { atomic_llong from, to; } auto_wake_span;
static int auto_wake_playing;                        /* earcon thread, including the mixer callback */
static atomic_int sounds_q16 = 65536, timers_q16 = 65536;  /* our sounds' and timers' gain, 1 = 65536 (separate volumes) */
/* the volume keys' tone: at the volume they just set, as stock's (on_volume).  At the sounds' own it said nothing of the
 * step: with nothing playing the keys seemed to do nothing */
static atomic_int click_q16 = 65536;

/* ---------------------------------------------------------------- LED ring */

/* In a child before exec: plain group aipc.  The real group 3990 that runas -r gives us is only for hassmic's own sockets
 * (net.c); a shell would make it the effective group, and AIPC and the mixer refuse that. */
static void child_ids(void) { gid_t e = getegid(); setregid(e, e); }

/* execv, and a script without "#!" through the shell, as a shell runs it: execv alone fails with ENOEXEC.  Android 7's
 * /system/bin/settings and pm are such ("# Script to start ..."; checkers, crown, cronos, cupcake; athena's Android 9
 * ones and every am have "#!"): the band's `settings put system screen_off_timeout` had never been made there (seen
 * on an Echo Show 5, 2026-11-02).  In the child: no allocation; an argv too long for the copy is not run cut short */
static void exec_any(char *const argv[])
{
    execv(argv[0], argv);
    if (errno != ENOEXEC) return;
    char *a[34]; int n = 0;
    a[n++] = "/system/bin/sh";
    for (int i = 0; argv[i]; i++) { if (n == 33) return; a[n++] = argv[i]; }
    a[n] = NULL;
    execv(a[0], a);
}

static void run_argv(char *const argv[])
{
    if (fork() == 0) {                  /* bionic API 24 has no posix_spawn; SIGCHLD is ignored: no zombie */
        child_ids();
        int nul = open("/dev/null", O_WRONLY);          /* ledctrl and audio_manager_set_prop chat on stdout: two log lines */
        if (nul >= 0) dup2(nul, 1);                     /* per LED change otherwise.  Errors (stderr) still reach the log */
        exec_any(argv);
        _exit(127);
    }
}

/* Its stdout into buf (NUL-terminated, cut at n - 1); empty when it cannot run (PC build) */
static void run_output(char *const argv[], char *buf, size_t n);
void core_run(char *const argv[], char *out, size_t n) { run_output(argv, out, n); }
void core_spawn(char *const argv[]) { run_argv(argv); }
static void run_output(char *const argv[], char *buf, size_t n)
{
    int p[2]; size_t len = 0; ssize_t r;
    buf[0] = 0;
    /* close-on-exec from the start (pipe2: no window for another thread's fork): every child forked meanwhile
     * (run_argv's, ledq's ledctrl, artifacts' pryon_test, another run_output's) held the write end as long as it ran,
     * and this read waited for it too.  dup2 onto 1 below clears the flag for this child alone.  The band's renderer
     * and the screen UI close all but their own pipes before exec */
    if (pipe2(p, O_CLOEXEC)) return;
    pid_t pid = fork();
    if (pid == 0) {                     /* not popen: its shell would undo child_ids() */
        setpgid(0, 0);                  /* a group of its own, for the kill below */
        child_ids();
        /* errors (stderr) reach the log, as run_argv's do.  A pipe end that is 1 itself (only with stdout closed at
         * start) keeps its close-on-exec through dup2: cleared by hand */
        if (p[1] == 1) fcntl(1, F_SETFD, 0); else dup2(p[1], 1);
        exec_any(argv);
        /* the log says it could not; write() only: the child of a threaded process may take no lock (snprintf,
         * strerror) that another thread held at the fork */
        ssize_t w = write(2, "run: ", 5); w = write(2, argv[0], strlen(argv[0])); w = write(2, ": cannot be run\n", 16); (void)w;
        _exit(127);
    }
    close(p[1]);
    if (pid < 0) { fprintf(stderr, "run: %s: no fork (%s)\n", argv[0], strerror(errno)); close(p[0]); return; }
    /* 20 s at most per tool, whatever it does: the callers are threads that must go on (volume, the front end's
     * scores, Amazon's login); one that runs several waits for each */
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    int late = 0;
    for (;;) {
        struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
        int left = 20000 - (int)((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000);
        struct pollfd pf = { p[0], POLLIN, 0 };
        if (len + 1 >= n) break;        /* cut: what it writes on fails with EPIPE (SIGPIPE is ignored, here and so in
                                           it); it ends as it would, and only a hang is killed */
        if (left <= 0) { late = 1; break; }
        int k = poll(&pf, 1, left);
        if (k < 0 && errno == EINTR) continue;
        if (k == 0) { late = 1; break; }
        if (k < 0) break;
        r = read(p[0], buf + len, n - 1 - len);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        len += (size_t)r;
    }
    buf[len] = 0;
    close(p[0]);                        /* SIGCHLD is ignored: nothing to wait for */
    /* A tool that hangs would stay for good, one more each call: its process group goes, with what it started (sh -c's
     * lipc tools: afe_arbitration, each wake word round).  By pid, safely: while a group has a member Linux gives its
     * number to no new process, and an empty one is ESRCH.  Where setpgid was refused there is no such group: then the
     * child alone, and only while waitpid says it is ours and running (SIGCHLD is ignored: one that ended is gone at
     * once, its pid free for anyone, a thread of ours too).  Left: a pid taken again in the instant between waitpid
     * and kill, and a tool still hanging when hassmic stops (its own group: init's stop misses it) */
    if (late) {
        int st, stopped = kill(-pid, SIGKILL) == 0;
        if (!stopped && waitpid(pid, &st, WNOHANG) == 0) stopped = kill(pid, SIGKILL) == 0;
        fprintf(stderr, "run: %s: no end after 20 s%s\n", argv[0], stopped ? ", stopped" : " (its pipe held by what it started)");
    }
}

/* What ring.c plays: through ledctrl one at a time, in order (ledq.c says why), or into HASSMIC_FAKE_LED's file for
 * the tests on the PC, through the same queue (ledq_start in main) */
static void led_run(const char *op, const char *pattern) { ledq_run(op, pattern); }

/* The Echo's own patterns go through ring.c: Home Assistant's light steps aside for them, and the listening ring is
 * turned towards the talker there */
static void led_play(const char *op, const char *pattern)
{
    if (!strcmp(op, "-s")) { ringlive_yield(); ring_set(pattern); ringlive_yield_end(); } else ring_unset(pattern);
    screen_led(op, pattern);                        /* the face on a screen says the same (screen.h) */
}

/* No Home Assistant (setting offline_ring, off; discussion #498): stock's looping error, red pulses, which its
 * uxconfig.json plays with the "cannot connect" prompt; every model has it.  Only while nothing else of the Echo's own
 * shows: ledcontroller lays its layers over each other, so red would come through the dark LEDs of a volume step, and
 * the listening ring turns towards the talker only while it is alone.  led() takes it off ahead of any other pattern,
 * offline_tick puts it back once that is over.  led_mu: led() is called with and without core_lock, and a pattern set
 * between offline_tick's look and its set would have both on the ring.  Taken after core_lock, before the ring's own */
#define OFFLINE_LED "anim_start_error_looping"
#define OFFLINE_MS  60000               /* a restart of Home Assistant or a link made anew is mostly over by then */
static pthread_mutex_t led_mu = PTHREAD_MUTEX_INITIALIZER;
static int offline_on;                  /* under led_mu: it is set */
static int offline_ring;                /* under core_lock: the setting */
static long long offline_since;         /* under core_lock: mono_ms the voice assistant went, or hassmic started */

static void led(const char *op, const char *pattern)
{
    if (!pattern) return;
    pthread_mutex_lock(&led_mu);
    if (offline_on && !strcmp(op, "-s")) { offline_on = 0; led_play("-u", OFFLINE_LED); }
    led_play(op, pattern);
    pthread_mutex_unlock(&led_mu);
}

/* core_lock held: every 200 ms, and as the link comes or goes.  Not before the Echo is set up (the setup spinner says
 * it), not muted or in do not disturb, not while Home Assistant paused the satellite (Wyoming): that link is there */
static void offline_tick(void)
{
    static int ms;                      /* HASSMIC_OFFLINE_MS: the wait, for tests */
    if (!ms) { const char *e = getenv("HASSMIC_OFFLINE_MS"); ms = e && atoi(e) > 0 ? atoi(e) : OFFLINE_MS; }
    int want = offline_ring && !primary_ready && !link_paused && !core_oobe() && !dnd && !core_muted()
               && mono_ms() - offline_since >= ms;
    pthread_mutex_lock(&led_mu);
    if (want && !offline_on && !ring_busy()) {
        LOGT(LOG_LIGHTS, "light ring: no Home Assistant, the ring shows it\n");
        offline_on = 1; led_play("-s", OFFLINE_LED);
    } else if (!want && offline_on) { offline_on = 0; led_play("-u", OFFLINE_LED); }
    pthread_mutex_unlock(&led_mu);
}

int core_offline_ring(int set) { if (set >= 0) { offline_ring = set; offline_tick(); } return offline_ring; }

/* The optional wake acknowledgement owns active-start while a local arbitration round is pending.
 * core_lock protects changes; the LED worker reads the deadline so it can also clear the ring if capture stalls. */
static atomic_llong wake_ring_until;

static void wake_ring_clear(void)         /* core_lock held */
{
    if (atomic_exchange(&wake_ring_until, 0)) led("-u", "active-start");
}

/* "active-start"/"active-end", not the "ca-" ones of uxconfig.json (same look): ledcontroller turns only these two
 * towards the talker (issue #22).  The mixer's front end sends its beam on LIPC (com.doppler.lasp beam_index);
 * ledcontroller's EchoAnimationStore::getBeamIndexTask (libled_resources.so) stores it in every frame of exactly
 * "active-start" and "active-end", and LedDevice rotates a frame by it when writing the ring, but only a frame of a
 * single active animation: with two or more (mics-off_on, a ringing timer) it composes a fresh, unturned one.
 * Checked on a Dot 2 with lipc-set-prop -i com.amazon.ledd BeamDirection N (the same path): the cyan pair moves by N
 * LEDs, the "ca-" patterns never move. */
static void led_for(enum state from, enum state to)
{
    static const char *const pattern[] = { NULL, "active-start", "active-thinking", "active-talking" };
    if (to == LISTENING && atomic_exchange(&wake_ring_until, 0)) {
        if (ring_pattern_active("active-start")) return;     /* listening now owns the same animation */
        /* A finite design may have finished before the decision; start it normally below. */
    } else wake_ring_clear();
    if (pattern[from]) led("-u", pattern[from]);
    if (pattern[to]) led("-s", pattern[to]);
    else if (from != IDLE) led("-s", "active-end");
}

/* ---------------------------------------------------------------- state (call with lock held) */

enum state core_state(void) { return state; }

void core_set_state(enum state s)
{
    if (s == state) return;
    LOGT(LOG_REQUESTS, "state: %s -> %s\n", state_names[state], state_names[s]);
    /* a ringing timer goes to the background (an announcement, a conversation Home Assistant starts): stock flashes
     * "ready-timer-short" once on FOCUS_ENTERED_BACKGROUND, then the pipeline's own patterns cover "ready-timer" */
    if (state == IDLE && atomic_load(&alarm_on)) led("-s", "ready-timer-short");
    led_for(state, s);
    /* the words on the screen (screen.c): a request from idle takes the last one's away, idle lets them fade */
    if (state == IDLE) screen_words(SCREEN_WORDS_RUN, NULL);
    else if (s == IDLE) screen_words(SCREEN_WORDS_IDLE, NULL);
    state = s; state_since = mono_ms();
    atomic_store(&busy, s != IDLE);
    atomic_store(&run_busy, run_open());
    tell_plugins();                     /* `state` plugins hear it (plugin.c STATE): never what was said */
    /* the Echos that heard it too duck while we answer (duck.c); HA's media is no answer, a radio would hold them down */
    duck_busy(run_open());
}

/* Amazon's keyword models accept the wake word at a lower score while the device itself makes noise (kw.cfg.json:
 * "AlarmState" 1 cuts the ECHO threshold from 0.75 to 0.45, "AudioPlayerState" / "audio_playback" 1 to 0.70), because
 * that is when the user shouts over it and a false accept costs little. */
static atomic_llong own_sound_ms;                   /* last time something of ours started or stopped playing */

/* Our own sound in the room before a wake word heard now (scorebias.h): music, a reply, a ring, or one of them
 * stopped less than 1.5 s ago (what the echo canceller leaves of it fades) */
static int own_playing(void)
{
    return atomic_load(&music_on) || atomic_load(&tts_on) || atomic_load(&alarm_on) || mono_ms() - atomic_load(&own_sound_ms) < 1500;
}

static void playback_hint(void)
{
    int alarm = atomic_load(&alarm_on), music = atomic_load(&music_on) != 0, tts = atomic_load(&tts_on);
    atomic_store(&own_sound_ms, mono_ms());
    wake_property("AlarmState", alarm);
    wake_property("AudioPlayerState", music);
    wake_property("audio_playback", alarm || music || tts);
}

/* ---------------------------------------------------------------- wake word models
 * Amazon's engine: the firmware only has "Alexa"; other keywords are model sets fetched from Amazon once (README,
 * "Another wake word") and kept in <models>/<keyword>-<language>/pryon.manifest.  microWakeWord (the settings page's
 * wake word engine, off by default): the models in state/mww (mww.h).  The engine's are offered to Home Assistant, which
 * shows them in the satellite's wake word selects; its pick is kept in state/wake_word (state/mww_word for microWakeWord)
 * and loaded live by the capture thread.  -m names the Amazon model to use until Home Assistant has picked one (before
 * 2026-09-25 it was the only way, and Home Assistant was told "Alexa" whatever -m said).
 * Home Assistant has a second select, "Wake word 2" (as for Voice PE, GitHub issue 18): a second wake word listens
 * beside the first, in a decoder (or microWakeWord model) of its own, and the run it starts names it, so Home
 * Assistant takes "Assistant 2" for it.  The file then has its id on a second line (older builds read the first). */
#define MAX_WAKE_WORDS 16
_Static_assert(CORE_WAKE_ACTIVE_MAX == WAKE_SLOTS, "one slot per active wake word");
static struct core_wake_word wake_words[MAX_WAKE_WORDS];
static size_t wake_bare_len[MAX_WAKE_WORDS];        /* each name's length before " (de-DE)", if wake_words_scan added one */
static int n_wake_words;                            /* under core_lock once running */
static int wake_act[WAKE_SLOTS], n_act = 1;         /* the active ones (indexes into wake_words), in their slots; same lock */
static int wake_engine;                             /* the one chosen: WAKE_AMAZON / WAKE_MWW / WAKE_PLUGIN, under core_lock once running */
/* A plugin as the engine (plugin.h, docs/plugins.md 4.13).  Chosen and listening are two things: the plugin can be
 * down for reasons that pass, so the setting keeps the owner's choice and wake_listed says whose words the list holds
 * now: the plugin's, or Amazon's while the plugin is missing (not installed, or nothing may run).  One that is
 * installed and down gets nothing in its place: its words stay listed, none is loaded, the page warns. */
static char wake_plug[PS_ID_MAX];                   /* WAKE_PLUGIN: its id */
static int wake_listed;                             /* WAKE_AMAZON / WAKE_MWW / WAKE_PLUGIN: the engine of wake_words[] */
static int wake_plug_up;                            /* the plugin ran and had listed its words at the last scan */
static atomic_int wake_set_up;                      /* main() has loaded its wake words: until then they are its alone */
static char wake_eng_name[3 + PS_MAX + 1][8 + PS_ID_MAX];
static const char *wake_eng_names[3 + PS_MAX + 1];
static int wake_eng_n;                              /* the engine setting's values (core_wake_engines) */
static const char *wake_m_arg;                      /* -m */
static const char *wake_cmdline;                    /* the option that fixes the primary wake mode */
static int wake_local_over_remote;                  /* -y local masks a saved remote mode until a local engine is chosen */
int core_wake_engine_forced(void) { return wake_cmdline && (!core_local_wake || wake_local_over_remote); }
static int wake_next = -1;                          /* asked for, takes effect with the restart */
static const char *wake_refused = "";
static atomic_int wake_switch;                      /* capture thread: load the active ones */
static struct wake_identity wake_loaded[WAKE_SLOTS];   /* under core_lock: identities of the listening models */
static char wake_phrase[64];                        /* under core_lock: the one that started the run ("": the first) */

int core_wyoming_local_wake(void) { return wyoming_local_wake < 0 ? core_local_wake : wyoming_local_wake; }
static int local_engine_needed(void) { return core_local_wake || wyoming_local_wake == 1; }

static const char *models_dir(void) { const char *e = getenv("HASSMIC_MODELS"); return e ? e : "/data/local/hassmic/models"; }
static const char *wake_word_path(void)
{
    static char p[256]; const char *d = getenv("HASSMIC_STATE");
    if (wake_listed == WAKE_PLUGIN) snprintf(p, sizeof p, "%s/wake_word-%s", d ? d : "/data/local/hassmic/state", wake_plug);     /* a pick per engine */
    else snprintf(p, sizeof p, "%s/%s", d ? d : "/data/local/hassmic/state", wake_listed == WAKE_MWW ? "mww_word" : "wake_word");
    return p;
}

/* id "echo-de" -> name "Echo", language "de"; "hey_disney-en-US" -> "Hey Disney", "en" */
static int wake_word_add(const char *id, const char *manifest)
{
    for (int i = 0; i < n_wake_words; i++) if (!strcmp(wake_words[i].manifest, manifest)) return i;
    if (n_wake_words == MAX_WAKE_WORDS) return -1;
    struct core_wake_word *w = &wake_words[n_wake_words];
    const char *dash = strchr(id, '-');
    int k = dash ? (int)(dash - id) : (int)strlen(id);
    snprintf(w->id, sizeof w->id, "%s", id); snprintf(w->manifest, sizeof w->manifest, "%s", manifest);
    snprintf(w->name, sizeof w->name, "%.*s", k, id);
    for (char *c = w->name; *c; c++) {
        if (*c == '_') *c = ' ';
        *c = (char)(c == w->name || c[-1] == ' ' ? toupper((unsigned char)*c) : tolower((unsigned char)*c));
    }
    snprintf(w->lang, sizeof w->lang, "%s", dash ? dash + 1 : "en");
    w->lang[strcspn(w->lang, "-_")] = 0;
    return n_wake_words++;
}

/* An id as -m or state/wake_word name it: itself, else the one set it was renamed to.  artifact-install.sh migrate gives
 * sets installed by hand under the short name the region (models/echo-de -> echo-de-DE) and moves state/wake_word
 * along, but hassmic.conf's -m kept the old path (2026-10-06, donut: "-m .../models/echo-de/pryon.manifest" became a
 * second "Echo" in HA's select that loads nothing; picked there, the Echo fell back to Alexa at every start).  -1: none */
static int wake_word_find(const char *id)
{
    int hit = -1; size_t n = strlen(id);
    for (int i = 0; i < n_wake_words; i++) if (!strcmp(wake_words[i].id, id)) return i;
    for (int i = 0; i < n_wake_words; i++)
        if (!strncmp(wake_words[i].id, id, n) && wake_words[i].id[n] == '-') { if (hit >= 0) return -1; hit = i; }   /* only if unique */
    return hit;
}

/* microWakeWord's models: named by their manifests */
static void mww_words_scan(void)
{
    static struct mww_info l[MWW_MODELS_MAX]; char path[512];
    for (int i = 0, k = mww_list(l, MWW_MODELS_MAX); i < k && n_wake_words < MAX_WAKE_WORDS; i++) {
        struct core_wake_word *w = &wake_words[n_wake_words++];
        mww_paths(l[i].id, path, NULL, sizeof path);
        snprintf(w->id, sizeof w->id, "%.47s", l[i].id); snprintf(w->name, sizeof w->name, "%.63s", l[i].name);
        snprintf(w->manifest, sizeof w->manifest, "%.255s", path);
        const char *lang = l[i].langs[0] ? l[i].langs : "en";               /* Home Assistant's select wants one */
        snprintf(w->lang, sizeof w->lang, "%.*s", (int)strcspn(lang, ","), lang);
    }
}

/* a plugin's words: named by what its files' items are called (the title each got when the owner uploaded it).
 * This is the core at work on what that plugin reported, on whichever thread: marked as such (plugin.h; the broker's
 * thread has its own mark as well, for the same plugin).  Only this and main()'s wait for the plugin's answer to
 * WAKE_OPEN are: the rest of a scan is the core's own state and Amazon's files */
static void plugin_words_scan(void)
{
    static struct plugin_word l[MAX_WAKE_WORDS];
    plugin_core_enter(wake_plug);
    for (int i = 0, k = plugin_wake_words(wake_plug, l, MAX_WAKE_WORDS); i < k && n_wake_words < MAX_WAKE_WORDS; i++) {
        struct core_wake_word *w = &wake_words[n_wake_words++];
        snprintf(w->id, sizeof w->id, "%.47s", l[i].id); snprintf(w->name, sizeof w->name, "%.63s", l[i].title);
        snprintf(w->manifest, sizeof w->manifest, "plugin:%s/%s", wake_plug, l[i].id);
        snprintf(w->lang, sizeof w->lang, "en");                              /* Home Assistant's select wants one */
    }
    plugin_core_leave();
}

/* lock held once running: the engine's wake words, the saved pick active (else -m's, else the first) */
/* The mark of a line that names the listed engine's words (logread.h): a plugin's are what the plugin named them, its
 * say (sealed); microWakeWord's ids and phrases are what the owner named the models he uploaded (private, as every
 * name a person gave: with "Words and names in the log" off, their length, issue #363); Amazon's are Amazon's.  Q6 of
 * a review, 2026-11-21: microWakeWord's went to plugins unmarked */
static const char *wake_word_mark(const char *manifest) { return wake_is_plugin(manifest) ? LOG_SEALED_MARK : wake_is_mww(manifest) ? LOG_PRIVATE_MARK : NULL; }
static const char *wake_mark(void) { return wake_listed == WAKE_PLUGIN ? LOG_SEALED_MARK : wake_listed == WAKE_MWW ? LOG_PRIVATE_MARK : NULL; }

static void wake_words_scan(void)
{
    char path[512], saved[64] = ""; DIR *d; struct dirent *e; FILE *f; int def = 0; const char *m_arg = wake_m_arg;
    n_wake_words = 0; wake_listed = wake_engine;
    if (wake_engine == WAKE_PLUGIN) {
        int st = plugin_wake_state(wake_plug);
        wake_plug_up = st == PLUGIN_WAKE_UP;
        if (st == PLUGIN_WAKE_MISSING) {
            char why[160]; plugin_wake_why(wake_plug, why, sizeof why);
            fprintf(stderr, "wake word: the engine is the plugin %s, and %s: Amazon's wake word listens until it is here\n", wake_plug, why);
            wake_listed = WAKE_AMAZON;
        } else { plugin_words_scan(); m_arg = NULL; }
    }
    if (wake_engine == WAKE_MWW) {
        mww_words_scan();
        if (!n_wake_words) { fprintf(stderr, "wake word: no microWakeWord model, back to Amazon's engine\n"); wake_engine = wake_listed = WAKE_AMAZON; }
        else m_arg = NULL;
    }
    if (wake_listed == WAKE_AMAZON) wake_word_add(board.wake_id, board.wake_manifest);      /* the firmware's own: always there */
    if (wake_listed == WAKE_AMAZON && (d = opendir(models_dir()))) {
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            snprintf(path, sizeof path, "%s/%s/pryon.manifest", models_dir(), e->d_name);
            if (!access(path, R_OK)) wake_word_add(e->d_name, path);
        }
        closedir(d);
    }
    if (m_arg) {                                    /* named after its directory, like the ones found above */
        char dir[256], *slash; snprintf(dir, sizeof dir, "%s", m_arg);
        if ((slash = strrchr(dir, '/'))) *slash = 0;
        slash = strrchr(dir, '/');
        const char *id = slash ? slash + 1 : dir;
        int i = !access(m_arg, R_OK) ? wake_word_add(id, m_arg) : wake_word_find(id);
        if (i >= 0) def = i;
        else fprintf(stderr, "wake word: -m %s: no such model, Alexa until Home Assistant picks one\n", m_arg);
    }
    /* Home Assistant's wake word select keys its options by name: of two "Computer" (de-DE and en-US) it showed one, and
     * picking it got the one listed last.  A name two sets share gets the set's language and region ("Computer
     * (en-US)"); the firmware's "Alexa" keeps its plain name */
    char shared[MAX_WAKE_WORDS] = { 0 };
    for (int i = 0; wake_listed == WAKE_AMAZON && i < n_wake_words; i++)
        for (int j = 0; j < n_wake_words; j++) if (j != i && !strcmp(wake_words[i].name, wake_words[j].name)) shared[i] = 1;
    for (int i = 0; i < n_wake_words; i++) {
        const char *dash = strchr(wake_words[i].id, '-');
        size_t k = wake_bare_len[i] = strlen(wake_words[i].name);
        if (shared[i] && dash) snprintf(wake_words[i].name + k, sizeof wake_words[i].name - k, " (%.20s)", dash + 1);
    }
    wake_act[0] = def; n_act = 1;
    if ((f = fopen(wake_word_path(), "r"))) {       /* the first, then the second if there is one */
        for (int k = 0; k < WAKE_SLOTS && fscanf(f, "%63s", saved) == 1; k++) {
            int i = wake_word_find(saved);
            if (i < 0) continue;
            if (!k) wake_act[0] = i; else if (i != wake_act[0]) wake_act[n_act++] = i;
        }
        fclose(f);
    }
    /* a plugin's words are what it named them (its FILE_OK titles): a wake word plugin's say, sealed; microWakeWord's
     * are the owner's, private (wake_mark) */
    for (int i = 0; i < n_wake_words; i++)
        log_marked_f(wake_mark(), "wake word: %s \"%s\" (%s%s)%s", wake_words[i].id, wake_words[i].name, wake_words[i].lang,
                     wake_listed == WAKE_MWW ? ", microWakeWord" : wake_listed == WAKE_PLUGIN ? ", plugin" : "", i == wake_act[0] ? ", active" : n_act > 1 && i == wake_act[1] ? ", active (second)" : "");
}

int core_wake_words(const struct core_wake_word **list) { *list = wake_words; return n_wake_words; }
const char *core_wake_refused(void) { return wake_refused; }

/* Lock held. If ESPHome uses the list, reopen its link so Home Assistant can read the new configuration. */
static void wake_list_changed(void)
{
    atomic_store(&wake_switch, 1);
    if (core_local_wake) core_entities_changed();
}

/* The wake word in Home Assistant (WAKE_HA) or here is decided at start (arbitration, the protocol's flags, what HA
 * lists all follow it): switching between the two writes the setting and has root restart the satellite, as a rename
 * does (state/restart, main.sh); until then the setting reads what was asked for. */
/* lock held: the engine setting's values.  The fixed three, then the wake plugins installed and, here or not, the
 * one chosen */
static void wake_engines_scan_from(int fresh)
{
    static const char *const fixed[3] = { "amazon", "microwakeword", "homeassistant" };
    char ids[PS_MAX][PS_ID_MAX]; int n = plugin_wake_engines(ids, PS_MAX, fresh), have = 0;
    wake_eng_n = 0;
    for (int i = 0; i < 3; i++) snprintf(wake_eng_name[wake_eng_n++], sizeof wake_eng_name[0], "%s", fixed[i]);
    for (int i = 0; i < n; i++) { snprintf(wake_eng_name[wake_eng_n++], sizeof wake_eng_name[0], "plugin:%s", ids[i]); have |= !strcmp(ids[i], wake_plug); }
    if (wake_plug[0] && !have) snprintf(wake_eng_name[wake_eng_n++], sizeof wake_eng_name[0], "plugin:%s", wake_plug);
    for (int i = 0; i < wake_eng_n; i++) wake_eng_names[i] = wake_eng_name[i];
}
static void wake_engines_scan(void) { wake_engines_scan_from(0); }
/* (the plugin installed a moment ago: /api/plugins says "accepted" once ps_stage_install wrote it, and the page chose
 * it at once; the list here came from the broker's word after the plugin's start, 3 to 6 ms later under eight
 * places, and the choice was "not a value it takes" in 3 of 42 runs under load; P4 of a review of 7be9343) */
void core_wake_engines_fresh(void) { wake_engines_scan_from(1); }

int core_wake_engines(const char *const **names)
{
    if (!wake_eng_n) wake_engines_scan();
    *names = wake_eng_names;
    return wake_eng_n;
}

static int wake_plug_index(void)       /* lock held: the chosen plugin's place among the setting's values */
{
    char name[8 + PS_ID_MAX]; snprintf(name, sizeof name, "plugin:%s", wake_plug);
    if (!wake_eng_n) wake_engines_scan();
    for (int i = WAKE_PLUGIN; i < wake_eng_n; i++) if (!strcmp(wake_eng_names[i], name)) return i;
    return WAKE_PLUGIN;
}

/* the plugin the owner chose as the wake word engine, whether or not it listens: 1 and its id; 0 when the engine is
 * hassmic's own, Amazon's or Home Assistant's.  Any thread, no lock held */
int core_wake_plugin(char *id, size_t cap)
{
    pthread_mutex_lock(&core_lock);
    int r = local_engine_needed() && wake_engine == WAKE_PLUGIN && wake_plug[0];
    snprintf(id, cap, "%s", r ? wake_plug : "");
    pthread_mutex_unlock(&core_lock);
    return r;
}

int core_ha_keyed(void)
{
    pthread_mutex_lock(&core_lock); int r = proto->keyed ? proto->keyed() : -1; pthread_mutex_unlock(&core_lock);
    return r;
}

int core_ha_key_refused(void)
{
    pthread_mutex_lock(&core_lock); int r = proto->key_refused ? proto->key_refused() : 0; pthread_mutex_unlock(&core_lock);
    return r;
}

int core_wake_problem(char *why, size_t cap)
{
    pthread_mutex_lock(&core_lock); int r = core_wake_problem_held(why, cap); pthread_mutex_unlock(&core_lock);
    return r;
}

int core_wake_problem_held(char *why, size_t cap)
{
    char id[PS_ID_MAX], w[160], none[1]; int st;
    if (!why) { why = none; cap = sizeof none; }
    if (cap) why[0] = 0;
    snprintf(id, sizeof id, "%s", local_engine_needed() && wake_next < 0 && wake_engine == WAKE_PLUGIN ? wake_plug : "");
    if (!id[0]) return 0;
    st = plugin_wake_state(id);
    if (st == PLUGIN_WAKE_UP && plugin_wake_listening(id)) return 0;
    plugin_wake_why(id, w, sizeof w);
    if (st == PLUGIN_WAKE_MISSING) { snprintf(why, cap, "The wake word engine is the plugin %s, and %s. Amazon's wake word listens until the plugin is here.", id, w); return 1; }
    /* Withdrawn by the plugin index: down as any other (its words stay listed, never Amazon's: the maintainer's rule,
     * 4.13), but it will not run again by itself, so the words say what the owner can do: another engine, or run it
     * anyway (its card, with the action button).  They said "until it runs again" (a review, 2026-11-21) */
    { char r[160];
      if (plugin_withdrawn_now(id, r, sizeof r)) {
          snprintf(why, cap, "The wake word engine is the plugin %s, and the plugin index withdrew it (%s). No wake word is heard while it is: choose another wake word engine, or run it anyway on its card on the Plugins page, with the action button. The action button works meanwhile.", id, r);
          return 2;
      } }
    /* a community plugin, and the owner switched those off (2.7): down too, and it is the owner's switch that brings
     * it back, so the words say which */
    { int off = plugin_community_off_now(id);
      /* (2: a file's, installed from a file or with a listing that no longer holds under this build's index keys,
       * 5.2: there the index's listing of that version, which a look at the index takes, is the other way back) */
      if (off == 1) { snprintf(why, cap, "The wake word engine is the plugin %s, which is a community plugin, and community plugins are switched off on this Echo. No wake word is heard while they are: switch them on on the Plugins page, or choose another wake word engine. The action button works meanwhile.", id); return 2; }
      if (off) { snprintf(why, cap, "The wake word engine is the plugin %s, which is from a file, not listed by the plugin index, and community plugins are switched off on this Echo. No wake word is heard while they are: open the Plugins page (where the plugin index lists this version, this Echo takes its listing), switch community plugins on there, or choose another wake word engine. The action button works meanwhile.", id); return 2; } }
    snprintf(why, cap, "The wake word engine is the plugin %s, and %s. No wake word is heard until it runs again; the action button works.", id, w[0] ? w : "its wake word is not loaded");
    return 2;
}

/* Any thread, no lock held (plugin.c): a plugin was installed or removed, or the one that is the engine came up, went
 * down or has other words.  The list is told to Home Assistant anew only when it is another one; the words are loaded
 * when the plugin came up (wake_switch).  Its slots' answers come here too (WAKE_READY): nothing to load then, or
 * every answer would ask again */
void core_wake_plugin_changed(const char *id)
{
    char before[MAX_WAKE_WORDS][64]; int nb, listed, up, same;
    /* main() lists and loads the wake words without the lock, before any other thread of the core's runs; the
     * broker's thread is there already and hears of the plugin's start.  What it would say, main() asks itself
     * once it is done */
    if (!atomic_load(&wake_set_up)) return;
    pthread_mutex_lock(&core_lock);
    wake_engines_scan();
    if (local_engine_needed() && wake_engine == WAKE_PLUGIN && !strcmp(id, wake_plug)) {
        char act[WAKE_SLOTS][64]; int na = n_wake_words ? n_act : 0;
        nb = n_wake_words; listed = wake_listed; up = wake_plug_up;
        for (int i = 0; i < nb; i++) snprintf(before[i], sizeof before[0], "%s|%s", wake_words[i].id, wake_words[i].name);
        for (int i = 0; i < na; i++) snprintf(act[i], sizeof act[0], "%s", wake_words[wake_act[i]].id);
        wake_words_scan();
        /* The words that listen stay the ones that did: without a pick saved (nobody chose yet) the scan takes the
         * list's first, and a model the owner adds that sorts ahead of it would have become the wake word */
        int moved = 0;
        if (wake_listed == listed && na) {
            int a[WAKE_SLOTS], k = 0, kept, in_scan = 1; FILE *f; char saved[64];
            for (int i = 0; i < na; i++) { int w = wake_word_find(act[i]); if (w >= 0) a[k++] = w; }
            kept = k;
            /* ... and a slot that stayed empty takes a word of the saved pick that the plugin lists only now (it checks
             * its models one at a time, and lists each as it is checked: the copies of the alias era's models at the
             * first start, a model kept while it was down).  The owner picked it; only the list was late.  Kept to
             * the words that listened, the second slot stayed empty until a restart while Home Assistant showed the
             * pick (a review of 913ec8d).  Nothing but the pick fills it: a word the owner adds is no wake word */
            if (k && k < WAKE_SLOTS && wake_listed == WAKE_PLUGIN && (f = fopen(wake_word_path(), "r"))) {
                for (int s = 0; s < WAKE_SLOTS && k < WAKE_SLOTS && fscanf(f, "%63s", saved) == 1; s++) {
                    int w = wake_word_find(saved), have = 0;
                    for (int j = 0; j < k; j++) have |= a[j] == w;
                    if (w >= 0 && !have) a[k++] = w;
                }
                fclose(f);
            }
            /* (filled, the pick whole: in its own order, which is the scan's) */
            for (int i = 0; i < k && in_scan; i++) { in_scan = 0; for (int j = 0; j < n_act; j++) in_scan |= a[i] == wake_act[j]; }
            if (k && !(k > kept && k == n_act && in_scan) && (k != n_act || memcmp(a, wake_act, sizeof a[0] * (size_t)k))) { memcpy(wake_act, a, sizeof a[0] * (size_t)k); n_act = k; }
            moved = n_act != na;                /* (the same list, a slot more: the capture thread opens it) */
        }
        same = nb == n_wake_words && listed == wake_listed;
        for (int i = 0; same && i < nb; i++) { char now[130]; snprintf(now, sizeof now, "%s|%s", wake_words[i].id, wake_words[i].name); same = !strncmp(now, before[i], sizeof before[0] - 1); }
        if (!same) wake_list_changed();
        else if ((wake_plug_up && !up) || moved) atomic_store(&wake_switch, 1);
    }
    core_settings_changed();                    /* the page and the "Wake word engine" problem sensor */
    pthread_mutex_unlock(&core_lock);
}

/* Lock held. Switch the on-device detector and queue its model load. The caller handles wake mode and persistence. */
static void wake_engine_apply(int set)
{
    if (set >= WAKE_PLUGIN) {           /* its words come when it is up (core_wake_plugin_changed) */
        wake_engine = WAKE_PLUGIN; snprintf(wake_plug, sizeof wake_plug, "%s", wake_eng_names[set] + 7);
        plugin_wake_begin(wake_plug, 0);
    } else { wake_engine = set == WAKE_MWW ? WAKE_MWW : WAKE_AMAZON; wake_plug[0] = 0; plugin_wake_engine(""); }
    fprintf(stderr, "wake word: engine now %s\n", wake_engine == WAKE_MWW ? "microWakeWord" : wake_engine == WAKE_PLUGIN ? wake_eng_names[set] : "Amazon's");
    wake_engines_scan();
    wake_words_scan();
    wake_list_changed();
}

int core_wake_engine(int set)
{
    static struct mww_info one;
    int cur = wake_next >= 0 ? wake_next : !core_local_wake ? WAKE_HA : wake_engine == WAKE_PLUGIN ? wake_plug_index() : wake_engine;
    if (set < 0 || set == cur) return cur;
    if (!wake_eng_n) wake_engines_scan();
    if (set >= wake_eng_n) return cur;
    wake_refused = "";
    if (wake_cmdline && (!core_local_wake || set == WAKE_HA)) {
        static char why[120];
        snprintf(why, sizeof why, "hassmic.conf starts the satellite with %s: take that out of ARGS first", wake_cmdline);
        wake_refused = why;
        fprintf(stderr, "wake word: %s\n", wake_refused); return cur;
    }
    /* 3.3's partner, the second of the two refused: a wake word plugin nobody vouches for does not become the engine
     * while a plugin that hears every request is switched on (plugin_store.c ps_engine_refused) */
    if (set >= WAKE_PLUGIN) {
        static char why[400];
        if (ps_engine_refused(wake_eng_names[set] + 7, why, sizeof why)) { wake_refused = why; fprintf(stderr, "wake word: %s\n", why); return cur; }
    }
    if (set == WAKE_MWW && !mww_list(&one, 1)) {
        wake_refused = "no microWakeWord model on this Echo yet: add one first";
        fprintf(stderr, "wake word: no microWakeWord model yet, the engine stays\n"); return cur;
    }
    if (set == WAKE_HA || !core_local_wake || wake_next >= 0) {     /* (a restart already asked for: another one) */
        wake_next = set;
        settings_save();                                    /* before root can act on the restart */
        if (write_state("restart", "wake word engine\n")) { wake_next = -1; settings_save(); wake_refused = "cannot ask for the restart"; return cur; }
        fprintf(stderr, "wake word: engine %s from the next start, restart asked\n", set == WAKE_HA ? "Home Assistant's" : set == WAKE_MWW ? "microWakeWord" : set >= WAKE_PLUGIN ? wake_eng_names[set] : "Amazon's");
        return set;
    }
    wake_engine_apply(set);
    return wake_engine == WAKE_PLUGIN ? wake_plug_index() : wake_engine;
}

void core_wake_engine_selected(void) { wake_local_over_remote = 0; }

int core_wake_model_engine(void)
{
    /* With local Wyoming and remote ESPHome, the model page manages the on-device engine. */
    if (!core_local_wake && local_engine_needed()) return wake_listed;
    return core_wake_engine(-1);
}

int core_wake_switch(const char *engine, char (*ids)[64], int n, char *err, size_t cap)
{
    char text[200] = "", file[8 + PS_ID_MAX + 16]; size_t k = 0;
    if (n < 1 || n > WAKE_SLOTS) { snprintf(err, cap, "one or two wake words"); return -1; }
    for (int i = 0; i < n; i++) k += (size_t)snprintf(text + k, sizeof text - k, "%s\n", ids[i]);
    if (!strncmp(engine, "plugin:", 7) && ps_id_ok(engine + 7)) snprintf(file, sizeof file, "wake_word-%s", engine + 7);
    else if (!strcmp(engine, "microwakeword")) snprintf(file, sizeof file, "mww_word");
    else { snprintf(err, cap, "not an engine with words of its own: %s", engine); return -1; }
    /* the pick first: the switch's scan reads it (wake_words_scan), and a plugin's words that it lists then are
     * the ones that listen from the start */
    if (write_state(file, text)) { snprintf(err, cap, "cannot write state/%s", file); return -1; }
    if (settings_set("wake_engine", engine, err, cap)) return -1;
    /* (the engine it was already: no scan read the pick, so the words are set here; listed by then or not at all) */
    { int a[WAKE_SLOTS], m = 0; for (int i = 0; i < n; i++) { int w = wake_word_find(ids[i]); if (w >= 0) a[m++] = w; }
      if (m && wake_listed != WAKE_AMAZON) core_wake_set(a, m); }
    return 0;
}

void core_wake_models_changed(void)
{
    pthread_mutex_lock(&core_lock);
    if (wake_engine == WAKE_MWW) {
        char active[64]; snprintf(active, sizeof active, "%s", n_wake_words ? wake_words[wake_act[0]].id : "");
        wake_words_scan();                                   /* (a second one that went is no longer read back) */
        if (wake_engine != WAKE_MWW) settings_save();       /* the last one went: Amazon's again, also after a restart */
        else if (strcmp(active, wake_words[wake_act[0]].id)) log_private("wake word: %s gone, now %s", active, wake_words[wake_act[0]].id);
        wake_list_changed();                                 /* also when only the active one's cutoff changed: reloaded */
        core_settings_changed();
    }
    pthread_mutex_unlock(&core_lock);
}

static void wake_save(void)
{
    FILE *f = fopen(wake_word_path(), "w");
    if (!f) { fprintf(stderr, "wake word: cannot write %s\n", wake_word_path()); return; }
    for (int i = 0; i < n_act; i++) fprintf(f, "%s\n", wake_words[wake_act[i]].id);
    fclose(f);
}

int core_wake_set(const int *list, int n)
{
    int a[WAKE_SLOTS], k = 0;
    for (int i = 0; i < n && k < WAKE_SLOTS; i++) {
        int dup = list[i] < 0 || list[i] >= n_wake_words;
        for (int j = 0; j < k; j++) dup |= a[j] == list[i];
        if (!dup) a[k++] = list[i];
    }
    if (!k) return -1;
    /* Home Assistant sends the ids in the order its selects were last set, not by select: the first stays first */
    for (int i = 1; i < k; i++) if (a[i] == wake_act[0]) { a[i] = a[0]; a[0] = wake_act[0]; }
    if (k == n_act && !memcmp(a, wake_act, sizeof a[0] * (size_t)k)) return 0;
    memcpy(wake_act, a, sizeof a[0] * (size_t)k); n_act = k;
    wake_phrase[0] = 0;
    wake_save();
    log_marked_f(wake_mark(), "wake word: \"%s\"%s%s%s", wake_words[a[0]].name, k > 1 ? " and \"" : "", k > 1 ? wake_words[a[1]].name : "", k > 1 ? "\"" : "");
    atomic_store(&wake_switch, 1);
    return 0;
}

int core_wake_word(int set)
{
    if (set >= 0 && set < n_wake_words && (set != wake_act[0] || n_act > 1)) core_wake_set(&set, 1);
    return wake_act[0];
}

int core_wake_active(int *list)
{
    for (int i = 0; i < n_act; i++) list[i] = wake_act[i];
    return n_act;
}

int core_wake_max(void) { return n_wake_words < WAKE_SLOTS ? n_wake_words : WAKE_SLOTS; }

const char *core_wake_phrase(void)
{
    return wake_phrase[0] ? wake_phrase : n_wake_words ? wake_words[wake_act[0]].name : "";
}

/* Lock held: the run's wake word as said, for arbitration: its name without the language and region it gets only when
 * this Echo has another set of that name.  With the name, Echos with different sets installed never competed:
 * 2026-10-12, the Echo 2 (only echo-de-DE) claimed "Echo", the Dot 2 (echo-de-DE and echo-en-US) "Echo (de-DE)", each
 * passed over the other's claim and both answered the same "Echo" */
static void wake_phrase_bare(const char *p, char *out, size_t cap)
{
    for (int i = 0; i < n_wake_words; i++)
        if (!strcmp(wake_words[i].name, p)) { snprintf(out, cap, "%.*s", (int)wake_bare_len[i], p); return; }
    snprintf(out, cap, "%s", p);
}

static long long wake_cut_ms;    /* when the wake word last cut a reply or an alarm: a "stop" right behind it belongs to that */
static long long last_wake_ms;   /* Amazon's models know "stop" only in the ~2 s after the wake word (op.cfg.json: awake state) */
static int quiet_abort;
static int run_wake;             /* under lock: the wake word started this run (ours or Home Assistant's), not the button or a follow-up */
static uint64_t run_end;         /* under lock: where this run's own wake word ended (pipeline_start's from), for its clip's outcome; 0: none */
/* under lock: what started this run (PLUGIN_REQ_*; 0: -w remote's stream before Home Assistant's wake word).  Only
 * PLUGIN_REQ_WAKE_WORD with core_local_wake is this Echo's own engine hearing the word, from idle or cutting a reply
 * (barge_src: the run after the cut is that word's, its replay from the word's end): a start Home Assistant cannot
 * ask for (start_conversation, continue_conversation, its own wake word all are), which a spoken "answer" for a call
 * only the Echo may answer needs (core_transcript, answer_voice).  It can still make one: the engine hears any sound,
 * a reply or media Home Assistant plays here too (the echo canceller takes most of that out, not all), which
 * docs/SECURITY.md says */
static int run_source;
/* under lock: setting answer_by_voice (off): "<wake word>, answer" answers a ringing Drop In or plugin's call too */
static int answer_voice;
/* Lock held.  heard_ms: when the engine last reported the wake word (on_wake; SIGUSR1 on the PC), stop_ms its last
 * "stop": a "stop" after heard_ms is that wake word's.  stop_cut: that "stop" ended what its wake word had cut (a
 * ring, a call, a reply, a THINKING run).  stop_ends: setting stop_ends_listening (stop_word) */
static long long heard_ms, stop_ms;
static int stop_cut, stop_ends;

static atomic_int afe_asked;                        /* a score read set the front end's utterance state */
static atomic_int afe_busy;                         /* a score read is in flight */

/* lock held.  Tells Amazon's front end that a command is being spoken, as stock does after the wake word.  While its
 * "utterance" flag is set (libasp.so, FINDINGS.md "Listening mode") the echo canceller (AEC_V2) and the interference
 * canceller (ARA_V2) stop adapting and the beam merger keeps its beam group; without it they adapt to the talker and take
 * the voice for interference after ~1.5 s: in micAsr a quiet sentence then sinks to 0-3 dB over the floor while micRaw
 * still has it at 8-10 dB (6 captures, 2026-09-30); with it micAsr stays within 1 dB of micRaw for a 4 s sentence.
 * Stock PuffinApp sets the flag by reading LASP_CMD_REQUEST_ARBITRATION_JSON and clears it with
 * LASP_CMD_NOTIFY_ASR_STREAM_STOPPED; those also start and stop the front end's diagnostics with their metrics, so this
 * uses the plain switch.  No timeout in the front end, and the mixer keeps the state: cleared at start in case hassmic
 * died while listening.  With the wake word at the server (-w remote) the mic streams all the time, and the cancellers
 * must keep adapting while nobody talks: set only from Home Assistant's "wake word heard" (core_remote_wake) to the end
 * of the command, as stock does around its own wake word. */
static int listen_pipe, listen_call;                /* lock held: a command is spoken; a call's side here talks (core_call_listen) */
static void listening_apply(void)
{
    static int is = -1;
    int on = listen_pipe || listen_call;
    if (on == is) return;
    is = on;
    afe_listening(on);
}
static void listening(int on) { listen_pipe = on; listening_apply(); }

/* Lock held.  Silence ahead of every request Home Assistant starts at speech to text (issue #80; PR #71 had it as a
 * setting).  Its VAD is a new one per run (assist_pipeline's MicroVadSpeexEnhancer; pymicro-vad 1.0.1 in HA 2026.10.1):
 * -1 for the first 76 chunks of 10 ms, which the segmenter counts as silence, and speech starts it after 0.3 s over 0.2.
 * Our stream opens on the command (the ring's replay from the word's tail), so a short one fell into that blindness:
 * espeak's "on" (0.2 s, -26 dBFS in a -55 dBFS room) started it only with 160 ms or more in front, and a Dot 2 user's
 * "Alexa lights off" waited for the 15 s timeout (home-assistant/core#175735 has the same with ESPHome satellites:
 * 800 ms of silence cured it).  Some speech to text wants a lead-in too: Parakeet TDT v2 gave "" for two of that user's
 * requests, "The lights on." for the same audio with 50-300 ms of silence in front.  The button and follow-ups start
 * runs as cold, so all of them; not the wake word at the server, whose run streams all the time.  800 ms (the VAD's
 * 760 and a little), sent at once: nothing waits for it, and STT gets 0.8 s more to listen to */
#define LEAD_IN_MS 800

/* Lock held.  A request's copy for plugins (plugin.h; docs/plugins.md 3.6, 4.12): a plugin with request.audio gets the
 * blocks Home Assistant gets, byte for byte and in order, from where listening mode opens for a request to where the
 * microphone goes off.  req_open is that span: set where listening mode is set for a request (pipeline_start, and with
 * -w remote core_remote_wake: the stream beside a reply and before the wake word is never a request's), cleared in
 * mic_stopped as listening mode is.  req_why: why the open one ends, the first word of whoever ends it
 * (req_ending); none said: Home Assistant ended it (its VAD's end, its run's end).  The copy is taken in mic_out, the
 * one place request audio reaches the protocol (lead_in's zeros, send_out's blocks), after the protocol has it: one
 * send per listening plugin that never waits (plugin.c) */
static int req_open, req_why;
static int barge_src;                               /* lock held: what the run after a cut reply is (core_pipeline_finish) */
/* Lock held: protocol transitions decide whether an on-device detection is wanted for voice. */
static int voice_local_wake(void) { return voice == &proto_wyoming ? core_wyoming_local_wake() : core_local_wake; }
static uint64_t voice_capture_from;                 /* lock held: earliest sample the current owner can use */
static atomic_uint voice_epoch;                     /* capture reads that overlap a handoff or mute change */
static atomic_uint capture_mute_epoch;              /* The low bit holds mute. Each effective edge changes the epoch. */
static atomic_uint stopchk_gen;
static int wake_slot_heard = -1;                     /* lock held: only this owner's last wake can qualify a vendor STOP */
static int det_pending;                             /* lock held: the capture thread has a detection to score */
static long long score_due, arb_due;                /* lock held: the pin lasts through the score and round */
static struct wake_detection pending_wake, round_wake;

static int local_wake_pending(void) { return det_pending || score_due || arb_due; }
static int wake_request_pending(void) { return local_wake_pending() || (barge_in && barge_src == PLUGIN_REQ_WAKE_WORD); }

static void discard_owner_wake(void)               /* lock held: a forced end or mute may interrupt a round */
{
    det_pending = 0;
    score_due = arb_due = 0;
    wake_ring_clear();
}

static void afe_done(void)                          /* lock held: release a score's utterance state when nobody needs it */
{
    if (listen_pipe || listen_call || local_wake_pending() || atomic_load(&afe_busy)) return;
    if (atomic_exchange(&afe_asked, 0)) afe_stream_stopped();
}

static int local_wake_current(uint64_t end)
{
    /* A soft-muted Echo still handles its own ringing timer locally. Never send or replay that audio. */
    return voice_local_wake() && (!core_muted() || (atomic_load(&alarm_on) && !buttons_muted())) &&
           (!voice_capture_from || end > voice_capture_from);
}

static uint64_t owned_sample(uint64_t at)
{
    return at < voice_capture_from ? voice_capture_from : at;
}

static void reset_voice_capture(void)               /* lock held: a new owner or microphone session */
{
    atomic_fetch_add(&voice_epoch, 1);
    voice_capture_from = cap_clock();
    discard_owner_wake();
    atomic_fetch_add(&stopchk_gen, 1);
    wake_slot_heard = -1;
    wake_phrase[0] = 0;
    last_wake_ms = heard_ms = stop_ms = wake_cut_ms = 0;
    stop_cut = 0;
}

static void req_begin(int source)
{
    /* muted, no microphone audio leaves the Echo (mute_update): no run starts then (pipeline_start, core_remote_wake),
     * and a copy would be one of nothing.  Here too, whatever a caller missed (a review of b294fa0, C1) */
    if (core_muted()) return;
    if (req_open) { req_open = 0; plugin_request_end(PLUGIN_REQEND_CANCELLED); }      /* (none overlaps: never) */
    req_open = 1; req_why = 0;
    plugin_request_start(source, source == PLUGIN_REQ_WAKE_WORD ? run_word.slot : 0, voice_local_wake() ? core_wake_phrase() : "");
}
static void req_ending(int why) { if (req_open && !req_why) req_why = why; }
static void req_end(void)
{
    if (!req_open) return;
    req_open = 0;
    plugin_request_end(req_why ? req_why : PLUGIN_REQEND_HA);
    req_why = 0;
}
/* ESPHome can reconnect or have no voice subscription while Wyoming has the microphone. */
int core_voice_is(const struct proto *owner) { return voice == owner; }
int core_voice_ready(const struct proto *owner) { return core_voice_is(owner) && satellite_running; }
static int voice_linked(void) { return voice == proto ? connected : satellite_running; }
/* ESPHome can reserve the speaker between Wyoming turns without changing the wake
 * engine or the microphone destination. The reservation lasts through Q_STOP. */
static const struct proto *playback_owner(void)
{
    return proto == &proto_esphome && esphome_media_busy() ? proto : voice;
}

int core_wyoming_requested(void) { return wyoming_ready; }

int core_wyoming_idle(void)
{
    /* Remote wake needs capture back as soon as mute ends, even during a long media stream. */
    return core_voice_ready(&proto_wyoming) && voice_local_wake() && state == IDLE && !core_streaming() &&
           !local_wake_pending() && !barge_in && !wyoming_reply_active() && !wyoming_discarding();
}

static int voice_duplex(void) { return voice == &proto_wyoming && duplex; }
/* A remote wake can put the next request in LISTENING or THINKING while the reply still plays. */
static int duplex_playing(void) { return voice_duplex() && wyoming_reply_active(); }
static int reply_playing(void) { return state == SPEAKING || duplex_playing(); }

static void pause_told(void);
static void mic_put(const void *pcm, size_t len)
{
    voice->audio(pcm, len);
    if (req_open) plugin_request_audio(pcm, len);
}
static void lead_in(void)
{
    static const int16_t zero[1024];
    for (int left = LEAD_IN_MS * CAP_RATE / 1000; left > 0; left -= 1024)
        mic_put(zero, (size_t)(left < 1024 ? left : 1024) * sizeof zero[0]);
}

static void mic_out(const void *pcm, size_t len)    /* lock held: keep verified wake audio continuous */
{
    if (pausemove_active(&pause_mv)) {
        pausemove_put(&pause_mv, pcm, len / 2);
        pause_told();
        return;
    }
    mic_put(pcm, len);
}

static int run_over;                                /* lock held: Home Assistant ended the run whose reply is still being spoken */
static void mic_stopped(void);
static int wake_wait;                               /* lock held: the run now open only listens for the wake word during a reply */
static int wake_fails;                              /* lock held: wake word runs Home Assistant failed during this reply */
static int follow_up;                               /* lock held: the pipeline now starting is a follow-up to a question */
static void whisper_run(void);
/* -w remote: a run Home Assistant ends with an error before any wake word was heard (its wake word engine gone, the
 * pipeline refused) is asked for again after a wait, 1 s doubling to 30 s, back to none once a run ends otherwise, back
 * to 1 s once one fails after running half a minute (core_error).  Without it every such run ended at once and the Echo
 * asked again at once: an Echo Dot 2 asked 5289 times in 170 s, up to 510 a second, each with the error ring, while
 * the openWakeWord app restarted, until Home Assistant's supervisor restarted its core (2026-11-16, PR #195) */
static int retry_first = 1000, retry_max = 30000;   /* HASSMIC_REMOTE_RETRY=<first ms>:<max ms> for tests */
static int retry_ms;                                /* lock held: the last wait after such a failure, 0: none */
static long long run_began;                         /* lock held: mono_ms of the last pipeline_start */
static atomic_llong retry_at;                       /* mono_ms the next run is due, 0: none waits (volume_led_thread) */

#define RING_SAMPLES (CAP_RATE * 8)
static int prepare_capture(const struct wake_detection *wake, int source, int wanted)  /* lock held */
{
    if (wanted) {
        /* Include up to 100 ms before the word and round to HA's whole 10 ms chunks.
         * Never borrow audio from before this owner's capture boundary or from a muted interval. */
        uint64_t clock = cap_clock();
        uint64_t floor = owned_sample(clock > RING_SAMPLES ? clock - RING_SAMPLES : 0);
        tx_pos = wake->begin > CAP_RATE / 10 ? wake->begin - CAP_RATE / 10 : 0;
        if (tx_pos < floor) tx_pos = floor;
        if (wake->end > tx_pos) {
            size_t rem = (wake->end - tx_pos) % (CAP_RATE / 100);
            if (rem && tx_pos - floor >= CAP_RATE / 100 - rem) tx_pos -= CAP_RATE / 100 - rem;
            else tx_pos += rem;
        }
    }
    if (wanted && (wake->end <= tx_pos || wake->begin >= wake->end || !wake->word.id[0])) {
        fprintf(stderr, "wake: no audio available for Home Assistant's wake word check\n");
        wake_sound_drop();
        return 0;
    }
    wake_auto_armed = wake_auto_next;
    wake_auto_next = 0; wake_auto.state = WAKEAUTO_OFF;
    atomic_fetch_and(&sounds_pending, ~AUTO_WAKE_SOUND);
    mic_fresh = 1;
    run_word = wake ? *wake : (struct wake_detection){0};
    replay_from = run_word.end;
    if (wake) snprintf(wake_phrase, sizeof wake_phrase, "%s", wake->word.phrase);
    tx_on = 0; warm_pos = warm_end = 0; tx_behind_ms = 0; tx_far_said = 0;
    /* the word too: the setting, or Home Assistant asked for it (ESPHome's WAKE_WORD_AUDIO: its wake word check).  Its
     * length goes in the start only when asked: aioesphomeapi hands it on only to a subscriber with that flag, and
     * the setting alone streams as it always did (the lead-in first, the word in the transcript) */
    replay_whole = wanted || (wake_in_request && run_word.begin < run_word.end);
    run_end = run_word.end;
    pausemove_stop(&pause_mv);
    pause_armed = replay_whole && !wanted && !pause_off;
    pause_word_db = run_word.db;
    pause_said = 0;
    talker_from = 0;
    /* until the first audio (send_mic: up to 0.5 s while the word's tail is looked for), not the last request's: its
     * end ended this one before any audio went out (heard_end in the capture thread) */
    micend_start(&mic_end, MICEND_OFF, 0, 0, NULL);
    run_wake = replay_from != 0;
    run_source = source;
    whisper_run();
    return 1;
}

/* wake: the local detection, if any. source: what starts it (PLUGIN_REQ_*), for a
 * plugin's copy; 0: the stream of -w remote, which no wake word has made a request yet */
static void pipeline_start(const struct wake_detection *wake, int source)
{
    /* Muted (the latch or the soft one), no microphone audio leaves the Echo, to Home Assistant or a plugin: no run
     * starts, whoever asks (the wake word and the button never come here then; a follow-up, a barge-in queued before
     * the mute and -w remote's stream are held back where they are asked for, this is the last word).  Until a review
     * of b294fa0 (C1, C2) a follow-up Home Assistant asked for before a mute (continue_conversation, start_conversation
     * after an announcement) opened the microphone on a muted Echo, and -w remote streamed through the mute */
    if (core_muted()) { wake_auto_next = 0; fprintf(stderr, "muted: no run starts\n"); return; }
    int told = wake && voice->start_wake && voice->wake_audio_wanted && voice->wake_audio_wanted();
    if (!prepare_capture(wake, source, told)) return;
    if (voice != proto) esphome_abort_unbegun_media(0);
    duplex_paused = 0;
    run_over = 0; wake_wait = 0; run_began = mono_ms();
    atomic_store(&retry_at, 0);                 /* a run asked for by another way (the button, unmute, the link): the wait is over */
    quiet_abort = 0;
    const struct proto *owner = voice;
    /* Home Assistant's wake word check (issue #393): it asks for the word only where its Voice Support app verifies
     * every active wake word (esphome/assist_satellite.py _wake_word_audio_wanted), and the app answers with where the
     * word ends, which Home Assistant then skips in place of the length told ("the verified boundary replaces the
     * satellite detection time", voice_support/client.py).  The app also picks one satellite among those that heard
     * the word, about 0.5 s after the first one's run began: the start held for the word's end (the aligner's 0.5 s
     * window after it, ~0.6 s on a Dot 3) came after that, and an Echo next to the talker lost every time to a Voice
     * PE in the next room ("answered_elsewhere").  So the run starts at once, its length the audio up to the engine's
     * detection (what an ESPHome device tells, the field's meaning), the stream whole from 100 ms ahead of the word,
     * without the lead-in: inside the word (the engine's end lies 250 ms before to 450 ms after the word's, wakealign.h)
     * 800 ms of silence would cut it in two for the app's check, and while the app listens it alone says where the
     * command ends, not Home Assistant's VAD the lead-in was for (issue #80).  Without the app's answer (gone, 2 s
     * without a verdict) Home Assistant skips the length told: speech to text may hear the word's last sound */
    if (told) {
        replay_from = 0; tx_on = 1;
        talker_from = wake->end;
        size_t word = (size_t)(talker_from - tx_pos);
        LOGT(LOG_REQUESTS, "wake: Home Assistant told the first %zu ms are the wake word, up to its detection\n", word * 1000 / CAP_RATE);
        owner->start_wake((unsigned)(word * 2), wake->word.phrase, wake->word.id);
    } else owner->start();
    if (!satellite_running || voice != owner) return;
    atomic_store(&streaming, 1);
    int listen_now = voice_local_wake() || follow_up;   /* remote wake: a follow-up has no wake word to wait for */
    if (listen_now) req_begin(source ? source : PLUGIN_REQ_FOLLOW_UP);     /* (before the lead-in: it is the request's) */
    else plugin_request_none();                          /* (its texts are no request's until its wake word) */
    if (listen_now && !told) lead_in();        /* ahead of the capture thread's first block: it needs the lock */
    listening(listen_now);
    if (listen_now) core_set_state(LISTENING);
}

/* Lock held. Reopen the microphone in the client's existing duplex session. */
static void resume_duplex_capture(const struct wake_detection *wake)
{
    duplex_paused = 0;
    if (!prepare_capture(wake, PLUGIN_REQ_WAKE_WORD, 0)) return;
    atomic_store(&streaming, 1);
    req_begin(run_source);
    listening(1);
}

/* Home Assistant's "Wake word" event entity (issue #48), listed while the feature is on (proto_esphome.c): every wake
 * word this Echo took, its near misses, the ones another device answered and the ones nothing was said after, so an
 * automation can count wakes per room and spot false ones (a "detected" followed by "no_speech", or by "rejected": Home
 * Assistant's own wake word check (2026.12, WAKE_WORD_AUDIO) did not hear the word in its audio).  Types stay as they
 * are: automations use them, a new kind is a new type.  None while muted: the Echo does not act on the wake word then */
const char *const core_wake_events[] = { "detected", "near_miss", "answered_elsewhere", "no_speech", "rejected" };
const int core_wake_nevents = sizeof core_wake_events / sizeof core_wake_events[0];

static void wake_told(const char *event)       /* lock held */
{
    if (connected && proto->wake && !core_muted()) proto->wake(event);
}

/* lock held.  What came of this run's own wake word: the event, and onto that word's clip (wakeclip.h; no flash) */
static void wake_told_run(const char *event)
{
    wakeclip_outcome(run_end, event);
    wake_told(event);
}

void core_wake_clip_outcome(const char *event) { wakeclip_outcome(run_end, event); }      /* lock held */

static void cut_reply(void)        /* lock held */
{
    core_tts_flush();
    const struct proto *owner = playback_owner();
    if (owner->reply_cut) owner->reply_cut();
}

/* lock held.  Home Assistant heard the wake word in the stream (-w remote, wake word engine "homeassistant"): what the
 * Echo does on a wake word of its own, the sound, the ring and the front end's utterance state */
int core_remote_wake(void)
{
    /* muted: no stream goes to Home Assistant (mute_update), so none of its detections is ours to act on; one in
     * flight as the mute came starts nothing, no copy for a plugin either (a review of b294fa0, C2) */
    if (voice_local_wake() || !core_streaming() || core_muted()) return 0;
    int quiet = 0;
    /* A listener started beside playback can hear the next word while a failed
     * stream's final fetch is still waiting for its first audio. */
    if (wake_wait || state == SPEAKING) {
        wake_wait = 0;
        barge_in = 0; barge_src = 0;
    }
    if (state == SPEAKING) {
        /* The detected wake word opens the next request. The clips already started belong to the previous reply. */
        if (voice == &proto_wyoming) wyoming_cut_reply();
        if (voice_duplex() && !atomic_load(&flush_playback)) {
            /* The duplex client has the microphone through playback and can cut its own reply. */
            fprintf(stderr, "Home Assistant's wake word during the reply: left to the client (-D)\n");
            quiet = 1;
        } else {
            /* Start listening now so STT_START, VAD end and RUN_END can reach the request before the cut's Q_STOP. */
            fprintf(stderr, "barge-in\n");
            wake_cut_ms = mono_ms();
            cut_reply();
        }
    }
    run_wake = 1; run_end = 0;                          /* (Home Assistant's word: no clip of ours) */
    run_source = PLUGIN_REQ_HA_WAKE;
    wake_told("detected");
    if (!quiet && use_earcon != WAKE_SOUND_AUTO) sound_request(SND_WAKE);
    else if (!quiet && !no_earcons) {
        /* the stream runs already and has no ring to look back into: the wait starts now, Home Assistant's word some
         * way behind (its detection's own delay), so a command said straight on is in it from the start.  The word's
         * tail may be in it too (a detection quicker than the reverb): passed over as after a local word.  A command
         * already under way counts from its next syllable (a rise), or from 400 ms on: one that ends within that
         * without another syllable gets the sound after it (wakeauto.c: as one glued to a local word) */
        wakeauto_start(&wake_auto, micgain_talker_db(&mic_gain), mic_gain.noise_db, 0, 0, WAKEAUTO_WAIT_MS, NULL);
        LOGT(LOG_REQUESTS, "wake sound: after a pause only\n");
    }
    req_begin(PLUGIN_REQ_HA_WAKE);          /* a plugin's copy from here: what streamed before was no request (3.6) */
    listening(1);
    core_set_state(LISTENING);
    return 1;
}

/* Lock held.  Wake word at Home Assistant: once its run is over and the reply plays, a new run (wake word stage) listens
 * to the mic, so the wake word cuts the reply as it does with a local one (core_remote_wake).  Not before the run is
 * over: Home Assistant cancels the running pipeline when another starts, and would cut a reply still being generated.
 * The reply is in the mic too: the front end's echo canceller is what keeps it out of Home Assistant's detection.
 * Not while the reply is being cut already (the button, Home Assistant's media stop): its Q_STOP would end the run again.
 * After 3 failed in one reply, none: a Home Assistant that fails each at once (its wake word engine gone) would have
 * them start and fail at network speed for as long as the reply plays; the button still cuts it */
#define WAKE_FAILS_MAX 3
static void wake_listen(void)
{
    if (voice_local_wake() || !run_over || state != SPEAKING || atomic_load(&streaming) || atomic_load(&flush_playback) ||
        wake_fails >= WAKE_FAILS_MAX || !satellite_running || core_muted()) return;
    pipeline_start(NULL, 0);
    wake_wait = 1;
}

/* Lock held.  A run ended while the reply plays (failed: by an error, or by a RUN_END without a wake word, which Home
 * Assistant has no reason for either).  If it is the one that listened for the wake word (wake_listen), not the reply's:
 * the mic stops going to it, and core_run_over asks for the next.  1: it was that one */
int core_wake_run_ended(int failed)
{
    if (!wake_wait || (state != SPEAKING && state != THINKING)) return 0;
    atomic_store(&streaming, 0); mic_stopped();
    wake_wait = 0;
    if (failed && ++wake_fails == WAKE_FAILS_MAX) fprintf(stderr, "wake word: %d runs failed during the reply, only the button cuts it\n", WAKE_FAILS_MAX);
    return 1;
}

void core_run_over(void)
{
    run_over = 1;
    wake_listen();
}

int core_wake_sound(int set) { if (set >= 0) use_earcon = set > WAKE_SOUND_AUTO ? WAKE_SOUND_AUTO : set; return use_earcon; }
int core_sound_on(int s, int set)
{
    if (set >= 0) sounds_off = set ? sounds_off & ~(1u << s) : sounds_off | 1u << s;
    return !(sounds_off >> s & 1);
}

int core_wake_in_request(int set) { if (set >= 0) wake_in_request = set != 0; return wake_in_request; }
int core_end_of_request(int set) { if (set >= 0 && set < MICEND_MODES) end_mode = set; return end_mode; }
int core_stop_ends_listening(int set) { if (set >= 0) stop_ends = set != 0; return stop_ends; }
int core_answer_by_voice(int set) { if (set >= 0) answer_voice = set != 0; return answer_voice; }

int core_bt_announce(int set) { if (set >= 0) use_bt_announce = set; return use_bt_announce; }

/* Models whose controller does not answer to our bring-up yet (biscuit's MT8163 combo) run with -B: no A2DP sink, no
 * Bluetooth proxy; the stock stack may keep the radio. */
int core_bluetooth(int set) { if (set >= 0) use_bt = set; return use_bt; }

/* Stock Alexa played its Bluetooth chime and said "Now connected to <name>".  Two settings, as two things: the chime is
 * a sound of its own (sound_bluetooth_on/_off, which sound_request honours), the words are "Bluetooth announcements".
 * There is no TTS engine on the image, so the words come from Home Assistant (the protocol asks it) and only while it is
 * connected. */
void core_bt_device(const char *name, int on)
{
    pthread_mutex_lock(&core_lock);
    sound_request(on ? SND_BT_ON : SND_BT_OFF);
    if (use_bt_announce && connected && proto->bt_device) proto->bt_device(name, on);
    pthread_mutex_unlock(&core_lock);
}

/* PC tests: HASSMIC_FAKE_PHONE names a file holding "connect <name>" or "disconnect <name>", the phone a2dp.c would tell
 * of; taken once (the file is removed), at volume_led_thread's pace.  Without it (every Echo) nothing but a pointer test */
static void fake_phone(void)
{
    static const char *path; static int init;
    if (!init) { init = 1; path = getenv("HASSMIC_FAKE_PHONE"); }
    if (!path) return;
    char line[128]; FILE *f = fopen(path, "r");
    if (!f) return;
    int ok = fgets(line, sizeof line, f) != NULL;
    fclose(f); unlink(path);
    line[strcspn(line, "\r\n")] = 0;
    if (ok && !strncmp(line, "connect ", 8)) core_bt_device(line + 8, 1);
    else if (ok && !strncmp(line, "disconnect ", 11)) core_bt_device(line + 11, 0);
}

/* While the Echo is discoverable the ring runs Amazon's blue device search chaser: `scone-setup` (stock's
 * "discovery-in-progress"), frame for frame the same as `btpair-setup` but listed in layer_config_common.json (layer 4,
 * below listening/thinking/talking, so a voice command still shows on top).  It loops until unset. */
void core_bt_pairing(int on)
{
    pthread_mutex_lock(&core_lock);
    led(on ? "-s" : "-u", "scone-setup");
    pthread_mutex_unlock(&core_lock);
}

/* Do not disturb, like stock: announcements from Home Assistant are dropped, while the wake word, replies, timers, music
 * and Bluetooth connection messages carry on.  Switching it on shows Amazon's single purple pulse (do_not_disturb: 2 s
 * fade in and out, layer 2, nothing after its `loop` marker); switching it off shows nothing. */
static atomic_llong dnd_clear_at;

/* Identify (settings page, Home Assistant's button): which of several Echos is this one.  Amazon's rainbow (zzz_rainbow,
 * a loop, the same file on donut, biscuit and radar) for IDENTIFY_MS and stock's setup beacon sound, whatever the wake
 * sound setting says: it was asked for.  Again while it runs: longer, and the sound once more.  Lock held or not. */
#define IDENTIFY_MS 10000
static atomic_llong identify_until;
int esphome_mdns_check(void);
int core_mdns_check(void) { return proto == &proto_esphome ? esphome_mdns_check() : 0; }

int core_ha_peers(uint32_t *addr, int max)
{
    pthread_mutex_lock(&core_lock);
    int n = proto->peers ? proto->peers(addr, max) : 0;
    pthread_mutex_unlock(&core_lock);
    return n;
}

void core_identify(void)
{
    if (!atomic_exchange(&identify_until, mono_ms() + IDENTIFY_MS)) led("-s", "zzz_rainbow");
    sound_queue(SND_IDENTIFY);
    fprintf(stderr, "identify: rainbow for %d s\n", IDENTIFY_MS / 1000);
}

/* The page's "Play" on its Sounds card: once, at the sounds volume, whatever the wake sound setting says: it was asked for */
void core_sound_preview(int s) { if (s >= 0 && s < SND_TIMER) sound_queue((enum sound)s); }

int core_dnd(int set)
{
    if (set >= 0 && set != dnd) {
        dnd = set;
        fprintf(stderr, "do not disturb: %d\n", set);
        if (set && satellite_running) { led("-s", "do_not_disturb"); atomic_store(&dnd_clear_at, mono_ms() + 2500); }   /* quiet when restored at start */
    }
    return dnd;
}

int core_muted(void) { return soft_mute || buttons_muted(); }

/* ---------------------------------------------------------------- calls (call.h: Drop In's, a plugin's)
 * As stock shows a call: the ring's call animations (layer 2, under listening and replies; every model has them) and the
 * comms sounds of the image, whatever the wake sound setting says (a call that opens the microphone is never silent).
 * The front end's listening mode follows who talks (core_call_listen).  Whoever carries the call (call.c's claim), a
 * person here sees, hears and ends it the same way (docs/plugins.md 4.8); Home Assistant's "Drop In" entities are
 * Drop In's alone. */
static atomic_int call_ring = -1;                   /* the earcon thread loops this ringtone (SND_RING_*), -1: none */
static atomic_llong call_ring_at;                   /* ... from then on (mono_ms) */
static atomic_int in_call;                          /* a call's media runs (CALL_LIVE): the capture thread feeds call_mic */
static int call_was;                                /* lock held: the state shown */
/* lock held: the other side as shown.  A plugin's is "<its name>: <who>", 48 + 2 + 64 bytes (plugin.c pc.peer): cut
 * here it could end inside a character, which the screen would draw broken */
static char call_peer[128];
/* CALL_ANSWERING (a plugin's call a person answered here, its far side not in yet) shows as connected: the ring stops at
 * the press, and the room is still closed (the safe way to be wrong) */
static const char *const call_led[5] = { NULL, "call_outbound_ringing", "call_incoming", "call_connected", "call_connected" };
static const char *const call_names[5] = { "idle", "calling", "ringing", "connected", "answered here, connecting" };
static void mix_apply(void);

/* A ring or a call is over: when (mono_ms), for a press that comes a moment late (press_ends), and the settings page
 * ends the login that waited beside it (web_rang).  Called before alarm_on or the call's claim falls.  Any lock */
static atomic_llong rang_at;
static void rang_over(void) { atomic_store(&rang_at, mono_ms()); web_rang(); }

void core_call(int who, int st, const char *peer, int outgoing)
{
    if (st < CALL_IDLE || st > CALL_ANSWERING) return;
    pthread_mutex_lock(&core_lock);
    /* Only the call that has the claim (call.h) is shown: a state from another (the end of one before, told late) would
     * take this one's ring, sounds, screen and listening mode away from it, and the music's pause (C1 of a review of
     * fc43c40: Drop In's "idle" after a plugin's call had begun).  Whoever tells the core lets the claim go only after
     * its "idle" (dropin.c tell_core, plugin.c teller), so a call's own states always come while it has it */
    if (call_claimed() != who) {
        fprintf(stderr, "call: a state (%s) from a call that has not the claim: not shown\n", call_names[st]);
        pthread_mutex_unlock(&core_lock);
        return;
    }
    int was = call_was;
    call_was = st;
    if (st == CALL_IDLE && was != CALL_IDLE) rang_over();       /* (its claim is let go after this) */
    snprintf(call_peer, sizeof call_peer, "%s", st ? peer : "");
    if (st != was) {
        /* a Drop In's other side is an Echo's node; a plugin's is what the plugin says (a number, a name): private */
        if (who == CALL_DROPIN) fprintf(stderr, "drop in: %s%s%s\n", st < 4 ? dropin_states[st] : call_names[st], peer[0] ? " " : "", peer);
        else log_private("call: %-s%-s%s", call_names[st], peer[0] ? " " : "", peer);
        /* by name: connected and "answered here" share one animation, which the compiler need not merge into one
         * pointer: compared as pointers the change between them unset it and set it again */
        if (call_led[st]) wake_ring_clear();
        int same = call_led[was] && call_led[st] && !strcmp(call_led[was], call_led[st]);
        if (call_led[was] && !same) led("-u", call_led[was]);
        if (call_led[st] && !same) led("-s", call_led[st]);
        else if (!call_led[st] && (was == CALL_LIVE || was == CALL_ANSWERING)) led("-s", "call_connected_end");
        /* the caller's ringtone only after a second: an Echo that connects at once (answer: auto) is in before that */
        atomic_store(&call_ring_at, mono_ms() + (st == CALL_CALLING ? 1000 : 0));
        atomic_store(&call_ring, st == CALL_RINGING ? SND_RING_IN : st == CALL_CALLING ? SND_RING_OUT : -1);
        if (st == CALL_LIVE) sound_queue(outgoing || was == CALL_RINGING || was == CALL_ANSWERING ? SND_CALL_ON : SND_DROPIN);
        else if (st == CALL_IDLE) sound_queue(SND_CALL_OFF);
        atomic_store(&in_call, st == CALL_LIVE);
        mix_apply();                                /* a loud call's volume counts now, or no longer (mix_target) */
        if (st != CALL_LIVE) { listen_call = 0; listening_apply(); }        /* call.c turns it on while this side talks */
        if (who == CALL_DROPIN && connected && proto->dropin_changed) proto->dropin_changed(st, peer);
    }
    pthread_mutex_unlock(&core_lock);
    /* A call is the newest source, as Alexa's paused what played: music's leftovers in micAsr would open the gate and go
     * to the other side.  No resume afterwards, as between the music sources; a phone without remote control was only
     * made silent and is heard again.  Outside core_lock: sendspin takes its own lock */
    if (st == CALL_LIVE && was != CALL_LIVE) music_pause_all(-1);
    if (st == CALL_IDLE && was == CALL_LIVE) music_unyield(-1);
}

/* What came of a call this Echo made, for Home Assistant ("Drop In result").  One refused here (this Echo in a call or
 * muted, the other not in its network) never left idle, so nothing above made a sound: the end of a call's, as for a
 * call the other Echo refuses, which goes from calling back to idle.  Said to the Echo, the voice blueprint's reply
 * follows it */
void core_dropin_result(int r, const char *peer, int here)
{
    pthread_mutex_lock(&core_lock);
    fprintf(stderr, "drop in: result %s%s%s%s\n", dropin_results[r], peer[0] ? " " : "", peer, here ? " (refused here: end of call sound)" : "");
    if (here) sound_queue(SND_CALL_OFF);
    if (connected && proto->dropin_result) proto->dropin_result(dropin_results[r]);
    pthread_mutex_unlock(&core_lock);
}

/* Listening mode in a call, from call.c's capture side (not the lock).  On for the whole call, as for a command, the
 * echo canceller never adapted to the Voip path: it stops adapting in that mode, and what it left of the far end in
 * micAsr was -46..-62 dBFS; off, -63..-69, the room's floor about -70 (2026-10-08, biscuit, the same speech at the same
 * volume).  Off for the whole call, a talker would be taken for interference after 1.5 s.  So on only while this side
 * talks (call.c: its level over the room's and over the echo it can expect, with a hangover) */
void core_call_listen(int on)
{
    pthread_mutex_lock(&core_lock);
    if (on != listen_call && (!on || atomic_load(&in_call))) { listen_call = on; listening_apply(); }
    pthread_mutex_unlock(&core_lock);
}

/* Any lock or none (dropin_call runs under core_lock from Home Assistant): plain reads of flags */
const char *core_call_refusal(int incoming)
{
    if (buttons_muted() || soft_mute) return "the microphones are off";
    if (incoming && dnd) return "do not disturb is on";
    return NULL;
}

/* Not the lock: what a person here does goes to whoever has the call (call.c's claim), each of which takes its own lock
 * and tells the core back through core_call */
int core_call_button(void)
{
    int who = call_claimed();
    if (who == CALL_DROPIN) return dropin_running() && dropin_button();
    if (who >= CALL_PLUGIN) return plugin_call_button();
    if (who == CALL_HFP) return hfp_button();
    return 0;
}

/* HOW: for the log ("the screen", "said answer") */
static int call_answer(const char *how)
{
    int who = call_claimed();
    if (who == CALL_DROPIN) return dropin_running() && dropin_answer();
    if (who >= CALL_PLUGIN) return plugin_call_answer_by(how);
    if (who == CALL_HFP) return hfp_answer();
    return 0;
}

int core_call_answer(void) { return call_answer("the screen"); }

/* WHY: "stop", "said hang up", "the screen" (the plugin is told which: PM_HANGUP_*) */
int core_call_hangup(const char *why)
{
    int who = call_claimed();
    if (who == CALL_DROPIN && dropin_running()) { dropin_hangup(why); return 1; }
    if (who >= CALL_PLUGIN) return plugin_call_hangup(!strcmp(why, "the screen") ? PM_HANGUP_SCREEN : PM_HANGUP_SPOKEN);
    if (who == CALL_HFP) return hfp_hangup(why);
    return 0;
}

/* hfp.c: a phone's call over Bluetooth changed what Home Assistant's "Phone call" entities show */
void core_phone_changed(void)
{
    pthread_mutex_lock(&core_lock);
    if (connected && proto->phone_changed) proto->phone_changed();
    pthread_mutex_unlock(&core_lock);
}

int core_call_status(char *peer, size_t cap)
{
    pthread_mutex_lock(&core_lock);
    int st = call_was;
    if (peer && cap) snprintf(peer, cap, "%s", st ? call_peer : "");
    pthread_mutex_unlock(&core_lock);
    return st;
}

/* ---------------------------------------------------------------- sound detection
 * The stock detector (sound.h, docs/re-aed.md), off unless Home Assistant switches it on: then a second decoder runs on
 * the mic stream beside the wake word.  Home Assistant gets the types the model can tell apart.  On every test window
 * smokeAlarm, smokeSiren and carbonMonoxideSiren scored the same, and so did cough and runningWater: one event each.
 * humanPresence is left out: it fires on any talk, TV, knock or alarm clock, every window while someone is about.
 * Stock checks each hit in Amazon's cloud before anyone is told; nothing here can, so a window in which the Echo itself
 * made sound is dropped: echo cancellation leaves enough of a timer ringing to pass for a beeping appliance. */
static const struct { const char *amazon, *event; } sound_map[] = {
    { "smokeAlarm", "smoke_or_co_alarm" }, { "smokeSiren", "smoke_or_co_alarm" }, { "carbonMonoxideSiren", "smoke_or_co_alarm" },
    { "glassBreak", "glass_break" }, { "dogBark", "dog_bark" }, { "babyCry", "baby_cry" }, { "snore", "snoring" },
    { "cough", "cough" }, { "waterSounds", "water" }, { "beepingAppliance", "beeping_appliance" },
};
#define SOUND_MAP (int)(sizeof sound_map / sizeof sound_map[0])
const char *const core_sound_events[] = { "smoke_or_co_alarm", "glass_break", "dog_bark", "baby_cry", "snoring", "cough",
                                          "water", "beeping_appliance" };
const int core_sound_nevents = sizeof core_sound_events / sizeof core_sound_events[0];
static atomic_int sound_want;               /* the switch; the capture thread opens and closes the decoder to match */
static atomic_int sound_failed;             /* the last start failed (the model did not load): the settings page says so */
int core_sound_failed(void) { return atomic_load(&sound_failed); }

int core_sound(int set)
{
    if (set >= 0 && set != atomic_load(&sound_want)) {
        atomic_store(&sound_want, set);
        fprintf(stderr, "sound detection: switched %s\n", set ? "on" : "off");
    }
    return atomic_load(&sound_want);
}

static void on_sound(const char *const *types, int n)    /* detector thread */
{
    long long now = mono_ms(), window = sound_window_ms();
    if (atomic_load(&alarm_on) || atomic_load(&music_on) || atomic_load(&tts_on) || atomic_load(&earcon_sounding)
        || atomic_load(&sounds_pending) || now - atomic_load(&own_sound_ms) < window
        || now - atomic_load(&earcon_heard_until) < window) {
        fprintf(stderr, "sound: dropped, the Echo played something in that window\n");     /* (always: why Home Assistant heard of none) */
        return;
    }
    const char *sent[SOUND_MAP]; int ns = 0;
    pthread_mutex_lock(&core_lock);
    if (atomic_load(&sound_want) && !core_muted() && connected && proto->sound)
        for (int i = 0; i < n; i++)
            for (int j = 0; j < SOUND_MAP; j++) {
                if (strcmp(types[i], sound_map[j].amazon)) continue;
                int dup = 0;
                for (int k = 0; k < ns; k++) dup |= sent[k] == sound_map[j].event;
                if (!dup) { sent[ns++] = sound_map[j].event; proto->sound(sound_map[j].event); }
            }
    pthread_mutex_unlock(&core_lock);
}

/* Whisper detection (whisper.h, docs/re-whisper.md): each request's mic audio, as Home Assistant gets it from where it
 * starts (after a wake word: the word's end, its tail left out; whisper_from) to Home Assistant's VAD end, is scored
 * once; the binary sensor says whether this request was whispered, for the conversation agent's prompt template.  The
 * result comes within milliseconds of the end of speech, while speech to text still runs, so it is in Home Assistant
 * before the agent's prompt is rendered.  Without the DAVS model there is no sensor.
 * Fed from the ring, not the live blocks: since the stream waits for the arbitration round and the word's tail and
 * then replays the ring (2026-10-12), the live audio at the start of streaming was 0.8-1.7 s past the word's end on
 * an Echo Dot 3 with four other Echos, and the 0.5 s whisper_pryon.c skipped on top of it (the word's tail, when
 * the live audio began at the word's end) left the detector the last second, mostly the silence before the VAD end:
 * whispered requests scored 40-763 (one 997), fed from the word's end 890-993 (2026-11-13, replayed from the dump) */
static atomic_int whisper_eou;              /* core_mic_off: the end of speech came (not a cancel or timeout) */
static atomic_int whisper_last = -2;        /* core_whispered */
static uint64_t whisper_from;               /* lock held: the ring sample the request starts at, 0: not known yet */
static atomic_uint whisper_gen;             /* whisper_run: runs started (written under lock) */
static atomic_uint whisper_req;             /* capture thread: whisper_gen when the detector now scoring began */

int core_whispered(void) { return atomic_load(&whisper_last); }
static int whisper_model;
static atomic_int whisper_enabled = 1;               /* the settings page's "Whisper detection" */
int  core_whisper_model(void) { return whisper_model; }
void core_whisper_enable(int on) { atomic_store(&whisper_enabled, on != 0); }

/* lock held: a run starts.  The sensor goes unknown until this request is scored: kept, the last request's answer
 * stood for one that is never scored (the wake word alone, a cancel) or whose result came late */
static void whisper_run(void)
{
    whisper_from = 0;
    atomic_fetch_add(&whisper_gen, 1);
    if (atomic_load(&whisper_last) < 0) return;            /* no model, or unknown already */
    atomic_store(&whisper_last, -1);
    if (connected && proto->whispered) proto->whispered(-1);
}

/* detector thread.  A result that comes after the next run started is that run's no more: dropped, the sensor stays
 * unknown.  Under the lock with whisper_run, so a run starting meanwhile is either seen here or clears it after */
static void on_whisper(int whispered, int confidence, int threshold)
{
    pthread_mutex_lock(&core_lock);
    int stale = atomic_load(&whisper_req) != atomic_load(&whisper_gen);
    LOGT(LOG_REQUESTS, "whisper: %s (confidence %d, threshold %d)%s\n", whispered ? "whispered" : "not whispered", confidence, threshold,
            stale ? ", too late: the next run started, dropped" : "");
    if (!stale) {
        atomic_store(&whisper_last, whispered);
        if (connected && proto->whispered) proto->whispered(whispered);
    }
    pthread_mutex_unlock(&core_lock);
}

/* Lock held, muted now (the latch or the soft one): no microphone audio leaves the Echo, to Home Assistant or a plugin.
 * Whatever streams ends: a request that listens (its run finished, as before), -w remote's stream for Home Assistant's
 * wake word (its run cancelled, quietly: nothing failed that the error ring should show), the run that listens for that
 * wake word beside a reply (wake_listen) and -D's microphone through a reply (the reply plays on).  A run asked to
 * follow (continue_conversation, an announcement's start_conversation, a wake word or the button that cut a reply) is
 * dropped: it would open the microphone at the end of this one.  Until a review of b294fa0 (C1, C2) both went on: the
 * follow-up listened on a muted Echo, to Home Assistant and every request.audio plugin, and Home Assistant could have
 * that at will with start_conversation; -w remote streamed through the soft mute (the latch's zeros through the latch) */
static void mics_off(void)
{
    if (barge_in) fprintf(stderr, "muted: the run that was to follow does not start\n");
    barge_in = 0; barge_src = 0;
    if (proto == &proto_esphome) esphome_clear_start_conversation();
    if (duplex_playing()) {
        /* Even during a local cut, Q_STOP still owes the client played. Mute cancels only the new request. */
        int was_streaming = atomic_load(&streaming);
        if (run_source && was_streaming && !wake_wait) duplex_paused = 1;
        wake_wait = 0;
        wyoming_clear_cut();
        if (was_streaming) {
            atomic_store(&streaming, 0); mic_stopped();
            fprintf(stderr, "muted: the stream to Home Assistant stopped\n");
        }
        if (state == LISTENING || state == THINKING) core_set_state(SPEAKING);
        return;
    }
    if (state == LISTENING) { core_pipeline_finish(); return; }
    if (voice == &proto_esphome && esphome_discard_queued()) { core_pipeline_finish(); return; }
    if (!atomic_load(&streaming)) return;
    if (state == IDLE) {
        if (voice_linked() && voice->cancel) { atomic_store(&streaming, 0); voice->cancel(); quiet_abort = 1; }
        core_pipeline_finish();             /* (Wyoming has no cancel: its run waits for audio that does not come) */
    } else {
        if (wake_wait && voice_linked() && voice->cancel) voice->cancel();
        wake_wait = 0;
        atomic_store(&streaming, 0); mic_stopped();
    }
    LOGT(LOG_REQUESTS, "muted: the stream to Home Assistant stopped\n");
}

/* Lock held. Duplex can listen during a reply as soon as the microphone is available again. */
static int remote_wake_can_resume(void)
{
    return !voice_local_wake() && !core_muted() && !atomic_load(&streaming) &&
           (state == IDLE || (state == SPEAKING && voice_duplex() && !atomic_load(&flush_playback)));
}

/* Lock held, unmuted: -w remote's stream again, as when the link comes up (core_link) or beside a reply (wake_listen).
 * Nothing else: a request is started again by the wake word or the button, as stock's */
static void mics_on(void)
{
    if (!satellite_running) return;
    if (remote_wake_can_resume()) pipeline_start(NULL, 0); else wake_listen();
}

/* Whether the other Echos may leave this one out of their rounds (arb.h).  Muted in software it still hears the wake word
 * while a timer rings, and claims it with priority (wake_heard): left out, the others would answer the "stop" meant for
 * the ring.  With the hardware latch on the microphones give nothing, ring or not.  Lock held */
static void arb_mute_tell(void) { arb_muted(buttons_muted() || (soft_mute && !atomic_load(&alarm_on))); }

static void mute_update(int was, int sound)   /* lock held: ring, sound + Home Assistant follow the effective state */
{
    int now = core_muted();
    if (now == was) return;
    unsigned epoch = atomic_load(&capture_mute_epoch);
    atomic_store(&capture_mute_epoch, ((epoch + 2u) & ~1u) | (unsigned)now);
    reset_voice_capture();
    if (sound) sound_request(now ? SND_MICS_OFF : SND_MICS_ON);
    /* a plugin's copy of a request stops with the microphones, whatever the run does (3.3: soft mute too) */
    if (now) { req_ending(PLUGIN_REQEND_MUTED); mics_off(); req_end(); led("-s", "mics-off_on"); }
    else { led("-u", "mics-off_on"); led("-s", "mics-off_end"); mics_on(); }
    if (connected && proto->mute_changed) proto->mute_changed(now);
    arb_mute_tell();
    ultrasound_mute(now);                               /* its motion comes from the microphones too */
    tell_plugins();
}

int core_soft_mute(int set)
{
    if (set >= 0 && set != soft_mute) {
        int was = core_muted();
        soft_mute = set;
        fprintf(stderr, "soft mute: %d%s\n", set, !set && buttons_muted() ? " (hardware latch still on: only the button releases it)" : "");
        mute_update(was, satellite_running);            /* quiet when the saved setting is restored at start */
        if (!set && buttons_muted() && connected && proto->mute_changed) proto->mute_changed(1);   /* switch bounces back */
    }
    return soft_mute;
}

void core_mic_level(int dbfs)
{
    if (dbfs != mic_gain.level) { micgain_init(&mic_gain, dbfs); mic_fresh = 1; }
}

int core_wake_sound_removal(int set) { if (set >= 0) earsup_enable(set); return earsup_enabled(); }

int core_mic_denoise(int set)
{
    if (set >= 0 && set != mic_denoise) { mic_denoise = set > 3 ? 3 : set; mic_fresh = 1; }
    return mic_denoise;
}

/* lock held.  The mic stream to the pipeline has stopped. */
static void mic_stopped(void)
{
    if (mic_end.mode && !mic_end.ended && mic_end.heard) {     /* for tuning (issue #66) */
        const int lg = log_on(LOG_REQUESTS);            /* one look for the line's three pieces */
        if (lg) fprintf(stderr, "end of request: not heard here first (talker heard %d ms, quiet for %d ms", mic_end.heard * 10, mic_end.quiet * 10);
        if (lg && mic_end.vad_frames) fprintf(stderr, ", Amazon's VAD: no speech in %d of %d loud frames", mic_end.vad_vetoed, mic_end.vad_frames);
        if (lg) fprintf(stderr, ")\n");
        mic_end.mode = MICEND_OFF;
    }
    wake_auto.state = WAKEAUTO_OFF; wake_auto_armed = 0;
    atomic_fetch_and(&sounds_pending, ~AUTO_WAKE_SOUND);
    if (pausemove_active(&pause_mv)) {
        /* Home Assistant ended the run (its VAD's timeout, nothing said after the word): what is held is for nobody */
        LOGT(LOG_REQUESTS, "wake word in the request: the run ended in the pause after it (%llu ms of it left out)\n",
                (unsigned long long)(pause_mv.removed * 1000 / CAP_RATE));
        pause_said = 1;
    }
    pausemove_stop(&pause_mv); pause_armed = 0;
    listening(0);
    req_end();
    afe_done();
    if (denoise_frames) LOGT(LOG_REQUESTS, "denoise: %.1f s of audio took %.0f ms of CPU\n", denoise_frames / 100.0, denoise_ns / 1e6);
    denoise_frames = 0; denoise_ns = 0;
}

int core_streaming(void) { return atomic_load(&streaming) != 0; }

void core_mic_off(void)
{
    duplex_paused = 0;
    atomic_store(&whisper_eou, 1); atomic_store(&streaming, 0); mic_stopped();
}

/* lock held, capture thread: the talker finished (micend.h).  As Home Assistant's own VAD end, from here */
static void heard_end(void)
{
    const int lg = log_on(LOG_REQUESTS);                /* one look for the line's pieces */
    if (lg) fprintf(stderr, "end of request: heard here (talker %.1f dBFS, nothing within %.0f dB of it for %d ms; ",
            mic_end.talker_db, micend_margin(mic_end.mode), micend_hold_ms(mic_end.mode));
    if (lg && mic_end.vad_frames) fprintf(stderr, "Amazon's VAD heard no speech in %d of %d loud frames)\n", mic_end.vad_vetoed, mic_end.vad_frames);
    else if (lg) fprintf(stderr, "no VAD in the stream)\n");
    req_ending(PLUGIN_REQEND_HEARD_HERE);
    pausemove_flush(&pause_mv);                     /* what is held for a pause after the word goes first, as it was */
    pause_told();
    voice->end();
    core_mic_off();
    if (state == LISTENING) core_set_state(THINKING);
}

int core_follow_up(void) { return follow_up; }
void core_restart_after(void)
{
    if (barge_in && barge_src != PLUGIN_REQ_FOLLOW_UP) return;
    /* muted: Home Assistant's question back (continue_conversation) or an announcement's start_conversation opens no
     * microphone; the announcement itself plays (the speaker is not muted), and is reported played as any other */
    if (core_muted()) { fprintf(stderr, "muted: the conversation Home Assistant asked to go on does not\n"); return; }
    barge_in = 1; barge_src = PLUGIN_REQ_FOLLOW_UP;
}

void core_cancel_follow_up(void)
{
    if (barge_in && barge_src == PLUGIN_REQ_FOLLOW_UP) {
        barge_in = 0; barge_src = 0;
    }
}

/* The primary keeps an accepted wake through scoring, arbitration and the resulting turn. */
static int primary_voice_busy(void) { return local_wake_pending() || barge_in || (proto->voice_busy && proto->voice_busy()); }

static void choose_voice(void)
{
    const struct proto *next = proto;
    if (wyoming_ready && (voice == &proto_wyoming || !primary_voice_busy())) next = &proto_wyoming;
    if (next != voice) {
        if (voice == &proto_esphome) esphome_voice_yield();
        voice = next;
        reset_voice_capture();
        arb_local_wake(voice_local_wake());
        duplex_paused = 0;
        link_paused = 0;
        quiet_abort = 0;
        retry_ms = 0;
        atomic_store(&retry_at, 0);
        fprintf(stderr, "voice: %s\n", voice->id);
    }
    satellite_running = voice == proto ? primary_ready : wyoming_ready;
}

void core_pipeline_finish(void)
{
    wake_ring_clear();
    duplex_paused = 0;
    if (atomic_load(&wyoming_draining)) return;   /* its Q_STOP still owns the playback queue */
    if (voice == &proto_wyoming && wyoming_discard_reply()) {
        core_mic_off();
        return;
    }
    wake_fails = 0;
    if (atomic_exchange(&streaming, 0) && voice_linked()) {
        /* a run that only listened for the wake word is aborted, not ended: a stale error from it must not reach the next */
        if (voice->cancel && (wake_wait || (wyoming_ready && !primary_voice_busy()))) voice->cancel();
        else if (voice->stop) voice->stop();
    }
    mic_stopped();
    if (barge_in && core_muted()) { fprintf(stderr, "muted: the run that was to follow does not start\n"); barge_in = 0; barge_src = 0; }
    if (barge_in && satellite_running) duck_follow();    /* the next run starts below: no "off" between */
    run_source = 0;
    core_set_state(IDLE);
    /* Only microWakeWord and a wake word plugin (WAKE_RESET) have a reset now: wake_pryon.c has none.  The 3 s came
     * from Pryon's reset, which lost the "stop" of "<wake word>, stop": kept, so that those two behave as before */
    if (mono_ms() - last_wake_ms > 3000) wake_reset();
    if (!satellite_running) { barge_in = 0; barge_src = 0; }
    choose_voice();
    /* (muted: -w remote's stream too waits for the microphones, mute_update's mics_on) */
    if ((barge_in || !voice_local_wake()) && satellite_running && !core_muted()) {
        /* a failed run's wait (core_error): no run now, volume_led_thread starts it when due.  What else ends during
         * the wait (an announcement's reply) leaves it to that too; a run asked for meanwhile ended it (pipeline_start) */
        if (!barge_in && atomic_load(&retry_at)) return;
        retry_ms = 0;
        if (barge_in && barge_src == PLUGIN_REQ_WAKE_WORD) wake_sound_word();     /* a wake word cut the reply */
        else if (barge_in) sound_request(SND_WAKE);
        const struct wake_detection *wake = barge_in && barge_src == PLUGIN_REQ_WAKE_WORD ? &barge_wake : NULL;
        /* no barge-in: -w remote's stream for the wake word, no request yet (core_error tells the two apart by it) */
        int source = !barge_in ? 0 : barge_src ? barge_src : PLUGIN_REQ_FOLLOW_UP;
        follow_up = barge_in && !voice_local_wake();
        barge_in = 0;
        pipeline_start(wake, source);
        follow_up = 0; barge_src = 0;
    }
}

void core_link(int up, int ready)
{
    int was = primary_ready, was_connected = connected;
    if (was || link_paused) offline_since = mono_ms();
    connected = up; primary_ready = up && ready;
    if (primary_ready) adopted();
    if (voice != proto) { offline_tick(); return; }
    if (proto == &proto_wyoming && (was != primary_ready || was_connected != connected)) {
        reset_voice_capture();
    } else if (was && !primary_ready) {
        discard_owner_wake();
        atomic_fetch_add(&stopchk_gen, 1);
        wake_slot_heard = -1;
    }
    satellite_running = primary_ready; link_paused = 0;
    if (!satellite_running) { req_ending(PLUGIN_REQEND_LINK_LOST); core_pipeline_finish(); }
    else if (!was && remote_wake_can_resume()) pipeline_start(NULL, 0);
    offline_tick();
}

/* Home Assistant's standalone Wyoming mute switch pauses the microphone. The link stays open and any reply owns the
 * speaker through Q_STOP, which reports played and finishes the turn. */
void core_link_pause(void)
{
    if (!wyoming_reply_active()) {
        core_link(1, 0);
        link_paused = 1;
        return;
    }
    if (primary_ready) reset_voice_capture();
    connected = 1; primary_ready = 0; satellite_running = 0; link_paused = 1;
    barge_in = 0; barge_src = 0;
    int was_wake = wake_wait;
    wake_wait = 0;
    wyoming_clear_cut();
    if (atomic_load(&streaming)) {
        int was_session = voice_duplex() && run_source && !was_wake;
        req_ending(PLUGIN_REQEND_LINK_LOST);
        core_mic_off();
        duplex_paused = was_session;
    }
    if (state == LISTENING || state == THINKING) core_set_state(SPEAKING);
}

void core_wyoming_link(int ready)
{
    int was = wyoming_ready;
    wyoming_ready = ready;
    if (ready) {
        if (voice == proto && state == IDLE && !primary_voice_busy()) core_pipeline_finish();
        return;
    }
    if (voice != &proto_wyoming) return;
    if (was) reset_voice_capture();
    satellite_running = 0;
    barge_in = 0; barge_src = 0;
    req_ending(PLUGIN_REQEND_LINK_LOST);
    if (esphome_media_busy()) {
        /* Return voice immediately. The announcement will finish its own playback. */
        choose_voice();
        if (satellite_running && remote_wake_can_resume()) pipeline_start(NULL, 0);
    } else core_pipeline_finish();
}

void core_expect_abort(void) { quiet_abort = 1; }
void core_clear_abort(void) { quiet_abort = 0; }

void core_request_failed(void)
{
    led("-s", "anim_start_error_short");
    req_ending(PLUGIN_REQEND_ERROR);
    core_cancel_follow_up();
}

int core_error(void)
{
    if (quiet_abort) { quiet_abort = 0; return 0; }    /* Home Assistant's complaint about a pipeline "stop" ended: not news */
    if (state == SPEAKING && voice != &proto_wyoming) return 0;
    if (voice == &proto_esphome) esphome_cancel_turn_follow_up(); else core_cancel_follow_up();
    /* -w remote: a run that failed before anyone asked for anything (its stream for the wake word: IDLE, no source) is
     * Home Assistant's own failure (its engine, its pipeline): the next after a wait (above pipeline_start), the error
     * ring once for failures in a row, none in do not disturb.  A request that failed (a wake word heard, the button, a
     * follow-up) shows it as always, and the next run starts at once, a new count: each needs a person, no loop */
    if (!voice_local_wake() && state == IDLE && !run_source) {
        static int init;
        if (!init) { init = 1; const char *e = getenv("HASSMIC_REMOTE_RETRY"); if (e) sscanf(e, "%d:%d", &retry_first, &retry_max); }
        long long now = mono_ms();
        int fresh = !retry_ms || now - run_began > retry_max;
        retry_ms = fresh ? retry_first : retry_ms * 2 > retry_max ? retry_max : retry_ms * 2;
        atomic_store(&retry_at, now + retry_ms);
        fprintf(stderr, "pipeline: the run failed before any wake word, the next in %d ms\n", retry_ms);
        if (fresh && !dnd) led("-s", "anim_start_error_short");
    } else led("-s", "anim_start_error_short");
    req_ending(PLUGIN_REQEND_ERROR); core_pipeline_finish();
    return 1;
}

/* Nothing said after the wake word (or the button, or a follow-up question): the wake word was meant for another
 * device, or the Echo woke by mistake (issue #48: 4 in 5 days on two Dots, each with the error ring).  Nothing failed
 * that the ring could help with; a stock Echo ends such a turn quietly too */
int core_no_speech(void)
{
    if (quiet_abort) { quiet_abort = 0; return 0; }
    if (run_wake) wake_told_run("no_speech");
    if (state == SPEAKING && voice != &proto_wyoming) return 0;
    if (voice == &proto_esphome) esphome_cancel_turn_follow_up(); else core_cancel_follow_up();
    core_pipeline_finish();
    return 1;
}

int core_duplicate_wake(void)
{
    if (quiet_abort) { quiet_abort = 0; return 0; }
    if (state == SPEAKING && voice != &proto_wyoming) return 0;
    if (voice == &proto_esphome) esphome_cancel_turn_follow_up(); else core_cancel_follow_up();
    wake_told_run("answered_elsewhere");
    core_pipeline_finish();
    return 1;
}

/* A cancellation's late error belongs to the old voice owner. */
static void finish_quietly(void)
{
    const struct proto *owner = voice;
    core_pipeline_finish();
    if (voice == owner) quiet_abort = 1;
}

/* Lock held.  Ends the run without anything of it carried out, as the action button does: Home Assistant aborts it
 * (VoiceAssistantRequest start=false alone, its _abort_pipeline), proto_esphome.c drops what it still reports of it
 * until the next run's RUN_START, and its complaint about that is not shown (quiet_abort).  Needs voice->cancel */
static void quiet_cancel(void)
{
    req_ending(PLUGIN_REQEND_CANCELLED);
    barge_in = 0;
    atomic_store(&streaming, 0);
    voice->cancel();
    /* A passive wake run can be listening while the previous reply retries.
     * Explicit cancellation stops that fetch too. Muting the listener leaves it alone. */
    if (voice == &proto_esphome && state == THINKING) esphome_abort_unbegun_media(1);
    finish_quietly();
}

/* Lock held.  The wake word just heard has had its "stop".  4 s: the engine reports "stop" only in the ~2 s after the
 * wake word, and a round adds at most 1 s */
static int stop_heard(void) { return heard_ms && stop_ms >= heard_ms && stop_ms - heard_ms < 4000; }

/* Lock held.  That wake word starts nothing (trigger: its "stop" came during the arbitration round, before any run).
 * What stop_word's "pipeline dropped" does to a run that started: a "stop" that ended what the wake word cut drops
 * that wake word's run, started or not.  Without this a ring stopped during the round was followed by a run that
 * listened, with the "stop" in its replayed audio (the round's window is up to 1 s, all of it when the other Echos
 * did not hear the wake word).  With stop_ends_listening any "stop" does */
static int stopped_now(void) { return stop_heard() && (stop_cut || stop_ends); }

/* Lock held.  Whether the wake word or the button, finding nothing to talk to, says so.  Not while muted, here or by Home
 * Assistant (asked for), not before the Echo was set up (the setup spinner already says it), not over a ringing timer
 * or a Drop In (their own ring) */
static int error_shows(void)
{
    return !core_muted() && !link_paused && !atomic_load(&oobe) && state == IDLE &&
           !atomic_load(&alarm_on) && call_was == CALL_IDLE;
}

/* Lock held. A local interruption ends every outstanding duplex clip (#452). Close the
 * open clip here, even if the client never sends audio-stop. A crossing stop then has
 * no open clip to end. Only the last Q_STOP can start the button's new request. */
static void interrupt_reply(void)
{
    cut_reply();
    if (voice_duplex()) {
        if (core_streaming()) core_mic_off();    /* no old detection can supersede the button during the flush */
        wyoming_clear_cut();
        wyoming_end_reply();
    }
}

/* touch: the action button rather than the wake word. */
static void trigger_held(int touch, const struct wake_detection *wake)    /* core_lock held */
{
    /* A ringing timer stops only when told to: the button, "<wake word>, stop" (stop_word, core_transcript), Home
     * Assistant's media stop or "Stop ringing", any request with timer_stop_any.  The wake word alone puts it in the background, as on a stock Echo: the ring pauses while
     * the pipeline runs ("Alexa, how long is left on the pasta timer" while another rings) and goes on after it */
    if (touch && atomic_load(&alarm_on)) {
        core_alarm_stop("button");
        wake_cut_ms = mono_ms();
    } else if ((state == THINKING || (touch && state == LISTENING)) && voice_linked() && voice->cancel) {
        /* As the center button of a Voice PE: a misheard command is stopped before its tool calls run, not only its
         * reply.  Same message as ESPHome's voice_assistant.stop; Home Assistant cancels the run's task (the LLM, and
         * the tool calls it has not made yet).  The wake word does the same and then listens again, as during a reply,
         * unless its "stop" came already (during the round) */
        fprintf(stderr, "%s: pipeline cancelled\n", touch ? "button" : "wake word");
        const struct proto *owner = voice;
        quiet_cancel();
        if (touch || voice != owner) return;       /* finishing the cancelled turn can hand voice to Wyoming */
        if (stopped_now()) fprintf(stderr, "stop: came during the round, nothing started\n");
        else if (state == IDLE && satellite_running && !core_muted()) {
            wake_cut_ms = mono_ms();
            wake_sound_word();
            pipeline_start(wake, PLUGIN_REQ_WAKE_WORD);
        }
    } else if (touch && (core_muted() || link_paused) && (duplex_playing() || playback_owner() != voice)) {
        /* Silence the speaker without starting capture. A pending fetch has no Q_STOP to drain. */
        if (reply_playing()) interrupt_reply();
        else esphome_abort_unbegun_media(0);
    } else if (!satellite_running || core_muted()) {
        /* Nothing to talk to, or privacy latch on.  Without Home Assistant the Echo used to do nothing at all here: no
         * sound, no ring, no log line, so "it does not listen" during an HA restart or a lost link looked like a deaf
         * Echo and left nothing to find afterwards.  Unlike nothing said (core_no_speech, issue #48) something did fail
         * here that the ring can help with, so the error ring shows it.  Linked is no sign of Home Assistant: the
         * client may be another one (ESPHome's dashboard reading logs) */
        if (error_shows()) {
            fprintf(stderr, "%s: %s, nothing started\n", touch ? "button" : "wake word",
                    voice_linked() ? "a client is linked, no voice assistant running" : "no Home Assistant link");
            led("-s", "anim_start_error_short");
        }
    } else if (state == LISTENING && !touch) {
        /* said again while the request is still open: what follows belongs to it.  The end heard here (micend.h) went on
         * counting, and one said too softly to count as the talker was answered with that end a moment later.  What
         * follows such a one is likely as soft: nothing ends here until the talker was heard for 300 ms anew (Home
         * Assistant's VAD does).  Not when the talker was heard since the word began (it was loud enough, or the command
         * after it was, by the time a round let it through): a short command may be all there is, and its pause ends it */
        int soft = (int64_t)mic_end.quiet * (CAP_RATE / 100) >= (int64_t)(mic_end.at - wake->begin);
        if (mic_end.mode) LOGT(LOG_REQUESTS, "wake word again: the request stays open (talker heard %d ms, quiet for %d ms%s)\n",
                               mic_end.heard * 10, mic_end.quiet * 10, soft ? "; not heard since the word began, waited for anew" : "");
        if (soft) mic_end.heard = 0;
        mic_end.quiet = 0;
    } else if (state == IDLE && !touch && stopped_now()) {
        LOGT(LOG_REQUESTS, "stop: came during the round, nothing started\n");
    } else if (state == IDLE) {
        if (atomic_load(&alarm_on) || call_was != CALL_IDLE) wake_cut_ms = mono_ms();     /* its "stop" drops this pipeline again */
        if (touch) wake_phrase[0] = 0;                          /* the button: the first wake word's assistant */
        if (touch && !voice_local_wake()) {
            if (atomic_exchange(&streaming, 0) && voice_linked() && voice->cancel) voice->cancel();
            follow_up = 1;                                      /* the button goes straight to speech recognition */
        }
        if (touch) sound_request(SND_TOUCH);
        else wake_sound_word();
        pipeline_start(wake, touch ? PLUGIN_REQ_BUTTON : PLUGIN_REQ_WAKE_WORD);
        follow_up = 0;
    } else if (state == SPEAKING && !touch && stopped_now()) {
        /* its "stop" came during the round to a THINKING run whose reply began before the round ended: the reply is
         * cut as stop_word would have cut it, and no run follows */
        LOGT(LOG_REQUESTS, "stop: came during the round, reply cut\n");
        barge_in = 0;
        interrupt_reply();
    } else if (state == SPEAKING && !touch && voice_duplex() &&
               (core_streaming() || (duplex_paused && wyoming_reply_open()))) {
        /* A live client hears the wake word. After a mute cycle it can resume the same open stream.
         * A transcript closes capture and clears duplex_paused, so the wake word cuts the reply below. */
        if (!core_streaming()) {
            LOGT(LOG_REQUESTS, "wake word during an open reply: resuming duplex capture (-D)\n");
            resume_duplex_capture(wake);
        } else LOGT(LOG_REQUESTS, "wake word during the reply: left to the client (-D)\n");
    } else if ((state == SPEAKING || (touch && duplex_playing())) &&
               (!atomic_load(&flush_playback) || (voice == &proto_esphome && esphome_reply_retrying()))) {
        LOGT(LOG_REQUESTS, "barge-in\n");
        wake_cut_ms = mono_ms();
        barge_in = 1; barge_src = touch ? PLUGIN_REQ_BUTTON : PLUGIN_REQ_WAKE_WORD;
        if (wake) barge_wake = *wake;
        if (voice_linked() && voice->cancel && !atomic_load(&streaming)) voice->cancel();
        interrupt_reply();
    }
    wake_ring_clear();                              /* a trigger may have stopped or cancelled instead of listening */
}

/* "<wake word>, stop" to music (Sendspin, a phone over Bluetooth): paused as the action button does, which resumes it.
 * Lock held (Sendspin's adm_lock nests inside core_lock, as for the volume).  1 = something played and was paused */
static long long music_stopped_ms;                  /* core_lock: when a stop last paused music */
static int music_stop(void)
{
    int paused = 0, n = atomic_load(&nsources);
    for (int i = 0; i < n; i++) if (sources[i]->stop) paused |= sources[i]->stop();     /* all: one may not have heard it yet */
    if (paused) music_stopped_ms = mono_ms();
    return paused;
}

/* Lock held.  Whether a "stop" has something of this Echo's to end, so that it is not one for a ring elsewhere
 * (ringstop.c, issue #161): a ring here, a reply playing, a run thinking (the wake word's round cancels it: trigger), or
 * what the last wake word cut (a reply, a ring, a run: trigger sets wake_cut_ms after the detection, heard_ms).  Not
 * "a cut within 10 s": a ring here that one wake word cut and its "stop" ended kept the next "<wake word>, stop", said
 * for another Echo's ring seconds later, from going there.  The same rule for Pryon's keyword and for a bare "stop"
 * transcript, which only differ in one thing: the transcript's own run is THINKING (the STT end followed Home
 * Assistant's VAD end), not one the "stop" is for (run: 1).  A Drop In each caller ends first */
static int stop_is_here(int run)
{
    return atomic_load(&alarm_on) || reply_playing() || (!run && state == THINKING) || (heard_ms && wake_cut_ms >= heard_ms);
}

/* The keyword's check (stop_keyword) generation: bumped under core_lock by every wake word (on_wake) and every "stop"
 * or hang-up core_transcript acts on.  A verdict whose generation moved on is dropped (GEN: what it was when the check
 * began; NULL: unchecked): Home Assistant's transcript can come before it ("stop" after a cut reply: its run cancelled,
 * then stop_word on an IDLE Echo would have paused the music the cut left playing), and a new wake word would be
 * judged by a stop of the one before (stop_heard against its heard_ms).  Compared under core_lock, before the
 * hang-up and again after it (core_call_hangup takes its own locks) */


static int stop_stale(const unsigned *gen)                                  /* lock held */
{
    if (!gen || atomic_load(&stopchk_gen) == *gen) return 0;
    LOGT(LOG_REQUESTS, "stop: said, but a wake word or the transcript came since: nothing more done\n");
    return 1;
}

/* "Stop", the second keyword of Amazon's wake word models.  The engine reports it only right behind the wake word
 * ("<wake word>, stop"; on its own it is never detected, also not with a changed op.cfg.json: tried).
 * It ends what is making noise and never starts anything:
 * a ringing alarm, a reply being spoken (also one that would listen again afterwards), a Drop In call, else music.  Said
 * as "<wake word>, stop", the wake word has already cut the reply and opened a new pipeline by the time "stop" is
 * recognised: that pipeline is dropped again.  Only then: "<wake word>, stop the music" out of silence is a command for
 * Home Assistant, not for us.
 * Music (issue #51) is paused here rather than left to speech to text, which often misses the one short word over it
 * (three tries in a row on a Dot 2).  Its pipeline goes on, so "<wake word>, stop the timer" still reaches Home
 * Assistant; nothing said after it ends quietly (core_no_speech), and a bare "stop" is cancelled (core_transcript).
 * With stop_ends_listening (off by default) "<wake word>, stop" means "be quiet": after all of the above it also ends
 * the run that is listening, quietly, as the button does (stop_heard: also one this wake word just opened out of
 * silence), and keeps the round's winner from opening one (trigger).  An Echo that woke by mistake listens for up to
 * 15 s (Home Assistant's VAD limit) and has whatever is said meanwhile carried out; this ends it at once.  The cost:
 * "<wake word>, stop the timer" no longer reaches Home Assistant, and one Echo's log (7 days) had "stop" in 24 of 700
 * wake words, 2 of them false in 354 requests it answered: such a command is lost and has to be said again.
 * A "stop" during the arbitration round finds no run of its wake word yet: trigger opens none then when the "stop"
 * ended something (stop_cut, stopped_now), as the drop above would, or with stop_ends_listening.
 * Nothing of this Echo's to end (no ring, call, reply, THINKING run, nor a run its wake word cut) while another Echo
 * says its timer rings (ringstop.c, issue #161): that ring is told to stop, and the "stop" counts as one that ended
 * something here: the music plays on and the wake word's run is dropped, as after a ring of our own. */
static void stop_word(const unsigned *gen)
{
    int ended = 0, paused = 0, told = 0;
    pthread_mutex_lock(&core_lock); int stale = stop_stale(gen); pthread_mutex_unlock(&core_lock);
    if (stale) return;
    if (core_call_hangup("stop")) ended = 1;                                 /* and the pipeline its wake word opened */
    pthread_mutex_lock(&core_lock);
    if (stop_stale(gen)) { pthread_mutex_unlock(&core_lock); return; }
    stop_ms = mono_ms();
    /* own: the run is the one this "stop"'s wake word opened.  The check (stop_keyword) acts up to a second after the
     * keyword, and Home Assistant's VAD may have ended that run meanwhile: THINKING is then ours to drop (or, with
     * stop_ends_listening, to end), not an older run the round's winner cancels (trigger), nor something here that
     * keeps another Echo's ring from being told */
    int own = state == THINKING && run_source == PLUGIN_REQ_WAKE_WORD && heard_ms && run_began >= heard_ms;
    if (atomic_load(&alarm_on)) { core_alarm_stop("stop"); ended = 1; }     /* and the pipeline its wake word opened, below */
    else if (!ended && !stop_is_here(own)) {                              /* own: its THINKING is no reason */
        char who[96];
        /* not by wake_cut_ms: that would take a "stop" transcript within 10 s for one of a cut here (core_transcript) */
        if ((told = ringstop_forward(who, sizeof who))) { LOGT(LOG_REQUESTS, "stop: nothing here, %s rings: told to stop\n", who); ended = 1; }
    }
    stop_cut = ended || reply_playing() || (state == THINKING && !own);     /* THINKING: the round's winner cancels it (trigger) */
    if (reply_playing()) {
        LOGT(LOG_REQUESTS, "stop: reply cut\n");
        barge_in = 0;
        wake_sound_drop();
        interrupt_reply();
    } else if ((state == LISTENING || own) && (told || mono_ms() - wake_cut_ms < 4000)) {     /* told: the run this wake word opened */
        fprintf(stderr, "stop: pipeline dropped\n");
        stop_cut = 1;                       /* a wake word whose round still runs (heard while this listened) opens none */
        wake_sound_drop();
        /* Cancelled as the button does, not ended.  Ended (end of audio, then start=false), nothing here marked the
         * run cancelled (after a THINKING cancel the new run's RUN_START clears the mark): Home Assistant's STT_START
         * a moment later put the Echo back to LISTENING with the mic closed.  Once the "stop" it had been sent was
         * carried out too (a media player elsewhere paused): the end of audio reaches Home Assistant before the abort,
         * and its STT may finish on what it has.  Without the end of audio only the abort goes out.  Wyoming has
         * no cancel: ended there, as before */
        if (voice_linked() && voice->cancel) quiet_cancel();
        else { req_ending(PLUGIN_REQEND_CANCELLED); barge_in = 0; finish_quietly(); }
    } else {
        int quiet = (state == LISTENING || own) && stop_ends && stop_heard() && voice_linked() && voice->cancel;
        if (!ended && atomic_load(&music_on) && music_stop()) { paused = 1; fprintf(stderr, "stop: music paused%s\n", quiet ? "" : ", the pipeline goes on"); }
        if (quiet) {                                            /* as the button: nothing of the run is carried out */
            LOGT(LOG_REQUESTS, "stop: listening ended\n");
            wake_sound_drop();
            quiet_cancel();
            ended = 1;
        }
    }
    /* the screen's words go with what the "stop" ended: the reply it cut, the run it dropped or ended (stop_ends_listening),
     * the ring or the music it stopped.  The transcript of that "stop", if one still comes, is not shown (core_transcript) */
    if (ended || stop_cut || paused) screen_words(SCREEN_WORDS_RUN, NULL);
    pthread_mutex_unlock(&core_lock);
}

/* Here the "stop" was heard by another Echo only: this one may have heard the wake word without its "stop" (its own ring
 * over it).  Its run is that wake word's when the ring cut it (wake_cut_ms, trigger): dropped as stop_word drops it, and
 * one its round has yet to start starts none (stop_cut, stopped_now).  Without the drop it listened on, and anything but
 * a bare "stop" went to Home Assistant */
void core_alarm_stop_elsewhere(const char *why)
{
    if (!atomic_load(&alarm_on)) return;
    core_alarm_stop(why);
    stop_ms = mono_ms(); stop_cut = 1;
    if (state == LISTENING && stop_ms - wake_cut_ms < 4000) {
        LOGT(LOG_REQUESTS, "stop: pipeline dropped\n");
        wake_sound_drop();
        if (voice_linked() && voice->cancel) quiet_cancel();
        else { req_ending(PLUGIN_REQEND_CANCELLED); barge_in = 0; finish_quietly(); }
    }
    screen_words(SCREEN_WORDS_RUN, NULL);
}

/* ---------------------------------------------------------------- wake word arbitration (arb.c)
 * With other Echos in the arbitration network, a detection is scored and only acted on once the others' claims are in:
 * when every member's is (arb_settled), at the latest after the window (arb.c: learned, 150-1000 ms), in the capture
 * thread. The optional early ring shows local recognition. Only the winner plays the wake sound and starts Assist.
 * The audio of the window is not lost: the winner sends it from the ring buffer ahead of the live stream.
 * Nor is it without arbitration: Pryon accepts a keyword 116-128 ms after its end (6 accepts in device logs, "samples
 * <begin>-<end> (fed <n>)"), and the live stream starts with the next 50 ms block, so what the talker says right after
 * the wake word would be cut.  Every pipeline a wake word starts sends the ring from the end of the word's tail, which
 * comes after the keyword's end (word_tail_end, wordtail.h). */

/* 8 s: wake word clips (wakeclip.h) take 7 s ahead of the word's end and 0.5 s after it (issue #356: a false wake's
 * cause lay more than 1 s before the detection); the replay and the aligner need 2.5 s at most */
static int16_t ring[RING_SAMPLES];                  /* what the wake word engine was fed, by its sample index */
static uint64_t ring_n;                             /* capture thread: samples fed so far */

static void ring_put(const int16_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++) ring[(ring_n + i) % RING_SAMPLES] = s[i];
    ring_n += n;
}

/* Amazon's front end heard speech in samples [from, to) of the ring (micend.h): its DNN VAD >= 1 in a record of a
 * 128-sample frame overlapping them (afemeta.h), 0 when none (a veto, so only where the network is sure: inside
 * commands it dips under 2 for up to 0.44 s, mostly to 1, and aggressive ends after 0.45 s; sounds without words are 0
 * in 91-100 % of frames, docs/re-vad.md), -1 when the ring has no records there (the PC, an audio
 * HAL that drops the lowest bits, -w remote: no ring).  Records start every 128 samples from the mixer stream's
 * start, the ring's 0, until a read loses samples (a stalled micAsr reopened): then the phase is looked for again in
 * the 128 samples before from.  Capture thread */
static int meta_phase = -1;

static int ring_meta(uint64_t at, struct afemeta *m)
{
    int16_t s[AFEMETA_FRAME];
    if (at + AFEMETA_FRAME > ring_n || (ring_n > RING_SAMPLES && at < ring_n - RING_SAMPLES)) return 0;
    for (int i = 0; i < AFEMETA_FRAME; i++) s[i] = ring[(at + i) % RING_SAMPLES];
    return afemeta_frame(s, m);
}

/* Amazon's DNN VAD over [from, to): its highest step (0 .. 3), -1 where the stream has none */
static int ring_vad(uint64_t from, uint64_t to)
{
    struct afemeta m;
    for (int tries = 0; tries < 2; tries++) {
        if (meta_phase >= 0) {
            int v = -1, lost = 0;
            for (uint64_t a = from - (from + AFEMETA_FRAME - (uint64_t)meta_phase) % AFEMETA_FRAME; a < to && a + AFEMETA_FRAME <= ring_n; a += AFEMETA_FRAME) {
                if (!ring_meta(a, &m)) { lost = 1; break; }
                if (m.vad > v) v = m.vad;
            }
            if (!lost) return v;
        }
        meta_phase = -1;
        for (uint64_t k = 0; k < AFEMETA_FRAME && k <= from; k++)
            if (ring_meta(from - k, &m)) { meta_phase = (int)((from - k) % AFEMETA_FRAME); break; }
        if (meta_phase < 0) return -1;
    }
    return -1;
}

static int ring_speech(uint64_t from, uint64_t to)  /* 1 Amazon's VAD says speech (p >= .25), 0 not, -1 none */
{
    int v = ring_vad(from, to);
    return v < 0 ? -1 : v >= 1;
}

static double ring_power(uint64_t a, uint64_t b)    /* mean square over samples [a, b), as far as the ring still has them */
{
    double sum = 0; uint64_t n = 0;
    if (ring_n > RING_SAMPLES && a < ring_n - RING_SAMPLES) a = ring_n - RING_SAMPLES;
    if (b > ring_n) b = ring_n;
    for (uint64_t i = a; i < b; i++, n++) { double v = ring[i % RING_SAMPLES]; sum += v * v; }
    return n ? sum / n : 0;
}

static float ring_db(uint64_t a, uint64_t b) { return 10 * log10f(((float)ring_power(a, b) + 1) / (32768.0f * 32768.0f)); }

/* "<wake word>, stop" is checked before it is acted on (issue #395; stopcheck.h has the measurements): the models also
 * hear "stop" in commands nobody said it in ("Alexa, lauter" paused the music; over a reply or a ring the wake word had
 * cut, the request was dropped), and Home Assistant's speech to text is no judge either (it misses the one word over
 * music, issue #51).  So by the Echo's own signals: the keyword's score (wake_kw_score) under its model's floor is left to
 * the transcript (core_transcript: a bare "stop" still stops); else the capture thread follows the talker's voice
 * from the detection on, and only if it ended there ("stop" is one word) is stop_word() run, some 0.3 to 1 s after
 * the detection (the run goes on meanwhile and the music stays ducked; a reply is already cut by the wake word).  A
 * voice that goes on is a request: it goes to Home Assistant as any other.
 * Not checked: a ring of this Echo's own stops at once, as before (the cost of a false one is small, and "<wake word>,
 * stop the timer" with the voice going on would have left it ringing: Home Assistant forgot the timer, issue #21),
 * nor does a ringing call's (Drop In, a phone, a plugin's: declined as before);
 * nor anything with the setting stop_check off (the owner's: every "stop" at once, as before #395).
 * Nor where the ring is not fed (Home Assistant's wake word: no keyword of ours; a "stop" there is SIGHUP's on the PC).
 * stopchk_det under core_lock, the rest the capture thread's */
static atomic_int stop_check = 1;
static atomic_int stopchk_pending;
static uint64_t stopchk_det;
static unsigned stopchk_of, stopchk_run;            /* under core_lock: the pending one's generation; the capture thread's */
static struct stopcheck stopchk;
static uint64_t stopchk_at;
static int stopchk_on;

int core_stop_check(int set) { if (set >= 0) atomic_store(&stop_check, set != 0); return atomic_load(&stop_check); }

/* the keyword, from on_wake (the engine's thread) or SIGHUP on the PC (the capture thread); no lock held.  DET: its
 * detection on the ring's clock; SCORED, SCORE: the engine's score, if it gives one; MODEL: the model set's id, as
 * stopcheck_floor knows it ("": the slot's) */
static void stop_keyword(int slot, uint64_t det, int scored, float score, const char *model)
{
    char name[64];
    pthread_mutex_lock(&core_lock);
    if (!model && (slot != wake_slot_heard || !local_wake_current(det) || det < last_wake_end)) {
        pthread_mutex_unlock(&core_lock);
        return;
    }
    unsigned gen = atomic_load(&stopchk_gen);
    snprintf(name, sizeof name, "%s", model && model[0] ? model : wake_loaded[slot].id);
    int now = !atomic_load(&stop_check) || atomic_load(&alarm_on) || call_was == CALL_RINGING || !voice_local_wake();
    float floor = stopcheck_floor(name);
    if (!now && scored && score < floor) {
        LOGT(LOG_REQUESTS, "stop: %s scored it %.2f, under %.2f: not acted on, the transcript decides\n", name, score, floor);
        pthread_mutex_unlock(&core_lock);
        return;
    }
    if (!now) { stopchk_det = det; stopchk_of = gen; atomic_store(&stopchk_pending, 1); }
    pthread_mutex_unlock(&core_lock);
    if (now) stop_word(&gen);
}

/* capture thread, after ring_put: the voice after a "stop", 20 ms at a time as the ring has it */
static void stop_check_feed(void)
{
    if (atomic_exchange(&stopchk_pending, 0)) {
        pthread_mutex_lock(&core_lock); uint64_t det = stopchk_det, b = last_wake_begin; float talker = keyword_db; stopchk_run = stopchk_of; pthread_mutex_unlock(&core_lock);
        /* the room as the arbitration's score takes it: the half second ending 100 ms before the wake word */
        uint64_t r0 = b > CAP_RATE * 6 / 10 ? b - CAP_RATE * 6 / 10 : 0, r1 = b > CAP_RATE / 10 ? b - CAP_RATE / 10 : 0;
        float room = r1 > r0 && (ring_n <= RING_SAMPLES || r0 >= ring_n - RING_SAMPLES) ? ring_db(r0, r1) : -200;
        if (ring_n > RING_SAMPLES && det < ring_n - RING_SAMPLES) det = ring_n - RING_SAMPLES;
        stopcheck_start(&stopchk, det, talker, room);
        stopchk_at = det; stopchk_on = 1;
    }
    while (stopchk_on && stopchk_at + STOPCHECK_FRAME <= ring_n) {
        uint64_t a = stopchk_at;
        int r = stopcheck_frame(&stopchk, a, STOPCHECK_FRAME, ring_db(a, a + STOPCHECK_FRAME), ring_speech(a, a + STOPCHECK_FRAME));
        stopchk_at += STOPCHECK_FRAME;
        if (r == STOPCHECK_WAIT) continue;
        stopchk_on = 0;
        /* the levels: what the voice was told from by (the talker 1: not known; the room -200: not known) */
        if (r == STOPCHECK_YES) {
            LOGT(LOG_REQUESTS, "stop: the voice ended %d ms after it: said (talker %.0f dBFS, room %.0f)\n",
                 (int)((stopchk.voice_end - stopchk.det) * 1000 / CAP_RATE), stopchk.talker_db, stopchk.floor_db);
            stop_word(&stopchk_run);
        } else LOGT(LOG_REQUESTS, "stop: the voice went on past %d ms: a request, not a stop (talker %.0f dBFS, room %.0f)\n",
                    STOPCHECK_END_MS, stopchk.talker_db, stopchk.floor_db);
    }
}

/* The quietest 10 ms of [a, b) in dBFS, as far as the ring still has them; 1 when it has under half of them.  Frames
 * under -90 dBFS are no room (digital silence: muted mics, a gap of the capture), and no floor lies under -75 dBFS
 * (micgain's FLOOR_MIN_DB): the line stays 6 dB over that, 43 dB under a talker at -26 */
static double ring_floor(uint64_t a, uint64_t b)
{
    uint64_t a0 = a;
    if (ring_n > RING_SAMPLES && a < ring_n - RING_SAMPLES) a = ring_n - RING_SAMPLES;
    if (b > ring_n) b = ring_n;
    if (b <= a || (b - a) * 2 < b - a0) return 1;
    const double none = 32768.0 * 32768.0 * 1e-9, least = 32768.0 * 32768.0 * pow(10, -7.5);
    double low = -1;
    for (uint64_t f = a; f + 160 <= b; f += 160) {
        double p = ring_power(f, f + 160);
        if (p >= none && (low < 0 || p < low)) low = p < least ? least : p;
    }
    return low < 0 ? 1 : 10 * log10(low / (32768.0 * 32768.0));
}

/* Signal to noise of the wake word in dB x 100: the keyword against the half second before it (ending 100 ms ahead, so
 * that an early "begin" does not count the word as noise).  On the processed stream after beamforming, AEC and gain
 * control, the absolute level says less than how far the voice stands out of the room: the Echo the talker is close to
 * and facing hears it clearest.  HASSMIC_TEST_SCORE stands in for it on the PC, where SIGUSR1 plays the detection. */
/* Amazon's own measure of the wake word, which its cloud used to pick the Echo that answers ("ESP"): the energy of the
 * keyword and of the room before it as the front end measures them ("1-mic ESP" in its log).  As stock does it: hand the front end the keyword's place on its clock
 * (the detector's clock marks), then read LASP_CMD_REQUEST_ARBITRATION_JSON: {"voiceEnergy":..,"ambientEnergy":..,..}.  Both
 * through the firmware's tools: 150 ms on the Dots (lipc), 240 and 380 ms on an Echo Show 5 (two service calls; issue
 * #77), so on a thread of its own (afe_thread).  Their ratio in dB x 100 is a signal to noise like our own score below,
 * so Echos without it (older builds, other front ends) still compare.  Reading it also puts the front end into its
 * utterance state and starts its diagnostics (FINDINGS.md "Listening mode"): afe_done() ends both.  0: not available. */
static atomic_int afe_playing;                      /* our own sound was on at the wake word the reading is for */
static int afe_score(long ts, long te, int *score)  /* afe_thread */
{
    char buf[512]; const char *v, *a; long long t0 = mono_ms();
    if (!afe_arbitration(ts, te, buf, sizeof buf)) return 0;
    if (!(v = strstr(buf, "\"voiceEnergy\":")) || !(a = strstr(buf, "\"ambientEnergy\":"))) return 0;
    atomic_store(&afe_asked, 1);
    double voice = atof(strchr(v, ':') + 1), ambient = atof(strchr(a, ':') + 1);
    int heard; *score = scorebias_score(SB_AFE, voice, ambient, atomic_load(&afe_playing), &heard);
    LOGT(LOG_REQUESTS, "wake: front end: voice energy %.0f, ambient %.0f (%lld ms)\n", voice, ambient, mono_ms() - t0);
    if (*score != heard) LOGT(LOG_ARBITRATION, "wake: score %d with this Echo's own sound taken out (%d as heard)\n", *score, heard);
    return 1;
}

static int wake_score(uint64_t begin, uint64_t end, int simulated)
{
    const char *t = getenv("HASSMIC_TEST_SCORE");
    if (simulated && t) return atoi(t);
    uint64_t gap = CAP_RATE / 10, len = CAP_RATE / 2;
    uint64_t ne = begin > gap ? begin - gap : 0, nb = ne > len ? ne - len : 0;
    double w = ring_power(begin, end), n = ring_power(nb, ne), fs = 32768.0 * 32768.0;
    LOGT(LOG_REQUESTS, "wake: level %.1f dBFS over noise %.1f dBFS\n", 10 * log10((w + 1) / fs), 10 * log10((n + 1) / fs));
    int heard, score = scorebias_score(SB_RING, w, n, own_playing(), &heard);
    if (score != heard) LOGT(LOG_ARBITRATION, "wake: score %d from the mic stream with this Echo's own sound taken out (%d as heard)\n", score, heard);
    return score;
}

/* The front end's reading, off the capture thread (issue #77).  On it, the capture stood still for as long as the
 * reading took, and the Echo Show 5's recorder had 160 ms of blocks to fill meanwhile (audio_android.c CAP_NBUF, then
 * 8): the rest was lost, a splice 100-250 ms long in the command right after the wake word, which speech-to-text
 * misheard.  Now the capture goes on into the ring, and the claim goes out once the score is in (score_wait), as late
 * as before; without it after AFE_WAIT_MS, with the mic stream's score (the others' window until learned is 500 ms,
 * arb.c).  A reading left behind still puts the front end into its utterance state: afe_done ends that when no
 * command or call needs it.  One at a time: a wake word while one runs goes without (a service call that hangs
 * costs the score, no longer the capture). */
#define AFE_WAIT_MS 500
static atomic_int afe_got;                          /* its score; INT_MIN: none */
static struct wake_afe afe_clock;                   /* the accepted wake's clock marks, set before the reading starts */
static struct { int own, prio; char kw[64]; } pend;   /* capture thread: the wake word that waits */

static void *afe_thread(void *arg)
{
    int score;
    (void)arg;
    atomic_store(&afe_got, afe_score(afe_clock.start, afe_clock.end, &score) ? score : INT_MIN);
    atomic_store(&afe_busy, 0);                     /* last: once it is 0, afe_asked says what the reading did */
    return NULL;
}

static int afe_start(const struct wake_detection *wake)   /* capture thread: 1 = a reading runs */
{
    pthread_t t;
    if (atomic_load(&afe_busy)) { fprintf(stderr, "wake: the front end's last reading still runs, none for this wake word\n"); return 0; }
    if (!wake->afe_known) return 0;
    afe_clock = wake->afe;
    atomic_store(&afe_playing, own_playing());      /* as the room before the word had it, not as the reading finds it */
    atomic_store(&afe_busy, 1);
    if (pthread_create(&t, NULL, afe_thread, NULL)) { atomic_store(&afe_busy, 0); return 0; }
    pthread_detach(t);
    return 1;
}

/* Kiosk Satellite's measure of a wake word, for arb.c's Kiosk Satellite mode (docs/kiosk-arbitration.md, "Score"): of the
 * last 3 s the wake word engine heard, in 20 ms frames of dBFS, the mean of the 10 loudest frames of the last 1.5 s
 * (the wake word) over the frame at the 20th percentile of all 3 s (the room), that floor never under -75 dBFS; dB x 100.
 * Loudness, nothing else: the Echo the talker is closest to and facing wins, as with the front end's energies.
 * micAsr runs about 30 dB under the level speech-to-text expects (micgain.c): a quiet room's floor would sit on their
 * -75 dBFS clamp and shorten our margin against a kiosk's, whose Android mic runs at speech level.  So the frames are
 * lifted by KIOSK_LIFT_DB first, which leaves a floor above the clamp untouched and the margin a plain signal to noise.
 * A guess from that 30 dB: not yet measured next to a kiosk.  INT_MIN: less than 3 s heard (a kiosk then answers
 * without a claim).  HASSMIC_TEST_SCORE stands in for it on the PC, as for wake_score. */
#define KIOSK_LIFT_DB 30

static int cmp_desc(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x < y) - (x > y); }

static int kiosk_score(uint64_t end, int simulated)
{
    enum { FRAME = CAP_RATE / 50, NF = 150, RECENT = 75, LOUD = 10 };
    const char *t = getenv("HASSMIC_TEST_SCORE");
    double db[NF], s[NF], speech = 0, floor_;
    if (simulated && t) return atoi(t);
    if (end > ring_n) end = ring_n;
    if (end < (uint64_t)FRAME * NF || ring_n - end + (uint64_t)FRAME * NF > RING_SAMPLES) return INT_MIN;
    for (int i = 0; i < NF; i++) {
        uint64_t a = end - (uint64_t)(NF - i) * FRAME;
        db[i] = 10 * log10(ring_power(a, a + FRAME) / (32768.0 * 32768.0) + 1e-10) + KIOSK_LIFT_DB;
    }
    memcpy(s, db + NF - RECENT, sizeof s[0] * RECENT);
    qsort(s, RECENT, sizeof s[0], cmp_desc);
    for (int i = 0; i < LOUD; i++) speech += s[i] / LOUD;
    memcpy(s, db, sizeof s);
    qsort(s, NF, sizeof s[0], cmp_desc);
    floor_ = s[NF - 1 - NF / 5];                        /* sorted loudest first: a fifth of the frames are quieter */
    if (floor_ < -75) floor_ = -75;
    LOGT(LOG_ARBITRATION, "wake: kiosk score: wake word %.1f dBFS over room %.1f dBFS (both +%d dB)\n", speech, floor_, KIOSK_LIFT_DB);
    return (int)lround((speech - floor_) * 100);
}

/* lock held.  Mic audio to the pipeline: our own sounds taken out if switched on (earsup.h), noise reduction if
 * switched on, then brought to speech level.  at: the capture clock of the first sample (the ring's index).
 * - The wake word just before it sets the gain to start with (from up to 3 s back), and RNNoise first hears the second
 *   of room and wake word ahead of the command, so that it does not start on the first word.
 * - Our own wake sound is still in the stream after the echo canceller: +21 dB over the floor in micRaw, +4 to +8 dB in
 *   micAsr (4 triggers, 2026-09-30), as loud as a quiet talker.  The gain took it for speech and came down for the
 *   command behind it (-32 instead of -26 dBFS in Home Assistant's recording), so it holds still while a sound plays,
 *   and over audio earsup held back across one.  sound: this audio has one in it (sound_in, earsup). */
static void send_out(const int16_t *pcm, size_t n, uint64_t at, int sound)
{
    static int16_t out[1024 + MICDENOISE_FRAME];
    static int16_t quiet[1024];
    static float fout[1024 + MICDENOISE_FRAME];
    /* -D: the reply is our own sound too.  The echo canceller leaves a trace of it that the gain would bring up to
     * speech level (up to +36 dB), and the client would answer it as the talker */
    int own = sound || (voice_duplex() && atomic_load(&tts_on));
    /* not in the pauses of its stream.  By when this audio was captured, not by now: behind the ring (tx_pump, noise
     * reduction catching up) the reply's last seconds go out after it was heard, and its trace would be turned up */
    long long heard = mono_ms() - (long long)(cap_clock() - at) * 1000 / CAP_RATE;
    mic_gain.hold = own && (sound || heard < atomic_load(&tts_heard_until));
    micend_run(&mic_end, pcm, n, own);                  /* the level as heard, before the gain; heard_end() acts on it */
    switch (wakeauto_run(&wake_auto, pcm, n, own)) {    /* setting wake_sound "auto" */
    case WAKEAUTO_PAUSE:
        /* the run listens on (Home Assistant waits 15 s for speech to begin): the sound now, in the pause */
        if (!no_earcons && use_earcon == WAKE_SOUND_AUTO && state == LISTENING) {
            LOGT(LOG_REQUESTS, "wake sound: nothing said within %d ms of the wake word, played (silence to Home Assistant while it sounds)\n", WAKEAUTO_WAIT_MS);
            atomic_fetch_or(&sounds_pending, AUTO_WAKE_SOUND);
            /* the pause goes on past the sound: it is shortened for as long after it as people take to speak */
            pausemove_extend(&pause_mv, at + n + PAUSE_AFTER_SOUND);
        }
        break;
    case WAKEAUTO_SPEECH: LOGT(LOG_REQUESTS, "wake sound: speech followed the wake word, none\n"); break;
    }
    uint64_t auto_to = (uint64_t)atomic_load(&auto_wake_span.to);
    uint64_t auto_from = (uint64_t)atomic_load(&auto_wake_span.from);
    while (n) {
        size_t k = n < 1024 ? n : 1024, m = k;
        const int16_t *src = pcm;
        uint64_t from = at > auto_from ? at : auto_from;
        uint64_t to = at + k < auto_to ? at + k : auto_to;
        if (from < to) {
            memcpy(quiet, pcm, k * sizeof *quiet);
            memset(quiet + (from - at), 0, (to - from) * sizeof *quiet);
            src = quiet;
        }
        if (mic_denoise) {
            struct timespec t0, t1;
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t0);
            m = denoise_run(src, k, fout);
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t1);
            denoise_ns += (t1.tv_sec - t0.tv_sec) * 1000000000LL + t1.tv_nsec - t0.tv_nsec; denoise_frames += m / MICDENOISE_FRAME;
        }
        if (m) {
            if (mic_denoise) micgain_run_f(&mic_gain, fout, out, m);
            else micgain_run(&mic_gain, src, out, m);
            mic_out(out, m * 2);
            double e = 0; for (size_t i = 0; i < m; i++) e += (double)out[i] * out[i];   /* the band's listening bar */
            int db10 = e > 0 ? (int)lround(100 * log10(e / m / (32768.0 * 32768.0))) : -1000;
            ring_level(db10); screen_level(db10);
        }
        pcm += k; n -= k; at += k;
    }
}

/* Whether audio has our sound in it, by when it was captured: the replay goes out later than that, so what plays now
 * says nothing of it.  Held from ahead of a sound, a command said in one breath kept the gain of the quieter wake word
 * (issue #82, Dot 2: +17..+31 dB), each frame on the peak limit; not held after one that is over (a slow aligner), the
 * sound fed the talker's level.  A Drop In's ring and a timer's tone are not in it, as before: both stop for a pipeline */
static int sound_in(uint64_t at, size_t n)
{
    for (size_t i = 0; i < sizeof sound_spans / sizeof *sound_spans; i++)
        if (at < (uint64_t)atomic_load(&sound_spans[i].to) && at + n > (uint64_t)atomic_load(&sound_spans[i].from)) return 1;  /* to first: sound_start */
    return 0;
}

/* lock held: a pause after the wake word (pausemove.h): how sure it is that a 10 ms frame of the capture is voice, 0
 * to 100.  The higher of two: the level over the room's floor (0 up to the floor + 3 dB, 50 at + 6, 100 from + 9: the
 * line the first build drew at + 6, under which soft onsets and fading ends did not lie, measured: pausemove.h), and
 * Amazon's DNN VAD (its probability in four steps: 0, 50, 80, 100; none on the Shows, the PC).  The floor is the
 * quietest 10 ms of the 1.5 s before the replay: not micgain's, the last request's, maybe hours ago in another room's
 * noise (one louder then put soft onsets under the line), and after noise reduction where it is on (6-12 dB under
 * what the ring has).  Never 50 nearer than PAUSE_UNDER_WORD under the word's own level (mic_begin).  Our own sounds:
 * PAUSEMOVE_OWN (their echo is no talker, but may lie over one: kept as voice), but the wake sound "auto" played in the
 * pause: silence as Home Assistant gets it (send_out), so nothing is lost by shortening it with the pause around it.  A frame the ring no longer has: 100, unknown.  The
 * level as heard, before the gain, which moves */
static int pause_conf(void *arg, uint64_t from, uint64_t to)
{
    (void)arg;
    if (sound_in(from, (size_t)(to - from))) {
        if (from < (uint64_t)atomic_load(&auto_wake_span.to) && to > (uint64_t)atomic_load(&auto_wake_span.from)) return 0;
        return PAUSEMOVE_OWN;
    }
    if (to > ring_n || (ring_n > RING_SAMPLES && from < ring_n - RING_SAMPLES)) return 100;
    double db = 10 * log10(ring_power(from, to) / (32768.0 * 32768.0) + 1e-10);
    double c = (db - pause_lo_db) / 6 * 100;
    static const int vad_conf[] = { 0, 50, 80, 100 };
    int v = ring_vad(from, to);
    if (v >= 0 && v <= 3 && vad_conf[v] > c) c = vad_conf[v];
    return c <= 0 ? 0 : c >= 100 ? 100 : (int)c;
}
static void pause_out(void *arg, const int16_t *pcm, size_t n) { (void)arg; mic_put(pcm, n * 2); }
static void pause_told(void)                        /* lock held: once a run, what came of it */
{
    if (pause_said || pause_mv.state != PAUSEMOVE_DONE) return;
    pause_said = 1;
    if (pause_mv.removed)
        LOGT(LOG_REQUESTS, "wake word in the request: the pause after it shortened by %llu ms\n",
                (unsigned long long)(pause_mv.removed * 1000 / CAP_RATE));
    else LOGT(LOG_REQUESTS, "wake word in the request: no pause after it to shorten\n");
}
/* lock held: the audio after this is not the next of what was held (dropped, skipped): what is held goes now, as it
 * was, and nothing more is shortened, since its samples would be taken for the wrong part of the capture */
static void pause_break(const char *why)
{
    if (!pausemove_active(&pause_mv)) return;
    LOGT(LOG_REQUESTS, "wake word in the request: %s, the rest of the pause after it left as it is\n", why);
    pausemove_flush(&pause_mv);
    pause_told();
}

/* lock held: a pipeline's (or a changed setting's) first audio is at: the gain, the end and noise reduction start
 * there.  RNNoise first hears the ring's second before it (warm_pos, warm_end: tx_pump), local wake word only */
static void mic_begin(uint64_t at)
{
    /* a changed setting mid-run: earsup_reset below drops what it holds and RNNoise starts again, so the samples
     * counted no longer match the capture (pause_break) */
    mic_fresh = 0;
    pause_break("the microphone's settings changed");
    long long heard_at = run_word.end ? run_word.heard_at : last_wake_ms;
    float level = run_word.end ? run_word.db : keyword_db;
    micgain_start(&mic_gain, mono_ms() - heard_at < 3000 ? level : 1);
    mic_gain.limit_stays = 1;                       /* people speak on over the wake sound */
    static const int denoise_db[] = { 0, 6, 9, 12 };
    const int lg = log_on(LOG_REQUESTS);                /* one look for the line's pieces */
    if (lg) fprintf(stderr, "mic gain: talker %.1f dBFS, gain %+.1f dB", micgain_talker_db(&mic_gain), mic_gain.gain_db);
    if (lg && mic_denoise) fprintf(stderr, ", noise reduction %d dB", denoise_db[mic_denoise]);
    micend_start(&mic_end, voice->end ? end_mode : MICEND_OFF, micgain_talker_db(&mic_gain), at, ring_speech);
    if (talker_from > at) mic_end.from = talker_from;   /* the wake word sent too: not the request's speech yet */
    mic_gain.talker_min_db = mic_end.mode ? mic_end.talker_db - micend_margin(mic_end.mode) : -1000;   /* nor the gain's */
    if (lg && mic_end.mode) fprintf(stderr, ", end heard here: %s", micend_names[mic_end.mode]);
    if (wake_auto_armed) {                          /* once a run: a changed setting starts the gain again, not this */
        wake_auto_armed = 0;
        wakeauto_start(&wake_auto, micgain_talker_db(&mic_gain), mic_gain.noise_db, at, talker_from > at ? talker_from : at,
                       WAKEAUTO_WAIT_MS, ring_speech);
        if (lg) fprintf(stderr, ", wake sound after a pause only");
    }
    if (pause_armed) {                              /* once a run, as wake_auto */
        pause_armed = 0;
        /* only with the word's level (the PC's SIGUSR1 has none) and its end found after the replay's start */
        double floor = ring_floor(at > PAUSE_FLOOR_LOOK ? at - PAUSE_FLOOR_LOOK : 0, at);
        if (pause_word_db <= 0 && talker_from > at && floor <= 0) {
            /* and never within PAUSE_UNDER_WORD of the word: a room that loud (a TV, music's echo, someone talking
             * before the word; the Shows have no VAD bits to say speech) had its line where a command's soft onset
             * lies.  The corpus measured the room 29 dB under the talker, the line 23 */
            double half = floor + 6 < pause_word_db - PAUSE_UNDER_WORD ? floor + 6 : pause_word_db - PAUSE_UNDER_WORD;
            pause_lo_db = (float)(half - 3);
            pausemove_start(&pause_mv, at, talker_from, pause_conf, pause_out, NULL);
            if (lg) fprintf(stderr, ", a pause after the word is shortened (room %.0f dBFS, sure of the room under %.0f)", floor, pause_lo_db);
        }
    }
    if (lg) fprintf(stderr, "\n");
    warm_pos = warm_end = 0;
    if (mic_denoise) {
        micdenoise_reset(denoise_db[mic_denoise]);
        if (local_engine_needed()) { warm_pos = owned_sample(at > CAP_RATE ? at - CAP_RATE : 0); warm_end = at; }
    }
    earsup_reset();
}

static void send_mic(const int16_t *pcm, size_t n, uint64_t at)
{
    if (mic_fresh) mic_begin(at);
    while (n) {
        size_t k = n < 1024 ? n : 1024, m;
        const int16_t *p; int held_sound;
        unsigned drops = earsup_dropped();
        m = earsup_run(pcm, k, at, &p, &held_sound);
        if (earsup_dropped() != drops) pause_break("wake sound removal dropped audio");
        if (m) {
            uint64_t out_at = held_sound ? at + k - m : at;
            send_out(p, m, out_at, held_sound || sound_in(out_at, m));
        }
        pcm += k; n -= k; at += k;
    }
}

/* capture thread, lock held: the pipeline's audio from the ring, [tx_pos, ring_n), noise reduction's warm-up first, as
 * far as this thread's share allows (tx_credit_ns: half of each block's time, TX_BURST_NS banked at most).  It went in
 * one block: with RNNoise on a Dot 2 (1.8 ms a 10 ms frame) its warm-up of 1 s and a wake word in the request (1.1 s of
 * replay and the tail) held the capture ~0.4 s, and the mixer dropped 80-192 ms of micAsr right after the word (issue
 * #261).  Behind, it goes on in the next blocks faster than real time (that Dot 2: 2.75 times at half the thread) and
 * catches up within a second or two; the ring holds 8 s (4 until wake word clips, issue #356: a pipeline 4 to 8 s
 * behind now gets that audio where it lost it).  On a PC all of it still goes in the first block.
 * In send_mic's pieces of 1024 counted from where the stream starts, the ring's wrap copied over: the blocks Home
 * Assistant gets are the same wherever the ring wraps and wherever the share stops (only between pieces).  Cut at the
 * wrap they were not (2048 + 448 + 2048 + 1152 bytes in place of 2048 + 2048 + 1600 for one replay): a wake word 4 s
 * after the start, on a CI runner slower to start than a PC, put the wrap into the replay, and fake_ha_esphome.py, which
 * finds the replay's end by the block sizes, failed there only */
#define TX_BURST_NS 50000000LL
static long long tx_credit_ns = TX_BURST_NS;        /* capture thread */
static long long mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
/* behind by more: the whole of each block's time.  A request starts up to ~2.6 s behind (1 s of warm-up, the wake
 * word's 1.1 s in the request, 0.5 s of its tail looked for), and the ring holds 8 */
#define TX_FAR (CAP_RATE * 3)
static void tx_pump(size_t block)
{
    static int16_t piece[1024];
    static long lag = -1;                           /* tests: HASSMIC_FAKE_TX_LAG, ms the stream stays behind the ring */
    if (lag < 0) { const char *e = getenv("HASSMIC_FAKE_TX_LAG"); lag = e ? atol(e) * (CAP_RATE / 1000) : 0; if (lag < 0) lag = 0; }
    uint64_t upto = ring_n > (uint64_t)lag ? ring_n - (uint64_t)lag : 0;
    uint64_t oldest = ring_n > RING_SAMPLES ? ring_n - RING_SAMPLES : 0;
    tx_pos = owned_sample(tx_pos);
    if (tx_pos < oldest) {                          /* never on a model it was measured on: 4 s behind */
        fprintf(stderr, "mic: %llu ms the ring no longer holds left out\n", (unsigned long long)((oldest - tx_pos) * 1000 / CAP_RATE));
        pause_break("the ring's audio jumped");
        tx_pos = oldest;
    }
    if (mic_fresh) mic_begin(tx_pos);
    if (warm_pos < warm_end && warm_pos < oldest) warm_pos = oldest < warm_end ? oldest : warm_end;
    /* where half of the thread is not enough (a slower CPU, RNNoise and more beside it), the live stream would never
     * catch up and the ring's end drop it every 4 s: past TX_FAR the share is the block's time, as before #261 */
    uint64_t behind = (warm_pos < warm_end ? warm_end - warm_pos : 0) + (ring_n - tx_pos);    /* warm_end 0 or long past: none */
    if (behind > TX_FAR) {
        tx_credit_ns += (long long)block * 1000000000LL / CAP_RATE / 2;
        if (tx_credit_ns > TX_BURST_NS) tx_credit_ns = TX_BURST_NS;
        if (!tx_far_said) { fprintf(stderr, "mic: %llu ms behind the live stream, too slow for noise reduction here\n", (unsigned long long)(behind * 1000 / CAP_RATE)); tx_far_said = 1; }
    }
    long long t0 = mono_ns();
    /* without noise reduction it is cheap (copies, the gain): all of it at once, as before, so that a thread held up
     * between two pieces (a loaded CI runner) never splits a replay whose end tests find by the block sizes */
    while ((tx_credit_ns > 0 || !mic_denoise) && !mic_end.ended && (warm_pos < warm_end || tx_pos < upto)) {
        if (warm_pos < warm_end) {
            size_t o = warm_pos % RING_SAMPLES, k = warm_end - warm_pos < 1024 ? (size_t)(warm_end - warm_pos) : 1024;
            if (k > RING_SAMPLES - o) k = RING_SAMPLES - o;
            denoise_run(ring + o, k, NULL);
            warm_pos += k;
        } else {
            size_t n = upto - tx_pos < 1024 ? (size_t)(upto - tx_pos) : 1024;
            for (size_t i = 0; i < n; i++) piece[i] = ring[(tx_pos + i) % RING_SAMPLES];
            send_mic(piece, n, tx_pos);
            tx_pos += n;
        }
        long long t1 = mono_ns(); tx_credit_ns -= t1 - t0; t0 = t1;
    }
    /* a debt no deeper than a burst: a send that blocked (TCP) is no work of ours to pay back, and paid back it
     * starved the stream for twice its time, past the ring's 4 s after a stall of 1.3 s */
    if (tx_credit_ns < -TX_BURST_NS) tx_credit_ns = -TX_BURST_NS;
    long long now = mono_ms();
    if (warm_pos < warm_end || tx_pos < ring_n) { if (!tx_behind_ms) tx_behind_ms = now; }
    else if (tx_behind_ms) {
        LOGT(LOG_REQUESTS, "mic: the ring's audio caught up with the live stream after %lld ms\n", now - tx_behind_ms);
        tx_behind_ms = 0;
    }
}

/* Each slot's wake word aligner (wakealign.h): the file for the word the slot holds in the language spoken here
 * (align_resolve), next to our binary (scripts/bundle.sh) or in $HASSMIC_WAKEALIGN.  Capture thread: looked up at
 * every detection, loaded when the file to use changed (the time zone comes from Home Assistant after the start, the
 * language from the page).  NULL: none for that word, the replay starts by wordtail.h's rule */
static struct wakealign *wake_align[WAKE_SLOTS];
static struct core_wake_word align_word[WAKE_SLOTS];        /* capture thread: what each slot holds */
static char align_file[WAKE_SLOTS][600];                    /* and the file its aligner came from, "" none */
static int align_stale[WAKE_SLOTS];                         /* capture thread: wake_align[slot] is a word's the slot no
                                                             * longer holds, kept while a run may use it */

static atomic_int align_busy;                       /* align_thread runs on one of them */

/* wake_open_word (capture thread): the slot holds w now.  The old word's aligner goes at once, unless a run uses it:
 * then align_resolve frees it when the run is over (waiting here would hold up the capture, issue #77); until then it
 * is never run (align_ahead resolves first) and word_tail_end goes by the level */
static void wake_align_load(int slot, const struct core_wake_word *w)
{
    align_word[slot] = *w; align_file[slot][0] = 0; align_stale[slot] = 0;
    if (atomic_load(&align_busy)) { align_stale[slot] = 1; return; }
    wakealign_free(wake_align[slot]); wake_align[slot] = NULL;
}

/* The aligner has models for loc's language (tools/wakealign/build.sh LOCALES: a language added there goes here too,
 * or its files are never picked) */
static int align_lang(const char *loc)
{
    static const char *const have[] = { "de", "en", "fr", "es", "ja" };
    for (size_t i = 0; i < sizeof have / sizeof *have; i++) if (!strncmp(loc, have[i], 2) && (!loc[2] || loc[2] == '-')) return 1;
    return 0;
}

/* The language spoken here, as a locale: the page's speech_language, else the time zone Home Assistant gave where it is
 * known (clock.c clock_zone: the Wi-Fi's country's, or the one set; a German speaker's "Alexa" with the English wake word is found far better with German sounds,
 * settings.c SPEECH_LANG), else the word's own ("computer-en-US"); "" when none of them says.  A language picked on the
 * page in the zone's variety of it where the zone has one (en in London: en-GB).  For the aligner (aligner 1) a
 * language it has no model for counts as unsaid, both as the setting and as the zone's: it goes on as before those
 * languages were listed (issue #176: Brazil's zones fall into "America/", en-US, and alexa-pt-BR is aligned with
 * English sounds again, where pt-BR found no file and the word's own pt-BR none either) */
static void speech_locale(const struct core_wake_word *w, int aligner, char *out, size_t cap)
{
    /* every one of settings.c's speech_langs; from "it" the aligner has no model (the screen's date speaks them) */
    static const char *const langs[][2] = { { "de", "de-DE" }, { "en", "en-US" }, { "fr", "fr-FR" }, { "es", "es-ES" }, { "ja", "ja-JP" },
        { "it", "it-IT" }, { "pt", "pt-PT" }, { "nl", "nl-NL" }, { "sv", "sv-SE" }, { "da", "da-DK" }, { "nb", "nb-NO" },
        { "fi", "fi-FI" }, { "pl", "pl-PL" }, { "ro", "ro-RO" } };
    /* the first that matches: a zone by its whole name, or every zone in a folder ("America/"); never by prefix
     * (7f0caba's "America/Bahia" caught Mexico's America/Bahia_Banderas, tz.c's pick for CST6: a Portuguese date) */
    static const char *const zones[][2] = {
        { "Europe/Berlin", "de-DE" }, { "Europe/Vienna", "de-DE" }, { "Europe/Zurich", "de-DE" }, { "Europe/Busingen", "de-DE" },
        { "Europe/Vaduz", "de-DE" }, { "Europe/Paris", "fr-FR" }, { "Europe/Monaco", "fr-FR" }, { "Europe/Madrid", "es-ES" },
        { "Atlantic/Canary", "es-ES" }, { "Africa/Ceuta", "es-ES" }, { "America/Mexico_City", "es-MX" }, { "America/Monterrey", "es-MX" },
        { "America/Tijuana", "es-MX" }, { "America/Cancun", "es-MX" }, { "America/Merida", "es-MX" }, { "America/Chihuahua", "es-MX" },
        { "America/Mazatlan", "es-MX" }, { "America/Hermosillo", "es-MX" }, { "America/Bahia_Banderas", "es-MX" },
        { "America/Matamoros", "es-MX" }, { "America/Ojinaga", "es-MX" }, { "America/Ciudad_Juarez", "es-MX" },
        { "America/Ensenada", "es-MX" }, { "America/Santa_Isabel", "es-MX" }, { "Mexico/", "es-MX" },
        /* the rest of Spanish-speaking America: Latin American Spanish, Mexico's (es-MX: seseo, as there; the aligner
         * has no other), not "America/"'s English, which a Spanish "Alexa" in Buenos Aires was aligned with.  Every
         * zone.tab line of those countries (Chile's Coyhaique from tzdata 2025b) and the old names linked to them
         * (America/Buenos_Aires...: a zone set on the Echo before is kept by its name) */
        { "America/Argentina/", "es-MX" }, { "America/Buenos_Aires", "es-MX" }, { "America/Catamarca", "es-MX" },
        { "America/Cordoba", "es-MX" }, { "America/Jujuy", "es-MX" }, { "America/Mendoza", "es-MX" }, { "America/Rosario", "es-MX" },
        { "America/La_Paz", "es-MX" }, { "America/Santiago", "es-MX" }, { "America/Punta_Arenas", "es-MX" },
        { "America/Coyhaique", "es-MX" }, { "Pacific/Easter", "es-MX" }, { "Chile/", "es-MX" }, { "America/Bogota", "es-MX" },
        { "America/Costa_Rica", "es-MX" }, { "America/Havana", "es-MX" }, { "Cuba", "es-MX" }, { "America/Santo_Domingo", "es-MX" },
        { "America/Guayaquil", "es-MX" }, { "Pacific/Galapagos", "es-MX" }, { "America/El_Salvador", "es-MX" },
        { "America/Guatemala", "es-MX" }, { "America/Tegucigalpa", "es-MX" }, { "America/Managua", "es-MX" },
        { "America/Panama", "es-MX" }, { "America/Asuncion", "es-MX" }, { "America/Lima", "es-MX" },
        { "America/Montevideo", "es-MX" }, { "America/Caracas", "es-MX" }, { "America/Puerto_Rico", "es-MX" }, { "Asia/Tokyo", "ja-JP" },
        /* languages the aligner has no model for (it skips them: align_lang), for the screen's date
         * (core_speech_language); Brazil's zones before "America/" */
        { "Europe/Rome", "it-IT" }, { "Europe/San_Marino", "it-IT" }, { "Europe/Vatican", "it-IT" }, { "Europe/Lisbon", "pt-PT" },
        { "Atlantic/Madeira", "pt-PT" }, { "Atlantic/Azores", "pt-PT" }, { "America/Sao_Paulo", "pt-BR" }, { "America/Bahia", "pt-BR" },
        { "America/Fortaleza", "pt-BR" }, { "America/Recife", "pt-BR" }, { "America/Belem", "pt-BR" }, { "America/Manaus", "pt-BR" },
        { "America/Cuiaba", "pt-BR" }, { "America/Campo_Grande", "pt-BR" }, { "America/Maceio", "pt-BR" }, { "America/Araguaina", "pt-BR" },
        { "America/Porto_Velho", "pt-BR" }, { "America/Boa_Vista", "pt-BR" }, { "America/Santarem", "pt-BR" },
        { "America/Rio_Branco", "pt-BR" }, { "America/Noronha", "pt-BR" }, { "America/Eirunepe", "pt-BR" }, { "Brazil/", "pt-BR" },
        { "Europe/Amsterdam", "nl-NL" }, { "Europe/Stockholm", "sv-SE" }, { "Europe/Copenhagen", "da-DK" }, { "Europe/Oslo", "nb-NO" },
        { "Europe/Helsinki", "fi-FI" }, { "Europe/Warsaw", "pl-PL" }, { "Poland", "pl-PL" }, { "Europe/Bucharest", "ro-RO" },
        { "Europe/Chisinau", "ro-RO" }, { "Europe/Tiraspol", "ro-RO" },
        { "Europe/London", "en-GB" }, { "Europe/Dublin", "en-GB" }, { "Australia/", "en-AU" }, { "Asia/Kolkata", "en-IN" },
        { "Asia/Calcutta", "en-IN" }, { "Canada/", "en-CA" }, { "America/", "en-US" }, { "US/", "en-US" } };
    const char *l = settings_speech_language(), *zl = NULL; char zone[100]; size_t ln = strlen(l);
    out[0] = 0;
    clock_zone(zone, sizeof zone);
    for (size_t i = 0; zone[0] && !zl && i < sizeof zones / sizeof *zones; i++) {
        size_t zn = strlen(zones[i][0]);
        if (!strncmp(zone, zones[i][0], zn) && (zones[i][0][zn - 1] == '/' || !zone[zn]) && (!aligner || align_lang(zones[i][1]))) zl = zones[i][1];
    }
    /* a language picked: the zone's variety of it where the zone has one (English in London: en-GB's dictionary) */
    if (ln && zl && !strncmp(zl, l, ln) && zl[ln] == '-') { snprintf(out, cap, "%s", zl); return; }
    for (size_t i = 0; ln && i < sizeof langs / sizeof *langs; i++)
        if (!strcmp(l, langs[i][0]) && (!aligner || align_lang(langs[i][1]))) { snprintf(out, cap, "%s", langs[i][1]); return; }
    if (zl) { snprintf(out, cap, "%s", zl); return; }
    const char *dash = strchr(w->id, '-');
    if (dash && wake_is_vendor(w->manifest)) snprintf(out, cap, "%s", dash + 1);     /* a microWakeWord or a plugin's id is a name, no locale */
}

void core_speech_language(char *out, size_t cap)
{
    struct core_wake_word none; char loc[16];
    memset(&none, 0, sizeof none);                  /* no word: the setting or the zone only */
    speech_locale(&none, 0, loc, sizeof loc);
    snprintf(out, cap, "%.*s", (int)strcspn(loc, "-"), loc);
}

static void align_resolve(int slot)                 /* capture thread */
{
    /* locales whose words are made of the same models and dictionary as another's (tools/wakealign/build.sh): its files */
    static const char *const same[][2] = { { "en-CA", "en-US" }, { "en-AU", "en-GB" }, { "fr-CA", "fr-FR" } };
    char dir[300], loc[16], word[64], cand[2][600]; const char *env = getenv("HASSMIC_WAKEALIGN"); int n = 0;
    const struct core_wake_word *w = &align_word[slot];
    if (!w->id[0]) return;
    if (env) snprintf(dir, sizeof dir, "%s", env);
    else {
        char *slash; ssize_t l = readlink("/proc/self/exe", dir, sizeof dir - 1);
        if (l <= 0) return;
        dir[l] = 0; if ((slash = strrchr(dir, '/'))) *slash = 0;
    }
    speech_locale(w, 1, loc, sizeof loc);
    if (!wake_is_vendor(w->manifest)) {             /* a microWakeWord model or a plugin's word by its name: "Okay Nabu" -> okay_nabu */
        size_t k = 0;
        for (const char *c = w->name; *c && k < sizeof word - 1; c++) word[k++] = isalnum((unsigned char)*c) ? (char)tolower((unsigned char)*c) : '_';
        word[k] = 0;
    } else snprintf(word, sizeof word, "%.*s", (int)strcspn(w->id, "-"), w->id);      /* Amazon's: "computer-en-US" -> computer */
    /* the language spoken, else the word's own (the firmware's "alexa" and microWakeWord's are English) */
    const char *dash = strchr(w->id, '-'), *own = wake_is_vendor(w->manifest) && dash ? dash + 1 : "en-US", *locs[2] = { loc, own };
    for (int i = 0; i < 2; i++) {
        const char *l = locs[i];
        for (size_t k = 0; k < sizeof same / sizeof *same; k++) if (!strcmp(l, same[k][0])) l = same[k][1];
        if (l[0]) snprintf(cand[n++], sizeof cand[0], "%s/%s-%s.wa", dir, word, l);
    }
    const char *pick = "";
    for (int i = 0; i < n && !*pick; i++) if (!access(cand[i], R_OK)) pick = cand[i];
    if (!align_stale[slot] && !strcmp(pick, align_file[slot])) return;
    wakealign_free(wake_align[slot]); wake_align[slot] = NULL; align_stale[slot] = 0;
    snprintf(align_file[slot], sizeof align_file[slot], "%.599s", pick);
    /* the word's name is the owner's (microWakeWord) or a plugin's: marked by its manifest, core_lock not held here */
    if (*pick && (wake_align[slot] = wakealign_load(pick)) && log_on(LOG_REQUESTS))
        log_marked_f(wake_word_mark(w->manifest), "wake: %s aligned by %s (%-s spoken)", w->id, pick, loc[0] ? loc : "?");
}

/* The aligner's run, off the capture thread as the front end's reading is (issue #77: on it the capture stood still,
 * and the Echo Show 5's recorder lost what came meanwhile): 4 ms for the window on the PC, 0.2 s under qemu-arm, and
 * the speaker adaptation's update after it more again.  The capture goes on into the ring; the replay waits for the
 * answer (align_done) as it waits for the window.  One run at a time: a wake word while one runs goes by the level.
 * Speaker adaptation (wakealign.h, setting wake_word_adaptation): one household's statistics per feature space (a
 * language's models share one), state/wakealign-<space>.adapt, written at most every 10 minutes; the run aligns with
 * the transform where there is one and falls back to the plain alignment when that finds nothing near Pryon's end, and
 * what it settled on is added.  Online on the 220 German requests (each with what the ones before taught): 158 ->
 * 163; on 75 English ones in German voices: 48 -> 53 */
static uint64_t align_key;                          /* capture thread: the wake word a run was started (or given up) for */
static uint64_t align_skipped;                      /* capture thread: one that got none (a run busy, no thread): by the level */
static _Atomic uint64_t align_done;                 /* the one whose answer is in align_at, align_ms (set before it) */
static int64_t align_at; static long long align_ms;
static struct { const struct wakealign *wa; int16_t win[WAKEALIGN_BEFORE + WAKEALIGN_AFTER]; size_t n; uint64_t from, end, stop; int adapt; } job;
/* align_thread's: a household's statistics per feature space in memory (557 KB each), one per acoustic model of
 * tools/wakealign/build.sh; past that the one used longest ago makes room, saved first */
#define ADAPT_SPACES 5
static struct { struct wakealign_adapt *ad; long long saved_ms, used_ms; int saved_at; } adapts[ADAPT_SPACES];

static void adapt_save(int i)                       /* align_thread: adapts[i] to state/, if it learnt since */
{
    char name[64], p[300]; struct wakealign_adapt *ad = adapts[i].ad;
    if (!ad || ad->requests == adapts[i].saved_at) return;
    snprintf(name, sizeof name, "wakealign-%016llx.adapt", (unsigned long long)ad->space); state_file(p, sizeof p, name);
    if (!wakealign_adapt_save(ad, p)) { adapts[i].saved_ms = mono_ms(); adapts[i].saved_at = ad->requests; }
}

static int adapt_for(uint64_t space)                /* align_thread: the slot of the household's statistics in space, -1 */
{
    int i, at = -1; char name[64], p[300];
    if (!space) return -1;
    for (i = 0; i < ADAPT_SPACES; i++) if (adapts[i].ad && adapts[i].ad->space == space) { adapts[i].used_ms = mono_ms(); return i; }
    for (i = 0; i < ADAPT_SPACES; i++) {            /* a free slot, else the one used longest ago */
        if (!adapts[i].ad) { at = i; break; }
        if (at < 0 || adapts[i].used_ms < adapts[at].used_ms) at = i;
    }
    if (adapts[at].ad) { adapt_save(at); free(adapts[at].ad); adapts[at].ad = NULL; }
    if (!(adapts[at].ad = calloc(1, sizeof *adapts[at].ad))) return -1;
    struct wakealign_adapt *ad = adapts[at].ad;
    ad->space = space;
    snprintf(name, sizeof name, "wakealign-%016llx.adapt", (unsigned long long)space); state_file(p, sizeof p, name);
    if (!wakealign_adapt_load(ad, p)) LOGT(LOG_REQUESTS, "wake: speaker adaptation from %d requests (%s)\n", ad->requests, name);
    adapts[at].saved_ms = adapts[at].used_ms = mono_ms(); adapts[at].saved_at = ad->requests;
    return at;
}

static int align_near(int64_t at) { return at >= (int64_t)job.end - CAP_RATE * 2 / 5 && at <= (int64_t)job.stop; }

static void align_said(char *s, size_t n, long e)   /* e: in the window, -1 none */
{
    if (e < 0) snprintf(s, n, "none");
    else snprintf(s, n, "%+lld ms", ((long long)job.from + e - (long long)job.end) * 1000 / CAP_RATE);
}

static void *align_thread(void *arg)
{
    (void)arg;
    long long t0 = mono_ms();
    int slot = job.adapt ? adapt_for(wakealign_space(job.wa)) : -1;
    struct wakealign_adapt *ad = slot >= 0 ? adapts[slot].ad : NULL;
    int adapted = 0; long e = -1, by_adapt = -1;
    /* the word's end against Pryon's in the 220 requests of wakealign.h: 250 ms before to 450 ms after; further off is
     * a misalignment (the PC's SIGUSR1 has no word there: 1 s before).  Tighter than -400 ms loses words: over 200 ms
     * of the command cut in 67 of 4586 -> 115 at -250 ms (docs/wake-word-end.md) */
    if (ad && ad->have) { e = by_adapt = wakealign_end_adapt(job.wa, job.win, job.n, ad, NULL); adapted = e >= 0 && align_near((int64_t)(job.from + (uint64_t)e)); }
    if (!adapted) e = wakealign_end(job.wa, job.win, job.n);
    int64_t at = e >= 0 ? (int64_t)(job.from + (uint64_t)e) : -1;
    align_at = at >= 0 && align_near(at) ? at : -1;
    if (align_at < 0) {                             /* what it said: issue #79's two on a Dot 2 left no trace of it */
        char plain[32], adapt[32];
        align_said(plain, sizeof plain, e); align_said(adapt, sizeof adapt, by_adapt);
        LOGT(LOG_REQUESTS, "wake: the aligner's end, from Pryon's end: %s, with the speaker adaptation %s\n", plain, ad && ad->have ? adapt : "not in use");
    }
    /* tests: a CPU too busy for it (word_tail_end's ALIGN_LATE): the ms in that file, read each run */
    const char *slow = getenv("HASSMIC_FAKE_ALIGN_SLOW"); FILE *sf; int ms = 0;
    if (slow && (sf = fopen(slow, "r"))) { if (fscanf(sf, "%d", &ms) != 1) ms = 0; fclose(sf); }
    if (ms > 0) usleep((useconds_t)ms * 1000);
    align_ms = mono_ms() - t0;
    atomic_store(&align_done, job.end);             /* the answer is out: the capture thread may go on */
    if (ad && align_at >= 0) {
        wakealign_end_adapt(job.wa, job.win, job.n, adapted ? ad : NULL, ad);
        int had = ad->have; wakealign_estimate(ad);
        if (ad->have && !had) LOGT(LOG_REQUESTS, "wake: speaker adaptation in use (%d requests)\n", ad->requests);
        if (mono_ms() - adapts[slot].saved_ms > 600000 || ad->requests == WAKEALIGN_ADAPT_MIN) adapt_save(slot);
    }
    atomic_store(&align_busy, 0);
    return NULL;
}

static void align_ahead(void)                       /* capture thread, before it takes core_lock for the block */
{
    pthread_mutex_lock(&core_lock);
    uint64_t end = replay_from;
    int slot = run_word.slot;
    int match = run_word.db <= 0 && slot >= 0 && slot < WAKE_SLOTS && !strcmp(align_word[slot].id, run_word.word.id);
    pthread_mutex_unlock(&core_lock);
    if (!end || end == align_key || !match) return;
    if (!atomic_load(&align_busy)) align_resolve(slot);         /* the model for it (never swapped under a run) */
    if (ring_n < end + WAKEALIGN_AFTER) return;                 /* while the window fills */
    align_key = end;
    if (!wake_align[slot]) return;
    if (atomic_load(&align_busy)) { align_skipped = end; return; }
    uint64_t from = end > WAKEALIGN_BEFORE ? end - WAKEALIGN_BEFORE : 0, stop = end + WAKEALIGN_AFTER;
    if (ring_n > RING_SAMPLES && from < ring_n - RING_SAMPLES) from = ring_n - RING_SAMPLES;
    for (uint64_t i = from; i < stop; i++) job.win[i - from] = ring[i % RING_SAMPLES];
    job.wa = wake_align[slot]; job.n = (size_t)(stop - from); job.from = from; job.end = end; job.stop = stop;
    job.adapt = settings_on("wake_word_adaptation");
    pthread_t t;
    atomic_store(&align_busy, 1);
    if (pthread_create(&t, NULL, align_thread, NULL)) { atomic_store(&align_busy, 0); align_skipped = end; return; }
    pthread_detach(t);
}

/* Where the replay after a wake word that ended at end starts, from the ring up to to (capture thread, lock held); -1:
 * not known yet, the stream waits for more.  With an aligner the word's end as aligned in [end - 1.5 s, end + 0.5 s]
 * (align_ahead), before Pryon's end too (Echo, Ziggy: it fires after the word); else, or when it finds nothing near,
 * wordtail.h's rule from Pryon's end on.  Both wait for 0.5 s after the end, then the stream catches up from the ring */
#define ALIGN_LATE CAP_RATE                         /* samples past the aligner's window it is waited for: 1 s */
static int64_t word_tail_end(uint64_t end, uint64_t to)
{
    float db[WORDTAIL_FRAMES]; int n = 0, cut, pause_ok = 1; const char *why = "";
    if (run_word.db > 0) return (int64_t)end;        /* no level known (the PC's SIGUSR1) */
    int slot = run_word.slot;
    if (slot >= 0 && slot < WAKE_SLOTS && wake_align[slot] && !strcmp(align_word[slot].id, run_word.word.id)) {
        static uint64_t told;                       /* the wake word the level's reason was logged for */
        int in = atomic_load(&align_done) == end;
        /* align_thread's answer not in yet: waited for until ALIGN_LATE past the window (0.2 s under qemu-arm; a CPU
         * that busy would hold the whole request), then the level, and its answer is not taken any more */
        if (align_skipped != end && !in && to < end + WAKEALIGN_AFTER + ALIGN_LATE) return -1;
        if (align_skipped != end && in && align_at >= 0) {
            if (!replay_whole) LOGT(LOG_REQUESTS, "wake: the word ends %+lld ms from Pryon's end (aligned in %lld ms)\n",
                                       (long long)(align_at - (int64_t)end) * 1000 / CAP_RATE, align_ms);
            return align_at;
        }
        if (told != end) {
            told = end;
            LOGT(LOG_REQUESTS, "wake: %s, by the level instead\n", align_skipped == end ? "no aligner run for it (one was busy)" :
                    in ? "the aligner found no end near Pryon's" : "the aligner took over 1 s");
        }
        align_skipped = end;
        pause_ok = 0;
    }
    for (; n < WORDTAIL_FRAMES && end + (uint64_t)(n + 1) * WORDTAIL_FRAME <= to; n++)
        db[n] = 10 * log10(ring_power(end + (uint64_t)n * WORDTAIL_FRAME, end + (uint64_t)(n + 1) * WORDTAIL_FRAME) / (32768.0 * 32768.0) + 1e-10);
    if ((cut = wordtail_cut(db, n, run_word.db, pause_ok, &why)) < 0) return -1;
    if (!replay_whole) LOGT(LOG_REQUESTS, "wake: %d ms of the word's tail left out (%s)\n", cut * 1000 * WORDTAIL_FRAME / CAP_RATE, why);
    return (int64_t)(end + (uint64_t)cut * WORDTAIL_FRAME);
}

static void answer(const struct wake_detection *wake, int round)   /* capture thread, lock held */
{
    duck_won(round);                                /* round: we won one, its losers wait for our "on" (duck.c) */
    trigger_held(0, wake);
}

static void claim(const char *kw, int score, int prio, const struct wake_detection *wake)   /* capture thread, lock held */
{
    /* The other Echos' claims are Wi-Fi broadcasts, and the BLE scan's share of the antenna loses them (ble.c): no
     * scanning while this round listens: the wait it took (none when nobody was worth waiting for, arb.c "Rivals"),
     * then the claims of Echos that heard it a little later and the winner's "answers", 1 s at least.  Right after the
     * claim: its first copy is out before the scan stops anyway, the other two 30 and 80 ms on */
    long long due = arb_claim(kw, score, prio), w = due ? due - mono_ms() : 0;
    ble_quiet(w + 500 > 1000 ? (int)w + 500 : 1000);
    if (!due) { answer(wake, 0); return; }
    duck_round(due);                                /* won or lost, the music goes down from the wake word (duck.c) */
    arb_due = due; round_wake = *wake;
}

/* Without an arbitration score the front end still gets the wake word's place, as stock does after every wake word,
 * because only then does it report the talker's beam (beam_index; issue #22).  Measured on a
 * Dot 3 alone: without it BeamDirection stayed at the one beam reported at the first wake word after boot (143 reads
 * over 90 s, 3 wake words from opposite sides); each reading by hand gave a beam_index event (5, 3, 3).  Not waited
 * for: the run starts now and ring_tick turns the open ring when the beam comes, ~150 ms later.  By then the run
 * streams, so afe_done leaves the utterance state to the run's end, as for a late reading in a round;
 * a wake word that starts no run has it ended there.  Not where nothing turns towards the talker (the Echo Show's
 * band): there it would be two service calls before and one after every request for nothing. */
static void afe_beam(const struct wake_detection *wake)   /* capture thread */
{
    if (ring_follows_beam()) afe_start(wake);
}

static void wake_heard(const struct wake_detection *wake, int simulated)     /* capture thread, lock held */
{
    if (!simulated && !local_wake_current(wake->end)) return;
    if (!arb_running()) { afe_beam(wake); trigger_held(0, wake); return; }
    if (arb_due || score_due) return;               /* the same wake word once more while its round runs */
    int alarm = atomic_load(&alarm_on), can = alarm || (satellite_running && !core_muted()), prio = alarm || state != IDLE ? 2 : 0;
    if (!can) { trigger_held(0, wake); return; }          /* could not answer: a claim would only silence the Echos that can */
    if (error_shows() && settings_on("arbitration_ring") && arb_rounds()) {
        /* 500 ms for the front end, up to 1000 ms for claims, with time for the next capture block. */
        atomic_store(&wake_ring_until, mono_ms() + 2000);
        led("-s", "active-start");
    }
    /* the one heard: with two wake words, Echos compete per wake word as they do with one each */
    const char *kw = wake->word.spoken;
    /* Kiosk Satellite mode: their loudness, not the front end's energies (whose time only the window would pay for) */
    if (arb_mode(-1) == ARB_KIOSK) {
        afe_beam(wake);                             /* the talker's beam all the same (issue #22) */
        int score = kiosk_score(wake->end, simulated);
        if (score == INT_MIN) { fprintf(stderr, "arbitration: less than 3 s heard, answers without a claim\n"); trigger_held(0, wake); return; }
        claim(kw, score, prio, wake);
        return;
    }
    int own = wake_score(wake->begin, wake->end, simulated);
    /* the front end's score only for a round: arbitration off, or nobody to ask, and the claim is only a log line */
    if (!arb_rounds()) { afe_beam(wake); claim(kw, own, prio, wake); return; }
    if (!afe_start(wake)) { claim(kw, own, prio, wake); return; }
    round_wake = *wake; pend.own = own; pend.prio = prio; snprintf(pend.kw, sizeof pend.kw, "%s", kw);
    score_due = mono_ms() + AFE_WAIT_MS;
    duck_round(score_due);                          /* until the claim says how long the round runs */
}

static void score_wait(void)                        /* capture thread, lock held: claim once the reading is in */
{
    int busy = atomic_load(&afe_busy), afe = busy ? INT_MIN : atomic_load(&afe_got), score = pend.own;
    if (busy && mono_ms() < score_due) return;
    if (afe != INT_MIN) { fprintf(stderr, "wake: score %d from the front end (%d from the mic stream)\n", afe, pend.own); score = afe; }
    else if (busy) fprintf(stderr, "wake: no score from the front end within %d ms, the mic stream's goes\n", AFE_WAIT_MS);
    claim(pend.kw, score, pend.prio, &round_wake);
    score_due = 0;
}

/* The keyword the loaded model answers to (capture thread).  Amazon's en-US sets for "Computer", "Amazon" and "Ziggy"
 * are one model (words.shrunk.txt: AMAZON COMPUTER HEY_DISNEY STOP ZIGGY, every one of them wakes from sleep in its
 * op.cfg.json, nothing in the set switches one off): with "Computer" picked, "Amazon" and "Ziggy" woke the Echo too
 * (GitHub issue 14).  Stock's client picks the one it wants out of the results; so do we.  The keyword is the set's
 * id up to the language ("computer-en-US" -> COMPUTER, the firmware's "alexa" -> ALEXA), but only if the set lists it:
 * a set installed by hand under another name answers to everything it knows, as before.  "" = no filter.  Per slot:
 * with "Computer" and "Amazon" both picked, both decoders hear both words, and each takes only its own. */
static char wake_keyword[WAKE_SLOTS][64];
static void on_wake(int slot, const char *keyword, uint64_t begin, uint64_t end, const struct wake_afe *afe);

/* A clip of what the engine heard (wakeclip.h, setting wake_clips): never while muted, as Home Assistant's event (the
 * microphones are off to the owner, whatever the engine still gets).  Its outcome finds it by END: the run's from
 * (run_end) or the round's (arb_from) is that same sample */
static void wake_clip(enum wakeclip_kind kind, int slot, uint64_t end)
{
    char word[64] = "";
    int keep = !core_muted() && wakeclip_enable(-1);
    if (keep && slot >= 0 && slot < WAKE_SLOTS) snprintf(word, sizeof word, "%s", wake_loaded[slot].phrase);
    unsigned id = wakeclip_mark(kind, slot, end, word, keep);
    if (id) LOGT(LOG_REQUESTS, "wake clip %u: the word ended at sample %llu\n", id, (unsigned long long)end);
}

/* Pryon's near misses (its detector thread): only of the wake word picked, as on_wake takes them */
static void on_near_miss(int slot, const char *keyword, uint64_t end)
{
    if (!strcasecmp(keyword, "STOP")) return;
    if (atomic_load(&in_call) && call_far_talking()) return;
    pthread_mutex_lock(&core_lock);
    if (local_wake_current(end) && (!wake_keyword[slot][0] || !strcasecmp(keyword, wake_keyword[slot]))) { wake_clip(WAKECLIP_NEAR_MISS, slot, end); wake_told("near_miss"); }
    pthread_mutex_unlock(&core_lock);
}

static int words_list(const char *path, const char *kw)    /* words.shrunk.txt: "<word> <index>" per line */
{
    char line[96], w[64]; FILE *f = fopen(path, "r"); int hit = 0;
    if (!f) return 0;
    while (!hit && fgets(line, sizeof line, f)) hit = sscanf(line, "%63s", w) == 1 && !strcasecmp(w, kw);
    fclose(f);
    return hit;
}

static int wake_open_word(int slot, const struct core_wake_word *w)
{
    struct core_wake_word model;
    struct wake_identity identity;
    pthread_mutex_lock(&core_lock);
    model = *w;
    w = &model;
    memcpy(identity.phrase, w->name, sizeof identity.phrase);
    memcpy(identity.id, w->id, sizeof identity.id);
    wake_phrase_bare(w->name, identity.spoken, sizeof identity.spoken);
    wake_loaded[slot].id[0] = 0;
    pthread_mutex_unlock(&core_lock);
    char dir[256], p[560], kw[64], *slash; DIR *d; struct dirent *e; int hit = 0;
    snprintf(kw, sizeof kw, "%.*s", (int)strcspn(w->id, "-"), w->id);
    snprintf(dir, sizeof dir, "%s", w->manifest);
    if ((slash = strrchr(dir, '/'))) *slash = 0;
    if (wake_is_vendor(w->manifest)) {
        snprintf(p, sizeof p, "%s/words.shrunk.txt", dir); hit = words_list(p, kw);
        if (!hit && (d = opendir(dir))) {                  /* the newer sets keep it in BDPGeneratedFiles/ */
            while (!hit && (e = readdir(d))) {
                if (e->d_name[0] == '.') continue;
                snprintf(p, sizeof p, "%s/%s/words.shrunk.txt", dir, e->d_name); hit = words_list(p, kw);
            }
            closedir(d);
        }
    }
    wake_on_miss(on_near_miss);
    int r = wake_open(slot, w->manifest, on_wake);
    wake_align_load(slot, w);
    if (!r) {
        pthread_mutex_lock(&core_lock);
        snprintf(wake_keyword[slot], sizeof wake_keyword[slot], "%s", hit ? kw : "");
        wake_loaded[slot] = identity;
        pthread_mutex_unlock(&core_lock);
    }
    return r;
}

static void on_wake(int slot, const char *keyword, uint64_t begin, uint64_t end, const struct wake_afe *afe)
{
    int stop = !strcasecmp(keyword, "STOP");
    pthread_mutex_lock(&core_lock);
    if (!local_wake_current(end) || (!stop && (wake_request_pending() || !wake_loaded[slot].id[0]))) {
        pthread_mutex_unlock(&core_lock);
        return;
    }
    if (!stop && wake_keyword[slot][0] && strcasecmp(keyword, wake_keyword[slot])) {
        fprintf(stderr, "wake: %s is not the wake word picked (%s), ignored\n", keyword, wake_keyword[slot]);
        pthread_mutex_unlock(&core_lock);
        return;
    }
    struct wake_identity word = wake_loaded[slot];
    pthread_mutex_unlock(&core_lock);
    /* In a Drop In the other side's voice plays here, and what the echo canceller leaves of its "Alexa" (meant for the
     * Echo over there) can be enough for ours.  While it talks, the wake word is left to that Echo */
    if (atomic_load(&in_call) && call_far_talking()) {
        /* the word's name: the plugin's or the owner's (wake_mark; a review of 7144548, 4) */
        pthread_mutex_lock(&core_lock); const char *mark = wake_mark(); pthread_mutex_unlock(&core_lock);
        log_marked_f(mark, "wake: %s while the other side of the Drop In talks (%.1f dBFS here), ignored", keyword, call_far_level());
        return;
    }
    /* "stop" comes from the decoder that heard its wake word just before; another one on the same model set (one
     * multi-keyword en-US set in both slots) is awake too, and its "stop" would stop twice */
    if (stop) { float score = 0; int scored = wake_kw_score(slot, &score); stop_keyword(slot, end, scored, score, NULL); return; }
    float db = 10 * log10f((ring_power(begin, end) + 1) / (32768.0f * 32768.0f));     /* the talker's level, for the gain */
    pthread_mutex_lock(&core_lock);
    if (!local_wake_current(end) || wake_request_pending()) { pthread_mutex_unlock(&core_lock); return; }
    atomic_fetch_add(&stopchk_gen, 1);
    wake_clip(WAKECLIP_DETECTED, slot, end);
    wake_told("detected");
    last_wake_ms = mono_ms();
    wake_slot_heard = slot;
    keyword_db = db; heard_ms = last_wake_ms; last_wake_begin = begin; last_wake_end = end;
    struct wake_detection wake = { .begin = begin, .end = end, .heard_at = last_wake_ms, .slot = slot, .db = db,
                                   .word = word, .afe_known = afe != NULL };
    if (afe) wake.afe = *afe;
    if (arb_running() || ring_follows_beam()) {
        pending_wake = wake;
        det_pending = 1;                            /* the ring is the capture thread's */
    } else trigger_held(0, &wake);
    pthread_mutex_unlock(&core_lock);
}

static int arb_send_key(const char *node, const char *network, const char *key)
{
    pthread_mutex_lock(&core_lock);
    int r = connected && proto->arb_send ? proto->arb_send(node, network, key) : -1;
    pthread_mutex_unlock(&core_lock);
    return r;
}

static void arb_notify(void) { pthread_mutex_lock(&core_lock); if (proto->arb_changed) proto->arb_changed(); pthread_mutex_unlock(&core_lock); }

void core_settings_changed(void) { if (connected && proto->settings_changed) proto->settings_changed(); }
int  core_ha_linked(void) { return connected; }
void core_entities_changed(void) { if (connected && proto->entities_changed) proto->entities_changed(); }

/* The settings page's login waits for the action button: the ring says so (an animation all models have).  A
 * plugin's install that waits has another (WHAT 2: stock's "wait", ring.c's slot "plugin"): the press accepts what a
 * program may do on this Echo, and a person standing at it is to see that it is not a login (docs/plugins.md 4.3).
 * Two ask, each for itself: the page (web.c: one thing waits there at a time, a login, adb or a plugin) and a phone's
 * setup (improv.c).  Each one's last word is kept, and the ring shows the highest still asked for, the plugin's wait
 * over the other two's shared pattern, which is also the order the press is offered in (on_action: web.c first).
 * With one word for both, the page's "nothing any more" took the phone's pattern off while the phone still waited,
 * and the other way round */
enum { ATT_WEB, ATT_IMPROV, ATT_N };
static void attention(int who, int what)
{
    static int asks[ATT_N]; static const char *shown;
    static pthread_mutex_t al = PTHREAD_MUTEX_INITIALIZER;      /* web.c calls with its own lock held, improv.c with its own */
    const char *want; int top = 0;
    pthread_mutex_lock(&al);
    asks[who] = what;
    for (int k = 0; k < ATT_N; k++) if (asks[k] > top) top = asks[k];
    want = top == 2 ? "wait" : top ? "authenticated_setup_mode" : NULL;
    if (shown && shown != want) led("-u", shown);
    if (want && shown != want) led("-s", want);
    /* (off with nothing on: unset all the same, as before, for a pattern something else left) */
    if (!want && !shown) led("-u", "authenticated_setup_mode");
    shown = want;
    pthread_mutex_unlock(&al);
}
static void web_attention(int what) { attention(ATT_WEB, what); }
/* (the phone's wait over, by the press or without one: the page keeps strangers' logins back a while and ends one
 * armed beside it; begun: the page writes down what a restart is to keep of it.  web_quiet and web_phone only
 * leave a mark or wake a thread, improv.c's lock is held here) */
static void improv_attention(int on) { attention(ATT_IMPROV, on ? 1 : 0); if (on) web_phone(); else web_quiet(); }
static void web_approved(int ok) { sound_queue(ok ? SND_BT_ON : SND_BT_OFF); }
static void improv_authorized(void) { sound_queue(SND_BT_ON); }      /* a phone's setup may go ahead: as a login */

static int arb_request(const char *entity)
{
    pthread_mutex_lock(&core_lock);
    int r = connected && proto->arb_request ? proto->arb_request(entity) : -1;
    pthread_mutex_unlock(&core_lock);
    return r;
}

static int arb_scan(const char *tag_id)
{
    pthread_mutex_lock(&core_lock);
    int r = connected && proto->arb_scan ? proto->arb_scan(tag_id) : -1;
    pthread_mutex_unlock(&core_lock);
    return r;
}

/* A member's message: to every member, the duck's (duck.c) and the rings' (ringstop.c), each taking only its own kinds;
 * to us alone, Drop In's (an invite to all would ring every Echo) */
static void arb_message(const unsigned char from[8], const char *node, unsigned ip, const unsigned char *p, size_t n, int all)
{
    if (all) { duck_message(from, node, p, n); ringstop_message(from, node, p, n); pf_message(from, node, ip, p, n); }
    else dropin_message(from, node, ip, p, n);
}

/* Arbitration pairing (Volume up + Volume down): a tap when it starts, the Bluetooth sounds for joined or not */
static void arb_paired(int result) { sound_queue(result == 1 ? SND_TOUCH : result == 2 ? SND_BT_ON : SND_BT_OFF); }
static void on_pair(void)
{
    /* the network only: whether this Echo then takes part in rounds stays the "arbitration" setting's */
    if (arb_pair() < 0) fprintf(stderr, "arbitration: not running, no pairing\n");
}

/* ---------------------------------------------------------------- playback queue */

#define PLAYBACK_SLICE_BYTES 1536            /* checks for a flush between writes, at most 96 ms of 8 kHz mono per write */
#define Q_RAM_MAX (512 * 1024)              /* leave room above ESPHome's 256 KiB media watermark */
#define Q_SPOOL_SEG (4 * 1024 * 1024)
#define Q_SPOOL_ITEM_MAX (64 * 1024)
#define Q_SPOOL_MAX (64 * 1024 * 1024)
#define Q_CTRL_MAX 128

struct q_spool { int fd; off_t wpos; unsigned refs; };   /* q_lock: one reference for the current segment and one per item */
struct item {
    struct item *next;
    struct q_spool *spool;
    off_t off;
    size_t len;
    unsigned rate, ch;
    int kind, media, pooled;                 /* inline PCM follows the item when spool is NULL */
};
enum { Q_START, Q_DATA, Q_STOP };
static void tts_kind(int media);

static pthread_mutex_t q_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t q_cond = PTHREAD_COND_INITIALIZER;
static struct item *q_head, *q_tail;
static size_t q_ram_bytes, q_spool_bytes;
static struct q_spool *q_spool_cur;
static struct item q_ctrl[Q_CTRL_MAX];

static void q_enqueue(struct item *it)                               /* q_lock held */
{
    if (q_tail) q_tail->next = it; else q_head = it;
    q_tail = it;
    pthread_cond_signal(&q_cond);
}

static struct q_spool *q_spool_open(void)                             /* producer holds core_lock */
{
    static unsigned seq;
    struct q_spool *s = malloc(sizeof *s);
    if (!s) return NULL;
    char name[64], path[PATH_MAX];
    snprintf(name, sizeof name, "hassmic-tts-%ld-%u.tmp", (long)getpid(), ++seq);
    state_file(path, sizeof path, name);                 /* on /data, so an overflow does not swell tmpfs on the Echo */
    int flags = O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC;
    int fd = open(path, flags, 0600);
    if (fd < 0) {
        snprintf(path, sizeof path, "/tmp/%s", name);
        fd = open(path, flags, 0600);
    }
    if (fd < 0 || unlink(path) < 0) {
        if (fd >= 0) close(fd);
        free(s);
        return NULL;
    }
    *s = (struct q_spool){ .fd = fd, .refs = 1 };
    return s;
}

static struct q_spool *q_spool_put(struct q_spool *s)                  /* q_lock held, caller closes the last reference */
{
    return s && !--s->refs ? s : NULL;
}

static struct q_spool *q_spool_idle(void)                             /* q_lock held */
{
    if (q_head || !q_spool_cur || q_spool_cur->refs != 1) return NULL;
    struct q_spool *s = q_spool_cur;
    q_spool_cur = NULL;
    return q_spool_put(s);
}

static void q_spool_close(struct q_spool *s)                          /* outside q_lock */
{
    if (s) { close(s->fd); free(s); }
}

static int q_spool_write(int fd, off_t pos, const unsigned char *data, size_t len)
{
    while (len) {
        ssize_t n = pwrite(fd, data, len, pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        data += n; pos += n; len -= (size_t)n;
    }
    return 0;
}

static int q_spool_read(int fd, off_t pos, unsigned char *data, size_t len)
{
    while (len) {
        ssize_t n = pread(fd, data, len, pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        data += n; pos += n; len -= (size_t)n;
    }
    return 0;
}

/* core_lock serializes producers, including control markers. The player can consume older items during file I/O. */
static int q_push_spooled(const void *data, size_t len)                /* q_lock held on entry */
{
    if (len > Q_SPOOL_SEG || len > Q_SPOOL_MAX - q_spool_bytes) {
        pthread_mutex_unlock(&q_lock);
        return -1;
    }
    struct q_spool *s = q_spool_cur, *retired = NULL;
    if (!s || s->wpos + (off_t)len > Q_SPOOL_SEG) {
        pthread_mutex_unlock(&q_lock);
        s = q_spool_open();
        if (!s) return -1;
        pthread_mutex_lock(&q_lock);
        retired = q_spool_put(q_spool_cur);
        q_spool_cur = s;
    }
    off_t pos = s->wpos;
    s->wpos += (off_t)len;
    s->refs++;                                /* pin the segment until the write is committed to the queue */
    q_spool_bytes += len;
    pthread_mutex_unlock(&q_lock);
    q_spool_close(retired);

    int ok = q_spool_write(s->fd, pos, data, len) == 0;
    pthread_mutex_lock(&q_lock);
    if (ok && q_tail && q_tail->kind == Q_DATA && q_tail->spool == s &&
        q_tail->off + (off_t)q_tail->len == pos &&
        q_tail->len + len <= Q_SPOOL_ITEM_MAX) {
        q_tail->len += len;
        q_spool_put(s);                        /* the tail already holds its own reference */
    } else {
        struct item *it = ok ? malloc(sizeof *it) : NULL;
        if (it) {
            *it = (struct item){ .kind = Q_DATA, .spool = s, .off = pos, .len = len };
            q_enqueue(it);                     /* the item takes the write's reference */
        } else {
            s->wpos = pos;
            q_spool_bytes -= len;
            q_spool_put(s);
            ok = 0;
        }
    }
    retired = q_spool_idle();
    pthread_mutex_unlock(&q_lock);
    q_spool_close(retired);
    return ok ? 0 : -1;
}

static int q_push(int kind, int media, unsigned rate, unsigned ch, const void *data, size_t len)
{
    pthread_mutex_lock(&q_lock);
    int pooled = 0;
    struct item *it = NULL;
    if (kind == Q_DATA) {
        size_t bytes = sizeof *it + len;
        if (bytes <= Q_RAM_MAX - q_ram_bytes) it = malloc(bytes);
        if (!it) return q_push_spooled(data, len);
        q_ram_bytes += bytes;
        memcpy(it + 1, data, len);
    } else {
        /* Wyoming caps outstanding clips. Their starts and stops fit here even during a discard. */
        for (size_t i = 0; i < Q_CTRL_MAX; i++) if (!q_ctrl[i].pooled) { it = &q_ctrl[i]; pooled = 1; break; }
        if (!it) it = malloc(sizeof *it);
        if (!it) { pthread_mutex_unlock(&q_lock); return -1; }
    }
    *it = (struct item){ .kind = kind, .media = media, .rate = rate, .ch = ch, .len = len, .pooled = pooled };
    q_enqueue(it);
    pthread_mutex_unlock(&q_lock);
    return 0;
}

static void q_release(struct item *it)
{
    pthread_mutex_lock(&q_lock);
    struct q_spool *s = NULL;
    if (it->spool) {
        q_spool_bytes -= it->len;
        s = q_spool_put(it->spool);
    } else if (it->kind == Q_DATA) q_ram_bytes -= sizeof *it + it->len;
    int pooled = it->pooled;
    if (pooled) it->pooled = 0;
    struct q_spool *idle = q_spool_idle();
    pthread_mutex_unlock(&q_lock);
    if (!pooled) free(it);
    q_spool_close(s);
    q_spool_close(idle);
}

static void *playback_thread(void *arg)
{
    int open = 0, clip_ok = 1, play_media = 0, play_ch = 1;
    unsigned play_rate = 0;
    long long play_t0 = 0, play_frames = 0;     /* the TTS stream's queue as the mixer's music queue is modelled
                                                 * (audio_mixer.c s_queued_us): written minus what real time played */
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&q_lock);
        while (!q_head) pthread_cond_wait(&q_cond, &q_lock);
        struct item *it = q_head;
        q_head = it->next; if (!q_head) q_tail = NULL;
        pthread_mutex_unlock(&q_lock);

        if (atomic_load(&flush_playback) && it->kind != Q_STOP) {
            if (open) { play_close(PLAY_CUT); open = 0; }
            q_release(it);
            continue;
        }
        switch (it->kind) {
        case Q_START:
            if (open) play_close(PLAY_NEXT);        /* e.g. announcement chime followed by the message */
            tts_kind(it->media);            /* the TTS stream's volume for what comes now */
            play_media = it->media; play_rate = it->rate; play_ch = it->ch; play_t0 = 0; play_frames = 0;
            open = play_open(it->rate, it->ch) == 0;
            clip_ok = open;
            if (open) { atomic_store(&tts_heard_until, mono_ms() + TTS_TAIL_MS); atomic_store(&tts_on, 1); playback_hint(); }
            if (!open) fprintf(stderr, "play: open %u Hz x%u failed\n", it->rate, it->ch);
            break;
        case Q_DATA: {
            int16_t slice[PLAYBACK_SLICE_BYTES / sizeof(int16_t)];
            for (size_t off = 0; open && off < it->len && !atomic_load(&flush_playback);) {
                size_t len = it->len - off;
                if (len > PLAYBACK_SLICE_BYTES) len = PLAYBACK_SLICE_BYTES;
                const int16_t *pcm = slice;
                if (it->spool) {
                    if (q_spool_read(it->spool->fd, it->off + (off_t)off, (unsigned char *)slice, len) < 0) {
                        fprintf(stderr, "play: could not read queued audio\n");
                        clip_ok = 0;
                        play_close(PLAY_CUT); open = 0;
                        break;
                    }
                } else pcm = (const int16_t *)((const unsigned char *)(it + 1) + off);
                if (atomic_load(&flush_playback)) break;       /* a cut can arrive during pread */
                size_t ns = len / 2; double e = 0;           /* the reply's level, for the mouth on a screen (screen.h) */
                for (size_t i = 0; i < ns; i += 4) e += (double)pcm[i] * pcm[i];
                screen_level(ns >= 4 && e > 0 ? (int)lround(100 * log10(e / (ns / 4) / (32768.0 * 32768.0))) : -1000);
                /* Home Assistant's media (play_media) for the ring's music effects, stamped with what the stream still
                 * holds in front of it (play_write has no queue of its own to ask); not replies or announcements */
                if (play_media && play_rate) {
                    size_t frames = ns / (play_ch ? play_ch : 1);
                    long long now = mono_ms(), q;
                    if (!play_t0) play_t0 = now;
                    q = play_frames * 1000 / play_rate - (now - play_t0);
                    if (q < 0) { play_t0 = now; play_frames = 0; q = 0; }  /* it ran dry: the queue starts again */
                    musiclight_feed(pcm, frames, play_ch, play_rate, q * 1000);
                    play_frames += (long long)frames;
                }
                if (play_rate) atomic_store(&tts_heard_until, mono_ms() + play_queued_ms() + TTS_TAIL_MS +
                                            (long long)len * 500 / play_rate / (play_ch ? play_ch : 1));
                if (play_write(pcm, len) < 0) { clip_ok = 0; play_close(PLAY_CUT); open = 0; break; }
                atomic_store(&tts_heard_until, mono_ms() + play_queued_ms() + TTS_TAIL_MS);
                atomic_store(&tts_active_ms, mono_ms());
                off += len;
            }
            if (open && atomic_load(&flush_playback)) { play_close(PLAY_CUT); open = 0; }
            break;
        }
        case Q_STOP: {
            if (open) {
                play_close(!atomic_load(&flush_playback) && !atomic_load(&wyoming_draining) ? PLAY_OUT : PLAY_CUT);
                open = 0;
            }
            play_rate = 0;
            atomic_store(&tts_on, 0); playback_hint();
            pthread_mutex_lock(&core_lock);
            /* A client can send another audio-start before it sees played. Include that
             * clip in the local cut too, or it can hold the flush open indefinitely. */
            if (voice_duplex() && core_tts_flushing() && wyoming_reply_open()) wyoming_end_reply();
            const struct proto *owner = playback_owner();
            if (owner->played) owner->played(clip_ok);      /* also without a client: modules reset their state here */
            clip_ok = 1;
            if (!wyoming_reply_active()) duplex_paused = 0;
            if (voice == &proto_wyoming && (wyoming_discarding() || wyoming_reply_active())) {
                /* A queued reply or flush can span several clips. The last stop owns the pipeline boundary. */
                /* The remote wake's cut ends at its last clip, so a newer reply may play. */
                if (!wyoming_discarding() && wyoming_last_stop_cut() && !wyoming_cutting() && !barge_in)
                    atomic_store(&flush_playback, 0);
                pthread_mutex_unlock(&core_lock);
                break;
            }
            atomic_store(&flush_playback, 0);      /* under the lock: a wake word between would cut the next reply */
            if (owner == &proto_esphome) esphome_played_ready();
            if (atomic_exchange(&wyoming_draining, 0)) {
                core_pipeline_finish();
            } else if (owner == &proto_wyoming && wyoming_last_stop_cut()) {
                /* The remote wake opened a request that is still in progress. */
            } else if (core_streaming() && (state == LISTENING ||
                       (state == IDLE && (!wyoming_ready || primary_voice_busy())))) {
                /* Retain the new capture unless Wyoming is waiting for the passive wake stream to yield. */
            } else if ((!barge_in || barge_src == PLUGIN_REQ_FOLLOW_UP) && voice->voice_busy && voice->voice_busy()) {
                /* An open Assist turn still has its watchdog. A wake word or button may replace it immediately. */
                core_set_state(THINKING);
            } else core_pipeline_finish();
            pthread_mutex_unlock(&core_lock);
            break;
        }
        }
        q_release(it);
    }
    return NULL;
}

int core_tts_begin(unsigned rate, unsigned channels, int media)
{
    if (q_push(Q_START, media, rate, channels, NULL, 0) < 0) return -1;
    if (!voice_duplex() || !wyoming_reply_active()) duplex_paused = 0;
    /* wake_wait: a chime and then the message.  -D: the stream stays open, and with it the front end's listening flag
     * (listening(1) of pipeline_start): its cancellers do not adapt during the reply.  As measured on radar (PLAN.md);
     * listening(0) for the reply, as -w remote has it, not tried */
    if (voice == &proto_wyoming) quiet_abort = 0;     /* errors now belong to this reply */
    if (!wake_wait && !voice_duplex()) { atomic_store(&streaming, 0); mic_stopped(); }
    if (state != SPEAKING) speak_media = media;
    core_set_state(SPEAKING);
    wake_listen();
    return 0;
}

int core_tts_data(const void *pcm, size_t len)
{
    if (!len || atomic_load(&flush_playback)) return 0;
    int result = q_push(Q_DATA, 0, 0, 0, pcm, len);
    if (!result) atomic_store(&tts_active_ms, mono_ms());
    return result;
}
void core_tts_end(void)
{
    if (q_push(Q_STOP, 0, 0, 0, NULL, 0) < 0) fprintf(stderr, "play: could not queue stop marker\n");
}
void core_tts_discard(int needs_stop)
{
    duplex_paused = 0;
    atomic_store(&wyoming_draining, 1);
    core_tts_flush();
    if (needs_stop) core_tts_end();
}
int  core_tts_flushing(void) { return atomic_load(&flush_playback); }
void core_tts_flush(void) { atomic_store(&flush_playback, 1); }

size_t core_tts_queued(void)
{
    pthread_mutex_lock(&q_lock); size_t n = q_ram_bytes + q_spool_bytes; pthread_mutex_unlock(&q_lock);
    return n;
}

/* ---------------------------------------------------------------- earcon, buttons */

static long long mono_ms(void);

/* Finished timers ring until the button, "<wake word>, stop", the media player's stop, Home Assistant's "Stop ringing" or
 * the ring time (setting timer_ring, 0 = until stopped).  Home Assistant keeps several timers per satellite and forgets each as it finishes
 * (intent/timers.py pops it before the finished event), so a cancel never names a ringing one: it is for a timer that
 * still runs, and must not silence the others.  One ring for all of them; each new one gives the ring its full time
 * again; one press stops them all (the Echo cannot ask which).  The ring time begins with the sound, which waits for a
 * request or a reply but not for media (run_open).  Home Assistant sees "Timer ringing" and their names. */
#define RINGING_MAX 4
static struct { char id[40], name[64]; } ringing[RINGING_MAX];  /* lock held: in the order they finished */
static int nringing, timer_ring_s = 60, timer_stop_any;         /* lock held */
static atomic_llong alarm_until;                                /* mono_ms the ring ends; LLONG_MAX: until stopped, or not heard yet */
static atomic_llong ring_due;                                   /* ms: the ring time of a timer not heard yet, 0: none (ring_heard) */
/* What rings (issue #63): stock's timer tone (the default, where the firmware has it: core_timer_sound_default), its
 * alarm tone, the built-in blip, or one uploaded on the page; set with the lock, read by the earcon thread.  The
 * page's "Play" (preview) rings it once, PREVIEW_MS at most */
static atomic_int timer_sound = TIMER_SOUND_BEEP, preview;
static atomic_llong preview_until;
#define PREVIEW_MS 10000
static const enum sound timer_sounds[] = { [TIMER_SOUND_TIMER] = SND_TIMER, [TIMER_SOUND_ALARM] = SND_ALARM, [TIMER_SOUND_CUSTOM] = SND_CUSTOM };

/* Timers that run (core_timer_running): Home Assistant tells a satellite of each of its timers as it starts and changes,
 * with the seconds left, and nobody else (an Assist timer is no entity), so the Echo is where they can be read.  The end
 * is kept on the monotonic clock: Home Assistant's time moves the wall clock under it (clock.c).  One Home Assistant
 * never finished (it restarted: its timers live in memory only) goes TIMER_STALE_MS after its end, from the earcon
 * thread (timers_prune); a paused one stays until it is resumed or cancelled, or the table is full: the oldest paused
 * one goes first (one Home Assistant forgot while paused would hold a slot for good), else the oldest */
#define RUNNING_MAX 8
#define TIMER_STALE_MS 10000
static struct { char id[40], name[64]; unsigned total; int active; long long end, left; } running[RUNNING_MAX];  /* lock held */
static int nrunning;                                            /* lock held; end: mono_ms (active), left: ms (paused) */
static atomic_llong timers_stale_at = LLONG_MAX;                /* mono_ms the first active one is overdue */

static void running_drop(int i)         /* lock held */
{
    memmove(running + i, running + i + 1, sizeof running[0] * (size_t)(nrunning - i - 1));
    nrunning--;
}

static int running_find(const char *id) /* lock held: its index, or -1 */
{
    for (int i = 0; i < nrunning; i++) if (!strcmp(running[i].id, id)) return i;
    return -1;
}

static void running_stale_at(void)      /* lock held */
{
    long long at = LLONG_MAX;
    for (int i = 0; i < nrunning; i++) if (running[i].active && running[i].end + TIMER_STALE_MS < at) at = running[i].end + TIMER_STALE_MS;
    atomic_store(&timers_stale_at, at);
}

void core_timer_running(const char *id, const char *name, unsigned total, unsigned left, int active)
{
    int i = running_find(id);
    if (i < 0) {
        if (nrunning == RUNNING_MAX) {
            int old = 0;
            while (old < nrunning && running[old].active) old++;
            running_drop(old < nrunning ? old : 0);
        }
        i = nrunning++;
        snprintf(running[i].id, sizeof running[i].id, "%s", id);
    }
    snprintf(running[i].name, sizeof running[i].name, "%s", name);
    running[i].total = total; running[i].active = active;
    running[i].left = left * 1000LL; running[i].end = mono_ms() + running[i].left;
    running_stale_at();
    screen_timers_changed();
    if (connected && proto->timers_changed) proto->timers_changed();
}

/* "set a timer for 5 minutes" has no name: its length stands in (the ringing sensor, the screen) */
static void timer_label(char *out, size_t cap, const char *name, unsigned total)
{
    unsigned h = total / 3600, m = total % 3600 / 60;
    if (name[0]) snprintf(out, cap, "%s", name);
    else if (total % 60 || !total) snprintf(out, cap, "%u s", total);
    else if (h && m) snprintf(out, cap, "%u h %u min", h, m);
    else if (h) snprintf(out, cap, "%u h", h);
    else snprintf(out, cap, "%u min", m);
}

int core_timers_running(struct core_timer *t, int max)
{
    int n = 0;
    for (int i = 0; i < nrunning && n < max; i++, n++) {
        timer_label(t[n].name, sizeof t[n].name, running[i].name, running[i].total);
        t[n].total = running[i].total; t[n].active = running[i].active;
        t[n].end_ms = running[i].active ? running[i].end : 0; t[n].left_ms = running[i].active ? 0 : running[i].left;
    }
    return n;
}

int core_timer_next(char *name, size_t cap, unsigned *total, long long *left_ms)
{
    int best = -1; long long now = mono_ms();
    for (int i = 0; i < nrunning; i++) if (running[i].active && (best < 0 || running[i].end < running[best].end)) best = i;
    if (best < 0) return 0;
    if (cap) snprintf(name, cap, "%s", running[best].name);
    if (total) *total = running[best].total;
    if (left_ms) *left_ms = running[best].end > now ? running[best].end - now : 0;
    return 1;
}

static void timers_prune(void)          /* lock held */
{
    int gone = 0; long long now = mono_ms();
    for (int i = 0; i < nrunning; ) if (running[i].active && running[i].end + TIMER_STALE_MS <= now) {
        log_private("timer: %s never finished, forgotten", running[i].name[0] ? running[i].name : running[i].id);
        running_drop(i); gone = 1;
    } else i++;
    running_stale_at();
    if (gone) screen_timers_changed();
    if (gone && connected && proto->timers_changed) proto->timers_changed();
}

static void alarm_set(int on)          /* lock held */
{
    if (!on && atomic_load(&alarm_on)) rang_over();
    if (atomic_exchange(&alarm_on, on) == on) return;
    /* Stock's own (PuffinApp UXEventArbitrator::onAlertStateChange): "ready-timer" for timers and reminders from the
     * alert's start until it stops, layer 3, so listening and replies show over it and it comes back after them.
     * "active_timer" has a file but no entry in layer_config_common.json on any model: ledcontroller refuses it
     * ("not in map"), and the ring stayed dark */
    if (on) wake_ring_clear();
    led(on ? "-s" : "-u", "ready-timer");
    playback_hint();
    arb_mute_tell();                    /* before the ring's messages: muted, we take part while it rings */
    ringstop_ringing(on);               /* the other Echos may end it (timer_stop_from_others, issue #161) */
}

void core_timer_finished(const char *id, const char *name, unsigned total)
{
    int i = running_find(id);
    if (i >= 0) { running_drop(i); running_stale_at(); }
    i = 0;
    while (i < nringing && strcmp(ringing[i].id, id)) i++;
    if (i == RINGING_MAX) { memmove(ringing, ringing + 1, sizeof ringing[0] * --i); nringing = i; }    /* the oldest goes */
    if (i == nringing) nringing++;
    snprintf(ringing[i].id, sizeof ringing[i].id, "%s", id);
    timer_label(ringing[i].name, sizeof ringing[i].name, name, total);   /* never blank while it rings */
    atomic_store(&alarm_until, LLONG_MAX);
    atomic_store(&ring_due, timer_ring_s * 1000LL);
    log_private("alarm: %s rings (%d ringing)", ringing[i].name, nringing);       /* (a timer's name, as it was said) */
    alarm_set(1);
    screen_timers_changed();
    if (connected && proto->timers_changed) proto->timers_changed();
}

void core_timer_cancelled(const char *id)
{
    int r = running_find(id);
    if (r >= 0) {
        running_drop(r); running_stale_at();
        screen_timers_changed();
        if (connected && proto->timers_changed) proto->timers_changed();
    }
    for (int i = 0; i < nringing; i++) if (!strcmp(ringing[i].id, id)) {
        memmove(ringing + i, ringing + i + 1, sizeof ringing[0] * (size_t)(nringing - i - 1));
        if (!--nringing) alarm_set(0);
        screen_timers_changed();
        if (connected && proto->timers_changed) proto->timers_changed();
        return;
    }
}

void core_alarm_stop(const char *why)
{
    if (!atomic_load(&alarm_on)) return;
    fprintf(stderr, "alarm: off (%s)\n", why);
    nringing = 0;
    alarm_set(0);
    screen_timers_changed();
    if (connected && proto->timers_changed) proto->timers_changed();
}

/* What core_transcript compares: lower case, without spaces, punctuation and hyphens ("drop-in"), and the letters of
 * U+00C0..U+017F and Romanian's ș ț without their marks.  Speech to text writes a word with its marks or without them
 * ("închide", "inchide"), and capitalises the first one ("Închide": tolower() leaves UTF-8 alone), so every list
 * entry is compared folded too.  The bytes of ¡ ¿ were taken out one by one before, and with them the second byte of
 * á (C3 A1): code points now */
static size_t fold(const char *in, char *out, size_t cap)
{
    static const char lat[] = "aaaaaaaceeeeiiiidnooooo_ouuuuy_saaaaaaaceeeeiiiidnooooo_ouuuuy_y"      /* U+00C0..; _ kept */
                              "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
                              "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; ) {
        unsigned cp = *p; int len = 1;
        if (cp >= 0x80) {                   /* a lead byte, the length its high bits say, cut short where one is missing */
            len = cp >= 0xF0 ? 4 : cp >= 0xE0 ? 3 : 2;
            for (int i = 1; i < len; i++) if ((p[i] & 0xC0) != 0x80) { len = i; break; }
            /* two bytes: the code point, which the tables below know.  Longer ones (’ … 日), a stray byte: kept as
             * they are, whole, so "don’t" is never torn into "dona" and two bytes of nothing */
            cp = len == 2 && p[0] >= 0xC2 && p[0] <= 0xDF ? (p[0] & 0x1Fu) << 6 | (p[1] & 0x3Fu) : 0x110000;
        }
        char c = 0;
        if (cp < 0x80) c = strchr(" \t.,!?\"'-", (int)cp) ? 0 : (char)tolower((int)cp);
        else if (cp == 0xA1 || cp == 0xBF) c = 0;                                       /* ¡ ¿ */
        else if (cp >= 0xC0 && cp < 0x180 && lat[cp - 0xC0] != '_') c = lat[cp - 0xC0];
        else if (cp >= 0x218 && cp <= 0x21B) c = "sstt"[cp - 0x218];                     /* Ș ș Ț ț */
        else {                                                                          /* any other: as it is */
            if (n + (size_t)len >= cap) break;
            memcpy(out + n, p, (size_t)len); n += (size_t)len; p += len; continue;
        }
        if (c) { if (n + 1 >= cap) break; out[n++] = c; }
        p += len;
    }
    out[n] = 0;
    return n;
}

static int said(const char *w, const char *const *list, size_t count)
{
    char e[64];
    for (size_t i = 0; i < count; i++) { fold(list[i], e, sizeof e); if (!strcmp(w, e)) return 1; }
    return 0;
}

/* "<wake word>, stop" with an engine that has no "stop" keyword (microWakeWord, Home Assistant's): the transcript is the
 * word alone.  Home Assistant has nothing to stop a ringing satellite timer with (it forgot the timer when it
 * finished), so the run is cancelled here, as the button does, before Home Assistant answers it.  Music plays on
 * without a ring: paused here as stop_word does (issue #51); after the keyword paused it, the transcript is that same
 * "stop" again, and Home Assistant would answer it (nothing plays any more, or it pauses another player).  "Stopp den Timer"
 * went to Home Assistant, which answered "no timer is running" while it rang on (issue #21): with timer_stop_any any
 * recognised speech stops the ring, as EchoMuse does, whatever the language and however the ring garbled it; then a
 * question during a ring is not answered */
int core_transcript(const char *text)
{
    /* as they are spelled: compared folded.  "stop" is Romanian's too; "oprește" what else it says */
    static const char *const stops[] = { "stop", "stopp", "stoppen", "stoppa", "halt", "arrête", "basta", "para", "pare", "oprește" };
    /* a Drop In ends on these (and on the stops): Home Assistant has no intent for it, and the run is cancelled */
    static const char *const hangups[] = { "hang up", "end call", "end the call", "end drop in", "auflegen", "leg auf", "beenden",
                                           "Anruf beenden", "Drop In beenden", "Gespräch beenden", "raccroche", "raccrocher",
                                           "cuelga", "colgar", "riattacca", "riaggancia", "ophangen", "hang op", "leg op",
                                           "închide", "închide apelul", "închide Drop In", "termină apelul", "încheie apelul" };
                                                                     /* the blueprint's languages */
    /* a ringing call is answered on these (issue #240): as they are spelled, compared folded; none is a stop or a
     * hang-up, and each is a whole transcript, so "answer the question" is a request as before */
    static const char *const answers[] = { "answer", "answer it", "answer the call", "answer the phone", "pick up",
                                           "pick it up", "accept", "accept the call", "take the call",
                                           "abnehmen", "nimm ab", "annehmen", "Anruf annehmen", "Drop In annehmen",
                                           "rangehen", "geh ran", "abheben", "heb ab",
                                           "décroche", "décrocher", "réponds", "répondre", "accepte l'appel", "prends l'appel",
                                           "contesta", "contestar", "responde", "responder", "atiende", "atender",
                                           "descuelga", "descolgar", "acepta la llamada",
                                           "rispondi", "rispondere", "accetta", "accetta la chiamata",
                                           "opnemen", "neem op", "aannemen", "neem aan", "beantwoorden",
                                           "răspunde", "răspunde la apel", "preia apelul", "acceptă apelul" };
    char w[64], k[64], kw[64];
    size_t n = fold(text, w, sizeof w);
    const char *spoken = run_word.word.spoken;                        /* the active turn's "Echo", not "Echo (de-DE)" */
    if (!*spoken) { wake_phrase_bare(core_wake_phrase(), kw, sizeof kw); spoken = kw; }
    size_t m = fold(spoken, k, sizeof k);                            /* "Alexa, stop" with the wake word sent too */
    if (m && n > m && !strncmp(w, k, m)) memmove(w, w + m, n - m + 1);
    /* The wake word sent too and nothing after it: without the word Home Assistant would have heard nothing and ended
     * quietly (core_no_speech).  So here: not speech that stops a ring (timer_stop_any), nor a request for the agent */
    if (replay_whole && m && n == m && !strcmp(w, k)) {
        fprintf(stderr, "transcript: the wake word alone, as nothing said\n");
        if (run_wake) wake_told_run("no_speech");
        if (voice_linked() && voice->cancel) quiet_cancel(); else core_pipeline_finish();
        return 1;
    }
    if (call_claimed()) {
        if (said(w, stops, sizeof stops / sizeof *stops) || said(w, hangups, sizeof hangups / sizeof *hangups)) {
            core_call_hangup("said hang up");
            atomic_fetch_add(&stopchk_gen, 1);              /* the keyword's check, if one runs, has nothing left to do */
            req_ending(PLUGIN_REQEND_CANCELLED);
            if (voice_linked() && voice->cancel) { barge_in = 0; atomic_store(&streaming, 0); voice->cancel(); quiet_abort = 1; }
            core_pipeline_finish();
            return 1;
        }
        /* "<wake word>, answer" while it rings.  The words are Home Assistant's (its speech to text), and so is any run
         * but one this Echo's own engine started: start_conversation, continue_conversation and -w remote's wake word
         * all open one.  A phone's call Home Assistant answers anyway ("Answer phone call"), so any run does for it.
         * A Drop In ("After the action button") and a plugin's call (docs/plugins.md 4.8) are answered only by a person
         * at the Echo: by voice only with answer_by_voice, which the owner turns on (the page, an import, a preset;
         * Home Assistant has no entity for it), and only in a run that began with this Echo's own wake word.  What that still lets Home
         * Assistant do (put "answer" into such a run's transcript) is docs/SECURITY.md's.  Not answered: the words go
         * on to Home Assistant as without the call, the log says why */
        int who = call_claimed();
        if (call_was == CALL_RINGING && said(w, answers, sizeof answers / sizeof *answers)) {
            const char *no = who == CALL_HFP ? NULL
                           : !answer_voice ? "answering by voice is off (the settings page: Voice, Calls)"
                           : !voice_local_wake() || run_source != PLUGIN_REQ_WAKE_WORD ? "this run did not begin with this Echo's own wake word"
                           : NULL;
            if (no) LOGT(LOG_REQUESTS, "said answer: the call not answered: %s\n", no);
            else if (!call_answer("said answer")) LOGT(LOG_REQUESTS, "said answer: the call no longer rings: on to Home Assistant\n");
            else {
                LOGT(LOG_REQUESTS, "said answer: the call answered, run cancelled\n");
                req_ending(PLUGIN_REQEND_CANCELLED);
                if (voice_linked() && voice->cancel) { barge_in = 0; atomic_store(&streaming, 0); voice->cancel(); quiet_abort = 1; }
                core_pipeline_finish();
                return 1;
            }
        }
    }
    int hit = said(w, stops, sizeof stops / sizeof *stops);
    if (atomic_load(&alarm_on)) {
        if (!hit && !(timer_stop_any && w[0])) return 0;
        core_alarm_stop(hit ? "said stop" : "a request during the ring");
    } else {
        /* 10 s: the keyword's pipeline ends at Home Assistant's end of speech, a few seconds on.  A reply or request the
         * wake word just cut is what the "stop" was for: Home Assistant's wake word has no "stop" keyword (stop_word),
         * and Amazon's can miss it, so "<wake word>, stop" during a reply arrives here as a request */
        /* a ring on another Echo before the music here (ringstop.c, issue #161), by stop_word's rule: not after a cut of
         * this run's own wake word, but after an older one's, which "cut" below still takes as its own */
        char who[96]; int told = hit && !stop_is_here(1) && ringstop_forward(who, sizeof who);
        int cut = hit && !told && mono_ms() - wake_cut_ms < 10000;
        if (told) LOGT(LOG_REQUESTS, "said stop: %s rings: told to stop\n", who);
        if (!hit || !(cut || told || music_stop() || (music_stopped_ms && mono_ms() - music_stopped_ms < 10000))) return 0;
        LOGT(LOG_REQUESTS, "said stop: %s, run cancelled\n", cut ? "what the wake word cut stays ended" : told ? "a ring elsewhere stopped" : "music paused");
    }
    atomic_fetch_add(&stopchk_gen, 1);                      /* the keyword's check, if one runs, has nothing left to do */
    req_ending(PLUGIN_REQEND_CANCELLED);
    if (voice_linked() && voice->cancel) { barge_in = 0; atomic_store(&streaming, 0); voice->cancel(); quiet_abort = 1; }
    core_pipeline_finish();
    return 1;
}

int core_timers_ringing(char *names, size_t cap)
{
    size_t n = 0;
    if (cap) names[0] = 0;
    for (int i = 0; i < nringing && n < cap; i++) n += (size_t)snprintf(names + n, cap - n, "%s%s", i ? ", " : "", ringing[i].name);
    return nringing;
}

int core_timer_ring(int set)
{
    if (set >= 0) timer_ring_s = set;
    return timer_ring_s;
}

int core_timer_sound(int set)
{
    if (set >= 0 && set <= TIMER_SOUND_CUSTOM && (set == TIMER_SOUND_BEEP || sound_present(timer_sounds[set]))) atomic_store(&timer_sound, set);
    return atomic_load(&timer_sound);
}

void core_timer_sound_default(void) { if (core_timer_sound(TIMER_SOUND_TIMER) != TIMER_SOUND_TIMER) core_timer_sound(TIMER_SOUND_BEEP); }

void core_timer_sound_preview(void) { atomic_store(&preview, 1); }

int core_timer_stop_any(int set)
{
    if (set >= 0) timer_stop_any = set != 0;
    return timer_stop_any;
}

int music_register(const struct music_source *s)
{
    int n;
    pthread_mutex_lock(&sources_mu);
    n = atomic_load(&nsources);
    if (n < MUSIC_SOURCES) { sources[n] = s; atomic_store(&nsources, n + 1); }
    else n = -1;
    pthread_mutex_unlock(&sources_mu);
    if (n < 0) fprintf(stderr, "music: no place for another source (%s)\n", s->id);
    return n;
}

/* every source but EXCEPT (-1: all) told that another one took over, or a call began */
static void music_pause_all(int except)
{
    int n = atomic_load(&nsources);
    for (int i = 0; i < n; i++) if (i != except && sources[i]->pause) sources[i]->pause();
}

/* N went off: a source made silent for the others (a phone without remote control) is heard again once none is on */
static void music_unyield(int except)
{
    int n = atomic_load(&nsources), on = atomic_load(&music_on);
    for (int i = 0; i < n; i++) if (i != except && !(on & ~(1 << i)) && sources[i]->unyield) sources[i]->unyield();
}

/* The newest music source wins: one that starts pauses every other one that plays (Sendspin: the whole group through
 * the controller role, since a player cannot tell whether it has the group to itself; a phone over Bluetooth through
 * AVRCP, and without it the phone only goes unheard until the others stop).  No automatic resume */
void core_music(int source, int on)
{
    if (source < 0 || source >= MUSIC_SOURCES) return;
    int bit = 1 << source, was = on ? atomic_fetch_or(&music_on, bit) : atomic_fetch_and(&music_on, ~bit), n = atomic_load(&nsources);
    if (on && !(was & bit))
        for (int i = 0; i < n; i++) if (i != source && was & 1 << i && sources[i]->pause) sources[i]->pause();
    if (!on && was & bit) music_unyield(source);
    if (!was != !atomic_load(&music_on)) playback_hint();
}

/* HASSMIC_FAKE_SOURCE=<file>, the PC's tests only: a stand-in music source in the table (a phone over Bluetooth cannot
 * play on a PC: a2dp.c needs a controller and a phone), so that "the newest source wins" is tried against a source
 * beside Sendspin's.  It plays while the file says "play" (the test writes it); what the core asks of it goes into
 * the log and the file ("paused" for a pause from another source or a call, "stopped" for the stop word or the
 * button) */
static const char *fake_src_file;
static int fake_src = -1;
static atomic_int fake_on;
static void fake_say(const char *word)
{
    FILE *f = fopen(fake_src_file, "w"); if (f) { fprintf(f, "%s\n", word); fclose(f); }
    fprintf(stderr, "fake source: %s\n", word);
    if (atomic_exchange(&fake_on, 0)) core_music(fake_src, 0);
}
static void fake_pause(void) { if (atomic_load(&fake_on)) fake_say("paused"); }
static int fake_stop(void) { if (!atomic_load(&fake_on)) return 0; fake_say("stopped"); return 1; }
static int fake_button(int resume) { return resume ? 0 : fake_stop(); }
static void *fake_thread(void *arg)
{
    (void)arg;
    for (;;) {
        char b[16] = ""; FILE *f = fopen(fake_src_file, "r");
        if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
        int play = !strncmp(b, "play", 4);
        if (play != atomic_load(&fake_on)) { atomic_store(&fake_on, play); fprintf(stderr, "fake source: %s\n", play ? "plays" : "silent"); core_music(fake_src, play); }
        usleep(100000);
    }
    return NULL;
}
static void fake_source_start(void)
{
    static const struct music_source src = { "stand-in", fake_pause, fake_stop, fake_button, NULL, NULL, NULL };
    pthread_t t;
    if (!(fake_src_file = getenv("HASSMIC_FAKE_SOURCE")) || (fake_src = music_register(&src)) < 0) return;
    if (!pthread_create(&t, NULL, fake_thread, NULL)) pthread_detach(t);
}

/* the Echo's volume moved: every source's remote hears of it (Sendspin's server, a phone's AVRCP) */
static void music_volume_changed(int v)
{
    int n = atomic_load(&nsources);
    for (int i = 0; i < n; i++) if (sources[i]->volume_changed) sources[i]->volume_changed(v);
    tell_plugins();                     /* `audio.volume` plugins (VOLUME), `state` ones (STATE): plugin.c */
}

/* the action button: the first round pauses what plays, the second resumes what the button or a stop paused; the
 * first source that takes it ends both */
static int music_button(void)
{
    int n = atomic_load(&nsources);
    for (int round = 0; round < 2; round++)
        for (int i = 0; i < n; i++) if (sources[i]->button && sources[i]->button(round)) return 1;
    return 0;
}

static int music_skip(int dir)
{
    int n = atomic_load(&nsources);
    for (int i = 0; i < n; i++) if (sources[i]->skip && sources[i]->skip(dir)) return 1;
    return 0;
}

#define SOUND_TO_MIC (CAP_RATE * 85 / 1000)         /* speaker to mic stream (2026-09-30) */
static void sound_start(int automatic)              /* earcon thread: a sound goes to the mixer */
{
    auto_wake_playing = automatic;
    if (automatic) atomic_store(&auto_wake_span.to, 0);
    long long from = (long long)(cap_clock() + SOUND_TO_MIC);
    sound_taken = from <= atomic_load(&sound_spans[sound_span].to);     /* its span goes on: from stays */
    if (!sound_taken) {
        sound_span = (sound_span + 1) % (int)(sizeof sound_spans / sizeof *sound_spans);
        atomic_store(&sound_spans[sound_span].to, 0);   /* empty first: sound_in never pairs the old from with to below */
        atomic_store(&sound_spans[sound_span].from, from);
    }
    atomic_store(&sound_spans[sound_span].to, LLONG_MAX);
}
static void sound_over(void)                        /* earcon thread: it played; the room's tail goes on for a while */
{
    long long tail = (long long)(cap_clock() + CAP_RATE / 4);
    atomic_store(&sound_spans[sound_span].to, tail);
    if (auto_wake_playing && atomic_load(&auto_wake_span.to)) atomic_store(&auto_wake_span.to, tail);
    auto_wake_playing = 0;
}

/* the earcon thread: the mixer took a sound, which plays after lead_ms of silence (audio.h) */
static void earcon_started(unsigned lead_ms)
{
    uint64_t now = cap_clock() + (uint64_t)lead_ms * CAP_RATE / 1000;
    if (auto_wake_playing && !atomic_load(&auto_wake_span.to)) {
        atomic_store(&auto_wake_span.from, (long long)(now + SOUND_TO_MIC));
        atomic_store(&auto_wake_span.to, LLONG_MAX);
    }
    /* a ring's or a timer's tone comes here too: no span; the preview's three blips one span: from the first */
    if (atomic_load(&sound_spans[sound_span].to) == LLONG_MAX && !sound_taken) {
        sound_taken = 1;
        atomic_store(&sound_spans[sound_span].from, (long long)(now + SOUND_TO_MIC));
    }
    earsup_started(now);
}

/* Our sounds and timers at their own volume (separate volumes): the Earcon stream plays at MainVolume, the loudest
 * of music, sounds and timers, so the quieter ones are turned down here (mix_apply).  A copy to free, or NULL to play
 * them as they are */
static short *scaled(const short *pcm, size_t n, int q16)
{
    short *out;
    if (q16 >= 65536 || !(out = malloc(n * sizeof *out))) return NULL;      /* no memory: it plays unscaled, loud */
    for (size_t i = 0; i < n; i++) out[i] = (short)((pcm[i] * q16 + 32768) >> 16);      /* rounded, as audio_mixer.c */
    return out;
}

static int ring_sound;
static int ring_go(void) { return atomic_load(&call_ring) == ring_sound && !atomic_load(&sounds_pending); }
/* The ring time begins as the ring is heard: a timer that ends while a pipeline (or a call's ring) keeps its sound back
 * would run out unheard */
static void ring_heard(void)
{
    long long ms = atomic_exchange(&ring_due, 0);
    if (ms) atomic_store(&alarm_until, mono_ms() + ms);
}
/* a timer's sound plays on until it is stopped or rings out, and gives way to a pipeline (speech to text must hear the
 * user, not the ring), our other sounds and a Drop In's ring; then it starts again from the top */
static int alarm_go(void)
{
    if (!atomic_load(&alarm_on) || mono_ms() > atomic_load(&alarm_until) || atomic_load(&run_busy) || atomic_load(&sounds_pending)
        || atomic_load(&call_ring) >= 0) return 0;
    ring_heard();                       /* here, not once a round: a timer that ends under another's ring is heard at once */
    return 1;
}
static int preview_go(void)
{
    return mono_ms() < atomic_load(&preview_until) && !atomic_load(&alarm_on) && !atomic_load(&busy) && !atomic_load(&sounds_pending)
           && atomic_load(&call_ring) < 0;
}

/* A chime of one's own may last seconds (sounds.c): past stock's length it gives way as the rings do, to our other
 * sounds, a Drop In's ring, a timer, and a pipeline that starts under it (the stop or button that cancels it, too;
 * one playing over a pipeline stays: the wake sound).  Shorter ones finish, as they always did: volume ticks must not
 * cut each other */
#define CHIME_FINISHES_MS 2000
static int chime_busy;
static int chime_go(void)
{
    return !atomic_load(&sounds_pending) && atomic_load(&call_ring) < 0 && !atomic_load(&alarm_on) && (chime_busy || !atomic_load(&busy));
}

/* The ring's blip as loud as Alexa's timer tone: BS.1770 loudness of its cycle (three blips, 0.8 s of silence) at a peak
 * of 6000 is -20.8 LUFS, the tone's -16.6 (donut; -16.2 on the Shows), so the ring takes 4.3 dB more (issue #63).  The
 * same blip standing in for the wake and touch sounds keeps 6000 */
#define BEEP_PEAK 9850

static void *earcon_thread(void *arg)
{
    enum { RATE = 48000, N = RATE * 12 / 100 };
    static short tone[N], beep[N];
    static const char *const snd_names[SND_COUNT] = { "wake", "touch", "mics off", "mics on", "volume", "bluetooth connected",
                                                                "bluetooth disconnected", "identify", "drop in", "call connected",
                                                                "call ended", "incoming call", "outgoing call", "timer", "alarm",
                                                                "own timer sound" };
    (void)arg;
    for (int i = 0; i < N; i++) {           /* 120 ms rising two-tone blip with 10 ms fades */
        double f = i < N / 2 ? 880.0 : 1320.0, env = fmin(1.0, fmin(i, N - i) / (RATE * 0.01));
        tone[i] = (short)(6000 * env * sin(2 * M_PI * f * i / RATE));
        beep[i] = (short)(BEEP_PEAK * env * sin(2 * M_PI * f * i / RATE));
    }
    for (;;) {
        if (mono_ms() > atomic_load(&timers_stale_at)) {               /* a timer Home Assistant forgot; first: a Drop In's ring continues */
            pthread_mutex_lock(&core_lock); timers_prune(); pthread_mutex_unlock(&core_lock);
        }
        /* Amazon's own sounds where the image has them; the generated blip stands in for the wake and touch sounds otherwise */
        for (int p = atomic_exchange(&sounds_pending, 0), s = 0; p && s < SND_COUNT; s++) {
            const short *pcm; size_t n; unsigned rate;
            int automatic = s == SND_WAKE && (p & AUTO_WAKE_SOUND);
            if (!(p & 1 << s) && !automatic) continue;
            atomic_store(&earcon_sounding, 1);
            if (sound_get((enum sound)s, &pcm, &n, &rate)) fprintf(stderr, "sound: %s\n", snd_names[s]);
            else if (s == SND_WAKE || s == SND_TOUCH || s == SND_IDENTIFY) { pcm = tone; n = N; rate = RATE; }
            else pcm = NULL;
            if (pcm) {
                short *quiet = scaled(pcm, n, atomic_load(s == SND_VOLUME ? &click_q16 : &sounds_q16));
                if (quiet) pcm = quiet;
                sound_start(automatic);
                earsup_play(pcm, n, rate, cap_clock());
                if (n > (size_t)rate * CHIME_FINISHES_MS / 1000) { chime_busy = atomic_load(&busy); play_earcon_while(pcm, n, rate, chime_go); }
                else play_earcon(pcm, n, rate);
                sound_over();
                free(quiet);
                sound_played((enum sound)s);
            }
            atomic_store(&earcon_heard_until, mono_ms() + 250);         /* speaker to mic stream: 85 ms, and the room's tail */
            atomic_store(&earcon_sounding, 0);
        }
        { int r = atomic_load(&call_ring); const short *pcm; size_t n; unsigned rate;     /* a call rings: cut off when answered */
          if (r >= 0 && mono_ms() >= atomic_load(&call_ring_at) && sound_get((enum sound)r, &pcm, &n, &rate)) {
              short *quiet = scaled(pcm, n, atomic_load(&sounds_q16));     /* one of our sounds: at their volume */
              ring_sound = r; play_earcon_while(quiet ? quiet : pcm, n, rate, ring_go); free(quiet); sound_played((enum sound)r); usleep(300000); continue; } }
        int pv = atomic_exchange(&preview, 0) && !atomic_load(&alarm_on);   /* none during a ring, nor after it */
        if (atomic_load(&alarm_on) || pv) {             /* timer finished: its sound, or a triple blip every 1.2 s, until the ring time */
            if (!pv && mono_ms() > atomic_load(&alarm_until)) {
                pthread_mutex_lock(&core_lock);
                if (mono_ms() > atomic_load(&alarm_until)) core_alarm_stop("rang out");     /* not a timer that just came */
                pthread_mutex_unlock(&core_lock);
            } else if (!atomic_load(pv ? &busy : &run_busy)) {
                int ts = atomic_load(&timer_sound); const short *pcm = beep; size_t n = N; unsigned rate = RATE;
                if (ts != TIMER_SOUND_BEEP && !sound_get(timer_sounds[ts], &pcm, &n, &rate)) { pcm = beep; n = N; rate = RATE; }  /* gone: the blip */
                short *quiet = scaled(pcm, n, atomic_load(&timers_q16));
                if (pv) { atomic_store(&preview_until, mono_ms() + PREVIEW_MS); atomic_store(&earcon_sounding, 1); sound_start(0); }
                if (pcm != beep) {
                    play_earcon_while(quiet ? quiet : pcm, n, rate, pv ? preview_go : alarm_go);
                    if (!pv) alarm_go();        /* no stream to be had: it never asked, and the ring would have no end */
                }
                else { if (!pv) ring_heard(); for (int k = 0; k < 3; k++) play_earcon(quiet ? quiet : beep, N, RATE); }
                free(quiet);
                if (pv) { sound_over(); atomic_store(&earcon_heard_until, mono_ms() + 250); atomic_store(&earcon_sounding, 0); }
                else if (pcm == beep) usleep(800000);
            }
            /* in the background while a pipeline runs: speech to text must hear the user, not the ring */
        }
        usleep(20000);
    }
    return NULL;
}

/* The buttons in Home Assistant (issue #26): one event entity, "Button", told of every press and hold beside what the
 * button does on the Echo, so an automation can stop its own alarm clock with the action button or skip a track with
 * a volume key held.  Holds at 1 s, well before acebuttond's 5 s and the reset at 10 s (buttons.c) */
const char *const core_button_events[] = { "action", "action_hold", "volume_up", "volume_up_hold", "volume_down", "volume_down_hold" };
const int core_button_nevents = sizeof core_button_events / sizeof core_button_events[0];

const char *const core_plugin_events[] = { "installed", "updated", "removed", "synced" };
const int core_plugin_nevents = sizeof core_plugin_events / sizeof core_plugin_events[0];

/* `synced` events no link of Home Assistant's took yet, and the ids of those that went out, for web.c's notes
 * (core.h).  Both core_lock.  Full: the oldest makes room, said in the log; web.c takes no sync without the button
 * while it keeps PLUGIN_HELD notes whose event Home Assistant has not had (standing ones and dismissed ones
 * together, its SYN_KEPT), so an event held here always has its note there and this is not reached */
static char plugin_held[PLUGIN_HELD][32], plugin_said[PLUGIN_HELD][32];
static int plugin_nheld, plugin_nsaid;

/* (plugin_said full: web.c takes them every second, so only when its thread stood that long.  The note of the one
 * dropped stays "not told", and its event goes out once more after the next start: twice is said here, lost is not) */
#define SAID_LOST "more `synced` events went out to Home Assistant than the settings page's notes took note of: the oldest is forgotten, and is said to Home Assistant again after the next start"
static void plugin_queue(char q[][32], int *n, const char *id, const char *lost)       /* lock held */
{
    if (*n == PLUGIN_HELD) {
        if (lost) fprintf(stderr, "plugins: %s\n", lost);
        memmove(q[0], q[1], sizeof q[0] * (PLUGIN_HELD - 1)); (*n)--;
    }
    snprintf(q[(*n)++], sizeof q[0], "%s", id);
}

/* Plugins in Home Assistant (plugin.c, docs/plugins.md 4.10).  No lock held: the broker's thread and the stream's
 * call these; the protocol's functions want core_lock */
void core_plugin_entity(unsigned key, const char *type)
{
    pthread_mutex_lock(&core_lock);
    if (connected && proto->plugin_entity) proto->plugin_entity(key, type);
    pthread_mutex_unlock(&core_lock);
}
void core_plugin_entities_changed(void) { pthread_mutex_lock(&core_lock); core_entities_changed(); pthread_mutex_unlock(&core_lock); }
void core_plugin_music_changed(void)
{
    pthread_mutex_lock(&core_lock);
    if (connected && proto->music_changed) proto->music_changed();
    pthread_mutex_unlock(&core_lock);
}

void core_plugin_event(int what, const char *id)
{
    int got;
    if (what < 0 || what >= core_plugin_nevents) return;
    pthread_mutex_lock(&core_lock);
    got = connected && proto->plugin ? proto->plugin(core_plugin_events[what]) : 0;
    if (what == PLUGIN_SYNCED && got) plugin_queue(plugin_said, &plugin_nsaid, id, SAID_LOST);
    else if (what == PLUGIN_SYNCED) plugin_queue(plugin_held, &plugin_nheld, id, "more `synced` events are held for Home Assistant than are kept: the oldest is dropped (the settings page's notes and this log have it)");
    pthread_mutex_unlock(&core_lock);
    /* (said for every type: with plugins off there is no entity, with no link nobody hears; only `synced` waits) */
    fprintf(stderr, "plugins: %s %s%s\n", id, core_plugin_events[what],
            got ? "" : !settings_on("plugins") ? (what == PLUGIN_SYNCED ? " (plugins are off: Home Assistant has no \"Plugin\" entity to hear of it; held until it has)" : " (plugins are off: Home Assistant has no \"Plugin\" entity to hear of it)")
                : what == PLUGIN_SYNCED ? " (held for Home Assistant until its link is up)" : " (Home Assistant has no link up to hear of it)");
}

void core_plugin_held_flush(void)       /* lock held: a link subscribed */
{
    while (plugin_nheld && connected && proto->plugin && proto->plugin("synced") > 0) {
        fprintf(stderr, "plugins: %s synced (said to Home Assistant now that its link is up)\n", plugin_held[0]);
        plugin_queue(plugin_said, &plugin_nsaid, plugin_held[0], SAID_LOST);
        memmove(plugin_held[0], plugin_held[1], sizeof plugin_held[0] * (size_t)--plugin_nheld);
    }
}

int core_plugin_told(char *id, size_t cap)
{
    int r = 0;
    pthread_mutex_lock(&core_lock);
    if (plugin_nsaid) { snprintf(id, cap, "%s", plugin_said[0]); memmove(plugin_said[0], plugin_said[1], sizeof plugin_said[0] * (size_t)--plugin_nsaid); r = 1; }
    pthread_mutex_unlock(&core_lock);
    return r;
}

static void button_event(int key, int hold)     /* any thread but the lock's holder */
{
    const char *e = core_button_events[key * 2 + !!hold];
    fprintf(stderr, "button: %s\n", e);
    pthread_mutex_lock(&core_lock);
    if (connected && proto->button) proto->button(e);
    pthread_mutex_unlock(&core_lock);
    /* and the plugins with `button`: the same presses, from the same place.  Every exclusion of Home
     * Assistant's (a press that served a wait for the button, a hold that served a note: on_action, on_held and
     * buttons.c never call this for those) holds for them by being this one call */
    plugin_button(key, hold);
}

/* A ring or a call that ended without the press (rang out, cancelled, "stop", the other side hung up): whoever was
 * about to end it presses a moment late, and buttons.c tells a single press MULTI_MS late with multi_press on.
 * rang_over stamps the end before the flags fall, and they are read before the stamp here: no press sees neither.
 * 1: the press ends what rings or runs, 0: nothing does, 2: it comes right after such an end */
#define RANG_MS 2000
static int press_ends(void)
{
    if (atomic_load(&alarm_on) || call_claimed() != CALL_NOBODY) return 1;
    long long t = atomic_load(&rang_at);
    return t && mono_ms() - t < RANG_MS ? 2 : 0;
}

/* Action button: stop a ringing timer; else cancel a running pipeline; else pause what plays (Bluetooth device first,
 * then Sendspin), or resume what the button paused; else talk.  A ring goes before the music, as for "<wake word>,
 * stop" (stop_word): with music playing the press used to pause it and leave the timer ringing.  Home Assistant hears
 * of it, but not of a press that approved a login or a phone: an automation on the button must not run whenever
 * someone lets in a browser.
 * The press is offered to the page's one wait first (a login, adb, a plugin's install), then to a phone's setup, which
 * takes it only while a phone is connected and the ring shows its wait (improv.c improv_authorize), never from the
 * music or the assistant otherwise.  web.c "what waits for the action button" has the rule for the two together: no
 * browser that is not approved is armed while a phone is connected to an Echo that offers the setup for its lost
 * network (set up and ten minutes without one: the only Echo that shows a wait for a phone) or its press's time
 * runs, a login armed before the phone came ends unapproved at the press, and the end of the phone's wait, by the
 * press or without, holds strangers back as the end of a wait of the page's does.  What the order cannot do is
 * tell whose phone waits: the ring shows that one does, and the press lets whatever is connected in the next
 * minute switch the Wi-Fi once (improv.c's header, docs/SECURITY.md) */
static void on_action(void)
{
    /* A timer or an alarm that rings and a call are what a press at the Echo ends, and what whoever presses came for:
     * that press is no wait's (web.c web_approve has why: whoever can make the Echo ring got in with it) */
    int ends = press_ends();
    if (web_approve(ends)) return;                      /* a login, adb or a plugin's install of the settings page waited for this press */
    if (!ends && improv_authorize()) return;            /* a phone setting up the network did */
    button_event(BUTTON_ACTION, 0);
    if (core_call_button()) return;                     /* a call rang (answered) or ran (ended): Drop In's, a plugin's */
    pthread_mutex_lock(&core_lock);
    /* An ESPHome reservation during Wyoming standby also takes priority over background music. */
    int busy = state == LISTENING || state == THINKING || duplex_playing() || playback_owner() != voice;
    pthread_mutex_unlock(&core_lock);
    if (!busy && !atomic_load(&alarm_on) && music_button()) return;   /* a ring is trigger's to stop */
    atomic_store(&trigger_pending, 2);                  /* 2: touch */
}

/* Action button pressed twice (next) or three times (previous), setting multi_press: skips on what plays (a phone over
 * Bluetooth first, then Sendspin, as the single press pauses); with nothing to skip, the assistant busy, a Drop In call,
 * a ringing timer or a login waiting for the button, it is a single press, as without the setting.  Home Assistant's "Button" event
 * hears whatever acts as a single press, never a skip */
static void on_multi(int n)
{
    int dir = n == 2 ? 1 : -1;
    int ends = press_ends();
    if (ends != 1 && (web_approve(ends) || (!ends && improv_authorize()))) return;    /* a login or a phone's setup waited for a press: these were it */
    pthread_mutex_lock(&core_lock);
    int busy = state == LISTENING || state == THINKING;
    pthread_mutex_unlock(&core_lock);
    /* a call in any state (one ringing here included) is the single press's to answer or end, never a skip; so is a
     * ringing timer, to stop */
    int call = call_claimed() != CALL_NOBODY;
    if (!busy && !call && !atomic_load(&alarm_on) && music_skip(dir)) return;
    on_action();
}

/* The action button held for a second (buttons.c; on the PC SIGURG): the settings page's wait for a copied plugin's
 * note (web.c W_NOTE) takes it if one is armed, and then it is not Home Assistant's "Button" hold as well: an
 * automation on action_hold must not run because somebody dismissed a note.  1: used up.  DOWN_MS: when the button
 * went down; a wait armed after that is not served (web_hold).  The hold going on is on_hold's all the same (the
 * warning at 5 s, the reset at 10 s) */
static int on_held(long long down_ms) { return web_hold(down_ms); }

/* Action button held: at 5 s the ring warns, at 10 s everything is forgotten (core_reset).  acebuttond still sees the
 * button: its 5 s hold starts Amazon's setup, whose services are stopped (nothing happens, checked: PLAN.md), and its
 * 21 s hold is Amazon's factory reset, which the reset here comes long before.  With the setting button_reset off
 * (issue #429) none of this comes (buttons.c), and nothing would come before Amazon's: root stops what carries that
 * one out (main.sh stock_reset). */
static void on_hold(int stage)
{
    if (stage == 1) { led("-s", "factory-reset"); fprintf(stderr, "action button held 5 s: reset at 10 s\n"); }
    else if (stage == 0) { led("-u", "factory-reset"); fprintf(stderr, "action button let go: no reset\n"); }
    else core_reset("action button held 10 s");
}

static void mute_latch(int muted, int sound)
{
    static int last = 0;
    fprintf(stderr, "mic mute button: %d\n", muted);
    ringlive_yield();                   /* ledcontroller's red ring comes: the live ring's SIGTERM leaves it alone */
    pthread_mutex_lock(&core_lock);
    int was = last || soft_mute; last = muted;
    if (!muted && soft_mute) { soft_mute = 0; fprintf(stderr, "soft mute: 0 (released with the button)\n"); }
    mute_update(was, sound);
    pthread_mutex_unlock(&core_lock);
    ringlive_yield_end();               /* core_muted() holds the writer off now */
}

static void on_mute(int muted) { mute_latch(muted, 1); }       /* hardware latch changed (button) */

/* Volume: 10 % per press like stock (3 of the ring's 30 steps on donut, board.volume_steps).  The volume_step-NN animations show 2 s and then loop
 * black forever, so the previous one has to be unset or they pile up in ledcontroller; a timer clears the last one. */
static int volume = -1;                      /* 0..100, read from the device on first use */
/* lock held: what plugins with `state` or `audio.volume` are told (plugin.c, which says it only where it changed).
 * The volume as it was read last (-1 before the first read: nothing is said until then) */
static void tell_plugins(void) { if (volume >= 0) plugin_core_state(state, core_muted(), volume); }
static char vol_pat[32];
static atomic_llong vol_clear_at;

static long long mono_ms(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int read_volume(void) { return vol_read(VOL_MAIN, 40); }

/* The backend keeps one volume per kind of stream (audio.h).  VOL_MAIN is what the stock volume keys move and covers
 * music and sounds; the assistant's replies follow VOL_TTS alone.  One knob for the user: both, the loudest of the
 * four while the volumes are separate (mix_target, mix_apply).
 *
 * Separate volumes (setting separate_volumes, issue #32): off, one volume for everything, as stock.  On, four of
 * their own, 0..100 each: music (`volume`: what the media player, Sendspin and the keys show), the assistant's replies
 * and announcements, our sounds (wake, buttons, Bluetooth, Drop In's chimes), timers and Drop In calls (the far end).  What the Echo does with a
 * volume (Echo Dot 2, docs/re-platform.md): the mixer has MainVolume for the Music, Earcon and Voip streams, TTSVolume
 * for TTS and AlarmVolume for Alarm, and Amazon's speaker processing (libasp) adds up to 14.5 dB to everything once its
 * own volume is 90 or more, which is whichever of MainVolume and TTSVolume was set last (AlarmVolume never moves it:
 * the Alarm stream topped out 12 dB under the others).  So both mixer volumes stay at the loudest of the four, where
 * libasp agrees with them, and each kind is turned down in our own PCM by what the Echo's curve puts between its volume
 * and that one (vol_db): 30 sounds the same on every slider, and as 30 on a stock Echo.  Music, the phone's Bluetooth
 * audio and Drop In through the backend (audio_music_gain), replies too (audio_tts_gain), sounds and timers in the
 * earcon thread.  Home Assistant's media (media_player.play_media) plays on the TTS stream, but is music (tts_kind).
 * A Bluetooth speaker with absolute volume takes the loudest's place: the mixer plays at full scale, the speaker is set
 * to the loudest (a2dp_speaker_volume), the rest turned down as on the Echo's speaker (the Echo's curve standing in for
 * the speaker's, which no one measured), and its own buttons move the music (core_speaker_volume).
 * Replies, sounds, timers and calls each have a volume of their own or follow the music's, some points above or below
 * it (music + offset, clamped to 0..100: a volume like the others, so at offset 0 the music's own loudness).  Calls
 * follow it by default, as they did before they had a volume (the Voip stream follows MainVolume; its curve is taken
 * to be the Music stream's, docs/re-platform.md). */
static int vol_split;                        /* under lock */
/* Even volume steps (setting even_volume): off, a volume plays where the Echo's own curve puts it, as stock, which is
 * anything but even: the Echo Show 5's (Android's media curve, applied digitally in AudioFlinger) has 46 dB in the
 * bottom half and 20 in the top, and its 31 indices take 3 or 4 of our points each, so a slider moved by a point
 * often does nothing (45, 46 and 47 all play index 14); the Dot 2's gains 1 dB from 60 to 70 and 10 from 90 to 100
 * (volcurve.c).  On, each point is the same number of dB (EVEN_FLOOR_DB at 1 up to 0 dB at 100: 5 dB a press of the
 * keys at their default step; 0 silent): the mixer (the Show's index) goes to the lowest point of the measured curve
 * at least that loud (board_vol_at, so what it plays there is what was measured) and our PCM takes off the rest, at
 * most the gap between two points (8.8 dB at the Show's bottom, 10 at the Dot's top).  That costs nothing on these
 * Echos: their outputs are 16-bit (the Show's primary output is AUDIO_FORMAT_PCM_16_BIT at 48 kHz), and turning
 * 16-bit audio down before the mixer rounds at the same -96 dBFS floor the output's own quantisation has.  So
 * MainVolume is not the volume here either, as with separate volumes (stream_owns_volume).  A Bluetooth speaker
 * with absolute volume sets its own loudness from the number, as before.  On by default; off gives stock's curve
 * back. */
static int vol_even = 1;                     /* under lock; on by default */
#define EVEN_FLOOR_DB (-50.0f)
static struct { int level, linked, offset; } kinds[VOL_KINDS] = { { 40, 0, 0 }, { 40, 0, 0 }, { 40, 0, 0 }, { 40, 1, 0 } };   /* under lock */
static int tts_media;                        /* under lock: the TTS stream plays Home Assistant's media */
static int tts_written = -1, main_written = -1;     /* under lock: TTSVolume and MainVolume as we last set them */
static int speaker_mode;                     /* under lock: SPEAKER_* */
static int echo_own_volume;                  /* under lock: the Echo's volume, set aside while speaker_mode */

static void volume_led(int v, int assistant);
static int clamp100(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }
static int clamp_offset(int v) { return v < -VOL_OFFSET_MAX ? -VOL_OFFSET_MAX : v > VOL_OFFSET_MAX ? VOL_OFFSET_MAX : v; }

static float vol_db(int v) { return board_vol_db(v); }      /* the Echo's volume curve (volcurve.c) */

/* lock held: what volume v should sound like, dB under full: the Echo's curve, or even steps */
static float want_db(int v) { return !vol_even ? vol_db(v) : v <= 0 ? -INFINITY : EVEN_FLOOR_DB * (100 - v) / 99; }

/* lock held: MainVolume (the Show's index) is the volume, as stock; else ours is kept in state/volume.music */
static int stream_owns_volume(void) { return !vol_split && !vol_even; }

/* lock held: what a kind (VOL_*) plays at now, its own volume or the music's moved by its offset */
static int kind_volume(int k) { return kinds[k].linked ? clamp100(core_volume() + kinds[k].offset) : kinds[k].level; }

/* lock held: what everything is turned down from: the volume, or the loudest kind */
static int loudest(void)
{
    int v = core_volume();
    if (vol_split)
        for (int k = 0; k < VOL_KINDS; k++)   /* a call's volume only while one is on: no hidden loud one moves the rest */
            if ((k != VOL_CALLS || atomic_load(&in_call)) && kind_volume(k) > v) v = kind_volume(k);
    return v;
}

/* lock held: what MainVolume and TTSVolume both are now: the loudest (with even steps the curve's point at least as
 * loud as it should sound), or full scale for a speaker that sets the volume */
static int mix_target(void)
{
    if (speaker_mode == SPEAKER_ABSOLUTE) return 100;
    return vol_even ? board_vol_at(want_db(loudest())) : loudest();
}

/* lock held: a kind's volume, the volume itself while they are not separate */
static int kind_now(int k)
{
    return vol_split ? kind_volume(k) : core_volume();
}

/* lock held: what audio for volume v is multiplied by: 1 at the mixer's own, 0 at volume 0 */
static float mix_gain(int v)
{
    if (stream_owns_volume()) return 1;
    if (v <= 0) return 0;
    if (vol_even && speaker_mode != SPEAKER_ABSOLUTE) return powf(10.0f, (want_db(v) - vol_db(mix_target())) / 20.0f);
    return powf(10.0f, (vol_db(v) - vol_db(loudest())) / 20.0f);
}

static void mix_apply(void)                  /* lock held: the mixer's volumes and our gains, as they should be now */
{
    int v = mix_target();
    if (v != main_written) { vol_write(VOL_MAIN, v); main_written = v; }
    if (v != tts_written) { vol_write(VOL_TTS, v); tts_written = v; }
    static int spk_was = -1;
    int spk = speaker_mode == SPEAKER_ABSOLUTE ? loudest() : -1;
    if (spk >= 0 && spk != spk_was) LOGT(LOG_MUSIC, "volume: the speaker at %d\n", spk);
    spk_was = spk;
    a2dp_speaker_volume(loudest());
    audio_music_gain(mix_gain(core_volume()));
    audio_tts_gain(mix_gain(tts_media ? core_volume() : kind_now(VOL_ASSISTANT)));
    atomic_store(&sounds_q16, (int)lroundf(mix_gain(kind_now(VOL_SOUNDS)) * 65536));
    atomic_store(&timers_q16, (int)lroundf(mix_gain(kind_now(VOL_TIMERS)) * 65536));
    audio_call_gain(mix_gain(kind_now(VOL_CALLS)));
    hfp_call_volume(kind_now(VOL_CALLS));          /* a phone's call: its speaker gain follows (only stored here) */
}

static void tts_kind(int media)              /* the playback thread, at each start of the TTS stream */
{
    pthread_mutex_lock(&core_lock);
    tts_media = media;
    speak_media = media; atomic_store(&run_busy, run_open()); duck_busy(run_open());     /* duck.c: media is no run */
    mix_apply();
    pthread_mutex_unlock(&core_lock);
}

/* The music volume while the volumes are separate or the steps even: MainVolume is then the loudest of three, or a
 * point of the curve, and says nothing about it, so it is kept here (and read at start instead of MainVolume) */
static const char *music_volume_path(void)
{
    static char p[256]; const char *d = getenv("HASSMIC_STATE");
    snprintf(p, sizeof p, "%s/volume.music", d ? d : "/data/local/hassmic/state");
    return p;
}
static int music_dirty;                      /* under lock: volume.music to be written (music_volume_write) */
static void music_volume_keep(void)          /* lock held */
{
    music_dirty = !stream_owns_volume();
    if (stream_owns_volume()) unlink(music_volume_path());
}

/* volume_sync's thread, outside the lock: a write with its fsyncs takes tens of ms on the flash, and the volume moves
 * in bursts (keys held, Home Assistant's slider, Sendspin); so at most once a second, the last value */
static void music_volume_write(void)
{
    char t[8];
    pthread_mutex_lock(&core_lock);
    int v = speaker_mode ? echo_own_volume : volume, go = music_dirty;      /* a speaker that came meanwhile */
    music_dirty = 0;
    pthread_mutex_unlock(&core_lock);
    if (!go) return;
    snprintf(t, sizeof t, "%d\n", v);
    statefile_write(music_volume_path(), 0644, t, strlen(t));
    pthread_mutex_lock(&core_lock);
    if (stream_owns_volume()) unlink(music_volume_path());      /* switched off meanwhile */
    pthread_mutex_unlock(&core_lock);
}

int core_separate_volumes(int set)
{
    if (set >= 0 && (set != 0) != vol_split) {
        /* on: each starts where everything was on the Echo's own speaker, so nothing jumps (levels after it, from
         * state/config or an import, then win: settings.c lists them later) */
        if (set) for (int k = 0; k < VOL_KINDS; k++) kinds[k].level = speaker_mode ? echo_own_volume : core_volume();
        vol_split = set != 0;
        if (!vol_split || speaker_mode == SPEAKER_NONE) music_volume_keep();    /* not a Bluetooth speaker's: core_speaker */
        mix_apply();
    }
    return vol_split;
}

int core_even_volume(int set)
{
    if (set >= 0 && (set != 0) != vol_even) {
        vol_even = set != 0;
        if (stream_owns_volume() || speaker_mode == SPEAKER_NONE) music_volume_keep();
        mix_apply();
        LOGT(LOG_MUSIC, "volume: even steps %s, mixer at %d\n", vol_even ? "on" : "off", mix_target());
    }
    return vol_even;
}
int core_kind_volume(int k, int set) { if (set >= 0) { kinds[k].level = clamp100(set); mix_apply(); } return kinds[k].level; }

int core_call_volume(int v)
{
    pthread_mutex_lock(&core_lock);
    if (v >= 0) {
        v = clamp100(v);
        if (!vol_split) { if (v != core_volume()) core_set_volume(v); }
        else if (kinds[VOL_CALLS].linked) { if (v != kind_volume(VOL_CALLS)) core_set_volume(v - kinds[VOL_CALLS].offset); }
        else if (v != kinds[VOL_CALLS].level) {
            kinds[VOL_CALLS].level = v; mix_apply(); volume_led(v, 0);
            LOGT(LOG_MUSIC, "volume: calls %d\n", v);
            settings_save(); core_settings_changed();
        }
    }
    v = kind_now(VOL_CALLS);
    pthread_mutex_unlock(&core_lock);
    return v;
}
int core_kind_linked(int k, int set)
{
    if (set >= 0 && (set != 0) != kinds[k].linked) {
        /* nothing jumps: linked, the offset puts it where it was (the offset spans -100..100, any level from any
         * music volume); apart, its own volume is where it played (a saved or imported offset or volume after it then
         * wins: settings.c lists them later) */
        int music = speaker_mode ? echo_own_volume : core_volume();         /* never a Bluetooth speaker's */
        if (set) kinds[k].offset = clamp_offset(kinds[k].level - music);
        else kinds[k].level = clamp100(music + kinds[k].offset);
        kinds[k].linked = set != 0;
        mix_apply();
    }
    return kinds[k].linked;
}
int core_kind_offset(int k) { return kinds[k].offset; }
void core_set_kind_offset(int k, int offset) { kinds[k].offset = clamp_offset(offset); mix_apply(); }

/* A speaker with absolute volume turned by its own buttons: it is at the loudest kind, so the music moves by as much
 * (separate volumes; else that is the volume) */
void core_speaker_volume(int pct)
{
    int v = vol_split ? core_volume() + pct - loudest() : pct;
    LOGT(LOG_MUSIC, "volume: the speaker's own buttons, %d\n", pct);
    core_set_volume(v);
    if (vol_split && loudest() != pct) LOGT(LOG_MUSIC, "volume: the speaker back at %d, the loudest\n", loudest());
}

/* What a press of a volume button moves (setting volume_button_step): 10 points by default, from the nearest multiple of
 * the step, so that a volume set elsewhere is back on the round numbers after one press.  core_lock held */
static int vol_step = 10;

int core_volume_step(int set)
{
    if (set >= 1 && set <= VOL_STEP_MAX) vol_step = set;
    return vol_step;
}

static int stepped_volume(int v, int dir) { return clamp100((v + vol_step / 2) / vol_step * vol_step + dir * vol_step); }

/* lock held: a kind's own volume from the keys, a step as the main one's; the ring shows it (replies in cyan) */
static void level_step(int k, int dir)
{
    static const char *const what[VOL_KINDS] = { "assistant", "sounds", "timers", "calls" };
    int v = kinds[k].level = stepped_volume(kinds[k].level, dir);
    mix_apply();
    volume_led(v, k == VOL_ASSISTANT);
    LOGT(LOG_MUSIC, "volume: %s %d\n", what[k], v);
    settings_save();
    core_settings_changed();
}

/* Playing to a Bluetooth speaker (a2dp.c, btout.c) it has a volume of its own: what the buttons and Home Assistant move
 * meanwhile, starting from the speaker's when it tells (AVRCP absolute volume); the Echo's own comes back afterwards.
 * With absolute volume the speaker applies it and the mixer plays at full scale, so SBC gets the whole signal (at volume
 * 30 the mixer's curve, made for the Echo's small speaker, put it 38 dB down); without, the mixer applies it as before.
 * The Echo's own volume is kept in a file meanwhile, so that a hassmic that dies on the speaker does not take what the
 * mixer then says for it and play the Echo's speaker at the Bluetooth speaker's level, or at full scale. */
static const char *own_volume_path(void)
{
    static char p[256]; const char *d = getenv("HASSMIC_STATE");
    snprintf(p, sizeof p, "%s/volume.speaker", d ? d : "/data/local/hassmic/state");
    return p;
}

int core_volume(void)
{
    if (volume < 0) {                        /* whatever it was left at: in line now */
        /* volume.music only while state/config says the volumes are separate or the steps even (this may run before
         * settings_load): a hand edit or an older build (a fallback after an update) leaves the file behind with the
         * setting gone, and the volume moved since is MainVolume's */
        char sv[8], ev[8]; int split = (!settings_peek("separate_volumes", sv, sizeof sv) && !strcmp(sv, "on")) ||
                                       settings_peek("even_volume", ev, sizeof ev) || strcmp(ev, "off");     /* on unless off */
        FILE *f = fopen(own_volume_path(), "r"), *m = split ? fopen(music_volume_path(), "r") : NULL; int v;
        if (!split && !unlink(music_volume_path())) fprintf(stderr, "volume: state/volume.music left over, the volumes are not separate, the steps not even\n");
        if (f && fscanf(f, "%d", &v) == 1 && v >= 0 && v <= 100) {
            volume = v;
            LOGT(LOG_MUSIC, "volume: %d (the Echo's own, set aside for a Bluetooth speaker)\n", volume);
        } else if (m && fscanf(m, "%d", &v) == 1 && v >= 0 && v <= 100) volume = v;     /* separate volumes */
        else {
            volume = read_volume();
            /* MainVolume is still the volume (the first start with even steps, on by default after an update): kept
             * at once, before mix_apply below makes it a point of the curve that a restart would take for the volume */
            if (split) { char t[8]; snprintf(t, sizeof t, "%d\n", volume); statefile_write(music_volume_path(), 0644, t, strlen(t)); }
        }
        if (f) fclose(f);
        if (m) fclose(m);
        unlink(own_volume_path());
        mix_apply();
    }
    return volume;
}

void core_speaker(int mode, int pct)
{
    pthread_mutex_lock(&core_lock);
    int was = core_volume();
    if (mode == speaker_mode) { pthread_mutex_unlock(&core_lock); return; }
    if (!speaker_mode) {
        echo_own_volume = was;
        FILE *f = fopen(own_volume_path(), "w"); if (f) { fprintf(f, "%d\n", was); fclose(f); }
    }
    if (mode == SPEAKER_NONE) { volume = echo_own_volume; if (!stream_owns_volume()) music_volume_keep(); }
    else if (mode == SPEAKER_ABSOLUTE) volume = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    speaker_mode = mode;
    mix_apply();
    int mix = mix_target();
    if (mode == SPEAKER_NONE) unlink(own_volume_path());
    LOGT(LOG_MUSIC, "volume: %d, mixer at %d (%s)\n", volume, mix, mode == SPEAKER_NONE ? "the Echo's speaker" :
            mode == SPEAKER_ABSOLUTE ? "a Bluetooth speaker sets the volume" : "a Bluetooth speaker, the mixer sets the volume");
    if (volume != was) {
        if (connected && proto->volume_changed) proto->volume_changed(volume);
        music_volume_changed(volume);
    }
    pthread_mutex_unlock(&core_lock);
}

/* The ring shows the level for 2 s: stock's white steps, the Assistant's own volume in cyan where root installed ours
 * (ring.c; stock's otherwise, the two then look alike) */
static void volume_led(int v, int assistant)
{
    char pat[32]; int step = v * board.volume_steps / 100 ? v * board.volume_steps / 100 : 1;
    if (assistant && ring_assistant_steps()) snprintf(pat, sizeof pat, "hassmic_assist_%02d", step);
    else snprintf(pat, sizeof pat, "volume_step-%02d", step);
    if (vol_pat[0] && strcmp(vol_pat, pat)) led("-u", vol_pat);
    led("-s", pat);
    strcpy(vol_pat, pat);
    atomic_store(&vol_clear_at, mono_ms() + 2500);
}

void core_set_volume(int v)
{
    volume = clamp100(v);
    if (!stream_owns_volume() && speaker_mode == SPEAKER_NONE) music_volume_keep();
    mix_apply();
    volume_led(volume, 0);
    LOGT(LOG_MUSIC, "volume: %d\n", volume);
    if (connected && proto->volume_changed) proto->volume_changed(volume);
    music_volume_changed(volume);
}

/* Speaker equalizer: the mixer's own user EQ (libasp "ASP/UserEq"), which stock set from the Alexa app through PuffinApp.
 * LIPC com.doppler.lasp takes the three bands as JSON, clamps each to -6..+6 (dB steps), applies them to everything the
 * mixer plays (music, replies and sounds alike, on the 3.5 mm jack too) and keeps them across reboots in
 * /data/misc/audio/audioCtrl.cfg.  So no state file of ours: read from the mixer once, then cached. */
static const char *const eq_names[3] = { "BASS", "MIDRANGE", "TREBLE" };
static int eq[3], eq_read;

int core_eq(int band)
{
    if (!eq_read) {
        char out[1024] = "", key[32], *s; int x;
        afe_eq_get(out, sizeof out);                /* {"bands":[{"name":"BASS","level":0},{"name":"MIDRANGE",... */
        for (int i = 0; i < 3; i++) {
            snprintf(key, sizeof key, "\"%s\",\"level\":", eq_names[i]);
            if ((s = strstr(out, key)) && sscanf(s + strlen(key), "%d", &x) == 1) eq[i] = x < -6 ? -6 : x > 6 ? 6 : x;
        }
        eq_read = 1;
    }
    return eq[band];
}

void core_set_eq(int band, int db)
{
    char json[160];
    core_eq(band);                                  /* the other two bands as the mixer has them */
    eq[band] = db < -6 ? -6 : db > 6 ? 6 : db;
    snprintf(json, sizeof json, "{\"bands\":[{\"name\":\"%s\",\"level\":%d},{\"name\":\"%s\",\"level\":%d},{\"name\":\"%s\",\"level\":%d}]}",
             eq_names[0], eq[0], eq_names[1], eq[1], eq_names[2], eq[2]);
    afe_eq_set(json);
    fprintf(stderr, "equalizer: bass %d, mid %d, treble %d\n", eq[0], eq[1], eq[2]);
}

static atomic_int led_auto = 1, led_level = 80;     /* 80: ledcontroller's first-boot level; read without core_lock
                                                     * (core_led_brightness(-1): the band's thread, the protocols) */

/* The light ring live (ringlive.h).  It steps back while one of the Echo's own patterns shows and while the microphones
 * are off (the mute's red ring is always the Echo's), at the ring's brightness (auto included); what changes by itself
 * there (a timeout, an animation's end) goes to Home Assistant */
static int live_hold(void) { return ring_busy() || core_muted(); }
static int live_level(void) { return core_led_brightness(-1); }
static void live_changed(void) { pthread_mutex_lock(&core_lock); core_settings_changed(); pthread_mutex_unlock(&core_lock); }

/* The design select lists the library's names as they were when Home Assistant listed it: a design saved or deleted on
 * the settings page has it list them again, but only when the names changed (each save would close the links) */
static void live_names_check(void)
{
    static int gen = -1; static unsigned long long had;
    int g = rd_generation();
    if (g == gen) return;
    static char names[RD_MAX][RD_NAME]; int n = rd_names(names, RD_MAX); unsigned long long h = 1469598103934665603ULL;
    for (int i = 0; i < n; i++) for (const char *c = names[i]; ; c++) { h = (h ^ (unsigned char)*c) * 1099511628211ULL; if (!*c) break; }
    if (gen >= 0 && h != had && ringlive_available() && settings_on("ring_live")) {
        pthread_mutex_lock(&core_lock); core_entities_changed(); pthread_mutex_unlock(&core_lock);
    }
    gen = g; had = h;
}

/* Root installed the ring's set again (designs applied on the settings page) and restarted ledcontroller, or that ended
 * and was started again (ring.c level_check).  It starts with auto brightness on: a fixed level once more, and Home
 * Assistant's light listed anew if it came or went */
static void ring_reloaded(int custom_changed)
{
    pthread_mutex_lock(&core_lock);
    if (!led_auto) core_led_brightness(led_level);
    if (custom_changed) core_entities_changed();
    pthread_mutex_unlock(&core_lock);
}

/* LED brightness.  Stock's auto brightness is ledcontroller's, not the Alexa client's, and it starts it by itself at boot
 * (Echo Dot 2 set to 50 with auto off and rebooted: 9 again, for 40 lux; 2026-10-01).  It polls the light sensor through
 * the same HAL file as core_lux() (1 Hz when settled, 20 Hz while moving), smooths it over 3 s and maps 0..400 lux on a
 * straight line to 0..100 (donut: 0.26 per lux - 4, at least 0), ramping there in 3 s.  So "auto" here is ledcontroller
 * left alone, and a fixed level is ledctrl -a off -b N in one call: two calls could land in either order, and the running
 * engine would overwrite a level that came first.  Neither ledcontroller nor anything stock keeps the auto flag: our
 * settings file does (proto_esphome.c), and it is applied again at every start.  ledcontroller writes each level it shows
 * to persist.ledbrightness.bootup (auto steps too) and restores it at boot, so that property is what the ring shows. */

int core_led_auto(int set)
{
    if (set >= 0 && set != led_auto) {
        if (!set) led_level = core_led_brightness(-1);
        led_auto = set;
        if (use_led) ledq_run("-a", set ? "on" : "off");        /* off: the level stays where auto left it */
        LOGT(LOG_LIGHTS, "LED brightness: %s\n", set ? "auto" : "fixed");
    }
    return led_auto;
}

int core_led_brightness(int set)
{
    if (set >= 0) {
        char n[8]; snprintf(n, sizeof n, "%d", set > 100 ? 100 : set);
        const char *args[] = { "-a", "off", "-b", n };
        if (use_led) ledq_args(4, args);            /* queued with the ring's: levels ms apart land in the order sent */
        led_auto = 0; led_level = atoi(n);
        LOGT(LOG_LIGHTS, "LED brightness: fixed at %d\n", led_level);
    }
#ifdef __ANDROID__
    char v[PROP_VALUE_MAX] = "";                   /* fixed: ours, the property may not have it yet (ledctrl queued) */
    if (led_auto && use_led && __system_property_get("persist.ledbrightness.bootup", v) > 0) return atoi(v);
#endif
    return led_level;
}

/* A TCS3400 whose driver gives raw channels only (athena: its own `als_lux` stays 0, the table behind it unset; stock's
 * virtual_als turns red/green/blue/clear into a level itself, lux.h does the same).  DIR holds `input*` directories; the
 * one named tcs3400_als has als_red/green/blue/clear, als_itime (ms) and als_gain. */
static float lux_tcs3400(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    float lux = NAN;
    while (d && (e = readdir(d))) {
        char p[320], n[32] = ""; FILE *f;
        if (strncmp(e->d_name, "input", 5)) continue;
        snprintf(p, sizeof p, "%s/%s/name", dir, e->d_name);
        if ((f = fopen(p, "r"))) { if (fgets(n, sizeof n, f)) n[strcspn(n, "\n")] = 0; fclose(f); }
        if (strcmp(n, "tcs3400_als")) continue;
        /* gain, time, clear, the colours, then clear, gain, time again (lux.h lux_tcs3400_checked): a reading torn by
         * the auto gain or a new cycle is read again, at most 3 times a second; a clipped one is none */
        static const char *const ch[] = { "als_gain", "als_itime", "als_clear", "als_red", "als_green", "als_blue",
                                          "als_clear", "als_gain", "als_itime" };
        for (int tries = 0; tries < 3; tries++) {
            double v[9]; int ok = 1;
            for (int i = 0; i < 9 && ok; i++) {
                snprintf(p, sizeof p, "%s/%s/%s", dir, e->d_name, ch[i]);
                ok = (f = fopen(p, "r")) && fscanf(f, "%lf", &v[i]) == 1;   /* "64 (auto)": the number first */
                if (f) fclose(f);
            }
            if (!ok) break;
            lux = lux_tcs3400_checked(v[3], v[4], v[5], v[2], v[6], v[1], v[8], v[0], v[7]);
            if (lux != LUX_TORN) break;
        }
        if (lux < 0) lux = NAN;
        break;
    }
    if (d) closedir(d);
    return lux;
}

/* A TSL2540 under DIR (an i2c device folder; its iio:device* holds the channels), turned into lux as stock's HAL does
 * (lux.h) with the unit's own calibration from idme (alsparams, alscal: read once, HASSMIC_IDME for tests).  The gain
 * and integration time are read back each time, as stock does: stock's ledcontroller set them (alsgain 5 -> calibscale
 * 256, 0.700 s on the first cannoli). */
static struct tsl2540_cal tsl_cal;
static void tsl2540_idme(void)                 /* once: core_lux runs on the ESPHome, page and settings threads */
{
    char params[128] = "", cal[160] = "", p[160]; const char *idme = getenv("HASSMIC_IDME"); FILE *f;
    snprintf(p, sizeof p, "%s/alsparams", idme ? idme : "/proc/idme");
    if ((f = fopen(p, "r"))) { if (!fgets(params, sizeof params, f)) params[0] = 0; fclose(f); }
    snprintf(p, sizeof p, "%s/alscal", idme ? idme : "/proc/idme");
    if ((f = fopen(p, "r"))) { if (!fgets(cal, sizeof cal, f)) cal[0] = 0; fclose(f); }
    tsl2540_parse(&tsl_cal, params, cal);
    if (!tsl_cal.have) fprintf(stderr, "light sensor: no calibration in idme alscal, no reading\n");
}

static float lux_tsl2540(const char *dir)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    const struct tsl2540_cal *k = &tsl_cal;
    pthread_once(&once, tsl2540_idme);
    DIR *d = opendir(dir);
    struct dirent *e;
    float lux = NAN;
    while (d && (e = readdir(d))) {
        if (strncmp(e->d_name, "iio:device", 10)) continue;
        static const char *const ch[] = { "in_intensity0_raw", "in_intensity1_raw", "in_intensity_calibscale",
                                          "in_intensity_integration_time" };
        double v[4]; int ok = 1; char p[320]; FILE *f;
        for (int i = 0; i < 4 && ok; i++) {
            snprintf(p, sizeof p, "%s/%s/%s", dir, e->d_name, ch[i]);
            ok = (f = fopen(p, "r")) && fscanf(f, "%lf", &v[i]) == 1;
            if (f) fclose(f);
        }
        ok = ok && v[2] >= 0 && v[2] <= 65536;          /* calibscale: 128 or 256 seen; a cast of anything else is UB */
        if (ok && (lux = lux_tsl2540_calc(v[0], v[1], (int)v[2], v[3], k)) < 0) lux = NAN;
        break;
    }
    if (d) closedir(d);
    return lux;
}

/* The light sensor as stock's HAL (libacehal_ambientLightSensor.so, its per-model "facade") reads it: a sysfs file the
 * kernel driver fills with calibrated lux, parsed with atof.  0..400 is all stock uses of it. */
float core_lux(void)
{
    const char *e = getenv("HASSMIC_LUX");         /* tests */
    const char *const *p = e ? (const char *const[]){ e, NULL } : board.light_sensor;
    for (; p && *p; p++) {
        char buf[32]; int fd; ssize_t n;
        if (!strncmp(*p, "tcs3400:", 8)) { float l = lux_tcs3400(*p + 8); if (!isnan(l)) return l; continue; }
        if (!strncmp(*p, "tsl2540:", 8)) { float l = lux_tsl2540(*p + 8); if (!isnan(l)) return l; continue; }
        fd = open(*p, O_RDONLY);
        if (fd < 0) continue;
        n = read(fd, buf, sizeof buf - 1); close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        return (float)atof(buf);
    }
    return NAN;
}

/* Auto brightness is stock's engine (ledcontroller, above), which only the LED ring has: the Echo Show's band
 * (ring_band.c) has a light sensor but nothing that follows it, so the switch is not offered there. */
int core_led_has_auto(void)
{
    return ring_band_rows(-1) < 0 && !isnan(core_lux());
}

/* Anything may move MainVolume behind our back (audio_manager_set_prop, a stock daemon, the stock keys when -V), and
 * TTSVolume does not follow by itself: replies would then play at the old volume.  Poll both every 2 s: a changed
 * MainVolume is the user's wish and is adopted (Home Assistant and Music Assistant are told, no LED), a strayed TTSVolume
 * is pulled back to what it should be (mix_target); while the volumes are separate MainVolume is not the volume and is
 * pulled back too.
 * The mixer's global Mute silences every stream whatever the volumes say, and it persists across reboots: stock Alexa
 * ("Alexa, mute") can leave it set, and then nothing plays.  Nothing of ours uses it (the mic button is a hardware latch,
 * a player mute from Music Assistant is ours in software), so a set Mute is cleared. */
static void volume_sync(void)
{
    int main_v, tts_v;
    if (vol_read(VOL_MUTE, 0) != 0) { fprintf(stderr, "speaker: global Mute was set, clearing it\n"); vol_write(VOL_MUTE, 0); }
    pthread_mutex_lock(&core_lock);
    int cur = core_volume(), want = mix_target();
    pthread_mutex_unlock(&core_lock);
    main_v = vol_read(VOL_MAIN, want);
    tts_v = vol_read(VOL_TTS, want);
    pthread_mutex_lock(&core_lock);
    if (speaker_mode == SPEAKER_ABSOLUTE) {                         /* 100 is ours: only a stray TTSVolume to mend */
        if (main_v == 100 && tts_v != 100) { tts_written = -1; mix_apply(); }
    } else if (volume == cur && mix_target() == want) {           /* nobody set it meanwhile */
        if (main_v != want && stream_owns_volume()) {               /* MainVolume is the volume: the user's wish */
            volume = main_written = main_v;
            LOGT(LOG_MUSIC, "volume: %d (changed outside)\n", volume);
            if (connected && proto->volume_changed) proto->volume_changed(volume);
            music_volume_changed(volume);
        } else if (main_v != want) {                                /* the loudest of three: ours again */
            LOGT(LOG_MUSIC, "volume: MainVolume %d changed outside, %d again (%s)\n", main_v, want, vol_split ? "separate volumes" : "even steps");
            main_written = -1;
        }
        if (tts_v != mix_target()) tts_written = -1;               /* set by someone else: ours again */
        mix_apply();
    }
    pthread_mutex_unlock(&core_lock);
}

/* HASSMIC_FAKE_SPEAKER=<file> (tests; the PC has no Bluetooth speaker): "none", "mixer" or "absolute <pct>" in it is
 * a speaker coming and going, as btout.c would tell it; another <pct> while absolute, its own buttons (a2dp.c) */
static void fake_speaker(void)
{
    static const char *path; static int init; char t[32]; int pct = -1; FILE *f;
    if (!init) { init = 1; path = getenv("HASSMIC_FAKE_SPEAKER"); }
    if (!path || !(f = fopen(path, "r"))) return;
    if (fgets(t, sizeof t, f)) {
        static int last = -1;
        int mode = !strncmp(t, "mixer", 5) ? SPEAKER_MIXER : sscanf(t, "absolute %d", &pct) == 1 ? SPEAKER_ABSOLUTE : SPEAKER_NONE;
        pthread_mutex_lock(&core_lock);
        int same = mode == speaker_mode;
        if (same && mode == SPEAKER_ABSOLUTE && pct != last) core_speaker_volume(pct);     /* its own buttons */
        pthread_mutex_unlock(&core_lock);
        if (!same) core_speaker(mode, pct);
        last = pct;
    }
    fclose(f);
}

static void on_volume(int dir)
{
    if (!use_volume) return;
    pthread_mutex_lock(&core_lock);
    /* separate volumes: what plays now, a Drop In call, a reply (not Home Assistant's media) or a ringing timer, else
     * the music; one that follows the music moves with it */
    int k = !vol_split ? -1 : atomic_load(&in_call) ? VOL_CALLS : atomic_load(&tts_on) && !tts_media ? VOL_ASSISTANT
          : atomic_load(&alarm_on) ? VOL_TIMERS : -1;
    if (k >= 0 && !kinds[k].linked) level_step(k, dir);
    else core_set_volume(stepped_volume(core_volume(), dir));
    int now = k >= 0 ? kind_volume(k) : core_volume();         /* linked: the music moved, the kind with it */
    /* at 0 as at 10, so a press is still heard where another kind keeps the speaker up (separate volumes;
     * above the loudest, scaled() leaves it at full) */
    atomic_store(&click_q16, (int)lroundf(mix_gain(now > 0 ? now : 10) * 65536));
    sound_request(SND_VOLUME);
    pthread_mutex_unlock(&core_lock);
}

static void *volume_led_thread(void *arg)
{
    int tick = 0;
    (void)arg;
    while (!atomic_load(&quit)) {
        if (++tick % 10 == 0) { volume_sync(); music_volume_write(); }
        fake_speaker();                                 /* tests only: at once, as btout.c tells it on the Echo */
        long long at = atomic_load(&vol_clear_at);
        if (at && mono_ms() >= at) {
            pthread_mutex_lock(&core_lock);
            if (atomic_load(&vol_clear_at) == at) { led("-u", vol_pat); vol_pat[0] = 0; atomic_store(&vol_clear_at, 0); }
            pthread_mutex_unlock(&core_lock);
        }
        at = atomic_load(&dnd_clear_at);                /* played out; unset it like the volume steps, so the next pulse starts clean */
        if (at && mono_ms() >= at && atomic_compare_exchange_strong(&dnd_clear_at, &at, 0)) {
            pthread_mutex_lock(&core_lock); led("-u", "do_not_disturb"); pthread_mutex_unlock(&core_lock);
        }
        at = atomic_load(&identify_until);
        if (at && mono_ms() >= at && atomic_compare_exchange_strong(&identify_until, &at, 0)) led("-u", "zzz_rainbow");
        at = atomic_load(&wake_ring_until);
        if (at && mono_ms() >= at) {
            pthread_mutex_lock(&core_lock);
            if (atomic_load(&wake_ring_until) == at) wake_ring_clear();
            pthread_mutex_unlock(&core_lock);
        }
        at = atomic_load(&retry_at);                    /* Home Assistant's wake word: the run after a failure is due */
        if (at && mono_ms() >= at && atomic_compare_exchange_strong(&retry_at, &at, 0)) {
            pthread_mutex_lock(&core_lock);
            if (!voice_local_wake() && state == IDLE && satellite_running && !core_muted() && !atomic_load(&streaming)) pipeline_start(NULL, 0);
            pthread_mutex_unlock(&core_lock);
        }
        ring_tick();
        pthread_mutex_lock(&core_lock); offline_tick(); pthread_mutex_unlock(&core_lock);
        fake_phone();
        if (tick % 5 == 0) rd_tick();               /* root's answer to designs applied on the settings page */
        if (tick % 5 == 2) live_names_check();
        if (tick % 50 == 7) { pthread_mutex_lock(&core_lock); settings_log_tick(); pthread_mutex_unlock(&core_lock); }   /* the log's detail, a day */
        usleep(200000);
    }
    return NULL;
}

/* ---------------------------------------------------------------- capture */

/* Self test of the version that runs: started, capture open, wake word engine loaded, ports bound (all before the thread
 * starts), and then a second of microphone audio through the capture loop.  That is as far as a broken build gets
 * before it is noticed at all; root then makes the update that runs the factory copy, the one the Echo falls back to
 * (ota_healthy, main.sh), so that the fallback is never older than the last version that worked. */

/* the self test passed: the build becomes the factory copy (root's ota_watch takes `healthy` whenever it comes, if
 * it names the update installed: main.sh healthy), and the plugins other than the wake engine's start (plugin.c
 * plugin_go) */
static void selftest_passed(const char *how)
{
    fprintf(stderr, "self test: passed%s\n", how); plugin_go();
}

/* The wake word plugin the owner chose now (core_wake_engine changes it), asked LATE where it is still the one the
 * self test was held for (HELD); another engine chosen since is asked as at the start */
static int selftest_wake_ok(const char *held)
{
    char id[PS_ID_MAX];
    pthread_mutex_lock(&core_lock); snprintf(id, sizeof id, "%s", wake_plug); pthread_mutex_unlock(&core_lock);
    return plugin_selftest_ok(id, held && id[0] && !strcmp(id, held));
}

/* One look of the self test: 1 passed (root told, if it can be).  Not while a bundle is with root's installer
 * (ota.c ota_handed: a push or an online update, which replaces this hassmic within seconds): a pass then named this
 * build to root after the install, and root made the untested update the fallback (a review of 1d704e9, U1).  The
 * installer's "no" lets it ask again, also one after the handoff's minute (ota_handed reads it once root took the
 * request: it stayed "with root" for the run, a review of 0119caf, V2); ota_healthy looks once more under the lock
 * the handoff sets it under */
static int selftest_try(const char *held, const char *how)
{
    if (ota_handed() || atomic_load(&cap_bytes) < CAP_RATE * 2 || !selftest_wake_ok(held) || ota_healthy() > 0) return 0;
    selftest_passed(how); return 1;
}

/* Held only by the wake word plugin, the self test asks again every SELFTEST_AGAIN_MS for as long as hassmic runs.
 * It ended at 30 s, and with it went plugin_go: every other plugin stayed stopped for the whole run (weeks), and a
 * build whose plugin came back a minute later (5.2's step (3): its own look takes the index's new listing,
 * plugin_fetch.c relist_tick) was not the factory copy until a restart (a review of 9cd7a77, T1).  Ten seconds: a
 * file read and four locks a look, and the other plugins wait no longer than that for the wake word's return.  No
 * audio within the 30 s is no plugin's doing: that build stays as it is for the run, the others stopped with it.
 * Held by a bundle handed to root at 30 s, it asks on the same way, the plugin not held to its mark (HELD empty):
 * an installer that said no leaves this build as it was.  HASSMIC_SELFTEST=<window ms>:<again ms> for the tests (the
 * 30 s and the 10 s: fake_plugins_update.py holds it a dozen times) */
#define SELFTEST_AGAIN_MS 10000
static void *selftest_thread(void *arg)
{
    char held[PS_ID_MAX] = ""; long window = 30000, again = SELFTEST_AGAIN_MS; const char *e = getenv("HASSMIC_SELFTEST");
    (void)arg;
    if (e && (sscanf(e, "%ld:%ld", &window, &again) != 2 || window < 100 || again < 100)) window = 30000, again = SELFTEST_AGAIN_MS;
    for (long i = 0; i < window / 100 && !atomic_load(&quit); i++) {          /* 30 s */
        /* "wake word engine loaded" means the engine the owner chose: a plugin that listened under the version before
         * has to listen under this one, or the update broke a working wake word.  One that never did (not installed,
         * broken already) is not asked for: it cannot hold every update back (docs/plugins.md 2.6) */
        if (selftest_try(NULL, "")) return NULL;
        usleep(100000);
    }
    if (atomic_load(&cap_bytes) < CAP_RATE * 2) {
        fprintf(stderr, "self test: no audio from the mixer within %ld s: this version does not become the fallback, and no plugin but the wake word engine's starts\n", window / 1000);
        return NULL;
    }
    if (!selftest_wake_ok(NULL)) {
        pthread_mutex_lock(&core_lock); snprintf(held, sizeof held, "%s", wake_plug); pthread_mutex_unlock(&core_lock);
        fprintf(stderr, "self test: the wake word plugin %s, which listened under the version before, does not under this one: this version does not become the fallback, and the other plugins wait, until it does (asked every %ld s)\n", held, again / 1000);
    } else fprintf(stderr, "self test: an update is with the installer: this version does not become the fallback, and the other plugins wait, unless the installer refuses it (asked every %ld s)\n", again / 1000);
    for (long long waited = window; !atomic_load(&quit); waited += again) {
        char how[96];
        for (long t = 0; t < again && !atomic_load(&quit); t += 100) usleep(100000);
        snprintf(how, sizeof how, ", %lld s after the start: %s", (waited + again) / 1000,
                 held[0] ? "the wake word plugin listens now" : "the update handed to the installer did not go in");
        if (!atomic_load(&quit) && selftest_try(held, how)) return NULL;
    }
    return NULL;
}

/* Capture thread: the active wake word in place of the one loaded.  One that does not load: Amazon's first ("Alexa"),
 * and the list says so (Home Assistant's select asks again on reconnect, and must not show the one that failed); a
 * microWakeWord model that does not load switches the engine back to Amazon's, setting included */
/* a model replaced from the page is swapped in by two renames (mww_store.c): once more before giving it up */
static int wake_open_retry(int slot, const struct core_wake_word *w)
{
    if (wake_open_word(slot, w) == 0) return 0;
    if (!wake_is_mww(w->manifest)) return -1;
    usleep(300000);
    return wake_open_word(slot, w);
}

/* Capture thread (main() before it runs): the second wake word, if one is picked, into the second slot.  One that does
 * not load leaves the first listening alone, as if none was picked (Home Assistant's "Wake word 2" reads so) until the
 * next start or pick */
static void wake_load_second(void)
{
    pthread_mutex_lock(&core_lock);
    int have = n_act > 1; const char *mark = wake_mark(); struct core_wake_word w; if (have) w = wake_words[wake_act[1]];
    pthread_mutex_unlock(&core_lock);
    if (!have) return;
    if (wake_open_retry(1, &w) == 0) { log_marked_f(mark, "wake word: second \"%s\"", w.name); return; }
    pthread_mutex_lock(&core_lock);
    if (!atomic_load(&wake_switch) && n_act > 1 && !strcmp(wake_words[wake_act[1]].manifest, w.manifest)) {
        /* (a plugin's "plugin:<id>/<word>", a model's folder: as the words are) */
        log_marked_f(mark, "wake word: cannot load %s, the first one listens alone", w.manifest);
        n_act = 1;
    }
    pthread_mutex_unlock(&core_lock);
}

/* Capture thread: the active wake words in place of the ones loaded.  A first one that does not load: Amazon's first
 * ("Alexa"), and the list says so (Home Assistant's select asks again on reconnect, and must not show the one that
 * failed); a microWakeWord model that does not load switches the on-device engine back to Amazon's. */
static void wake_load(void)
{
    pthread_mutex_lock(&core_lock); struct core_wake_word w = wake_words[wake_act[0]]; int plug = wake_listed == WAKE_PLUGIN, none = !n_wake_words; const char *mark = wake_mark(); pthread_mutex_unlock(&core_lock);
    wake_close(-1);
    pthread_mutex_lock(&core_lock);
    /* A replacement decoder in the same slot cannot supply the accepted wake's STOP. Its round can still finish. */
    atomic_fetch_add(&stopchk_gen, 1);
    wake_slot_heard = -1;
    memset(wake_loaded, 0, sizeof wake_loaded);
    pthread_mutex_unlock(&core_lock);
    if (plug) {
        /* A plugin's words: asked for, the answer comes on its own time (plugin.c).  One that is down or cannot load
         * the word gets nothing in its place, not Amazon's "Alexa" either (docs/plugins.md 4.13): the owner chose
         * this engine, the page says that no wake word is heard, and the plugin is tried again */
        if (none || wake_open_word(0, &w)) fprintf(stderr, "wake word: the plugin %s does not listen%s: no wake word until it does\n", wake_plug, none ? " (it has no wake word yet)" : "");
        else log_sealed("wake word: \"%s\" asked of the plugin %s", w.name, wake_plug);
    } else
    if (wake_open_retry(0, &w) == 0) log_marked_f(mark, "wake word: now \"%s\"", w.name);
    else {
        /* A model deleted while it loaded is not a broken one: the page's delete removes its files, then rescans, and a
         * load between the two fell back to Amazon's engine with other models still there (two deleted one after the
         * other: the second was the pick the first left; CI, fake_web_mww.py).  The delete let finish, the list read
         * anew: gone from it, the next round loads the pick as it is now */
        if (wake_is_mww(w.manifest)) mww_settle();
        pthread_mutex_lock(&core_lock);
        /* A selection or model edit made during the load owns the next attempt, including an edit at the same path. */
        if (atomic_load(&wake_switch)) {
            pthread_mutex_unlock(&core_lock);
            return;
        }
        if (wake_engine == WAKE_MWW) {
            wake_words_scan();
            if (wake_engine != WAKE_MWW || strcmp(wake_words[wake_act[0]].manifest, w.manifest)) {
                if (wake_engine != WAKE_MWW) settings_save();           /* the last one went: as core_wake_models_changed */
                log_marked_f(mark, "wake word: selection changed while loading %s, the list read anew", w.manifest);
                wake_list_changed();
                pthread_mutex_unlock(&core_lock);
                return;
            }
        }
        if (wake_engine == WAKE_MWW) {          /* lists anew and raises wake_switch: the next round loads Amazon's pick */
            log_marked_f(mark, "wake word: cannot load %s, back to Amazon's engine", w.manifest);
            /* Wyoming may need a local fallback while ESPHome uses remote wake. Keep the saved choice in that mode,
             * and leave any pending change of the primary wake mode to the next start. */
            wake_engine_apply(WAKE_AMAZON);
            if (core_local_wake && wake_next < 0) settings_save();
            core_settings_changed();
            pthread_mutex_unlock(&core_lock);
            return;
        }
        log_marked_f(mark, "wake word: cannot load %s, back to Alexa", w.manifest);
        wake_act[0] = 0; n_act = 1; struct core_wake_word first = wake_words[0];
        pthread_mutex_unlock(&core_lock);
        wake_open_word(0, &first);
    }
    wake_load_second();
}

/* Our own sounds and replies play, or are still in the mic stream: not for a call's other side (call.c ducks them) */
int core_own_sound(void)
{
    return atomic_load(&earcon_sounding) || atomic_load(&sounds_pending) || mono_ms() < atomic_load(&earcon_heard_until)
           || atomic_load(&tts_on);
}

/* Tests: SIGUSR1's wake word waits for a place in the looped capture, so that it ends where the test put a word
 * (HASSMIC_FAKE_WAKE_PHASE: a file, "<loop> <at>" in samples, read at every block while one waits; the PC reads 800 a
 * block, so both multiples of 800, else it is said and the word comes at once).  Missing or unreadable: at once */
static int wake_phase_ok(void)
{
    const char *p = getenv("HASSMIC_FAKE_WAKE_PHASE"); FILE *f; unsigned long long loop = 0, at = 0;
    if (!p || !(f = fopen(p, "r"))) return 1;
    int ok = fscanf(f, "%llu %llu", &loop, &at) == 2;
    fclose(f);
    if (!ok || !loop) return 1;
    if (loop % 800 || at % 800) { fprintf(stderr, "HASSMIC_FAKE_WAKE_PHASE: %llu %llu, not whole blocks of 800\n", loop, at); return 1; }
    return ring_n % loop == at % loop;
}

#define CAP_HELD_MS 100

static void *capture_thread(void *arg)
{
    static const int16_t silence[1024];
    FILE *dump = NULL;
    int sound_running = 0;                  /* the decoder is open: only this thread opens, feeds and closes it */
    int whisper_on = 0;                     /* a whisper detector takes this request's audio */
    uint64_t whisper_pos = 0;               /* the next ring sample it gets, 0: the request's start not known yet */
    uint64_t whisper_at = 0, whisper_kw = 0;    /* whisper_from and the wake word's end, read with the lock below */
    unsigned whisper_at_gen = 0;                /* the run they belong to (whisper_gen then) */
    (void)arg;
    long long got_ms = 0, held_said = 0;    /* when the last block came; when a hold was last said */
    while (!atomic_load(&quit)) {
        /* The mixer drops what its queue for micAsr cannot hold and says nothing (issue #261: 80-192 ms after a wake
         * word on a Dot 2, the thread held ~0.4 s); a block that took this thread long is said, a line a second */
        if (got_ms) {
            long long now = mono_ms(), took = now - got_ms;
            if (took >= CAP_HELD_MS && now - held_said >= 1000) {
                fprintf(stderr, "capture: a block took %lld ms to handle, the microphone's audio may have been lost\n", took);
                held_said = now;
            }
            got_ms = 0;
        }
        unsigned epoch = atomic_load(&voice_epoch), mute_epoch = atomic_load(&capture_mute_epoch);
        const void *pcm; int n = cap_read(&pcm);
        if (n > 0) {
            got_ms = mono_ms();
            atomic_fetch_add(&cap_bytes, n);
            if (epoch != atomic_load(&voice_epoch)) {
                /* The block can straddle the boundary. Keep it in the detector's clock, out of the replay. */
                pthread_mutex_lock(&core_lock);
                voice_capture_from = cap_clock();
                pthread_mutex_unlock(&core_lock);
            }
        }
        if (n < 0) { fprintf(stderr, "capture: fatal\n"); atomic_store(&quit, 1); break; }
        if (atomic_exchange(&button_pending, 0)) on_action();      /* SIGUSR2: action button, for tests on the PC */
        if (atomic_exchange(&pair_pending, 0)) on_pair();          /* SIGWINCH: both volume keys held, for tests on the PC */
        if (atomic_exchange(&held_pending, 0) && !on_held(mono_ms() - 1000)) button_event(BUTTON_ACTION, 1);    /* SIGURG: the action button held 1 s, as buttons.c tells it: down a second ago */
        { int t = atomic_exchange(&trigger_pending, 0);               /* 1: SIGUSR1 plays a wake word of the last 0.6 s that */
          uint64_t lag = CAP_RATE * 128 / 1000;                       /* ended 128 ms ago, as late as Pryon accepts one */
          static int phase_wait;                                      /* tests: SIGUSR1's word waits for its place */
          if (t == 1 && !wake_phase_ok()) { phase_wait = 1; t = 0; }
          else if (!t && phase_wait && wake_phase_ok()) { phase_wait = 0; t = 1; }
          if (t) {
              pthread_mutex_lock(&core_lock);
              if (t != 2 && ((core_muted() && (buttons_muted() || !atomic_load(&alarm_on))) || (wyoming_local_wake >= 0 && !voice_local_wake()))) t = 0;
              if (t == 1 && !wake_request_pending()) {
                  uint64_t b = ring_n > CAP_RATE ? ring_n - CAP_RATE * 6 / 10 : 0, e = ring_n > CAP_RATE ? ring_n - lag : ring_n;
                  e = owned_sample(e);               /* the signal stands for an accepted detection by this owner */
                  heard_ms = mono_ms(); wake_told("detected");
                  last_wake_begin = b; last_wake_end = e;
                  atomic_fetch_add(&stopchk_gen, 1);
                  wake_clip(WAKECLIP_DETECTED, 0, e);
                  if (getenv("HASSMIC_FAKE_KEYWORD")) keyword_db = 10 * log10f((ring_power(b, e) + 1) / (32768.0f * 32768.0f));
                  struct wake_detection wake = { .begin = b, .end = e, .heard_at = last_wake_ms, .db = keyword_db,
                                                 .afe_known = getenv("HASSMIC_FAKE_AFE") != NULL };
                  if (n_wake_words) {              /* the signal stands in for the selected word even before a reload */
                      const struct core_wake_word *w = &wake_words[wake_act[0]];
                      snprintf(wake.word.phrase, sizeof wake.word.phrase, "%s", w->name);
                      snprintf(wake.word.id, sizeof wake.word.id, "%s", w->id);
                      wake_phrase_bare(w->name, wake.word.spoken, sizeof wake.word.spoken);
                  }
                  if (voice_local_wake()) wake_heard(&wake, 1);
                  else trigger_held(0, &wake);      /* older host fixtures inject a wake signal in remote mode too */
              }
              if (t == 2) trigger_held(1, NULL);
              if (t == 3) { wake_clip(WAKECLIP_NEAR_MISS, 0, ring_n > lag ? ring_n - lag : 0); wake_told("near_miss"); }                    /* SIGTTOU: Pryon's near miss */
              pthread_mutex_unlock(&core_lock);
          } }
        if (atomic_exchange(&stop_pending, 0)) {                   /* SIGHUP: the "stop" keyword, for tests on the PC */
            /* detected 128 ms ago, as Pryon's wake word; HASSMIC_FAKE_STOP="<score> <model>": the score its engine gave */
            uint64_t lag = CAP_RATE * 128 / 1000; const char *f = getenv("HASSMIC_FAKE_STOP");
            char model[64] = ""; float score = 0; int scored = f && sscanf(f, "%f %63s", &score, model) >= 1;
            stop_keyword(0, ring_n > lag ? ring_n - lag : 0, scored, score, model);
        }
        if (n == 0) continue;
        int block_muted = (mute_epoch & 1u) || mute_epoch != atomic_load(&capture_mute_epoch);
        tx_credit_ns += (long long)(n / 2) * 1000000000LL / CAP_RATE / 2;     /* tx_pump's share: half of this block */
        if (tx_credit_ns > TX_BURST_NS) tx_credit_ns = TX_BURST_NS;

        /* What the wake word hears (post-AEC micAsr), for listening on the PC.  The mixer feeds the mic only to its one
         * micAsr client, so this is the only way to record it while hassmic runs: kill -TTIN <pid> starts, again stops. */
        if (atomic_exchange(&dump_toggle, 0)) {
            if (dump) { fprintf(stderr, "capture dump: off, %ld bytes\n", ftell(dump)); fclose(dump); dump = NULL; }
            else {
                char path[256]; const char *dir = getenv("HASSMIC_STATE");
                snprintf(path, sizeof path, "%s/capture.raw", dir ? dir : "/data/local/hassmic/state");
                dump = fopen(path, "wb");
                fprintf(stderr, "capture dump: %s %s (16 kHz mono s16le) from capture sample %lld\n", dump ? "on" : "cannot write", path,
                        atomic_load(&cap_bytes) / 2 - n / 2);
            }
        }
        if (dump) fwrite(pcm, 1, n, dump);

        /* Keep the local engine and its sample clock ready across a remote owner's turn. Its callbacks check the owner. */
        if (local_engine_needed()) {
            if (atomic_exchange(&wake_switch, 0)) wake_load();
            if (!block_muted) { ring_put(pcm, n / 2); wake_feed(pcm, n / 2); }
            else for (size_t left = n / 2; left; ) {
                size_t count = left < 1024 ? left : 1024;
                ring_put(silence, count);
                /* A ringing alarm accepts a local STOP even with soft mute. Exclude blocks across mute edges. */
                int alarm = atomic_load(&alarm_on) && !buttons_muted() && mute_epoch == atomic_load(&capture_mute_epoch);
                wake_feed(alarm ? (const int16_t *)pcm + n / 2 - left : silence, count);
                left -= count;
            }
            wakeclip_feed(ring, RING_SAMPLES, ring_n); stop_check_feed();
        }
        if (atomic_load(&sound_want) != sound_running) {           /* Home Assistant switched sound detection */
            if (!sound_running) {
                const char *types[SOUND_MAP]; for (int i = 0; i < SOUND_MAP; i++) types[i] = sound_map[i].amazon;
                if (sound_open(types, SOUND_MAP, on_sound) == 0) { sound_running = 1; atomic_store(&sound_failed, 0); }
                else {
                    /* off through the settings: the file, Home Assistant's list ("Sound" goes) and the page agree */
                    char e[80];
                    fprintf(stderr, "sound detection: cannot start (model did not load), switched off\n");
                    pthread_mutex_lock(&core_lock);             /* with the switch, so the page sees both or neither */
                    atomic_store(&sound_failed, 1);
                    if (settings_set("sound_detection", "off", e, sizeof e)) atomic_store(&sound_want, 0);
                    pthread_mutex_unlock(&core_lock);
                }
            } else { sound_close(); sound_running = 0; }
        }
        if (sound_running) sound_feed(pcm, n / 2);
        if (atomic_load(&in_call)) {                  /* a call: it gets the mic as the pipeline does; muted, silence */
            int own = core_own_sound();             /* our own sounds and replies: not for the other side */
            if (!block_muted && !core_muted()) call_mic(pcm, n / 2, own);
            else for (size_t k = n / 2; k; ) { size_t m = k < 1024 ? k : 1024; call_mic(silence, m, 0); k -= m; }
        }
        whisper_at = 0;
        int sent_live = 0;
        if (atomic_load(&streaming)) {
            align_ahead();                              /* outside the lock: it takes up to ~0.1 s on an Echo */
            pthread_mutex_lock(&core_lock);
            uint64_t at = cap_clock() - n / 2;
            if (atomic_load(&streaming) && satellite_running) {
                if (!replay_from) {
                    if (!local_engine_needed()) {
                        if (!block_muted && at >= voice_capture_from) { send_mic(pcm, n / 2, at); sent_live = 1; }
                    }
                    else { if (!tx_on) { tx_on = 1; tx_pos = at; } tx_pump(n / 2); }
                } else {                                      /* after the wake word: from its tail's end, this block included */
                    int64_t from = word_tail_end(replay_from, at + n / 2);
                    if (from >= 0) {
                        talker_from = owned_sample((uint64_t)from);
                        uint64_t first = talker_from;
                        if (replay_whole) {                 /* or the word itself too, from a little ahead of it */
                            uint64_t lead = CAP_RATE / 10;
                            first = owned_sample(run_word.begin > lead ? run_word.begin - lead : 0);
                            /* the command's start can lie before Pryon's end (the aligner's answer, taken from 400 ms
                             * ahead of it): signed, or a Dot 2's log read "the command from 1152921504606726 ms after it" */
                            fprintf(stderr, "wake: the wake word sent too, from %+lld ms relative to its end (the command from %+lld ms after it)\n",
                                    ((long long)first - (long long)replay_from) * 1000 / CAP_RATE,
                                    ((long long)talker_from - (long long)replay_from) * 1000 / CAP_RATE);
                        }
                        tx_on = 1; tx_pos = first; replay_from = 0; tx_pump(n / 2);
                    }
                }
                if (!replay_from && !whisper_from) whisper_from = talker_from ? talker_from : owned_sample(at);
                whisper_at = whisper_from; whisper_kw = run_word.end; whisper_at_gen = atomic_load(&whisper_gen);
                if (mic_end.ended && atomic_load(&streaming)) heard_end();
            } else { replay_from = 0; tx_on = 0; }
            pthread_mutex_unlock(&core_lock);
        }
        if (atomic_load(&whisper_last) != -2) {     /* a model: what streams to the pipeline is one request */
            int s = atomic_load(&streaming);
            /* a run over: its detector ends.  Also when the next run already started: core_pipeline_finish restarts one
             * (-w remote, a barge-in) in the same lock hold that ends it, so streaming is never 0 here between them */
            if (whisper_on && (!s || atomic_load(&whisper_gen) != atomic_load(&whisper_req))) {
                whisper_end(atomic_exchange(&whisper_eou, 0)); whisper_on = 0;
            }
            if (s && !whisper_on && atomic_load(&whisper_enabled)) {
                atomic_store(&whisper_eou, 0); whisper_begin(); whisper_on = 1; whisper_pos = 0;
                atomic_store(&whisper_req, atomic_load(&whisper_gen));     /* after begin: the last detector's results are in */
                /* where the capture is now (tests time the PC's wake word by it), lined up with the capture dump's */
                LOGT(LOG_REQUESTS, "whisper: request from capture sample %lld\n", atomic_load(&cap_bytes) / 2 - n / 2);
            }
            if (whisper_on && s && !local_engine_needed()) {
                if (sent_live && whisper_at_gen == atomic_load(&whisper_req)) whisper_feed(pcm, n / 2);
            }
            else if (whisper_on && s) {                 /* the ring from where the request starts, outside the lock */
                /* only this run's start: a run that began after the lock above was let go has none yet */
                if (whisper_at && whisper_at_gen == atomic_load(&whisper_req) && !whisper_pos) {
                    uint64_t from = whisper_at;
                    whisper_pos = ring_n > RING_SAMPLES && from < ring_n - RING_SAMPLES ? ring_n - RING_SAMPLES : from;
                    if (whisper_kw) LOGT(LOG_REQUESTS, "whisper: scored from capture sample %llu (%lld ms after the wake word's end)\n",
                                            (unsigned long long)whisper_pos, ((long long)whisper_pos - (long long)whisper_kw) * 1000 / CAP_RATE);
                    else LOGT(LOG_REQUESTS, "whisper: scored from capture sample %llu (no wake word)\n", (unsigned long long)whisper_pos);
                }
                for (; whisper_pos && whisper_pos < ring_n; ) {
                    uint64_t o = whisper_pos % RING_SAMPLES, k = ring_n - whisper_pos;
                    if (k > RING_SAMPLES - o) k = RING_SAMPLES - o;
                    whisper_feed(ring + o, (size_t)k);
                    whisper_pos += k;
                }
            }
        }
        pthread_mutex_lock(&core_lock);
        if (det_pending) {
            wake_heard(&pending_wake, 0);
            det_pending = 0;
        }
        if (score_due) score_wait();
        if (arb_due && (mono_ms() >= arb_due || arb_settled())) {
            if (arb_decide()) answer(&round_wake, 1);
            else {
                wake_ring_clear();
                wakeclip_outcome(round_wake.end, "answered_elsewhere");
                wake_told("answered_elsewhere");
            }
            arb_due = 0;
        }
        afe_done();
        if (wyoming_ready && voice == proto) core_wyoming_link(1);   /* includes wakes that never sent a claim */

        if (proto == &proto_esphome) esphome_tick();
        if (!atomic_load(&wyoming_draining) && (state == LISTENING || state == THINKING)) {
            long long now = mono_ms();
            long long active = atomic_load(&tts_active_ms);
            /* Remote wake can keep the request listening while the same duplex reply continues to play. */
            if (duplex_playing() && !atomic_load(&flush_playback) &&
                ((active && mono_ms() - active < 2000) || core_tts_queued() > 0))
                state_since = now;
            if (now - state_since > PIPELINE_TIMEOUT * 1000LL) {
                fprintf(stderr, "pipeline timeout\n");
                req_ending(PLUGIN_REQEND_TIMEOUT);
                if (voice == &proto_esphome) esphome_turn_timeout();
                else core_cancel_follow_up();
                core_pipeline_finish();
            }
        }
        pthread_mutex_unlock(&core_lock);
    }
    return NULL;
}

static void *serve_thread(void *arg) { int c = (int)(long)arg; proto->serve(c); netaddr_link(c, 0); close(c); return NULL; }

/* netaddr.c: Home Assistant or a Sendspin server ought to be connected and is not, or the address changed: root
 * announces mDNS again */
static int na_linked(void) { pthread_mutex_lock(&core_lock); int up = connected; pthread_mutex_unlock(&core_lock); return up; }
static int na_expected(void) { return !atomic_load(&oobe); }
static int na_ss_expected(void) { return core_sendspin_port && sendspin_expected(); }
static const struct netaddr_peer na_peers[] = {
    { "Home Assistant", 100, na_linked, na_expected },              /* > 90 s: it has given up the old link by then */
    { "Sendspin server", 30, sendspin_linked, na_ss_expected },
};
static void na_announce(const char *why)
{
    char line[80];
    snprintf(line, sizeof line, "%s\n", why);
    if (write_state("mdns", line)) fprintf(stderr, "mDNS: cannot ask root to announce again\n");
    else LOGT(LOG_NETWORK, "mDNS: announced again (%s)\n", why);
}

static void on_usr1(int s) { (void)s; atomic_store(&trigger_pending, 1); }
static void on_usr2(int s) { (void)s; atomic_store(&button_pending, 1); }
static void on_hup(int s) { (void)s; atomic_store(&stop_pending, 1); }
static void on_ttin(int s) { (void)s; atomic_store(&dump_toggle, 1); }
static void on_ttou(int s) { (void)s; atomic_store(&trigger_pending, 3); }
static void on_winch(int s) { (void)s; atomic_store(&pair_pending, 1); }
static void on_urg(int s) { (void)s; atomic_store(&held_pending, 1); }

/* SIGTERM (root's main.sh before init's restart: hm_term; a test's terminate): the plugins told to stop and waited for,
 * 2 s at most (plugin.c plugin_shutdown: their stop callbacks keep what they keep), then the handler that was there
 * before (ringlive.c's dark frame, then the default: the end by SIGTERM, as before).  init's own stop and restart send
 * SIGKILL to the service's process group (Android 7.1's and 9's init; ringlive.c measured it on a Dot 3): nothing runs
 * then, and the launcher, a session of its own, kills the plugins as it sees hassmic's socket close.  The handler only
 * wakes term_thread (a write is async-signal-safe; the wait is not), in hassmic itself: a child forked and not yet
 * exec'd takes the old way at once */
static int term_pipe[2] = { -1, -1 };
static struct sigaction term_was;
static pid_t term_pid;
static void term_old(int sig) { sigaction(sig, &term_was, NULL); raise(sig); }
static void on_term(int sig)
{
    char c = 't'; int e = errno;
    if (getpid() == term_pid && term_pipe[1] >= 0 && write(term_pipe[1], &c, 1) == 1) { errno = e; return; }
    term_old(sig);
}
static void *term_thread(void *arg)
{
    char c; ssize_t r;
    (void)arg;
    while ((r = read(term_pipe[0], &c, 1)) < 0 && errno == EINTR) ;
    pf_shutdown();                      /* (the plugin index's thread asks nothing more; a look of its own cancelled) */
    plugin_shutdown(2000);
    display_shutdown();                 /* the clock display dark, not a time that stands still */
    term_old(SIGTERM);
    _exit(143);                         /* (a handler before that returned instead of ending: ended all the same) */
}
static void term_start(void)
{
    struct sigaction sa; pthread_t t;
    if (pipe2(term_pipe, O_CLOEXEC)) return;                    /* (then SIGTERM ends it as before) */
    term_pid = getpid();
    if (pthread_create(&t, NULL, term_thread, NULL)) { close(term_pipe[0]); close(term_pipe[1]); term_pipe[0] = term_pipe[1] = -1; return; }
    pthread_detach(t);
    memset(&sa, 0, sizeof sa); sa.sa_handler = on_term; sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, &term_was);
}

/* Wi-Fi motion changed (wifimotion.c's poller, no locks held): screen.c tells the UI */
static void motion_screen(void) { (void)screen_motion(); }

static int usage(void)
{
    fprintf(stderr, "usage: hassmic [-P esphome|wyoming] [-p port] [-n name] [-w local|remote] [-y local|remote] [-m manifest]"
            " [-b input-device] [-z port] [-o port] [-a port] [-i port] [-W port] [-G dir] [-L] [-E] [-V] [-S] [-D] [-Y ip[/mask]] | --version\n");
    return 2;
}
/* how long a start waits for the hassmic before it to end: SIGTERM gives the plugins 2 s (on_term) */
#define INSTANCE_WAIT_MS 5000

int main(int argc, char **argv)
{
    const char *manifest = NULL, *input = board.keypad; int port = 0, print_mdns = 0, o;
    /* before anything else: whoever looks for the version must not start a satellite (-V is the volume, issue #507) */
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--version")) { printf("hassmic %s (%s)\n", VERSION_NAME, board.codename); return 0; }
    micgain_init(&mic_gain, MICGAIN_LEVEL);            /* until the protocol has its saved settings (Wyoming: always) */
    while ((o = getopt(argc, argv, "P:p:n:w:y:m:b:z:o:a:i:W:G:Y:LEVSTBD")) != -1) switch (o) {
        case 'G': return ring_generate(optarg);     /* root, at the satellite's start (main.sh leds) */
        case 'P': proto = !strcmp(optarg, "wyoming") ? &proto_wyoming : &proto_esphome; break;
        case 'p': port = atoi(optarg); break;
        case 'n': core_name = optarg; break;
        case 'w': core_local_wake = strcmp(optarg, "remote") != 0; wake_cmdline = core_local_wake ? NULL : "-w remote"; break;
        case 'y':
            if (!strcmp(optarg, "local")) wyoming_local_wake = 1;
            else if (!strcmp(optarg, "remote")) wyoming_local_wake = 0;
            else { fprintf(stderr, "-y: expected local or remote\n"); return usage(); }
            break;
        case 'm': manifest = optarg; break;
        case 'b': input = optarg; break;
        case 'z': core_sendspin_port = atoi(optarg); break;
        case 'o': ota_port = atoi(optarg); break;
        case 'a': arb_port = atoi(optarg); break;
        case 'i': dropin_port = atoi(optarg); break;
        case 'W': core_web_port = atoi(optarg); break;
        case 'L': use_led = 0; break;
        case 'E': no_earcons = 1; break;
        case 'V': use_volume = 0; break;
        case 'S': print_mdns = 1; break;
        case 'B': use_bt = 0; break;
        case 'D': duplex = 1; break;
        case 'Y':
            /* getopt accepts the next argv token as the value, including a separate option such as the launcher's -S. */
            if (optind > 0 && optarg == argv[optind - 1] && optarg[0] == '-' && optarg[1] != '\0') {
                fprintf(stderr, "%s: option requires an argument -- 'Y'\n", argv[0]);
                return usage();
            }
            if (wyoming_parse_allow(optarg, &wyoming_net, &wyoming_mask) == 0) {
                wyoming_secondary = 1;
            } else {
                fprintf(stderr, "-Y: expected an IPv4 address, CIDR (e.g. 192.168.1.0/24 or 0.0.0.0/0),"
                        " or IPv4/netmask with zero host bits, ignored\n");
                wyoming_secondary = 0;
                wyoming_net = 0; wyoming_mask = 0;
            }
            break;
        case 'T': { char tok[160]; sendspin_init(); sendspin_pairing_token(tok, sizeof tok); puts(tok); return 0; }
        default: return usage();
    }
    core_port = port ? port : proto->port;
    if (wyoming_secondary && (proto != &proto_esphome || core_port == proto_wyoming.port)) {
        fprintf(stderr, "-Y: needs ESPHome on a port other than %d, ignored\n", proto_wyoming.port);
        wyoming_secondary = 0;
    }
    if (wyoming_local_wake >= 0 && proto != &proto_wyoming && !wyoming_secondary) {
        fprintf(stderr, "-y: Wyoming only, ignored\n");
        wyoming_local_wake = -1;
    }
    if (duplex && proto != &proto_wyoming && !wyoming_secondary) {
        /* ESPHome: Home Assistant's run has finished listening once its reply plays, and the open stream would keep
         * wake_listen (-w remote) from starting the run that lets the wake word cut the reply */
        fprintf(stderr, "-D: Wyoming only, ignored\n");
        duplex = 0;
    }
    voice = proto;
    if (!core_name) name_make();
    /* As root on an Echo (a copy started by hand; the tests name a state folder) hassmic never hears anything, AIPC refuses
     * uid 0, and it would keep the satellite out: run.sh starts one as the user it needs */
    if (!print_mdns && !geteuid() && !getenv("HASSMIC_STATE")) {
        fprintf(stderr, "hassmic does not run as root: sh /data/local/hassmic/run.sh starts one by hand, --version prints the version\n");
        return 2;
    }
    if (!print_mdns) { char p[300], cmd[160] = ""; pid_t other; FILE *f; size_t n;
      state_file(p, sizeof p, "running");           /* one satellite on an Echo (instance.c): before anything is touched */
      if (instance_take(p, INSTANCE_WAIT_MS, &other)) {
          snprintf(p, sizeof p, "/proc/%d/cmdline", (int)other);
          if (other && (f = fopen(p, "re"))) {
              n = fread(cmd, 1, sizeof cmd - 1, f); fclose(f);
              while (n && !cmd[n - 1]) n--;
              for (size_t i = 0; i < n; i++) if ((unsigned char)cmd[i] < 32 || cmd[i] == 127) cmd[i] = ' ';
          }
          fprintf(stderr, "another hassmic is running already (pid %d%s%s): this one ends (hassmic --version prints the version)\n", (int)other, *cmd ? ": " : "", cmd);
          return INSTANCE_EXIT;
      } }
    if (!print_mdns) { char p[300];                 /* names set on the settings page or by NAME before there was one name */
      state_file(p, sizeof p, "name"); if (!unlink(p)) fprintf(stderr, "name: the one set before is gone, this Echo is \"%s\" now\n", core_name);
      state_file(p, sizeof p, "node"); unlink(p); }
    if (!print_mdns) fprintf(stderr, "name: %s (node %s)\n", core_name, core_node_name());
    char eng[24];                                 /* the saved "Home Assistant" engine: as -w remote */
    int saved_remote = !settings_peek("wake_engine", eng, sizeof eng) && !strcmp(eng, "homeassistant");
    if (proto == &proto_wyoming && wyoming_local_wake >= 0) {
        core_local_wake = wyoming_local_wake;
        wake_cmdline = core_local_wake ? "-y local" : "-y remote";
        wake_local_over_remote = core_local_wake && saved_remote;
    } else if (saved_remote) core_local_wake = 0;
    if (print_mdns) { proto->print_mdns(); return 0; }
    clock_log_start();                              /* before any thread: it forks */
    settings_log_early();                           /* the log's words and detail as the owner set them, from the first line on */
    pi_clock(clock_ha);                             /* the plugin index's serials against the clock Home Assistant set (never
                                                     * an NTP server's: sntp.c, unauthenticated) */
    sources_load();                                 /* the owner's servers and keys (Sources): before the plugins and updates */
    { const char *e = getenv("HASSMIC_PAUSE_MOVE"); pause_off = e && !strcmp(e, "0"); }    /* pausemove.h */
    signal(SIGPIPE, SIG_IGN); signal(SIGCHLD, SIG_IGN); signal(SIGUSR1, on_usr1); signal(SIGUSR2, on_usr2); signal(SIGHUP, on_hup); signal(SIGTTIN, on_ttin); signal(SIGTTOU, on_ttou); signal(SIGWINCH, on_winch); signal(SIGURG, on_urg);
    if (access("/system/bin/ledctrl", X_OK) && !getenv("HASSMIC_FAKE_LED")) use_led = 0;
    ledq_start(use_led ? "/system/bin/ledctrl" : NULL, getenv("HASSMIC_FAKE_LED"), child_ids, LEDQ_TIMEOUT_MS);
    { char rows[8];                                 /* the band's height before it starts (a preset's too): else the
                                                     * default 10 px came up first, and with "Light band" 0 the apps were
                                                     * laid out twice */
      if (!settings_peek("light_band", rows, sizeof rows)) ring_band_rows(atoi(rows)); }
    ring_start(led_run, ring_reloaded);
    ringlive_start(live_hold, live_level, live_changed);     /* where root gave hassmic the ring's frame (main.sh) */
    term_start();                       /* (after ringlive_start: its SIGTERM handler is the one before ours) */
    rd_start();                         /* designs asked for before this start: still installing, or back */
    screen_start();                                 /* a model with a screen: its UI process (screen.h) */
    /* Wi-Fi motion for the screen ("Motion keeps the screen on", "... wakes"): its changes to the UI as they come, not at
       the band's next look; the poller from here, whatever the protocol (proto_esphome.c starts it only with Home
       Assistant's first link, and Wyoming never did) */
    if (screen_motion_keep(-1) >= 0) wifimotion_start(motion_screen);
    audio_earcon_started = earcon_started;
    led("-u", "scone-setup");           /* a restart inside the pairing window: the window is gone, its chaser would loop on */
    led("-u", "factory-reset");         /* a reset asked for before this start is done (main.sh) */
    led("-u", "authenticated_setup_mode");  /* a login or adb request the last run left waiting is gone with it */
    led("-u", "wait");                      /* and a plugin's install */
    led("-u", OFFLINE_LED);                 /* the last run ended without Home Assistant: this one waits anew */
    offline_since = mono_ms();
    oobe_load();
    if (atomic_load(&oobe)) { led("-s", "setup-mode"); fprintf(stderr, "setup: not set up yet (no Home Assistant), the ring shows the setup spinner until it is\n"); }
    else led("-u", "setup-mode");

    if (cap_open() < 0) { fprintf(stderr, "cannot open capture (is PuffinApp still running?)\n"); return 1; }
    { char on[8];                                   /* the launcher's socket (main.sh: plugrun), the plugins installed */
      plugin_selftest(ota_port != 0);
      /* community plugins switched on or not (plugin_store.c ps_community; off unless set) before the first scan, as
       * this start will have it (a preset's too, as for "plugins"), so that no plugin the switch keeps off is started
       * (main() starts the wake engine's below, the others later).  settings_load only notes state/config's value
       * of both, and settings_preset tells them as the start ends up with them: where a preset says otherwise than
       * state/config they are not turned to the config's and back in between (a review of 00d492a, 4) */
      ps_community(!settings_peek("plugins_community", on, sizeof on) && !strcmp(on, "on"));
      plugin_start(!settings_peek("plugins", on, sizeof on) && !strcmp(on, "on")); }
    pthread_mutex_lock(&core_lock); listening(0); pthread_mutex_unlock(&core_lock);
    if (local_engine_needed()) {
        char eng[8 + PS_ID_MAX] = "";               /* the engine before the rest of the settings: no Amazon model loaded in vain */
        wake_m_arg = manifest;
        /* the setting's values as they are now that the plugins installed are known: a peek ahead of plugin_start()
         * (the one for "homeassistant" above) listed the fixed three only, and "plugin:<id>" read as no value at all:
         * the Echo started on Amazon's engine and switched over when the settings were loaded */
        /* and the plugin the owner chose is a value whether or not it is installed (wake_engines_scan lists the
         * chosen one): without this a start with its package gone, or one for a newer hassmic after a fall back,
         * read the choice as no value, listened on Amazon's engine without a word of why, and the next
         * save wrote "amazon" over the choice */
        if (!settings_peek_raw("wake_engine", eng, sizeof eng) && !strncmp(eng, "plugin:", 7) && ps_id_ok(eng + 7)) snprintf(wake_plug, sizeof wake_plug, "%s", eng + 7);
        eng[0] = 0;
        wake_engines_scan();
        if (!settings_peek("wake_engine", eng, sizeof eng) && !strcmp(eng, "microwakeword")) wake_engine = WAKE_MWW;
        if (strncmp(eng, "plugin:", 7)) wake_plug[0] = 0;
        if (!strncmp(eng, "plugin:", 7) && ps_id_ok(eng + 7)) {
            /* A plugin is the engine: started first of all, and waited for here (the capture thread does not exist
             * yet): started after the self test it could never be up when the engine opens, and Amazon's "Alexa"
             * would listen for the first seconds of every start */
            wake_engine = WAKE_PLUGIN; snprintf(wake_plug, sizeof wake_plug, "%s", eng + 7);
            plugin_wake_begin(wake_plug, 5000);
        }
        wake_engines_scan();
        wake_words_scan();
        /* What this thread does with what the plugin reported is marked as the broker's thread marks its own
         * (plugin.h), or a report hassmic falls over makes a loop of starts: its list of words (plugin_words_scan)
         * and, here, its word opened and its answer waited for.  Not the rest: the bracket was around all of it, and
         * with the plugin missing, where Amazon's words stand in (wake_listed), a fault in opening AMAZON's model was
         * held against the plugin and made its start wait (a review, 2026-11-20) */
        int ok = wake_listed == WAKE_PLUGIN || wake_open_word(0, &wake_words[wake_act[0]]) == 0;
        if (wake_listed == WAKE_PLUGIN) {           /* nothing in its place when it does not listen: wake_load says why */
            plugin_core_enter(wake_plug);
            int deaf = !n_wake_words || wake_open_word(0, &wake_words[wake_act[0]]) || plugin_wake_wait(0, 5000);
            plugin_core_leave();
            if (deaf) fprintf(stderr, "wake word: the plugin %s does not listen%s: no wake word until it does\n", wake_plug, n_wake_words ? "" : " (it has no wake word yet)");
        }
        if (!ok && wake_engine == WAKE_MWW) {       /* settings_load() switches back to it, and wake_load() off for good */
            log_marked_f(wake_mark(), "cannot load microWakeWord model %s, Amazon's engine", wake_words[wake_act[0]].manifest);     /* (its path has the owner's id in it) */
            wake_engine = WAKE_AMAZON; wake_words_scan();
            ok = wake_open_word(0, &wake_words[wake_act[0]]) == 0;
        }
        if (!ok && (wake_act[0] == 0 || (fprintf(stderr, "cannot load wake word model %s, trying Alexa\n", wake_words[wake_act[0]].manifest), wake_act[0] = 0, n_act = 1,
                                         wake_open_word(0, &wake_words[0]) < 0))) {
            fprintf(stderr, "cannot load wake word model %s\n", wake_words[wake_act[0]].manifest); return 1;
        }
        wake_load_second();
    }
    atomic_store(&wake_set_up, 1);
    if (local_engine_needed() && wake_engine == WAKE_PLUGIN) core_wake_plugin_changed(wake_plug);    /* what changed meanwhile (its words: marked in plugin_words_scan) */
    if (whisper_open(on_whisper) == 0) { atomic_store(&whisper_last, -1); whisper_model = 1; }
    else fprintf(stderr, "whisper: no model, no whisper detection (the settings page's Download from Amazon gets it)\n");
    static const struct arb_hooks arb_hooks = { arb_send_key, arb_notify, arb_request, arb_paired, arb_scan, arb_message };
    if (arb_port && local_engine_needed() && proto->arb_send) {
        arb_local_wake(voice_local_wake());
        if (arb_start(arb_port, core_node_name(), &arb_hooks)) fprintf(stderr, "arbitration: not available\n");
    }
    if (arb_running() && duck_start()) fprintf(stderr, "duck: no thread, the other Echos' runs do not duck the music here\n");
    if (arb_running() && ringstop_start()) fprintf(stderr, "ringstop: no thread, a stop here ends no ring elsewhere\n");
    if (dropin_port && arb_running() && dropin_start(dropin_port)) fprintf(stderr, "drop in: not available\n");
    /* Every call's audio, not Drop In's alone: a plugin's and a phone's call too, also where arbitration (and so Drop
     * In) does not run: Wyoming, -w remote, -a 0.  Started by dropin_start only, those calls connected with no audio
     * either way (issue #239).  Both threads sleep on a condition until a call's media begins */
    if (call_start()) fprintf(stderr, "call: no playout thread, calls have no audio\n");

    pthread_t cap_t, play_t, ear_t;
    pthread_create(&cap_t, NULL, capture_thread, NULL);
    pthread_create(&play_t, NULL, playback_thread, NULL);
    pthread_create(&ear_t, NULL, earcon_thread, NULL);
    { pthread_t vol_t; pthread_create(&vol_t, NULL, volume_led_thread, NULL); pthread_detach(vol_t); }

    static const struct button_handler buttons = { on_action, on_mute, on_volume, on_pair, on_hold, button_event, on_multi, on_held };
    if (buttons_start(input, &buttons) < 0) fprintf(stderr, "buttons: %s not available\n", input);
    /* The latch is no press at start: on the Echo Show 8 it comes up on (the mics are cut, stock's system server plays
     * its privacy sound) and it lets go by itself 20-80 s after power on (nothing in userspace writes it).  hassmic,
     * up 40-64 s after the kernel started, found it on in two boots of three and said "mics off" to a user who had
     * touched nothing (2026-10-13).  Shown, not announced; the release is announced as any other. */
    else if (buttons_muted()) mute_latch(1, 0);

    a2dp_music_join();                                  /* first in the table: the button's order (core.h) */
    if (core_sendspin_port) sendspin_start(core_sendspin_port);
    web_note_load();                    /* before Bluetooth: its name may be the note (bluetooth_note_name, web_bluetooth_name) */
    if (use_bt) a2dp_start(NULL);
    fake_source_start();                                /* (the tests' stand-in, HASSMIC_FAKE_SOURCE) */
    static const struct improv_hooks improv_hooks = { improv_attention, improv_authorized };
    if (use_bt) improv_start(&improv_hooks);                 /* setup over Bluetooth, when there is no network (improv.c) */
    if (ota_port) ota_start(ota_port);
    clock_zone_restore();               /* the firmware emptied it at the boot */
    sntp_start();                       /* before the settings: "internet_time" switched on by them pokes its thread */
    wakeclip_start();                                   /* its folder tidied before its setting can switch it on */
    { char p[512]; state_file(p, sizeof p, "score_quiet"); scorebias_load(p); }    /* the quiet rooms (scorebias.h) */
    pthread_mutex_lock(&core_lock); core_timer_sound_default(); settings_load(); settings_preset(); pthread_mutex_unlock(&core_lock);    /* whatever the protocol */
    pthread_mutex_lock(&core_lock); core_volume(); tell_plugins(); pthread_mutex_unlock(&core_lock);      /* what plugins are told at their READY (plugin.c) */
    display_start();                    /* the clock display, by its settings from the first dot on (display.h) */
    ringlive_begin();                   /* the mute and the Echo's own patterns known: what the last run left lit, dark */
    davs_start();                                             /* Amazon login for artifact downloads (settings page) */
    radio_start();                      /* Thread and Zigbee: what root runs forwarded to Home Assistant (radio.c) */
    static const struct web_hooks web_hooks = { web_attention, web_approved };
    if (core_web_port && web_start(core_web_port, &web_hooks)) { fprintf(stderr, "web: not available\n"); core_web_port = 0; }
    pf_start(core_web_port);            /* the plugin index's revocation list: daily, and between the Echos (plugin_fetch.c) */

    static const struct netaddr_hooks na_hooks = { na_peers, sizeof na_peers / sizeof na_peers[0], na_announce };
    netaddr_start(&na_hooks);
    if (wyoming_secondary && wyoming_listen(wyoming_net, wyoming_mask))
        fprintf(stderr, "Wyoming: second listener unavailable (%s)\n", strerror(errno));
    int ls = net_listen(core_port);
    if (ls < 0) { perror("listen"); return 1; }
    fprintf(stderr, "hassmic " VERSION " (" BUILD ") %s on %d, wake=%s\n", proto->id, core_port, core_local_wake ? "local" : "remote");
    if (wyoming_secondary && wyoming_local_wake >= 0)
        fprintf(stderr, "Wyoming: wake=%s\n", core_wyoming_local_wake() ? "local" : "remote");
    if (ota_port) { pthread_t st; if (!pthread_create(&st, NULL, selftest_thread, NULL)) pthread_detach(st); }
    while (!atomic_load(&quit)) {
        int c = net_accept_kept(&ls, core_port, proto->id);        /* never ends the loop (netio.h, issue #241) */
        if (c < 0) continue;
        if (atomic_load(&quit)) { close(c); break; }                /* the capture ended while accept() waited */
        /* ESPHome's separate writer uses its own send timeout. */
        net_client_timeouts(c);
        netaddr_link(c, 1);
        if (proto->threaded) {
            pthread_t t;
            if (pthread_create(&t, NULL, serve_thread, (void *)(long)c)) { netaddr_link(c, 0); close(c); } else pthread_detach(t);
        } else { proto->serve(c); netaddr_link(c, 0); close(c); }
    }
    pf_shutdown();
    plugin_shutdown(2000);              /* STOP, and their stop callbacks' writes waited for (as on SIGTERM) */
    cap_close();
    if (local_engine_needed()) wake_close(-1);
    ringlive_shutdown();                /* the live ring's frame dark, if it showed */
    display_shutdown();                /* the clock display's dots off, if it showed */
    ledq_wait(1000);                    /* the Echo Dot 5: that is an unset in ledq's queue, run before we end */
    return 1;
}
