/* Gemini Live API client (WebSocket BidiGenerateContent).
 *
 * Locking rule: core_lock -> glk (never glk -> core_lock).  Network I/O (connect, TLS handshake, ws_send, ws_recv)
 * runs strictly on worker threads without holding either core_lock or glk.
 */
#include "gemini.h"
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "core.h"
#include "hash.h"
#include "https.h"
#include "json.h"
#include "logread.h"
#include "screen.h"
#include "statefile.h"
#include "ws.h"

#define GEMINI_HOST       "generativelanguage.googleapis.com"
#define GEMINI_PORT       443
#define GEMINI_PATH       "/ws/google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent"
#define GEMINI_DEF_MODEL  "gemini-live-1"
#define GEMINI_DEF_VOICE  "Puck"

#define GEMINI_RING_CAP   (16000 * 2 * 4)       /* 4 s of 16 kHz mono s16le buffered while WSS connects */
#define GEMINI_CHUNK_MAX  3200                  /* 100 ms per realtimeInput.audio JSON frame */
#define GEMINI_IDLE_S     120                   /* keep warm WSS session open for 2 min between turns */
#define GEMINI_SETUP_MS   10000                 /* wait up to 10 s for setupComplete */

enum g_state { GS_OFF, GS_READY, GS_CONNECTING, GS_LISTENING, GS_THINKING, GS_SPEAKING, GS_ERROR };
static const char *const g_state_names[] = { "off", "ready", "connecting", "listening", "thinking", "speaking", "error" };

static pthread_mutex_t glk = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  gcv = PTHREAD_COND_INITIALIZER;

/* Configuration (glk held; fast atomics mirror enabled/slot/key_set for lock-free wake checks) */
static int  g_enabled;
static int  g_slot = 1;
static char g_model[GEMINI_MODEL_MAX] = GEMINI_DEF_MODEL;
static char g_voice[GEMINI_VOICE_MAX] = GEMINI_DEF_VOICE;
static char g_prompt[GEMINI_PROMPT_MAX];
static char g_key[GEMINI_KEY_MAX];

static atomic_int g_fast_enabled;
static atomic_int g_fast_slot = 1;
static atomic_int g_fast_has_key;

/* Runtime state (glk held) */
static int      g_started;
static int      g_quit;
static int      g_status = GS_OFF;
static char     g_text[192];

static unsigned g_cfg_gen = 1;                  /* bumped when config changes: forces reconnect */
static unsigned g_turn_gen;                     /* bumped on each turn start / cancel */
static int      g_turn_open;                    /* 1 while a Gemini turn owns the pipeline */
static int      g_turn_input_done;              /* 1 once audioStreamEnd should be sent */
static int      g_turn_tts;                     /* 1 once core_tts_begin() was called for this turn */
static int      g_turn_complete;                /* 1 once serverContent.turnComplete arrived */
static int      g_want_close;                   /* 1 to tear down current WebSocket */

/* PCM ring buffer (glk held) */
static uint8_t  g_ring[GEMINI_RING_CAP];
static size_t   g_rhead, g_rtail, g_rlen;

/* Active connection (owned by tx_thread; rx_thread reads until closed) */
static struct ws g_ws;
static int       g_ws_open;
static int       g_ws_fd = -1;                  /* mirror for shutdown() under glk */
static int       g_setup_state;                 /* 0 waiting, 1 ok, -1 failed */
static unsigned  g_conn_gen;                    /* cfg_gen of open connection */
static time_t    g_last_activity;

static pthread_t g_tx_thr, g_rx_thr;
static int       g_rx_running;

static void wipe(void *p, size_t n) { volatile char *c = p; while (n--) *c++ = 0; }

static void clean_line(char *s)
{
    for (; *s; s++) if (*s == '\t' || *s == '\n' || *s == '\r') *s = ' ';
}

static void state_path(char *out, size_t n)
{
    const char *d = getenv("HASSMIC_STATE");
    snprintf(out, n, "%s/gemini", d ? d : "/data/local/hassmic/state");
}

static void set_status(int st, const char *fmt, ...)        /* glk held */
{
    char msg[sizeof g_text];
    if (fmt && fmt[0]) {
        va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
        clean_line(msg);
    } else msg[0] = 0;
    g_status = st;
    snprintf(g_text, sizeof g_text, "%s", msg);
}

