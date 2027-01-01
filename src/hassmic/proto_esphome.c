/*
 * ESPHome native API, server side: Home Assistant's esphome integration connects to us and sees a voice assistant device
 * with a media player.  Message numbers and fields follow esphome/components/api/api.proto.
 *
 *   encryption       Noise like ESPHome's `api: encryption:` without a key in the YAML.  The device starts without a key;
 *                    Home Assistant generates one and sets it (NoiseEncryptionSetKeyRequest over a Noise connection with
 *                    the all-zero PSK, so it cannot be sniffed), then connects with it.  From then on only that key gets
 *                    in.  Deleting the device in Home Assistant sends an empty key, which starts over; so does deleting
 *                    state/api_key.
 *
 *   voice pipeline   VoiceAssistantRequest -> mic audio as VoiceAssistantAudio (API_AUDIO) -> events.  The reply is fetched
 *                    over http like an announcement: without the SPEAKER flag Home Assistant renders TTS in the media
 *                    player's announcement format (48 kHz) instead of streaming 16 kHz over the API connection.
 *   announcements    VoiceAssistantAnnounceRequest with http URLs; Home Assistant transcodes to the WAV format the media
 *                    player entity advertises, we stream it.  Same path for media_player.play_media.
 *   buttons          the event entity "Button": a press or a 1 s hold of the action and volume keys, beside what
 *                    they do on the Echo (core_button_events)
 *   wake word        the event entity "Wake word" (core_wake_events): taken, near miss, answered by another device,
 *                    nothing said after it.  Listed while the feature is on
 *   plugins          the event entity "Plugin" (core_plugin_events): one installed, updated, removed, synced from
 *                    another Echo.  Listed while the feature is on
 *   light ring       a light with RGB, brightness and effects, steps aside while the Echo shows something of its own
 *                    (ring.h); listed where root installed the ring's animations
 *   timers           finished timers ring (core_timer_finished); "Timer ringing" and "Ringing timers" (their names)
 *                    say so until stopped or rung out, for automations; the button "Stop ringing" and the media
 *                    player's stop stop them.  "Next timer" (when the one that ends first ends), "Next timer name" and
 *                    "Next timer length" show a running one elsewhere (core_timer_next): Assist timers are no entities
 *   do not disturb   a switch; announcements are dropped while it is on
 *   arbitration      "Wake word arbitration with other Echos" switch and "Arbitration peers"; the action "arbitration_key" (Home
 *                    Assistant names it esphome.<node>_arbitration_key) through which other Echos hand over their
 *                    network key, and the HomeassistantActionRequest with which this one hands over its own (arb.c)
 *   bluetooth proxy  LE scanning with raw advertisements, GATT connections to up to 3 devices at a time, pairing (ble.c);
 *                    feature bluetooth_proxy, on by default
 *   bluetooth speaker  a switch opens the pairing window (a2dp.c).  The other way, playing to a Bluetooth speaker: a
 *              switch searches for one and pairs it, another plays on it, a text sensor says how it is, a number holds its
 *              latency for Sendspin (a2dp.c, btout.c).  A phone connecting is announced by asking Home
 *                    Assistant to run assist_satellite.announce on us (HomeassistantActionRequest, what an ESPHome YAML
 *                    `homeassistant.action` sends).  Home Assistant only runs it with "Allow the device to perform Home
 *                    Assistant actions" ticked in the device's options; otherwise it raises a repair saying so.
 *   debug access     not an entity (the settings page, with the action button); a command may only close it
 *   wifi motion      experimental, off by default: a switch, a motion binary sensor, its sensitivity (wifimotion.c);
 *                    listed only where the Wi-Fi driver can do it
 *   online updates   an update entity with the newest build on the channel picked on the settings page, and an
 *                    install button (update.c); install only over the connection with the key
 *   request text     the text sensors "Last heard" and "Last reply": what speech-to-text understood and what the
 *                    assistant answered, both cleared when a run starts (issue #53).  Listed while the feature is on
 *   wake word engine a binary sensor of class problem, listed while the engine is a plugin (plugin.h): on while that
 *                    plugin does not listen (missing: Amazon's wake word stands in; down: none is heard)
 *   whisper          a binary sensor: the last request was whispered (whisper.h), set on the VAD end, before the
 *                    conversation agent runs, so its prompt template can read it; listed only with the model installed
 *   drop in          the action "drop_in" (esphome.<node>_drop_in, target: another Echo's name or node) calls an Echo
 *                    of the network (dropin.c); "Drop In" says idle / calling / ringing / connected, "Drop In with"
 *                    whom, the button "End Drop In" hangs up, the event entity "Drop In result" says what came of each
 *                    call this Echo made (dropin_results).  Listed while the feature is on
 *   music assistant  DeviceCapabilitiesResponse names our Sendspin client id with PAIRING_TOKEN, and the token goes
 *                    to Home Assistant on request over the keyed connection: Music Assistant pairs with it by itself
 *                    (send_device_caps, send_sendspin_token).  The diagnostic text sensor stays for older ones
 *   volumes          the media player's volume is the music's (Home Assistant's media too); with separate volumes the
 *                    numbers "Assistant volume", "Sounds volume", "Timer volume" and "Call volume" (with Drop In) hold
 *                    the others (main.c), each only while that kind has a volume of its own rather than following the
 *                    music's
 */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdatomic.h>
#include <stdint.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include "a2dp.h"
#include "display.h"
#include "logread.h"
#include "adbwifi.h"
#include "arb.h"
#include "dropin.h"
#include "hfp.h"
#include "settings.h"
#include "ble.h"
#include "ring.h"
#include "ringlive.h"
#include "screen.h"
#include "board.h"
#include "core.h"
#include "esphome_api.h"
#include "micgain.h"
#include "hash.h"
#include "http.h"
#include "https.h"
#include "noise.h"
#include "pb.h"
#include "sendspin.h"
#include "radio.h"
#include "clock.h"
#include "tz.h"
#include "update.h"
#include "wifirssi.h"
#include "ultrasound.h"
#include "ambtemp.h"
#include "jack.h"
#include "wifimotion.h"
#include "net.h"
#include "netio.h"
#include "statefile.h"
#include "plugin.h"
#include "plugin_store.h"
#include "plugmsg.h"
#include "luxfilt.h"
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD                 /* plain C: same code on the PC and on the armv7 build */
#include "../third_party/minimp3.h"
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#include "../third_party/dr_flac.h"                 /* (its implementation: sendspin.c) */

enum {
    HELLO_REQ = 1, HELLO_RESP, CONNECT_REQ, CONNECT_RESP, DISCONNECT_REQ, DISCONNECT_RESP, PING_REQ, PING_RESP,
    DEVICE_INFO_REQ, DEVICE_INFO_RESP, LIST_ENTITIES_REQ, LIST_ENTITIES_DONE = 19, SUBSCRIBE_STATES = 20,
    SUBSCRIBE_HA_ACTIONS = 34, HA_ACTION, GET_TIME_REQ = 36, GET_TIME_RESP, SUBSCRIBE_HA_STATES = 38, HA_STATE_SUB, HA_STATE, LIST_SERVICE = 41, EXECUTE_SERVICE,
    LIST_BINARY_SENSOR = 12, LIST_SENSOR = 16, LIST_SWITCH = 17, LIST_TEXT_SENSOR = 18, SENSOR_STATE = 25, SWITCH_STATE = 26, BINARY_SENSOR_STATE = 21, TEXT_SENSOR_STATE = 27, SWITCH_COMMAND = 33, LIST_NUMBER = 49, NUMBER_STATE, NUMBER_COMMAND,
    LIST_SELECT = 52, SELECT_STATE, SELECT_COMMAND,
    LIST_MEDIA_PLAYER = 63, MEDIA_PLAYER_STATE, MEDIA_PLAYER_COMMAND,
    SUBSCRIBE_VA = 89, VA_REQUEST, VA_RESPONSE, VA_EVENT, VA_AUDIO = 106, VA_TIMER_EVENT = 115,
    VA_ANNOUNCE = 119, VA_ANNOUNCE_FINISHED, VA_CONFIG_REQ, VA_CONFIG_RESP, VA_SET_CONFIG, SET_KEY_REQ = 124, SET_KEY_RESP,
    BLE_SUBSCRIBE = 66, BLE_DEVICE_REQ = 68, BLE_CONNECTION, BLE_SERVICES_REQ, BLE_SERVICES, BLE_SERVICES_DONE, BLE_READ_REQ,
    BLE_READ, BLE_WRITE_REQ, BLE_READ_DESC_REQ, BLE_WRITE_DESC_REQ, BLE_NOTIFY_REQ, BLE_NOTIFY_DATA, BLE_CONN_FREE_REQ,
    BLE_CONN_FREE, BLE_GATT_ERROR, BLE_WRITTEN, BLE_NOTIFY, BLE_PAIRED, BLE_UNPAIRED, BLE_UNSUBSCRIBE, BLE_CACHE_CLEARED,
    BLE_RAW_ADV = 93, BLE_SCANNER_STATE = 126, BLE_SCANNER_SET_MODE = 127, LIST_EVENT = 107, EVENT = 108,
    LIST_UPDATE = 116, UPDATE_STATE, UPDATE_COMMAND, LIST_BUTTON = 61, BUTTON_COMMAND = 62,
    LIST_LIGHT = 15, LIGHT_STATE = 24, LIGHT_COMMAND = 32,
    DEVICE_CAPS_REQ = 149, DEVICE_CAPS_RESP, SENDSPIN_TOKEN_REQ = 159, SENDSPIN_TOKEN_RESP,
};
/* The API version we speak and the ESPHome release we name: esphome_api.h */
/* Media player features, given since 1.11: the ones aioesphomeapi's feature_flags_compat assumed for 1.10, unchanged:
 * play media, browse, stop, volume set, mute, announce.  No pause: MediaPlayerCommand only stops here. */
enum { MP_FEATURES = 512 | 131072 | 4096 | 4 | 8 | 1048576 };
/* Sendspin (DeviceCapabilitiesResponse.sendspin, SendspinPairingTokenResponse): Home Assistant tells Music Assistant the
 * client ids of devices with PAIRING_TOKEN and hands it the token, which MA pairs with by itself (2.10.9's
 * hass_auto_pair.py, HA 2026.11).  Statuses as ESPHome's api.proto */
enum { SS_FEAT_PAIRING_TOKEN = 1 };
enum { SS_TOKEN_NOT_READY = 0, SS_TOKEN_OK, SS_TOKEN_ENCRYPTION_REQUIRED, SS_TOKEN_DISABLED };
enum { COLOR_MODE_RGB = 35 };           /* on/off, brightness and RGB: the light ring's one mode */
enum { UPDATE_CMD_INSTALL = 1, UPDATE_CMD_CHECK = 2 };
/* Proxy features: passive scan, active connections, remote caching (Home Assistant keeps the GATT database and writes the
 * notification descriptors itself), pairing, raw advertisements, scanner state and mode.  Not: cache clearing (there is
 * no cache on the Echo), connection parameters.  Scanner state: idle / running; mode: passive / active.
 * Device requests: connect (0, and the v3 variants 4 and 5, all the same here), disconnect, pair, unpair, clear cache. */
enum { BLE_FEATURES = 1 | 2 | 4 | 8 | 32 | 64, BLE_IDLE = 0, BLE_RUNNING = 2, BLE_PASSIVE = 0, BLE_ACTIVE = 1 };
enum { BLE_REQ_CONNECT = 0, BLE_REQ_DISCONNECT, BLE_REQ_PAIR, BLE_REQ_UNPAIR, BLE_REQ_CLEAR_CACHE = 6 };
enum { EV_ERROR = 0, EV_RUN_START, EV_RUN_END, EV_STT_START, EV_STT_END, EV_INTENT_START, EV_INTENT_END, EV_TTS_START,
       EV_TTS_END, EV_WAKE_START, EV_WAKE_END, EV_VAD_START, EV_VAD_END, EV_WAKE_REJECTED, EV_TTS_STREAM_START = 98, EV_TTS_STREAM_END = 99, EV_INTENT_PROGRESS = 100 };
enum { FEAT_VOICE = 1, FEAT_SPEAKER = 2, FEAT_API_AUDIO = 4, FEAT_TIMERS = 8, FEAT_ANNOUNCE = 16, FEAT_START_CONVERSATION = 32,
       FEAT_WAKE_WORD_AUDIO = 128 };
enum { VA_FEATURES = FEAT_VOICE | FEAT_API_AUDIO | FEAT_TIMERS | FEAT_ANNOUNCE | FEAT_START_CONVERSATION };     /* no SPEAKER: see top */
/* WAKE_WORD_AUDIO (API 1.15's VoiceAssistantFeature 1 << 7): a run started by a wake word heard here can open on the
 * word itself, its length told in the start (main.c replay_whole); Home Assistant subscribes with the flag of that name
 * when it wants it (its wake word check, voice_support).  Not with Home Assistant's wake word (-w remote): no word here */
static unsigned va_features(void) { return VA_FEATURES | (core_local_wake ? FEAT_WAKE_WORD_AUDIO : 0); }
enum { SUB_API_AUDIO = 4, SUB_WAKE_WORD_AUDIO = 8 };   /* SubscribeVoiceAssistantRequest flags */
/* KEY_NOISE, KEY_MULT, KEY_UPDATE_CHANNEL and KEY_ARB_HANDOFF: retired entities (noise suppression, mic volume
 * multiplier, online updates channel (the settings page's now), arbitration handoff), kept so the others keep their keys */
enum { KEY_NOISE = 2, KEY_MIC_LEVEL, KEY_MULT, KEY_MUTE, KEY_WAKE_SOUND, KEY_SENDSPIN_TOKEN, KEY_SOC_TEMP, KEY_CPU_USAGE, KEY_BT_PAIRING,
       KEY_BT_ANNOUNCE, KEY_DND, KEY_EQ_BASS, KEY_EQ_MID, KEY_EQ_TREBLE, KEY_BT_LANG, KEY_ARB_JOIN, KEY_ARB_PEERS, KEY_ARB_SERVICE,
       KEY_SS_UNPAIRED, KEY_DENOISE, KEY_ADB_WIFI, KEY_LUX, KEY_LED_AUTO, KEY_LED_BRIGHTNESS, KEY_SOUND_DETECTION, KEY_SOUND,
       KEY_BT_OUT_SEARCH, KEY_BT_OUT, KEY_BT_OUT_STATUS, KEY_BT_OUT_DELAY, KEY_WIFI_MOTION_ON, KEY_WIFI_MOTION, KEY_WIFI_MOTION_SENS,
       KEY_UPDATE_CHANNEL, KEY_UPDATE, KEY_WHISPERED, KEY_WAKE_ENGINE, KEY_ARB_HANDOFF, KEY_WEB_URL, KEY_IDENTIFY, KEY_RESET,
       KEY_TIMER_RINGING, KEY_TIMER_NAMES, KEY_DROPIN_SERVICE, KEY_DROPIN_STATE, KEY_DROPIN_PEER, KEY_DROPIN_END, KEY_RESTART,
       KEY_DROPIN_RESULT, KEY_TIMER_STOP, KEY_BUTTON, KEY_LIGHT, KEY_ASSIST_VOLUME, KEY_SOUNDS_VOLUME, KEY_TIMER_VOLUME,
       KEY_CALL_VOLUME, KEY_WAKE, KEY_RING_FILL, KEY_RING_ROTATION, KEY_RING_LEDS, KEY_LAST_HEARD, KEY_LAST_REPLY,
       KEY_NEXT_TIMER, KEY_NEXT_TIMER_NAME, KEY_NEXT_TIMER_LENGTH, KEY_SCR_AUTO, KEY_SCR_LEVEL, KEY_SCR_ADJUST,
       /* the light ring live (ringlive.h): four actions, the design select, then a light per LED (RING_LEDS_MAX keys:
        * a new key goes after KEY_LIVE_LED + RING_LEDS_MAX) */
       KEY_LIVE_FRAME, KEY_LIVE_ANIM, KEY_LIVE_DESIGN_SVC, KEY_LIVE_STOP, KEY_LIVE_DESIGN, KEY_LIVE_LED,
       KEY_PLUGIN = KEY_LIVE_LED + RING_LEDS_MAX, KEY_MWW_DEPRECATED,
       /* a phone's calls over Bluetooth (hfp.h) */
       KEY_PHONE_STATE, KEY_PHONE_CALLER, KEY_PHONE_DEVICE, KEY_PHONE_ANSWER, KEY_PHONE_END, KEY_PHONE_HERE, KEY_PHONE_SERVICE,
       KEY_PHONE_WAITING, KEY_PHONE_SWITCH,
       KEY_ULTRASOUND_MOTION, KEY_ULTRASOUND_RANGE, KEY_ULTRASOUND_SENS,
       KEY_WIFI_SIGNAL, KEY_AMBIENT_TEMP, KEY_AUDIO_JACK, KEY_BT_LEAVE,
       /* the clock display (display.h): the entities of its settings, and the action that puts text on it */
       KEY_CLOCK_ON, KEY_CLOCK_LEVEL, KEY_CLOCK_MODE, KEY_CLOCK_TIMERS, KEY_CLOCK_AUTO, KEY_CLOCK_12H,
       KEY_CLOCK_SHOW };
enum { MP_KEY = 1, MP_IDLE = 1, MP_PLAYING = 2, MP_PAUSED = 3, MP_CMD_PLAY = 0, MP_CMD_PAUSE = 1, MP_CMD_STOP = 2, MP_CMD_MUTE = 3, MP_CMD_UNMUTE = 4 };
/* A music plugin is listed (plugin.h plugin_has_music, docs/plugins.md 4.7): the media player offers pause and play
 * besides, for what the plugin plays; without one the features stay what they were */
enum { MP_FEATURES_MUSIC = 1 | 16384 };
/* plugins' entities and actions (plugin.c ha_key): a range of their own above every key of hassmic's */
#define PLUGIN_KEY(k) ((k) >= 0x40000000u)
enum { SVC_BOOL = 0, SVC_INT = 1, SVC_STRING = 3 };
#define MEDIA_RATE 48000        /* what we ask Home Assistant to transcode announcements and media to: WAV mono s16 */

/* Several API clients at a time, like ESPHome firmware: Home Assistant plus e.g. a debugging client.  Replies go to the
 * client that asked, state changes to every client that subscribed to states, voice assistant traffic to the one
 * client that subscribed to the voice assistant (first come, first served - also like the firmware). */
#define MAX_CLIENTS 4
/* lock held.  enc: Noise frames (tx is used under the lock, rx by the client's reader only); keyed: with the device key;
 * actions: runs Home Assistant actions for us; plain_key: sent the key over plaintext, refused (key_refused); out: what
 * goes to it (below) */
struct outq;
static struct {
    int fd, closing, va_dirty, states, enc, keyed, ble, ble_free, ble_user, actions, ha_states, plain_key;
    struct noise_cs tx, rx;
    struct outq *out;
} clients[MAX_CLIENTS] = { { .fd = -1 }, { .fd = -1 }, { .fd = -1 }, { .fd = -1 } };
static int va_fd = -1;                  /* lock held: voice assistant subscriber */
static unsigned va_sub_gen;             /* lock held: generation of the voice subscription */
static int va_wake_audio;               /* lock held: it subscribed with WAKE_WORD_AUDIO */
static __thread int reply_fd = -1;      /* the client whose request this thread is handling */
/* Lock held. A cancelled run must end before the next start. */
static enum { CANCEL_NONE, CANCEL_WAITING, CANCEL_RESTARTING, CANCEL_YIELDED } cancelled;
static int cancelled_wake;              /* the cancelled run had not heard a remote wake word */
static int cancel_drain;
static long long cancel_drain_ms;       /* drain started by an incoming event, or 0 to time the outgoing abort */
static void clear_cancelled(void)
{
    cancelled = CANCEL_NONE; cancelled_wake = 0;
    cancel_drain = 0; cancel_drain_ms = 0;
}
static int run_active;                  /* lock held: Home Assistant still owes an end for this run */
static int run_progress;                /* lock held: pipeline events arrived while a start acknowledgement was pending */
/* Lock held. VA_RESPONSE has no request ID, so only one start can await a response. */
static int start_in_flight, start_queued, start_queued_end;
#define START_ACK_TIMEOUT_MS 5000
#define START_AUDIO_MAX (256 * 1024)
static unsigned char start_buf[160];
static struct pb queued_start;
static unsigned char *queued_audio;
static size_t queued_audio_len, queued_audio_cap;
static int turn_open;                   /* lock held: an Assist request, including the time after a streamed reply plays */
/* An early fetch can fail while HA renders the reply. Only TTS_END may retry it, once. */
static enum { TTS_NONE, TTS_STREAM, TTS_RETRY, TTS_FINAL } tts_expected;   /* lock held, per run */
/* Lock held. A passive wake run can coexist with the previous Assist turn's playback. */
static unsigned turn_gen = 1, media_reply_gen, tts_failed_gen;
static int media_reply_failed;          /* lock held: this reply failed even if its decoded audio played */
static int error_ended;                 /* lock held: an ERROR outside a reply finished the run, and with -w remote (or a
                                         * follow-up) the next is open already: its RUN_END is not that one's to end.  Until
                                         * PR #195 it was: the new run was stopped and asked for again, two starts each time */
static int stt_run;                     /* lock held: the run asked for starts at STT (local wake word, a follow-up): the
                                         * request begins at its RUN_START, not at a WAKE_WORD_END it never gets */
static int tts_url_refused;            /* an invalid address is distinct from a turn without speech output */
static char tts_url[HTTP_URL_MAX];      /* lock held: reply URL of the running pipeline (known from RUN_START with streaming TTS) */
static int announcing, media_playing;   /* lock held */
static int announce_fd = -1;            /* lock held: connection that requested the announcement */
static int announce_ok;                 /* lock held: the media itself reached the playback queue */
static int announce_conv;               /* lock held: this announcement scheduled the follow-up */
static int deferred_announce_conv;      /* lock held: the announcement played, but Assist still holds the turn */
static int turn_conv;                   /* lock held: the Assist turn scheduled a follow-up */
static void announce_done(void);
static void home_subscribe(int c);                   /* zone.home: Home Assistant's home location (below) */
static void home_state(const char *attr, const char *v);
static atomic_int media_busy;
static struct media_job *media_cur;    /* lock held: the job holding media_busy, for cancel() */
static int reply_retiring;              /* lock held: the previous reply is flushing through its Q_STOP */
static struct pending_reply {
    int active, resp_fd;
    char url[HTTP_URL_MAX];
    unsigned gen;
} pending_reply;                       /* lock held: the next reply may wait for that Q_STOP */
int esphome_media_busy(void) { return atomic_load(&media_busy) || pending_reply.active; }
static int voice_busy(void) { return turn_open || esphome_media_busy(); }

/* ---------------------------------------------------------------- framing (the messages' protobuf: pb.h) */

static int client_of(int fd)            /* lock held */
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (fd >= 0 && clients[i].fd == fd) return i;
    return -1;
}

/* Each client's own writer (issue #358).  Every message was written where it was made, under core_lock, with the
 * socket's SO_SNDTIMEO (5 s, main.c) the only bound: a link whose peer took nothing (Wi-Fi gone for seconds) held the
 * lock 5 s a write, and with it the capture (the mic's audio lost: "a block took 10003 ms"), the other clients, and
 * Home Assistant's new link, whose setup requests timed out; one that times out is VoiceAssistantConfigurationResponse,
 * and Home Assistant 2026.12 then adds no satellite on that link until it drops: the wake word ran nothing.  Now a
 * message is framed (and encrypted: Noise's nonces are the queue's order) under core_lock into the client's queue, and
 * its own thread sends it without waiting under any lock. A link that takes nothing for OUT_STALL_S or lets OUT_MAX
 * pile up is shut down. mu is a leaf: taken under core_lock or alone, never while waiting for the socket. */
#define OUT_MAX (1 << 20)               /* 32 s of the voice assistant's audio (16 kHz s16); a wake word's replay is 5 s */
#define OUT_STALL_S 15                  /* the writer's poll deadline: blocking nobody now, a link
                                         * rides out the reporter's Wi-Fi stalls (10 s) rather than Home Assistant
                                         * setting it up anew over the same weak Wi-Fi */
#define OUT_KEEP (64 << 10)             /* the buffer's size once it emptied again */
#define OUT_DRAIN_MS 2000               /* what a link that ends still gets to send: a DisconnectResponse, a refusal */
enum out_kind { OUT_START, OUT_ABORT, OUT_VOICE, OUT_OTHER };
struct outq {
    pthread_mutex_t mu; pthread_cond_t cv, ended;       /* cv: the writer waits; ended: out_close waits (monotonic) */
    unsigned char *buf; size_t head, tail, cap;         /* mu: the bytes [head, tail) wait */
    uint64_t queued, written, voice_end;                /* stream offsets, independent of buffer compaction */
    struct { uint64_t end; long long sent_ms; } control[OUT_VOICE];  /* latest start and abort */
    int fd, closing, dead, done; long long close_at;    /* mu */
    pthread_t thr;
};

static long long now_ms(void);

static int out_wait_writable(int fd, long long deadline)
{
    struct pollfd p = { .fd = fd, .events = POLLOUT };
    for (;;) {
        long long wait = deadline - now_ms();
        if (wait <= 0) return 0;
        int ready = poll(&p, 1, (int)wait);
        if (ready >= 0 || errno != EINTR) return ready;
    }
}

static void *out_thread(void *arg)
{
    struct outq *q = arg;
    long long stall_at = 0;
    for (;;) {
        pthread_mutex_lock(&q->mu);
        while (!q->dead && !q->closing && q->head == q->tail) pthread_cond_wait(&q->cv, &q->mu);
        size_t k = q->dead || (q->closing && now_ms() >= q->close_at) ? 0 : q->tail - q->head;
        if (!k) { pthread_mutex_unlock(&q->mu); break; }
        if (k > (32 << 10)) k = 32 << 10;
        /* Time the response as soon as the control frame is written, even if later audio stalls. */
        for (int i = 0; i < OUT_VOICE; i++) {
            uint64_t end = q->control[i].end;
            if (end > q->written && end - q->written < k) k = (size_t)(end - q->written);
        }
        /* Keep the stream offset and the socket's pending byte count in sync, even on a partial send. */
        ssize_t sent = send(q->fd, q->buf + q->head, k, MSG_DONTWAIT);
        int e = errno;
        if (sent > 0) {
            q->written += (size_t)sent;
            q->head += (size_t)sent;
            stall_at = 0;
            for (int i = 0; i < OUT_VOICE; i++)
                if (q->control[i].end && !q->control[i].sent_ms && q->control[i].end <= q->written)
                    q->control[i].sent_ms = now_ms();
            if (q->head == q->tail) {
                q->head = q->tail = 0;
                if (q->cap > OUT_KEEP) { unsigned char *nb = realloc(q->buf, OUT_KEEP); if (nb) { q->buf = nb; q->cap = OUT_KEEP; } }
            }
        }
        pthread_mutex_unlock(&q->mu);
        if (sent > 0 || (sent < 0 && e == EINTR)) continue;
        int timed_out = 0;
        if (sent < 0 && (e == EAGAIN || e == EWOULDBLOCK)) {
            if (!stall_at) stall_at = now_ms() + 1000 * OUT_STALL_S;
            int ready = out_wait_writable(q->fd, stall_at);
            if (ready > 0) continue;
            timed_out = ready == 0;
        }
        pthread_mutex_lock(&q->mu); int was = q->dead; q->dead = 1; pthread_mutex_unlock(&q->mu);
        if (!was && timed_out) fprintf(stderr, "esphome: a client took nothing for %d s, link closed\n", OUT_STALL_S);
        shutdown(q->fd, SHUT_RDWR);                    /* its reader cleans up */
        break;
    }
    pthread_mutex_lock(&q->mu); q->done = 1; pthread_cond_signal(&q->ended); pthread_mutex_unlock(&q->mu);
    return NULL;
}

static struct outq *out_open(int fd)
{
    struct outq *q = calloc(1, sizeof *q);
    if (!q) return NULL;
    q->fd = fd; pthread_mutex_init(&q->mu, NULL); pthread_cond_init(&q->cv, NULL);
    { pthread_condattr_t ca; pthread_condattr_init(&ca); pthread_condattr_setclock(&ca, CLOCK_MONOTONIC); pthread_cond_init(&q->ended, &ca); pthread_condattr_destroy(&ca); }
    if (pthread_create(&q->thr, NULL, out_thread, q)) { pthread_mutex_destroy(&q->mu); pthread_cond_destroy(&q->cv); pthread_cond_destroy(&q->ended); free(q); return NULL; }
    return q;
}

/* No lock held. Give the writer OUT_DRAIN_MS for its remaining messages, then shut down the socket to wake its poll. */
static void out_close(struct outq *q)
{
    pthread_mutex_lock(&q->mu);
    q->closing = 1; q->close_at = now_ms() + OUT_DRAIN_MS; pthread_cond_signal(&q->cv);
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += OUT_DRAIN_MS / 1000; t.tv_nsec += OUT_DRAIN_MS % 1000 * 1000000L;
    if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
    while (!q->done && pthread_cond_timedwait(&q->ended, &q->mu, &t) != ETIMEDOUT) ;
    if (!q->done) shutdown(q->fd, SHUT_RDWR);
    pthread_mutex_unlock(&q->mu);
    pthread_join(q->thr, NULL);
    pthread_mutex_destroy(&q->mu); pthread_cond_destroy(&q->cv); pthread_cond_destroy(&q->ended); free(q->buf); free(q);
}

/* Header and message into the queue, whole or not at all: a message left out would break the stream (Noise's nonces,
 * protobuf framing), so a queue that cannot take one closes the link.  Never waits */
static int out_put(struct outq *q, const void *h, size_t hn, const void *d, size_t dn, enum out_kind kind)
{
    size_t n = hn + dn, used; int was, dead;
    pthread_mutex_lock(&q->mu);
    was = dead = q->dead; used = q->tail - q->head;
    if (!dead && used + n > OUT_MAX) dead = 2;
    if (!dead && q->tail + n > q->cap && q->head) { memmove(q->buf, q->buf + q->head, used); q->head = 0; q->tail = used; }
    if (!dead && q->tail + n > q->cap) {
        size_t cap = q->cap ? q->cap : OUT_KEEP;
        while (cap < q->tail + n) cap *= 2;
        if (cap > OUT_MAX) cap = OUT_MAX;               /* tail + n <= OUT_MAX: used + n is, and tail == used here */
        unsigned char *nb = realloc(q->buf, cap);
        if (nb) { q->buf = nb; q->cap = cap; } else dead = 3;
    }
    if (!dead) {
        memcpy(q->buf + q->tail, h, hn);
        if (dn) memcpy(q->buf + q->tail + hn, d, dn);
        q->tail += n; q->queued += n;
        if (kind != OUT_OTHER) q->voice_end = q->queued;
        if (kind < OUT_VOICE) {
            q->control[kind].end = q->queued;
            q->control[kind].sent_ms = 0;
        }
        pthread_cond_signal(&q->cv);
    }
    q->dead = dead;
    pthread_mutex_unlock(&q->mu);
    if (dead && !was) {
        fprintf(stderr, "esphome: %s, link closed\n", dead == 2 ? "a client takes too little (1 MB waits for it)" : "out of memory for a client's messages");
        shutdown(q->fd, SHUT_RDWR);                     /* its reader cleans up */
    }
    return dead ? -1 : 0;
}

/* Noise frame: 0x01, big-endian length, then a handshake message or ciphertext */
static int write_frame(struct outq *q, const void *data, size_t len, enum out_kind kind)
{
    unsigned char h[3] = { 1, len >> 8, len & 0xff };
    return len > 0xffff ? -1 : out_put(q, h, 3, data, len, kind);
}

/* lock held */
static void send_to(int fd, unsigned type, const struct pb *b)
{
    unsigned char h[12]; struct pb hb = { h, 0, sizeof h, 0 }; size_t n = b ? b->n : 0; int c = client_of(fd);
    if (c < 0 || !clients[c].out || clients[c].closing) return;
    if (b && b->over) { fprintf(stderr, "esphome: message %u did not fit its buffer (%zu bytes), not sent\n", type, b->cap); return; }
    enum out_kind kind = type == VA_REQUEST ? (b ? OUT_START : OUT_ABORT) : type == VA_AUDIO ? OUT_VOICE : OUT_OTHER;
    if (clients[c].enc) {                               /* inside: big-endian type and length, then the message */
        static unsigned char pt[4 + 8192], ct[sizeof pt + NOISE_TAG];
        if (4 + n > sizeof pt) { fprintf(stderr, "esphome: message %u too long (%zu)\n", type, n); return; }
        pt[0] = type >> 8; pt[1] = type; pt[2] = n >> 8; pt[3] = n;
        if (n) memcpy(pt + 4, b->p, n);
        write_frame(clients[c].out, ct, noise_encrypt(&clients[c].tx, pt, 4 + n, ct), kind);
    } else {
        pb_raw(&hb, "", 1); pb_varint(&hb, n); pb_varint(&hb, type);
        out_put(clients[c].out, h, hb.n, n ? b->p : NULL, n, kind);
    }
}

