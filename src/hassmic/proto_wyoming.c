/* Wyoming satellite protocol: Home Assistant connects to us (wyoming integration). */
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <poll.h>
#include <time.h>
#include "board.h"
#include "logread.h"
#include "core.h"
#include "json.h"
#include "netaddr.h"
#include "netio.h"
#include "plugin.h"
#include "screen.h"
#include "wyoming.h"

#define TTS_RATE 22050      /* assumed when audio-start carries no rate */
#define WAKE_JSON_BYTES (6 * 64 + 3)             /* a six-byte escape per byte of a wake word name, plus quotes */
#define WYOMING_MAX_CLIPS 32

static int client = -1;
/* Lock held. More than one closed clip can await playback, even after its client disconnects. */
static int reply_open;                         /* between audio-start and audio-stop */
static unsigned reply_stops, discard_stops;    /* queued stops, and the leading stops whose clips were discarded */
static unsigned cut_stops;                     /* clips already started when the remote wake word was heard */
static int last_stop_cut;
static pthread_cond_t reply_done = PTHREAD_COND_INITIALIZER;      /* wait with core_lock */
static unsigned reply_frame;                    /* PCM bytes across all channels */
static uint32_t allowed_net, allowed_mask;

static void send_event(const char *type, const char *data, const void *payload, size_t len)
{
    if (client >= 0 && wy_write(client, type, data, payload, len) < 0)
        shutdown(client, SHUT_RDWR);        /* reader thread notices and cleans up */
}

static void wake_name_json(char *out, size_t cap, const char *name)
{
    if (!*name || json_esc(out, cap, name) < 0) json_esc(out, cap, "alexa");
}

static void start(void)
{
    char data[512], wake[WAKE_JSON_BYTES + 20] = "";
    int local = core_wyoming_local_wake();
    if (local) {
        char name[WAKE_JSON_BYTES];
        wake_name_json(name, sizeof name, core_wake_phrase());
        snprintf(wake, sizeof wake, ",\"wake_word_name\":%s", name);
    }
    snprintf(data, sizeof data,
             "{\"start_stage\":\"%s\",\"end_stage\":\"tts\",\"restart_on_end\":false%s}",
             (local || core_follow_up()) ? "asr" : "wake", wake);
    send_event("run-pipeline", data, NULL, 0);
}