static void sync_fast(void)                                 /* glk held */
{
    atomic_store(&g_fast_enabled, g_enabled);
    atomic_store(&g_fast_slot, g_slot);
    atomic_store(&g_fast_has_key, g_key[0] != 0);
}

static void ring_clear(void) { g_rhead = g_rtail = g_rlen = 0; }    /* glk held */

static void ring_push(const void *data, size_t len)         /* glk held */
{
    const uint8_t *src = data;
    if (!len) return;
    if (len >= GEMINI_RING_CAP) {
        src += len - GEMINI_RING_CAP;
        len = GEMINI_RING_CAP;
        g_rhead = g_rtail = g_rlen = 0;
    }
    if (g_rlen + len > GEMINI_RING_CAP) {
        size_t drop = g_rlen + len - GEMINI_RING_CAP;
        g_rhead = (g_rhead + drop) % GEMINI_RING_CAP;
        g_rlen -= drop;
    }
    size_t first = GEMINI_RING_CAP - g_rtail;
    if (first > len) first = len;
    memcpy(g_ring + g_rtail, src, first);
    if (len > first) memcpy(g_ring, src + first, len - first);
    g_rtail = (g_rtail + len) % GEMINI_RING_CAP;
    g_rlen += len;
}

static size_t ring_pop(void *out, size_t max)               /* glk held */
{
    size_t n = g_rlen < max ? g_rlen : max;
    size_t first = GEMINI_RING_CAP - g_rhead;
    if (!n) return 0;
    if (first > n) first = n;
    memcpy(out, g_ring + g_rhead, first);
    if (n > first) memcpy((uint8_t *)out + first, g_ring, n - first);
    g_rhead = (g_rhead + n) % GEMINI_RING_CAP;
    g_rlen -= n;
    return n;
}

/* Escape/unescape '\' and '\n' so prompt stays on one line in state/gemini */
static void prompt_encode(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 2 < cap; i++) {
        if (in[i] == '\\') { out[o++] = '\\'; out[o++] = '\\'; }
        else if (in[i] == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (in[i] == '\r') continue;
        else out[o++] = in[i];
    }
    out[o] = 0;
}

static void prompt_decode(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 1 < cap; i++) {
        if (in[i] == '\\' && in[i + 1] == 'n') { out[o++] = '\n'; i++; }
        else if (in[i] == '\\' && in[i + 1] == '\\') { out[o++] = '\\'; i++; }
        else out[o++] = in[i];
    }
    out[o] = 0;
}

static void load_cfg(void)                                  /* glk held */
{
    char p[320], line[2400];
    state_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) { sync_fast(); set_status(GS_OFF, ""); return; }
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "enabled=", 8)) g_enabled = atoi(line + 8) ? 1 : 0;
        else if (!strncmp(line, "slot=", 5)) { int s = atoi(line + 5); if (s == 0 || s == 1) g_slot = s; }
        else if (!strncmp(line, "model=", 6) && line[6]) snprintf(g_model, sizeof g_model, "%.*s", (int)sizeof g_model - 1, line + 6);
        else if (!strncmp(line, "voice=", 6) && line[6]) snprintf(g_voice, sizeof g_voice, "%.*s", (int)sizeof g_voice - 1, line + 6);
        else if (!strncmp(line, "prompt=", 7)) prompt_decode(line + 7, g_prompt, sizeof g_prompt);
        else if (!strncmp(line, "key=", 4)) snprintf(g_key, sizeof g_key, "%.*s", (int)sizeof g_key - 1, line + 4);
    }
    wipe(line, sizeof line);
    fclose(f);
    sync_fast();
    set_status(g_enabled && g_key[0] ? GS_READY : GS_OFF, "");
}

static int save_cfg(void)                                   /* glk held */
{
    char p[320], ep[GEMINI_PROMPT_MAX * 2 + 1], b[GEMINI_PROMPT_MAX * 2 + GEMINI_KEY_MAX + 512];
    state_path(p, sizeof p);
    prompt_encode(g_prompt, ep, sizeof ep);
    int n = snprintf(b, sizeof b, "enabled=%d\nslot=%d\nmodel=%s\nvoice=%s\nprompt=%s\nkey=%s\n",
                     g_enabled, g_slot, g_model, g_voice, ep, g_key);
    int rc = (n > 0 && (size_t)n < sizeof b) ? statefile_write(p, 0600, b, (size_t)n) : -1;
    wipe(b, sizeof b);
    return rc;
}