static void send_msg(unsigned type, const struct pb *b) { send_to(reply_fd, type, b); }          /* answer to a request */
static void send_va(unsigned type, const struct pb *b) { send_to(va_fd, type, b); }              /* voice assistant traffic */
static void send_state(unsigned type, const struct pb *b)                                        /* entity state: all subscribers */
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].states) send_to(clients[i].fd, type, b);
}

#define PB(name, size) unsigned char name##_buf[size]; struct pb name = { name##_buf, 0, size, 0 }

/* ---------------------------------------------------------------- identity */

static const char *node_name(void) { return core_node_name(); }     /* ESPHome device names are host names */

static const char *mac(void)
{
    static char m[24] = "02:00:00:00:00:01";
    FILE *f = fopen("/sys/class/net/wlan0/address", "r");
    if (f) { if (fscanf(f, "%17s", m) == 1) for (char *c = m; *c; c++) *c = toupper((unsigned char)*c); fclose(f); }
    return m;
}

static const char *mac_plain(void)      /* "aabbccddeeff": mDNS and the Noise server hello */
{
    static char m[24]; size_t j = 0;
    for (const char *c = mac(); *c && j < sizeof m - 1; c++) if (*c != ':') m[j++] = tolower((unsigned char)*c);
    m[j] = 0;
    return m;
}

/* ---------------------------------------------------------------- encryption key (see top) */

#define NOISE_NAME "Noise_NNpsk0_25519_ChaChaPoly_SHA256"
static uint8_t api_key[32]; static int have_key, key_read;      /* lock held; key_read: the file was looked at */

static const char *key_path(void)
{
    static char p[256]; const char *d = getenv("HASSMIC_STATE");
    snprintf(p, sizeof p, "%s/api_key", d ? d : "/data/local/hassmic/state");
    return p;
}

static void key_load(void)
{
    char t[128] = ""; FILE *f = fopen(key_path(), "r");
    have_key = 0; key_read = 1;
    if (!f) return;
    if (fgets(t, sizeof t, f) && b64_decode(t, strcspn(t, "\r\n"), api_key, sizeof api_key) == 32) have_key = 1;
    else fprintf(stderr, "encryption: %s is not a key, ignored\n", key_path());
    fclose(f);
}

static void print_mdns_to(FILE *f)
{
    char ss[512] = "";
    if (core_sendspin_port) sendspin_mdns(core_sendspin_port, ss, sizeof ss);
    fprintf(f, "<?xml version=\"1.0\" standalone='no'?>\n<!DOCTYPE service-group SYSTEM \"avahi-service.dtd\">\n"
            "<service-group>\n  <name>%s</name>\n  <service><type>_esphomelib._tcp</type><port>%d</port>\n"
            "    <txt-record>mac=%s</txt-record><txt-record>friendly_name=%s</txt-record><txt-record>version=" ESPHOME_VERSION "</txt-record>\n"
            "    <txt-record>platform=hassmic</txt-record><txt-record>network=wifi</txt-record>\n"
            /* with a key Home Assistant asks for it when the device is added; without, it adds the device and sets one */
            "    <txt-record>%s=" NOISE_NAME "</txt-record>\n  </service>\n%s%s</service-group>\n",
            node_name(), core_port, mac_plain(), core_name, have_key ? "api_encryption" : "api_encryption_supported", ss,
            radio_mdns_service());     /* the Zigbee coordinator, where it runs: ZHA discovers it (radio.c) */
}

static void print_mdns(void) { key_load(); print_mdns_to(stdout); }

#define MDNS_FILE "/data/misc/avahi/services/hassmic.service"
/* The service file main.sh wrote at boot names the encryption state: rewrite it when that changes, or whether the
 * Zigbee coordinator's port is open (avahi notices).  -1: it could not be written */
static int mdns_refresh(void)
{
    const char *path = getenv("HASSMIC_MDNS_FILE"); struct statefile s;
    if (!path) path = MDNS_FILE;
    if (access(path, F_OK)) return 0;
    if (statefile_open(&s, path, 0644)) { fprintf(stderr, "encryption: cannot update %s\n", path); return -1; }
    fchmod(fileno(s.f), 0644);                      /* avahi reads it: past hassmic's umask */
    print_mdns_to(s.f);
    if (statefile_commit(&s)) { fprintf(stderr, "encryption: cannot update %s\n", path); return -1; }
    return 0;
}