static void audio(const void *pcm, size_t len)
{
    char data[96]; struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    snprintf(data, sizeof data, "{\"rate\":16000,\"width\":2,\"channels\":1,\"timestamp\":%lld}",
             (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
    send_event("audio-chunk", data, pcm, len);
}

static void played(int ok)
{
    last_stop_cut = 0;
    if (!reply_stops) return;
    reply_stops--;
    if (cut_stops) { cut_stops--; last_stop_cut = 1; }
    if (discard_stops) {
        if (!--discard_stops) pthread_cond_signal(&reply_done);
    } else if (ok) send_event("played", NULL, NULL, 0);
    else send_event("error", "{\"code\":\"audio-playback-failed\",\"text\":\"Audio playback failed\"}", NULL, 0);
}

int wyoming_reply_active(void) { return (reply_open || reply_stops) && !discard_stops; }
int wyoming_reply_open(void) { return reply_open && !discard_stops; }
int wyoming_discarding(void) { return discard_stops != 0; }
void wyoming_cut_reply(void) { cut_stops = reply_stops + (unsigned)reply_open; }
void wyoming_clear_cut(void) { cut_stops = 0; last_stop_cut = 0; }
int wyoming_last_stop_cut(void) { return last_stop_cut; }
int wyoming_cutting(void) { return cut_stops != 0; }

int wyoming_discard_reply(void)
{
    wyoming_clear_cut();
    if (!reply_open && !reply_stops) return 0;
    if (discard_stops) return 1;
    int needs_stop = reply_open;
    reply_open = 0;
    reply_stops += needs_stop;
    discard_stops = reply_stops;
    core_tts_discard(needs_stop);
    return 1;
}

void wyoming_end_reply(void)
{
    if (!reply_open) return;
    reply_open = 0;
    reply_stops++;
    core_tts_end();
}

static void wait_for_reply(void)
{
    /* A new reply only waits for discarded clips to reach their last stop. */
    while (discard_stops) pthread_cond_wait(&reply_done, &core_lock);
}

static void send_info(int dual)
{
    char data[2048], name[512], words[CORE_WAKE_ACTIVE_MAX * (WAKE_JSON_BYTES + 1)] = "";
    int max_words = 1;
    json_esc(name, sizeof name, core_name);
    if (core_wyoming_local_wake()) {
        const struct core_wake_word *list;
        int active[CORE_WAKE_ACTIVE_MAX], n_words = core_wake_words(&list), n_active = core_wake_active(active);
        size_t used = 0;
        for (int i = 0; i < n_active; i++) {
            if (active[i] < 0 || active[i] >= n_words) continue;
            char word[WAKE_JSON_BYTES];
            wake_name_json(word, sizeof word, list[active[i]].name);
            used += snprintf(words + used, sizeof words - used, "%s%s", used ? "," : "", word);
        }
        if (!used) wake_name_json(words, sizeof words, "");
        if (n_words) max_words = core_wake_max();
    }
    snprintf(data, sizeof data,
             "{\"asr\":[],\"tts\":[],\"handle\":[],\"intent\":[],\"wake\":[],\"mic\":[],\"snd\":[],"
             "\"satellite\":{\"name\":%s,\"attribution\":{\"name\":\"hassmic\",\"url\":\"\"},"
             "\"installed\":true,\"description\":\"%s with Amazon audio front end\",\"version\":\"" VERSION "\","
             "\"area\":null,\"has_vad\":false,\"active_wake_words\":[%s],\"max_active_wake_words\":%d,"
             "\"supports_trigger\":%s}}", name, board.model, words, max_words, dual ? "false" : "true");
    send_event("info", data, NULL, 0);
}

static void audio_chunk(const struct wy_event *ev)                /* lock held */
{
    /* Audio and control events share this reader. The playback thread handles the queued PCM. */
    if (core_quitting() || !reply_open || !ev->payload_len || ev->payload_len % reply_frame) return;
    if (core_tts_data(ev->payload, ev->payload_len) < 0) {
        fprintf(stderr, "Wyoming: could not queue playback audio\n");
        send_event("error", "{\"code\":\"audio-queue-full\",\"text\":\"Playback queue full\"}", NULL, 0);
        core_pipeline_finish();
    }
}

static void voice_event(const struct wy_event *ev)                 /* lock held */
{
    const char *t = ev->type;
    /* Home Assistant's wake word (-w remote): as ESPHome's WAKE_WORD_END, what the Echo does on one of its own (the
     * sound, the ring, listening mode) and where a request begins, a plugin's copy with it (core_remote_wake).  Until
     * a review of b294fa0 (M3) only the state: no copy under Wyoming, and the transcript went to the last request's
     * number.  (With the wake word here no detection comes: the run starts at speech to text) */
    if (!strcmp(t, "detection")) {
        if (core_voice_ready(&proto_wyoming)) core_remote_wake();
    }
    else if (!strcmp(t, "voice-stopped") || !strcmp(t, "transcript")) {
        if (!strcmp(t, "transcript")) {
            char text[256] = "";
            wy_json_str(strchr(ev->json, '\n') ? strchr(ev->json, '\n') : ev->json, "text", text, sizeof text);
            log_private("transcript: %s", text);
            screen_words(SCREEN_WORDS_HEARD, text);              /* Wyoming tells no reply text, only the words */
            /* request.text (3.6): as the screen has it.  Wyoming's transcript is not asked of core_transcript (the
             * satellite protocol has no cancel to stop a ring with): what Home Assistant heard, "stop" too, is passed */
            plugin_request_text(PLUGIN_TEXT_HEARD, text);
            core_mic_off();
        }
        if (core_state() == LISTENING) core_set_state(THINKING);
    } else if (!strcmp(t, "audio-start")) {
        long rate = TTS_RATE, ch = 1, width = 2;
        wy_json_int(ev->json, "rate", &rate); wy_json_int(ev->json, "channels", &ch); wy_json_int(ev->json, "width", &width);
        /* A duplex agent may answer a new remote detection by starting the next clip without an
         * audio-stop for the interrupted one. No stop, so no played event or pipeline end for it. */
        int replace = reply_open && cut_stops > reply_stops && !core_tts_flushing();
        if ((reply_open && !replace) || width != 2 || rate < 8000 || rate > 48000 || (ch != 1 && ch != 2))
            send_event("error", "{\"code\":\"invalid-audio\",\"text\":\"Unsupported or overlapping audio-start\"}", NULL, 0);
        else if (reply_stops >= WYOMING_MAX_CLIPS)
            send_event("error", "{\"code\":\"audio-queue-full\",\"text\":\"Too many queued audio clips\"}", NULL, 0);
        else if (!core_quitting()) {
            if (core_tts_begin(rate, ch, 0) < 0)
                send_event("error", "{\"code\":\"audio-queue-full\",\"text\":\"Playback queue full\"}", NULL, 0);
            else { if (replace) cut_stops--; reply_frame = 2 * ch; reply_open = 1; }
        }
    } else if (!strcmp(t, "audio-chunk")) {
        audio_chunk(ev);
    } else if (!strcmp(t, "audio-stop")) {
        wyoming_end_reply();
    } else if (!strcmp(t, "error")) {
        char code[64] = "";
        log_private("server error: %s", ev->json);           /* (its text may quote what was said) */
        wy_json_str(ev->json, "code", code, sizeof code);
        if (!strcmp(code, "stt-no-text-recognized")) core_no_speech(); else core_error();     /* nothing said: quietly */
    }
}

static void handle(const struct wy_event *ev, int dual)
{
    const char *t = ev->type;
    pthread_mutex_lock(&core_lock);
    if (!strcmp(t, "audio-start") || !strcmp(t, "run-satellite")) wait_for_reply();
    if (!strcmp(t, "ping")) send_event("pong", NULL, NULL, 0);
    else if (!strcmp(t, "describe")) send_info(dual);
    else if (!strcmp(t, "run-satellite")) {
        LOGT(LOG_NETWORK, "satellite: running\n");
        if (dual) core_wyoming_link(1); else core_link(1, 1);
    } else if (!strcmp(t, "pause-satellite")) {
        if (dual) core_wyoming_link(0); else core_link_pause();
    } else if (!discard_stops && (!dual || (core_voice_ready(&proto_wyoming) && !esphome_media_busy()))) {
        voice_event(ev);
    } else if (dual && core_wyoming_requested() && !strcmp(t, "audio-start")) {
        /* A proactive clip can arrive while run-satellite still waits for Assist or
         * while ESPHome has the speaker. Only accepted clips get a played event. */
        send_event("error", "{\"code\":\"audio-queue-full\",\"text\":\"Speaker in use\"}", NULL, 0);
    }
    pthread_mutex_unlock(&core_lock);
}

static int wait_readable(int fd)
{
    struct pollfd p = { .fd = fd, .events = POLLIN };
    while (!core_quitting()) {
        int r = poll(&p, 1, 250);
        if (r > 0) return 1;
        if (r < 0 && errno != EINTR) return 0;
    }
    return 0;
}

static void serve_client(int fd, int dual)
{
    struct wy_reader rd; static struct wy_event ev;
    if (wy_reader_init(&rd, fd) < 0) return;
    pthread_mutex_lock(&core_lock);
    wait_for_reply();
    client = fd;
    if (!dual) core_link(1, 0);
    pthread_mutex_unlock(&core_lock);
    LOGT(LOG_NETWORK, "client connected\n");

    while (wait_readable(fd) && wy_read(&rd, &ev) > 0) handle(&ev, dual);

    pthread_mutex_lock(&core_lock);
    client = -1;
    if (dual) core_wyoming_link(0); else core_link(0, 0);
    pthread_mutex_unlock(&core_lock);
    wy_reader_free(&rd);
    LOGT(LOG_NETWORK, "client disconnected\n");
}

static void serve(int fd) { serve_client(fd, 0); }

int wyoming_parse_allow(const char *spec, uint32_t *net, uint32_t *mask)
{
    const char *slash = strchr(spec, '/');
    struct in_addr addr;
    uint32_t mask_h = UINT32_MAX;
    if (!slash) {
        if (inet_pton(AF_INET, spec, &addr) != 1) return -1;
    } else {
        char ip[INET_ADDRSTRLEN];
        size_t len = (size_t)(slash - spec);
        if (!len || len >= sizeof ip) return -1;
        memcpy(ip, spec, len);
        ip[len] = '\0';
        if (inet_pton(AF_INET, ip, &addr) != 1) return -1;

        const char *m = slash + 1;
        if (strchr(m, '.')) {
            struct in_addr mask_in;
            if (inet_pton(AF_INET, m, &mask_in) != 1) return -1;
            mask_h = ntohl(mask_in.s_addr);
            uint32_t inv = ~mask_h;
            if (inv & (inv + 1u)) return -1;
        } else {
            size_t digits = strlen(m);
            if (!digits || digits > 2 || (digits == 2 && m[0] == '0')) return -1;
            unsigned prefix = 0;
            for (; *m; m++) {
                if (*m < '0' || *m > '9') return -1;
                prefix = prefix * 10 + (unsigned)(*m - '0');
            }
            if (prefix > 32) return -1;
            mask_h = prefix ? (UINT32_MAX << (32 - prefix)) : 0u;
        }
    }

    uint32_t addr_h = ntohl(addr.s_addr);
    if (addr_h & ~mask_h) return -1;
    uint32_t last_h = addr_h | ~mask_h;
    if ((mask_h == UINT32_MAX && (addr_h == 0 || addr_h == UINT32_MAX)) ||
        (IN_MULTICAST(addr_h) && IN_MULTICAST(last_h))) return -1;
    *net = htonl(addr_h);
    *mask = htonl(mask_h);
    return 0;
}

static int allowed_client(int fd)
{
    struct sockaddr_in addr = {0}; socklen_t len = sizeof addr;
    if (!getpeername(fd, (struct sockaddr *)&addr, &len) && addr.sin_family == AF_INET &&
        (addr.sin_addr.s_addr & allowed_mask) == allowed_net) return 1;

    static time_t last_rejected;
    struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
    if (!last_rejected || now.tv_sec - last_rejected >= 10) {
        char ip[INET_ADDRSTRLEN] = "unknown";
        if (addr.sin_family == AF_INET) inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof ip);
        fprintf(stderr, "Wyoming: port %d rejected %s, outside the range set by -Y\n", proto_wyoming.port, ip);
        last_rejected = now.tv_sec ? now.tv_sec : 1;
    }
    return 0;
}

static void *listen_thread(void *arg)
{
    int ls = (int)(long)arg;
    while (!core_quitting()) {
        if (ls >= 0 && !wait_readable(ls)) break;
        int fd = net_accept_kept(&ls, proto_wyoming.port, "Wyoming");
        if (fd < 0) continue;
        if (!core_quitting() && allowed_client(fd)) {
            net_client_timeouts(fd);
            netaddr_link(fd, 1);
            serve_client(fd, 1);
            netaddr_link(fd, 0);
        }
        close(fd);
    }
    if (ls >= 0) close(ls);
    return NULL;
}

int wyoming_listen(uint32_t net, uint32_t mask)
{
    int ls = net_listen(proto_wyoming.port);
    pthread_t thread;
    allowed_net = net & mask;
    allowed_mask = mask;
    int err = pthread_create(&thread, NULL, listen_thread, (void *)(long)ls);
    if (err) { if (ls >= 0) close(ls); errno = err; return -1; }
    pthread_detach(thread);
    if (ls >= 0) {
        if (!mask) {
            fprintf(stderr, "Wyoming: listening on %d for any IPv4 client (unauthenticated)\n", proto_wyoming.port);
        } else {
            struct in_addr addr = { .s_addr = allowed_net };
            char ip[INET_ADDRSTRLEN];
            unsigned prefix = 0;
            for (uint32_t m = ntohl(mask); m; m <<= 1) prefix++;
            inet_ntop(AF_INET, &addr, ip, sizeof ip);
            fprintf(stderr, "Wyoming: listening on %d for %s/%u\n", proto_wyoming.port, ip, prefix);
        }
    }
    return 0;
}

static void print_mdns(void)
{
    printf("<?xml version=\"1.0\" standalone='no'?>\n<!DOCTYPE service-group SYSTEM \"avahi-service.dtd\">\n"
           "<service-group>\n  <name replace-wildcards=\"yes\">%s %%h</name>\n"
           "  <service><type>_wyoming._tcp</type><port>%d</port></service>\n</service-group>\n", core_name, core_port);
}

/* lock held: the one client's address (radio.c): Wyoming has no key, whoever is connected is Home Assistant */
static int peers(uint32_t *addr, int max)
{
    struct sockaddr_in a; socklen_t l = sizeof a;
    if (client < 0 || max < 1 || getpeername(client, (struct sockaddr *)&a, &l) || a.sin_family != AF_INET) return 0;
    addr[0] = a.sin_addr.s_addr;
    return 1;
}

const struct proto proto_wyoming = { "wyoming", 16700, 0, serve, start, audio, NULL, NULL, played, NULL, NULL, print_mdns, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                                     .peers = peers };