static int valid_token_str(const char *s, size_t max)
{
    size_t n = strlen(s);
    if (!n || n >= max) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x21 || c > 0x7e || c == '"' || c == '\\') return 0;
    }
    return 1;
}

/* Parse HASSMIC_GEMINI_URL ("ws://host:port/path" or "wss://host:port/path") for tests; else Google endpoint. */
static int parse_endpoint(int *secure, char *host, size_t hcap, int *port, char *path, size_t pcap)
{
    const char *env = getenv("HASSMIC_GEMINI_URL");
    if (!env || !env[0]) {
        *secure = 1;
        snprintf(host, hcap, "%s", GEMINI_HOST);
        *port = GEMINI_PORT;
        snprintf(path, pcap, "%s", GEMINI_PATH);
        return 0;
    }
    if (!strncmp(env, "wss://", 6)) { *secure = 1; env += 6; *port = 443; }
    else if (!strncmp(env, "ws://", 5)) { *secure = 0; env += 5; *port = 80; }
    else return -1;
    const char *slash = strchr(env, '/');
    size_t hp_len = slash ? (size_t)(slash - env) : strlen(env);
    if (!hp_len || hp_len >= hcap) return -1;
    char hp[256];
    if (hp_len >= sizeof hp) return -1;
    memcpy(hp, env, hp_len); hp[hp_len] = 0;
    char *colon = strrchr(hp, ':');
    if (colon) {
        *colon = 0;
        int p = atoi(colon + 1);
        if (p < 1 || p > 65535) return -1;
        *port = p;
    }
    snprintf(host, hcap, "%s", hp);
    snprintf(path, pcap, "%s", slash ? slash : "/");
    return 0;
}

static unsigned parse_pcm_rate(const char *mime)
{
    if (!mime) return 24000;
    const char *r = strstr(mime, "rate=");
    if (!r) return 24000;
    long v = strtol(r + 5, NULL, 10);
    if (v >= 8000 && v <= 48000) return (unsigned)v;
    return 24000;
}

static int send_setup(struct ws *w, const char *model, const char *voice, const char *prompt)
{
    char full_model[GEMINI_MODEL_MAX + 16];
    char jm[GEMINI_MODEL_MAX * 2 + 32], jv[GEMINI_VOICE_MAX * 2 + 16], jp[GEMINI_PROMPT_MAX * 4 + 16];
    if (!strncmp(model, "models/", 7)) snprintf(full_model, sizeof full_model, "%s", model);
    else snprintf(full_model, sizeof full_model, "models/%s", model);
    if (json_esc(jm, sizeof jm, full_model) < 0 || json_esc(jv, sizeof jv, voice) < 0) return -1;
    char msg[GEMINI_PROMPT_MAX * 4 + 640];
    int n;
    if (prompt && prompt[0]) {
        if (json_esc(jp, sizeof jp, prompt) < 0) return -1;
        n = snprintf(msg, sizeof msg,
                     "{\"setup\":{\"model\":%s,\"generationConfig\":{\"responseModalities\":[\"AUDIO\"],"
                     "\"speechConfig\":{\"voiceConfig\":{\"prebuiltVoiceConfig\":{\"voiceName\":%s}}}},"
                     "\"systemInstruction\":{\"parts\":[{\"text\":%s}]},"
                     "\"inputAudioTranscription\":{},\"outputAudioTranscription\":{}}}",
                     jm, jv, jp);
    } else {
        n = snprintf(msg, sizeof msg,
                     "{\"setup\":{\"model\":%s,\"generationConfig\":{\"responseModalities\":[\"AUDIO\"],"
                     "\"speechConfig\":{\"voiceConfig\":{\"prebuiltVoiceConfig\":{\"voiceName\":%s}}}},"
                     "\"inputAudioTranscription\":{},\"outputAudioTranscription\":{}}}",
                     jm, jv);
    }
    if (n <= 0 || (size_t)n >= sizeof msg) return -1;
    return ws_send(w, WS_TEXT, msg, (size_t)n);
}