/* no lock held (radio.c's thread): see core.h */
int esphome_mdns_check(void)
{
    const char *path = getenv("HASSMIC_MDNS_FILE"); char b[4096];
    int fd = open(path ? path : MDNS_FILE, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return 0;                           /* none yet (boot): root writes it */
    ssize_t n = read(fd, b, sizeof b - 1); close(fd);
    if (n <= 0) return 0;                           /* being written */
    b[n] = 0;
    if (!strstr(b, "_zigbee-coordinator._tcp") == !*radio_mdns_service()) return 0;
    /* before the first client nobody has read the key yet, and the file would say the Echo has none */
    pthread_mutex_lock(&core_lock); if (!key_read) key_load(); int k = have_key; pthread_mutex_unlock(&core_lock);
    /* written without the lock (the flash): a key set or cleared meanwhile wrote the file too, and ours may have landed
     * over it with the state of before */
    for (;;) {
        int rc = mdns_refresh(), was = k;
        pthread_mutex_lock(&core_lock); k = have_key; pthread_mutex_unlock(&core_lock);
        if (rc || k == was) return rc;
    }
}

/* lock held.  k: base64 as Home Assistant sends it; empty clears.  Returns 1 on success. */
static int key_set(const unsigned char *k, size_t len)
{
    uint8_t raw[32]; struct statefile s;
    if (!len) {
        if (unlink(key_path()) && errno != ENOENT) { fprintf(stderr, "encryption: cannot remove %s\n", key_path()); return 0; }
        memset(api_key, 0, sizeof api_key); have_key = 0; fprintf(stderr, "encryption: key cleared, plaintext connections accepted again\n");
        mdns_refresh(); return 1;
    }
    char t[64]; if (len >= sizeof t) return 0;
    memcpy(t, k, len); t[len] = 0;
    if (b64_decode(t, len, raw, sizeof raw) != 32) { fprintf(stderr, "encryption: rejected a key that is not 32 bytes\n"); return 0; }
    if (statefile_open(&s, key_path(), 0600)) { fprintf(stderr, "encryption: cannot write %s.tmp\n", key_path()); return 0; }
    fprintf(s.f, "%s\n", t);
    if (statefile_commit(&s)) { fprintf(stderr, "encryption: cannot write %s\n", key_path()); return 0; }
    memcpy(api_key, raw, 32); have_key = 1;
    fprintf(stderr, "encryption: key set, only encrypted connections with it from now on\n");
    mdns_refresh();
    return 1;
}

/* ---------------------------------------------------------------- settings entities
 * Kept in a small file so they survive restarts.  "Mic level" is the speech level the Echo's own gain aims at
 * (micgain.h).  It replaced noise suppression, auto gain and mic volume multiplier (2026-09-29): Home Assistant ignores
 * the audio settings of an ESPHome VoiceAssistantRequest, so they never did anything.  "Noise reduction" puts RNNoise
 * ahead of that gain (micdenoise.h), taking the noise down by up to 6, 9 or 12 dB; it sits in the settings file's first
 * field, which held the old noise suppression level. */

static int have_light;                  /* a light sensor answered at start: illuminance is listed, with the feature */
static int have_auto;                   /* and something follows it (core_led_has_auto): auto brightness too */

/* Home Assistant takes no state over 255 characters, whatever the integration (MAX_LENGTH_STATE_STATE: a longer one
 * turns unknown), and a reply from an LLM agent is often longer: cut on a character, with an ellipsis.  Characters,
 * not bytes ("für" is 3).  pbf_str may have cut the text inside one; what is left of it is dropped, so the state stays
 * UTF-8 (aioesphomeapi fails to decode the message otherwise). */
#define STATE_CHARS 255
static void state_text(char *out, size_t cap, const char *s)
{
    size_t i = 0, cut = 0; int chars = 0;
    while (s[i]) {
        unsigned char c = (unsigned char)s[i]; size_t n = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
        if (!n) break;
        for (size_t k = 1; k < n; k++) if (((unsigned char)s[i + k] & 0xc0) != 0x80) n = 0;
        if (!n) break;
        if (++chars == STATE_CHARS) cut = i;                    /* room for the ellipsis */
        if (chars > STATE_CHARS) { i = cut; break; }
        i += n;
    }
    while (i && s[i - 1] == ' ') i--;                           /* a cut between words */
    if (i > cap - 4) i = 0;                                     /* never: cap holds STATE_CHARS of 4 bytes */
    memcpy(out, s, i); strcpy(out + i, chars > STATE_CHARS ? "\xe2\x80\xa6" : "");     /* … */
}
/* what the text sensors say (lock held); set only while they are listed, so a switch on shows nothing from before */
static char last_heard[STATE_CHARS * 4 + 4], last_reply[STATE_CHARS * 4 + 4];

/* GetTimeResponse's ParsedTimezone (field 3; api.proto, ESPHome 2026.9): offsets and rule times sint32 (zigzag), the
 * rest uint32.  1 if it came whole: present (track_presence) and empty is UTC without summer time */
static uint32_t pb_unzig(uint64_t v) { uint32_t u = (uint32_t)v; return u >> 1 ^ (uint32_t)-(int32_t)(u & 1); }   /* sint32: its low 32 bits, as protobuf */
static int parsed_dst(const struct pbf *m, struct tz_dst *d)
{
    const unsigned char *p = m->data, *end = p + m->len; struct pbf f;
    memset(d, 0, sizeof *d);
    while (p < end) {
        if (!pb_next(&p, end, &f)) return 0;
        if (f.wire != 0) continue;
        switch (f.field) {
        case 1: d->time = (int32_t)pb_unzig(f.v); break;
        case 2: d->day = (uint32_t)f.v; break;
        case 3: d->type = (uint32_t)f.v; break;
        case 4: d->month = (uint32_t)f.v; break;
        case 5: d->week = (uint32_t)f.v; break;
        case 6: d->wday = (uint32_t)f.v; break;
        }
    }
    return 1;
}
static int parsed_tz(const struct pbf *m, struct tz_rule *r)
{
    const unsigned char *p = m->data, *end = p + m->len; struct pbf f;
    memset(r, 0, sizeof *r);
    while (p < end) {
        if (!pb_next(&p, end, &f)) return 0;
        if (f.field == 1 && f.wire == 0) r->std = (int32_t)pb_unzig(f.v);
        else if (f.field == 2 && f.wire == 0) r->dst = (int32_t)pb_unzig(f.v);
        else if ((f.field == 3 || f.field == 4) && f.wire == 2 && !parsed_dst(&f, f.field == 3 ? &r->start : &r->end)) return 0;
    }
    return 1;
}

/* Home Assistant's time as an offset to now_ms (GET_TIME_RESP): "Next timer" is a time of day, and the Echo's own clock
 * is wrong until root has set it from that answer (clock.c), then jumps, or never set where the link has no key (the
 * clock takes keyed answers only; a timer's end goes back to the Home Assistant that said the time, so any link's
 * answer does for it).  Before any answer: the Echo's clock */
static long long ha_wall_off;
static int ha_wall_set;
static long long now_ms(void);
static int ha_time(uint32_t epoch)      /* lock held: 1 when "Next timer" moves with it */
{
    long long off = epoch * 1000LL - now_ms();
    /* whole seconds, read at another moment each time: a second either way is no news, and sent it would fire every
     * automation on "Next timer" again (subscribe, every 6 h) */
    if (ha_wall_set && llabs(off - ha_wall_off) < 2000) return 0;
    ha_wall_off = off; ha_wall_set = 1;
    return 1;
}
static void timer_end_text(char *out, size_t cap, long long left_ms)    /* lock held: "2026-11-04T10:15:30+00:00" */
{
    long long wall;
    if (ha_wall_set) wall = now_ms() + ha_wall_off;
    else { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); wall = (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
    time_t s = (time_t)((wall + left_ms + 500) / 1000); struct tm tm;
    gmtime_r(&s, &tm);
    strftime(out, cap, "%Y-%m-%dT%H:%M:%S+00:00", &tm);
}

/* Home Assistant's select "Wake sound", by core_wake_sound's value (settings.c's are off, on, auto) */
static const char *const wake_sound_names[3] = { "Off", "On", "Automatic" };
static int listed(int key);
/* what the clock face shows, in settings.c clock_face_values' order, named as the settings page does (web/app.js) */
static const char *const clock_face_names[] = { "Time", "Time and temperature" };

static void send_setting(int key)       /* lock held */
{
    if (!listed(key)) return;
    PB(b, 48);
    pb_fixed32(&b, 1, key);
    switch (key) {
    case KEY_MIC_LEVEL: pb_float(&b, 2, settings_mic_level()); send_state(NUMBER_STATE, &b); break;
    case KEY_MUTE:  pb_uint(&b, 2, core_muted()); send_state(SWITCH_STATE, &b); break;
    case KEY_WAKE_SOUND: pb_str(&b, 2, wake_sound_names[core_wake_sound(-1)]); send_state(SELECT_STATE, &b); break;
    case KEY_BT_PAIRING: if (ble_present()) { pb_uint(&b, 2, a2dp_pairing()); send_state(SWITCH_STATE, &b); } break;
    case KEY_BT_ANNOUNCE: if (ble_present()) { pb_uint(&b, 2, core_bt_announce(-1)); send_state(SWITCH_STATE, &b); } break;
    case KEY_DND:   pb_uint(&b, 2, core_dnd(-1)); send_state(SWITCH_STATE, &b); break;
    case KEY_DENOISE: pb_str(&b, 2, denoise_names[core_mic_denoise(-1)]); send_state(SELECT_STATE, &b); break;
    case KEY_BT_LANG: if (ble_present()) { pb_str(&b, 2, settings_bt_lang()->name); send_state(SELECT_STATE, &b); } break;
    case KEY_EQ_BASS: case KEY_EQ_MID: case KEY_EQ_TREBLE: pb_float(&b, 2, core_eq(key - KEY_EQ_BASS)); send_state(NUMBER_STATE, &b); break;
    case KEY_ARB_JOIN: if (arb_running()) { pb_uint(&b, 2, arb_arbitrate(-1)); send_state(SWITCH_STATE, &b); } break;
    case KEY_ARB_PEERS: if (arb_running()) { pb_float(&b, 2, arb_peers()); send_state(SENSOR_STATE, &b); } break;
    case KEY_SS_UNPAIRED: if (core_sendspin_port) { pb_uint(&b, 2, sendspin_unpaired(-1)); send_state(SWITCH_STATE, &b); } break;
    case KEY_ADB_WIFI: pb_uint(&b, 2, adbwifi_open()); send_state(SWITCH_STATE, &b); break;
    case KEY_SOUND_DETECTION: pb_uint(&b, 2, core_sound(-1)); send_state(SWITCH_STATE, &b); break;
    case KEY_WIFI_MOTION_ON: if (wifimotion_present()) { pb_uint(&b, 2, wifimotion_enable(-1)); send_state(SWITCH_STATE, &b); } break;
    case KEY_WIFI_MOTION_SENS: if (wifimotion_present()) { pb_float(&b, 2, wifimotion_sensitivity(-1)); send_state(NUMBER_STATE, &b); } break;
    case KEY_WHISPERED:                 /* unknown until a request has been scored */
        { int w = core_whispered(); if (w != -2) { pb_uint(&b, 2, w == 1); pb_uint(&b, 3, w < 0); send_state(BINARY_SENSOR_STATE, &b); } }
        break;
    case KEY_WAKE_ENGINE: pb_uint(&b, 2, core_wake_problem_held(NULL, 0) != 0); send_state(BINARY_SENSOR_STATE, &b); break;
    case KEY_MWW_DEPRECATED: pb_uint(&b, 2, 1); send_state(BINARY_SENSOR_STATE, &b); break;
    case KEY_WIFI_MOTION:               /* unknown while switched off */
        if (wifimotion_present()) { int m = wifimotion_motion(); pb_uint(&b, 2, m > 0); pb_uint(&b, 3, m < 0); send_state(BINARY_SENSOR_STATE, &b); }
        break;
    case KEY_WIFI_SIGNAL:               /* unknown while switched off, before the first reading and without one */
        if (wifirssi_present()) { int r = wifirssi_dbm(); pb_float(&b, 2, r == WIFIRSSI_UNKNOWN ? 0.0f : (float)r); pb_uint(&b, 3, r == WIFIRSSI_UNKNOWN); send_state(SENSOR_STATE, &b); }
        break;
    case KEY_ULTRASOUND_MOTION:         /* unknown while switched off or detached */
        if (ultrasound_present()) { int m = ultrasound_motion(); pb_uint(&b, 2, m > 0); pb_uint(&b, 3, m < 0); send_state(BINARY_SENSOR_STATE, &b); }
        break;
    case KEY_ULTRASOUND_RANGE:
        if (ultrasound_present()) { pb_str(&b, 2, ultrasound_level_names[ultrasound_range(-1)]); send_state(SELECT_STATE, &b); }
        break;
    case KEY_ULTRASOUND_SENS:
        if (ultrasound_present()) { pb_str(&b, 2, ultrasound_level_names[ultrasound_sensitivity(-1)]); send_state(SELECT_STATE, &b); }
        break;
    case KEY_AMBIENT_TEMP:              /* unknown while switched off or before first reading */
        if (ambtemp_present()) { float c = ambtemp_celsius(); pb_float(&b, 2, isnan(c) ? 0.0f : c); pb_uint(&b, 3, isnan(c)); send_state(SENSOR_STATE, &b); }
        break;
    case KEY_AUDIO_JACK:                /* unknown while switched off, before the first look and without the device */
        if (jack_present()) { int j = jack_state(); pb_uint(&b, 2, j > 0); pb_uint(&b, 3, j < 0); send_state(BINARY_SENSOR_STATE, &b); }
        break;
    case KEY_TIMER_RINGING: pb_uint(&b, 2, core_timers_ringing(NULL, 0) > 0); send_state(BINARY_SENSOR_STATE, &b); break;
    case KEY_TIMER_NAMES: { PB(t, 320); char names[288]; core_timers_ringing(names, sizeof names);
        pb_fixed32(&t, 1, key); pb_str(&t, 2, names); send_state(TEXT_SENSOR_STATE, &t); } break;
    case KEY_NEXT_TIMER: case KEY_NEXT_TIMER_NAME: {    /* unknown while none runs (paused ones do not) */
        PB(t, 128); char tname[64], end[32] = ""; long long left; int on = core_timer_next(tname, sizeof tname, NULL, &left);
        if (on && key == KEY_NEXT_TIMER) timer_end_text(end, sizeof end, left);
        pb_fixed32(&t, 1, key); pb_str(&t, 2, !on ? "" : key == KEY_NEXT_TIMER ? end : tname); pb_uint(&t, 3, !on);
        send_state(TEXT_SENSOR_STATE, &t); } break;
    case KEY_NEXT_TIMER_LENGTH: { unsigned total = 0; int on = core_timer_next(NULL, 0, &total, NULL);
        pb_float(&b, 2, (float)total); pb_uint(&b, 3, !on); send_state(SENSOR_STATE, &b); } break;
    case KEY_PHONE_STATE: case KEY_PHONE_CALLER: case KEY_PHONE_DEVICE: { PB(t, 160); char caller[64], phone[80];
        int st = hfp_status(caller, sizeof caller, phone, sizeof phone);
        pb_fixed32(&t, 1, key); pb_str(&t, 2, key == KEY_PHONE_STATE ? hfp_states[st] : key == KEY_PHONE_CALLER ? caller : phone);
        send_state(TEXT_SENSOR_STATE, &t); } break;
    case KEY_PHONE_WAITING: { PB(t, 128); char who[64]; int sec = hfp_second(who, sizeof who);
        /* the second call's caller; "unknown" where the phone names none (a second call is there all the same) */
        pb_fixed32(&t, 1, key); pb_str(&t, 2, !sec ? "" : who[0] ? who : "unknown"); send_state(TEXT_SENSOR_STATE, &t); } break;
    case KEY_DROPIN_STATE: case KEY_DROPIN_PEER: { PB(t, 128); char peer[64]; int st = dropin_status(peer, sizeof peer);
        pb_fixed32(&t, 1, key); pb_str(&t, 2, key == KEY_DROPIN_STATE ? dropin_states[st] : peer); send_state(TEXT_SENSOR_STATE, &t); } break;
    case KEY_LAST_HEARD: case KEY_LAST_REPLY: { PB(t, sizeof last_heard + 16);
        pb_fixed32(&t, 1, key); pb_str(&t, 2, key == KEY_LAST_HEARD ? last_heard : last_reply); send_state(TEXT_SENSOR_STATE, &t); } break;
    case KEY_LIGHT: {                   /* its own buffer: the longer effect names ("Music beat spin") do not fit 48 */
        struct ring_light l; ring_light_get(&l); PB(t, 128);
        pb_fixed32(&t, 1, key);
        pb_uint(&t, 2, l.on); pb_float(&t, 3, l.brightness); pb_uint(&t, 11, COLOR_MODE_RGB); pb_float(&t, 10, l.color_brightness);
        pb_float(&t, 4, l.r); pb_float(&t, 5, l.g); pb_float(&t, 6, l.b); pb_str(&t, 9, ring_effects[l.effect]);
        send_state(LIGHT_STATE, &t);
    } break;
    case KEY_RING_FILL: { struct ring_light l; ring_light_get(&l); pb_float(&b, 2, l.fill); send_state(NUMBER_STATE, &b); } break;
    case KEY_LIVE_DESIGN: {             /* what of the library plays live; "None" otherwise (Home Assistant's own frames too) */
        PB(t, RD_NAME + 16); char nm[RD_NAME]; ringlive_playing(nm, sizeof nm);
        pb_fixed32(&t, 1, key); pb_str(&t, 2, nm[0] && strcmp(nm, "animation") ? nm : "None"); send_state(SELECT_STATE, &t); } break;
    case KEY_RING_ROTATION: pb_float(&b, 2, ring_rotation(-1)); send_state(NUMBER_STATE, &b); break;
    case KEY_LED_AUTO: if (have_auto) { pb_uint(&b, 2, core_led_auto(-1)); send_state(SWITCH_STATE, &b); } break;
    default:
        if (key >= KEY_LIVE_LED && key < KEY_LIVE_LED + RING_LEDS_MAX) {     /* each LED of the live ring as a light */
            struct live_led l; ringlive_led_get(key - KEY_LIVE_LED, &l);
            pb_uint(&b, 2, l.on); pb_float(&b, 3, l.brightness); pb_uint(&b, 11, COLOR_MODE_RGB); pb_float(&b, 10, 1);
            pb_float(&b, 4, l.r); pb_float(&b, 5, l.g); pb_float(&b, 6, l.b);
            send_state(LIGHT_STATE, &b);
        }
        break;
    case KEY_ASSIST_VOLUME: case KEY_SOUNDS_VOLUME: case KEY_TIMER_VOLUME: case KEY_CALL_VOLUME:     /* VOL_* order */
        pb_float(&b, 2, core_kind_volume(key - KEY_ASSIST_VOLUME, -1)); send_state(NUMBER_STATE, &b); break;
    case KEY_LED_BRIGHTNESS: { int v = core_led_brightness(-1); if (v >= 0) { pb_float(&b, 2, v); send_state(NUMBER_STATE, &b); } } break;
    case KEY_CLOCK_ON: pb_uint(&b, 2, display_on(-1)); send_state(SWITCH_STATE, &b); break;
    case KEY_CLOCK_LEVEL: pb_float(&b, 2, display_level(-1)); send_state(NUMBER_STATE, &b); break;
    case KEY_CLOCK_MODE: pb_str(&b, 2, clock_face_names[display_mode(-1)]); send_state(SELECT_STATE, &b); break;
    case KEY_CLOCK_TIMERS: pb_uint(&b, 2, display_timers(-1)); send_state(SWITCH_STATE, &b); break;
    case KEY_CLOCK_AUTO: pb_uint(&b, 2, display_auto(-1)); send_state(SWITCH_STATE, &b); break;
    case KEY_CLOCK_12H: pb_uint(&b, 2, display_12h(-1)); send_state(SWITCH_STATE, &b); break;
    case KEY_SCR_AUTO: pb_uint(&b, 2, settings_on("screen_brightness_auto")); send_state(SWITCH_STATE, &b); break;
    case KEY_SCR_LEVEL: case KEY_SCR_ADJUST:
        pb_float(&b, 2, settings_get(settings_find(key == KEY_SCR_LEVEL ? "screen_brightness" : "screen_brightness_adjust")));
        send_state(NUMBER_STATE, &b); break;
    case KEY_BT_OUT_SEARCH: if (ble_present()) { pb_uint(&b, 2, a2dp_out_searching()); send_state(SWITCH_STATE, &b); } break;
    case KEY_BT_OUT: if (ble_present()) { pb_uint(&b, 2, a2dp_out_enabled()); send_state(SWITCH_STATE, &b); } break;
    case KEY_BT_OUT_DELAY: if (ble_present()) { pb_float(&b, 2, a2dp_out_delay(-1)); send_state(NUMBER_STATE, &b); } break;
    case KEY_BT_OUT_STATUS:
        if (ble_present()) { PB(t, 160); char st[120]; a2dp_out_status(st, sizeof st); pb_fixed32(&t, 1, key); pb_str(&t, 2, st); send_state(TEXT_SENSOR_STATE, &t); }
        break;
    case KEY_UPDATE: {
        PB(u, 768); struct update_state us; update_get(&us);
        pb_fixed32(&u, 1, key); pb_uint(&u, 3, us.in_progress); pb_uint(&u, 4, us.in_progress); pb_float(&u, 5, us.progress);
        pb_str(&u, 6, us.current); pb_str(&u, 7, us.latest); pb_str(&u, 8, "hassmic"); pb_str(&u, 9, us.summary); pb_str(&u, 10, us.url);
        send_state(UPDATE_STATE, &u);
    } break;
    }
}

/* The Sendspin pairing token, so that it can be copied from Home Assistant into Music Assistant (older ones: from
 * Home Assistant 2026.11 and Music Assistant 2.10.9 on, send_sendspin_token pairs without it).  It is a secret of
 * sorts (whoever has it can pair a server with this player), so the entity is diagnostic and disabled by default, and
 * its state goes only to the subscriber that asked, over the keyed connection, as the token request does: disabled
 * in Home Assistant, the state is still sent, and before a key is set every plaintext client would read it.  A client
 * on the LAN could set a key itself then, but that takes the Echo from Home Assistant, which notices; reading the
 * token did not.  Without a key the entity has no state: Home Assistant sets one when it adopts the Echo. */
static void send_token_state(int c)     /* lock held */
{
    PB(b, 256); char tok[160];
    if (!core_sendspin_port || c < 0 || !clients[c].keyed) return;
    sendspin_pairing_token(tok, sizeof tok);
    pb_fixed32(&b, 1, KEY_SENDSPIN_TOKEN); pb_str(&b, 2, tok);
    send_msg(TEXT_SENSOR_STATE, &b);
}

/* The settings page as this client reached us (http://<address>:28931): diagnostic, enabled, so the address is on the
 * device page without a click.  The address is the one the subscriber connected to, sent to it only: a debugging
 * client over adb forward would otherwise show Home Assistant 127.0.0.1.  A new address drops every link over the old
 * one (netaddr.c), so the state at subscribe stays true. */
static void send_web_state(void)        /* lock held */
{
    PB(b, 64); struct sockaddr_in a; socklen_t n = sizeof a; char s[INET_ADDRSTRLEN], url[48];
    if (!core_web_port) return;
    if (getsockname(reply_fd, (struct sockaddr *)&a, &n) || a.sin_family != AF_INET || !inet_ntop(AF_INET, &a.sin_addr, s, sizeof s)) return;
    snprintf(url, sizeof url, "http://%s:%d", s, core_web_port);
    pb_fixed32(&b, 1, KEY_WEB_URL); pb_str(&b, 2, url);
    send_msg(TEXT_SENSOR_STATE, &b);
}

static void send_sensor(int key, float v)   /* lock held */
{
    PB(b, 32);
    if (isnan(v)) return;
    pb_fixed32(&b, 1, key); pb_float(&b, 2, v);
    send_state(SENSOR_STATE, &b);
}

/* ---------------------------------------------------------------- light sensor and LED brightness
 * Illuminance as stock reads it (core_lux) and the level the LED ring shows, which follows it while auto brightness is on
 * (core_led_brightness).  Polled every second, stock's rate once its engine has settled, and only while the
 * "Light sensor" feature is on: nothing else here uses the reading, and on the Show 8 each one is nine reads of the
 * driver.  What goes out is luxfilt.h's: the median of 5 s, then a change of 20 % (at least 2 lx), or any change after
 * 10 minutes.  A fixed LED level whenever it changes; an auto one at 2 steps off the last one sent, or after 5 minutes for
 * any change: the engine moves the ring once its average is half a step off, so in light near a step's edge (dusk) the
 * sensor's flicker took it 11, 12, 11, 12 every few seconds, all of it in HA's history (2026-10-11).  The ring does
 * the same under stock.  Both only with the "Light sensor" feature on (off by default): even damped, an auto level that
 * follows the room is an entry in HA's logbook every few minutes (forum, 2026-10-15).  Off, the level goes out when HA
 * subscribes and when it is set; auto brightness itself works the same. */
static float sent_lux = NAN; static int sent_level = -1; static long long sent_at, level_at;     /* lock held; now_ms / 1000 */
static float filtered_lux = NAN;        /* luxfilt.h's latest, for a new subscriber (lock held) */

static void *light_thread(void *arg)
{
    (void)arg;
    struct lux_filter filt = { .n = 0 };
    for (;;) {
        sleep(1);
        int report = settings_on("light_sensor");
        float lux = NAN; long long now = now_ms() / 1000;
        if (report) lux = lux_filter_put(&filt, core_lux());
        else filt.n = filt.at = 0;                      /* switched on again: no reading of before in the window */
        pthread_mutex_lock(&core_lock);
        filtered_lux = lux;
        int any = 0, level = core_led_brightness(-1);
        for (int i = 0; i < MAX_CLIENTS; i++) any |= clients[i].fd >= 0 && clients[i].states;
        if (any) {                                              /* a new subscriber gets them from send_light_states */
            if (report && lux_send(lux, sent_lux, (long)(now - sent_at))) {
                send_sensor(KEY_LUX, lux); sent_lux = lux; sent_at = now;
            }
            if (level >= 0 && level != sent_level
                && (!core_led_auto(-1) || (report && (abs(level - sent_level) >= 2 || now - level_at >= 300)))) {
                send_setting(KEY_LED_BRIGHTNESS); sent_level = level; level_at = now;
            }
        }
        pthread_mutex_unlock(&core_lock);
    }
    return NULL;
}

static void send_light_states(void)     /* lock held */
{
    if (listed(KEY_LUX)) {                  /* the filtered value once there is one, else a reading (just switched on) */
        sent_lux = isnan(filtered_lux) ? core_lux() : filtered_lux; sent_at = now_ms() / 1000;
        send_sensor(KEY_LUX, sent_lux);
    }
    sent_level = core_led_brightness(-1); level_at = now_ms() / 1000;
    send_setting(KEY_LED_AUTO); send_setting(KEY_LED_BRIGHTNESS); send_setting(KEY_LIGHT);
    send_setting(KEY_RING_FILL); send_setting(KEY_RING_ROTATION);
    for (int i = 0; i < RING_LEDS_MAX; i++) send_setting(KEY_LIVE_LED + i);
    send_setting(KEY_LIVE_DESIGN);
    send_setting(KEY_SCR_AUTO); send_setting(KEY_SCR_LEVEL); send_setting(KEY_SCR_ADJUST);
}

static void send_light_entities(void)
{
    /* Home Assistant's light on the ring (ring.h): a palette made beforehand, so the colour shows as the nearest of
     * it; the state says what was asked for.  With "Light ring live" on the Echo draws it itself (ringlive.h): the
     * exact colour, more effects, a fade, under the LEDs' own lights */
    if (listed(KEY_LIGHT)) { PB(b, 640); pb_str(&b, 1, "light_ring");     /* 17 effects with the live ring's */ pb_fixed32(&b, 2, KEY_LIGHT); pb_str(&b, 3, "Light ring");
      pb_uint(&b, 12, COLOR_MODE_RGB); pb_uint(&b, 5, 1); pb_uint(&b, 6, 1);
      for (int i = 0; i < ring_neffects; i++) if (ring_effect_listed(i)) pb_str(&b, 11, ring_effects[i]);
      pb_str(&b, 14, "mdi:circle-slice-8"); send_msg(LIST_LIGHT, &b); }
    /* Its fill (issue #57): a timer's or a washing machine's progress, a battery.  Kept over the light being off, as its
     * colour is.  The rotation is where the fill starts, in LEDs from where the volume's does: a setting (settings.c) */
    if (listed(KEY_RING_FILL)) { PB(b, 160); pb_str(&b, 1, "light_ring_fill"); pb_fixed32(&b, 2, KEY_RING_FILL); pb_str(&b, 3, "Light ring fill");
      pb_str(&b, 5, "mdi:circle-slice-5"); pb_float(&b, 6, 0); pb_float(&b, 7, 100); pb_float(&b, 8, 1);
      pb_str(&b, 11, "%"); pb_uint(&b, 12, 2); send_msg(LIST_NUMBER, &b); }
    if (listed(KEY_RING_ROTATION)) { PB(b, 160); pb_str(&b, 1, "light_ring_rotation"); pb_fixed32(&b, 2, KEY_RING_ROTATION);
      pb_str(&b, 3, "Light ring rotation"); pb_str(&b, 5, "mdi:rotate-right"); pb_float(&b, 6, 0); pb_float(&b, 7, ring_leds() - 1);
      pb_float(&b, 8, 1); pb_uint(&b, 10, 1); pb_str(&b, 11, "LEDs"); pb_uint(&b, 12, 1); send_msg(LIST_NUMBER, &b); }
    /* LED by LED: esphome.<node>_light_ring_leds with colors ["#ff0000", "", ...] from the fill's start on; the light's
     * own colour or effect from Home Assistant takes the ring back to one colour */
    if (listed(KEY_RING_LEDS)) { PB(b, 256); PB(a, 48); pb_str(&b, 1, "light_ring_leds"); pb_fixed32(&b, 2, KEY_RING_LEDS);
      pb_str(&a, 1, "colors"); pb_uint(&a, 2, 7); pb_msg(&b, 3, &a);
      pb_str(&b, 5, "The light ring LED by LED: \"#rrggbb\" each, \"\" for dark, from where its fill starts"); send_msg(LIST_SERVICE, &b); }
    /* The ring live (ringlive.h, feature "Light ring live"): a light per LED, counted from where the fill starts, and
     * actions for a whole frame, an animation, a design of the library by name, and stop; the library as a select */
    for (int i = 0; i < RING_LEDS_MAX; i++) if (listed(KEY_LIVE_LED + i)) {
        PB(b, 192); char id[32], nm[32];
        snprintf(id, sizeof id, "light_ring_led_%d", i + 1); snprintf(nm, sizeof nm, "Light ring LED %d", i + 1);
        pb_str(&b, 1, id); pb_fixed32(&b, 2, KEY_LIVE_LED + i); pb_str(&b, 3, nm);
        pb_uint(&b, 12, COLOR_MODE_RGB); pb_uint(&b, 5, 1); pb_uint(&b, 6, 1);
        pb_str(&b, 14, "mdi:led-on"); send_msg(LIST_LIGHT, &b);
    }
    if (listed(KEY_LIVE_FRAME)) {
        static const struct { const char *id; int key; const char *args[3]; int types[3]; const char *what; } svc[] = {
            { "light_ring_frame", KEY_LIVE_FRAME, { "colors", "brightness", "timeout" }, { 7, 1, 1 },
              "Every LED at once: \"#rrggbb\" each from where the fill starts (\"\" dark), brightness 0..255, timeout in s (0: stays)" },
            { "light_ring_animation", KEY_LIVE_ANIM, { "frames", "repeat", "brightness" }, { 7, 1, 1 },
              "Frames \"<ms>:RRGGBB,RRGGBB,...\" played on the Echo, repeat times (0: until stopped), brightness 0..255" },
            { "light_ring_design", KEY_LIVE_DESIGN_SVC, { "name", "repeat", "brightness" }, { 3, 1, 1 },
              "A design of the settings page's library by its name, repeat times (0: as drawn), brightness 0..255" },
            { "light_ring_stop", KEY_LIVE_STOP, { NULL }, { 0 }, "The animation stopped and the 12 LED lights off (\"Light ring\" stays as it is)" },
        };
        for (size_t k = 0; k < sizeof svc / sizeof svc[0]; k++) {
            PB(b, 512); pb_str(&b, 1, svc[k].id); pb_fixed32(&b, 2, svc[k].key);
            for (int a = 0; a < 3 && svc[k].args[a]; a++) { PB(arg, 64); pb_str(&arg, 1, svc[k].args[a]); pb_uint(&arg, 2, svc[k].types[a]); pb_msg(&b, 3, &arg); }
            pb_str(&b, 5, svc[k].what); send_msg(LIST_SERVICE, &b);
        }
    }
    if (listed(KEY_LIVE_DESIGN)) {
        static char names[RD_MAX][RD_NAME]; int n = rd_names(names, RD_MAX);
        PB(b, RD_MAX * (RD_NAME + 2) + 256);
        pb_str(&b, 1, "light_ring_design"); pb_fixed32(&b, 2, KEY_LIVE_DESIGN); pb_str(&b, 3, "Light ring design");
        pb_str(&b, 5, "mdi:animation-play"); pb_str(&b, 6, "None");
        for (int i = 0; i < n; i++) if (strcmp(names[i], "None")) pb_str(&b, 6, names[i]);
        send_msg(LIST_SELECT, &b);
    }
    if (listed(KEY_LUX)) { PB(b, 192); pb_str(&b, 1, "illuminance"); pb_fixed32(&b, 2, KEY_LUX); pb_str(&b, 3, "Illuminance"); pb_str(&b, 6, "lx");
          pb_uint(&b, 7, 0); pb_str(&b, 9, "illuminance"); pb_uint(&b, 10, 1); send_msg(LIST_SENSOR, &b); }
    if (have_auto) {
        { PB(b, 160); pb_str(&b, 1, "led_auto_brightness"); pb_fixed32(&b, 2, KEY_LED_AUTO); pb_str(&b, 3, "LED auto brightness");
          pb_str(&b, 5, "mdi:brightness-auto"); pb_uint(&b, 8, 1); send_msg(LIST_SWITCH, &b); }
    }
    { PB(b, 160); pb_str(&b, 1, "led_brightness"); pb_fixed32(&b, 2, KEY_LED_BRIGHTNESS); pb_str(&b, 3, "LED brightness");
      pb_str(&b, 5, "mdi:brightness-6"); pb_float(&b, 6, 0); pb_float(&b, 7, 100); pb_float(&b, 8, 1); pb_uint(&b, 10, 1);
      pb_str(&b, 11, "%"); pb_uint(&b, 12, 2); send_msg(LIST_NUMBER, &b); }
    /* the clock display's two (display.h): a switch and a number, always where the model has the matrix */
    if (listed(KEY_CLOCK_ON)) {
        { PB(b, 160); pb_str(&b, 1, "clock_display"); pb_fixed32(&b, 2, KEY_CLOCK_ON); pb_str(&b, 3, "Clock display");
          pb_str(&b, 5, "mdi:clock-outline"); send_msg(LIST_SWITCH, &b); }
        { PB(b, 160); pb_str(&b, 1, "clock_brightness"); pb_fixed32(&b, 2, KEY_CLOCK_LEVEL); pb_str(&b, 3, "Clock brightness");
          pb_str(&b, 5, "mdi:brightness-6"); pb_float(&b, 6, 0); pb_float(&b, 7, 100); pb_float(&b, 8, 1); pb_uint(&b, 10, 1);
          pb_str(&b, 11, "%"); pb_uint(&b, 12, 2); send_msg(LIST_NUMBER, &b); }
    }
    /* the rest of the clock display's: the face, the timers over it, the level's auto, and the action */
    if (listed(KEY_CLOCK_MODE)) {
        { PB(b, 160); pb_str(&b, 1, "clock_face"); pb_fixed32(&b, 2, KEY_CLOCK_MODE); pb_str(&b, 3, "Clock face");
          pb_str(&b, 5, "mdi:clock-outline");
          for (int i = 0; i < 2; i++) pb_str(&b, 6, clock_face_names[i]);
          pb_uint(&b, 8, 1); send_msg(LIST_SELECT, &b); }
        { PB(b, 160); pb_str(&b, 1, "clock_timers"); pb_fixed32(&b, 2, KEY_CLOCK_TIMERS); pb_str(&b, 3, "Timers on the clock");
          pb_str(&b, 5, "mdi:timer-outline"); send_msg(LIST_SWITCH, &b); }
        { PB(b, 160); pb_str(&b, 1, "clock_12h"); pb_fixed32(&b, 2, KEY_CLOCK_12H); pb_str(&b, 3, "12-hour clock");
          pb_str(&b, 5, "mdi:clock-digital"); send_msg(LIST_SWITCH, &b); }
    }
    if (listed(KEY_CLOCK_AUTO)) {
        { PB(b, 160); pb_str(&b, 1, "clock_auto_brightness"); pb_fixed32(&b, 2, KEY_CLOCK_AUTO); pb_str(&b, 3, "Clock auto brightness");
          pb_str(&b, 5, "mdi:brightness-auto"); send_msg(LIST_SWITCH, &b); }
    }
    /* a service's listing has no name of its own: field 1 is it, Home Assistant makes the action's id of it
     * (esphome.<node>_clock_show); the args are field 3, their types api.proto's ServiceArgType (3 string, 1 int) */
    if (listed(KEY_CLOCK_SHOW)) { PB(b, 256); PB(arg, 64);
        pb_str(&b, 1, "clock_show"); pb_fixed32(&b, 2, KEY_CLOCK_SHOW);
        pb_str(&arg, 1, "text"); pb_uint(&arg, 2, 3); pb_msg(&b, 3, &arg);
        arg.n = 0; arg.over = 0; pb_str(&arg, 1, "hold"); pb_uint(&arg, 2, 1); pb_msg(&b, 3, &arg);
        pb_str(&b, 5, "Text on the clock display: a temperature (\"21\u00b0C\"), an icon's name (sun, cloud, partly, rain, "
                        "storm, snow, fog), or both; hold: seconds, 0 keeps it for the clock face \"Time and temperature\"");
        send_msg(LIST_SERVICE, &b); }
    /* the Echo Show's backlight as stock's Display settings: adaptive (Amazon's lux curve, shifted by the adjustment) or
     * a level of its own (settings.c backlight_auto; root's main.sh sets Android's settings from state/config) */
    if (listed(KEY_SCR_AUTO)) {
        { PB(b, 160); pb_str(&b, 1, "adaptive_brightness"); pb_fixed32(&b, 2, KEY_SCR_AUTO); pb_str(&b, 3, "Adaptive brightness");
          pb_str(&b, 5, "mdi:brightness-auto"); pb_uint(&b, 8, 1); send_msg(LIST_SWITCH, &b); }
        { PB(b, 160); pb_str(&b, 1, "screen_brightness"); pb_fixed32(&b, 2, KEY_SCR_LEVEL); pb_str(&b, 3, "Screen brightness");
          pb_str(&b, 5, "mdi:brightness-6"); pb_float(&b, 6, 1); pb_float(&b, 7, 100); pb_float(&b, 8, 1); pb_uint(&b, 10, 1);
          pb_str(&b, 11, "%"); pb_uint(&b, 12, 2); send_msg(LIST_NUMBER, &b); }
        { PB(b, 160); pb_str(&b, 1, "adaptive_brightness_adjustment"); pb_fixed32(&b, 2, KEY_SCR_ADJUST);
          pb_str(&b, 3, "Adaptive brightness adjustment"); pb_str(&b, 5, "mdi:brightness-percent"); pb_float(&b, 6, -100);
          pb_float(&b, 7, 100); pb_float(&b, 8, 1); pb_uint(&b, 10, 1); pb_uint(&b, 12, 2); send_msg(LIST_NUMBER, &b); }
    }
    /* separate volumes (main.c): the three beside the media player's, which is the music's; no entity category, controls
     * like the media player's volume */
    static const char *const vol_ids[VOL_KINDS] = { "assistant_volume", "sounds_volume", "timer_volume", "call_volume" };
    static const char *const vol_names[VOL_KINDS] = { "Assistant volume", "Sounds volume", "Timer volume", "Call volume" };
    static const char *const vol_icons[VOL_KINDS] = { "mdi:account-voice", "mdi:bell-ring-outline", "mdi:timer-outline", "mdi:phone-in-talk" };
    for (int i = 0; i < VOL_KINDS; i++) if (listed(KEY_ASSIST_VOLUME + i)) {
        PB(b, 160); pb_str(&b, 1, vol_ids[i]); pb_fixed32(&b, 2, KEY_ASSIST_VOLUME + i); pb_str(&b, 3, vol_names[i]);
        pb_str(&b, 5, vol_icons[i]); pb_float(&b, 6, 0); pb_float(&b, 7, 100); pb_float(&b, 8, 1);
        pb_str(&b, 11, "%"); pb_uint(&b, 12, 2); send_msg(LIST_NUMBER, &b);
    }
}

/* What Home Assistant lists.  Always: media player, identify, factory reset, mute, do not disturb, wake sound, LEDs, buttons, equalizer, firmware, the
 * Sendspin token (a secret: never on the plain-HTTP settings page).  A feature's entities only while it is on
 * (settings.c, switched on the settings page; switching one has Home Assistant read the list again).  Everything else
 * is on the settings page only.  States go out only for what is listed. */
static int listed(int key)
{
    switch (key) {
    case KEY_MIC_LEVEL: case KEY_DENOISE: case KEY_BT_ANNOUNCE: case KEY_BT_LANG: case KEY_ADB_WIFI: case KEY_ARB_JOIN: case KEY_SS_UNPAIRED:
    case KEY_SOUND_DETECTION: case KEY_WIFI_MOTION_ON: case KEY_SOC_TEMP: case KEY_CPU_USAGE: return 0;
    case KEY_SENDSPIN_TOKEN: return core_sendspin_port != 0;
    case KEY_SOUND: return settings_on("sound_detection");
    case KEY_WAKE: return settings_on("wake_events");
    case KEY_PLUGIN: return settings_on("plugins");
    case KEY_LAST_HEARD: case KEY_LAST_REPLY: return settings_on("request_text");
    case KEY_BT_PAIRING: case KEY_BT_LEAVE: return ble_present() && settings_on("bluetooth_audio");
    case KEY_BT_OUT_SEARCH: case KEY_BT_OUT: case KEY_BT_OUT_STATUS: case KEY_BT_OUT_DELAY: return ble_present() && settings_on("bluetooth_speaker");
    case KEY_ARB_PEERS: return arb_running() && settings_on("arbitration");
    case KEY_ARB_SERVICE: return arb_running();     /* the network, which runs either way */
    case KEY_WHISPERED: return core_whisper_model() && settings_on("whisper_detection");
    case KEY_WAKE_ENGINE: return core_local_wake && core_wake_engine(-1) >= WAKE_PLUGIN;     /* only while the engine is a plugin */
    case KEY_MWW_DEPRECATED: return core_local_wake && core_wake_engine(-1) == WAKE_MWW;      /* only while the built-in one listens */
    case KEY_WIFI_MOTION: case KEY_WIFI_MOTION_SENS: return wifimotion_present() && settings_on("wifi_motion");
    case KEY_WIFI_SIGNAL: return wifirssi_present() && settings_on("wifi_signal");
    case KEY_ULTRASOUND_MOTION: case KEY_ULTRASOUND_RANGE: case KEY_ULTRASOUND_SENS: return ultrasound_present() && settings_on("ultrasound_motion");
    case KEY_AMBIENT_TEMP: return ambtemp_present() && settings_on("ambient_temperature");
    case KEY_AUDIO_JACK: return jack_present() && settings_on("audio_jack");
    case KEY_LED_AUTO: return have_auto;
    case KEY_CLOCK_ON: case KEY_CLOCK_LEVEL: return display_present();
    case KEY_CLOCK_MODE: case KEY_CLOCK_TIMERS: case KEY_CLOCK_12H: case KEY_CLOCK_SHOW: return display_present();
    case KEY_CLOCK_AUTO: return display_present();
    case KEY_SCR_AUTO: case KEY_SCR_LEVEL: case KEY_SCR_ADJUST: return settings_find("screen_brightness_auto") != NULL;
    case KEY_LUX: return have_light && settings_on("light_sensor");
    case KEY_LIGHT: return ring_custom() || ringlive_enabled();             /* the palette's, or drawn live */
    case KEY_RING_FILL: case KEY_RING_ROTATION: case KEY_RING_LEDS: return ring_per_led() || ringlive_enabled();
    case KEY_LIVE_FRAME: case KEY_LIVE_ANIM: case KEY_LIVE_DESIGN_SVC: case KEY_LIVE_STOP: case KEY_LIVE_DESIGN:
        return ringlive_enabled();
    case KEY_CALL_VOLUME: if (!(dropin_running() && settings_on("drop_in")) && !listed(KEY_PHONE_STATE)) return 0;   /* calls only with Drop In or a phone's */
        /* fall through */
    case KEY_ASSIST_VOLUME: case KEY_SOUNDS_VOLUME: case KEY_TIMER_VOLUME:       /* one that follows the music has none */
        return settings_on("separate_volumes") && !core_kind_linked(key - KEY_ASSIST_VOLUME, -1);
    case KEY_DROPIN_SERVICE: case KEY_DROPIN_STATE: case KEY_DROPIN_PEER: case KEY_DROPIN_END: case KEY_DROPIN_RESULT:
        return dropin_running() && settings_on("drop_in");
    case KEY_PHONE_STATE: case KEY_PHONE_CALLER: case KEY_PHONE_DEVICE: case KEY_PHONE_ANSWER: case KEY_PHONE_END: case KEY_PHONE_HERE:
    case KEY_PHONE_SERVICE: case KEY_PHONE_WAITING: case KEY_PHONE_SWITCH:
        return hfp_present() && settings_on("bluetooth_calls");
    default:
        if (key >= KEY_LIVE_LED && key < KEY_LIVE_LED + RING_LEDS_MAX)
            return ringlive_enabled() && key - KEY_LIVE_LED < ringlive_leds();
        return 1;
    }
}

static void send_mp_state(void);
/* A plugin's entity or action as the manifest names it (plugin.h plugin_entities_each, docs/plugins.md 4.10): object
 * id "p<length of the plugin's id>_<id>_<name>", the name "Plugin <length of the id> <id>: <label>" (plugin.c ha_name:
 * its entity id never one of hassmic's own, tests/unit/ha_names_test.py, nor another plugin's), its key one given once and kept (plugin_store.c .hakeys: the same across restarts and
 * updates, so Home Assistant keeps the entity and its history; never another's).  Listed while the plugin is switched
 * on and may run, running or not: whatever changes the list has the links closed, as a feature's switch does
 * (plugin.c ha_relist, core_plugin_entities_changed) */
static void list_plugin(const struct plugin_entity *e, void *arg)
{
    PB(b, 768); (void)arg;
    if (e->kind < 0) {                                          /* an action: esphome.<node>_p_<plugin>_<name> */
        pb_str(&b, 1, e->object_id); pb_fixed32(&b, 2, e->key);
        for (int i = 0; i < e->n; i++) { PB(a, 64); pb_str(&a, 1, e->words[i]); pb_uint(&a, 2, e->is_int[i] ? SVC_INT : SVC_STRING); pb_msg(&b, 3, &a); }
        send_msg(LIST_SERVICE, &b); return;
    }
    pb_str(&b, 1, e->object_id); pb_fixed32(&b, 2, e->key); pb_str(&b, 3, e->name);
    switch (e->kind) {
    case PE_BINARY_SENSOR: if (e->icon[0]) pb_str(&b, 8, e->icon); send_msg(LIST_BINARY_SENSOR, &b); break;
    case PE_SENSOR: if (e->icon[0]) pb_str(&b, 5, e->icon); if (e->unit[0]) pb_str(&b, 6, e->unit); pb_uint(&b, 7, (unsigned)e->decimals); pb_uint(&b, 10, 1); send_msg(LIST_SENSOR, &b); break;
    case PE_TEXT_SENSOR: if (e->icon[0]) pb_str(&b, 5, e->icon); send_msg(LIST_TEXT_SENSOR, &b); break;
    case PE_SWITCH: if (e->icon[0]) pb_str(&b, 5, e->icon); send_msg(LIST_SWITCH, &b); break;
    case PE_BUTTON: if (e->icon[0]) pb_str(&b, 5, e->icon); send_msg(LIST_BUTTON, &b); break;
    case PE_NUMBER:
        if (e->icon[0]) pb_str(&b, 5, e->icon);
        pb_float(&b, 6, (float)e->min); pb_float(&b, 7, (float)e->max); pb_float(&b, 8, (float)e->step);
        if (e->unit[0]) pb_str(&b, 11, e->unit);
        send_msg(LIST_NUMBER, &b); break;
    case PE_SELECT: if (e->icon[0]) pb_str(&b, 5, e->icon); for (int i = 0; i < e->n; i++) pb_str(&b, 6, e->words[i]); send_msg(LIST_SELECT, &b); break;
    case PE_EVENT: if (e->icon[0]) pb_str(&b, 5, e->icon); for (int i = 0; i < e->n; i++) pb_str(&b, 9, e->words[i]); send_msg(LIST_EVENT, &b); break;
    }
}

/* lock held: a plugin entity's state as the plugin said it last (plugin_entity_value), or unavailable while the
 * plugin does not run (missing_state; a switch has none, and says nothing then).  Nothing for one not listed */
static void send_plugin_state(unsigned key)
{
    char v[256]; int kind = -1, r = plugin_entity_value(key, &kind, v, sizeof v);
    PB(b, 320);
    if (r < 0) return;
    pb_fixed32(&b, 1, key);
    switch (kind) {
    case PE_BINARY_SENSOR: pb_uint(&b, 2, r && !strcmp(v, "on")); if (!r) pb_uint(&b, 3, 1); send_state(BINARY_SENSOR_STATE, &b); break;
    case PE_SENSOR: pb_float(&b, 2, r ? strtof(v, NULL) : 0); if (!r) pb_uint(&b, 3, 1); send_state(SENSOR_STATE, &b); break;
    case PE_TEXT_SENSOR: pb_str(&b, 2, r ? v : ""); if (!r) pb_uint(&b, 3, 1); send_state(TEXT_SENSOR_STATE, &b); break;
    case PE_SWITCH: if (r) { pb_uint(&b, 2, !strcmp(v, "on")); send_state(SWITCH_STATE, &b); } break;
    case PE_NUMBER: pb_float(&b, 2, r ? strtof(v, NULL) : 0); if (!r) pb_uint(&b, 3, 1); send_state(NUMBER_STATE, &b); break;
    case PE_SELECT: pb_str(&b, 2, r ? v : ""); if (!r) pb_uint(&b, 3, 1); send_state(SELECT_STATE, &b); break;
    default: break;                                             /* a button, an event: no state */
    }
}
static void plugin_state_all(const struct plugin_entity *e, void *arg) { (void)arg; if (e->kind >= 0) send_plugin_state(e->key); }

/* lock held (core_plugin_entity): a state, or an event of TYPE; never for what is not listed now */
static void plugin_entity(unsigned key, const char *type)
{
    int kind; char v[8];
    if (!type) { send_plugin_state(key); return; }
    if (plugin_entity_value(key, &kind, v, sizeof v) < 0 || kind != PE_EVENT) return;
    PB(b, 96); pb_fixed32(&b, 1, key); pb_str(&b, 2, type); send_state(EVENT, &b);
}
static void music_changed(void) { send_mp_state(); }

/* lock held: Home Assistant set one of a plugin's switches, numbers or selects.  Over the keyed link only, as Drop In's
 * action: a plugin's entity may open a door (4.10), and before Home Assistant set a key any client on the network
 * could set it (a review of efde36e).  An Echo is keyed from its adoption on (Home Assistant sets the key at once) */
static int plugin_command(unsigned type, const unsigned char *p, const unsigned char *end, int c)
{
    struct pbf f; unsigned key = 0; float num = 0; int on = 0; char v[256] = "";
    const unsigned char *q = p;
    while (pb_next(&q, end, &f)) {
        if (f.field == 1) key = (unsigned)f.v;
        else if (f.field == 2 && f.wire == 5) { uint32_t u = (uint32_t)f.v; memcpy(&num, &u, 4); }
        else if (f.field == 2 && f.wire == 0) on = f.v != 0;
        else if (f.field == 2 && f.data) pbf_str(&f, v, sizeof v);
    }
    if (!PLUGIN_KEY(key)) return 0;
    if (c < 0 || !clients[c].keyed) { fprintf(stderr, "plugin: a command refused, it did not come over the keyed connection\n"); return 1; }
    if (type == SWITCH_COMMAND) snprintf(v, sizeof v, "%s", on ? "on" : "off");
    else if (type == NUMBER_COMMAND) snprintf(v, sizeof v, "%.9g", num);
    if (plugin_entity_command(key, v)) fprintf(stderr, "plugin: a command for an entity its plugin cannot take now\n");
    return 1;
}

static void send_setting_entities(void)
{
    static const char *const eq_ids[] = { "equalizer_bass", "equalizer_mid", "equalizer_treble" };
    static const char *const eq_labels[] = { "Equalizer bass", "Equalizer mid", "Equalizer treble" };   /* sort together in HA */
    for (int i = 0; i < 3; i++) {       /* like the Alexa app's sliders */
        PB(b, 192); pb_str(&b, 1, eq_ids[i]); pb_fixed32(&b, 2, KEY_EQ_BASS + i); pb_str(&b, 3, eq_labels[i]); pb_str(&b, 5, "mdi:tune-vertical");
        pb_float(&b, 6, -6); pb_float(&b, 7, 6); pb_float(&b, 8, 1); pb_str(&b, 11, "dB"); pb_uint(&b, 12, 2); send_msg(LIST_NUMBER, &b);
    }
    { PB(b, 128); pb_str(&b, 1, "mute"); pb_fixed32(&b, 2, KEY_MUTE); pb_str(&b, 3, "Mute"); pb_str(&b, 5, "mdi:microphone-off"); send_msg(LIST_SWITCH, &b); }
    { PB(b, 128); pb_str(&b, 1, "do_not_disturb"); pb_fixed32(&b, 2, KEY_DND); pb_str(&b, 3, "Do not disturb"); pb_str(&b, 5, "mdi:minus-circle");
      send_msg(LIST_SWITCH, &b); }
    if (listed(KEY_SENDSPIN_TOKEN)) { PB(b, 192); pb_str(&b, 1, "sendspin_pairing_token"); pb_fixed32(&b, 2, KEY_SENDSPIN_TOKEN); pb_str(&b, 3, "Sendspin pairing token");
      pb_str(&b, 5, "mdi:key-link"); pb_uint(&b, 6, 1); pb_uint(&b, 7, 2); send_msg(LIST_TEXT_SENSOR, &b); }
    /* A switch until 2026-12-07 (issue #313: "Automatic" made it three): Home Assistant has a new entity for it, the
     * switch's went with its listing */
    { PB(b, 160); pb_str(&b, 1, "wake_sound"); pb_fixed32(&b, 2, KEY_WAKE_SOUND); pb_str(&b, 3, "Wake sound"); pb_str(&b, 5, "mdi:bell-ring");
      for (int i = 0; i < 3; i++) pb_str(&b, 6, wake_sound_names[i]);
      pb_uint(&b, 8, 1); send_msg(LIST_SELECT, &b); }
    /* Sound detection (sound.h): one event entity whose event type names the sound; Home Assistant keeps each with its
     * time, automations trigger on the type. */
    if (listed(KEY_SOUND)) { PB(b, 384); pb_str(&b, 1, "sound"); pb_fixed32(&b, 2, KEY_SOUND); pb_str(&b, 3, "Sound"); pb_str(&b, 5, "mdi:waveform");
      for (int i = 0; i < core_sound_nevents; i++) pb_str(&b, 9, core_sound_events[i]);
      send_msg(LIST_EVENT, &b); }
    /* The buttons (core_button_events): what they do on the Echo stays, Home Assistant hears of them as well.  Event
     * types are what automations trigger on: they stay as they are, a new kind of press is a new type */
    { PB(b, 256); pb_str(&b, 1, "button"); pb_fixed32(&b, 2, KEY_BUTTON); pb_str(&b, 3, "Button"); pb_str(&b, 5, "mdi:gesture-tap-button");
      pb_str(&b, 8, "button");
      for (int i = 0; i < core_button_nevents; i++) pb_str(&b, 9, core_button_events[i]);
      send_msg(LIST_EVENT, &b); }
    if (listed(KEY_WAKE)) { PB(b, 192); pb_str(&b, 1, "wake_word"); pb_fixed32(&b, 2, KEY_WAKE); pb_str(&b, 3, "Wake word"); pb_str(&b, 5, "mdi:account-voice");
      for (int i = 0; i < core_wake_nevents; i++) pb_str(&b, 9, core_wake_events[i]);
      send_msg(LIST_EVENT, &b); }
    /* Plugins (docs/plugins.md 5.4): what is installed on an Echo changed, so that the logbook has it and an
     * automation can say so.  It is what stands in for the button's press when a plugin comes from another Echo
     * ("synced").  All four types listed from the start: an automation written today triggers on them later */
    if (listed(KEY_PLUGIN)) { PB(b, 192); pb_str(&b, 1, "plugin"); pb_fixed32(&b, 2, KEY_PLUGIN); pb_str(&b, 3, "Plugin"); pb_str(&b, 5, "mdi:puzzle");
      for (int i = 0; i < core_plugin_nevents; i++) pb_str(&b, 9, core_plugin_events[i]);
      send_msg(LIST_EVENT, &b); }
    if (listed(KEY_BT_PAIRING)) { PB(b, 128); pb_str(&b, 1, "bluetooth_pairing"); pb_fixed32(&b, 2, KEY_BT_PAIRING); pb_str(&b, 3, "Bluetooth pairing");
      pb_str(&b, 5, "mdi:bluetooth-connect"); send_msg(LIST_SWITCH, &b); }
    if (listed(KEY_BT_LEAVE)) { PB(b, 128); pb_str(&b, 1, "disconnect_phones"); pb_fixed32(&b, 2, KEY_BT_LEAVE); pb_str(&b, 3, "Disconnect phones");
      pb_str(&b, 5, "mdi:bluetooth-off"); send_msg(LIST_BUTTON, &b); }
    /* playing to a Bluetooth speaker: the search pairs the nearest one in pairing mode and switches playing on it on */
    if (listed(KEY_BT_OUT)) {
        { PB(b, 160); pb_str(&b, 1, "bluetooth_speaker_search"); pb_fixed32(&b, 2, KEY_BT_OUT_SEARCH); pb_str(&b, 3, "Bluetooth speaker search");
          pb_str(&b, 5, "mdi:speaker-wireless"); send_msg(LIST_SWITCH, &b); }
        { PB(b, 160); pb_str(&b, 1, "play_on_bluetooth_speaker"); pb_fixed32(&b, 2, KEY_BT_OUT); pb_str(&b, 3, "Play on Bluetooth speaker");
          pb_str(&b, 5, "mdi:speaker-bluetooth"); send_msg(LIST_SWITCH, &b); }
        { PB(b, 160); pb_str(&b, 1, "bluetooth_speaker"); pb_fixed32(&b, 2, KEY_BT_OUT_STATUS); pb_str(&b, 3, "Bluetooth speaker");
          pb_str(&b, 5, "mdi:speaker"); send_msg(LIST_TEXT_SENSOR, &b); }
        /* what the speaker adds to the Echo's own latency, for Sendspin's sync with other players: speakers differ */
        { PB(b, 192); pb_str(&b, 1, "bluetooth_speaker_delay"); pb_fixed32(&b, 2, KEY_BT_OUT_DELAY); pb_str(&b, 3, "Bluetooth speaker delay");
          pb_str(&b, 5, "mdi:timer-sand"); pb_float(&b, 6, 0); pb_float(&b, 7, 1000); pb_float(&b, 8, 10); pb_uint(&b, 10, 1);
          pb_str(&b, 11, "ms"); pb_uint(&b, 12, 2); send_msg(LIST_NUMBER, &b); }
    }
    if (listed(KEY_ARB_SERVICE)) {
        /* the action other Echos hand their network key through: Home Assistant registers it as
         * esphome.<node>_arbitration_key, after the node name we report, whatever the device is called there */
        { PB(b, 256); PB(a, 48); pb_str(&b, 1, "arbitration_key"); pb_fixed32(&b, 2, KEY_ARB_SERVICE);
          pb_str(&a, 1, "network"); pb_uint(&a, 2, 3); pb_msg(&b, 3, &a);
          a.n = 0; a.over = 0; pb_str(&a, 1, "key"); pb_uint(&a, 2, 3); pb_msg(&b, 3, &a);
          pb_str(&b, 5, "Used by other Echos (wake word arbitration), not by people"); send_msg(LIST_SERVICE, &b); }
    }
    if (listed(KEY_ARB_PEERS)) {
        { PB(b, 128); pb_str(&b, 1, "arbitration_peers"); pb_fixed32(&b, 2, KEY_ARB_PEERS); pb_str(&b, 3, "Arbitration peers");
          pb_str(&b, 5, "mdi:access-point-network"); pb_uint(&b, 13, 2); send_msg(LIST_SENSOR, &b); }
    }
    /* Whisper detection (whisper.h): "{{ is_state('binary_sensor.<node>_last_request_whispered', 'on') }}" in the
     * conversation agent's prompt template, to have it answer in whispered speech tags */
    if (listed(KEY_WHISPERED)) { PB(b, 192); pb_str(&b, 1, "last_request_whispered"); pb_fixed32(&b, 2, KEY_WHISPERED);
        pb_str(&b, 3, "Last request whispered"); pb_str(&b, 8, "mdi:account-voice"); send_msg(LIST_BINARY_SENSOR, &b); }
    /* What was said and answered, for a dashboard beside the Echo or an automation on a misheard word */
    if (listed(KEY_LAST_HEARD)) {
        { PB(b, 128); pb_str(&b, 1, "last_heard"); pb_fixed32(&b, 2, KEY_LAST_HEARD); pb_str(&b, 3, "Last heard");
          pb_str(&b, 5, "mdi:account-voice"); send_msg(LIST_TEXT_SENSOR, &b); }
        { PB(b, 128); pb_str(&b, 1, "last_reply"); pb_fixed32(&b, 2, KEY_LAST_REPLY); pb_str(&b, 3, "Last reply");
          pb_str(&b, 5, "mdi:message-reply-text"); send_msg(LIST_TEXT_SENSOR, &b); }
    }
    /* Wi-Fi motion (wifimotion.c): experimental, and the names say so */
    if (listed(KEY_WIFI_MOTION)) {
        { PB(b, 192); pb_str(&b, 1, "wifi_motion"); pb_fixed32(&b, 2, KEY_WIFI_MOTION); pb_str(&b, 3, "Wi-Fi motion (experimental)");
          pb_str(&b, 5, "motion"); send_msg(LIST_BINARY_SENSOR, &b); }
        { PB(b, 192); pb_str(&b, 1, "wifi_motion_sensitivity"); pb_fixed32(&b, 2, KEY_WIFI_MOTION_SENS);
          pb_str(&b, 3, "Wi-Fi motion sensitivity (experimental)"); pb_str(&b, 5, "mdi:tune");
          pb_float(&b, 6, WIFIMOTION_SENS_MIN); pb_float(&b, 7, WIFIMOTION_SENS_MAX); pb_float(&b, 8, 1); pb_uint(&b, 10, 1); pb_uint(&b, 12, 2);
          send_msg(LIST_NUMBER, &b); }
    }
    /* Wi-Fi signal (wifirssi.c, /proc/net/wireless): a measurement, diagnostic as ESPHome's own wifi_signal */
    if (listed(KEY_WIFI_SIGNAL)) {
        PB(b, 192); pb_str(&b, 1, "wifi_signal"); pb_fixed32(&b, 2, KEY_WIFI_SIGNAL);
        pb_str(&b, 3, "Wi-Fi signal"); pb_str(&b, 5, "mdi:wifi"); pb_str(&b, 6, "dBm");
        pb_uint(&b, 7, 0); pb_str(&b, 9, "signal_strength"); pb_uint(&b, 10, 1); pb_uint(&b, 13, 2); send_msg(LIST_SENSOR, &b);
    }
    /* Ultrasound motion (ultrasound.c): the ACE USPD virtual sensor of the Echo 4, Dot 4 and Dot 5 */
    if (listed(KEY_ULTRASOUND_MOTION)) {
        { PB(b, 192); pb_str(&b, 1, "ultrasound_motion"); pb_fixed32(&b, 2, KEY_ULTRASOUND_MOTION); pb_str(&b, 3, "Ultrasound motion");
          pb_str(&b, 5, "motion"); send_msg(LIST_BINARY_SENSOR, &b); }
        { PB(b, 192); pb_str(&b, 1, "ultrasound_motion_range"); pb_fixed32(&b, 2, KEY_ULTRASOUND_RANGE);
          pb_str(&b, 3, "Ultrasound detection range"); pb_str(&b, 5, "mdi:radar");
          for (int i = 0; i < ULTRASOUND_LEVELS; i++) pb_str(&b, 6, ultrasound_level_names[i]);
          pb_uint(&b, 8, 1); send_msg(LIST_SELECT, &b); }
        { PB(b, 192); pb_str(&b, 1, "ultrasound_motion_sensitivity"); pb_fixed32(&b, 2, KEY_ULTRASOUND_SENS);
          pb_str(&b, 3, "Ultrasound detection sensitivity"); pb_str(&b, 5, "mdi:tune");
          for (int i = 0; i < ULTRASOUND_LEVELS; i++) pb_str(&b, 6, ultrasound_level_names[i]);
          pb_uint(&b, 8, 1); send_msg(LIST_SELECT, &b); }
    }
    /* Ambient room temperature (ambtemp.c): Echo 4th gen's atsd/AMBTEMP virtual sensor */
    if (listed(KEY_AMBIENT_TEMP)) {
        PB(b, 192); pb_str(&b, 1, "ambient_temperature"); pb_fixed32(&b, 2, KEY_AMBIENT_TEMP);
        pb_str(&b, 3, "Ambient temperature"); pb_str(&b, 5, "mdi:thermometer"); pb_str(&b, 6, "°C");
        pb_uint(&b, 7, 1); pb_str(&b, 9, "temperature"); pb_uint(&b, 10, 1); send_msg(LIST_SENSOR, &b);
    }
    /* The audio jack (jack.c): whether a plug is in the 3.5 mm jack */
    if (listed(KEY_AUDIO_JACK)) {
        PB(b, 192); pb_str(&b, 1, "audio_jack"); pb_fixed32(&b, 2, KEY_AUDIO_JACK); pb_str(&b, 3, "Audio jack");
        pb_str(&b, 5, "plug"); send_msg(LIST_BINARY_SENSOR, &b);
    }
    /* The wake word engine is a plugin (plugin.h) and does not listen: it is missing and Amazon's wake word stands in,
     * or it is installed and down and no wake word is heard at all.  For an automation that tells someone: an Echo on
     * a shelf says nothing about it by itself */
    if (listed(KEY_WAKE_ENGINE)) { PB(b, 192); pb_str(&b, 1, "wake_word_engine"); pb_fixed32(&b, 2, KEY_WAKE_ENGINE);
        pb_str(&b, 3, "Wake word engine"); pb_str(&b, 5, "problem"); pb_uint(&b, 9, 2); send_msg(LIST_BINARY_SENSOR, &b); }
    /* The built-in microWakeWord engine listens: it is deprecated, the microWakeWord plugin replaces it, and a later
     * release takes it out (docs/plugins.md 5.9).  Its name says so where Home Assistant lists problems; on for as
     * long as it is listed, gone once the engine is another (the move on the Wake word page) */
    if (listed(KEY_MWW_DEPRECATED)) { PB(b, 192); pb_str(&b, 1, "wake_word_engine_deprecated"); pb_fixed32(&b, 2, KEY_MWW_DEPRECATED);
        pb_str(&b, 3, "Built-in microWakeWord is deprecated: move to its plugin"); pb_str(&b, 5, "problem"); pb_uint(&b, 9, 2); send_msg(LIST_BINARY_SENSOR, &b); }
    /* Timers: "binary_sensor.<node>_timer_ringing" still on a minute after it came on = nobody heard it, for an
     * automation that announces it elsewhere.  The names (or the length of a timer without one) are a diagnostic beside
     * it, set before the ring goes on so a trigger on it can read them */
    { PB(b, 128); pb_str(&b, 1, "timer_ringing"); pb_fixed32(&b, 2, KEY_TIMER_RINGING); pb_str(&b, 3, "Timer ringing");
      pb_str(&b, 8, "mdi:timer-alert"); send_msg(LIST_BINARY_SENSOR, &b); }
    { PB(b, 128); pb_str(&b, 1, "ringing_timers"); pb_fixed32(&b, 2, KEY_TIMER_NAMES); pb_str(&b, 3, "Ringing timers");
      pb_str(&b, 5, "mdi:timer-outline"); pb_uint(&b, 7, 2); send_msg(LIST_TEXT_SENSOR, &b); }
    /* The running timer that ends first, for a display elsewhere (an Assist timer is no entity): when it ends (a
     * timestamp, so the countdown is "{{ as_timestamp(states('sensor.<node>_next_timer')) - now().timestamp() }}" and
     * nothing has to be sent each second), its name ("" for "a timer for 5 minutes") and the length it was set for (a
     * progress ring).  Unknown while none runs; paused ones are left out.  Name and length before the end, so a
     * trigger on "Next timer" finds them set */
    { PB(b, 128); pb_str(&b, 1, "next_timer_name"); pb_fixed32(&b, 2, KEY_NEXT_TIMER_NAME); pb_str(&b, 3, "Next timer name");
      pb_str(&b, 5, "mdi:timer-outline"); send_msg(LIST_TEXT_SENSOR, &b); }
    { PB(b, 128); pb_str(&b, 1, "next_timer_length"); pb_fixed32(&b, 2, KEY_NEXT_TIMER_LENGTH); pb_str(&b, 3, "Next timer length");
      pb_str(&b, 5, "mdi:timer-cog-outline"); pb_str(&b, 6, "s"); pb_uint(&b, 7, 0); pb_str(&b, 9, "duration"); send_msg(LIST_SENSOR, &b); }
    { PB(b, 128); pb_str(&b, 1, "next_timer"); pb_fixed32(&b, 2, KEY_NEXT_TIMER); pb_str(&b, 3, "Next timer");
      pb_str(&b, 5, "mdi:timer-sand"); pb_str(&b, 8, "timestamp"); send_msg(LIST_TEXT_SENSOR, &b); }
    /* ends the ring and nothing else (issue #21): the media player's stop does too, but it also stops what the media
     * player plays, so an automation had to start the music again */
    { PB(b, 128); pb_str(&b, 1, "stop_ringing"); pb_fixed32(&b, 2, KEY_TIMER_STOP); pb_str(&b, 3, "Stop ringing");
      pb_str(&b, 5, "mdi:timer-off-outline"); send_msg(LIST_BUTTON, &b); }
    /* Drop In (dropin.c): "Drop In with" first, so a trigger on "Drop In" finds it set */
    if (listed(KEY_DROPIN_SERVICE)) {
        { PB(b, 256); PB(a, 48); pb_str(&b, 1, "drop_in"); pb_fixed32(&b, 2, KEY_DROPIN_SERVICE);
          pb_str(&a, 1, "target"); pb_uint(&a, 2, 3); pb_msg(&b, 3, &a);
          pb_str(&b, 5, "Drop in on another Echo: its name (\"Echo Dot 3 5695c4\", as the device was first named) or node"); send_msg(LIST_SERVICE, &b); }
        { PB(b, 128); pb_str(&b, 1, "drop_in_with"); pb_fixed32(&b, 2, KEY_DROPIN_PEER); pb_str(&b, 3, "Drop In with");
          pb_str(&b, 5, "mdi:account-voice"); send_msg(LIST_TEXT_SENSOR, &b); }
        { PB(b, 128); pb_str(&b, 1, "drop_in"); pb_fixed32(&b, 2, KEY_DROPIN_STATE); pb_str(&b, 3, "Drop In");
          pb_str(&b, 5, "mdi:phone-in-talk"); send_msg(LIST_TEXT_SENSOR, &b); }
        { PB(b, 128); pb_str(&b, 1, "end_drop_in"); pb_fixed32(&b, 2, KEY_DROPIN_END); pb_str(&b, 3, "End Drop In");
          pb_str(&b, 5, "mdi:phone-hangup"); send_msg(LIST_BUTTON, &b); }
        /* What came of each call this Echo made, as soon as it is known: refused (and why), not answered, connected.
         * An event entity: its state is the time of the last one, new for every call however it ended (HA forces each
         * event's time past the last one: event/__init__.py _trigger_event), so the voice blueprint tells this call's
         * from the last one's by the state alone.  "Drop In" cannot: a refusal is calling, then idle as before */
        { PB(b, 512); pb_str(&b, 1, "drop_in_result"); pb_fixed32(&b, 2, KEY_DROPIN_RESULT); pb_str(&b, 3, "Drop In result");
          pb_str(&b, 5, "mdi:phone-check");
          for (int i = 0; i < DROPIN_NRESULTS; i++) pb_str(&b, 9, dropin_results[i]);
          send_msg(LIST_EVENT, &b); }
    }
    /* A phone's calls over Bluetooth (hfp.c): "Phone call" says no phone / idle / ringing / calling / connected / on the
     * phone; who calls, which phone, who waits or is on hold beside the call; answer (its audio here), end (rejects a
     * ringing one), take a call talking on the phone here, switch to the waiting or held call, and the phone calls a
     * number (its audio here) */
    if (listed(KEY_PHONE_STATE)) {
        { PB(b, 128); pb_str(&b, 1, "phone_call"); pb_fixed32(&b, 2, KEY_PHONE_STATE); pb_str(&b, 3, "Phone call");
          pb_str(&b, 5, "mdi:phone"); send_msg(LIST_TEXT_SENSOR, &b); }
        { PB(b, 128); pb_str(&b, 1, "phone_caller"); pb_fixed32(&b, 2, KEY_PHONE_CALLER); pb_str(&b, 3, "Phone caller");
          pb_str(&b, 5, "mdi:account-voice"); send_msg(LIST_TEXT_SENSOR, &b); }
        { PB(b, 128); pb_str(&b, 1, "phone"); pb_fixed32(&b, 2, KEY_PHONE_DEVICE); pb_str(&b, 3, "Phone");
          pb_str(&b, 5, "mdi:cellphone"); send_msg(LIST_TEXT_SENSOR, &b); }
        { PB(b, 128); pb_str(&b, 1, "answer_phone_call"); pb_fixed32(&b, 2, KEY_PHONE_ANSWER); pb_str(&b, 3, "Answer phone call");
          pb_str(&b, 5, "mdi:phone-in-talk"); send_msg(LIST_BUTTON, &b); }
        { PB(b, 128); pb_str(&b, 1, "end_phone_call"); pb_fixed32(&b, 2, KEY_PHONE_END); pb_str(&b, 3, "End phone call");
          pb_str(&b, 5, "mdi:phone-hangup"); send_msg(LIST_BUTTON, &b); }
        { PB(b, 128); pb_str(&b, 1, "phone_call_here"); pb_fixed32(&b, 2, KEY_PHONE_HERE); pb_str(&b, 3, "Take the phone call here");
          pb_str(&b, 5, "mdi:phone-forward"); send_msg(LIST_BUTTON, &b); }
        { PB(b, 128); pb_str(&b, 1, "phone_call_waiting"); pb_fixed32(&b, 2, KEY_PHONE_WAITING); pb_str(&b, 3, "Phone call waiting");
          pb_str(&b, 5, "mdi:phone-plus"); send_msg(LIST_TEXT_SENSOR, &b); }
        { PB(b, 128); pb_str(&b, 1, "switch_phone_call"); pb_fixed32(&b, 2, KEY_PHONE_SWITCH); pb_str(&b, 3, "Switch phone call");
          pb_str(&b, 5, "mdi:phone-sync"); send_msg(LIST_BUTTON, &b); }
        { PB(b, 256); PB(a, 48); pb_str(&b, 1, "phone_call"); pb_fixed32(&b, 2, KEY_PHONE_SERVICE);
          pb_str(&a, 1, "number"); pb_uint(&a, 2, 3); pb_msg(&b, 3, &a);
          pb_str(&b, 5, "Call a number with the phone connected over Bluetooth, its audio on this Echo"); send_msg(LIST_SERVICE, &b); }
    }
    if (core_web_port) { PB(b, 128); pb_str(&b, 1, "web_ui_address"); pb_fixed32(&b, 2, KEY_WEB_URL); pb_str(&b, 3, "Web UI address");
      pb_str(&b, 5, "mdi:web"); pb_uint(&b, 7, 2); send_msg(LIST_TEXT_SENSOR, &b); }
    /* online updates (update.c): the channel is picked on the settings page; the entity says what is new and installs it */
    { PB(b, 128); pb_str(&b, 1, "firmware"); pb_fixed32(&b, 2, KEY_UPDATE); pb_str(&b, 3, "Firmware");
      pb_uint(&b, 7, 1); pb_str(&b, 8, "firmware"); send_msg(LIST_UPDATE, &b); }
    /* which Echo is this: a diagnostic button with HA's "identify" class, as ESPHome's own devices offer */
    { PB(b, 128); pb_str(&b, 1, "identify"); pb_fixed32(&b, 2, KEY_IDENTIFY); pb_str(&b, 3, "Identify");
      pb_uint(&b, 7, 2); pb_str(&b, 8, "identify"); send_msg(LIST_BUTTON, &b); }
    /* ESPHome's factory_reset button: a configuration entity, so no dashboard shows it by itself.  Everything is
     * forgotten, Home Assistant's key and the Wi-Fi networks too (core_reset): the Echo starts its setup again */
    { PB(b, 128); pb_str(&b, 1, "factory_reset"); pb_fixed32(&b, 2, KEY_RESET); pb_str(&b, 3, "Factory reset");
      pb_str(&b, 5, "mdi:restart-alert"); pb_uint(&b, 7, 1); pb_str(&b, 8, "restart"); send_msg(LIST_BUTTON, &b); }
    /* ESPHome's restart button: the whole Echo, as a power cycle (core_reboot) */
    { PB(b, 128); pb_str(&b, 1, "restart"); pb_fixed32(&b, 2, KEY_RESTART); pb_str(&b, 3, "Restart");
      pb_uint(&b, 7, 1); pb_str(&b, 8, "restart"); send_msg(LIST_BUTTON, &b); }
    send_light_entities();
    plugin_entities_each(list_plugin, NULL);
}

/* lock held: the live ring's lights and design select, after something changed them */
#define LIVE_FADE_MS 250                /* a light's change without a transition from Home Assistant: a short fade, as ESPHome's */
static void send_live_states(void)
{
    for (int i = 0; i < RING_LEDS_MAX; i++) send_setting(KEY_LIVE_LED + i);
    send_setting(KEY_LIVE_DESIGN);
}

/* The light, then the live ring's writer awake to draw it (ringlive_fade(0) does no more than that): with nothing on the
 * ring it looks once a second, and slept through up to half of a short flash, 2 s (2026-12-28) */
static void light_set(const struct ring_light *l, unsigned flash_ms) { ring_light_set(l, flash_ms); ringlive_fade(0); }

static void on_setting(unsigned type, const unsigned char *p, const unsigned char *end)
{
    struct pbf f; unsigned key = 0; float num = 0; int on = 0; char opt[RD_NAME + 8] = "";
    while (pb_next(&p, end, &f)) {
        if (f.field == 1) key = f.v;
        else if (f.field == 2 && f.wire == 5) { uint32_t u = f.v; memcpy(&num, &u, 4); }
        else if (f.field == 2 && f.wire == 0) on = f.v != 0;
        else if (f.field == 2 && f.data) pbf_str(&f, opt, sizeof opt);
    }
    if (type == SELECT_COMMAND && key == KEY_LIVE_DESIGN) {
        if (!listed(key)) return;
        char e[120];
        if (!strcmp(opt, "None")) ringlive_stop();
        else if (ringlive_design(opt, 0, 1, e, sizeof e)) { char e2[200]; log_private("light ring live: %-s", log_unnamed(e2, sizeof e2, e, opt)); }   /* (a design's name, the owner's: kept out) */
        else log_private("light ring live: design \"%s\"", opt);
        send_setting(key); return;
    }
    if (type == SELECT_COMMAND && key == KEY_DENOISE) { for (int i = 0; i < 4; i++) if (!strcmp(opt, denoise_names[i])) core_mic_denoise(i); }
    else if (type == SELECT_COMMAND && key == KEY_BT_LANG) { for (int i = 0; i < bt_lang_count; i++) if (!strcmp(opt, bt_langs[i].name)) settings_bt_lang_index(i); }
    else if (type == NUMBER_COMMAND && key == KEY_MIC_LEVEL) {
        char v[16], e[80]; int l = num < MICGAIN_LEVEL_MIN ? MICGAIN_LEVEL_MIN : num > MICGAIN_LEVEL_MAX ? MICGAIN_LEVEL_MAX : (int)lroundf(num);
        snprintf(v, sizeof v, "%d", l); settings_set("mic_level", v, e, sizeof e); return;
    }
    else if (type == SWITCH_COMMAND && key == KEY_MUTE) { core_soft_mute(on); settings_save(); send_setting(KEY_MUTE); return; }
    else if (type == SELECT_COMMAND && key == KEY_WAKE_SOUND) { for (int i = 0; i < 3; i++) if (!strcmp(opt, wake_sound_names[i])) core_wake_sound(i); }
    else if (type == SWITCH_COMMAND && key == KEY_BT_ANNOUNCE) core_bt_announce(on);
    else if (type == SWITCH_COMMAND && key == KEY_DND) core_dnd(on);
    else if (type == SWITCH_COMMAND && key == KEY_BT_PAIRING) { a2dp_pair(on); return; }     /* its state follows through bt_changed */
    else if (type == SWITCH_COMMAND && key == KEY_BT_OUT_SEARCH && ble_present()) { a2dp_out_search(on); return; }   /* a2dp.c keeps them */
    else if (type == SWITCH_COMMAND && key == KEY_BT_OUT && ble_present()) { a2dp_out_enable(on); send_setting(key); return; }
    else if (type == NUMBER_COMMAND && key == KEY_BT_OUT_DELAY && ble_present()) { a2dp_out_delay(num < 0 ? 0 : (int)lroundf(num)); send_setting(key); return; }
    else if (type == SWITCH_COMMAND && key == KEY_ARB_JOIN && arb_running()) { arb_arbitrate(on); send_setting(key); return; }   /* arb.c keeps it */
    else if (type == SWITCH_COMMAND && key == KEY_SS_UNPAIRED && core_sendspin_port) { sendspin_unpaired(on); send_setting(key); return; }  /* sendspin.c keeps it */
    else if (type == SWITCH_COMMAND && key == KEY_ADB_WIFI) {
        /* Not listed since debug access moved to the settings page, where opening takes a press of the action button
         * (web.c).  Opening from here took the key alone, and the key is in Home Assistant's files and backups: so
         * only closing, which is always fine (issue #130). */
        if (!on) adbwifi_ask(0);
        else fprintf(stderr, "adb over Wi-Fi: refused over ESPHome, open it on the settings page\n");
        send_setting(key); return;
    }
    else if (type == SWITCH_COMMAND && key == KEY_SOUND_DETECTION) { core_sound(on); settings_save(); send_setting(key); return; }
    else if (type == SWITCH_COMMAND && key == KEY_WIFI_MOTION_ON && wifimotion_present()) {
        int was = wifimotion_enable(-1);
        wifimotion_enable(on); if (on && !was) wifimotion_switched_on();
        settings_save(); send_setting(key); return;       /* the sensor follows through wifi_changed */
    }
    else if (type == NUMBER_COMMAND && key == KEY_WIFI_MOTION_SENS && wifimotion_present()) {
        wifimotion_sensitivity((int)lroundf(num)); settings_save(); send_setting(key); return;
    }
    else if (type == SELECT_COMMAND && key == KEY_ULTRASOUND_RANGE && ultrasound_present()) {
        for (int i = 0; i < ULTRASOUND_LEVELS; i++) if (!strcmp(opt, ultrasound_level_names[i])) ultrasound_range(i);
        settings_save(); send_setting(key); return;
    }
    else if (type == SELECT_COMMAND && key == KEY_ULTRASOUND_SENS && ultrasound_present()) {
        for (int i = 0; i < ULTRASOUND_LEVELS; i++) if (!strcmp(opt, ultrasound_level_names[i])) ultrasound_sensitivity(i);
        settings_save(); send_setting(key); return;
    }
    else if (type == SWITCH_COMMAND && key == KEY_LED_AUTO && have_auto) {
        core_led_auto(on); settings_save(); send_setting(key); return;              /* the level follows through light_thread */
    }
    else if (type == NUMBER_COMMAND && key == KEY_LED_BRIGHTNESS) {                  /* a level of its own: auto off, or it moves */
        core_led_brightness(num < 0 ? 0 : (int)lroundf(num)); settings_save(); send_setting(KEY_LED_AUTO); send_setting(key); return;
    }
    else if (type == SWITCH_COMMAND && key == KEY_CLOCK_ON && listed(key)) {         /* the display's own: settings.c saves it */
        display_on(on); settings_save(); send_setting(key); return;
    }
    else if (type == NUMBER_COMMAND && key == KEY_CLOCK_LEVEL && listed(key)) {   /* a level of its own: auto off, or it moves */
        display_level(num > 0 ? (int)lroundf(num > 100 ? 100 : num) : 0);
        settings_save(); send_setting(KEY_CLOCK_AUTO); send_setting(key); return;
    }
    else if (type == SWITCH_COMMAND && key == KEY_CLOCK_TIMERS && listed(key)) {
        display_timers(on); settings_save(); send_setting(key); return;
    }
    else if (type == SWITCH_COMMAND && key == KEY_CLOCK_AUTO && listed(key)) {
        display_auto(on); settings_save(); send_setting(key); return;
    }
    else if (type == SWITCH_COMMAND && key == KEY_CLOCK_12H && listed(key)) {
        display_12h(on); settings_save(); send_setting(key); return;
    }
    else if (type == SELECT_COMMAND && key == KEY_CLOCK_MODE && listed(key)) {
        int m = 0; while (m < 2 && strcmp(clock_face_names[m], opt)) m++;
        if (m < 2) { display_mode(m); settings_save(); }
        else log_private("clock display: Home Assistant picked an unknown face \"%s\", ignored", opt);
        send_setting(key); return;
    }
    else if (type == SWITCH_COMMAND && key == KEY_SCR_AUTO && listed(key)) {                  /* saved, shown: settings.c */
        char e[80]; settings_set("screen_brightness_auto", on ? "on" : "off", e, sizeof e); return;
    }
    else if (type == NUMBER_COMMAND && (key == KEY_SCR_LEVEL || key == KEY_SCR_ADJUST) && listed(key)) {
        int lo = key == KEY_SCR_LEVEL ? 1 : -100, n = (int)lroundf(num); char v[8], e[80];
        snprintf(v, sizeof v, "%d", n < lo ? lo : n > 100 ? 100 : n);
        settings_set(key == KEY_SCR_LEVEL ? "screen_brightness" : "screen_brightness_adjust", v, e, sizeof e); return;
    }
    else if (type == NUMBER_COMMAND && key >= KEY_ASSIST_VOLUME && key <= KEY_CALL_VOLUME && listed(key)) {   /* saved, shown: settings.c */
        static const char *const names[] = { "assistant_volume", "sounds_volume", "timer_volume", "call_volume" };
        char v[8], e[80]; snprintf(v, sizeof v, "%d", num < 0 ? 0 : num > 100 ? 100 : (int)lroundf(num));
        settings_set(names[key - KEY_ASSIST_VOLUME], v, e, sizeof e); return;
    }
    else if (type == NUMBER_COMMAND && key == KEY_RING_FILL && listed(key)) {
        struct ring_light l; ring_light_get(&l); l.fill = num < 0 ? 0 : num > 100 ? 100 : (int)lroundf(num);
        light_set(&l, 0); send_setting(key); return;
    }
    else if (type == NUMBER_COMMAND && key == KEY_RING_ROTATION && listed(key)) {              /* saved, shown: settings.c */
        char v[8], e[80]; snprintf(v, sizeof v, "%d", num < 0 ? 0 : (int)lroundf(num));
        settings_set("ring_rotation", v, e, sizeof e); return;
    }
    else if (type == NUMBER_COMMAND && key >= KEY_EQ_BASS && key <= KEY_EQ_TREBLE) {           /* the mixer keeps it, not our file */
        core_set_eq(key - KEY_EQ_BASS, (int)lroundf(num)); send_setting(key); return;
    }
    else return;
    fprintf(stderr, "settings: mic_level=%d noise_reduction=%s mute=%d wake_sound=%d bt_announce=%d dnd=%d bt_lang=%s\n", settings_mic_level(),
            denoise_names[core_mic_denoise(-1)], core_soft_mute(-1), core_wake_sound(-1), core_bt_announce(-1), core_dnd(-1), settings_bt_lang()->code);
    settings_save(); send_setting(key);
}

/* The action light_ring_leds: "#rrggbb" (or without "#") per LED from the fill's start, anything else dark.  The light
 * on with them; an empty list is the light's own colour again */
static void ring_leds_from(char colors[][16], int n)        /* lock held */
{
    struct ring_light l; ring_light_get(&l);
    for (int i = 0; i < n; i++) {
        const char *c = colors[i] + (colors[i][0] == '#');
        memset(l.led_rgb[i], 0, 3);
        if (strlen(c) == 6 && strspn(c, "0123456789abcdefABCDEF") == 6) {
            unsigned long v = strtoul(c, NULL, 16);
            l.led_rgb[i][0] = (unsigned char)(v >> 16); l.led_rgb[i][1] = (unsigned char)(v >> 8); l.led_rgb[i][2] = (unsigned char)v;
        }
        else if (*c && strcasecmp(c, "off") && strcasecmp(c, "black")) fprintf(stderr, "light ring: \"%s\" is no colour (#rrggbb), dark\n", colors[i]);
    }
    l.nleds = n; l.on = 1;
    light_set(&l, 0);
    send_setting(KEY_LIGHT);
}

/* Home Assistant's light: what the command has, over what it was (ESPHome sends only what changed).  A flash shows
 * blinking for its length and leaves the light as it was */
static void on_light(const unsigned char *p, const unsigned char *end)      /* lock held */
{
    struct pbf f; struct ring_light l; unsigned key = 0, flash = 0, trans = 0; int has[32] = { 0 }; float v[32] = { 0 }; char eff[32] = "";
    ring_light_get(&l);
    while (pb_next(&p, end, &f)) {
        if (f.field >= 32) continue;
        if (f.field == 1) key = (unsigned)f.v;
        else if (f.wire == 5) { uint32_t u = (uint32_t)f.v; memcpy(&v[f.field], &u, 4); }
        else if (f.field == 19 && f.data) pbf_str(&f, eff, sizeof eff);
        else if (f.field == 17) flash = (unsigned)f.v;
        else if (f.field == 15) trans = (unsigned)f.v;          /* transition_length, ms (has_: 14) */
        else if (f.field == 3) v[3] = f.v != 0;
        else has[f.field] = f.v != 0;
    }
    if (key >= KEY_LIVE_LED && key < KEY_LIVE_LED + RING_LEDS_MAX && listed(key)) {      /* one LED of the live ring */
        struct live_led ll; ringlive_led_get((int)(key - KEY_LIVE_LED), &ll);
        if (has[2]) ll.on = v[3] != 0;
        if (has[4]) ll.brightness = v[5];
        if (has[6]) { ll.r = v[7]; ll.g = v[8]; ll.b = v[9]; }
        if (ll.on && ll.brightness <= 0) ll.brightness = 1;                 /* never set: as a new ESPHome light, full */
        if (ll.on && ll.r <= 0 && ll.g <= 0 && ll.b <= 0) ll.r = ll.g = ll.b = 1;
        char nm[RD_NAME]; ringlive_playing(nm, sizeof nm);
        if (nm[0]) ringlive_stop();                                         /* an LED set by hand shows: no animation over it */
        ringlive_fade(has[14] ? (int)trans : LIVE_FADE_MS);
        ringlive_led_set((int)(key - KEY_LIVE_LED), &ll);
        send_setting(key); if (nm[0]) send_setting(KEY_LIVE_DESIGN);
        return;
    }
    if (key != KEY_LIGHT || !listed(KEY_LIGHT)) return;
    if (has[2]) l.on = v[3] != 0;
    if (has[4]) l.brightness = v[5];
    if (has[20]) l.color_brightness = v[21];
    if (has[6]) { l.r = v[7]; l.g = v[8]; l.b = v[9]; l.nleds = 0; }      /* one colour again */
    if (has[18]) {
        l.nleds = 0;
        if (!strcasecmp(eff, "off")) l.effect = 0;        /* Home Assistant's own name for none */
        for (int i = 0; i < ring_neffects; i++) if (ring_effect_listed(i) && !strcasecmp(eff, ring_effects[i])) l.effect = i;
    }
    if (ringlive_enabled() && !(has[16] && flash)) ringlive_fade(has[14] ? (int)trans : LIVE_FADE_MS);   /* drawn live: it fades */
    light_set(&l, has[16] ? flash : 0);
    send_setting(KEY_LIGHT);
}

/* ---------------------------------------------------------------- media over http (announcements, play_media) */

struct media_job {
    char url[HTTP_URL_MAX];
    union {
        char chime[HTTP_URL_MAX];       /* independent announcement only */
        char fallback[HTTP_URL_MAX];    /* Assist only, lock held: TTS_END arrived during the early fetch */
    };
    int announce, start_conversation, media;     /* media: play_media, at the main volume */
    unsigned reply_gen;                /* zero for media outside an Assist turn */
    unsigned start_gen;                /* the Assist generation when independent media was requested */
    unsigned va_gen;                   /* subscription that may receive this announcement's follow-up */
    int announce_fd;                    /* lock held: the requester, or -1 if disconnected */
    int fd, aborted;                    /* lock held. When cancelled before playback, tts_begin refuses the audio. */
    struct https_stream *https;         /* lock held: the active HTTPS transfer, if any */
    int began;                          /* lock held: its audio is queued (tts_begin) */
    int failed;                    /* decoder thread: any read error */
};

static void media_job_cancel_io(struct media_job *job)
{
    if (job->https) https_cancel(job->https);
    if (job->fd >= 0) shutdown(job->fd, SHUT_RDWR);
}

/* Publish before waiting for headers. The fetch thread alone closes its descriptors. */
static int media_job_use_io(struct media_job *job, int fd, struct https_stream *stream)
{
    pthread_mutex_lock(&core_lock);
    int ok = !job->aborted && !core_tts_flushing();
    if (ok) { job->fd = fd; job->https = stream; }
    pthread_mutex_unlock(&core_lock);
    return ok;
}

static int media_job_close_io(struct media_job *job, int fd, struct https_stream *stream)
{
    pthread_mutex_lock(&core_lock);
    job->fd = -1; job->https = NULL;
    pthread_mutex_unlock(&core_lock);
    close(fd);
    return stream ? https_close(stream) : 0;
}

static void cancel_announcement_follow_up(void)
{
    if (!announce_conv) return;
    announce_conv = 0;
    if (!turn_conv && !deferred_announce_conv) core_cancel_follow_up();
}

void esphome_cancel_turn_follow_up(void)
{
    if (!turn_conv) return;
    turn_conv = 0;
    if (!announce_conv && !deferred_announce_conv) core_cancel_follow_up();
}

void esphome_clear_start_conversation(void)
{
    if (media_cur) media_cur->start_conversation = 0;
    announce_conv = 0; deferred_announce_conv = 0; turn_conv = 0;
    core_cancel_follow_up();
}

static void send_announce_finished(int fd, int success)
{
    if (fd < 0) return;
    PB(b, 8); pb_uint(&b, 1, success != 0);
    send_to(fd, VA_ANNOUNCE_FINISHED, &b);
}

static void finish_announcement(int success)
{
    send_announce_finished(announce_fd, success);
    announcing = 0; announce_fd = -1; announce_ok = 0;
    announce_done();
}

static void next_turn_gen(void)
{
    if (!++turn_gen) ++turn_gen;
    tts_failed_gen = 0;
    turn_conv = 0; deferred_announce_conv = 0;
}

static void reply_failed(unsigned gen)
{
    if (!gen) return;
    if (gen == media_reply_gen) media_reply_failed = 1;
    if (gen != turn_gen) return;
    tts_failed_gen = gen;
    esphome_cancel_turn_follow_up();
}

/* The failed attempt still reports its own result to HA. Keep the question's follow-up until
 * the final fetch succeeds or fails, or RUN_END says there won't be a final fetch. */
static void fetch_failed(unsigned gen)
{
    if (gen && gen == turn_gen && turn_open && tts_expected == TTS_STREAM &&
        tts_failed_gen != gen && !core_tts_flushing()) {
        LOGT(LOG_REQUESTS, "media: early reply failed, waiting for TTS_END\n");
        tts_expected = TTS_RETRY;
        return;
    }
    reply_failed(gen);
}

static void queue_reply(const char *url, unsigned gen, int fd)
{
    pending_reply.active = 1; pending_reply.resp_fd = fd; pending_reply.gen = gen;
    snprintf(pending_reply.url, sizeof pending_reply.url, "%s", url);
}

static void drop_pending_reply(void)
{
    if (!pending_reply.active) return;
    int fd = pending_reply.resp_fd;
    unsigned gen = pending_reply.gen;
    pending_reply = (struct pending_reply){0};
    reply_failed(gen);
    send_announce_finished(fd, 0);
}

static void send_mp_state(void)         /* lock held */
{
    PB(b, 32); int pm = media_playing ? 0 : plugin_music_state();      /* HA's media first; else what a music plugin plays */
    pb_fixed32(&b, 1, MP_KEY); pb_uint(&b, 2, media_playing || pm == PM_MUSIC_PLAYING ? MP_PLAYING : pm == PM_MUSIC_PAUSED ? MP_PAUSED : MP_IDLE);
    pb_float(&b, 3, core_volume() / 100.0f);
    send_state(MEDIA_PLAYER_STATE, &b);
}

/* An address Home Assistant sent that cannot be taken whole (issue #375): cut, it named another resource, which was
 * fetched.  Only its length in the log: the address carries its token, and the line is the same with words off */
static void url_refused(const char *what, const struct pbf *f)
{
    if (f->len >= HTTP_URL_MAX)
        fprintf(stderr, "media: %s: an address of %zu bytes, longer than the %d this Echo takes: not fetched\n", what, (size_t)f->len, HTTP_URL_MAX - 1);
    else fprintf(stderr, "media: %s: an address with a NUL byte in it: not fetched\n", what);
}

static void media_release(void)
{
    announce_conv = 0;
    media_reply_gen = 0; media_reply_failed = 0; reply_retiring = 0; media_playing = 0; send_mp_state();
    atomic_store(&media_busy, 0);
}

static void media_finish_unplayed(void)
{
    media_release();
    if (core_state() == LISTENING) return;
    if (voice_busy()) core_set_state(THINKING);
    else {
        tts_expected = TTS_NONE; turn_conv = 0; deferred_announce_conv = 0;
        core_pipeline_finish();
    }
}

/* A new speech request supersedes independent media that has yet to reach the speaker. */
void esphome_abort_unbegun_media(void)
{
    struct media_job *job = media_cur;
    if (!job || job->began || job->reply_gen) return;
    job->aborted = 1;
    media_job_cancel_io(job);
    media_cur = NULL;
    if (job->announce) finish_announcement(0);
    cancel_announcement_follow_up();
    media_release();
}

static int http_get(struct media_job *job, const char *url, struct https_stream **stream, long long *length)
{
    if (strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8)) {
        log_private("media: only http:// and https:// are supported: %s", url);
        return -1;
    }
    int fd = https_open(url, stream);
    if (fd < 0) return -1;
    if (media_job_use_io(job, fd, *stream) && https_wait(*stream, length) == 0) return fd;
    media_job_close_io(job, fd, *stream);
    return -1;
}

static int tts_begin(struct media_job *job, unsigned rate, unsigned ch)    /* -1: let go of, it must not play */
{
    pthread_mutex_lock(&core_lock);
    int current = job->reply_gen ? job->reply_gen == turn_gen :
                  job->start_gen == turn_gen && core_state() != LISTENING;
    /* The reservation also covers the message after a chime. A new Wyoming request
     * cancels an unstarted download under this same lock. */
    int owner = core_voice_is(&proto_esphome) || (!job->reply_gen && (job->began || core_wyoming_idle()));
    int ok = !job->aborted && owner && current && core_tts_begin(rate, ch, job->media) == 0;
    if (ok) job->began = 1;
    pthread_mutex_unlock(&core_lock);
    return ok ? 0 : -1;
}

/* A timeout or reset ends the body with -1, a clean end with 0 (over HTTPS too, see https.c) */
static ssize_t body_read(struct media_job *job, int fd, void *buf, size_t len)
{
    ssize_t r;
    do r = read(fd, buf, len); while (r < 0 && errno == EINTR);
    if (r < 0) {
        job->failed = 1;
        if (errno == EAGAIN || errno == EWOULDBLOCK) fprintf(stderr, "media: nothing came for %d s\n", media_wait_s());
    }
    return r;
}

/* Let go of: the decoders stop.  A shut socket still hands over what it had buffered, and play_mp3 decodes what it read
 * ahead (up to 32 KB), which went into the queue after cancel() and before the next run's reply */
static int job_gone(struct media_job *job)
{
    pthread_mutex_lock(&core_lock); int gone = job->aborted; pthread_mutex_unlock(&core_lock);
    return gone;
}

static int feed(struct media_job *job, const void *pcm, size_t len)        /* queue with back pressure */
{
    pthread_mutex_lock(&core_lock);
    int result = job->aborted ? -1 : core_tts_data(pcm, len);   /* let go of while its read waited */
    pthread_mutex_unlock(&core_lock);
    if (result < 0) return -1;
    while (core_tts_queued() > 256 * 1024 && !core_tts_flushing() && !job_gone(job)) usleep(50000);
    return 0;
}

static size_t body_read_limit(long long length, long long body, size_t size)
{
    if (length < 0) return size;
    if (body >= length) return 0;
    return length - body < (long long)size ? (size_t)(length - body) : size;
}

/* A job let go of by cancel() or media_stop_early() can still read its socket while the next job decodes. */
static int play_wav(struct media_job *job, int fd, long long body, long long content_len, uint32_t riff_len)
{
    unsigned char ck[8], fmt[16], buf[8192]; unsigned rate = 0, ch = 0, bits = 0;
    uint32_t data_len;
    for (;;) {
        if (body_read_limit(content_len, body, sizeof ck) < sizeof ck || read_full(fd, ck, sizeof ck) != (ssize_t)sizeof ck) return -1;
        body += sizeof ck;
        uint32_t len; memcpy(&len, ck + 4, 4);
        if (!memcmp(ck, "data", 4)) { data_len = len; break; }
        if (!memcmp(ck, "fmt ", 4) && len >= 16) {
            if (body_read_limit(content_len, body, sizeof fmt) < sizeof fmt || read_full(fd, fmt, sizeof fmt) != (ssize_t)sizeof fmt) return -1;
            body += sizeof fmt;
            ch = fmt[2] | fmt[3] << 8; memcpy(&rate, fmt + 4, 4); bits = fmt[14] | fmt[15] << 8; len -= 16;
        }
        for (uint64_t left = (uint64_t)len + (len & 1); left; ) {
            size_t limit = body_read_limit(content_len, body, left < sizeof buf ? (size_t)left : sizeof buf);
            if (!limit) return -1;
            ssize_t r = read(fd, buf, limit);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) return -1;
            left -= r; body += r;
        }
    }
    if (bits != 16 || !rate || !ch) { fprintf(stderr, "media: unsupported WAV (%u Hz, %u ch, %u bit)\n", rate, ch, bits); return -1; }
    /* Home Assistant's Wyoming TTS streams after a header that describes an empty WAV. A sized RIFF
     * that includes bytes beyond a zero-length data chunk accounts for trailing chunks, not PCM. */
    int empty_riff = riff_len > 0 && riff_len < 0x7fff0000u && riff_len != (uint64_t)(body - 8);
    int fixed = data_len < 0x7fff0000u && (data_len > 0 || empty_riff);
    if ((fixed && !data_len) || (!fixed && content_len >= 0 && body >= content_len)) {
        fprintf(stderr, "media: empty WAV\n");
        return -1;
    }
    int began = 0;
    size_t odd = 0, total = 0, frame = 2 * ch;
    ssize_t r = 0;
    while (!core_tts_flushing() && !job_gone(job)) {
        size_t len = body_read_limit(content_len, body, sizeof buf - odd);
        if (fixed && len > data_len - total - odd) len = data_len - total - odd;
        if (!len) break;
        r = read(fd, buf + odd, len);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        body += r;
        size_t n = odd + r, use = n - n % frame;
        if (use) {
            if (!began) {
                fprintf(stderr, "media: WAV %u Hz x%u\n", rate, ch);
                if (tts_begin(job, rate, ch) < 0) return -1;
                began = 1;
            }
            if (feed(job, buf, use) < 0) return -1;
            total += use;
        }
        odd = n - use; memmove(buf, buf + use, odd);
    }
    if (!began) fprintf(stderr, "media: empty WAV\n");
    int complete = !odd && (fixed ? total == data_len : (content_len < 0 || body == content_len));
    return began && r >= 0 && total && complete && !core_tts_flushing() ? 0 : -1;
}

/* Home Assistant sends TTS announcements as they come from the TTS engine, usually MP3 (it only asks for WAV once a
 * voice pipeline has run), so that has to play too. */
static int id3_has_footer(const unsigned char *tag)
{
    return tag[3] >= 4 && (tag[5] & 0x10);
}

/* A complete ID3v2 header or footer advertises its size in four synchsafe bytes. */
static size_t id3_tag_size(const unsigned char *tag)
{
    if (tag[3] == 0xff || tag[4] == 0xff) return 0;
    size_t size = 0;
    for (int i = 6; i < 10; i++) {
        if (tag[i] & 0x80) return 0;
        size = (size << 7) | tag[i];
    }
    return 10 + size + (id3_has_footer(tag) ? 10 : 0);
}

static uint32_t le32(const unsigned char *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t mp3_be32(const unsigned char *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int id3_footer_matches(const unsigned char *header, const unsigned char *footer)
{
    return !memcmp(header, "ID3", 3) && !memcmp(footer, "3DI", 3) && !memcmp(header + 3, footer + 3, 7);
}

static int ape_tag_valid(const unsigned char *tag)
{
    static const unsigned char reserved[8] = {0};
    uint32_t version = le32(tag + 8);
    return !memcmp(tag, "APETAGEX", 8) && (version == 1000 || version == 2000) &&
           le32(tag + 12) >= 32 && !memcmp(tag + 24, reserved, sizeof reserved);
}

static uint64_t lyrics3v2_size(const unsigned char *p, size_t n)
{
    if (n < 15 || memcmp(p + n - 9, "LYRICS200", 9)) return 0;
    uint64_t size = 0;
    for (size_t i = n - 15; i < n - 9; i++) {
        unsigned char c = p[i];
        if (c < '0' || c > '9') return 0;
        size = size * 10 + (c - '0');
    }
    return size >= 11 ? size + 15 : 0;
}

/* Return the bytes before verified trailing tags. Footer-only APE and Lyrics3v2 can span a discarded prefix. */
static size_t mp3_strip_trailing_tags(const unsigned char *p, size_t n, uint64_t *discarded, int lyrics_begin)
{
    while (n) {
        uint64_t lyrics_size;
        if (n >= 128 && !memcmp(p + n - 128, "TAG", 3)) {
            n -= 128;
            if (n >= 227 && !memcmp(p + n - 227, "TAG+", 4)) n -= 227;
        } else if (n >= 32 && !memcmp(p + n - 32, "APETAGEX", 8)) {
            const unsigned char *footer = p + n - 32;
            uint32_t flags = le32(footer + 20);
            int header = (flags & (1u << 31)) != 0;
            uint64_t total = (uint64_t)le32(footer + 12) + (header ? 32u : 0u);
            if (!ape_tag_valid(footer) || (flags & (1u << 29))) break;
            if (total > n) {
                if (!header && discarded && total - n == *discarded) { *discarded = 0; return 0; }
                break;
            }
            if (header && memcmp(p + n - (size_t)total, "APETAGEX", 8)) break;
            n -= (size_t)total;
        } else if (n >= 20 && !memcmp(p + n - 10, "3DI", 3)) {
            const unsigned char *footer = p + n - 10;
            size_t size = id3_tag_size(footer);
            if (!id3_has_footer(footer) || size < 20 || size > n || !id3_footer_matches(p + n - size, footer)) break;
            n -= size;
        } else if ((lyrics_size = lyrics3v2_size(p, n))) {
            if (lyrics_size > n) {
                if (lyrics_begin && discarded && lyrics_size - n == *discarded) { *discarded = 0; return 0; }
                break;
            }
            if (memcmp(p + n - (size_t)lyrics_size, "LYRICSBEGIN", 11)) break;
            n -= (size_t)lyrics_size;
        } else if (n >= 20 && !memcmp(p + n - 9, "LYRICSEND", 9)) {
            size_t limit = n < 5120 ? n : 5120;
            size_t back = 20;
            while (back <= limit && memcmp(p + n - back, "LYRICSBEGIN", 11)) back++;
            if (back > limit) break;
            n -= back;
        } else break;
    }
    return n;
}

struct mp3_input {
    unsigned char buf[32768];
    size_t offset, n;
    long long length, body;
};

/* Skip a sized tag without growing the decoder's buffer. Its footer may straddle two reads. */
static int mp3_read_tag(struct media_job *job, int fd, struct mp3_input *in, uint64_t size,
                        unsigned char *footer, size_t footer_len)
{
    size_t buffered = size <= in->n ? (size_t)size : in->n;
    uint64_t left = size - buffered;
    if (in->length >= 0 && left > (uint64_t)(in->length - in->body)) return -1;
    uint64_t footer_offset = size - footer_len;
    size_t cached = buffered > footer_offset ? (size_t)(buffered - footer_offset) : 0;
    if (cached) memcpy(footer, in->buf + in->offset + (size_t)footer_offset, cached);
    size_t last = footer_len - cached;
    unsigned char scratch[4096];
    for (uint64_t remaining = left - last; remaining;) {
        size_t chunk = remaining < sizeof scratch ? (size_t)remaining : sizeof scratch;
        if (core_tts_flushing() || job_gone(job) || read_full(fd, scratch, chunk) != (ssize_t)chunk) return -1;
        remaining -= chunk;
    }
    if (last && read_full(fd, footer + cached, last) != (ssize_t)last) return -1;
    in->offset += buffered; in->n -= buffered; in->body += (long long)left;
    return 0;
}

/* 1 if a tag was skipped, 0 if there is no complete recognized header, -1 for a bad tag. */
static int mp3_skip_tag(struct media_job *job, int fd, struct mp3_input *in)
{
    const unsigned char *p = in->buf + in->offset;
    unsigned char footer[32];
    if (in->n >= 10 && !memcmp(p, "ID3", 3)) {
        size_t size = id3_tag_size(p), footer_len = id3_has_footer(p) ? 10 : 0;
        if (!size || mp3_read_tag(job, fd, in, size, footer, footer_len) < 0 ||
            (footer_len && !id3_footer_matches(p, footer))) return -1;
        return 1;
    }
    if (in->n >= 32 && !memcmp(p, "APETAGEX", 8) && (le32(p + 20) & (1u << 29))) {
        uint32_t size = le32(p + 12);
        if (!ape_tag_valid(p) || mp3_read_tag(job, fd, in, 32u + (uint64_t)size, footer, sizeof footer) < 0 ||
            !ape_tag_valid(footer) || memcmp(p + 8, footer + 8, 8) || (le32(footer + 20) & (1u << 29))) return -1;
        return 1;
    }
    return 0;
}

static int mp3_xing_at(const unsigned char *p, size_t n, size_t offset, uint32_t *frames, uint32_t *bytes)
{
    if (n >= offset + 8 && (!memcmp(p + offset, "Xing", 4) || !memcmp(p + offset, "Info", 4))) {
        uint32_t flags = mp3_be32(p + offset + 4);
        offset += 8;
        if (flags & 1) {
            if (n < offset + 4) return 0;
            *frames = mp3_be32(p + offset);
            offset += 4;
        }
        if ((flags & 2) && n >= offset + 4) *bytes = mp3_be32(p + offset);
        return 1;
    }
    return 0;
}

/* The first Layer III frame may declare the complete stream's frame and byte counts. */
static int mp3_info_frame(const unsigned char *p, size_t n, uint32_t *frames, uint32_t *bytes)
{
    if (HDR_GET_LAYER(p) != 1) return 0;
    size_t side = HDR_TEST_MPEG1(p) ? (HDR_IS_MONO(p) ? 17 : 32) : (HDR_IS_MONO(p) ? 9 : 17);
    /* LAME uses the same offset with or without a CRC. Other encoders may count the CRC. */
    if (mp3_xing_at(p, n, HDR_SIZE + side, frames, bytes) ||
        (HDR_IS_CRC(p) && mp3_xing_at(p, n, HDR_SIZE + 2 + side, frames, bytes))) return 1;
    if (n >= 54 && !memcmp(p + 36, "VBRI", 4)) {
        *bytes = mp3_be32(p + 46); *frames = mp3_be32(p + 50);
        return 1;
    }
    return 0;
}

/* A short clip can meet a trailer before minimp3 has seen enough frames to lock on. */
static int mp3_find_short_chain(const unsigned char *p, size_t n, size_t *prefix, size_t *frame)
{
    size_t off = 0;
    while (off < n && !p[off]) off++;
    if (n - off < HDR_SIZE || !hdr_valid(p + off)) return 0;
    int bytes = hdr_frame_bytes(p + off, 0);
    if (bytes <= 0) return 0;
    size_t first = (size_t)bytes + hdr_padding(p + off);
    if (first > n - off) return 0;

    size_t pos = off + first;
    unsigned frames = 1;
    while (n - pos >= HDR_SIZE && hdr_compare(p + off, p + pos)) {
        size_t next = (size_t)hdr_frame_bytes(p + pos, 0) + hdr_padding(p + pos);
        if (!next || next > n - pos) break;
        pos += next;
        frames++;
    }
    if (frames == 1 && !(n - pos >= 10 && !memcmp(p + pos, "ID3", 3) && id3_tag_size(p + pos)) &&
                    !(n - pos >= 32 && ape_tag_valid(p + pos)) &&
                    !(n - pos >= 11 && !memcmp(p + pos, "LYRICSBEGIN", 11))) return 0;
    *prefix = off;
    *frame = first;
    return 1;
}

static int play_mp3(struct media_job *job, int fd, const unsigned char *head, size_t have, long long content_len)
{
    struct {
        struct mp3_input in;
        mp3dec_t dec;
        mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME], info_pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
        size_t info_bytes;
        int info_hz, info_ch;
    } *m = calloc(1, sizeof *m);
    if (!m) return -1;
    struct mp3_input *input = &m->in;
    memcpy(input->buf, head, have);
    input->n = have; input->body = have; input->length = content_len;
    int began = 0, eof = 0, fed = 0, err = mp3_skip_tag(job, fd, input) < 0;
    uint32_t declared_frames = 0, declared_bytes = 0;
    uint64_t mpeg_frames = 0, mpeg_bytes = 0, tail_discarded = 0;
    int lyrics_begin = 0;
    while (!err && !core_tts_flushing() && !job_gone(job)) {
        unsigned char *in = input->buf + input->offset;
        size_t n = input->n;
        int synced = m->dec.header[0] == 0xff;
        size_t frame = 0, prefix = 0;
        if (synced && !tail_discarded && n >= HDR_SIZE && hdr_compare(m->dec.header, in)) {
            int size = hdr_frame_bytes(in, m->dec.free_format_bytes);
            if (size > 0) {
                size += hdr_padding(in);
                if (n >= (size_t)size) frame = size;
            }
        } else {
            if (synced && !tail_discarded) {
                int skipped = mp3_skip_tag(job, fd, input);
                if (skipped < 0) { err = 1; break; }
                if (skipped) continue;
            }
            size_t probe_len = n;
            if (eof) {
                probe_len = mp3_strip_trailing_tags(in, n, &tail_discarded, lyrics_begin);
                if (synced && !probe_len && !tail_discarded) break;
            }
            /* The probe finds sync without changing the live decoder or discarding an incomplete frame. */
            if (!tail_discarded && probe_len >= HDR_SIZE && (!synced || eof || n == sizeof input->buf)) {
                mp3dec_t probe = m->dec;
                mp3dec_frame_info_t info;
                if (mp3dec_decode_frame(&probe, in, (int)probe_len, NULL, &info) > 0) {
                    m->dec = probe;
                    prefix = info.frame_offset;
                    frame = info.frame_bytes - info.frame_offset;
                }
            }
            if (!frame && !synced && (eof || n == sizeof input->buf))
                mp3_find_short_chain(in, probe_len, &prefix, &frame);
        }
        if (frame) {
            mp3dec_frame_info_t info;
            int is_info = !mpeg_frames && mp3_info_frame(in + prefix, frame, &declared_frames, &declared_bytes);
            int samples = mp3dec_decode_frame(&m->dec, in + prefix, (int)frame, m->pcm, &info);
            if (!m->dec.header[0]) { err = 1; break; }
            mpeg_frames++; mpeg_bytes += frame;
            if (samples > 0) {
                size_t bytes = (size_t)samples * info.channels * sizeof *m->pcm;
                if (is_info) {
                    /* Keep the same PCM prefix for a real clip, but wait for an audio frame before opening playback. */
                    memcpy(m->info_pcm, m->pcm, bytes);
                    m->info_bytes = bytes; m->info_hz = info.hz; m->info_ch = info.channels;
                } else {
                    if (!began) {
                        fprintf(stderr, "media: MP3 %d Hz x%d\n", info.hz, info.channels);
                        if (tts_begin(job, info.hz, info.channels) < 0) { err = 1; break; }
                        began = 1;
                        if (m->info_bytes && m->info_hz == info.hz && m->info_ch == info.channels &&
                            feed(job, m->info_pcm, m->info_bytes) < 0) { err = 1; break; }
                        m->info_bytes = 0;
                    }
                    if (feed(job, m->pcm, bytes) < 0) { err = 1; break; }
                    fed = 1;
                }
            }
            input->offset += prefix + frame;
            input->n -= prefix + frame;
            continue;
        }
        if (eof) { err = n != 0 || tail_discarded != 0; break; }
        if (n == sizeof input->buf) {
            if (synced) {
                if (!tail_discarded && !memcmp(in, "LYRICSBEGIN", 11)) lyrics_begin = 1;
                tail_discarded += n / 2;
            }
            in += n / 2; n /= 2;
        }
        if (in != input->buf) memmove(input->buf, in, n);
        input->offset = 0; input->n = n;
        size_t limit = body_read_limit(content_len, input->body, sizeof input->buf - n);
        if (!limit) { eof = 1; continue; }
        ssize_t r = read(fd, input->buf + n, limit);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) { err = 1; break; }
        if (!r) eof = 1;
        input->n += r; input->body += r;
    }
    if (!began) fprintf(stderr, "media: no MP3 audio found\n");
    /* Encoders differ on whether the frame count includes the metadata frame itself. */
    int complete = (content_len < 0 || input->body == content_len) &&
                   (!declared_frames || mpeg_frames >= declared_frames) &&
                   (!declared_bytes || mpeg_bytes >= declared_bytes);
    free(m);
    return began && !err && fed && complete && !core_tts_flushing() ? 0 : -1;
}