static int send_audio_chunk(struct ws *w, const uint8_t *pcm, size_t len)
{
    char b64[(GEMINI_CHUNK_MAX + 2) / 3 * 4 + 4];
    char msg[sizeof b64 + 128];
    if (!len || len > GEMINI_CHUNK_MAX) return 0;
    size_t bl = b64_encode(pcm, len, b64, 0, 1);
    int n = snprintf(msg, sizeof msg,
                     "{\"realtimeInput\":{\"audio\":{\"mimeType\":\"audio/pcm;rate=16000\",\"data\":\"%.*s\"}}}",
                     (int)bl, b64);
    if (n <= 0 || (size_t)n >= sizeof msg) return -1;
    return ws_send(w, WS_TEXT, msg, (size_t)n);
}

static int send_audio_end(struct ws *w)
{
    static const char msg[] = "{\"realtimeInput\":{\"audioStreamEnd\":true}}";
    return ws_send(w, WS_TEXT, msg, sizeof msg - 1);
}

static void handle_server_json(const char *txt, size_t len, unsigned conn_gen, int *want_reconnect)
{
    struct json j;
    if (json_parse(&j, txt, len)) return;

    if (json_get(&j, 0, "setupComplete") >= 0) {
        pthread_mutex_lock(&glk);
        if (g_ws_open && g_conn_gen == conn_gen) {
            g_setup_state = 1;
            if (g_turn_open) set_status(GS_LISTENING, "");
            else set_status(GS_READY, "");
            pthread_cond_broadcast(&gcv);
        }
        pthread_mutex_unlock(&glk);
        json_free(&j);
        return;
    }

    if (json_get(&j, 0, "goAway") >= 0) {
        LOGT(LOG_NETWORK, "gemini: server requested reconnect (goAway)\n");
        *want_reconnect = 1;
    }

    int err_tok = json_get(&j, 0, "error");
    if (err_tok >= 0) {
        char emsg[160] = "server error";
        int mt = json_get(&j, err_tok, "message");
        if (mt >= 0) json_str(&j, mt, emsg, sizeof emsg);
        fprintf(stderr, "gemini: %s\n", emsg);
        pthread_mutex_lock(&glk);
        if (g_ws_open && g_conn_gen == conn_gen && g_setup_state == 0) g_setup_state = -1;
        set_status(GS_ERROR, "%s", emsg);
        pthread_cond_broadcast(&gcv);
        pthread_mutex_unlock(&glk);
        *want_reconnect = 1;
    }

    int sc = json_get(&j, 0, "serverContent");
    if (sc < 0) { json_free(&j); return; }

    int it = json_get(&j, sc, "inputTranscription");
    if (it >= 0) {
        char text[256] = "";
        int tt = json_get(&j, it, "text");
        if (tt >= 0 && json_str(&j, tt, text, sizeof text) && text[0]) {
            log_private("gemini heard: %s", text);
            screen_words(SCREEN_WORDS_HEARD, text);
        }
    }

    int ot = json_get(&j, sc, "outputTranscription");
    if (ot >= 0) {
        char text[256] = "";
        int tt = json_get(&j, ot, "text");
        if (tt >= 0 && json_str(&j, tt, text, sizeof text) && text[0]) {
            log_private("gemini reply: %s", text);
            screen_words(SCREEN_WORDS_REPLY, text);
        }
    }

    if (json_bool(&j, json_get(&j, sc, "interrupted"), 0)) {
        pthread_mutex_lock(&core_lock);
        pthread_mutex_lock(&glk);
        int active = g_turn_open && g_turn_tts;
        pthread_mutex_unlock(&glk);
        if (active) core_tts_flush();
        pthread_mutex_unlock(&core_lock);
    }

    int mt = json_get(&j, sc, "modelTurn");
    int parts = mt >= 0 ? json_get(&j, mt, "parts") : -1;
    if (parts >= 0 && json_type(&j, parts) == J_ARR) {
        JSON_EACH(&j, parts, p) {
            int id = json_get(&j, p, "inlineData");
            if (id < 0) continue;
            char mime[64] = "";
            json_str(&j, json_get(&j, id, "mimeType"), mime, sizeof mime);
            if (strncmp(mime, "audio/pcm", 9)) continue;
            int dt = json_get(&j, id, "data");
            if (dt < 0 || json_type(&j, dt) != J_STR) continue;
            unsigned rate = parse_pcm_rate(mime);
            size_t b64len = (size_t)(j.t[dt].end - j.t[dt].start);
            if (!b64len) continue;
            size_t cap = (b64len / 4 + 1) * 3 + 4;
            uint8_t *pcm = malloc(cap);
            if (!pcm) continue;
            long plen = b64_decode(j.s + j.t[dt].start, b64len, pcm, cap);
            if (plen > 1) {
                plen &= ~1L;                                /* whole s16 samples */
                pthread_mutex_lock(&core_lock);
                pthread_mutex_lock(&glk);
                int open = g_turn_open;
                int begin = open && !g_turn_tts;
                if (begin) { g_turn_tts = 1; set_status(GS_SPEAKING, ""); }
                pthread_mutex_unlock(&glk);
                if (begin) core_tts_begin(rate, 1, 0);
                pthread_mutex_unlock(&core_lock);
                if (open) core_tts_data(pcm, (size_t)plen);
            }
            free(pcm);
        }
    }

    if (json_bool(&j, json_get(&j, sc, "turnComplete"), 0)) {
        pthread_mutex_lock(&core_lock);
        pthread_mutex_lock(&glk);
        int open = g_turn_open;
        int had_tts = g_turn_tts;
        if (open) {
            g_turn_complete = 1;
            g_last_activity = time(NULL);
            if (!had_tts) { g_turn_open = 0; set_status(g_enabled && g_key[0] ? GS_READY : GS_OFF, ""); }
        }
        pthread_mutex_unlock(&glk);
        if (open) {
            if (had_tts) core_tts_end();
            else core_pipeline_finish();
        }
        pthread_mutex_unlock(&core_lock);
    }

    json_free(&j);
}

struct rx_arg { unsigned conn_gen; };

static void *rx_thread(void *arg)
{
    unsigned conn_gen = ((struct rx_arg *)arg)->conn_gen;
    free(arg);
    int want_reconnect = 0;
    for (;;) {
        int op = 0; uint8_t *d = NULL; size_t n = 0;
        int r = ws_recv(&g_ws, &op, &d, &n);
        if (r <= 0) break;
        if (r == 1 && (op == WS_TEXT || op == WS_BINARY)) {
            handle_server_json((const char *)d, n, conn_gen, &want_reconnect);
            if (want_reconnect) break;
        }
    }
    pthread_mutex_lock(&core_lock);
    pthread_mutex_lock(&glk);
    int lost_turn = 0;
    if (g_conn_gen == conn_gen) {
        if (g_setup_state == 0) g_setup_state = -1;
        g_want_close = 1;
        if (g_turn_open && !g_turn_complete) {
            lost_turn = 1;
            g_turn_open = 0;
            g_turn_tts = 0;
            ring_clear();
            if (g_status != GS_ERROR) set_status(GS_ERROR, "connection closed");
        } else if (g_enabled && g_key[0] && g_status != GS_ERROR) {
            set_status(GS_READY, "");
        }
        g_rx_running = 0;
        pthread_cond_broadcast(&gcv);
    }
    pthread_mutex_unlock(&glk);
    if (lost_turn) core_error();
    pthread_mutex_unlock(&core_lock);
    return NULL;
}

static void close_ws(void)                                  /* tx_thread only, no lock held */
{
    int had_rx = 0, was_open = 0;
    pthread_mutex_lock(&glk);
    was_open = g_ws_open;
    had_rx = g_rx_running;
    if (g_ws_fd >= 0) shutdown(g_ws_fd, SHUT_RDWR);
    pthread_mutex_unlock(&glk);

    if (had_rx) pthread_join(g_rx_thr, NULL);
    if (was_open) ws_close(&g_ws);

    pthread_mutex_lock(&glk);
    g_ws_open = 0;
    g_ws_fd = -1;
    g_rx_running = 0;
    g_setup_state = 0;
    g_want_close = 0;
    pthread_mutex_unlock(&glk);
}