/* FLAC: what Home Assistant's Voice PE decodes besides MP3, so integrations announce in it (Voice Alarms streams its
 * alarm as FLAC paced in real time, wav is refused there).  dr_flac (sendspin.c has its implementation) reads the
 * socket through these: a read waits for the bytes asked for or the end (dr_flac's 4096: under a frame of an
 * uncompressed stream, seconds of a compressed silence), a seek is only ever forward (metadata blocks skipped by
 * reading past them), the header's first bytes come from the sniff in play_url.
 *
 * The metadata blocks' headers are read here as they pass, before dr_flac sees them: a SEEKTABLE is handed on as
 * PADDING (its type byte rewritten), since dr_flac allocates room for every seek point of one (a 16 MB block: ~22 MB)
 * and loads it by seeking back, which a socket cannot do anyway; and a STREAMINFO of more than two channels ends the
 * stream there (dr_flac would size its buffers for eight), as anything else we would not play. */
struct flac_src {
    struct media_job *job; int fd; const unsigned char *head; size_t have, used; long long pos;
    long long next, ch_at; unsigned char hdr[4]; int refused, ended, seektable;   /* next: the next block header's place */
};
static int flac_look(struct flac_src *f, unsigned char *b, long long at)    /* one byte at stream offset at; 0: refused */
{
    if (at == f->ch_at && ((b[0] >> 1) & 7) + 1 > 2) {           /* STREAMINFO's byte 12: channels - 1 in bits 1-3 */
        fprintf(stderr, "media: FLAC of %d channels: not played\n", ((b[0] >> 1) & 7) + 1);
        return 0;
    }
    if (at < f->next || at >= f->next + 4) return 1;
    if (at == f->next && (b[0] & 0x7F) == 3) { b[0] = (unsigned char)((b[0] & 0x80) | 1); f->seektable = 1; }   /* SEEKTABLE -> PADDING */
    f->hdr[at - f->next] = b[0];
    if (at == f->next + 3) {
        long long len = (long long)f->hdr[1] << 16 | f->hdr[2] << 8 | f->hdr[3];
        if ((f->hdr[0] & 0x7F) == 0) f->ch_at = f->next + 4 + 12;
        if (f->seektable) { LOGT(LOG_REQUESTS, "media: FLAC's seek table (%lld bytes) passed over\n", len); f->seektable = 0; }
        f->next = f->hdr[0] & 0x80 ? 1LL << 62 : f->next + 4 + len;   /* (after the last one: frames, no header) */
    }
    return 1;
}
static size_t flac_read(void *u, void *out, size_t n)
{
    struct flac_src *f = u; size_t got = 0;
    if (f->refused) return 0;
    while (got < n && f->used < f->have) ((unsigned char *)out)[got++] = f->head[f->used++];
    /* body_read: a signal is no end, and a stall past the read limit marks the job failed, so a streamed reply is
     * fetched again at TTS_END.  ended: dr_flac asks again after a short read, and what came late would play now and
     * once more with that second fetch */
    while (got < n && !f->ended) {
        ssize_t r = body_read(f->job, f->fd, (unsigned char *)out + got, n - got);
        if (r <= 0) f->ended = 1; else got += (size_t)r;
    }
    for (size_t i = 0; i < got; i++)
        if (!flac_look(f, (unsigned char *)out + i, f->pos + (long long)i)) { f->refused = 1; return 0; }
    f->pos += (long long)got;
    return got;
}
static drflac_bool32 flac_seek(void *u, int off, drflac_seek_origin origin)
{
    struct flac_src *f = u; long long to = origin == DRFLAC_SEEK_CUR ? f->pos + off : origin == DRFLAC_SEEK_SET ? off : -1;
    unsigned char sink[1024];
    if (to < f->pos) return DRFLAC_FALSE;                   /* a socket: never back, never from its end */
    while (f->pos < to) { size_t k = (size_t)(to - f->pos < (long long)sizeof sink ? to - f->pos : (long long)sizeof sink); if (flac_read(f, sink, k) != k) return DRFLAC_FALSE; }
    return DRFLAC_TRUE;
}
static drflac_bool32 flac_tell(void *u, drflac_int64 *at) { *at = ((struct flac_src *)u)->pos; return DRFLAC_TRUE; }

static int play_flac(struct media_job *job, int fd, const unsigned char *head, size_t have)
{
    struct flac_src src = { job, fd, head, have, 0, 0, 4, -1, { 0 }, 0, 0, 0 };
    drflac *f = drflac_open(flac_read, flac_seek, flac_tell, &src, NULL);
    if (!f) { if (!src.refused) fprintf(stderr, "media: not a FLAC stream it can read\n"); return -1; }
    unsigned rate = f->sampleRate, ch = f->channels;
    drflac_int16 pcm[4096 * 2]; drflac_uint64 n, frames = 0;
    if (ch < 1 || ch > 2 || !rate) fprintf(stderr, "media: unsupported FLAC (%u Hz, %u ch)\n", rate, ch);
    /* a stream that ends inside a metadata block opens all the same (dr_flac takes that block for the last one), and was
     * reported as played: opening reads no further than the metadata, so an end by now is one inside it */
    else if (src.ended) fprintf(stderr, "media: the FLAC ended in its header\n");
    /* begun at the FLAC header: a reply whose audio is still rendered is "stop"ped as one that plays, and fetched
     * again at TTS_END should it stall (media_thread) */
    else if (tts_begin(job, rate, ch) == 0) {
        LOGT(LOG_REQUESTS, "media: FLAC %u Hz x%u, %u bit\n", rate, ch, f->bitsPerSample);
        while (!core_tts_flushing() && !job_gone(job) && (n = drflac_read_pcm_frames_s16(f, 4096, pcm)) > 0) {
            if (feed(job, pcm, (size_t)n * ch * 2) < 0) { frames = 0; break; }
            frames += n;
        }
    }
    int complete = frames && (!f->totalPCMFrameCount || frames == f->totalPCMFrameCount);
    drflac_close(f);
    return complete && !job->failed && !src.refused && !core_tts_flushing() ? 0 : -1;
}

static int play_url(struct media_job *job, int fd, long long content_len)
{
    unsigned char h[12];
    if (body_read_limit(content_len, 0, sizeof h) < sizeof h || read_full(fd, h, sizeof h) != (ssize_t)sizeof h) {
        fprintf(stderr, "media: empty response\n"); return -1;
    }
    if (!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) return play_wav(job, fd, sizeof h, content_len, le32(h + 4));
    if (!memcmp(h, "ID3", 3)) {
        size_t total = id3_tag_size(h);
        if (!total || (content_len >= 0 && total > (uint64_t)content_len)) return -1;
        size_t keep = total < sizeof h ? sizeof h - total : 0;
        if (keep) memmove(h, h + total, keep);
        for (size_t left = keep ? 0 : total - sizeof h; left; ) {
            unsigned char sink[4096]; size_t k = left < sizeof sink ? left : sizeof sink;
            if (read_full(fd, sink, k) != (ssize_t)k) return -1;
            left -= k;
        }
        if (content_len >= 0) content_len -= (long long)total;
        if (read_full(fd, h + keep, sizeof h - keep) != (ssize_t)(sizeof h - keep)) return -1;
    }
    if (!memcmp(h, "fLaC", 4)) return play_flac(job, fd, h, sizeof h);
    if (!memcmp(h, "OggS", 4)) { fprintf(stderr, "media: Ogg is not supported, only WAV, FLAC and MP3\n"); return -1; }
    return play_mp3(job, fd, h, sizeof h, content_len);
}