static int open_ws(void)                                    /* tx_thread only, no lock held */
{
    char key[GEMINI_KEY_MAX], model[GEMINI_MODEL_MAX], voice[GEMINI_VOICE_MAX], prompt[GEMINI_PROMPT_MAX];
    char host[128], path[256], khdr[GEMINI_KEY_MAX + 32], err[256] = "";
    int secure = 1, port = GEMINI_PORT;
    unsigned conn_gen;

    pthread_mutex_lock(&glk);
    snprintf(key, sizeof key, "%s", g_key);
    snprintf(model, sizeof model, "%s", g_model);
    snprintf(voice, sizeof voice, "%s", g_voice);
    snprintf(prompt, sizeof prompt, "%s", g_prompt);
    conn_gen = g_cfg_gen;
    g_conn_gen = conn_gen;
    g_setup_state = 0;
    set_status(GS_CONNECTING, "");
    pthread_mutex_unlock(&glk);

    if (!key[0] || parse_endpoint(&secure, host, sizeof host, &port, path, sizeof path)) {
        wipe(key, sizeof key);
        pthread_mutex_lock(&glk);
        set_status(GS_ERROR, "invalid endpoint or key");
        pthread_mutex_unlock(&glk);
        return -1;
    }

    snprintf(khdr, sizeof khdr, "x-goog-api-key: %s", key);
    const char *hdrs[2] = { khdr, NULL };
    int rc = secure ? ws_connect_tls_hdr(&g_ws, host, port, path, https_verify(-1), hdrs, err, sizeof err)
                    : ws_connect_hdr(&g_ws, host, port, path, hdrs);
    wipe(key, sizeof key);
    wipe(khdr, sizeof khdr);
    if (rc < 0) {
        fprintf(stderr, "gemini: connect failed: %s\n", err[0] ? err : "connection failed");
        pthread_mutex_lock(&glk);
        set_status(GS_ERROR, "%s", err[0] ? err : "connection failed");
        pthread_mutex_unlock(&glk);
        return -1;
    }
    ws_timeout(&g_ws, 60);

    pthread_mutex_lock(&glk);
    g_ws_open = 1;
    g_ws_fd = g_ws.fd;
    g_last_activity = time(NULL);
    pthread_mutex_unlock(&glk);

    struct rx_arg *ra = malloc(sizeof *ra);
    if (!ra) { close_ws(); return -1; }
    ra->conn_gen = conn_gen;
    pthread_mutex_lock(&glk);
    g_rx_running = 1;
    pthread_mutex_unlock(&glk);
    if (pthread_create(&g_rx_thr, NULL, rx_thread, ra)) {
        free(ra);
        pthread_mutex_lock(&glk); g_rx_running = 0; pthread_mutex_unlock(&glk);
        close_ws();
        return -1;
    }

    if (send_setup(&g_ws, model, voice, prompt) < 0) {
        fprintf(stderr, "gemini: setup send failed\n");
        close_ws();
        return -1;
    }

    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += GEMINI_SETUP_MS / 1000;
    pthread_mutex_lock(&glk);
    while (g_setup_state == 0 && !g_quit && !g_want_close && g_cfg_gen == conn_gen) {
        if (pthread_cond_timedwait(&gcv, &glk, &dl) == ETIMEDOUT) break;
    }
    int ok = (g_setup_state == 1 && !g_quit && !g_want_close && g_cfg_gen == conn_gen);
    if (!ok && g_status != GS_ERROR) set_status(GS_ERROR, "setup timed out");
    pthread_mutex_unlock(&glk);
    if (!ok) { close_ws(); return -1; }
    LOGT(LOG_NETWORK, "gemini: session ready (%s)\n", model);
    return 0;
}