static void *media_thread(void *arg)
{
    struct media_job *job = arg; int ok = 0;
    for (int i = job->reply_gen ? 1 : 0; i < 2; i++) {
        const char *url = i ? job->url : job->chime;
        pthread_mutex_lock(&core_lock); int gone = job->aborted; pthread_mutex_unlock(&core_lock);
        if (!url[0] || gone || core_tts_flushing()) continue;      /* gone: not the message after its chime either */
        struct https_stream *stream; long long content_len;
        int fd = http_get(job, url, &stream, &content_len);
        if (fd < 0) continue;
        int rc = job_gone(job) ? -1 : play_url(job, fd, content_len);
        if (media_job_close_io(job, fd, stream) < 0) rc = -1;
        if (i == 1 && rc == 0) ok = 1;
    }
    pthread_mutex_lock(&core_lock);
    if (job->aborted) {                 /* let go of: a new run and its reply, or new media, may be under way already */
        pthread_mutex_unlock(&core_lock);
        free(job);
        return NULL;
    }
    int began = job->began;
    if (media_cur == job) media_cur = NULL;
    if (core_tts_flushing()) ok = 0;
    if (!ok) {
        /* RUN_END can precede this result. The fallback belongs to the fetch, even
         * if a passive wake run has already replaced the Assist run's URL. */
        if (job->reply_gen == turn_gen && job->fallback[0] && tts_failed_gen != turn_gen &&
            !core_tts_flushing() && !pending_reply.active) {
            LOGT(LOG_REQUESTS, "media: early reply failed, retrying the final reply\n");
            queue_reply(job->fallback, job->reply_gen, job->announce_fd);
        } else fetch_failed(job->reply_gen);
        if (began && esphome_reply_retrying()) reply_retiring = 1;
    }
    if (job->announce) {
        announce_ok = ok;
        if (job->start_conversation && ok && !core_muted() && va_fd >= 0 && job->va_gen && job->va_gen == va_sub_gen) {
            announce_conv = 1;
            core_restart_after();
        }
        if (!began) finish_announcement(0);
    }
    if (!began) {
        media_finish_unplayed();
        /* With no audio there is no Q_STOP to launch the queued final fetch. */
        esphome_played_ready();
    } else {
        if (!ok) core_tts_flush();
        core_tts_end();                 /* played() below finishes the job once the audio is out */
    }
    pthread_mutex_unlock(&core_lock);
    free(job);
    return NULL;
}

/* Lock held. url0 is the optional chime, url1 the media. A reply_gen of zero denotes an independent announcement
 * or play_media. The media flag selects music volume (main.c); speech uses the reply volume. */
static void media_start(const char *url0, const char *url1, int announce, int start_conversation, unsigned reply_gen, int media, int resp_fd)
{
    if (reply_gen && core_voice_is(&proto_esphome) && atomic_load(&media_busy) && reply_retiring && !pending_reply.active) {
        queue_reply(url1, reply_gen, resp_fd);
        return;
    }
    struct media_job *job = calloc(1, sizeof *job); pthread_t t;
    if (!job) {
        fetch_failed(reply_gen);
        if (announce) send_announce_finished(resp_fd, 0);
        return;
    }
    /* Independent playback can borrow the speaker, never the microphone. */
    int allowed = core_voice_is(&proto_esphome) || (!reply_gen && !start_conversation && core_wyoming_idle());
    if (!allowed || atomic_exchange(&media_busy, 1)) {
        log_private("media: busy, dropped %s", url1);
        fetch_failed(reply_gen);
        if (announce) send_announce_finished(resp_fd, 0);
        free(job); return;
    }
    job->start_gen = turn_gen;
    if (!reply_gen && core_state() == LISTENING) { esphome_cancel_turn_follow_up(); core_pipeline_finish(); }
    if (!reply_gen) snprintf(job->chime, sizeof job->chime, "%s", url0);
    snprintf(job->url, sizeof job->url, "%s", url1);
    job->announce = announce; job->media = media; job->fd = -1;
    job->start_conversation = start_conversation && !core_muted() && va_fd >= 0;
    job->va_gen = job->start_conversation ? va_sub_gen : 0;
    job->announce_fd = announce ? resp_fd : -1;
    job->reply_gen = reply_gen;
    media_cur = job;
    announcing = announce; announce_fd = job->announce_fd; announce_ok = 0; announce_conv = 0;
    media_reply_gen = reply_gen; media_reply_failed = 0; reply_retiring = 0; media_playing = 1; send_mp_state();
    /* private, as every media address: a reply's (tts_proxy/<token>) fetches what was answered, a media source's
     * carries its signature (authSig) */
    log_private("media: %s%s", announce ? "announce " : "", url1);
    int error = pthread_create(&t, NULL, media_thread, job);
    if (!error) { pthread_detach(t); return; }
    fprintf(stderr, "media: could not start fetch: %s\n", strerror(error));
    fetch_failed(reply_gen);
    if (announce) finish_announcement(0);
    media_cur = NULL;
    free(job);
    media_finish_unplayed();
}

/* The old reply's flush has cleared. A queued reply can now feed the speaker. */
void esphome_played_ready(void)
{
    if (!pending_reply.active) return;
    struct pending_reply reply = pending_reply;
    pending_reply = (struct pending_reply){0};
    media_start("", reply.url, 1, 0, reply.gen, 0, reply.resp_fd);
}

/* ---------------------------------------------------------------- bluetooth proxy
 * Home Assistant subscribes to raw advertisements and parses them itself.  The radio scans only while someone is
 * subscribed.  Active scanning (scan requests, so names from scan responses) is the default, like ESPHome's; Home
 * Assistant can switch the mode (not kept across restarts, it sets it again).
 * Connections: Home Assistant asks for a free slot (connections free), connects, fetches the services once and caches
 * them, then reads, writes, subscribes and pairs.  Answers go to every client that uses the proxy (subscribed, or sent a
 * request).  When the last one leaves,
 * its connections are closed, as ESPHome does. */

static int ble_mode = BLE_ACTIVE;       /* lock held */

/* The proxy only while its feature is on (issue #152).  Off, the device info names none and every request of it is
 * refused; switching it closes the links (entities_changed), and the last client leaving ends the scan and the
 * connections below, as Home Assistant leaving does */
static int bt_proxy(void) { return ble_present() && settings_bt_proxy(); }

static int ble_subscribers(void)        /* lock held */
{
    int n = 0;
    for (int i = 0; i < MAX_CLIENTS; i++) n += clients[i].fd >= 0 && clients[i].ble;
    return n;
}

static void ble_update(void) { ble_scan(ble_subscribers() > 0, ble_mode == BLE_ACTIVE); }      /* lock held */

static void send_ble(unsigned type, const struct pb *b)                                        /* lock held */
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].ble) send_to(clients[i].fd, type, b);
}

static void send_scanner_state(void)    /* lock held */
{
    PB(b, 16);
    pb_uint(&b, 1, ble_scanning() ? BLE_RUNNING : BLE_IDLE); pb_uint(&b, 2, ble_mode); pb_uint(&b, 3, ble_mode);
    send_ble(BLE_SCANNER_STATE, &b);
}

static void ble_changed(void) { pthread_mutex_lock(&core_lock); send_scanner_state(); pthread_mutex_unlock(&core_lock); }

static void send_gatt(unsigned type, const struct pb *b)                                      /* lock held */
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && (clients[i].ble || clients[i].ble_free || clients[i].ble_user)) send_to(clients[i].fd, type, b);
}

static void send_slots(int to_asker)    /* lock held */
{
    PB(b, 64); uint64_t a[BLE_MAX_CONN]; int n = ble_connections(a);
    pb_uint(&b, 1, BLE_MAX_CONN - n); pb_uint(&b, 2, BLE_MAX_CONN);
    if (n) { PB(al, 40); for (int i = 0; i < n; i++) pb_varint(&al, a[i]); pb_msg(&b, 3, &al); }    /* packed */
    if (to_asker) { send_msg(BLE_CONN_FREE, &b); return; }
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].ble_free) send_to(clients[i].fd, BLE_CONN_FREE, &b);
}

static void ble_slots(void) { pthread_mutex_lock(&core_lock); send_slots(0); pthread_mutex_unlock(&core_lock); }

static void ble_connection(uint64_t addr, int connected, unsigned mtu, int error)
{
    PB(b, 32);
    pb_uint(&b, 1, addr); pb_uint(&b, 2, connected); pb_uint(&b, 3, mtu); pb_uint(&b, 4, error);
    pthread_mutex_lock(&core_lock); send_gatt(BLE_CONNECTION, &b); pthread_mutex_unlock(&core_lock);
}

static void pb_uuid(struct pb *b, int f, const uint64_t u[2])  /* repeated uint64, packed */
{
    PB(v, 20); pb_varint(&v, u[0]); pb_varint(&v, u[1]); pb_msg(b, f, &v);
}

/* one message per service, like ESPHome: a big database would not fit into one */
static void ble_db(uint64_t addr, const struct ble_db *db)
{
    static unsigned char buf[8000], sb[7900], cb[1200], db_[64];
    pthread_mutex_lock(&core_lock);
    for (int s = 0; s < db->nsvc; s++) {
        const struct ble_svc *sv = &db->svc[s]; struct pb m = { buf, 0, sizeof buf, 0 }, sm = { sb, 0, sizeof sb, 0 };
        pb_uuid(&sm, 1, sv->uuid); pb_uint(&sm, 2, sv->start);
        int cut = 0;                    /* what does not fit is left out whole: a field cut off inside would make the
                                         * message unreadable, and Home Assistant drops a link on that (pb.h) */
        for (int c = sv->first; c < sv->first + sv->n; c++) {
            const struct ble_chr *ch = &db->chr[c]; struct pb cm = { cb, 0, sizeof cb, 0 };
            pb_uuid(&cm, 1, ch->uuid); pb_uint(&cm, 2, ch->handle); pb_uint(&cm, 3, ch->props);
            for (int d = ch->first; d < ch->first + ch->n; d++) {
                struct pb dm = { db_, 0, sizeof db_, 0 };
                pb_uuid(&dm, 1, db->dsc[d].uuid); pb_uint(&dm, 2, db->dsc[d].handle);
                if (dm.over || !pb_fits(&cm, 4, dm.n)) { cut = 1; continue; }
                pb_msg(&cm, 4, &dm);
            }
            if (cm.over || !pb_fits(&sm, 3, cm.n)) { cut = 1; continue; }
            pb_msg(&sm, 3, &cm);
        }
        if (cut) fprintf(stderr, "bluetooth: service %d of %012llx too big, truncated\n", s, (unsigned long long)addr);
        pb_uint(&m, 1, addr); pb_msg(&m, 2, &sm);
        send_gatt(BLE_SERVICES, &m);
    }
    { PB(b, 16); pb_uint(&b, 1, addr); send_gatt(BLE_SERVICES_DONE, &b); }
    pthread_mutex_unlock(&core_lock);
}

static void ble_data(unsigned type, uint64_t addr, unsigned handle, const void *data, size_t len, int with_data)
{
    PB(b, 600);
    pb_uint(&b, 1, addr); pb_uint(&b, 2, handle); if (with_data) pb_bytes(&b, 3, data, len);
    pthread_mutex_lock(&core_lock); send_gatt(type, &b); pthread_mutex_unlock(&core_lock);
}

static void ble_read_cb(uint64_t a, unsigned h, const void *d, size_t n) { ble_data(BLE_READ, a, h, d, n, 1); }
static void ble_notify_cb(uint64_t a, unsigned h, const void *d, size_t n) { ble_data(BLE_NOTIFY_DATA, a, h, d, n, 1); }
static void ble_written_cb(uint64_t a, unsigned h) { ble_data(BLE_WRITTEN, a, h, NULL, 0, 0); }
static void ble_error_cb(uint64_t addr, unsigned handle, int error)
{
    PB(b, 32);
    pb_uint(&b, 1, addr); pb_uint(&b, 2, handle); pb_uint(&b, 3, error);
    pthread_mutex_lock(&core_lock); send_gatt(BLE_GATT_ERROR, &b); pthread_mutex_unlock(&core_lock);
}

static void on_ble_request(unsigned type, const unsigned char *p, const unsigned char *end)   /* lock held */
{
    struct pbf f; uint64_t addr = 0; unsigned kind = 0, handle = 0, addr_type = 0, flag = 0; const unsigned char *data = NULL; size_t len = 0;
    while (pb_next(&p, end, &f)) switch (f.field) {
        case 1: addr = f.v; break;
        case 2: if (type == BLE_DEVICE_REQ) kind = f.v; else handle = f.v; break;
        case 3: if (type == BLE_WRITE_DESC_REQ && f.data) { data = f.data; len = f.len; } else flag = f.v != 0; break;
        case 4: if (type == BLE_DEVICE_REQ) addr_type = f.v; else if (f.data) { data = f.data; len = f.len; } break;
    }
    switch (type) {
    case BLE_DEVICE_REQ:
        if (kind == BLE_REQ_DISCONNECT) ble_disconnect(addr);
        else if (kind == BLE_REQ_PAIR) ble_pair(addr);
        else if (kind == BLE_REQ_UNPAIR) ble_unpair(addr);
        else if (kind == BLE_REQ_CLEAR_CACHE) { PB(b, 24); pb_uint(&b, 1, addr); pb_uint(&b, 2, 1); send_msg(BLE_CACHE_CLEARED, &b); }
        else ble_connect(addr, addr_type);
        break;
    case BLE_SERVICES_REQ:   ble_services(addr); break;
    case BLE_READ_REQ: case BLE_READ_DESC_REQ: ble_read(addr, handle); break;
    case BLE_WRITE_REQ:      ble_write(addr, handle, data, len, flag); break;
    case BLE_WRITE_DESC_REQ: ble_write(addr, handle, data, len, 1); break;
    case BLE_NOTIFY_REQ: { PB(b, 24); pb_uint(&b, 1, addr); pb_uint(&b, 2, handle); send_msg(BLE_NOTIFY, &b); } break;     /* see BLE_FEATURES */
    }
}


static void ble_adverts(const struct ble_adv *a, int n)
{
    PB(b, BLE_BATCH * 64); PB(one, 64);
    for (int i = 0; i < n; i++) {
        one.n = 0; one.over = 0;
        pb_uint(&one, 1, a[i].addr); pb_sint(&one, 2, a[i].rssi); pb_uint(&one, 3, a[i].addr_type); pb_bytes(&one, 4, a[i].data, a[i].len);
        pb_msg(&b, 1, &one);
    }
    pthread_mutex_lock(&core_lock);
    send_ble(BLE_RAW_ADV, &b);
    pthread_mutex_unlock(&core_lock);
}

static void ble_pair_result(unsigned type, uint64_t addr, int ok, int error)
{
    PB(b, 32);
    pb_uint(&b, 1, addr); pb_uint(&b, 2, ok); pb_uint(&b, 3, error);
    pthread_mutex_lock(&core_lock); send_gatt(type, &b); pthread_mutex_unlock(&core_lock);
}
static void ble_paired_cb(uint64_t a, int ok, int e) { ble_pair_result(BLE_PAIRED, a, ok, e); }
static void ble_unpaired_cb(uint64_t a, int ok, int e) { ble_pair_result(BLE_UNPAIRED, a, ok, e); }

/* Bluetooth speaker: the pairing window opened, ran out or ended with a paired device */
static void bt_changed(void)
{
    pthread_mutex_lock(&core_lock);
    send_setting(KEY_BT_PAIRING); send_setting(KEY_BT_OUT_SEARCH); send_setting(KEY_BT_OUT); send_setting(KEY_BT_OUT_STATUS);
    pthread_mutex_unlock(&core_lock);
}
static void adb_changed(void) { pthread_mutex_lock(&core_lock); send_setting(KEY_ADB_WIFI); pthread_mutex_unlock(&core_lock); }
static void wifi_changed(void) { pthread_mutex_lock(&core_lock); send_setting(KEY_WIFI_MOTION); pthread_mutex_unlock(&core_lock); }
static void wifirssi_changed(void) { pthread_mutex_lock(&core_lock); send_setting(KEY_WIFI_SIGNAL); pthread_mutex_unlock(&core_lock); }
static void ultrasound_changed(void) { pthread_mutex_lock(&core_lock); send_setting(KEY_ULTRASOUND_MOTION); pthread_mutex_unlock(&core_lock); }
static void ambtemp_changed(void) { pthread_mutex_lock(&core_lock); send_setting(KEY_AMBIENT_TEMP); pthread_mutex_unlock(&core_lock); }
static void jack_changed(void) { pthread_mutex_lock(&core_lock); send_setting(KEY_AUDIO_JACK); pthread_mutex_unlock(&core_lock); }
static void update_changed(void) { pthread_mutex_lock(&core_lock); send_setting(KEY_UPDATE); pthread_mutex_unlock(&core_lock); }

static const struct ble_handler ble_handler = {
    .adverts = ble_adverts, .scan_changed = ble_changed, .slots_changed = ble_slots, .connection = ble_connection, .services = ble_db,
    .read = ble_read_cb, .written = ble_written_cb, .notify = ble_notify_cb, .error = ble_error_cb,
    .paired = ble_paired_cb, .unpaired = ble_unpaired_cb,
};

/* ---------------------------------------------------------------- core callbacks (lock held) */

static void pb_map(struct pb *b, int f, const char *k, const char *v)      /* HomeassistantServiceMap */
{
    PB(e, 400); pb_str(&e, 1, k); pb_str(&e, 2, v);
    pb_msg(b, f, &e);
}

/* The satellite entity is ours by MAC: Home Assistant keys the device on it, entity ids can be renamed.  The name
 * the phone chose goes in plain data, never into the template.
 * Home Assistant refuses an announcement while the satellite still plays one (SatelliteBusyError: a phone
 * reconnecting during "Disconnected from ..."), and still for a moment after our "finished", until its announce call
 * has unwound.  So one request at a time, latest wins: the next goes 1 s after the previous announcement ended, or
 * 15 s after its request if none came (Home Assistant dropped it), and not at all once 30 s old. */
static char bt_next[160];               /* lock held: waiting to be asked */
static long long bt_next_ms, bt_asked_ms, bt_free_ms;   /* lock held: queued at; last request out, no end yet (0: none); not before */

static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000; }

static void bt_ask(const char *msg)
{
    PB(b, 1024); char tpl[400], m[24]; size_t j = 0; int n = 0;
    for (const char *c = mac(); *c && j < sizeof m - 1; c++) m[j++] = tolower((unsigned char)*c);
    m[j] = 0;
    snprintf(tpl, sizeof tpl, "{%% for e in integration_entities('esphome') if e.startswith('assist_satellite.') and "
             "('mac', '%s') in (device_attr(e, 'connections') or []) %%}{{ e }}{%% endfor %%}", m);
    pb_str(&b, 1, "assist_satellite.announce");
    pb_map(&b, 2, "message", msg);
    pb_map(&b, 3, "entity_id", tpl);
    pb_map(&b, 3, "preannounce", "{{ false }}");    /* the chime already played here.  Plain data arrives as strings, and
                                                       the announce schema takes a real bool only: a template renders one */
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].actions) { send_to(clients[i].fd, HA_ACTION, &b); n++; }
    if (n) bt_asked_ms = now_ms();
    log_private("bluetooth: \"%s\" %-s", msg, n ? "asked of Home Assistant" : "not spoken: no client takes actions");
}

static void bt_try(void)                /* lock held */
{
    long long now = now_ms();
    if (!bt_next[0] || announcing || now < bt_free_ms || (bt_asked_ms && now - bt_asked_ms < 15000)) return;
    if (now - bt_next_ms < 30000) bt_ask(bt_next);
    bt_next[0] = 0;
}

static void *bt_thread(void *arg)
{
    (void)arg;
    for (;;) { usleep(200000); pthread_mutex_lock(&core_lock); bt_try(); pthread_mutex_unlock(&core_lock); }
    return NULL;
}

static void bt_device(const char *name, int on)
{
    static int started;
    if (!started) { pthread_t t; started = !pthread_create(&t, NULL, bt_thread, NULL); if (started) pthread_detach(t); }
    const struct bt_lang *l = settings_bt_lang();
    if (*name) snprintf(bt_next, sizeof bt_next, on ? l->on : l->off, name);
    else snprintf(bt_next, sizeof bt_next, "%s", on ? l->on_any : l->off_any);
    bt_next_ms = now_ms();
    bt_try();
    if (bt_next[0]) log_private("bluetooth: \"%s\" waits for the announcement before", bt_next);
}

static void announce_done(void) { bt_asked_ms = 0; bt_free_ms = now_ms() + 1000; }

static void audio(const void *pcm, size_t len);
static void end_audio(void);
static void abort_run(int keep_deferred);
static void abort_reply_fetch(int all_replies);

static void clear_queued_audio(void)
{
    free(queued_audio);
    queued_audio = NULL; queued_audio_len = 0; queued_audio_cap = 0;
}

int esphome_discard_queued(void)
{
    if (!start_queued) return 0;
    start_queued = 0; start_queued_end = 0;
    clear_queued_audio();
    run_active = 0; turn_open = 0;
    return 1;
}

static void clear_va_state(void)
{
    va_wake_audio = 0;
    esphome_clear_start_conversation();
    abort_reply_fetch(1);
    clear_cancelled(); error_ended = 0;
    start_in_flight = 0;
    start_queued = 0; start_queued_end = 0;
    clear_queued_audio();
    run_active = 0; run_progress = 0; turn_open = 0;
    tts_expected = TTS_NONE; tts_failed_gen = 0; tts_url[0] = 0; tts_url_refused = 0;
}

/* The writer's mutex is held. A completed write may still be waiting for the peer in TCP's send buffer. */
static int out_voice_pending(struct outq *q)
{
    if (q->voice_end > q->written) return 1;
    int unacked;
    return q->voice_end && ioctl(q->fd, TIOCOUTQ, &unacked) == 0 &&
           unacked > 0 && (uint64_t)unacked > q->written - q->voice_end;
}

static void out_discard(struct outq *q)              /* writer's mutex held */
{
    /* Discard the whole stream: skipping queued frames would break Noise's nonce order. */
    struct linger reset = { 1, 0 };
    setsockopt(q->fd, SOL_SOCKET, SO_LINGER, &reset, sizeof reset);
    q->dead = 1;
    shutdown(q->fd, SHUT_RDWR);
    pthread_cond_signal(&q->cv);
}

static void close_va_client(int fd, const char *why)
{
    int c = client_of(fd);
    if (c < 0) return;
    struct outq *q = clients[c].out;
    pthread_mutex_lock(&q->mu);
    int pending = out_voice_pending(q);
    if (pending) out_discard(q);
    pthread_mutex_unlock(&q->mu);
    if (!pending) {
        send_to(fd, DISCONNECT_REQ, NULL);
        /* Stop reads and let the writer send the disconnect on its normal drain deadline. */
        shutdown(fd, SHUT_RD);
    }
    clients[c].closing = 1;
    fprintf(stderr, "voice assistant: %s, closing voice link%s\n", why, pending ? " with pending voice frames" : "");
}

/* VA responses and events have no request ID. Retire the connection before accepting another subscriber. */
static void reset_va_link(const char *why, int lost_speech)
{
    int fd = va_fd;
    if (fd < 0) return;
    close_va_client(fd, why);
    va_fd = -1;
    if (announce_fd == fd) announce_fd = -1;
    if (pending_reply.active && pending_reply.resp_fd == fd) pending_reply.resp_fd = -1;
    clear_va_state();
    if (lost_speech) {
        fprintf(stderr, "pipeline: queued request failed (%s)\n", why);
        core_request_failed();
    }
    core_link(1, 0);
}

static void queue_start_audio(const void *pcm, size_t len)
{
    len &= ~(size_t)1;                         /* whole s16 samples */
    if (len > START_AUDIO_MAX - queued_audio_len) len = START_AUDIO_MAX - queued_audio_len;
    if (!len) return;
    size_t need = queued_audio_len + len;
    if (need > queued_audio_cap) {
        size_t cap = queued_audio_cap ? 2 * queued_audio_cap : 32768;
        if (cap < need) cap = need;
        if (cap > START_AUDIO_MAX) cap = START_AUDIO_MAX;
        unsigned char *buf = realloc(queued_audio, cap);
        if (!buf) return;
        queued_audio = buf; queued_audio_cap = cap;
    }
    memcpy(queued_audio + queued_audio_len, pcm, len);
    queued_audio_len = need;
}

static void send_start(const struct pb *b)
{
    if (cancelled == CANCEL_YIELDED) {
        cancelled = CANCEL_RESTARTING;
        if (cancelled_wake || !stt_run) core_expect_abort();
    } else if (cancelled == CANCEL_WAITING) cancelled = CANCEL_RESTARTING;
    else if (cancelled == CANCEL_NONE) core_clear_abort();
    start_in_flight = 1;
    send_va(VA_REQUEST, b);
}

static long long voice_sent_ms(enum out_kind kind)
{
    int c = client_of(va_fd);
    if (c < 0) return 0;
    struct outq *q = clients[c].out;
    pthread_mutex_lock(&q->mu);
    long long sent = q->control[kind].sent_ms;
    pthread_mutex_unlock(&q->mu);
    return sent;
}

static int start_ack_overdue(void)
{
    if (!start_in_flight) return 0;
    long long sent = voice_sent_ms(OUT_START);
    return sent && now_ms() - sent >= START_ACK_TIMEOUT_MS;
}

static int cancel_drain_overdue(void)
{
    if (!cancel_drain) return 0;
    long long since = cancel_drain_ms ? cancel_drain_ms : voice_sent_ms(OUT_ABORT);
    return since && now_ms() - since >= START_ACK_TIMEOUT_MS;
}

static const char *overdue_voice_request(void)
{
    if (start_ack_overdue()) return "start acknowledgement timed out";
    if (cancel_drain_overdue()) return error_ended ? "failed run did not end" : "cancelled run did not end";
    return NULL;
}

static void confirm_run_start(void)
{
    clear_cancelled(); core_clear_abort();
    error_ended = 0; run_active = 1; turn_open = stt_run;
}

static void flush_queued_start(void)
{
    if (core_voice_is(&proto_esphome) && run_active && core_muted()) {
        esphome_discard_queued();
        if (core_state() == LISTENING || core_state() == THINKING) core_pipeline_finish();
        return;
    }
    int ended = start_queued_end;
    unsigned char *pcm = queued_audio;
    size_t len = queued_audio_len;
    queued_audio = NULL; queued_audio_len = 0; queued_audio_cap = 0;
    start_queued = 0; start_queued_end = 0;
    if (va_fd >= 0 && core_voice_is(&proto_esphome) && run_active) {
        send_start(&queued_start);
        /* Capture supplies any lead-in. Verified wakes go out continuously from the pre-roll. */
        if (len) audio(pcm, len);
        if (ended) end_audio();
    }
    free(pcm);
}

static void fail_refused_start(void)
{
    fprintf(stderr, "pipeline refused\n");
    clear_cancelled(); core_clear_abort();
    run_active = 0; run_progress = 0; turn_open = 0; tts_expected = TTS_NONE; error_ended = 0;
    if (core_wake_run_ended(1)) { core_run_over(); return; }
    core_error();
}

void esphome_tick(void)
{
    if (va_fd < 0 || !core_voice_is(&proto_esphome)) return;
    /* A speech request waiting on the old run still has its deadline, even before encoding the start. */
    if (esphome_media_busy() && (!start_queued || !stt_run)) return;
    if (start_queued) {
        const char *why = overdue_voice_request();
        if (why) reset_va_link(why, stt_run);
    } else if (cancel_drain_overdue()) {
        reset_va_link(error_ended ? "failed run did not end" : "cancelled run did not end", 0);
    } else if ((!run_active || (!stt_run && !turn_open && !run_progress)) && start_ack_overdue()) {
        /* Idle remote wake has no pipeline timeout. An ended run has none either. */
        reset_va_link("start acknowledgement timed out", 0);
    }
}

static void prepare_run(int speech)
{
    if (run_active) abort_run(0);
    clear_queued_audio();
    start_queued_end = 0;
    tts_expected = TTS_NONE; tts_url[0] = 0; tts_url_refused = 0;
    stt_run = speech;
    if (speech) { esphome_abort_unbegun_media(); next_turn_gen(); }
}

/* A delayed start carries the wake word's original name, id and audio length through the same queue. */
static void start_run(unsigned audio_bytes, const char *phrase, const char *id)
{
    if (va_fd < 0) return;
    int speech = id || core_local_wake || core_follow_up();
    const char *why = overdue_voice_request();
    if (why && (speech || !esphome_media_busy())) {
        reset_va_link(why, core_voice_is(&proto_esphome) && speech);
        return;
    }
    prepare_run(speech);
    struct pb b = { start_buf, 0, sizeof start_buf, 0 };
    pb_uint(&b, 1, 1);                                  /* start */
    run_active = 1; run_progress = 0; turn_open = stt_run;
    pb_uint(&b, 3, stt_run ? 1 : 3);                    /* flags: USE_VAD, plus USE_WAKE_WORD when detection is remote (not for a follow-up) */
    /* audio settings: neutral (no noise suppression, no auto gain, volume x1): the gain is applied here (micgain.h).
     * Home Assistant applies them again from 2026.12.0 (core#190096), and absent they read as volume multiplier 0: a
     * silent request (core#196524, the satellites that leave them out; tests/ha_real_end.py fails on 0) */
    { PB(as, 8); pb_float(&as, 3, 1.0f); pb_varint(&b, 4 << 3 | 2); pb_varint(&b, as.n); pb_raw(&b, as.p, as.n); }
    /* the wake word heard: Home Assistant's duplicate check keys on it, and it runs the assistant of the select showing
     * it ("Wake word 2" -> "Assistant 2") */
    if (!phrase) phrase = core_wake_phrase();
    if (core_local_wake && *phrase) pb_str(&b, 5, phrase);
    /* the run opens on the wake word (main.c replay_whole): which one (6) and its bytes (7).  Home Assistant 2026.12
     * leaves those out of speech to text and its VAD and accepts the wake word by them (a WAKE_WORD_END follows);
     * aioesphomeapi builds the detection only with an id, so the bytes need it */
    if (id && core_local_wake && *id) { pb_str(&b, 6, id); pb_uint(&b, 7, audio_bytes); }
    start_queued = start_in_flight || cancel_drain;
    if (start_queued) queued_start = b;
    else send_start(&b);
}
static void start(void) { start_run(0, NULL, NULL); }
/* main.c pipeline_start, at once (issue #393) */
static void start_wake(unsigned audio_bytes, const char *phrase, const char *id) { start_run(audio_bytes, phrase, id); }
static int wake_audio_wanted(void) { return va_fd >= 0 && va_wake_audio; }

static void audio(const void *pcm, size_t len)
{
    if (start_queued) {
        if (stt_run) queue_start_audio(pcm, len);
        return;
    }
    static unsigned char buf[4096 + 16];
    for (size_t off = 0; off < len; off += 4096) {
        struct pb b = { buf, 0, sizeof buf, 0 };
        pb_bytes(&b, 1, (const char *)pcm + off, len - off < 4096 ? len - off : 4096);
        send_va(VA_AUDIO, &b);
    }
}

/* The Echo heard the request end (micend.h): the end of the audio alone, which Home Assistant takes as its own VAD's end
 * (aioesphomeapi: handle_stop(False), the audio queue closed).  start = false, as stop() sends it too, is an abort */
static void end_audio(void)
{
    if (start_queued) { start_queued_end = 1; return; }
    PB(a, 8); pb_uint(&a, 2, 1); send_va(VA_AUDIO, &a);
}

static void abort_run(int keep_deferred)
{
    if (stt_run || turn_open) {
        esphome_cancel_turn_follow_up();
        if (!keep_deferred && deferred_announce_conv) {
            deferred_announce_conv = 0;
            if (!announce_conv) core_cancel_follow_up();
        }
    }
    if (run_active && !start_queued) {
        send_va(VA_REQUEST, NULL);                             /* start = false: abort */
        cancelled = CANCEL_WAITING; cancelled_wake = !stt_run && !turn_open;
        if (!cancel_drain) { cancel_drain = 1; cancel_drain_ms = 0; }
    }
    start_queued = 0; start_queued_end = 0;
    clear_queued_audio();
    run_active = 0; run_progress = 0; turn_open = 0;
}

static void stop(void)
{
    if (run_active) end_audio();
    abort_run(0);
}

static void abort_reply_fetch(int all_replies)
{
    if (pending_reply.active && (all_replies || pending_reply.gen == turn_gen)) drop_pending_reply();
    struct media_job *job = media_cur;
    unsigned gen = job ? job->reply_gen : media_reply_gen;
    if (!gen) return;
    if (!all_replies && (!tts_expected || gen != turn_gen)) return;
    if (!job || job->began) {
        /* The queue still owns the reply after decoding ends. Let its stop marker reach played(). */
        reply_retiring = 1;
        announce_ok = 0;
        reply_failed(gen);
        core_tts_flush();
        if (job) media_job_cancel_io(job);
        return;
    }
    /* A fetch can still be waiting for HTTP headers. Retire it before the next subscriber can start a request. */
    job->aborted = 1;
    media_job_cancel_io(job);
    media_cur = NULL;
    if (job->announce) finish_announcement(0);
    reply_failed(gen);
    media_reply_gen = 0; media_reply_failed = 0; reply_retiring = 0; media_playing = 0; send_mp_state();
    atomic_store(&media_busy, 0);
}