static void *tx_thread(void *arg)
{
    (void)arg;
    uint8_t chunk[GEMINI_CHUNK_MAX];
    for (;;) {
        pthread_mutex_lock(&glk);
        for (;;) {
            if (g_quit || g_want_close || (g_ws_open && g_conn_gen != g_cfg_gen)) break;
            if (g_turn_open && !g_ws_open && g_enabled && g_key[0]) break;
            if (g_ws_open && g_setup_state == 1 && (g_rlen > 0 || g_turn_input_done)) break;
            if (g_ws_open && !g_turn_open) {
                time_t now = time(NULL);
                if (now - g_last_activity >= GEMINI_IDLE_S) break;
                struct timespec ts = { .tv_sec = g_last_activity + GEMINI_IDLE_S, .tv_nsec = 0 };
                pthread_cond_timedwait(&gcv, &glk, &ts);
                continue;
            }
            pthread_cond_wait(&gcv, &glk);
        }

        if (g_quit) { pthread_mutex_unlock(&glk); break; }
        if (g_want_close || (g_ws_open && (g_conn_gen != g_cfg_gen || (!g_turn_open && time(NULL) - g_last_activity >= GEMINI_IDLE_S)))) {
            pthread_mutex_unlock(&glk);
            close_ws();
            continue;
        }
        if (g_turn_open && !g_ws_open && g_enabled && g_key[0]) {
            unsigned gen = g_turn_gen;
            pthread_mutex_unlock(&glk);
            if (open_ws() < 0) {
                pthread_mutex_lock(&core_lock);
                pthread_mutex_lock(&glk);
                int fail = g_turn_open && g_turn_gen == gen;
                if (fail) { g_turn_open = 0; g_turn_tts = 0; ring_clear(); }
                pthread_mutex_unlock(&glk);
                if (fail) core_error();
                pthread_mutex_unlock(&core_lock);
            }
            continue;
        }
        if (g_ws_open && g_setup_state == 1 && g_rlen > 0) {
            size_t n = ring_pop(chunk, sizeof chunk);
            g_last_activity = time(NULL);
            pthread_mutex_unlock(&glk);
            if (send_audio_chunk(&g_ws, chunk, n) < 0) close_ws();
            continue;
        }
        if (g_ws_open && g_setup_state == 1 && g_turn_input_done) {
            g_turn_input_done = 0;
            g_last_activity = time(NULL);
            if (g_turn_open && !g_turn_tts) set_status(GS_THINKING, "");
            pthread_mutex_unlock(&glk);
            if (send_audio_end(&g_ws) < 0) close_ws();
            continue;
        }
        pthread_mutex_unlock(&glk);
    }
    close_ws();
    return NULL;
}

void gemini_start(void)
{
    pthread_mutex_lock(&glk);
    if (g_started) { pthread_mutex_unlock(&glk); return; }
    load_cfg();
    g_started = 1;
    g_quit = 0;
    if (pthread_create(&g_tx_thr, NULL, tx_thread, NULL)) {
        g_started = 0;
        fprintf(stderr, "gemini: cannot start worker thread\n");
    }
    pthread_mutex_unlock(&glk);
}

void gemini_stop(void)
{
    pthread_mutex_lock(&glk);
    if (!g_started) { pthread_mutex_unlock(&glk); return; }
    g_quit = 1;
    if (g_ws_fd >= 0) shutdown(g_ws_fd, SHUT_RDWR);
    pthread_cond_broadcast(&gcv);
    pthread_mutex_unlock(&glk);
    pthread_join(g_tx_thr, NULL);
    pthread_mutex_lock(&glk);
    wipe(g_key, sizeof g_key);
    sync_fast();
    g_started = 0;
    pthread_mutex_unlock(&glk);
}

int gemini_configured(void) { return atomic_load(&g_fast_enabled) && atomic_load(&g_fast_has_key); }

int gemini_handles_slot(int slot)
{
    return atomic_load(&g_fast_enabled) && atomic_load(&g_fast_has_key) && atomic_load(&g_fast_slot) == slot;
}

void gemini_turn_start(void)
{
    pthread_mutex_lock(&glk);
    if (!g_enabled || !g_key[0]) { pthread_mutex_unlock(&glk); return; }
    g_turn_gen++;
    g_turn_open = 1;
    g_turn_input_done = 0;
    g_turn_tts = 0;
    g_turn_complete = 0;
    ring_clear();
    g_last_activity = time(NULL);
    set_status(g_ws_open && g_setup_state == 1 ? GS_LISTENING : GS_CONNECTING, "");
    pthread_cond_broadcast(&gcv);
    pthread_mutex_unlock(&glk);
}

void gemini_audio(const void *pcm, size_t len)
{
    pthread_mutex_lock(&glk);
    if (g_turn_open && !g_turn_input_done) {
        ring_push(pcm, len);
        pthread_cond_broadcast(&gcv);
    }
    pthread_mutex_unlock(&glk);
}

void gemini_end_input(void)
{
    pthread_mutex_lock(&glk);
    if (g_turn_open) {
        g_turn_input_done = 1;
        pthread_cond_broadcast(&gcv);
    }
    pthread_mutex_unlock(&glk);
}

void gemini_cancel(void)
{
    pthread_mutex_lock(&glk);
    g_turn_gen++;
    g_turn_open = 0;
    g_turn_input_done = 0;
    g_turn_tts = 0;
    g_turn_complete = 0;
    ring_clear();
    if (g_ws_open) {
        g_want_close = 1;
        if (g_ws_fd >= 0) shutdown(g_ws_fd, SHUT_RDWR);
    }
    set_status(g_enabled && g_key[0] ? GS_READY : GS_OFF, "");
    pthread_cond_broadcast(&gcv);
    pthread_mutex_unlock(&glk);
}