static void cancel(void)
{
    abort_run(0);
    abort_reply_fetch(0);
}

void esphome_voice_yield(void)
{
    if (run_active) cancel();
    if (cancelled != CANCEL_NONE) {
        cancelled = CANCEL_YIELDED;
        if (!cancel_drain) { cancel_drain = 1; cancel_drain_ms = now_ms(); }
    }
}

void esphome_turn_timeout(void)
{
    esphome_cancel_turn_follow_up();
    if (run_active) abort_run(1);
    abort_reply_fetch(1);
    turn_open = 0; tts_expected = TTS_NONE;
    deferred_announce_conv = 0;
}

/* A decoder failure can be flushing the speaker while the same question still has a
 * second attempt pending. A user interruption must cover both attempts, never a newer turn. */
int esphome_reply_retrying(void)
{
    return media_reply_gen == turn_gen && tts_failed_gen != turn_gen &&
           (tts_expected == TTS_RETRY || (pending_reply.active && pending_reply.gen == turn_gen));
}

/* Wake, barge-in or stop cut the reply. Shut down the fetch so it can queue Q_STOP without waiting for the next chunk
 * or the socket's receive timeout. */
static void reply_cut(void)
{
    if (esphome_reply_retrying()) {
        if (pending_reply.active && pending_reply.gen == turn_gen) drop_pending_reply();
        else reply_failed(turn_gen);
    }
    if (media_cur) media_cur->start_conversation = 0;
    cancel_announcement_follow_up();
    if (atomic_load(&media_busy) && (!media_cur || media_cur->began)) reply_retiring = 1;
    if (media_cur) media_job_cancel_io(media_cur);
}

static void played(int ok)
{
    unsigned gen = media_reply_gen;
    int failed = media_reply_failed;
    media_reply_gen = 0; media_reply_failed = 0; reply_retiring = 0;
    int succeeded = ok && !failed && (!announcing || announce_ok) && !core_tts_flushing();
    if (!succeeded) {
        if (!gen) cancel_announcement_follow_up();
        else if (!(gen == turn_gen && tts_expected == TTS_RETRY) &&
                 !(pending_reply.active && pending_reply.gen == gen)) reply_failed(gen);
    } else if (announce_conv && (turn_open || pending_reply.active)) deferred_announce_conv = 1;
    announce_conv = 0;
    if (announcing) finish_announcement(succeeded);
    if (media_playing) { media_playing = 0; send_mp_state(); }
    atomic_store(&media_busy, 0);
    if (!turn_open && !pending_reply.active) { tts_expected = TTS_NONE; turn_conv = 0; deferred_announce_conv = 0; }
}

static void volume_changed(int percent) { (void)percent; send_mp_state(); }
static void mute_changed(int muted)
{
    if (muted) esphome_clear_start_conversation();
    send_setting(KEY_MUTE); settings_save();
}

/* ---------------------------------------------------------------- requests from Home Assistant */

static void wake_event(const char *event);
/* lock held.  What came of a wake word, as Home Assistant said it: its event, and onto the run's wake word's clip (core_wake_clip_outcome) */
static void wake_result(const char *event) { core_wake_clip_outcome(event); wake_event(event); }

static int is_wake_error(const char *code)
{
    return !strncmp(code, "wake-", 5) || !strncmp(code, "wake_", 5) || !strcmp(code, "no_wake_word") ||
           !strcmp(code, "duplicate_wake_up_detected") || !strcmp(code, "timeout");
}

static void on_event(const unsigned char *p, const unsigned char *end)
{
    struct pbf f, g; unsigned type = 0;
    char key[48], val[1024], text[512] = "", said[1024] = "", code[48] = "", url[sizeof tts_url];
    int cont = 0, stream_now = 0, has_url = 0, bad_url = 0;
    while (pb_next(&p, end, &f)) {
        if (f.field == 1) type = f.v;
        else if (f.field == 2 && f.wire == 2) {
            const unsigned char *q = f.data; struct pbf vf = { 0 }; key[0] = val[0] = 0;
            while (pb_next(&q, f.data + f.len, &g)) { if (g.field == 1 && g.data) pbf_str(&g, key, sizeof key); else if (g.field == 2 && g.data) { pbf_str(&g, val, sizeof val); vf = g; } }
            if (!strcmp(key, "text") || !strcmp(key, "message")) snprintf(text + strlen(text), sizeof text - strlen(text), "%s ", val);
            if (!strcmp(key, "code")) snprintf(code, sizeof code, "%s", val);
            if (!strcmp(key, "text")) snprintf(said, sizeof said, "%s", val);    /* whole: text holds 512 bytes of both */
            if (!strcmp(key, "continue_conversation") && !strcmp(val, "1")) cont = 1;
            if (!strcmp(key, "tts_start_streaming") && !strcmp(val, "1")) stream_now = 1;
            /* the reply's address whole, from the value itself (val holds 1023 bytes): one that does not fit is no reply */
            if (!strcmp(key, "url") && vf.data) {
                has_url = 1;
                bad_url = pbf_str_whole(&vf, url, sizeof url);
                if (bad_url) url_refused("reply", &vf);
            }
        }
    }
    { size_t tl = strlen(text); if (tl && text[tl - 1] == ' ') text[tl - 1] = 0; }     /* (the last value's space: the log's length is the text's) */
    if (start_queued || cancel_drain || cancelled == CANCEL_WAITING || cancelled == CANCEL_YIELDED) {
        if (type == EV_RUN_END) {
            clear_cancelled(); core_clear_abort(); error_ended = 0;
            if (start_queued && !start_in_flight) flush_queued_start();
        }
        return;
    }
    if (cancelled == CANCEL_RESTARTING) {
        if (type == EV_RUN_END) { clear_cancelled(); core_clear_abort(); error_ended = 0; return; }
        if (type != EV_RUN_START && type != EV_ERROR) return;   /* The new run can fail before RUN_START. */
    }
    if (type == EV_RUN_START) confirm_run_start();
    else if (type != EV_RUN_END && type != EV_ERROR) error_ended = 0;
    switch (type) {
    case EV_RUN_START: case EV_WAKE_END: case EV_STT_START: case EV_VAD_START: case EV_VAD_END: case EV_STT_END:
    case EV_INTENT_START: case EV_INTENT_PROGRESS: case EV_INTENT_END: case EV_TTS_START: case EV_TTS_END:
        run_progress = 1;
        break;
    }
    if (has_url) { tts_url_refused = bad_url; snprintf(tts_url, sizeof tts_url, "%s", url); }
    /* "Last heard" and "Last reply": a new request clears both, so the same request said twice is a change Home Assistant
     * records (it drops a state equal to the last).  With the wake word at Home Assistant a run is open long before anyone
     * speaks, and one listens beside each reply (main.c wake_listen): there the request starts at the wake word.  A
     * follow-up to a question has no wake word stage, so it starts at RUN_START there too */
    int fresh = stt_run ? type == EV_RUN_START : (type == EV_WAKE_END && !core_local_wake && core_streaming() && !core_muted());
    if (listed(KEY_LAST_HEARD) && (fresh || type == EV_STT_END || type == EV_TTS_START)) {
        if (fresh || type != EV_TTS_START) { state_text(last_heard, sizeof last_heard, type == EV_STT_END ? said : ""); send_setting(KEY_LAST_HEARD); }
        if (fresh || type != EV_STT_END) { state_text(last_reply, sizeof last_reply, type == EV_TTS_START ? said : ""); send_setting(KEY_LAST_REPLY); }
    }
    switch (type) {
    case EV_WAKE_END:
        if (!core_remote_wake()) {
            if (!stt_run && !turn_open && run_active) abort_run(0);
            break;
        }
        esphome_abort_unbegun_media(); next_turn_gen(); turn_open = 1;
        break;
    case EV_STT_START:  if (core_streaming()) core_set_state(LISTENING); break;
    case EV_VAD_END:    core_mic_off(); if (core_state() == LISTENING) core_set_state(THINKING); break;
    case EV_STT_END:    log_private("transcript: %s", text);
        /* "stop" to a ring or music: the run is cancelled, and the word is not put on the screen (what showed goes) */
        if (core_transcript(text)) { screen_words(SCREEN_WORDS_RUN, NULL); break; }
        screen_words(SCREEN_WORDS_HEARD, said);
        plugin_request_text(PLUGIN_TEXT_HEARD, said);      /* request.text (3.6): what passed core_transcript, as the screen has it */
        core_mic_off(); if (core_state() == LISTENING) core_set_state(THINKING); break;
    case EV_INTENT_END:
        if (cont && tts_failed_gen != turn_gen && !core_muted()) { turn_conv = 1; core_restart_after(); }
        break;
    case EV_TTS_START:  log_private("reply: %s", text); screen_words(SCREEN_WORDS_REPLY, said); plugin_request_text(PLUGIN_TEXT_REPLY, said); break;
    case EV_INTENT_PROGRESS:
    case EV_TTS_END:
        if (type == EV_INTENT_PROGRESS && !stream_now) break;
        if (tts_expected == TTS_FINAL) break;
        if (tts_expected == TTS_STREAM) {
            if (type != EV_TTS_END) break;
            tts_expected = TTS_FINAL;
            if (tts_url_refused || !tts_url[0] || tts_failed_gen == turn_gen) break;
            /* An early fetch still in progress gets one fallback on failure. If it
             * hasn't started, use the final URL directly. A completed stream wins. */
            if (media_cur && media_cur->reply_gen == turn_gen)
                snprintf(media_cur->fallback, sizeof media_cur->fallback, "%s", tts_url);
            else if (pending_reply.active && pending_reply.gen == turn_gen)
                queue_reply(tts_url, turn_gen, reply_fd);
            break;
        }
        if (tts_expected == TTS_RETRY && (type != EV_TTS_END || tts_failed_gen == turn_gen)) break;
        if (!tts_url[0] && !tts_url_refused) break;
        tts_expected = type == EV_INTENT_PROGRESS ? TTS_STREAM : TTS_FINAL;
        if (tts_url_refused) { fetch_failed(turn_gen); break; }
        core_mic_off();
        if (core_state() == LISTENING) core_set_state(THINKING);
        media_start("", tts_url, 1, 0, turn_gen, 0, reply_fd);
        break;
    case EV_RUN_END:
        if (error_ended) { error_ended = 0; break; }
        if (tts_expected == TTS_RETRY) reply_failed(turn_gen);
        run_active = 0; run_progress = 0; turn_open = 0;
        if (!atomic_load(&media_busy) && !pending_reply.active && core_state() != SPEAKING) {
            tts_expected = TTS_NONE; turn_conv = 0; deferred_announce_conv = 0;
            core_pipeline_finish();
        } else { core_wake_run_ended(1); core_run_over(); }     /* the reply's run, or one beside it that only listened */
        break;
    case EV_WAKE_REJECTED:
        /* Home Assistant's wake word check refused the word. End audio quietly and drain the terminal event. */
        if (!run_active || !stt_run) break;
        fprintf(stderr, "pipeline: Home Assistant did not take the wake word\n");
        wake_result("rejected");
        if (core_streaming()) end_audio();
        esphome_cancel_turn_follow_up();
        run_active = 0; run_progress = 0; turn_open = 0; tts_expected = TTS_NONE;
        cancel_drain = 1; cancel_drain_ms = now_ms(); error_ended = 1;
        core_mic_off(); core_pipeline_finish();
        break;
    case EV_ERROR: {
        /* Drain the failed wake listener's RUN_END before sending its replacement. The reply plays on. */
        if (core_wake_run_ended(strcmp(code, "duplicate_wake_up_detected") != 0)) {
            if (strcmp(code, "duplicate_wake_up_detected")) fprintf(stderr, "pipeline: wake word run ended (%s)\n", code);
            else { fprintf(stderr, "pipeline: another satellite answers, the reply goes on\n"); wake_result("answered_elsewhere"); }
            run_active = 0;
            clear_cancelled();
            cancel_drain = 1; cancel_drain_ms = now_ms(); error_ended = 1;
            core_run_over(); break;
        }
        /* Release the turn before core_pipeline_finish() can hand voice to Wyoming. */
        int was_cancelled = cancelled, was_cw = cancelled_wake;
        int was_drain = cancel_drain;
        long long was_drain_ms = cancel_drain_ms;
        if (was_cancelled == CANCEL_RESTARTING && stt_run && was_cw && !is_wake_error(code)) core_clear_abort();
        clear_cancelled();
        int was_run = run_active, was_turn = turn_open, was_tts = tts_expected;
        if (was_tts && was_cancelled == CANCEL_NONE && core_state() != SPEAKING) abort_reply_fetch(0);
        if (was_run && !cancel_drain) { cancel_drain = 1; cancel_drain_ms = now_ms(); }
        run_active = 0; turn_open = 0; tts_expected = TTS_NONE;
        /* error_ended only where the core ended the run: not for a complaint it took for a cancelled run's (quiet_abort)
         * nor in a reply, whose RUN_END is still to come.  Set beforehand, a cancelled run's mark left over took the next
         * run's first ERROR for it, and dropping that run's RUN_END too left the stream open with no run (a review) */
        /* Another satellite reported the same wake word first (Home Assistant takes the first per phrase in 2 s): not
         * this Echo's turn, and nothing went wrong, so no error ring */
        if (!strcmp(code, "duplicate_wake_up_detected")) {
            error_ended = core_duplicate_wake();
            if (error_ended) fprintf(stderr, "pipeline: another satellite answers\n");
        } else if (!strcmp(code, "stt-no-text-recognized")) {
            fprintf(stderr, "pipeline: nothing said\n");
            error_ended = core_no_speech();
        } else {
            log_private("pipeline error: %s", text);        /* Home Assistant's words may quote what was said */
            error_ended = core_error();
        }
        if (!error_ended) {
            if (core_state() == SPEAKING && was_cancelled == CANCEL_NONE) reply_failed(turn_gen);
            run_active = was_run; turn_open = was_turn; tts_expected = was_tts;
            cancel_drain = was_drain; cancel_drain_ms = was_drain_ms;
            /* A live speech turn can wait for its own RUN_START. A passive wake run relies on RUN_END to retry. */
            if (was_cancelled == CANCEL_RESTARTING && stt_run) {
                cancelled = CANCEL_RESTARTING; cancelled_wake = was_cw;
            }
        } else {
            turn_conv = 0; deferred_announce_conv = 0;
            if (was_tts) {
                int was_busy = atomic_load(&media_busy);
                tts_expected = was_tts; abort_reply_fetch(0); tts_expected = TTS_NONE;
                if (was_busy && !atomic_load(&media_busy) && core_state() == IDLE) core_pipeline_finish();
            }
        }
        if (!was_run) error_ended = 0;
        break;
    }
    }
}

static void on_timer(const unsigned char *p, const unsigned char *end)
{
    /* VoiceAssistantTimerEventResponse: event_type, timer_id, name, total_seconds, seconds_left, is_active */
    struct pbf f; unsigned type = 0, total = 0, left = 0, active = 0; char tname[64] = "", id[40] = "";
    while (pb_next(&p, end, &f)) {
        if (f.field == 1) type = f.v; else if (f.field == 2 && f.data) pbf_str(&f, id, sizeof id);
        else if (f.field == 3 && f.data) pbf_str(&f, tname, sizeof tname); else if (f.field == 4) total = f.v;
        else if (f.field == 5) left = f.v; else if (f.field == 6) active = f.v != 0;
    }
    static const char *const names[] = { "started", "updated", "cancelled", "finished" };
    if (type < 2) log_private("timer %s: %s (%u s, %u s left%-s)", names[type], tname, total, left, active ? "" : ", paused");
    else log_private("timer %s: %s (%u s)", type < 4 ? names[type] : "?", tname, total);
    if (type == 3) core_timer_finished(id, tname, total); else if (type == 2) core_timer_cancelled(id);
    else if (type < 2) core_timer_running(id, tname, total, left, active);
}

static void on_announce(const unsigned char *p, const unsigned char *end)
{
    struct pbf f; static char media[HTTP_URL_MAX], pre[HTTP_URL_MAX]; int conv = 0, bad = 0;
    media[0] = pre[0] = 0;
    while (pb_next(&p, end, &f)) {
        /* whole or not at all (issue #375): a chime that does not fit is left out, the message still plays; a message
         * that does not fit is not played, and Home Assistant hears so at once */
        if (f.field == 1 && f.data) { if (pbf_str_whole(&f, media, sizeof media)) { url_refused("announcement", &f); bad = 1; } else bad = 0; }
        else if (f.field == 3 && f.data && pbf_str_whole(&f, pre, sizeof pre)) url_refused("announcement's chime, left out", &f);
        else if (f.field == 4) conv = f.v != 0;
    }
    if (bad) { send_announce_finished(reply_fd, 0); return; }
    /* Do not disturb drops announcements (reported as not played), but not the one we asked for ourselves: a Bluetooth
     * connection message answers something the user just did, as stock's does. */
    if (core_dnd(-1) && !bt_asked_ms) {
        log_private("media: do not disturb, dropped announcement %s", media);
        send_announce_finished(reply_fd, 0);
        return;
    }
    media_start(pre, media, 1, conv, 0, 0, reply_fd);
}

/* Lock held. Stop before any audio was queued and release the media slot so the next request can use it
 * immediately. The cancelled fetch's thread plays nothing and leaves the new job alone. An open Assist turn
 * keeps tts_expected so TTS_END cannot fetch an interrupted streaming reply again. */
static void media_stop_early(void)
{
    struct media_job *job = media_cur;
    job->aborted = 1;
    media_job_cancel_io(job);
    media_cur = NULL;
    if (job->announce) finish_announcement(0);
    if (job->reply_gen) reply_failed(job->reply_gen);
    else cancel_announcement_follow_up();
    media_finish_unplayed();
}

static void on_mp_command(const unsigned char *p, const unsigned char *end)
{
    struct pbf f; static char url[HTTP_URL_MAX]; int has_cmd = 0, cmd = 0, has_vol = 0, has_url = 0, announcement = 0, bad = 0; float vol = 0;
    url[0] = 0;
    while (pb_next(&p, end, &f)) switch (f.field) {
        case 2: has_cmd = f.v != 0; break;
        case 3: cmd = f.v; break;
        case 4: has_vol = f.v != 0; break;
        case 5: { uint32_t u = f.v; memcpy(&vol, &u, 4); } break;
        case 6: has_url = f.v != 0; break;
        case 7: if (f.data) { if (pbf_str_whole(&f, url, sizeof url)) { url_refused("play_media", &f); bad = 1; } else bad = 0; } break;    /* (issue #375) */
        case 9: announcement = f.v != 0; break;        /* tts.speak and play_media's announce: speech, not music */
    }
    if (has_vol) core_set_volume((int)(vol * 100 + 0.5f));
    /* The flush drops what is queued up to the job's Q_STOP, which clears it (main.c playback_thread).  A job whose audio
     * has not begun (the fetch still waits on Home Assistant rendering the TTS) queues none when it then fails or is MP3
     * (play_mp3 does not start under a flush): the flush stayed set and dropped every reply, announcement and media
     * after it until hassmic restarted.  Such a job is let go of instead */
    if (has_cmd && cmd == MP_CMD_STOP) {
        drop_pending_reply();
        /* A failed early fetch can be idle while this turn waits for TTS_END. */
        if (!media_playing && turn_open && tts_expected == TTS_RETRY) reply_failed(turn_gen);
    }
    if (has_cmd && cmd == MP_CMD_STOP && media_playing) {
        if (media_cur && !media_cur->began) media_stop_early();
        else {
            announce_ok = 0;
            if (media_reply_gen) reply_failed(media_reply_gen);
            core_tts_flush();
            reply_cut();                 /* also withdraws this announcement's follow-up */
        }
    }
    if (has_cmd && cmd == MP_CMD_STOP) core_alarm_stop("media player stop");     /* as "Stop ringing" does, for automations */
    /* what a music plugin plays (4.7): Home Assistant's media player is its remote as the button is.  Sendspin's and a
     * phone's stay theirs (Music Assistant, the phone), as before */
    if (has_cmd && (cmd == MP_CMD_STOP || cmd == MP_CMD_PAUSE || cmd == MP_CMD_PLAY))
        plugin_music_ha(cmd == MP_CMD_STOP ? PM_MCMD_STOP : cmd == MP_CMD_PAUSE ? PM_MCMD_PAUSE : PM_MCMD_RESUME);
    if (has_url && url[0]) media_start("", url, 0, 0, 0, !announcement, -1);
    if ((has_cmd && !has_url) || (has_url && bad)) send_mp_state();      /* refused: Home Assistant sees what plays (idle, or what played on) */
}

static void send_device_info(void)
{
    PB(b, 512);
    pb_str(&b, 2, node_name()); pb_str(&b, 3, mac()); pb_str(&b, 4, ESPHOME_VERSION); pb_str(&b, 5, BUILD_TIME);
    /* With a project name (8) Home Assistant ignores model (6) and manufacturer (12): it shows the project name's two
     * halves ("hassmic", "echo-dot-2") and project version (9) as firmware.  Match hassmic Echos by entities, not these */
    pb_str(&b, 6, board.model); pb_str(&b, 8, board.project); pb_str(&b, 9, VERSION);
    pb_str(&b, 12, "Amazon"); pb_str(&b, 13, core_name);
    if (core_web_port) pb_uint(&b, 10, core_web_port); /* webserver_port: HA links the device page to http://<host>:<it> */
    if (bt_proxy()) { pb_uint(&b, 11, 5); pb_uint(&b, 15, BLE_FEATURES); pb_str(&b, 18, ble_mac()); }    /* 11: legacy "active connections" */
    pb_uint(&b, 17, va_features());
    pb_uint(&b, 19, 1);                                 /* api_encryption_supported */
    pb_uint(&b, 26, !have_key);                         /* api_encryption_provisionable: Home Assistant sets the key */
    send_msg(DEVICE_INFO_RESP, &b);
}

/* DeviceCapabilitiesResponse: the proxy's and the voice assistant's flags again, as in send_device_info (Home Assistant
 * 2026.11 still reads those from there; ESPHome sends both too), and Sendspin's.  The client id is the player id Music
 * Assistant knows us by; public (every Sendspin hello carries it).  Sendspin off (-z 0): no flags, so Home Assistant
 * never asks for a token. */
static void send_device_caps(void)
{
    PB(b, 160); PB(s, 80);
    if (bt_proxy()) { pb_uint(&s, 1, BLE_FEATURES); pb_str(&s, 2, ble_mac()); pb_msg(&b, 1, &s); }
    s.n = 0; s.over = 0; pb_uint(&s, 1, va_features()); pb_msg(&b, 2, &s);
    if (core_sendspin_port) {
        s.n = 0; s.over = 0; pb_uint(&s, 1, SS_FEAT_PAIRING_TOKEN); pb_str(&s, 2, sendspin_client_id()); pb_msg(&b, 6, &s);
    }
    send_msg(DEVICE_CAPS_RESP, &b);
}

/* SendspinPairingTokenResponse: the token only over the connection with the device key, as ESPHome hands it out only
 * once a key is in use: whoever has it can pair a server with this player.  No key yet: ENCRYPTION_REQUIRED, Home
 * Assistant asks again once it has set one (with a key, connections without it are closed before they get here).
 * Sendspin off (-z 0): DISABLED first, which gives nothing away.  NOT_READY only guards: sendspin_start sets the
 * client id before the API serves. */
static void send_sendspin_token(int c)  /* lock held */
{
    PB(b, 192); char tok[160];
    if (!core_sendspin_port) pb_uint(&b, 1, SS_TOKEN_DISABLED);
    else if (c < 0 || !clients[c].keyed) pb_uint(&b, 1, SS_TOKEN_ENCRYPTION_REQUIRED);
    else if (!sendspin_client_id()[0]) pb_uint(&b, 1, SS_TOKEN_NOT_READY);
    else { sendspin_pairing_token(tok, sizeof tok); pb_uint(&b, 1, SS_TOKEN_OK); pb_str(&b, 2, tok); }
    send_msg(SENDSPIN_TOKEN_RESP, &b);
}

static void send_entities(void)
{
    PB(b, 256); PB(fmt, 48);
    pb_str(&b, 1, "media_player"); pb_fixed32(&b, 2, MP_KEY); pb_str(&b, 3, "Media Player");
    for (int purpose = 0; purpose < 2; purpose++) {     /* 0 = default, 1 = announcement: Home Assistant transcodes to this */
        fmt.n = 0;
        pb_str(&fmt, 1, "wav"); pb_uint(&fmt, 2, MEDIA_RATE); pb_uint(&fmt, 3, 1); pb_uint(&fmt, 4, purpose); pb_uint(&fmt, 5, 2);
        pb_varint(&b, 9 << 3 | 2); pb_varint(&b, fmt.n); pb_raw(&b, fmt.p, fmt.n);      /* purpose 0 encodes as absent: fine */
    }
    pb_uint(&b, 11, MP_FEATURES | (plugin_has_music() ? MP_FEATURES_MUSIC : 0));
    send_msg(LIST_MEDIA_PLAYER, &b);
    send_setting_entities();
    send_msg(LIST_ENTITIES_DONE, NULL);
}

/* Every installed model (core.h); Home Assistant shows them in the satellite's wake word selects ("Wake word", "Wake
 * word 2"), and up to max_active_wake_words of them listen at once */
static void send_va_config(void)
{
    PB(b, 3072);
    if (core_local_wake) {
        const struct core_wake_word *w; int n = core_wake_words(&w), act[CORE_WAKE_ACTIVE_MAX], k = n ? core_wake_active(act) : 0;
        for (int i = 0; i < n; i++) {
            PB(e, 192); pb_str(&e, 1, w[i].id); pb_str(&e, 2, w[i].name); pb_str(&e, 3, w[i].lang);
            pb_varint(&b, 1 << 3 | 2); pb_varint(&b, e.n); pb_raw(&b, e.p, e.n);
        }
        for (int i = 0; i < k; i++) pb_str(&b, 2, w[act[i]].id);
        pb_uint(&b, 3, core_wake_max() > 1 ? core_wake_max() : 1);
    }
    send_msg(VA_CONFIG_RESP, &b);
}

/* Home Assistant's selects: the ids of the ones picked, in the order they were picked (not by select).  None ("No wake
 * word" in both): the Echo keeps what it has, it has no way to listen for none */
static void on_va_set_config(const unsigned char *p, const unsigned char *end)
{
    struct pbf f; char id[64]; const struct core_wake_word *w; int n = core_wake_words(&w), pick[CORE_WAKE_ACTIVE_MAX], k = 0;
    while (pb_next(&p, end, &f)) {
        if (f.field != 1 || !f.data) continue;
        pbf_str(&f, id, sizeof id);
        int i = 0;
        while (i < n && strcmp(w[i].id, id)) i++;
        if (i == n) log_private("wake word: Home Assistant picked unknown \"%s\", ignored", id);
        else if (k < CORE_WAKE_ACTIVE_MAX) pick[k++] = i;
        else log_private("wake word: Home Assistant picked more than %d, \"%s\" ignored", CORE_WAKE_ACTIVE_MAX, id);
    }
    if (k) core_wake_set(pick, k);
}

/* returns 0 to close the connection */
/* lock held: every setting's state, to a client that subscribed (and after the web page changed one) */
static void send_all_settings(void)
{
    send_setting(KEY_MIC_LEVEL); send_setting(KEY_DENOISE); send_setting(KEY_MUTE); send_setting(KEY_WAKE_SOUND); send_setting(KEY_BT_PAIRING); send_setting(KEY_BT_ANNOUNCE); send_setting(KEY_DND); send_setting(KEY_SOUND_DETECTION);
        send_setting(KEY_BT_LANG);
        for (int k = KEY_EQ_BASS; k <= KEY_EQ_TREBLE; k++) send_setting(k);
        for (int k = KEY_ARB_JOIN; k <= KEY_ARB_PEERS; k++) send_setting(k);
        send_setting(KEY_SS_UNPAIRED); send_setting(KEY_ADB_WIFI);
        send_setting(KEY_BT_OUT_SEARCH); send_setting(KEY_BT_OUT); send_setting(KEY_BT_OUT_STATUS); send_setting(KEY_BT_OUT_DELAY);
        for (int k = KEY_WIFI_MOTION_ON; k <= KEY_WIFI_MOTION_SENS; k++) send_setting(k);
        send_setting(KEY_WIFI_SIGNAL);
        send_setting(KEY_CLOCK_ON); send_setting(KEY_CLOCK_LEVEL);
        send_setting(KEY_CLOCK_MODE); send_setting(KEY_CLOCK_TIMERS); send_setting(KEY_CLOCK_AUTO);
        send_setting(KEY_CLOCK_12H);
        for (int k = KEY_ULTRASOUND_MOTION; k <= KEY_ULTRASOUND_SENS; k++) send_setting(k);
        send_setting(KEY_AMBIENT_TEMP); send_setting(KEY_AUDIO_JACK);
        send_setting(KEY_UPDATE); send_setting(KEY_WHISPERED); send_setting(KEY_WAKE_ENGINE); send_setting(KEY_MWW_DEPRECATED);
        send_setting(KEY_TIMER_NAMES); send_setting(KEY_TIMER_RINGING);
        send_setting(KEY_NEXT_TIMER_NAME); send_setting(KEY_NEXT_TIMER_LENGTH); send_setting(KEY_NEXT_TIMER);
        send_setting(KEY_DROPIN_PEER); send_setting(KEY_DROPIN_STATE);
        send_setting(KEY_PHONE_DEVICE); send_setting(KEY_PHONE_CALLER); send_setting(KEY_PHONE_STATE); send_setting(KEY_PHONE_WAITING);
        send_setting(KEY_LAST_HEARD); send_setting(KEY_LAST_REPLY);
        send_setting(KEY_ASSIST_VOLUME); send_setting(KEY_SOUNDS_VOLUME); send_setting(KEY_TIMER_VOLUME); send_setting(KEY_CALL_VOLUME);
        send_light_states();
        plugin_entities_each(plugin_state_all, NULL);
}

static void settings_changed(void) { send_all_settings(); }      /* lock held: a setting changed (web page, settings.c) */

/* lock held: a feature went on or off.  ESPHome has no message for a changed entity list: Home Assistant reads it at
 * each connect, and removes what is no longer there (registry included).  So the links close; it comes back in seconds. */
static void entities_changed(void)
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0) shutdown(clients[i].fd, SHUT_RDWR);
    last_heard[0] = last_reply[0] = 0;          /* request text switched off and on again shows nothing from before */
    fprintf(stderr, "entities changed: links closed, Home Assistant lists them again\n");
}

/* lock held.  The time, from Home Assistant (clock.c): asked on each link with the device key once it subscribes, and
 * again on its pings every 6 h (it pings every 20 s or so).  Only that link: the clock decides which certificates
 * tls.c takes, so nobody else on the network may move it */
#define TIME_ASK_MS (6LL * 3600 * 1000)
static long long time_asked;
static void ask_time(int c, int force)
{
    static int told;
    if (c < 0) return;
    if (!clients[c].keyed && !have_key && !told++)      /* asked all the same: a timer's end (ha_time) */
        fprintf(stderr, "clock: Home Assistant's time not set as the clock: it has not given this Echo an encryption key\n");
    if (!force && time_asked && now_ms() - time_asked < TIME_ASK_MS) return;
    time_asked = now_ms();
    send_msg(GET_TIME_REQ, NULL);
}