void gemini_played(void)
{
    pthread_mutex_lock(&glk);
    g_turn_open = 0;
    g_turn_tts = 0;
    g_turn_complete = 0;
    g_last_activity = time(NULL);
    if (g_enabled && g_key[0] && g_status != GS_ERROR) set_status(GS_READY, "");
    pthread_cond_broadcast(&gcv);
    pthread_mutex_unlock(&glk);
}

int gemini_set(int enabled, int slot, const char *model, const char *voice, const char *prompt,
               const char *key, char *err, size_t errsz)
{
    if (slot != 0 && slot != 1) { if (err) snprintf(err, errsz, "invalid wake word slot"); return -1; }
    if (!model || !model[0]) model = GEMINI_DEF_MODEL;
    if (!voice || !voice[0]) voice = GEMINI_DEF_VOICE;
    if (!prompt) prompt = "";
    if (!valid_token_str(model, sizeof g_model)) { if (err) snprintf(err, errsz, "invalid model name"); return -1; }
    if (!valid_token_str(voice, sizeof g_voice)) { if (err) snprintf(err, errsz, "invalid voice name"); return -1; }
    if (strlen(prompt) >= sizeof g_prompt) { if (err) snprintf(err, errsz, "prompt too long"); return -1; }
    if (key && key[0] && strcmp(key, "-") && !valid_token_str(key, sizeof g_key)) {
        if (err) snprintf(err, errsz, "invalid API key");
        return -1;
    }

    pthread_mutex_lock(&glk);
    g_enabled = enabled ? 1 : 0;
    g_slot = slot;
    snprintf(g_model, sizeof g_model, "%s", model);
    snprintf(g_voice, sizeof g_voice, "%s", voice);
    snprintf(g_prompt, sizeof g_prompt, "%s", prompt);
    if (key && !strcmp(key, "-")) {
        wipe(g_key, sizeof g_key);
        g_enabled = 0;
    } else if (key && key[0]) {
        wipe(g_key, sizeof g_key);
        snprintf(g_key, sizeof g_key, "%s", key);
    }
    if (g_enabled && !g_key[0]) {
        g_enabled = 0;
        sync_fast();
        pthread_mutex_unlock(&glk);
        if (err) snprintf(err, errsz, "an API key is required to enable Gemini Live");
        return -1;
    }
    int rc = save_cfg();
    sync_fast();
    g_cfg_gen++;
    if (g_ws_open) {
        g_want_close = 1;
        if (g_ws_fd >= 0) shutdown(g_ws_fd, SHUT_RDWR);
    }
    set_status(g_enabled && g_key[0] ? GS_READY : GS_OFF, "");
    pthread_cond_broadcast(&gcv);
    pthread_mutex_unlock(&glk);
    if (rc && err) snprintf(err, errsz, "cannot save Gemini settings");
    return rc;
}

size_t gemini_status_json(char *o, size_t cap)
{
    char jm[GEMINI_MODEL_MAX * 2 + 4], jv[GEMINI_VOICE_MAX * 2 + 4];
    char jp[GEMINI_PROMPT_MAX * 4 + 4], jt[sizeof g_text * 2 + 4];
    int enabled, slot, has_key, st;
    pthread_mutex_lock(&glk);
    enabled = g_enabled;
    slot = g_slot;
    has_key = g_key[0] != 0;
    st = g_status;
    if (json_esc(jm, sizeof jm, g_model) < 0) snprintf(jm, sizeof jm, "\"\"");
    if (json_esc(jv, sizeof jv, g_voice) < 0) snprintf(jv, sizeof jv, "\"\"");
    if (json_esc(jp, sizeof jp, g_prompt) < 0) snprintf(jp, sizeof jp, "\"\"");
    if (json_esc(jt, sizeof jt, g_text) < 0) snprintf(jt, sizeof jt, "\"\"");
    pthread_mutex_unlock(&glk);
    int n = snprintf(o, cap,
                     "{\"enabled\":%s,\"slot\":%d,\"model\":%s,\"voice\":%s,\"prompt\":%s,\"key\":%s,\"state\":\"%s\",\"text\":%s}",
                     enabled ? "true" : "false", slot, jm, jv, jp, has_key ? "true" : "false",
                     g_state_names[st], jt);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}