static int handle(unsigned type, const unsigned char *p, size_t len)
{
    const unsigned char *end = p + len; struct pbf f; int keep = 1;
    pthread_mutex_lock(&core_lock);
    int c = client_of(reply_fd);
    if (c >= 0 && clients[c].closing) { pthread_mutex_unlock(&core_lock); return 0; }
    if (have_key && c >= 0 && !clients[c].keyed && type != DISCONNECT_REQ) {
        /* got in before the key was set (the one that set it has had its answer): the key counts from here on */
        fprintf(stderr, "encryption: closing a connection without the key\n");
        pthread_mutex_unlock(&core_lock);
        return 0;
    }
    switch (type) {
    case HELLO_REQ: { PB(b, 128); pb_uint(&b, 1, 1); pb_uint(&b, 2, ESPHOME_API_MINOR); pb_str(&b, 3, "hassmic " VERSION); pb_str(&b, 4, node_name()); send_msg(HELLO_RESP, &b); } break;
    case CONNECT_REQ:      send_msg(CONNECT_RESP, NULL); break;                 /* no password */
    case DISCONNECT_REQ:   send_msg(DISCONNECT_RESP, NULL); keep = 0; break;
    case PING_REQ:         send_msg(PING_RESP, NULL); ask_time(c, 0); break;
    case DEVICE_INFO_REQ:  send_device_info(); break;
    case DEVICE_CAPS_REQ:  send_device_caps(); break;
    case SENDSPIN_TOKEN_REQ: send_sendspin_token(c); break;
    case LIST_ENTITIES_REQ: send_entities(); break;
    case SUBSCRIBE_STATES:
        for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd == reply_fd) clients[i].states = 1;
        send_mp_state(); send_all_settings(); send_token_state(c); send_web_state();
        core_plugin_held_flush();       /* `synced` events that waited for a link of Home Assistant's (core.h) */
        ask_time(c, 1); break;
    case GET_TIME_RESP: {
        uint32_t epoch = 0; char tz[128] = ""; struct tz_rule rule; int parsed = 0, names = 1;
        while (pb_next(&p, end, &f)) {
            if (f.field == 1 && f.wire == 5) epoch = (uint32_t)f.v;
            else if (f.field == 2 && f.wire == 2) pbf_str(&f, tz, sizeof tz);
            else if (f.field == 3 && f.wire == 2) parsed = parsed_tz(&f, &rule);
        }
        /* field 2, the rule as text, is what the zone is found by; field 3 (the same as numbers, no names) only where
         * it is missing: ESPHome deprecated 2 in 2026.9, aioesphomeapi 46 still sends both (tz.c) */
        if (!tz[0] && parsed && tz_posix(&rule, tz, sizeof tz)) names = 0;
        if (c >= 0 && clients[c].keyed && epoch) { clock_from_ha(epoch); clock_zone_from_ha(tz, names); }
        if (c >= 0 && epoch && ha_time(epoch) && core_timer_next(NULL, 0, NULL, NULL)) send_setting(KEY_NEXT_TIMER);
        if (c >= 0 && clients[c].keyed && tz[0]) screen_tz(tz);
    } break;
    case SELECT_COMMAND: case NUMBER_COMMAND: case SWITCH_COMMAND: if (!plugin_command(type, p, end, c)) on_setting(type, p, end); break;
    case LIGHT_COMMAND: on_light(p, end); break;
    case BUTTON_COMMAND: { struct pbf f;
        while (pb_next(&p, end, &f)) if (f.field == 1 && f.v == KEY_IDENTIFY) core_identify(); else if (f.field == 1 && f.v == KEY_RESET) core_reset("Home Assistant's button");
                                       else if (f.field == 1 && f.v == KEY_RESTART) core_reboot("Home Assistant's button");
            else if (f.field == 1 && f.v == KEY_TIMER_STOP) core_alarm_stop("Home Assistant's button");
            else if (f.field == 1 && f.v == KEY_DROPIN_END && listed(KEY_DROPIN_END)) dropin_hangup("Home Assistant's button");
            else if (f.field == 1 && f.v == KEY_BT_LEAVE && listed(KEY_BT_LEAVE)) a2dp_leave();
            else if (f.field == 1 && f.v == KEY_PHONE_END && listed(KEY_PHONE_END)) hfp_hangup("Home Assistant's button");
            /* the call's audio here opens the Echo's microphone: from Home Assistant itself only, as Drop In */
            /* (switching answers a waiting call: the same) */
            else if (f.field == 1 && (f.v == KEY_PHONE_ANSWER || f.v == KEY_PHONE_HERE || f.v == KEY_PHONE_SWITCH) && listed(KEY_PHONE_ANSWER)) {
                if (c < 0 || !clients[c].keyed) fprintf(stderr, "phone: a button refused, it did not come over the keyed connection\n");
                else if (f.v == KEY_PHONE_ANSWER) hfp_answer(); else if (f.v == KEY_PHONE_HERE) hfp_here(); else hfp_switch();
            }
            else if (f.field == 1 && PLUGIN_KEY((unsigned)f.v)) {
                if (c < 0 || !clients[c].keyed) fprintf(stderr, "plugin: a button refused, it did not come over the keyed connection\n");
                else plugin_entity_command((unsigned)f.v, "");
            }
        break; }
    case UPDATE_COMMAND: {
        unsigned key = 0, cmd = 0;
        while (pb_next(&p, end, &f)) { if (f.field == 1) key = (unsigned)f.v; else if (f.field == 2) cmd = (unsigned)f.v; }
        if (key != KEY_UPDATE) break;
        if (cmd == UPDATE_CMD_CHECK) update_check();
        else if (cmd == UPDATE_CMD_INSTALL && c >= 0 && clients[c].keyed) update_install();
        else if (cmd == UPDATE_CMD_INSTALL) fprintf(stderr, "update: install refused, the request did not come over the keyed connection\n");
    } break;
    case SUBSCRIBE_HA_ACTIONS: if (c >= 0) clients[c].actions = 1; break;
    case SUBSCRIBE_HA_STATES:
        if (c < 0) break;
        clients[c].ha_states = 1;
        if (clients[c].keyed) home_subscribe(c);
        break;
    case HA_STATE: {
        /* a state we asked for (arb_request): only from Home Assistant itself, the client holding the device key */
        char ent[128] = "", st[300] = "", attr[64] = "";
        while (pb_next(&p, end, &f)) if (f.data) {
            if (f.field == 1) pbf_str(&f, ent, sizeof ent);
            else if (f.field == 2) pbf_str(&f, st, sizeof st);
            else if (f.field == 3) pbf_str(&f, attr, sizeof attr);
        }
        if (c < 0 || !clients[c].keyed) break;
        if (!strcmp(ent, "zone.home") && attr[0]) { home_state(attr, st); break; }
        if (attr[0] || !arb_running()) break;
        arb_ha_state(ent, st);
    } break;
    case EXECUTE_SERVICE: {
        unsigned key = 0; int argn = 0, nc = 0, na = 0, ints[4] = { 0, 0, 0, 0 }, isstr[4] = { 0, 0, 0, 0 }; char args[4][256] = { "", "", "", "" }, colors[RING_LEDS_MAX][16];
        struct pbf g; char *lines = NULL; size_t nl = 0;        /* a string array whole, one per line (the live ring's frames) */
        while (pb_next(&p, end, &f)) {
            if (f.field == 1) key = (unsigned)f.v;
            else if (f.field == 2 && f.data && argn < 4) {
                const unsigned char *q = f.data;
                while (pb_next(&q, f.data + f.len, &g)) {
                    if (g.field == 4 && g.data) { pbf_str(&g, args[argn], sizeof args[argn]); isstr[argn] = 1; }
                    else if (g.field == 2 && !g.data) ints[argn] = (int)(int32_t)g.v;                     /* legacy int32 */
                    else if (g.field == 5 && !g.data) ints[argn] = (int)((uint32_t)g.v >> 1 ^ -(int32_t)(g.v & 1));   /* sint32 */
                    else if (g.field == 9 && g.data) {                                                   /* string array */
                        if (nc < RING_LEDS_MAX) pbf_str(&g, colors[nc], sizeof colors[0]);
                        nc += nc < RING_LEDS_MAX; na++;
                        char *m = realloc(lines, nl + g.len + 2);                  /* bounded by the message: 64 kB */
                        if (m) { lines = m; memcpy(lines + nl, g.data, g.len); nl += g.len; lines[nl++] = '\n'; lines[nl] = 0; }
                    }
                }
                argn++;
            }
        }
        if ((key == KEY_LIVE_FRAME || key == KEY_LIVE_ANIM || key == KEY_LIVE_DESIGN_SVC || key == KEY_LIVE_STOP) && listed(key)) {
            char e[120] = ""; int rc = 0;
            float bri = (key == KEY_LIVE_FRAME ? ints[1] : ints[2]) / 255.0f;
            if (key == KEY_LIVE_FRAME) {
                if (na > nc || na > ringlive_leds()) { snprintf(e, sizeof e, "%d colours for %d LEDs", na, ringlive_leds()); rc = -1; }
                else rc = ringlive_frame(colors, nc, bri, ints[2], e, sizeof e);
            }
            else if (key == KEY_LIVE_ANIM) rc = ringlive_animate(lines ? lines : "", nl, ints[1], bri, e, sizeof e);
            else if (key == KEY_LIVE_DESIGN_SVC) rc = ringlive_design(args[0], ints[1], bri, e, sizeof e);
            else ringlive_clear();
            if (rc) { char e2[200]; log_private("light ring live: %-s", log_unnamed(e2, sizeof e2, e, key == KEY_LIVE_DESIGN_SVC ? args[0] : "")); }   /* (a design's name, the owner's: kept out) */
            send_live_states();
            free(lines);
            break;
        }
        free(lines);
        if (key == KEY_CLOCK_SHOW && listed(KEY_CLOCK_SHOW)) {           /* text for a moment or for good (display.c) */
            char e[120];
            if (display_show(args[0], ints[1], e, sizeof e)) fprintf(stderr, "clock display: %s\n", e);     /* (says where, not the text) */
            break;
        }
        if (key == KEY_RING_LEDS && listed(KEY_RING_LEDS)) { ring_leds_from(colors, nc); break; }
        /* a plugin's action (4.10): from Home Assistant itself, the keyed link, as Drop In's */
        if (PLUGIN_KEY(key)) {
            if (c < 0 || !clients[c].keyed) { fprintf(stderr, "plugin: an action refused, it did not come over the keyed connection\n"); break; }
            /* (each argument as its manifest types it, plugin.c action_send: an empty string is no field on the wire) */
            if (plugin_action(key, args, ints, argn)) fprintf(stderr, "plugin: an action its plugin cannot take now\n");
            break;
        }
        /* Drop In from Home Assistant (an automation, the voice blueprint): it may open another Echo's microphone, so
         * only over the keyed link too */
        if (key == KEY_PHONE_SERVICE && listed(KEY_PHONE_SERVICE)) {
            char e[80];
            if (c < 0 || !clients[c].keyed) fprintf(stderr, "phone: a call refused, the action did not come over the keyed connection\n");
            else if (hfp_dial(args[0], e, sizeof e)) fprintf(stderr, "phone: no call: %s\n", e);
            break;
        }
        if (key == KEY_DROPIN_SERVICE && listed(KEY_DROPIN_SERVICE)) {
            char e[120];
            if (c < 0 || !clients[c].keyed) fprintf(stderr, "drop in: refused, the action did not come over the keyed connection\n");
            else if (dropin_call(args[0], e, sizeof e)) { char e2[200]; log_private("drop in: %s: %-s", args[0], log_unnamed(e2, sizeof e2, e, args[0])); }   /* (whom, as a person named it: kept out; the reason kept) */
            break;
        }
        /* the network key only from Home Assistant itself: a client holding the device key (without one, anyone on the
         * network could connect and hand this Echo a network) */
        if (key != KEY_ARB_SERVICE || !arb_running()) break;
        if (c < 0 || !clients[c].keyed) { fprintf(stderr, "arbitration: key refused, it did not come over the keyed connection\n"); break; }
        arb_key(args[0], args[1]);
    } break;
    case SUBSCRIBE_VA: {
        int sub = 0; unsigned flags = 0;
        while (pb_next(&p, end, &f)) { if (f.field == 1) sub = f.v != 0; else if (f.field == 2) flags = (unsigned)f.v; }
        /* Retire a dirty connection even if another client now owns voice. */
        if (sub && c >= 0 && clients[c].va_dirty) {
            close_va_client(reply_fd, "cannot reuse connection after unfinished request"); keep = 0;
            break;
        }
        if (sub && va_fd >= 0 && va_fd != reply_fd) { fprintf(stderr, "voice assistant: a second client tried to subscribe, ignored\n"); break; }
        if (!sub && va_fd != reply_fd) break;
        int wake_audio = sub && (flags & SUB_WAKE_WORD_AUDIO) && core_local_wake;
        fprintf(stderr, "voice assistant: %s%s\n", sub ? "subscribed" : "unsubscribed",
                wake_audio ? ", with the wake word's audio" : "");
        if (!sub) {
            if (c >= 0) {
                struct outq *q = clients[c].out;
                pthread_mutex_lock(&q->mu);
                if (out_voice_pending(q)) {
                    out_discard(q);
                    clients[c].closing = 1;
                    keep = 0;
                    fprintf(stderr, "voice assistant: unsubscribed, closing voice link with pending voice frames\n");
                } else if (start_in_flight || cancel_drain || run_active || cancelled != CANCEL_NONE || error_ended)
                    clients[c].va_dirty = 1;
                pthread_mutex_unlock(&q->mu);
            }
            va_fd = -1; clear_va_state(); core_link(1, 0);
        } else if (va_fd < 0) {
            clear_va_state(); va_fd = reply_fd;
            if (!++va_sub_gen) ++va_sub_gen;
            va_wake_audio = wake_audio;
            core_link(1, 1);
        } else va_wake_audio = wake_audio;
    } break;
    case VA_RESPONSE: {
        if (reply_fd != va_fd) break;
        int refused = 0;
        while (pb_next(&p, end, &f)) if (f.field == 2 && f.v) refused = 1;
        if (!start_in_flight) {
            if (refused) fprintf(stderr, "pipeline: ignored unsolicited start refusal\n");
            break;
        }
        start_in_flight = 0;
        if (start_queued) {
            if (refused) {
                clear_cancelled(); error_ended = 0;
                if (core_voice_is(&proto_esphome)) core_clear_abort();
            }
            if (!cancel_drain) flush_queued_start();
        } else if (refused) {
            if (core_voice_is(&proto_esphome) && run_active) fail_refused_start();
            else {
                clear_cancelled(); error_ended = 0;
                if (core_voice_is(&proto_esphome)) core_clear_abort();
                fprintf(stderr, "pipeline: ignored stale start refusal\n");
            }
        }
        break;
    }
    case VA_AUDIO:
        if (reply_fd != va_fd) break;
        if (core_voice_is(&proto_esphome))
            while (pb_next(&p, end, &f)) if (f.field == 1 && f.data && core_tts_data(f.data, f.len) < 0) {
                fprintf(stderr, "play: could not queue ESPHome audio\n");
                break;
            }
        break;
    case VA_EVENT:
        if (reply_fd != va_fd) break;
        if (core_voice_is(&proto_esphome)) on_event(p, end);
        else {
            /* Keep track of the previous run's end even while Wyoming owns voice. */
            while (pb_next(&p, end, &f)) if (f.field == 1 && f.wire == 0 && f.v == EV_RUN_END) {
                if (cancelled == CANCEL_YIELDED || cancel_drain) clear_cancelled();
                error_ended = 0;
                break;
            }
        }
        break;
    case VA_TIMER_EVENT:   on_timer(p, end); break;
    case VA_ANNOUNCE:      on_announce(p, end); break;
    case VA_CONFIG_REQ:    send_va_config(); break;
    case VA_SET_CONFIG:    if (core_local_wake) on_va_set_config(p, end); break;
    case MEDIA_PLAYER_COMMAND: on_mp_command(p, end); break;
    case BLE_SUBSCRIBE: case BLE_UNSUBSCRIBE:
        if (c < 0 || !bt_proxy()) break;
        clients[c].ble = type == BLE_SUBSCRIBE;         /* flags ignored: raw advertisements are all we send */
        ble_update(); if (type == BLE_SUBSCRIBE) send_scanner_state();
        break;
    case BLE_SCANNER_SET_MODE:
        if (!bt_proxy()) break;
        ble_mode = BLE_PASSIVE;                         /* the zero value: an empty message */
        while (pb_next(&p, end, &f)) if (f.field == 1 && f.v == BLE_ACTIVE) ble_mode = BLE_ACTIVE;
        ble_update(); send_scanner_state();
        break;
    case BLE_CONN_FREE_REQ: if (c >= 0 && bt_proxy()) { clients[c].ble_free = 1; send_slots(1); } break;
    case BLE_DEVICE_REQ: case BLE_SERVICES_REQ: case BLE_READ_REQ: case BLE_READ_DESC_REQ: case BLE_WRITE_REQ:
    case BLE_WRITE_DESC_REQ: case BLE_NOTIFY_REQ:
        if (bt_proxy() && c >= 0) { clients[c].ble_user = 1; on_ble_request(type, p, end); }
        break;
    case SET_KEY_REQ: {
        /* Without a key: from an encrypted (zero-PSK) connection only, so the key never crosses the network readable.
         * With one: only from a connection that has it (Home Assistant rotating or clearing it). */
        const unsigned char *k = NULL; size_t kl = 0; int ok = 0;
        while (pb_next(&p, end, &f)) if (f.field == 1 && f.data) { k = f.data; kl = f.len; }
        if (c >= 0 && (have_key ? clients[c].keyed : clients[c].enc)) { ok = key_set(k, kl); if (ok && have_key) clients[c].keyed = 1; }
        else if (!have_key && c >= 0 && !clients[c].enc) {
            /* Home Assistant before 2026.8 (core PR 176144) sends a new key over the plaintext link it has, where anyone
             * on the network reads it; it never tries the zero-PSK way, so this Echo stays without a key, and its clock
             * without Home Assistant's time (issue #310).  Kept per link, for the page (key_refused) */
            if (!clients[c].plain_key) fprintf(stderr, "encryption: key change refused (plaintext connection; Home Assistant before 2026.8 sends the key that way: update it, or set a key by hand)\n");
            clients[c].plain_key = 1;
        } else fprintf(stderr, "encryption: key change refused (%s connection)\n", have_key ? "unkeyed" : "plaintext");
        PB(b, 8); pb_uint(&b, 1, ok); send_msg(SET_KEY_RESP, &b);
    } break;
    }
    pthread_mutex_unlock(&core_lock);
    return keep;
}

static int read_varint(int fd, uint32_t *out)
{
    uint32_t v = 0; unsigned char c;
    for (int sh = 0; sh < 35; sh += 7) { if (read_full(fd, &c, 1) != 1) return -1; v |= (uint32_t)(c & 0x7f) << sh; if (!(c & 0x80)) { *out = v; return 0; } }
    return -1;
}

/* Body of a Noise frame whose 0x01 has been read.  buf holds 64 KiB, the most a frame can carry.  -1 on error. */
static long read_frame(int fd, unsigned char *buf)
{
    unsigned char h[2];
    if (read_full(fd, h, 2) != 2) return -1;
    size_t len = (size_t)h[0] << 8 | h[1];
    return len && read_full(fd, buf, len) != (ssize_t)len ? -1 : (long)len;
}

/* Client hello (ignored), handshake message 1, our server hello and message 2.  With a key only that key gets through;
 * without one only the all-zero PSK, which is what Home Assistant uses to set the key.  0 = encrypted from here on.
 * The hello and a refusal are queued without core_lock: until the handshake every flag of the slot is 0, so no other
 * thread queues to this link yet (send_to's callers go by them).  A message to a link before its handshake would have to
 * change that.  Message 2 goes under the lock with enc set. */
static int noise_handshake(int fd, struct outq *q, int slot, unsigned char *buf)
{
    static const uint8_t zero[32]; uint8_t psk[32], payload[64], out[32 + NOISE_TAG + 1]; unsigned char pre;
    struct noise_hs hs; struct noise_cs tx, rx; char hello[160]; int keyed; long n;
    if (read_frame(fd, buf) < 0 || read_full(fd, &pre, 1) != 1 || pre != 1 || (n = read_frame(fd, buf)) < 1 || buf[0] != 0) return -1;
    pthread_mutex_lock(&core_lock);
    keyed = have_key; memcpy(psk, have_key ? api_key : zero, 32);
    pthread_mutex_unlock(&core_lock);
    size_t hl = 1 + snprintf(hello + 1, sizeof hello - 1, "%s%c%s", node_name(), 0, mac_plain()) + 1;
    hello[0] = 1;                                       /* chosen protocol: Noise */
    if (write_frame(q, hello, hl, OUT_OTHER) < 0) return -1;
    noise_nn_responder_init(&hs, "NoiseAPIInit\0\0", 14);
    if (n - 1 > 32 + NOISE_TAG + (long)sizeof payload || noise_nn_read_msg1(&hs, psk, buf + 1, n - 1, payload) < 0) {
        static const char fail[] = "\x01Handshake MAC failure";           /* what the client turns into "invalid key" */
        write_frame(q, fail, sizeof fail - 1, OUT_OTHER);
        fprintf(stderr, "encryption: handshake with the wrong key (%s)\n", keyed ? "not the device key" : "no key set yet, expected the zero PSK");
        memset(psk, 0, sizeof psk);
        return -1;
    }
    memset(psk, 0, sizeof psk);
    out[0] = 0;                                         /* handshake OK */
    size_t ml = noise_nn_write_msg2(&hs, NULL, 0, out + 1, &tx, &rx);
    pthread_mutex_lock(&core_lock);
    clients[slot].tx = tx; clients[slot].rx = rx; clients[slot].enc = 1; clients[slot].keyed = keyed;
    int rc = write_frame(q, out, ml + 1, OUT_OTHER);    /* under the lock: no state may overtake it */
    pthread_mutex_unlock(&core_lock);
    memset(&tx, 0, sizeof tx); memset(&rx, 0, sizeof rx);
    return rc;
}

static void serve(int fd)
{
    unsigned char *buf = malloc(1 << 16), *pt = malloc(1 << 16), pre; uint32_t len, type, cap = 1 << 16; int slot = -1, n = 0, enc = 0;
    struct outq *q = buf && pt ? out_open(fd) : NULL;
    if (!q) { free(buf); free(pt); fprintf(stderr, "client refused: out of memory\n"); return; }
    pthread_mutex_lock(&core_lock);
    { static int loaded; if (!loaded) { loaded = 1; have_light = !isnan(core_lux()); have_auto = core_led_has_auto(); settings_load(); key_load();
                                       pthread_t t;
                                       pthread_create(&t, NULL, light_thread, NULL); pthread_detach(t);
                                       adbwifi_start(adb_changed); wifimotion_start(wifi_changed); wifirssi_start(wifirssi_changed);
                                       ultrasound_start(ultrasound_changed); ambtemp_start(ambtemp_changed); jack_start(jack_changed);
                                       update_start(update_changed);
                                       if (core_bluetooth(-1)) { ble_start(&ble_handler); a2dp_start(bt_changed); } } }
    for (int i = 0; i < MAX_CLIENTS; i++) { if (clients[i].fd < 0 && slot < 0) slot = i; n += clients[i].fd >= 0; }
    if (slot >= 0) {
        clients[slot].fd = fd; clients[slot].out = q;
        if (!n) core_link(1, 0);
    }
    int keyed = have_key;
    pthread_mutex_unlock(&core_lock);
    if (slot < 0) { fprintf(stderr, "client refused: %d connections already\n", MAX_CLIENTS); out_close(q); free(buf); free(pt); return; }
    reply_fd = fd;

    if (read_full(fd, &pre, 1) != 1) goto done;
    if (pre == 1) {
        if (noise_handshake(fd, q, slot, buf)) goto done;
        enc = 1;
    } else if (keyed) {                                 /* the client sees 0x01 and reports "requires encryption"
                                                         * (no lock: nothing else queues here yet, noise_handshake) */
        fprintf(stderr, "encryption: plaintext connection refused, the device has a key\n");
        write_frame(q, "", 0, OUT_OTHER);
        goto done;
    }
    LOGT(LOG_NETWORK, "client connected (%d, %s)\n", n + 1, enc ? (keyed ? "encrypted" : "zero-PSK, to set the key") : "plaintext");

    for (int first = 1;; first = 0) {
        const unsigned char *msg = buf;
        if (enc) {
            long fl, pl;
            if (read_full(fd, &pre, 1) != 1 || pre != 1 || (fl = read_frame(fd, buf)) < 0) break;
            if ((pl = noise_decrypt(&clients[slot].rx, buf, fl, pt)) < 4) { fprintf(stderr, "encryption: bad frame, closing\n"); break; }
            type = pt[0] << 8 | pt[1]; len = pt[2] << 8 | pt[3];
            if (len != (uint32_t)pl - 4) break;
            msg = pt + 4;
        } else {
            if (!first && read_full(fd, &pre, 1) != 1) break;
            if (pre != 0) break;
            if (read_varint(fd, &len) || read_varint(fd, &type) || len > (1 << 20)) break;
            if (len > cap) { unsigned char *nb = realloc(buf, len); if (!nb) break; buf = nb; cap = len; msg = buf; }
            if (len && read_full(fd, buf, len) != (ssize_t)len) break;
        }
        if (!handle(type, msg, len)) break;
    }

done:

    pthread_mutex_lock(&core_lock);
    if (announce_fd == fd) {
        announce_fd = -1;
        cancel_announcement_follow_up();
    }
    if (media_cur && media_cur->announce_fd == fd) {
        media_cur->announce_fd = -1;
        media_cur->start_conversation = 0;
    }
    if (pending_reply.active && pending_reply.resp_fd == fd) pending_reply.resp_fd = -1;
    memset(&clients[slot], 0, sizeof clients[slot]);
    clients[slot].fd = -1;
    n = 0;
    ble_update();
    if (!ble_subscribers()) {                           /* nobody left to use them */
        int users = 0;
        for (int i = 0; i < MAX_CLIENTS; i++) users += clients[i].fd >= 0 && (clients[i].ble_free || clients[i].ble_user);
        /* a connect still queued too: ble_connections() lists it only once ble.c's thread took it */
        if (!users) ble_disconnect_all();
    }
    for (int i = 0; i < MAX_CLIENTS; i++) n += clients[i].fd >= 0;
    if (va_fd == fd) {                 /* the voice assistant's client left: pipelines end */
        va_fd = -1; clear_va_state();
        core_link(n > 0, 0);
    } else if (!n) core_link(0, 0);
    pthread_mutex_unlock(&core_lock);
    out_close(q);                       /* before serve_thread closes fd: the writer must not write to a reused number */
    free(buf); free(pt);
    LOGT(LOG_NETWORK, "client disconnected (%d left)\n", n);
}

/* lock held: another Echo's "arbitration_key" action, run by Home Assistant (needs "Allow the device to perform Home
 * Assistant actions" on this one, or Home Assistant raises a repair instead) */
static int arb_send(const char *node, const char *network, const char *key)
{
    PB(b, 512); char svc[96]; int n = 0;
    snprintf(svc, sizeof svc, "esphome.%s_arbitration_key", node);
    for (char *c = svc; *c; c++) if (*c == '-') *c = '_';
    pb_str(&b, 1, svc); pb_map(&b, 2, "network", network); pb_map(&b, 2, "key", key);
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].actions) { send_to(clients[i].fd, HA_ACTION, &b); n++; }
    return n ? 0 : -1;
}

static void arb_changed(void) { for (int k = KEY_ARB_JOIN; k <= KEY_ARB_PEERS; k++) send_setting(k); }

/* lock held: our arbitration tag as scanned (arb.c).  An event, which HA fires for any device it adopted, "perform
 * actions" or not (esphome manager: is_event before the permission check); only to Home Assistant itself */
static int arb_scan(const char *tag_id)
{
    PB(b, 160); int n = 0;
    pb_str(&b, 1, "esphome.tag_scanned"); pb_map(&b, 2, "tag_id", tag_id); pb_uint(&b, 5, 1);
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].actions && clients[i].keyed) { send_to(clients[i].fd, HA_ACTION, &b); n++; }
    return n ? 0 : -1;
}

/* Home Assistant's home location, for the time zone's name (clock.c clock_home, geo.c): zone.home's latitude and
 * longitude, subscribed on each keyed link (no permission needed, as arb_request's), every change sent.  Lock held */
static double home_at[2] = { NAN, NAN };
static void home_subscribe(int c)
{
    static const char *const attrs[2] = { "latitude", "longitude" };
    home_at[0] = home_at[1] = NAN;
    clock_home_expect();
    for (int i = 0; i < 2; i++) {
        PB(b, 96); pb_str(&b, 1, "zone.home"); pb_str(&b, 2, attrs[i]);
        send_to(clients[c].fd, HA_STATE_SUB, &b);
    }
}
static void home_state(const char *attr, const char *v)
{
    char *e; double d = strtod(v, &e);
    int i = !strcmp(attr, "latitude") ? 0 : !strcmp(attr, "longitude") ? 1 : -1;
    if (i < 0) return;
    home_at[i] = e != v && !*e ? d : NAN;               /* HA sends str(float); anything else: none */
    if (!isnan(home_at[0]) && !isnan(home_at[1])) clock_home(home_at[0], home_at[1]);
}

/* lock held: ask Home Assistant once for an entity's state (needs no permission: HA answers any device) */
static int arb_request(const char *entity)
{
    PB(b, 160); int n = 0;
    pb_str(&b, 1, entity); pb_uint(&b, 3, 1);           /* once: no lasting subscription to pile up in HA */
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].ha_states && clients[i].keyed) { send_to(clients[i].fd, HA_STATE_SUB, &b); n++; }
    return n ? 0 : -1;
}

static void sound(const char *event)    /* lock held */
{
    PB(b, 64); pb_fixed32(&b, 1, KEY_SOUND); pb_str(&b, 2, event);
    if (listed(KEY_SOUND)) send_state(EVENT, &b);
    fprintf(stderr, "sound: %s\n", event);
}

static void button(const char *event)   /* lock held */
{
    PB(b, 64); pb_fixed32(&b, 1, KEY_BUTTON); pb_str(&b, 2, event);
    send_state(EVENT, &b);
}

static void wake_event(const char *event)       /* lock held */
{
    PB(b, 64); pb_fixed32(&b, 1, KEY_WAKE); pb_str(&b, 2, event);
    if (listed(KEY_WAKE)) { send_state(EVENT, &b); LOGT(LOG_REQUESTS, "wake event: %s\n", event); }
}

/* lock held.  How many of Home Assistant's own links it went out on (core.h): subscribed to states, and with the
 * device key where this Echo has one.  A link without it, while a key is set, is not Home Assistant's (it gets
 * "requires encryption" and nothing more); with no key set every link is plaintext or zero-PSK and Home Assistant's
 * is one of them, no better told apart than for anything else it does then */
static int plugin_event(const char *event)
{
    PB(b, 64); int n = 0;
    pb_fixed32(&b, 1, KEY_PLUGIN); pb_str(&b, 2, event);
    if (!listed(KEY_PLUGIN)) return 0;
    send_state(EVENT, &b);
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].states && (clients[i].keyed || !have_key)) n++;
    return n;
}

static void whispered(int on) { (void)on; send_setting(KEY_WHISPERED); }   /* lock held */
static void timers_changed(void)        /* lock held: names first, the next timer's end last */
{
    send_setting(KEY_TIMER_NAMES); send_setting(KEY_TIMER_RINGING);
    send_setting(KEY_NEXT_TIMER_NAME); send_setting(KEY_NEXT_TIMER_LENGTH); send_setting(KEY_NEXT_TIMER);
}
/* lock held: whom first.  Each state as dropin.c's loop passed it, not the one it is in now: a refusal that came at once
 * still shows calling, then idle */
static void dropin_changed(int st, const char *peer)
{
    PB(t, 128);
    pb_fixed32(&t, 1, KEY_DROPIN_PEER); pb_str(&t, 2, peer);
    if (listed(KEY_DROPIN_PEER)) send_state(TEXT_SENSOR_STATE, &t);
    t.n = 0; pb_fixed32(&t, 1, KEY_DROPIN_STATE); pb_str(&t, 2, dropin_states[st]);
    if (listed(KEY_DROPIN_STATE)) send_state(TEXT_SENSOR_STATE, &t);
}

static void dropin_result(const char *result)   /* lock held */
{
    PB(b, 64); pb_fixed32(&b, 1, KEY_DROPIN_RESULT); pb_str(&b, 2, result);
    if (listed(KEY_DROPIN_RESULT)) send_state(EVENT, &b);
}

/* lock held: what hfp_status says now, every entity of it */
static void phone_changed(void) { send_setting(KEY_PHONE_DEVICE); send_setting(KEY_PHONE_CALLER); send_setting(KEY_PHONE_STATE); send_setting(KEY_PHONE_WAITING); }

static int keyed(void) { return have_key; }            /* lock held */

/* lock held: 1 while a link of Home Assistant's (subscribed to states) is up that sent this Echo its key over
 * plaintext and was refused: a Home Assistant older than 2026.8, which never gives the key the way it is taken */
static int key_refused(void)
{
    if (have_key) return 0;
    for (int c = 0; c < MAX_CLIENTS; c++) if (clients[c].fd >= 0 && clients[c].states && clients[c].plain_key) return 1;
    return 0;
}

/* lock held: Home Assistant's own addresses, for the radio's ports (radio.c).  With a device key set only the links
 * that hold it (a stranger on the LAN may connect to the API port, but not with the key); before that every link that
 * subscribed to states, which is what Home Assistant's integration does first */
static int peers(uint32_t *addr, int max)
{
    int n = 0;
    for (int c = 0; c < MAX_CLIENTS && n < max; c++) {
        struct sockaddr_in a; socklen_t l = sizeof a;
        if (clients[c].fd < 0 || (have_key ? !clients[c].keyed : !clients[c].states)) continue;
        if (getpeername(clients[c].fd, (struct sockaddr *)&a, &l) || a.sin_family != AF_INET) continue;
        int dup = 0;
        for (int i = 0; i < n; i++) dup |= addr[i] == a.sin_addr.s_addr;
        if (!dup) addr[n++] = a.sin_addr.s_addr;
    }
    return n;
}

const struct proto proto_esphome = { "esphome", 26053, 1, serve, start, audio, stop, cancel, played, volume_changed, mute_changed, print_mdns, bt_device,
                                     arb_send, arb_changed, sound, whispered, arb_request, settings_changed, entities_changed, arb_scan,
                                     timers_changed, dropin_changed, dropin_result, button, wake_event, end_audio, reply_cut, plugin_event,
                                     plugin_entity, music_changed, phone_changed, keyed, peers, .voice_busy = voice_busy,
                                     .key_refused = key_refused, .start_wake = start_wake, .wake_audio_wanted = wake_audio_wanted };
