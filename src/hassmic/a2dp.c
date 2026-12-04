/*
 * Bluetooth speaker: an A2DP sink on BR/EDR, next to the LE proxy on the same controller (ble.c owns /dev/stpbt and its
 * thread; this module gets the BR/EDR events and ACL links through hci.h).  What stock Alexa did with btmanagerd and
 * BTSinkPlayer, without the Alexa app: Home Assistant's "Bluetooth pairing" switch makes the Echo discoverable for
 * A2DP_PAIR_SECONDS, like "Alexa, pair".
 *
 *   GAP       page scan whenever a paired device exists, inquiry scan only while pairing.  Class of device: audio /
 *             loudspeaker.  One source streams at a time, MAX_LINKS may be connected.  A source that was connected and
 *             lost (out of range, the Echo restarted) is paged again, as stock did: "reconnecting" below (issue #324).
 *   pairing   Secure Simple Pairing, NoInputNoOutput (Just Works: the phone asks its user, we accept), legacy PIN 0000
 *             for old devices; both only while pairing is on.  Link keys in state/bt_keys (0600).  Connections from
 *             unknown devices are refused outside the pairing window.
 *   L2CAP     basic mode, we accept channels (SDP, AVDTP, AVCTP) and open only AVCTP, when the device has not 2 s after
 *             AVDTP (BlueZ does not always).  AVDTP and AVCTP need an encrypted link: a device that asks before
 *             encrypting gets "pending" while we authenticate and encrypt.
 *   SDP       A2DP sink 1.3 (AVDTP 1.3), speaker; AVRCP 1.5 target (category 2: absolute volume) and controller
 *             (categories 1 and 2: play / pause a phone, a speaker's volume); A2DP source 1.3 for playing to a speaker.
 *   AVRCP     the Echo's volume is the device's volume slider, both ways; play / pause to the device (action button,
 *             another music source starting on the Echo).
 *   AVDTP     one sink endpoint per codec (a2dp_codecs.c: SBC, AAC, aptX HD, aptX; Opus not, see there), the source
 *             picks; delay reporting so video stays in sync.  One stream at a time: the others show as in use meanwhile.
 *   audio     decoded into a jitter buffer, a player thread feeds the mixer's music stream.  The phone's clock and the
 *             mixer's drift apart: a frame is dropped or repeated now and then to hold the buffer at its target.
 *
 * And the other way, the Echo playing to a Bluetooth speaker (A2DP source; the mixer's side is btout.c), see "playing
 * to a Bluetooth speaker" below; and the Echo Wall Clock, an Alexa Gadget on RFCOMM (rfcomm.c, wallclock.c), see "the
 * Echo Wall Clock" below.
 */
#include "a2dp.h"
#include "logread.h"
#include "monocond.h"
#include "musiclight.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "audio.h"
#include "ble.h"
#include "btout.h"
#include "call.h"
#include "core.h"
#include "duck.h"
#include "hci.h"
#include "settings.h"
#include "web.h"
#include "a2dp_codec.h"
#include "resample.h"
#include "scoaudio.h"
#include "statefile.h"
#include "rfcomm.h"
#include "wallclock.h"

#define MAX_LINKS 3                     /* a phone playing to us, the speaker we play to, one more */
#define MAX_CHANS 6                     /* per link: SDP, AVDTP signalling + media, and room for a retry */
#define MAX_KEYS 8
#define RX_MTU 1024                     /* what we receive per L2CAP frame; phones size their media packets to it */
#define PREBUF_MS 150                   /* jitter buffer while playing: Wi-Fi shares the antenna and delays packets */
#define MIXER_US 60000                  /* kept queued in the mixer beyond that */
#define OUTPUT_MS 70                    /* mixer, DAC, amplifier (measured for Sendspin, see sendspin.c) */
#define CHUNK_MS 10

enum { H4_CMD = 1, H4_ACL = 2 };
enum { EV_INQUIRY_COMPLETE = 0x01, EV_CONN_COMPLETE = 0x03, EV_CONN_REQUEST, EV_DISCONNECT, EV_AUTH_COMPLETE, EV_REMOTE_NAME = 0x07, EV_ENC_CHANGE, EV_PIN_REQUEST = 0x16,
       EV_LINK_KEY_REQUEST, EV_LINK_KEY_NOTIFY, EV_KEY_REFRESH = 0x30, EV_IO_CAP_REQUEST, EV_IO_CAP_RESPONSE, EV_USER_CONFIRM,
       EV_SSP_COMPLETE = 0x36, EV_MODE_CHANGE = 0x14, EV_INQUIRY_RSSI = 0x22, EV_INQUIRY_EXT = 0x2f };
enum { OP_INQUIRY = 0x0401, OP_INQUIRY_CANCEL, OP_CREATE_CONN = 0x0405, OP_CREATE_CONN_CANCEL = 0x0408, OP_DISCONNECT = 0x0406, OP_ACCEPT = 0x0409, OP_REJECT, OP_LINK_KEY_REPLY, OP_LINK_KEY_NEG, OP_PIN_REPLY, OP_PIN_NEG,
       OP_AUTH = 0x0411, OP_ENCRYPT = 0x0413, OP_REMOTE_NAME = 0x0419, OP_IO_CAP_REPLY = 0x042b, OP_CONFIRM_REPLY, OP_CONFIRM_NEG, OP_IO_CAP_NEG = 0x0434,
       OP_LINK_POLICY = 0x080f, OP_LOCAL_NAME = 0x0c13, OP_SCAN_ENABLE = 0x0c1a, OP_CLASS = 0x0c24, OP_INQUIRY_MODE = 0x0c45,
       OP_EIR = 0x0c52, OP_SSP_MODE = 0x0c56, OP_SUPERVISION = 0x0c37, OP_SNIFF = 0x0803, OP_EXIT_SNIFF = 0x0804, OP_READ_BUFFER = 0x1005,
       OP_ACCEPT_SYNC = 0x0429, OP_REJECT_SYNC = 0x042a };
enum { EV_SYNC_COMPLETE = 0x2c, EV_SYNC_CHANGED = 0x2d };
enum { PSM_SDP = 0x0001, PSM_RFCOMM = 0x0003, PSM_AVCTP = 0x0017, PSM_AVDTP = 0x0019 };

static void (*notify)(void);
static int started;
static int hf_shown = -1;                       /* class of device and EIR as sent: with phone calls (1) or not, -1 not yet */
static int class_eir(void);

static long long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static unsigned u16(const unsigned char *p) { return p[0] | p[1] << 8; }
static void put16(unsigned char *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static uint64_t addr_of(const unsigned char *p) { uint64_t a = 0; for (int i = 5; i >= 0; i--) a = a << 8 | p[i]; return a; }

/* ---------------------------------------------------------------- link keys */

static struct key { uint64_t addr; unsigned type; unsigned char k[16]; } keys[MAX_KEYS];
static int nkeys;

static const char *keys_path(void)
{
    static char p[256]; const char *d = getenv("HASSMIC_STATE");
    snprintf(p, sizeof p, "%s/bt_keys", d ? d : "/data/local/hassmic/state");
    return p;
}

static void keys_load(void)                     /* one line per device: address type key (hex) */
{
    char l[128], h[40]; unsigned long long a; FILE *f = fopen(keys_path(), "r");
    if (!f) return;
    while (nkeys < MAX_KEYS && fgets(l, sizeof l, f)) {
        struct key *k = &keys[nkeys]; int ok = sscanf(l, "%llx %u %39s", &a, &k->type, h) == 3 && strlen(h) == 32;
        for (int i = 0; ok && i < 16; i++) ok = sscanf(h + 2 * i, "%2hhx", &k->k[i]) == 1;
        if (ok) { k->addr = a; nkeys++; }
    }
    fclose(f);
    if (nkeys) fprintf(stderr, "a2dp: %d paired source%s\n", nkeys, nkeys == 1 ? "" : "s");
}

static void keys_save(void)
{
    struct statefile s; FILE *f;
    if (statefile_open(&s, keys_path(), 0600)) { fprintf(stderr, "a2dp: cannot write %s.tmp\n", keys_path()); return; }
    f = s.f;
    for (int i = 0; i < nkeys; i++) {
        fprintf(f, "%012llx %u ", (unsigned long long)keys[i].addr, keys[i].type);
        for (int j = 0; j < 16; j++) fprintf(f, "%02x", keys[i].k[j]);
        fputc('\n', f);
    }
    if (statefile_commit(&s)) fprintf(stderr, "a2dp: cannot write %s\n", keys_path());
}

static struct key *key_for(uint64_t a) { for (int i = 0; i < nkeys; i++) if (keys[i].addr == a) return &keys[i]; return NULL; }

static void src_forget(uint64_t a);
static void key_forget(uint64_t a)
{
    struct key *k = key_for(a);
    if (!k) return;
    fprintf(stderr, "a2dp: forgetting %012llx\n", (unsigned long long)a);
    *k = keys[--nkeys]; keys_save();
    src_forget(a);                                  /* never called back: it would not know us */
}

/* ---------------------------------------------------------------- pairing window, scan mode */

static atomic_int pair_req = -1, pairing_on;    /* request from other threads (-1 none); current state */
static atomic_int leave_req;                    /* a2dp_leave, for the controller's thread */
static long long pair_until;
static int scan_mode = -1;                      /* Write Scan Enable as sent: 0 off, 2 page, 3 inquiry + page */

static void set_pairing(int on)
{
    pair_until = on ? ms() + A2DP_PAIR_SECONDS * 1000LL : 0;
    if (atomic_exchange(&pairing_on, on) != on) {
        fprintf(stderr, "a2dp: pairing %s\n", on ? "on" : "off");
        core_bt_pairing(on);
        if (notify) notify();
    }
}

/* ---------------------------------------------------------------- commands asked for by events (sent in upkeep) */

/* p: the largest a command here takes, Enhanced Accept Synchronous Connection (address + 57 bytes, scoaudio.c) */
static struct { unsigned op, n; unsigned char p[72]; } pend[16];
static int npend;

static int later(unsigned op, const void *p, unsigned n)       /* 0 queued, -1 dropped */
{
    if (npend == (int)(sizeof pend / sizeof *pend) || n > sizeof pend[0].p) { fprintf(stderr, "a2dp: command %04x dropped\n", op); return -1; }
    pend[npend].op = op; pend[npend].n = n; memcpy(pend[npend].p, p, n); npend++;
    return 0;
}

static int later_addr(unsigned op, const unsigned char *addr, const void *extra, unsigned n)
{
    unsigned char b[sizeof pend[0].p];
    if (6 + n > sizeof b) { fprintf(stderr, "a2dp: command %04x dropped\n", op); return -1; }
    memcpy(b, addr, 6); if (n) memcpy(b + 6, extra, n);
    return later(op, b, 6 + n);
}

/* ---------------------------------------------------------------- links, ACL, L2CAP */

struct chan { int used, psm, lcid, rcid, rmtu, cfg_in, cfg_out, pending, pend_id, out_id,   /* out_id: ours, awaiting the answer */
              ours, drop; long long out_at; };  /* ours: we opened it; drop: closed as soon as the device answers;
                                                   out_at: when we asked for it */
static struct link {
    int used, handle, enc, auth_sent, queued, dropping; uint64_t addr;   /* queued: our ACL fragments not yet sent */
    int paged, opened, had;                     /* a source we called back (reconnecting); its channels asked for once
                                                   (encrypted); it has had AVDTP or RFCOMM up (src_seen) */
    long long up_at;                            /* its Connection Complete: how long it lasted (src_gone) */
    long long open_at, snk_at, sdp_at;          /* a paged source, encrypted: when we open AVDTP (and HFP); when we
                                                   configure its stream ourselves if it has not; our SDP query's deadline */
    int sdp_lcid, sdp_tid, rf_chan;             /* our SDP channel to it (the gateway's RFCOMM channel), the channel found */
    unsigned char sdp_buf[512]; size_t sdp_n;   /* the answer so far (continuation) */
    long long auth_at, pend_until;              /* AVDTP waits for encryption: when we authenticate ourselves, give up */
    unsigned char rx[4 + 2048]; size_t rxlen, rxwant;
    struct chan ch[MAX_CHANS]; int next_id, av_sig, unacked;    /* av_sig: our CID of the AVDTP signalling channel, 0 = none */
    long long avctp_at;                         /* when we open AVRCP ourselves if the device has not (0: done / not due) */
    int avctp, av_label, vol_label, vol_pct;    /* AVRCP: our CID, 0 = none; next transaction label of ours; label of the
                                                   device's volume notification (-1: none registered), the volume it knows */
    char name[80]; int named, told;             /* the device's name (Remote Name Request), asked yet; connect announced */
    unsigned cod;                               /* its class of device (Connection Request), 0 unknown: a link we paged */
} links[MAX_LINKS];
/* The class of device of the last connection requests, until the link is complete (hfp.c prefers a phone, issue #233) */
static struct { uint64_t addr; unsigned cod; long long at; } req_cod[4]; static unsigned req_cod_n;
#define REQ_COD_MS 30000                        /* a request whose link never completed: forgotten after this */

static unsigned acl_len = 27, acl_num = 1; static int credits;
struct frag { struct frag *next; int handle; size_t len; unsigned char b[]; };
static struct frag *fhead, **ftail = &fhead;

static int is_speaker(const struct link *l);            /* the one we play to (below) */
static int is_clock(const struct link *l);              /* the Echo Wall Clock's (below) */
static int clock_paging(void);                          /* a page for it in flight */
static struct link *link_by(int handle) { for (int i = 0; i < MAX_LINKS; i++) if (links[i].used && links[i].handle == handle) return &links[i]; return NULL; }
static struct chan *chan_by(struct link *l, int lcid) { for (int i = 0; i < MAX_CHANS; i++) if (l->ch[i].used && l->ch[i].lcid == lcid) return &l->ch[i]; return NULL; }

static void acl_flush(void)
{
    while (fhead && credits > 0) {
        struct frag *f = fhead; struct link *l = link_by(f->handle);
        if (!(fhead = f->next)) ftail = &fhead;
        if (l) { l->queued--; if (hci_write(f->b, f->len) < 0) fprintf(stderr, "a2dp: ACL write failed\n"); else { credits--; l->unacked++; } }
        free(f);
    }
}

/* state/bt-trace present: every L2CAP packet to and from the Echo Wall Clock in the log (its quirks, PLAN.md) */
static int clk_trace = -1;
static void clk_dump(const char *dir, const unsigned char *p, size_t n)
{
    if (clk_trace < 0) { char t[300]; const char *d = getenv("HASSMIC_STATE"); snprintf(t, sizeof t, "%s/bt-trace", d ? d : "/data/local/hassmic/state"); clk_trace = !access(t, F_OK); }
    if (!clk_trace || !dir) return;
    char h[3 * 400 + 8] = ""; size_t k = n < 400 ? n : 400, o = 0;
    for (size_t i = 0; i < k; i++) o += snprintf(h + o, sizeof h - o, "%02x ", p[i]);
    fprintf(stderr, "a2dp: clock %s %zu: %s%s\n", dir, n, h, n > k ? "..." : "");
}

static int is_clock_link(const struct link *l);

static void l2_send(struct link *l, unsigned cid, const void *pdu, size_t n)
{
    unsigned char fr[4 + 1024];
    if (n > sizeof fr - 4) return;
    put16(fr, n); put16(fr + 2, cid); memcpy(fr + 4, pdu, n); n += 4;
    if (is_clock_link(l)) clk_dump(">>", fr, n);
    for (size_t o = 0; o < n; o += acl_len) {
        size_t k = n - o < acl_len ? n - o : acl_len;
        struct frag *f = malloc(sizeof *f + 5 + k);
        if (!f) return;
        f->next = NULL; f->handle = l->handle; f->len = 5 + k;
        f->b[0] = H4_ACL; f->b[1] = l->handle; f->b[2] = (l->handle >> 8 & 0x0f) | (o ? 0x10 : 0x20);   /* continuing / first */
        put16(f->b + 3, k); memcpy(f->b + 5, fr + o, k);
        *ftail = f; ftail = &f->next; l->queued++;
    }
    acl_flush();
}

static void sig_send(struct link *l, unsigned code, unsigned id, const void *data, size_t n)
{
    unsigned char b[64];
    if (n > sizeof b - 4) return;
    b[0] = code; b[1] = id; put16(b + 2, n); memcpy(b + 4, data, n);
    l2_send(l, 0x0001, b, 4 + n);
}

static void config_request(struct link *l, struct chan *c)
{
    unsigned char d[8]; put16(d, c->rcid); put16(d + 2, 0); d[4] = 0x01; d[5] = 2; put16(d + 6, RX_MTU);   /* option MTU */
    if (++l->next_id > 255) l->next_id = 1;
    sig_send(l, 0x04, l->next_id, d, 8);
}

static void conn_response(struct link *l, unsigned id, unsigned lcid, unsigned rcid, unsigned result, unsigned status)
{
    unsigned char d[8]; put16(d, lcid); put16(d + 2, rcid); put16(d + 4, result); put16(d + 6, status);
    sig_send(l, 0x03, id, d, 8);
}

static void chan_opened(struct link *l, struct chan *c);
static void chan_closed(struct link *l, struct chan *c);
static void chan_free(struct link *l, struct chan *c);
static void src_closed(struct link *l, int psm);
static void link_drop(struct link *l, int reason);
static void sdp_client_rx(struct link *l, struct chan *c, const unsigned char *p, size_t n);

/* one of ours closed: a Disconnection Request once it has the device's CID, else as soon as the answer brings it (its
 * response is not waited for: what comes on it meanwhile finds no channel) */
static void chan_close(struct link *l, struct chan *c)
{
    if (c->out_id) { c->drop = 1; return; }
    unsigned char d[4]; put16(d, c->rcid); put16(d + 2, c->lcid);
    if (++l->next_id > 255) l->next_id = 1;
    sig_send(l, 0x06, l->next_id, d, 4);
    chan_free(l, c);
}

/* pending AVDTP channels once security is settled: go on, or refuse (security block) */
static void pending_resolve(struct link *l, int ok)
{
    for (int i = 0; i < MAX_CHANS; i++) {
        struct chan *c = &l->ch[i];
        if (!c->used || !c->pending) continue;
        c->pending = 0;
        conn_response(l, c->pend_id, ok ? c->lcid : 0, c->rcid, ok ? 0 : 3, 0);
        if (ok) config_request(l, c); else memset(c, 0, sizeof *c);
    }
    l->auth_at = l->pend_until = 0; l->auth_sent = 0;
    if (!ok && l->paged && !l->enc) link_drop(l, 0x05);   /* a source we called back: nothing to do on it (src_gone) */
}

static void conn_request(struct link *l, unsigned id, const unsigned char *d, size_t n)
{
    if (n < 4) return;
    unsigned psm = u16(d), rcid = u16(d + 2); struct chan *c = NULL;
    if (psm != PSM_SDP && psm != PSM_AVDTP && psm != PSM_AVCTP && !(psm == PSM_RFCOMM && (is_clock(l) || hfp_listed()))) { conn_response(l, id, 0, rcid, 2, 0); return; }  /* not supported */
    /* the device opens what we are opening ourselves (a source we paged, "reconnecting"): its channel wins and ours
     * goes; with our RFCOMM session up already, its own is refused (one session a link: hfp.c reads a link's frames as
     * one).  Its AVDTP channel after our signalling one is a media channel, as ever.  Only on a link we paged: the
     * speaker's (is_speaker) and a phone's own links keep their ways */
    if (l->paged && (psm == PSM_RFCOMM || (psm == PSM_AVDTP && !l->av_sig))) for (int i = 0; i < MAX_CHANS; i++) {
        struct chan *o = &l->ch[i];
        if (!o->used || !o->ours || o->psm != (int)psm) continue;
        if (o->cfg_in && o->cfg_out) { conn_response(l, id, 0, rcid, 4, 0); return; }                 /* no resources */
        chan_close(l, o);
    }
    for (int i = 0; i < MAX_CHANS && !c; i++) if (!l->ch[i].used) c = &l->ch[i];
    if (!c) { conn_response(l, id, 0, rcid, 4, 0); return; }                                           /* no resources */
    memset(c, 0, sizeof *c);
    c->used = 1; c->psm = psm; c->rcid = rcid; c->rmtu = 672; c->lcid = 0x40 + (int)(c - l->ch) + 8 * (int)(l - links);
    if (psm != PSM_SDP && !l->enc) {                       /* authenticated + encrypted first (security mode 4) */
        c->pending = 1; c->pend_id = id;
        if (!l->pend_until) { l->auth_at = ms() + 1000; l->pend_until = ms() + 15000; }   /* the phone may be at it already */
        else if (!l->auth_sent && l->auth_at == LLONG_MAX / 2) {                         /* the clock's call: now */
            l->auth_at = ms() + 1000; if (l->pend_until > ms() + 15000) l->pend_until = ms() + 15000;
        }
        conn_response(l, id, c->lcid, rcid, 1, 1);           /* pending, authentication pending */
        return;
    }
    conn_response(l, id, c->lcid, rcid, 0, 0);
    config_request(l, c);
}

static void config_req_rx(struct link *l, unsigned id, const unsigned char *d, size_t n)
{
    if (n < 4) return;
    struct chan *c = chan_by(l, u16(d)); unsigned flags = u16(d + 2); unsigned char r[48]; size_t rn = 6;
    if (!c) { unsigned char e[6] = { 0x02, 0x00 }; put16(e + 2, u16(d)); put16(e + 4, 0); sig_send(l, 0x01, id, e, 6); return; }  /* invalid CID */
    put16(r, c->rcid); put16(r + 2, flags & 1); put16(r + 4, 0);
    for (size_t i = 4; i + 2 <= n && i + 2 + d[i + 1] <= n; i += 2 + d[i + 1]) {
        unsigned type = d[i] & 0x7f, len = d[i + 1];
        if (type == 0x01 && len >= 2) c->rmtu = u16(d + i + 2);
        else if (type == 0x04 && len >= 1 && d[i + 2] != 0) {                      /* not basic mode: offer basic */
            static const unsigned char basic[11] = { 0x04, 9 };
            put16(r + 4, 1); memcpy(r + 6, basic, 11); rn = 17; break;
        } else if (type != 0x02 && type != 0x03 && type != 0x05 && !(d[i] & 0x80) && rn + 2 + len <= sizeof r) {   /* unknown, no hint */
            put16(r + 4, 3); memcpy(r + rn, d + i, 2 + len); rn += 2 + len;
        }
    }
    sig_send(l, 0x05, id, r, rn);
    if (!u16(r + 4) && !(flags & 1) && !c->cfg_in) { c->cfg_in = 1; if (c->cfg_out) chan_opened(l, c); }
}

/* a channel of ours gone (closed, refused, rejected): our SDP query's marks with it, so a later channel in its slot,
 * which gets the same CID (0x40 + slot + 8 x link, ours and the device's alike), is never taken for it */
static void chan_unmark(struct link *l, const struct chan *c)
{
    if (c->ours && c->psm == PSM_SDP && c->lcid == l->sdp_lcid) { l->sdp_lcid = 0; l->sdp_at = 0; }
}

static void chan_free(struct link *l, struct chan *c)
{
    if (c->cfg_in && c->cfg_out) chan_closed(l, c);
    chan_unmark(l, c);
    memset(c, 0, sizeof *c);
}

static void sig_rx(struct link *l, const unsigned char *p, size_t n)
{
    while (n >= 4) {
        unsigned code = p[0], id = p[1]; size_t len = u16(p + 2);
        if (len > n - 4) return;
        const unsigned char *d = p + 4; unsigned char r[8]; struct chan *c;
        switch (code) {
        case 0x02: conn_request(l, id, d, len); break;
        case 0x04: config_req_rx(l, id, d, len); break;
        case 0x05:                                          /* Configuration Response to ours */
            if (len >= 6 && (c = chan_by(l, u16(d)))) {
                if (u16(d + 4) == 0) { if (!c->cfg_out) { c->cfg_out = 1; if (c->cfg_in) chan_opened(l, c); } }
                else if (!c->cfg_out) {                     /* our MTU refused: take the default */
                    unsigned char q[4]; put16(q, c->rcid); put16(q + 2, 0);
                    if (++l->next_id > 255) l->next_id = 1;
                    sig_send(l, 0x04, l->next_id, q, 4);
                }
            }
            break;
        case 0x06:                                          /* Disconnection Request */
            if (len >= 4) {
                memcpy(r, d, 4); sig_send(l, 0x07, id, r, 4);
                if ((c = chan_by(l, u16(d)))) { int psm = c->psm; chan_free(l, c); src_closed(l, psm); }
            }
            break;
        case 0x08: sig_send(l, 0x09, id, d, len < 48 ? len : 48); break;           /* Echo */
        case 0x0a:                                          /* Information Request */
            if (len >= 2) {
                unsigned char q[8]; unsigned t = u16(d); put16(q, t);
                if (t == 2) { put16(q + 2, 0); memset(q + 4, 0, 4); sig_send(l, 0x0b, id, q, 8); }     /* no extended features */
                else { put16(q + 2, 1); sig_send(l, 0x0b, id, q, 4); }                                  /* not supported */
            }
            break;
        case 0x03:                                          /* Connection Response to ours: dcid, scid, result */
            for (int i = 0; len >= 8 && i < MAX_CHANS; i++) {
                c = &l->ch[i];
                if (!c->used || c->out_id != (int)id || c->lcid != (int)u16(d + 2)) continue;
                if (u16(d + 4) == 1) break;                 /* pending: the final answer follows */
                c->out_id = 0;
                if (u16(d + 4) == 0 && c->drop) { c->rcid = u16(d); chan_close(l, c); }      /* the device's own won meanwhile */
                else if (u16(d + 4) == 0) { c->rcid = u16(d); config_request(l, c); }
                else { if (!c->drop) fprintf(stderr, "a2dp: %012llx refused our channel (%u)\n", (unsigned long long)l->addr, u16(d + 4)); chan_unmark(l, c); memset(c, 0, sizeof *c); }
            }
            break;
        case 0x01:                                          /* Command Reject: of our connection request, maybe */
            for (int i = 0; i < MAX_CHANS; i++) if (l->ch[i].used && l->ch[i].out_id == (int)id) { chan_unmark(l, &l->ch[i]); memset(&l->ch[i], 0, sizeof l->ch[i]); }
            break;
        case 0x07: case 0x09: case 0x0b: break;             /* responses */
        default: r[0] = 0; r[1] = 0; sig_send(l, 0x01, id, r, 2); break;          /* Command Reject: not understood */
        }
        p += 4 + len; n -= 4 + len;
    }
}

/* ---------------------------------------------------------------- SDP server */

struct attr { unsigned id; const unsigned char *v; unsigned n; };
static unsigned char hf_features[3] = { 0x09, 0x00, 0x05 };    /* the Hands-Free record's SupportedFeatures (uint16) */
#define A(id, ...) { id, (const unsigned char[]){ __VA_ARGS__ }, sizeof (const unsigned char[]){ __VA_ARGS__ } }
static const unsigned char a_browse[] = { 0x35, 0x03, 0x19, 0x10, 0x02 },                  /* PublicBrowseRoot */
    a_avctp[] = { 0x35, 0x10, 0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x17,               /* L2CAP, PSM AVCTP */
                  0x35, 0x06, 0x19, 0x00, 0x17, 0x09, 0x01, 0x04 },                           /* AVCTP 1.4 */
    a_avrcp[] = { 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0e, 0x09, 0x01, 0x05 };             /* AVRCP 1.5 */
static const struct attr r_sink[] = {                  /* A2DP sink 1.3, speaker */
    A(0x0000, 0x0a, 0x00, 0x01, 0x00, 0x01), A(0x0001, 0x35, 0x03, 0x19, 0x11, 0x0b),
    A(0x0004, 0x35, 0x10, 0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x19, 0x35, 0x06, 0x19, 0x00, 0x19, 0x09, 0x01, 0x03),
    { 0x0005, a_browse, sizeof a_browse }, A(0x0006, 0x35, 0x09, 0x09, 0x65, 0x6e, 0x09, 0x00, 0x6a, 0x09, 0x01, 0x00),
    A(0x0009, 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0d, 0x09, 0x01, 0x03),
    A(0x0100, 0x25, 0x0a, 'A', 'u', 'd', 'i', 'o', ' ', 'S', 'i', 'n', 'k'), A(0x0311, 0x09, 0x00, 0x02),
}, r_target[] = {                                       /* AVRCP target, category 2 (amplifier): absolute volume */
    A(0x0000, 0x0a, 0x00, 0x01, 0x00, 0x02), A(0x0001, 0x35, 0x03, 0x19, 0x11, 0x0c), { 0x0004, a_avctp, sizeof a_avctp },
    { 0x0005, a_browse, sizeof a_browse }, { 0x0009, a_avrcp, sizeof a_avrcp }, A(0x0311, 0x09, 0x00, 0x02),
}, r_control[] = {                                      /* AVRCP controller, category 1: play / pause the phone; 2:
                                                           the speaker's absolute volume (BlueZ refuses the event without) */
    A(0x0000, 0x0a, 0x00, 0x01, 0x00, 0x03), A(0x0001, 0x35, 0x06, 0x19, 0x11, 0x0e, 0x19, 0x11, 0x0f),
    { 0x0004, a_avctp, sizeof a_avctp }, { 0x0005, a_browse, sizeof a_browse }, { 0x0009, a_avrcp, sizeof a_avrcp },
    A(0x0311, 0x09, 0x00, 0x03),
}, r_source[] = {                                       /* A2DP source 1.3, player: playing to a speaker (some check) */
    A(0x0000, 0x0a, 0x00, 0x01, 0x00, 0x04), A(0x0001, 0x35, 0x03, 0x19, 0x11, 0x0a),
    A(0x0004, 0x35, 0x10, 0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x19, 0x35, 0x06, 0x19, 0x00, 0x19, 0x09, 0x01, 0x03),
    { 0x0005, a_browse, sizeof a_browse }, A(0x0009, 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0d, 0x09, 0x01, 0x03),
    A(0x0100, 0x25, 0x0c, 'A', 'u', 'd', 'i', 'o', ' ', 'S', 'o', 'u', 'r', 'c', 'e'), A(0x0311, 0x09, 0x00, 0x01),
}, r_hf[] = {                                           /* Hands-Free 1.7 (hfp.c), RFCOMM channel HFP_CHANNEL; its features
                                                           hfp_sdp_features(), written into hf_features at every look */
    A(0x0000, 0x0a, 0x00, 0x01, 0x00, 0x05), A(0x0001, 0x35, 0x06, 0x19, 0x11, 0x1e, 0x19, 0x12, 0x03),
    A(0x0004, 0x35, 0x0c, 0x35, 0x03, 0x19, 0x01, 0x00, 0x35, 0x05, 0x19, 0x00, 0x03, 0x08, HFP_CHANNEL),
    { 0x0005, a_browse, sizeof a_browse }, A(0x0009, 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x1e, 0x09, 0x01, 0x07),
    A(0x0100, 0x25, 0x0a, 'H', 'a', 'n', 'd', 's', '-', 'F', 'r', 'e', 'e'), { 0x0311, hf_features, 3 },
};
#undef A
static const struct { unsigned handle; const struct attr *a; int n; unsigned uuids[6]; } records[] = {
    { 0x00010001, r_sink, sizeof r_sink / sizeof *r_sink, { 0x110b, 0x0100, 0x0019, 0x1002, 0x110d } },
    { 0x00010002, r_target, sizeof r_target / sizeof *r_target, { 0x110c, 0x0100, 0x0017, 0x1002, 0x110e } },
    { 0x00010003, r_control, sizeof r_control / sizeof *r_control, { 0x110e, 0x110f, 0x0100, 0x0017, 0x1002 } },
    { 0x00010004, r_source, sizeof r_source / sizeof *r_source, { 0x110a, 0x0100, 0x0019, 0x1002, 0x110d } },
    { 0x00010005, r_hf, sizeof r_hf / sizeof *r_hf, { 0x111e, 0x1203, 0x0100, 0x0003, 0x1002 } },
};
#define NREC (int)(sizeof records / sizeof *records)
#define REC_HF 4
static int rec_mask(void)                               /* the records listed now (the controller thread) */
{
    unsigned f = hfp_sdp_features(); hf_features[1] = f >> 8; hf_features[2] = f;
    return hfp_listed() ? (1 << NREC) - 1 : ((1 << NREC) - 1) & ~(1 << REC_HF);
}


/* data element header: type, length of the data; returns the header's length, 0 if malformed */
static size_t de(const unsigned char *p, size_t n, unsigned *type, size_t *len)
{
    if (!n) return 0;
    unsigned s = p[0] & 7; *type = p[0] >> 3;
    if (*type == 0) { *len = 0; return 1; }
    if (s < 5) { *len = 1u << s; return *len + 1 <= n ? 1 : 0; }
    size_t h = s == 5 ? 2 : s == 6 ? 3 : 5;
    if (n < h) return 0;
    *len = s == 5 ? p[1] : s == 6 ? (size_t)(p[1] << 8 | p[2]) : (size_t)p[1] << 24 | p[2] << 16 | p[3] << 8 | p[4];
    return *len <= n - h ? h : 0;                       /* (not h + *len: a length of 0xffffffff wraps on 32 bits) */
}

/* a UUID element as a 16-bit value; -1 if it is not one of the Bluetooth base UUIDs */
static long uuid16(const unsigned char *p, size_t len)
{
    static const unsigned char base[12] = { 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0x80, 0x5f, 0x9b, 0x34, 0xfb };
    if (len == 2) return p[0] << 8 | p[1];
    if (len == 4) return p[0] || p[1] ? -1 : p[2] << 8 | p[3];
    if (len == 16) return p[0] || p[1] || memcmp(p + 4, base, 12) ? -1 : p[2] << 8 | p[3];
    return -1;
}

/* the service search pattern: a bit per record that holds every UUID asked for; -1 = malformed */
static int sdp_match(const unsigned char **pp, size_t *np)
{
    unsigned t; size_t len, h = de(*pp, *np, &t, &len), i;
    if (!h || t != 6) return -1;
    const unsigned char *p = *pp + h; int all = rec_mask();
    for (i = 0; i < len; ) {
        unsigned ut; size_t ul, uh = de(p + i, len - i, &ut, &ul);
        if (!uh || ut != 3) return -1;
        long u = uuid16(p + i + uh, ul);
        for (int r = 0; r < NREC; r++) {
            int found = 0;
            for (int k = 0; k < 6; k++) found |= records[r].uuids[k] && u == (long)records[r].uuids[k];
            if (!found) all &= ~(1 << r);
        }
        i += uh + ul;
    }
    *pp += h + len; *np -= h + len;
    return all;
}

/* sequence header of n bytes of content at o: 2 or 3 bytes */
static size_t seq_head(unsigned char *o, size_t n)
{
    if (n < 256) { o[0] = 0x35; o[1] = n; return 2; }
    o[0] = 0x36; o[1] = n >> 8; o[2] = n; return 3;
}

/* record r's attributes the ID list (at p, len bytes, checked) asks for, as a data element sequence; returns its length */
static size_t sdp_record(int r, const unsigned char *p, size_t len, unsigned char *out)
{
    unsigned char body[400]; size_t o = 0;
    for (int k = 0; k < records[r].n; k++) {
        const struct attr *a = &records[r].a[k]; int want = 0;
        for (size_t i = 0; i < len; ) {
            unsigned it; size_t il, ih = de(p + i, len - i, &it, &il);
            const unsigned char *v = p + i + ih;
            if (il == 2) want |= a->id == (unsigned)(v[0] << 8 | v[1]);
            else want |= a->id >= (unsigned)(v[0] << 8 | v[1]) && a->id <= (unsigned)(v[2] << 8 | v[3]);
            i += ih + il;
        }
        if (!want || o + 3 + a->n > sizeof body) continue;
        body[o] = 0x09; body[o + 1] = a->id >> 8; body[o + 2] = a->id; memcpy(body + o + 3, a->v, a->n);
        o += 3 + a->n;
    }
    size_t h = seq_head(out, o); memcpy(out + h, body, o);
    return h + o;
}

/* the attribute ID list: checked, *p / *len its content.  0 = malformed */
static int sdp_idlist(const unsigned char **pp, size_t *np, const unsigned char **p, size_t *len)
{
    unsigned t; size_t h = de(*pp, *np, &t, len);
    if (!h || t != 6) return 0;
    *p = *pp + h;
    for (size_t i = 0; i < *len; ) {
        unsigned it; size_t il, ih = de(*p + i, *len - i, &it, &il);
        if (!ih || it != 1 || (il != 2 && il != 4)) return 0;
        i += ih + il;
    }
    *pp += h + *len; *np -= h + *len;
    return 1;
}

static void sdp_error(struct link *l, struct chan *c, const unsigned char *tid, unsigned code)
{
    unsigned char r[7] = { 0x01, tid[0], tid[1], 0, 2, code >> 8, code };
    l2_send(l, c->rcid, r, 7);
}

static void sdp_rx(struct link *l, struct chan *c, const unsigned char *p, size_t n)
{
    unsigned char full[1200], r[1024]; size_t fn = 0, rn;
    if (n < 5) return;
    unsigned pdu = p[0]; const unsigned char *tid = p + 1, *q = p + 5, *ids; size_t qn = (size_t)(p[3] << 8 | p[4]), idn;
    if (qn > n - 5) { sdp_error(l, c, tid, 0x0004); return; }                                          /* invalid PDU size */
    if (pdu == 0x02) {                                      /* ServiceSearch: the matching record handles */
        int m = sdp_match(&q, &qn);
        if (m < 0 || qn < 2) { sdp_error(l, c, tid, 0x0003); return; }
        unsigned max = q[0] << 8 | q[1], cnt = 0;
        rn = 9;
        for (int i = 0; i < NREC; i++) if (m >> i & 1 && cnt < max) {
            unsigned h = records[i].handle; r[rn++] = h >> 24; r[rn++] = h >> 16; r[rn++] = h >> 8; r[rn++] = h; cnt++;
        }
        r[rn++] = 0;                                        /* no continuation */
        r[0] = 0x03; r[1] = tid[0]; r[2] = tid[1]; r[3] = (rn - 5) >> 8; r[4] = rn - 5;
        r[5] = 0; r[6] = cnt; r[7] = 0; r[8] = cnt;
        l2_send(l, c->rcid, r, rn);
        return;
    }
    if (pdu != 0x04 && pdu != 0x06) { sdp_error(l, c, tid, 0x0003); return; }
    int m = 0;
    if (pdu == 0x04) {                                      /* ServiceAttribute: handle, max, IDs, continuation */
        if (qn < 4) { sdp_error(l, c, tid, 0x0003); return; }
        unsigned h = (unsigned)q[0] << 24 | q[1] << 16 | q[2] << 8 | q[3];
        for (int i = 0; i < NREC; i++) if (records[i].handle == h) m = 1 << i & rec_mask();
        if (!m) { sdp_error(l, c, tid, 0x0002); return; }
        q += 4; qn -= 4;
    } else if ((m = sdp_match(&q, &qn)) < 0) { sdp_error(l, c, tid, 0x0003); return; }
    if (qn < 2) { sdp_error(l, c, tid, 0x0003); return; }
    unsigned max = q[0] << 8 | q[1]; q += 2; qn -= 2;
    if (!sdp_idlist(&q, &qn, &ids, &idn) || qn < 1) { sdp_error(l, c, tid, 0x0003); return; }
    if (pdu == 0x04) fn = sdp_record(__builtin_ctz(m), ids, idn, full);
    else {                                                  /* a sequence of records */
        unsigned char recs[1100]; size_t rl = 0;
        for (int i = 0; i < NREC; i++) if (m >> i & 1) rl += sdp_record(i, ids, idn, recs + rl);
        fn = seq_head(full, rl); memcpy(full + fn, recs, rl); fn += rl;
    }
    size_t off = 0;
    if (q[0] == 2 && qn >= 3) off = q[1] << 8 | q[2];       /* our continuation state: the offset reached */
    if (off > fn) { sdp_error(l, c, tid, 0x0005); return; }  /* invalid continuation state */
    size_t k = fn - off, lim = c->rmtu > 16 ? c->rmtu - 10 : 16;
    if (max < 7) max = 7;
    if (k > max) k = max;
    if (k > lim) k = lim;
    if (k > sizeof r - 10) k = sizeof r - 10;
    rn = 0; r[rn++] = pdu + 1; r[rn++] = tid[0]; r[rn++] = tid[1]; rn += 2;
    r[rn++] = k >> 8; r[rn++] = k; memcpy(r + rn, full + off, k); rn += k;
    if (off + k < fn) { r[rn++] = 2; r[rn++] = (off + k) >> 8; r[rn++] = off + k; } else r[rn++] = 0;
    r[3] = (rn - 5) >> 8; r[4] = rn - 5;
    l2_send(l, c->rcid, r, rn);
}

/* ---------------------------------------------------------------- SDP client: a phone's Hands-Free gateway channel
 * For a phone we called back ("reconnecting"), the hands-free unit connects to the gateway as a car kit does: its
 * RFCOMM channel is in its Hands-Free Audio Gateway record (0x111f), attribute ProtocolDescriptorList (0x0004). */

static void sdp_ask(struct link *l, const struct chan *c, const unsigned char *cont, unsigned ncont)
{
    unsigned char q[48] = { 0x06, 0, 0, 0, 0, 0x35, 0x03, 0x19, 0x11, 0x1f, (sizeof l->sdp_buf) >> 8, (sizeof l->sdp_buf) & 0xff,
                            0x35, 0x03, 0x09, 0x00, 0x04 };
    size_t n = 17;
    if (ncont > 16) ncont = 0;                              /* (the spec's longest) */
    q[n++] = ncont; memcpy(q + n, cont, ncont); n += ncont;
    l->sdp_tid = (l->sdp_tid + 1) & 0xffff; q[1] = l->sdp_tid >> 8; q[2] = l->sdp_tid;
    q[3] = (n - 5) >> 8; q[4] = n - 5;
    l2_send(l, c->rcid, q, n);
}

/* the first sequence that holds the UUID RFCOMM (0x0003) followed by a uint8: its channel, -1 none */
static int rfcomm_channel(const unsigned char *p, size_t n, int depth)
{
    for (size_t i = 0; i < n && depth < 8; ) {
        unsigned t; size_t len, h = de(p + i, n - i, &t, &len);
        if (!h) return -1;
        const unsigned char *v = p + i + h;
        if (t == 6 || t == 7) {
            unsigned t1, t2; size_t l1, l2, h1 = de(v, len, &t1, &l1), h2 = h1 ? de(v + h1 + l1, len - h1 - l1, &t2, &l2) : 0;
            if (h1 && h2 && t1 == 3 && uuid16(v + h1, l1) == 0x0003 && t2 == 1 && l2 == 1) return v[h1 + l1 + h2];
            int r = rfcomm_channel(v, len, depth + 1);
            if (r >= 0) return r;
        }
        i += h + len;
    }
    return -1;
}

static void hf_rfcomm_open(struct link *l);
static void sdp_client_rx(struct link *l, struct chan *c, const unsigned char *p, size_t n)
{
    if (n < 7 || (unsigned)(p[1] << 8 | p[2]) != (unsigned)l->sdp_tid) return;
    if (p[0] != 0x07) { fprintf(stderr, "a2dp: %012llx: SDP refused (0x%02x)\n", (unsigned long long)l->addr, p[0]); chan_close(l, c); l->sdp_lcid = 0; l->sdp_at = 0; return; }
    size_t cnt = (size_t)(p[5] << 8 | p[6]);
    if (7 + cnt + 1 > n || 7 + cnt + 1 + p[7 + cnt] > n) return;
    if (l->sdp_n + cnt > sizeof l->sdp_buf) cnt = sizeof l->sdp_buf - l->sdp_n;     /* the record is a few dozen bytes */
    memcpy(l->sdp_buf + l->sdp_n, p + 7, cnt); l->sdp_n += cnt;
    unsigned ncont = p[7 + (size_t)(p[5] << 8 | p[6])];
    if (ncont && l->sdp_n < sizeof l->sdp_buf) { sdp_ask(l, c, p + 8 + (size_t)(p[5] << 8 | p[6]), ncont); return; }
    int ch = rfcomm_channel(l->sdp_buf, l->sdp_n, 0);
    chan_close(l, c); l->sdp_lcid = 0; l->sdp_at = 0;
    if (ch < 1 || ch > 30) { fprintf(stderr, "a2dp: %012llx has no hands-free gateway\n", (unsigned long long)l->addr); return; }
    LOGT(LOG_BLUETOOTH, "a2dp: %012llx: hands-free gateway on RFCOMM channel %d\n", (unsigned long long)l->addr, ch);
    l->rf_chan = ch;
    hf_rfcomm_open(l);
}

/* ---------------------------------------------------------------- audio: jitter buffer and player */

#define RING_FRAMES 48000                               /* 1 s of stereo at 48 kHz */
static int16_t ring[RING_FRAMES * 2];
static size_t r_head, r_count; static unsigned r_rate;  /* r_lock */
static long r_dropped;
static pthread_mutex_t r_lock = PTHREAD_MUTEX_INITIALIZER;
MONO_COND(r_cond)
static atomic_int streaming;                            /* AVDTP says the source plays */
static atomic_int gap_max, gaps_long, dry_count;       /* per log interval: longest pause between media packets (ms),
                                                           pauses over 100 ms, times the buffer ran dry */

static atomic_int yielded;                              /* another source took over and the device cannot be paused */
static atomic_llong button_paused_at;                   /* the action button paused the device (AVRCP) */

static void ring_push(const int16_t *pcm, unsigned frames, unsigned ch, unsigned rate)
{
    pthread_mutex_lock(&r_lock);
    if (rate != r_rate) { r_rate = rate; r_count = 0; }
    for (unsigned i = 0; i < frames; i++) {
        if (r_count == RING_FRAMES) { r_dropped++; continue; }
        size_t at = (r_head + r_count) % RING_FRAMES * 2;
        ring[at] = pcm[i * ch]; ring[at + 1] = pcm[i * ch + ch - 1];      /* mono: both sides */
        r_count++;
    }
    pthread_cond_signal(&r_cond);
    pthread_mutex_unlock(&r_lock);
}

static void *player(void *arg)
{
    enum { MAXCHUNK = 48000 * CHUNK_MS / 1000 };
    int16_t buf[RS_OUT_MAX(MAXCHUNK + 7) * 2], in[(MAXCHUNK + 8) * 2];
    unsigned rate = 0; int open = 0, primed = 0, peak = 0; long long quiet = 0, stat = 0;
    double avg = 0, base = 1, acc = 0;                  /* buffer level (ms); drift estimate; fractional input frames */
    struct resampler rs; float duck_g = 1;
    (void)arg;
    rs_reset(&rs);
    for (;;) {
        pthread_mutex_lock(&r_lock);
        struct timespec ts = mono_in(open || atomic_load(&streaming) ? 20 : 500);
        /* start once the jitter buffer and the mixer's share are there: the mixer takes its share at once */
        unsigned rr = r_rate; size_t prime = (size_t)rr * (PREBUF_MS + MIXER_US / 1000) / 1000, want = primed ? 1 : prime;
        if (r_count < want || !rr) pthread_cond_timedwait(&r_cond, &r_lock, &ts);
        rr = r_rate;
        size_t chunk = (size_t)rr * CHUNK_MS / 1000, have = r_count;
        prime = (size_t)rr * (PREBUF_MS + MIXER_US / 1000) / 1000;
        if (!rr || (!primed && have < prime) || !have) {
            pthread_mutex_unlock(&r_lock);
            if (primed && !have) { primed = 0; if (atomic_load(&streaming)) { atomic_fetch_add(&dry_count, 1); fprintf(stderr, "a2dp: buffer ran dry\n"); } }
            if (open && !atomic_load(&streaming) && (quiet ? ms() - quiet > 3000 : (quiet = ms(), 0))) {
                bt_close(); open = 0; LOGT(LOG_MUSIC, "a2dp: output closed\n");
            }
            continue;
        }
        if (!primed) { primed = 1; avg = PREBUF_MS; acc = 0; rs_reset(&rs); }
        quiet = 0;
        /* The source's clock against the mixer's (a phone was 0.2 % fast): play the input slightly faster or slower,
         * resampled (resample.h: cubic, its position carried from block to block; linear dipped the treble by up to
         * 1.3 dB at 8 kHz every few hundred frames at that drift), so the buffer stays near PREBUF_MS.  base follows the
         * long-term drift, the error term the rest; both stay far below audible pitch changes. */
        avg = 0.98 * avg + 0.02 * ((double)have * 1000 / rr);
        double err = avg - PREBUF_MS, ratio;
        base += err * 1e-7; base = base < 0.99 ? 0.99 : base > 1.01 ? 1.01 : base;
        ratio = base + (err < -100 ? -100 : err > 100 ? 100 : err) * 2e-5;
        acc += chunk * ratio;
        size_t n = (size_t)acc;                             /* input frames for a block of `chunk` out */
        if (n > MAXCHUNK + 7) n = MAXCHUNK + 7;
        if (n > have) { n = have; acc = 0; } else acc -= n;
        for (size_t i = 0; i < n; i++) { size_t at = (r_head + i) % RING_FRAMES * 2; in[2 * i] = ring[at]; in[2 * i + 1] = ring[at + 1]; }
        r_head = (r_head + n) % RING_FRAMES; r_count -= n;
        long dropped = r_dropped; r_dropped = 0;
        pthread_mutex_unlock(&r_lock);
        if (dropped) fprintf(stderr, "a2dp: buffer full, %ld frames dropped\n", dropped);
        size_t out = rs_run(&rs, in, n, ratio, buf);       /* about chunk: n / ratio, give or take the frames held back */

        if (open && rate != rr) { bt_close(); open = 0; }
        if (!open) {
            if (bt_open(rr, 2)) { usleep(200000); continue; }
            open = 1; rate = rr; LOGT(LOG_MUSIC, "a2dp: output open, %u Hz\n", rr);
        }
        music_duck(buf, out, rr, &duck_g, duck_active() ? settings_duck_gain() : 1);       /* under the voice assistant, ours or another Echo's (duck.c) */
        while (bt_queued_us() > MIXER_US) usleep(5000);
        for (size_t i = 0; i < 2 * out; i++) { int v = buf[i] < 0 ? -buf[i] : buf[i]; if (v > peak) peak = v; }
        musiclight_feed(buf, out, 2, rr, bt_queued_us());          /* the ring's music effects (ringlive.c), as heard */
        if (out && bt_write(buf, out * 4) < 0) fprintf(stderr, "a2dp: mixer write failed\n");   /* 0: a frame or two held back */
        if (ms() - stat > 60000 && atomic_load(&streaming)) {     /* peak: whether the source sends more than silence */
            stat = ms();
            /* (the counters each minute whether written or not: switched on, the line says that minute's; ran dry or
             * long gaps: always, the sound broke up) */
            int gm = atomic_exchange(&gap_max, 0), gl = atomic_exchange(&gaps_long, 0), dry = atomic_exchange(&dry_count, 0);
            if (dry || gl || log_on(LOG_MUSIC))
                fprintf(stderr, "a2dp: buffer %.0f ms, source clock %+.0f ppm, peak %.0f dBFS; packets: longest gap %d ms, %d gaps > 100 ms; ran dry %d times\n",
                        avg, (base - 1) * 1e6, 20 * log10((peak + 1) / 32768.0), gm, gl, dry);
            peak = 0;
        }
    }
    return NULL;
}

/* ---------------------------------------------------------------- AVDTP */

enum { AV_DISCOVER = 1, AV_GET_CAP, AV_SET_CONF, AV_GET_CONF, AV_RECONF, AV_OPEN, AV_START, AV_CLOSE, AV_SUSPEND, AV_ABORT,
       AV_SECURITY, AV_GET_ALL_CAP, AV_DELAY };
enum { ST_IDLE, ST_CONFIGURED, ST_OPEN, ST_STREAMING };
enum { E_BAD_ACP_SEID = 0x12, E_SEP_IN_USE, E_BAD_SERV_CATEGORY = 0x17, E_NOT_SUPPORTED = 0x19, E_UNSUPPORTED_CONF = 0x29,
       E_BAD_STATE = 0x31 };

/* stream endpoints: one per codec the device can decode, SEID = index + 1 */
static int seps[8], nseps;

static struct { struct link *l; int state, media, rseid, delay, label, sep; unsigned char cfg[16]; unsigned ncfg; } av;

static const struct a2dp_codec *sep_codec(int seid) { return seid >= 1 && seid <= nseps ? &a2dp_codecs[seps[seid - 1]] : NULL; }

static int music_src = -1;              /* our number in the core's table of music sources (a2dp_music_join) */
static void set_streaming(int on)
{
    if (atomic_exchange(&streaming, on) == on) return;
    LOGT(LOG_MUSIC, "a2dp: %s\n", on ? "streaming" : "stream stopped");
    core_music(music_src, on);
}

static void av_reset(void)
{
    set_streaming(0);
    if (av.l) sep_codec(av.sep)->close();
    av.l = NULL; av.state = ST_IDLE; av.media = 0; av.delay = 0; av.sep = 0;
}

static void av_send(struct link *l, const void *p, size_t n) { struct chan *c = chan_by(l, l->av_sig); if (c) l2_send(l, c->rcid, p, n); }

static void av_reply(struct link *l, unsigned label, unsigned sig, int accept, const unsigned char *d, size_t n)
{
    unsigned char r[48] = { label << 4 | (accept ? 2 : 3), sig };
    if (n > sizeof r - 2) n = sizeof r - 2;
    memcpy(r + 2, d, n); av_send(l, r, 2 + n);
}

static void delay_report(void)                          /* how long our audio takes, 1/10 ms: sources delay video by it */
{
    unsigned d = (PREBUF_MS + MIXER_US / 1000 + OUTPUT_MS) * 10;
    unsigned char p[5] = { (unsigned char)((++av.label & 15) << 4), AV_DELAY, av.rseid << 2, d >> 8, d };
    av_send(av.l, p, 5);
}

/* service capabilities: media transport, media codec (audio, the codec's type and information), delay reporting */
static size_t caps_of(const struct a2dp_codec *c, const unsigned char *info, unsigned ninfo, int delay, unsigned char *o)
{
    size_t n = 0;
    o[n++] = 1; o[n++] = 0;
    o[n++] = 7; o[n++] = 2 + ninfo; o[n++] = 0x00; o[n++] = c->type; memcpy(o + n, info, ninfo); n += ninfo;
    if (delay) { o[n++] = 8; o[n++] = 0; }
    return n;
}

/* Set Configuration / Reconfigure for endpoint seid: the categories asked for.  Returns 0 or the error, *cat the category
 * at fault; the codec configuration lands in av.cfg */
static int av_config(int seid, const unsigned char *d, size_t n, unsigned *cat, int reconf)
{
    const struct a2dp_codec *codec = sep_codec(seid); int have = 0, delay = 0;
    for (size_t i = 0; i + 2 <= n; i += 2 + d[i + 1]) {
        unsigned c = d[i], len = d[i + 1];
        *cat = c;
        if (i + 2 + len > n) return E_BAD_SERV_CATEGORY;
        if (c == 1 && !reconf) continue;                    /* media transport */
        if (c == 8 && !reconf) { delay = 1; continue; }     /* delay reporting */
        if (c != 7) return reconf ? 0x1e : E_BAD_SERV_CATEGORY;     /* invalid capabilities (reconfigure) / bad category */
        const unsigned char *s = d + i + 2;
        if (len < 2 || len - 2 > sizeof av.cfg || s[0] >> 4 != 0 || s[1] != codec->type || !codec->check(s + 2, len - 2))
            return E_UNSUPPORTED_CONF;
        memcpy(av.cfg, s + 2, len - 2); av.ncfg = len - 2; have = 1;
    }
    if (!have && !reconf) { *cat = 7; return E_UNSUPPORTED_CONF; }
    if (!reconf) av.delay = delay;
    return 0;
}

static void log_config(struct link *l)
{
    char hex[40] = ""; for (unsigned i = 0; i < av.ncfg && i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", av.cfg[i]);
    LOGT(LOG_MUSIC, "a2dp: %012llx configured %s (%s)%s\n", (unsigned long long)l->addr, sep_codec(av.sep)->name, hex,
            av.delay ? ", delay reporting" : "");
}

/* A source we paged ("reconnecting") whose stream nobody configured once we opened the signalling channel: we
 * configure it ourselves (AVDTP initiator), as headphones calling a phone back do.  SBC, which every source has (A2DP
 * 1.3, 4.2), with what both take.  Only after SNK_INT_MS: the source's own choice of codec is the better one, and
 * Android makes it by itself about 8 s after a sink opened the channel (its AVDTP signalling timeout, then
 * BTA_AV_PENDING_EVT: btif_av opens the stream), so ours comes only from sources that do not. */
#define SNK_INT_MS 12000
enum { K_IDLE, K_DISCOVER, K_CAPS, K_SETCONF, K_OPEN };
static struct { struct link *l; int phase, label, sig, reserved, seps[8], nseps, i, rseid; long long sent_at; } snk;
static int chan_open(struct link *l, int psm);

static void snk_reset(void) { memset(&snk, 0, sizeof snk); }

static void snk_fail(const char *why)
{
    if (snk.l) fprintf(stderr, "a2dp: %012llx: configuring its stream ourselves: %s\n", (unsigned long long)snk.l->addr, why);
    if (snk.reserved && av.l == snk.l && av.state == ST_CONFIGURED) av_reset();      /* our configuration, never the source's */
    snk_reset();
}

static void snk_cmd(int sig, const unsigned char *d, size_t n)
{
    unsigned char p[24];
    if (!snk.l || n > sizeof p - 2) return;
    snk.label = (snk.label + 1) & 15; snk.sig = sig; snk.sent_at = ms();
    p[0] = snk.label << 4; p[1] = sig; memcpy(p + 2, d, n);
    av_send(snk.l, p, 2 + n);
}

static void snk_seid_cmd(int sig) { unsigned char d = snk.rseid << 2; snk_cmd(sig, &d, 1); }

static int sbc_seid(void) { for (int i = 0; i < nseps; i++) if (a2dp_codecs[seps[i]].type == A2DP_SBC) return i + 1; return 0; }

static void snk_start(struct link *l)
{
    if (av.l || snk.l || !sbc_seid() || !l->av_sig) return;
    LOGT(LOG_BLUETOOTH, "a2dp: %012llx has not configured a stream: we do\n", (unsigned long long)l->addr);
    snk.l = l; snk.phase = K_DISCOVER; snk_cmd(AV_DISCOVER, NULL, 0);
}

/* SBC as both take it: 44.1 kHz before 48, joint stereo before stereo, dual, mono, 16 blocks, 8 subbands, loudness
 * before SNR, the bitpools both have (ours 2..53).  0: none */
static int sbc_pick(const unsigned char *s, unsigned char *cfg)
{
    static const unsigned char freq[] = { 0x20, 0x10 }, mode[] = { 0x01, 0x02, 0x04, 0x08 }, blk[] = { 0x10, 0x20, 0x40, 0x80 },
                               sub[] = { 0x04, 0x08 }, alloc[] = { 0x01, 0x02 };
    const unsigned char *ours = a2dp_codecs[seps[sbc_seid() - 1]].caps;
    unsigned f = s[0] & ours[0] & 0xf0, m = s[0] & ours[0] & 0x0f, b = s[1] & ours[1] & 0xf0, sb = s[1] & ours[1] & 0x0c, a = s[1] & ours[1] & 0x03;
    int lo = s[2] > ours[2] ? s[2] : ours[2], hi = s[3] < ours[3] ? s[3] : ours[3];
    cfg[0] = cfg[1] = 0;
    for (unsigned i = 0; i < sizeof freq; i++) if (f & freq[i]) { cfg[0] |= freq[i]; break; }
    for (unsigned i = 0; i < sizeof mode; i++) if (m & mode[i]) { cfg[0] |= mode[i]; break; }
    for (unsigned i = 0; i < sizeof blk; i++) if (b & blk[i]) { cfg[1] |= blk[i]; break; }
    for (unsigned i = 0; i < sizeof sub; i++) if (sb & sub[i]) { cfg[1] |= sub[i]; break; }
    for (unsigned i = 0; i < sizeof alloc; i++) if (a & alloc[i]) { cfg[1] |= alloc[i]; break; }
    cfg[2] = lo; cfg[3] = hi;
    return lo <= hi && sep_codec(sbc_seid())->check(cfg, 4);
}

static void snk_answer(struct link *l, int ok, const unsigned char *d, size_t dn)
{
    int seid = sbc_seid(); unsigned char cfg[4];
    /* before ours went out, nobody's; after, ours still: else the source (or another) configured one meanwhile, or
     * closed ours */
    if (snk.reserved ? av.l != l || av.state != ST_CONFIGURED : av.l != NULL) { snk_reset(); return; }
    switch (snk.phase) {
    case K_DISCOVER:
        if (!ok) { snk_fail("discover refused"); return; }
        snk.nseps = 0;
        for (size_t i = 0; i + 1 < dn && snk.nseps < 8; i += 2)        /* audio sources not in use */
            if (!(d[i] & 2) && d[i + 1] >> 4 == 0 && !(d[i + 1] & 8)) snk.seps[snk.nseps++] = d[i] >> 2;
        if (!snk.nseps) { snk_fail("no free audio source endpoint"); return; }
        snk.i = 0; snk.rseid = snk.seps[0]; snk.phase = K_CAPS; snk_seid_cmd(AV_GET_CAP);
        return;
    case K_CAPS:
        for (size_t i = 0; ok && i + 2 <= dn && i + 2 + d[i + 1] <= dn; i += 2 + d[i + 1]) {
            const unsigned char *s = d + i + 2;
            if (d[i] != 7 || d[i + 1] < 6 || s[0] >> 4 != 0 || s[1] != A2DP_SBC || !sbc_pick(s + 2, cfg)) continue;
            if (sep_codec(seid)->open(cfg, 4)) break;
            av.l = l; av.sep = seid; av.state = ST_CONFIGURED; av.rseid = snk.rseid; av.delay = 0;
            memcpy(av.cfg, cfg, 4); av.ncfg = 4; snk.reserved = 1;
            unsigned char c[12] = { snk.rseid << 2, seid << 2, 1, 0, 7, 6, 0x00, A2DP_SBC, cfg[0], cfg[1], cfg[2], cfg[3] };
            snk.phase = K_SETCONF; snk_cmd(AV_SET_CONF, c, 12);
            return;
        }
        if (++snk.i < snk.nseps) { snk.rseid = snk.seps[snk.i]; snk_seid_cmd(AV_GET_CAP); return; }
        snk_fail("no SBC endpoint we can take");
        return;
    case K_SETCONF:
        if (!ok) { snk_fail("configuration refused"); return; }
        log_config(l);
        snk.phase = K_OPEN; snk_seid_cmd(AV_OPEN);
        return;
    case K_OPEN:
        if (!ok) { snk_fail("open refused"); return; }
        av.state = ST_OPEN;                                 /* the media channel is ours to open (chan_opened takes it) */
        if (!chan_open(l, PSM_AVDTP)) { snk_fail("no room for the media channel"); return; }
        snk_reset();
        return;
    }
}

static void av_rx(struct link *l, const unsigned char *p, size_t n)
{
    if (n < 2) return;
    unsigned label = p[0] >> 4, type = p[0] >> 2 & 3, msg = p[0] & 3, sig = p[1] & 0x3f;
    const unsigned char *d = p + 2; size_t dn = n - 2; unsigned char r[48]; unsigned cat = 0; int e;
    if (type != 0) return;                                 /* fragments: never this small */
    if (msg != 0) {                                        /* answers: to our delay reports, to our configuring */
        if (snk.l == l && snk.sig && label == (unsigned)snk.label && sig == (unsigned)snk.sig) { snk.sig = 0; snk_answer(l, msg == 2, d, dn); }
        return;
    }
    int mine = av.l == l, seid = dn >= 1 ? d[0] >> 2 : 0; const struct a2dp_codec *codec = sep_codec(seid);
    int ours = mine && seid == av.sep;                      /* the endpoint this link has configured */
    switch (sig) {
    case AV_DISCOVER:
        for (int i = 0; i < nseps; i++) {                   /* in use: taken by the stream, or by another source */
            r[2 * i] = (i + 1) << 2 | (av.l && (!mine || av.sep == i + 1) ? 2 : 0);
            r[2 * i + 1] = 0 << 4 | 1 << 3;                 /* audio, sink */
        }
        av_reply(l, label, sig, 1, r, 2 * nseps);
        break;
    case AV_GET_CAP: case AV_GET_ALL_CAP:
        if (!codec) { r[0] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 1); break; }
        av_reply(l, label, sig, 1, r, caps_of(codec, codec->caps, codec->ncaps, sig == AV_GET_ALL_CAP, r));
        break;
    case AV_SET_CONF:
        if (dn < 2 || !codec) { r[0] = 0; r[1] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 2); break; }
        if (av.l) { r[0] = 0; r[1] = E_SEP_IN_USE; av_reply(l, label, sig, 0, r, 2); break; }
        if ((e = av_config(seid, d + 2, dn - 2, &cat, 0)) || (codec->open(av.cfg, av.ncfg) && (cat = 7, e = E_UNSUPPORTED_CONF))) {
            r[0] = cat; r[1] = e; av_reply(l, label, sig, 0, r, 2); break;
        }
        av.l = l; av.sep = seid; av.state = ST_CONFIGURED; av.rseid = d[1] >> 2;
        log_config(l);
        av_reply(l, label, sig, 1, NULL, 0);
        if (av.delay) delay_report();
        break;
    case AV_RECONF:
        if (!ours) { r[0] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 1); break; }
        if (av.state != ST_OPEN) { r[0] = 0; r[1] = E_BAD_STATE; av_reply(l, label, sig, 0, r, 2); break; }
        if ((e = av_config(seid, d + 1, dn - 1, &cat, 1))) { r[0] = cat; r[1] = e; av_reply(l, label, sig, 0, r, 2); break; }
        codec->close();
        if (codec->open(av.cfg, av.ncfg)) { r[0] = 7; r[1] = E_UNSUPPORTED_CONF; av_reply(l, label, sig, 0, r, 2); av_reset(); break; }
        log_config(l);
        av_reply(l, label, sig, 1, NULL, 0);
        break;
    case AV_GET_CONF:
        if (!ours) { r[0] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 1); break; }
        av_reply(l, label, sig, 1, r, caps_of(codec, av.cfg, av.ncfg, av.delay, r));
        break;
    case AV_OPEN:
        if (!ours) { r[0] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 1); break; }
        if (av.state != ST_CONFIGURED) { r[0] = E_BAD_STATE; av_reply(l, label, sig, 0, r, 1); break; }
        av.state = ST_OPEN; av_reply(l, label, sig, 1, NULL, 0);        /* the media channel comes next */
        break;
    case AV_START: case AV_SUSPEND:
        if (!ours) { r[0] = dn ? d[0] : 0; r[1] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 2); break; }
        if (sig == AV_START ? av.state != ST_OPEN : av.state != ST_STREAMING) {
            if ((sig == AV_START && av.state == ST_STREAMING) || (sig == AV_SUSPEND && av.state == ST_OPEN)) { av_reply(l, label, sig, 1, NULL, 0); break; }
            r[0] = d[0]; r[1] = E_BAD_STATE; av_reply(l, label, sig, 0, r, 2); break;
        }
        av.state = sig == AV_START ? ST_STREAMING : ST_OPEN;
        if (sig == AV_START) { atomic_store(&yielded, 0); atomic_store(&button_paused_at, 0); }  /* started again: wanted */
        av_reply(l, label, sig, 1, NULL, 0);
        set_streaming(sig == AV_START);
        break;
    case AV_CLOSE: case AV_ABORT:
        if (sig == AV_CLOSE && !ours) { r[0] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 1); break; }
        av_reply(l, label, sig, 1, NULL, 0);
        if (mine) av_reset();                               /* the source closes the media channel itself */
        break;
    case AV_DELAY: r[0] = E_NOT_SUPPORTED; av_reply(l, label, sig, 0, r, 1); break;   /* we are the sink */
    case AV_SECURITY: r[0] = E_NOT_SUPPORTED; av_reply(l, label, sig, 0, r, 1); break;
    default: { unsigned char g[2] = { label << 4 | 1, sig }; av_send(l, g, 2); break; }     /* general reject */
    }
}

static void media_rx(const unsigned char *p, size_t n)
{
    static long long last;
    long long t = ms();
    if (last && t - last < 5000) { int g = (int)(t - last); if (g > atomic_load(&gap_max)) atomic_store(&gap_max, g); if (g > 100) atomic_fetch_add(&gaps_long, 1); }
    last = t;
    if (atomic_load(&streaming) && !atomic_load(&yielded)) sep_codec(av.sep)->packet(p, n, ring_push);
}

/* ---------------------------------------------------------------- AVRCP
 * Both roles over one AVCTP channel, which the device opens.  Target (the device controls us): absolute volume, the
 * phone's volume slider is the Echo's volume and the other way round.  Controller (we control the device): play and
 * pause as pass-through commands, like the buttons of headphones. */

enum { AVC_CONTROL = 0x00, AVC_STATUS = 0x01, AVC_NOTIFY = 0x03, AVC_NOT_IMPLEMENTED = 0x08, AVC_ACCEPTED, AVC_REJECTED, AVC_STABLE = 0x0c,
       AVC_CHANGED, AVC_INTERIM = 0x0f };
enum { AVC_VENDOR = 0x00, AVC_UNIT_INFO = 0x30, AVC_SUBUNIT_INFO, AVC_PASS_THROUGH = 0x7c };
enum { PDU_GET_CAPS = 0x10, PDU_REGISTER = 0x31, PDU_SET_VOLUME = 0x50, EVENT_VOLUME = 0x0d, KEY_PLAY = 0x44, KEY_PAUSE = 0x46, KEY_FORWARD = 0x4b, KEY_BACKWARD = 0x4c };
#define PANEL 0x48                                      /* subunit type panel (9), ID 0 */

static atomic_int echo_volume = -1, vol_dirty, key_req, avrcp_links;
static atomic_int out_volume = -1;                      /* a2dp_speaker_volume; -1: echo_volume */

/* Setting the Echo's volume runs helper programs (mixer property, LED ring) and takes core_lock: far too slow for the
 * controller thread, whose stalls empty the jitter buffer.  A thread of its own does it, latest request wins. */
static pthread_mutex_t vol_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t vol_cond = PTHREAD_COND_INITIALIZER;
static int vol_want = -1, spk_want = -1;                /* vol_lock: from a phone; from the speaker's own buttons */

static void *volume_thread(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&vol_lock);
        while (vol_want < 0 && spk_want < 0) pthread_cond_wait(&vol_cond, &vol_lock);
        int v = vol_want, s = spk_want; vol_want = spk_want = -1;
        pthread_mutex_unlock(&vol_lock);
        pthread_mutex_lock(&core_lock);
        if (v >= 0) core_set_volume(v);
        if (s >= 0) core_speaker_volume(s);
        pthread_mutex_unlock(&core_lock);
    }
    return NULL;
}

static void volume_set_later(int pct)
{
    pthread_mutex_lock(&vol_lock); vol_want = pct; pthread_cond_signal(&vol_cond); pthread_mutex_unlock(&vol_lock);
}
static void speaker_set_later(int pct)
{
    pthread_mutex_lock(&vol_lock); spk_want = pct; pthread_cond_signal(&vol_cond); pthread_mutex_unlock(&vol_lock);
}

static int volume_now(void)                             /* 0..100; read at start, then kept up to date by the core */
{
    int v = atomic_load(&echo_volume);
    return v < 0 ? 50 : v;
}
static int out_volume_now(void) { int v = atomic_load(&out_volume); return v < 0 ? volume_now() : v; }

static void avctp_send(struct link *l, unsigned label, int response, const unsigned char *avc, size_t n)
{
    unsigned char b[48]; struct chan *c = chan_by(l, l->avctp);
    if (!c || n > sizeof b - 3) return;
    b[0] = label << 4 | (response ? 2 : 0); b[1] = 0x11; b[2] = 0x0e;      /* profile: A/V remote control */
    memcpy(b + 3, avc, n); l2_send(l, c->rcid, b, 3 + n);
}

static void vendor_reply(struct link *l, unsigned label, unsigned code, unsigned pdu, const unsigned char *par, size_t n)
{
    unsigned char a[32] = { code, PANEL, AVC_VENDOR, 0x00, 0x19, 0x58, pdu, 0, n >> 8, n };      /* Bluetooth SIG company */
    memcpy(a + 10, par, n); avctp_send(l, label, 1, a, 10 + n);
}

static void out_avrcp_answer(unsigned code, unsigned pdu, const unsigned char *par, size_t n);

static void avrcp_rx(struct link *l, const unsigned char *p, size_t n)
{
    unsigned char r[16];
    if (n < 6 || (p[0] >> 2 & 3)) return;                  /* fragments: never this small */
    unsigned label = p[0] >> 4;
    if ((p[0] & 2) && is_speaker(l) && n >= 13 && p[5] == AVC_VENDOR) {     /* the speaker answers us: its volume */
        size_t pl = (size_t)(p[11] << 8 | p[12]);
        out_avrcp_answer(p[3], p[9], p + 13, pl < n - 13 ? pl : n - 13);
        return;
    }
    if (p[0] & 2) {                                         /* answers to our pass-through commands */
        if (n >= 7 && p[5] == AVC_PASS_THROUGH && !(p[6] & 0x80))
            LOGT(LOG_BLUETOOTH, "a2dp: %012llx: %s %s\n", (unsigned long long)l->addr, (p[6] & 0x7f) == KEY_PLAY ? "play" : (p[6] & 0x7f) == KEY_FORWARD ? "next" : (p[6] & 0x7f) == KEY_BACKWARD ? "previous" : "pause",
                    p[3] == AVC_ACCEPTED ? "accepted" : p[3] == AVC_NOT_IMPLEMENTED ? "not implemented" : "rejected");
        return;
    }
    if (p[1] != 0x11 || p[2] != 0x0e) {                     /* another profile: "invalid profile identifier" */
        r[0] = label << 4 | 3; r[1] = p[1]; r[2] = p[2]; l2_send(l, chan_by(l, l->avctp)->rcid, r, 3); return;
    }
    const unsigned char *a = p + 3; size_t an = n - 3;
    if (a[2] == AVC_UNIT_INFO || a[2] == AVC_SUBUNIT_INFO) {
        unsigned char u[8] = { AVC_STABLE, 0xff, a[2], 0x07, PANEL, 0xff, 0xff, 0xff };
        if (a[2] == AVC_UNIT_INFO) { u[5] = 0x00; u[6] = 0x19; u[7] = 0x58; }
        avctp_send(l, label, 1, u, 8);
        return;
    }
    if (a[2] != AVC_VENDOR || an < 10 || a[3] || a[4] != 0x19 || a[5] != 0x58) {   /* pass-through to us and the rest */
        unsigned char e[16]; size_t k = an < sizeof e ? an : sizeof e;
        memcpy(e, a, k); e[0] = AVC_NOT_IMPLEMENTED; avctp_send(l, label, 1, e, k);
        return;
    }
    unsigned pdu = a[6]; size_t plen = a[8] << 8 | a[9]; const unsigned char *par = a + 10;
    if (10 + plen > an) plen = 0;
    /* The speaker we play to gets no absolute volume: the mixer applies the Echo's volume before encoding (stock sets
     * persist.bluetooth.disableabsvol too).  Offered, PipeWire took the Echo's 30 % as the stream's volume, -31 dB more. */
    if (is_speaker(l) && (pdu == PDU_REGISTER || pdu == PDU_SET_VOLUME || (pdu == PDU_GET_CAPS && plen >= 1 && par[0] == 3))) {
        if (pdu == PDU_GET_CAPS) { unsigned char c[2] = { 3, 0 }; vendor_reply(l, label, AVC_STABLE, pdu, c, 2); }
        else { r[0] = 0x01; vendor_reply(l, label, AVC_REJECTED, pdu, r, 1); }
        return;
    }
    switch (pdu) {
    case PDU_GET_CAPS:
        if (plen >= 1 && par[0] == 2) { unsigned char c[5] = { 2, 1, 0x00, 0x19, 0x58 }; vendor_reply(l, label, AVC_STABLE, pdu, c, 5); }
        else if (plen >= 1 && par[0] == 3) { unsigned char c[3] = { 3, 1, EVENT_VOLUME }; vendor_reply(l, label, AVC_STABLE, pdu, c, 3); }
        else { r[0] = 0x01; vendor_reply(l, label, AVC_REJECTED, pdu, r, 1); }       /* invalid parameter */
        break;
    case PDU_REGISTER:
        if (plen >= 1 && par[0] == EVENT_VOLUME) {
            l->vol_label = label; l->vol_pct = volume_now();
            r[0] = EVENT_VOLUME; r[1] = (l->vol_pct * 127 + 50) / 100; vendor_reply(l, label, AVC_INTERIM, pdu, r, 2);
        } else { r[0] = 0x01; vendor_reply(l, label, AVC_REJECTED, pdu, r, 1); }
        break;
    case PDU_SET_VOLUME:
        if (plen >= 1) {
            unsigned v = par[0] & 0x7f; int pct = (v * 100 + 63) / 127;
            l->vol_pct = pct;                               /* no notification back for its own change */
            atomic_store(&echo_volume, pct);
            volume_set_later(pct);
            r[0] = v; vendor_reply(l, label, AVC_ACCEPTED, pdu, r, 1);
        } else { r[0] = 0x01; vendor_reply(l, label, AVC_REJECTED, pdu, r, 1); }
        break;
    default: r[0] = 0x00; vendor_reply(l, label, AVC_REJECTED, pdu, r, 1); break;    /* invalid command */
    }
}

static struct link *avrcp_link(void)                    /* the streaming device if it has AVRCP, else any that has */
{
    if (av.l && av.l->avctp) return av.l;
    for (int i = 0; i < MAX_LINKS; i++) if (links[i].used && links[i].avctp && !is_speaker(&links[i])) return &links[i];
    return NULL;
}

static int chan_open(struct link *l, int psm)           /* a channel of ours: its CID, 0 = no room */
{
    struct chan *c = NULL;
    for (int i = 0; i < MAX_CHANS && !c; i++) if (!l->ch[i].used) c = &l->ch[i];
    if (!c) return 0;
    memset(c, 0, sizeof *c);
    c->used = 1; c->ours = 1; c->out_at = ms(); c->psm = psm; c->rmtu = 672; c->lcid = 0x40 + (int)(c - l->ch) + 8 * (int)(l - links);
    if (++l->next_id > 255) l->next_id = 1;
    c->out_id = l->next_id;
    unsigned char d[4]; put16(d, psm); put16(d + 2, c->lcid);
    sig_send(l, 0x02, c->out_id, d, 4);
    return c->lcid;
}

static void avctp_open(struct link *l) { chan_open(l, PSM_AVCTP); }   /* the device has not opened AVRCP: we do */

static void avrcp_upkeep(void)
{
    for (int i = 0; i < MAX_LINKS; i++) {
        struct link *k = &links[i];
        if (!k->used || !k->avctp_at || ms() < k->avctp_at) continue;
        k->avctp_at = 0;
        int pending = 0; for (int j = 0; j < MAX_CHANS; j++) pending |= k->ch[j].used && k->ch[j].psm == PSM_AVCTP;
        if (!k->avctp && !pending && k->enc) avctp_open(k);
    }
    int key = atomic_exchange(&key_req, 0); struct link *l;
    if (key && (l = avrcp_link())) {                        /* press and release */
        for (int release = 0; release < 2; release++) {
            unsigned char a[5] = { AVC_CONTROL, PANEL, AVC_PASS_THROUGH, key | (release ? 0x80 : 0), 0 };
            avctp_send(l, l->av_label++ & 15, 0, a, 5);
        }
        LOGT(LOG_BLUETOOTH, "a2dp: %012llx: %s\n", (unsigned long long)l->addr, key == KEY_PLAY ? "play" : key == KEY_FORWARD ? "next" : key == KEY_BACKWARD ? "previous" : "pause");
    }
    if (atomic_exchange(&vol_dirty, 0)) for (int i = 0; i < MAX_LINKS; i++) {
        l = &links[i]; int pct = volume_now();
        if (!l->used || !l->avctp || l->vol_label < 0 || pct == l->vol_pct) continue;
        unsigned char c[2] = { EVENT_VOLUME, (pct * 127 + 50) / 100 };
        vendor_reply(l, l->vol_label, AVC_CHANGED, PDU_REGISTER, c, 2);
        l->vol_label = -1; l->vol_pct = pct;                /* the device registers again */
    }
}

/* ---------------------------------------------------------------- playing to a Bluetooth speaker (A2DP source)
 * The radio side; btout.c serves the mixer, which plays everything to the speaker once routed.  Home Assistant's
 * "Bluetooth speaker search" inquires for up to OUT_SEARCH_S for speakers in pairing mode (class of device audio), takes
 * the strongest, pairs as phones pair with us (Just Works, or PIN 0000) and remembers it in state/bt_speaker.  "Play on
 * Bluetooth speaker" keeps a link to it: paged while away (backing off), and accepted when it pages us (speakers call
 * their last source when switched on).  On the link we configure SBC ourselves as AVDTP initiator (discover,
 * capabilities, set configuration, open, media channel); a speaker that configures our source endpoint itself first is
 * followed instead.  START and SUSPEND follow the mixer's HAL (btout_want).  "Stay connected when off" (out_stay, issue
 * #25): switched off, the link stays and only the mixer's route goes back to the Echo (btout_route); a link that is
 * gone meanwhile is not paged for until the switch is on again (a speaker that went to sleep stays asleep), but one
 * that calls us is kept. */

#define OUT_SEID 0x30                   /* our source endpoint; the sink endpoints are 1..nseps */
#define OUT_BITPOOL 53                  /* SBC "high quality" for joint stereo 44.1 kHz: 328 kbit/s */
#define OUT_SEARCH_S 60
#define OUT_DELAY_MS 250                /* default latency of a speaker for Sendspin (SBC sinks buffer 150..250 ms) */

enum { O_IDLE, O_DISCOVER, O_CAPS, O_SETCONF, O_OPEN, O_ACP, O_MEDIA, O_READY, O_START, O_STREAMING, O_SUSPEND };
enum { S_NONE, S_OFF, S_AWAY, S_CONNECTING, S_READY, S_PLAYING, S_STANDBY };     /* out_state, for Home Assistant */
enum { A_NO = -1, A_UNKNOWN, A_ASKED, A_PENDING, A_ON };                 /* out.absvol; A_PENDING: our level sent, not confirmed */

static struct {
    uint64_t addr; char name[80]; int on;               /* the speaker (state/bt_speaker), whether to play on it */
    struct link *l;                                     /* its link */
    int phase, label, sig; long long sent_at;           /* our AVDTP command awaiting its answer (sig 0: none) */
    int seps[8], nseps, sep_i, rseid, bp_min, bitpool, media; unsigned mtu;
    int sig_lcid; long long sig_at, int_at;             /* AVDTP signalling we opened, when; when we configure */
    int absvol, sent_v; long long avol_at;              /* AVRCP absolute volume (A_*), the value we set last */
    long long next_page; int paging, failures, pairing, psrm, clock, delay_report;
} out;
static pthread_mutex_t out_lock = PTHREAD_MUTEX_INITIALIZER;          /* out.name for other threads */
static atomic_int out_on_req = -1, out_search_req = -1, out_searching, out_enabled, out_delay = OUT_DELAY_MS, out_save_req,
                  out_state, out_live, out_stay;
static long long search_until; static int inquiring;
static struct { uint64_t addr; int rssi, psrm, clock; char name[80]; } cand;

static int is_speaker(const struct link *l) { return out.addr && l->addr == out.addr; }
static int out_may_pair(uint64_t a) { return out.addr && a == out.addr && (out.pairing || (out.on && !key_for(a))); }

static const char *speaker_path(void)
{
    static char p[256]; const char *d = getenv("HASSMIC_STATE");
    snprintf(p, sizeof p, "%s/bt_speaker", d ? d : "/data/local/hassmic/state");
    return p;
}

static void speaker_load(void)                  /* address, play on it, latency (ms), name */
{
    char l[160]; unsigned long long a; int on, d, n = 0; FILE *f = fopen(speaker_path(), "r");
    if (!f) return;
    if (fgets(l, sizeof l, f) && sscanf(l, "%llx %d %d %n", &a, &on, &d, &n) == 3 && n) {
        l[strcspn(l, "\n")] = 0;
        out.addr = a; out.on = on != 0; out.psrm = 1; atomic_store(&out_enabled, out.on);   /* page scan R1: most devices */
        atomic_store(&out_delay, d >= 0 && d <= 2000 ? d : OUT_DELAY_MS);
        snprintf(out.name, sizeof out.name, "%s", l + n);
        log_private("a2dp: speaker %012llx \"%s\"%-s", a, out.name, out.on ? ", playing on it" : "");
        btout_route(out.on);
    }
    fclose(f);
}

static void speaker_save(void)
{
    struct statefile s;
    if (statefile_open(&s, speaker_path(), 0666)) { fprintf(stderr, "a2dp: cannot write %s.tmp\n", speaker_path()); return; }
    pthread_mutex_lock(&out_lock);
    fprintf(s.f, "%012llx %d %d %s\n", (unsigned long long)out.addr, out.on, atomic_load(&out_delay), out.name);
    pthread_mutex_unlock(&out_lock);
    if (statefile_commit(&s)) fprintf(stderr, "a2dp: cannot write %s\n", speaker_path());
}

static void out_name(const char *name)
{
    pthread_mutex_lock(&out_lock); snprintf(out.name, sizeof out.name, "%s", name); pthread_mutex_unlock(&out_lock);
}

static void out_phase(int p)
{
    out.phase = p;
    atomic_store(&out_live, p == O_STREAMING);
}

static void out_stream_reset(void)
{
    if (out.phase >= O_READY) btout_gone();
    out.absvol = A_UNKNOWN;                             /* asked again once there is a stream: btout_gone forgot it */
    out_phase(O_IDLE); out.media = 0; out.sig = 0; out.nseps = 0;
}

static void out_disconnect(struct link *l)
{
    if (!l || l->dropping) return;
    unsigned char d[3]; put16(d, l->handle); d[2] = 0x13;      /* remote user terminated connection */
    l->dropping = 1; later(OP_DISCONNECT, d, 3);
}

/* the stream failed: drop the link, page again later */
static void out_fail(const char *why)
{
    fprintf(stderr, "a2dp: speaker %012llx: %s\n", (unsigned long long)out.addr, why);
    out_stream_reset();
    out_disconnect(out.l);
    out.next_page = ms() + 30000;
}

static void out_cmd(int sig, const unsigned char *d, size_t n)
{
    unsigned char p[24]; struct chan *c = out.l ? chan_by(out.l, out.l->av_sig) : NULL;
    if (!c || n > sizeof p - 2) return;
    out.label = (out.label + 1) & 15; out.sig = sig; out.sent_at = ms();
    p[0] = out.label << 4; p[1] = sig; memcpy(p + 2, d, n);
    l2_send(out.l, c->rcid, p, 2 + n);
}

static void out_seid_cmd(int sig) { unsigned char d = out.rseid << 2; out_cmd(sig, &d, 1); }

/* our endpoint's capabilities: what the encoder does (sbc.c), 44.1 kHz (the HAL's rate) joint stereo, 16 blocks, 8
 * subbands, loudness; bitpool 2..OUT_BITPOOL */
static const unsigned char out_caps[] = { 1, 0, 7, 6, 0x00, 0x00, 0x21, 0x15, 2, OUT_BITPOOL };

static int sbc_fits(const unsigned char *s)     /* a sink's SBC capabilities (4 bytes): can it take ours */
{
    return (s[0] & 0x20) && (s[0] & 0x01) && (s[1] & 0x10) && (s[1] & 0x04) && (s[1] & 0x01) && s[2] <= s[3] && s[2] <= OUT_BITPOOL;
}

static void out_media_open(struct link *l, struct chan *c)
{
    out.media = c->lcid; out.mtu = c->rmtu < 1024 ? c->rmtu : 1024; out_phase(O_READY);
    fprintf(stderr, "a2dp: speaker %012llx ready, SBC bitpool %d, MTU %u\n", (unsigned long long)l->addr, out.bitpool, c->rmtu);
    btout_ready(l->addr, out.name[0] ? out.name : l->name, out.bitpool, out.mtu);
}

/* answers to our commands */
static void out_answer(struct link *l, int ok, const unsigned char *d, size_t dn)
{
    switch (out.phase) {
    case O_DISCOVER:
        if (!ok) { out_fail("discover refused"); return; }
        out.nseps = 0;
        for (size_t i = 0; i + 1 < dn && out.nseps < 8; i += 2)        /* audio sinks not in use */
            if (!(d[i] & 2) && d[i + 1] >> 4 == 0 && d[i + 1] & 8) out.seps[out.nseps++] = d[i] >> 2;
        if (!out.nseps) { out_fail("no free audio sink endpoint"); return; }
        out.sep_i = 0; out.rseid = out.seps[0]; out_phase(O_CAPS); out_seid_cmd(AV_GET_CAP);
        return;
    case O_CAPS:
        for (size_t i = 0; ok && i + 2 <= dn && i + 2 + d[i + 1] <= dn; i += 2 + d[i + 1]) {
            const unsigned char *s = d + i + 2;
            if (d[i] != 7 || d[i + 1] < 6 || s[0] >> 4 != 0 || s[1] != 0 || !sbc_fits(s + 2)) continue;
            out.bp_min = s[4] < 2 ? 2 : s[4]; out.bitpool = s[5] < OUT_BITPOOL ? s[5] : OUT_BITPOOL;
            unsigned char c[12] = { out.rseid << 2, OUT_SEID << 2, 1, 0, 7, 6, 0x00, 0x00, 0x21, 0x15, out.bp_min, out.bitpool };
            out_phase(O_SETCONF); out_cmd(AV_SET_CONF, c, 12);
            return;
        }
        if (++out.sep_i < out.nseps) { out.rseid = out.seps[out.sep_i]; out_seid_cmd(AV_GET_CAP); return; }
        out_fail("no SBC endpoint that takes 44.1 kHz joint stereo");
        return;
    case O_SETCONF:
        if (!ok) { out_fail("configuration refused"); return; }
        out_phase(O_OPEN); out_seid_cmd(AV_OPEN);
        return;
    case O_OPEN:
        if (!ok) { out_fail("open refused"); return; }
        out_phase(O_MEDIA); out.sent_at = ms();
        if (!chan_open(l, PSM_AVDTP)) out_fail("no room for the media channel");
        return;
    case O_START:
        if (ok) { out_phase(O_STREAMING); btout_streaming(1); }
        else { out_phase(O_READY); btout_start_failed(); fprintf(stderr, "a2dp: speaker refused to start\n"); }
        return;
    case O_SUSPEND:
        if (ok) { out_phase(O_READY); btout_streaming(0); }
        else out_phase(O_STREAMING);
        return;
    }
}

/* commands of the speaker: when it configures our endpoint itself, starts, suspends, closes, reports its delay */
static void out_command(struct link *l, unsigned label, unsigned sig, const unsigned char *d, size_t dn)
{
    unsigned char r[16]; int seid = dn ? d[0] >> 2 : 0, mine = seid == OUT_SEID;
    switch (sig) {
    case AV_DISCOVER:
        r[0] = OUT_SEID << 2 | (out.phase >= O_SETCONF ? 2 : 0); r[1] = 0x00;      /* audio, source */
        av_reply(l, label, sig, 1, r, 2);
        return;
    case AV_GET_CAP: case AV_GET_ALL_CAP:
        if (!mine) { r[0] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 1); return; }
        av_reply(l, label, sig, 1, out_caps, sizeof out_caps);
        return;
    case AV_SET_CONF: {
        if (dn < 2 || !mine) { r[0] = 0; r[1] = E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 2); return; }
        if (out.phase >= O_SETCONF) { r[0] = 0; r[1] = E_SEP_IN_USE; av_reply(l, label, sig, 0, r, 2); return; }
        int bp = 0;
        for (size_t i = 2; i + 2 <= dn; i += 2 + d[i + 1]) {
            const unsigned char *s = d + i + 2; unsigned cat = d[i], len = d[i + 1];
            if (i + 2 + len > dn) { r[0] = cat; r[1] = E_BAD_SERV_CATEGORY; av_reply(l, label, sig, 0, r, 2); return; }
            if (cat == 1 || cat == 8) continue;
            if (cat != 7) { r[0] = cat; r[1] = E_BAD_SERV_CATEGORY; av_reply(l, label, sig, 0, r, 2); return; }
            if (len < 6 || s[0] >> 4 != 0 || s[1] != 0 || s[2] != 0x21 || s[3] != 0x15 || s[4] < 2 || s[4] > s[5] || s[4] > OUT_BITPOOL) {
                r[0] = 7; r[1] = E_UNSUPPORTED_CONF; av_reply(l, label, sig, 0, r, 2); return;
            }
            bp = s[5] < OUT_BITPOOL ? s[5] : OUT_BITPOOL;
        }
        if (!bp) { r[0] = 7; r[1] = E_UNSUPPORTED_CONF; av_reply(l, label, sig, 0, r, 2); return; }
        out.rseid = d[1] >> 2; out.bitpool = bp; out.sig = 0; out.int_at = 0; out_phase(O_ACP);
        LOGT(LOG_BLUETOOTH, "a2dp: speaker %012llx configured us, SBC bitpool %d\n", (unsigned long long)l->addr, bp);
        av_reply(l, label, sig, 1, NULL, 0);
        return; }
    case AV_OPEN:
        if (!mine || out.phase != O_ACP) { r[0] = mine ? E_BAD_STATE : E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 1); return; }
        out_phase(O_MEDIA); out.sent_at = ms();          /* it opens the media channel */
        av_reply(l, label, sig, 1, NULL, 0);
        return;
    case AV_START: case AV_SUSPEND:
        if (!mine || out.phase < O_READY) { r[0] = seid << 2; r[1] = mine ? E_BAD_STATE : E_BAD_ACP_SEID; av_reply(l, label, sig, 0, r, 2); return; }
        av_reply(l, label, sig, 1, NULL, 0);
        if (sig == AV_START) { if (out.phase != O_STREAMING) { out_phase(O_STREAMING); btout_streaming(1); } }
        else if (out.phase == O_STREAMING || out.phase == O_SUSPEND) { out_phase(O_READY); btout_streaming(0); }
        return;
    case AV_CLOSE: case AV_ABORT:
        av_reply(l, label, sig, 1, NULL, 0);
        LOGT(LOG_BLUETOOTH, "a2dp: speaker %012llx closed the stream\n", (unsigned long long)l->addr);
        out_stream_reset(); out.int_at = ms() + 2000;    /* configure again unless it does */
        return;
    case AV_DELAY:                                      /* its latency, 1/10 ms: logged, Sendspin goes by the setting */
        if (dn >= 3 && (d[1] << 8 | d[2]) != out.delay_report) {
            out.delay_report = d[1] << 8 | d[2];
            LOGT(LOG_BLUETOOTH, "a2dp: speaker reports %d ms of delay\n", out.delay_report / 10);
        }
        av_reply(l, label, sig, 1, NULL, 0);
        return;
    case AV_GET_CONF: case AV_RECONF: case AV_SECURITY: r[0] = E_NOT_SUPPORTED; av_reply(l, label, sig, 0, r, 1); return;
    default: { unsigned char g[2] = { label << 4 | 1, sig }; av_send(l, g, 2); return; }
    }
}

static void out_rx(struct link *l, const unsigned char *p, size_t n)
{
    if (n < 2 || (p[0] >> 2 & 3)) return;              /* fragments: never this small */
    unsigned label = p[0] >> 4, msg = p[0] & 3, sig = p[1] & 0x3f;
    if (msg == 0) { out_command(l, label, sig, p + 2, n - 2); return; }
    if (!out.sig || label != (unsigned)out.label || sig != (unsigned)out.sig) return;     /* not what we wait for */
    out.sig = 0;
    out_answer(l, msg == 2, p + 2, n - 2);
}

/* inquiry: speakers, headphones and the like in pairing mode; the strongest wins */
static void out_found(const unsigned char *r, size_t n, int eir)
{
    if (n < 14) return;
    /* audio/video: headset, hands-free, loudspeaker, headphones, portable, car, hi-fi; or anything rendering audio (a PC
     * with an A2DP sink says so in its service bits, phones do not) */
    unsigned cod = r[8] | r[9] << 8 | r[10] << 16, major = cod >> 8 & 0x1f, minor = cod >> 2 & 0x3f;
    int av = major == 4 && (minor == 1 || minor == 2 || minor == 5 || minor == 6 || minor == 7 || minor == 8 || minor == 10);
    if (!av && (cod & (1 << 18 | 1 << 21)) != (1 << 18 | 1 << 21)) return;
    char name[80] = ""; uint64_t a = addr_of(r); int rssi = (signed char)r[13];
    for (size_t i = 14; eir && i + 1 < n && r[i]; i += 1 + r[i]) {     /* EIR: length, type, data */
        if (i + 1 + r[i] > n || (r[i + 1] != 0x09 && r[i + 1] != 0x08) || r[i] < 2) continue;
        size_t k = (size_t)r[i] - 1 < sizeof name - 1 ? (size_t)r[i] - 1 : sizeof name - 1;
        memcpy(name, r + i + 2, k); name[k] = 0;
    }
    if (cand.addr && rssi <= cand.rssi && a != cand.addr) return;
    if (a != cand.addr) LOGT_PRIVATE(LOG_BLUETOOTH, "a2dp: found speaker %012llx \"%s\", %d dBm", (unsigned long long)a, name, rssi);
    cand.addr = a; cand.rssi = rssi; cand.psrm = r[6]; cand.clock = u16(r + 11) | 0x8000;
    if (name[0] || !cand.name[0]) snprintf(cand.name, sizeof cand.name, "%s", name);
}

static void search_end(void)
{
    if (!atomic_exchange(&out_searching, 0)) return;
    core_bt_pairing(0);
    if (notify) notify();
}

static void out_inquiry_done(void)
{
    inquiring = 0;
    if (!atomic_load(&out_searching) || !cand.addr) return;
    if (out.l && out.l->addr != cand.addr) { out_stream_reset(); out_disconnect(out.l); }
    key_forget(cand.addr);                              /* in pairing mode: whatever it had with us is gone */
    out.addr = cand.addr; out_name(cand.name); out.on = 1; atomic_store(&out_enabled, 1); btout_route(1);
    out.pairing = 1; out.failures = 0; out.next_page = ms(); out.psrm = cand.psrm; out.clock = cand.clock;
    log_private("a2dp: pairing with speaker %012llx \"%s\"", (unsigned long long)out.addr, cand.name);
    speaker_save();
    search_end();
}

/* The speaker's volume is the user's while we play on it (AVRCP absolute volume, we the controller): the Echo's buttons
 * and Home Assistant set it, its own buttons come back; the mixer plays at full scale meanwhile and the Echo's own volume
 * waits (btout_absvol, core_speaker).  It starts at the Echo's volume, not at the speaker's: a PC (PipeWire) reported
 * 100 % and then did not follow the Echo's buttons, so the Echo played at full scale into a speaker at full volume
 * (the first Echo Show, 2026-10-13).  So the mixer keeps setting the volume until the speaker's answer to our level says
 * it took it (A_PENDING); a refusal, another value or no answer leave it with the mixer, as stock had it for all
 * speakers (persist.bluetooth.disableabsvol).  A speaker that confirms and then ignores it is beyond what we can see. */
static void out_vendor(unsigned ctype, unsigned pdu, const unsigned char *par, size_t n)
{
    struct link *l = out.l; unsigned char a[24] = { ctype, PANEL, AVC_VENDOR, 0x00, 0x19, 0x58, pdu, 0, n >> 8, n };
    if (!l || !l->avctp || n > sizeof a - 10) return;
    memcpy(a + 10, par, n); avctp_send(l, l->av_label++ & 15, 0, a, 10 + n);
}

static void out_register_volume(void) { unsigned char e[5] = { EVENT_VOLUME }; out_vendor(AVC_NOTIFY, PDU_REGISTER, e, 5); }
static void out_set_volume(int pct) { unsigned char v = out.sent_v = (pct * 127 + 50) / 100; out_vendor(AVC_CONTROL, PDU_SET_VOLUME, &v, 1); }

static void out_avrcp_answer(unsigned code, unsigned pdu, const unsigned char *par, size_t n)
{
    if (pdu == PDU_REGISTER) {
        if (code == AVC_INTERIM && n >= 2 && par[0] == EVENT_VOLUME && out.absvol == A_ASKED) {
            unsigned v = par[1] & 0x7f; int pct = (v * 100 + 63) / 127, want = out_volume_now();     /* the loudest kind (separate volumes) */
            LOGT(LOG_BLUETOOTH, "a2dp: speaker has absolute volume, at %d %%: asked to take the Echo's %d %%\n", pct, want);
            out.absvol = A_PENDING; out.avol_at = ms() + 3000;
            out_set_volume(want);
        } else if (code == AVC_CHANGED && n >= 2 && par[0] == EVENT_VOLUME) {
            unsigned v = par[1] & 0x7f;
            if (out.absvol == A_ON && (int)v != out.sent_v) {        /* its own buttons */
                int pct = (v * 100 + 63) / 127;
                out.sent_v = v;
                /* standing by (or on the way there or back): the Echo keeps its own, the speaker's waits for the route */
                if (btout_speaker_volume()) { atomic_store(&out_volume, pct); speaker_set_later(pct); }
                else btout_absvol(1, pct);
            }
            out_register_volume();                      /* a notification is good for one change */
        } else if (code == AVC_REJECTED || code == AVC_NOT_IMPLEMENTED) {
            if (out.absvol == A_ASKED) fprintf(stderr, "a2dp: speaker has no absolute volume (0x%02x, error 0x%02x): the mixer sets the volume\n", code, n ? par[0] : 0);
            out.absvol = A_NO;
        }
    } else if (pdu == PDU_SET_VOLUME && out.absvol == A_PENDING) {
        int got = code == AVC_ACCEPTED && n >= 1 ? par[0] & 0x7f : -1;
        if (got >= 0 && abs(got - out.sent_v) <= 2) {          /* a step of rounding either way */
            out.absvol = A_ON; out.sent_v = got;
            LOGT(LOG_BLUETOOTH, "a2dp: speaker took the Echo's volume: it sets the volume now\n");
            btout_absvol(1, (got * 100 + 63) / 127);
        } else {
            out.absvol = A_NO;
            fprintf(stderr, "a2dp: speaker did not take its volume (0x%02x, %d for %d): the mixer sets the volume\n", code, got, out.sent_v);
        }
    } else if (pdu == PDU_SET_VOLUME && out.absvol == A_ON && code != AVC_ACCEPTED) {
        out.absvol = A_NO; btout_absvol(0, 0);
        fprintf(stderr, "a2dp: speaker refused its volume: the mixer sets the volume\n");
    }
}

static void out_volume_upkeep(long long now)
{
    if (!out.l || !out.l->avctp || out.phase < O_READY) return;
    if (out.absvol == A_UNKNOWN) { out.absvol = A_ASKED; out.avol_at = now + 3000; out_register_volume(); }
    else if ((out.absvol == A_ASKED || out.absvol == A_PENDING) && now > out.avol_at) { out.absvol = A_NO; fprintf(stderr, "a2dp: speaker does not answer about its volume: the mixer sets it\n"); }
    /* only while the Echo's volume is the speaker's: standing by, it is the Echo's own */
    else if (out.absvol == A_ON && btout_speaker_volume() && (out_volume_now() * 127 + 50) / 100 != out.sent_v) out_set_volume(out_volume_now());
}

static void out_link_up(struct link *l, int paged)
{
    out.l = l; out.failures = 0; out.sig_lcid = 0; out.int_at = 0; out_phase(O_IDLE);
    l->auth_at = ms() + (paged ? 0 : 1500);           /* it may secure the link itself when it paged us */
    l->pend_until = ms() + 20000;
}

static void out_link_gone(void)
{
    out_stream_reset(); out.l = NULL; out.sig_lcid = 0; out.int_at = 0;
    if (out.next_page < ms() + 5000) out.next_page = ms() + 5000;
}

static uint64_t src_paging;                     /* a source of ours being paged ("reconnecting", below) */
static int out_upkeep(void)
{
    long long now = ms(); int r, st;
    if ((r = atomic_exchange(&out_search_req, -1)) >= 0) {
        if (r && !atomic_load(&out_searching)) {
            atomic_store(&out_searching, 1); search_until = now + OUT_SEARCH_S * 1000LL; memset(&cand, 0, sizeof cand);
            fprintf(stderr, "a2dp: looking for a speaker\n");
            core_bt_pairing(1);
            if (notify) notify();
        } else if (!r) {
            if (inquiring && hci_cmd(OP_INQUIRY_CANCEL, NULL, 0) < 0) return -1;
            inquiring = 0; search_end();
        }
    }
    if ((r = atomic_exchange(&out_on_req, -1)) >= 0 && r != out.on) {
        out.on = r; out.failures = 0; out.next_page = now;
        int keep = !r && atomic_load(&out_stay) && out.l;
        fprintf(stderr, "a2dp: %s%s\n", r ? "playing on the speaker" : "playing on the Echo", keep ? ", the speaker stays connected" : "");
        if (!r && !keep) { out_stream_reset(); out_disconnect(out.l); }
        btout_route(r);
        speaker_save();
        if (r && !out.addr && !atomic_load(&out_searching)) atomic_store(&out_search_req, 1);   /* none yet: find one */
    }
    if (atomic_exchange(&out_save_req, 0)) speaker_save();
    if (atomic_load(&out_searching)) {
        if (now > search_until) {
            fprintf(stderr, "a2dp: no speaker found\n");
            if (inquiring && hci_cmd(OP_INQUIRY_CANCEL, NULL, 0) < 0) return -1;
            inquiring = 0; search_end();
        } else if (!inquiring && !out.paging && !src_paging && !clock_paging()) {          /* (not beside a source's page) */
            unsigned char p[5] = { 0x33, 0x8b, 0x9e, 4, 0 };    /* general inquiry, 5.12 s, any number of responses */
            if ((st = hci_cmd(OP_INQUIRY, p, 5)) < 0) return -1;
            if (!st) inquiring = 1; else { fprintf(stderr, "a2dp: inquiry refused (0x%02x)\n", st); search_until = 0; }
        }
    }
    if (out.on && out.addr && !out.l && !out.paging && !inquiring && !src_paging && !clock_paging() && now >= out.next_page) {
        unsigned char p[13];
        for (int i = 0; i < 6; i++) p[i] = out.addr >> 8 * i;
        put16(p + 6, 0xcc18); p[8] = out.psrm <= 2 ? out.psrm : 1; p[9] = 0; put16(p + 10, out.clock); p[12] = 1;   /* DM/DH 1-5; role switch ok */
        out.paging = 1;                                 /* before the command: its end may be read with its status (src_upkeep) */
        if ((st = hci_cmd(OP_CREATE_CONN, p, 13)) < 0) return -1;
        if (st) { out.paging = 0; out.next_page = now + 10000; }
    }
    struct link *l = out.l;
    int state = !out.addr ? S_NONE : !out.on ? (out.phase >= O_READY ? S_STANDBY : S_OFF) : out.phase == O_STREAMING ? S_PLAYING : out.phase >= O_READY ? S_READY
              : l || out.paging ? S_CONNECTING : S_AWAY;
    if (atomic_exchange(&out_state, state) != state && notify) notify();
    if (!l || l->dropping) return 0;
    if (!out.on && !atomic_load(&out_stay)) { out_disconnect(l); return 0; }
    if (!l->enc) { if (!l->pend_until) out_fail("link not encrypted"); return 0; }      /* a2dp_upkeep authenticates */
    if (!l->av_sig) {
        if (!out.sig_lcid) { out.sig_lcid = chan_open(l, PSM_AVDTP); out.sig_at = now; }
        else if (now - out.sig_at > 10000) out_fail("no AVDTP");
        return 0;
    }
    if (out.int_at && now >= out.int_at && out.phase == O_IDLE) { out.int_at = 0; out_phase(O_DISCOVER); out_cmd(AV_DISCOVER, NULL, 0); }
    if (out.sig && now - out.sent_at > 5000) { out_fail("no answer"); return 0; }
    if (out.phase == O_MEDIA && now - out.sent_at > 5000) { out_fail("no media channel"); return 0; }
    if (!out.sig && out.phase == O_READY && btout_want()) { out_phase(O_START); out_seid_cmd(AV_START); }
    else if (!out.sig && out.phase == O_STREAMING && !btout_want()) { out_phase(O_SUSPEND); out_seid_cmd(AV_SUSPEND); }
    out_volume_upkeep(now);
    struct chan *mc = out.phase == O_STREAMING ? chan_by(l, out.media) : NULL;
    unsigned char pkt[1024]; size_t n;
    while (mc && l->queued < 2 && (n = btout_packet(pkt, out.mtu))) l2_send(l, mc->rcid, pkt, n);
    return 0;
}

/* ---------------------------------------------------------------- the Echo Wall Clock
 * An Alexa Gadget on Bluetooth Classic that shows the Echo's time and timers (wallclock.c says what goes over the line).
 * How an Echo pairs and keeps it is an Echo Show's HCI log (Fire OS's own stack, 2026-11-21; mpjanofsky/echo-wall-clock's
 * PROTOCOL.md 2 agrees where it says):
 *   - the clock is discoverable while its light pulses orange (its button held ~6 s; red blinks are a low battery,
 *     which also made it refuse channel 4, ignore the time and drop links on the first clock tried);
 *   - pairing: one connection, the Echo pages it, Secure Simple Pairing (Just Works), SDP, encryption, RFCOMM to its
 *     channel 4 in a session of the Echo's, Discover;
 *   - afterwards it calls the Echo now and then (light flashing blue) and after a battery change: it asks for a Serial
 *     Port by SDP, which the Echo does not have (the call only says "here"); the Echo takes the master role, reads the
 *     clock's SDP, authenticates with the key, encrypts and opens channel 4 again, as above;
 *   - an idle paired clock also takes a page from its partner; one partner at a time, whoever paired last.
 * So "Wall clock search" inquires for up to CLK_SEARCH_S for a device with the Alexa Gadget UUID (or Lab126's Echo Wall
 * Clock product id) in its extended inquiry response, the strongest, pages it at once and pairs; then we keep a link:
 * paged while away (backing off: it may be off the wall without batteries), and accepted when it calls.  The pairing is
 * kept in state/bt_clock (address and name) beside the link key in state/bt_keys; the feature switch (setting
 * wall_clock) only connects and lets go.  An authentication the clock refuses means it has paired with something else:
 * it is forgotten.  state/bt-trace present: every L2CAP packet and link event of the clock's in the log. */

#define CLK_SEARCH_S 60
#define CLK_CHANNEL 4                   /* "SPP Port 4 DATA"; channel 2 is its firmware update, never touched */

enum { C_NONE, C_OFF, C_AWAY, C_CONNECTING, C_READY };         /* clk_state for Home Assistant */

static struct {
    uint64_t addr; char name[64]; int on;               /* the clock (state/bt_clock); the feature */
    struct link *l; int lcid, my_lcid;                  /* its link; our CID of the RFCOMM session's channel (0: none), of
                                                           the one we asked for */
    struct rfc rf; int rf_tries, fresh; long long rf_at, l2_at; /* when to open RFCOMM (0: not due); our channel request
                                                           sent; fresh: the next try on an L2CAP channel of its own */
    long long next_page; int paging, failures, pairing, psrm, clock;
    int channel, sdp_lcid, sdp_done; long long sdp_at;  /* its data channel by SDP (CLK_CHANNEL until known); our SDP query */
    unsigned char sdp[2048]; size_t sdpn;
    int sniff, sniff_asked, exit_asked; long long active_at, sniff_at, exit_at;   /* sniff mode; asked in / out, when; traffic */
    uint64_t page_addr;                                 /* whom the page in flight is for (the clock may change meanwhile) */
    uint64_t prev_addr; char prev_name[64];             /* the clock paired before, kept until the new one is */
    int sess_fails, was_ready; long long pair_until;    /* links that came up but never got a clock on the line; pairing's end */
} clk;
static pthread_mutex_t clk_lock = PTHREAD_MUTEX_INITIALIZER;          /* clk.name for other threads */
static atomic_int clk_on_req = -1, clk_search_req = -1, clk_forget_req, clk_searching, clk_state;
static long long clk_search_until;
static struct { uint64_t addr; int rssi, psrm, clock; char name[64]; } clk_cand;

static int is_clock(const struct link *l) { return clk.addr && l->addr == clk.addr; }
static int is_clock_link(const struct link *l) { return clk.l == l; }
static int clock_paging(void) { return clk.paging; }
static int clk_may_pair(uint64_t a) { return clk.addr && a == clk.addr && clk.pairing; }

static const char *clock_path(void)
{
    static char p[256]; const char *d = getenv("HASSMIC_STATE");
    snprintf(p, sizeof p, "%s/bt_clock", d ? d : "/data/local/hassmic/state");
    return p;
}

static void clock_load(void)                    /* address, name */
{
    char l[160]; unsigned long long a; int n = 0; FILE *f = fopen(clock_path(), "r");
    if (!f) return;
    if (fgets(l, sizeof l, f) && sscanf(l, "%llx %n", &a, &n) == 1 && n) {
        l[strcspn(l, "\n")] = 0;
        clk.addr = a; clk.psrm = 1;
        snprintf(clk.name, sizeof clk.name, "%s", l + n);
        log_private("a2dp: wall clock %012llx \"%s\"", a, clk.name);
    }
    fclose(f);
}

static void clock_save(void)
{
    struct statefile s;
    if (!clk.addr) { if (unlink(clock_path()) && errno != ENOENT) fprintf(stderr, "a2dp: cannot remove %s\n", clock_path()); return; }
    if (statefile_open(&s, clock_path(), 0600)) { fprintf(stderr, "a2dp: cannot write %s.tmp\n", clock_path()); return; }
    pthread_mutex_lock(&clk_lock);
    fprintf(s.f, "%012llx %s\n", (unsigned long long)clk.addr, clk.name);
    pthread_mutex_unlock(&clk_lock);
    if (statefile_commit(&s)) fprintf(stderr, "a2dp: cannot write %s\n", clock_path());
}

static void clk_name(const char *name)
{
    pthread_mutex_lock(&clk_lock); snprintf(clk.name, sizeof clk.name, "%s", name); pthread_mutex_unlock(&clk_lock);
}

/* an inquiry response: one of the clock's while a search runs?  Its EIR (PROTOCOL.md 1): the name EchoWallClk..., the
 * 128-bit Alexa Gadget UUID 6088D2B3-983A-4EED-9F94-5AD1256816B7, manufacturer data Lab126 (0x1949) product 0x0842 */
static void clock_found(const unsigned char *r, size_t n, int eir)
{
    static const unsigned char gadget[16] = { 0xb7, 0x16, 0x68, 0x25, 0xd1, 0x5a, 0x94, 0x9f, 0xed, 0x4e, 0x3a, 0x98, 0xb3, 0xd2, 0x88, 0x60 };
    if (!atomic_load(&clk_searching) || n < 14 || !eir) return;
    char name[64] = ""; int match = 0; uint64_t a = addr_of(r); int rssi = (signed char)r[13];
    for (size_t i = 14; i + 1 < n && r[i]; i += 1 + r[i]) {
        size_t len = r[i]; const unsigned char *d = r + i + 2;
        if (i + 1 + len > n || len < 1) break;
        if (r[i + 1] == 0x06 || r[i + 1] == 0x07) for (size_t k = 0; k + 16 <= len - 1; k += 16) match |= !memcmp(d + k, gadget, 16);
        if (r[i + 1] == 0xff && len - 1 >= 4 && d[0] == 0x49 && d[1] == 0x19 && d[2] == 0x42 && d[3] == 0x08) match = 1;
        if ((r[i + 1] == 0x09 || r[i + 1] == 0x08) && len >= 2) {
            size_t k = len - 1 < sizeof name - 1 ? len - 1 : sizeof name - 1;
            memcpy(name, d, k); name[k] = 0;
            for (size_t j = 0; j < k; j++) if ((unsigned char)name[j] < 0x20) name[j] = ' ';
        }
    }
    if (!match || (clk_cand.addr && rssi <= clk_cand.rssi && a != clk_cand.addr)) return;
    if (a != clk_cand.addr) LOGT_PRIVATE(LOG_BLUETOOTH, "a2dp: found wall clock %012llx \"%s\", %d dBm", (unsigned long long)a, name, rssi);
    clk_cand.addr = a; clk_cand.rssi = rssi; clk_cand.psrm = r[6]; clk_cand.clock = u16(r + 11) | 0x8000;
    if (name[0] || !clk_cand.name[0]) snprintf(clk_cand.name, sizeof clk_cand.name, "%s", name);
}

static void clock_search_end(void)
{
    if (!atomic_exchange(&clk_searching, 0)) return;
    if (notify) notify();
}

static void clk_disconnect(void)
{
    if (!clk.l || clk.l->dropping) return;
    unsigned char d[3]; put16(d, clk.l->handle); d[2] = 0x13;      /* remote user terminated connection */
    clk.l->dropping = 1; later(OP_DISCONNECT, d, 3);
}

static void clock_inquiry_done(void)
{
    if (!atomic_load(&clk_searching) || !clk_cand.addr) return;
    if (clk.l && clk.l->addr != clk_cand.addr) clk_disconnect();
    if (clk.addr && clk.addr != clk_cand.addr && !clk.prev_addr) {     /* the old clock: back if this one never pairs */
        clk.prev_addr = clk.addr; pthread_mutex_lock(&clk_lock); snprintf(clk.prev_name, sizeof clk.prev_name, "%s", clk.name); pthread_mutex_unlock(&clk_lock);
    }
    key_forget(clk_cand.addr);                          /* in pairing mode: whatever it had with us is gone */
    clk.addr = clk_cand.addr; clk_name(clk_cand.name[0] ? clk_cand.name : "Wall clock");
    clk.pairing = 1; clk.pair_until = ms() + 120000; clk.failures = clk.sess_fails = 0; clk.next_page = ms(); clk.psrm = clk_cand.psrm; clk.clock = clk_cand.clock;
    log_private("a2dp: pairing with wall clock %012llx \"%s\"", (unsigned long long)clk.addr, clk.name);
    clock_save();
    clock_search_end();
}


static void clk_rf_connect(void);

/* pairing a clock failed: the one paired before back (its key was kept), or none; never a clock without a key */
static void clock_pair_failed(void)
{
    clk.pairing = 0;
    if (clk.l) clk_disconnect();
    clk.addr = clk.prev_addr; clk_name(clk.prev_addr ? clk.prev_name : ""); clk.prev_addr = 0;
    clk.failures = clk.sess_fails = 0; clk.next_page = ms();
    if (clk.addr) log_private("a2dp: back to wall clock %012llx \"%s\"", (unsigned long long)clk.addr, clk.name);
    clock_save();
    if (notify) notify();
}

/* the RFCOMM session's callbacks: rfcomm.c to L2CAP, our channel to wallclock.c */
static void clk_awake(void)                             /* traffic: out of sniff mode for it, back after 5 s quiet */
{
    clk.active_at = ms();
    if (clk.l && (clk.sniff || clk.sniff_asked) && !clk.exit_asked) {
        unsigned char d[2]; put16(d, clk.l->handle); later(OP_EXIT_SNIFF, d, 2); clk.sniff_asked = 0; clk.exit_asked = 1; clk.exit_at = ms();
    }
}
static void clk_rf_out(void *ctx, const unsigned char *p, size_t n)
{
    (void)ctx; struct chan *c;
    clk_awake();
    if (clk.l && clk.lcid && (c = chan_by(clk.l, clk.lcid))) l2_send(clk.l, c->rcid, p, n);
}
static void clk_rf_data(void *ctx, const unsigned char *p, size_t n) { (void)ctx; clk.active_at = ms(); wallclock_rx(p, n, ms()); }
static int clk_send(void *ctx, const void *p, size_t n) { (void)ctx; return rfc_send(&clk.rf, p, n); }
static void clk_rf_state(void *ctx, int up)
{
    (void)ctx;
    if (up) { LOGT(LOG_BLUETOOTH, "a2dp: wall clock: channel %d open\n", clk.channel); clk.rf_tries = 0; wallclock_up(clk_send, NULL, ms()); }
    else {                                              /* refused or closed: again soon, on a fresh session */
        wallclock_down();
        if (clk.l) { clk.fresh = 1; if (!clk.rf_at) clk.rf_at = ms() + 1000; }
    }
}

static void clk_rf_reset(void)
{
    memset(&clk.rf, 0, sizeof clk.rf);
    clk.rf.out = clk_rf_out; clk.rf.data = clk_rf_data; clk.rf.state = clk_rf_state; clk.rf.l2mtu = 672;
    rfc_init(&clk.rf);
}

/* What an Echo Show did (its HCI log, 2026-11-21): pairing: Secure Simple Pairing, SDP of the clock, encryption,
 * RFCOMM to channel 4 in a session of its own.  The clock's call: it takes the master role, answers the clock's SDP
 * search for a Serial Port with no records (the call says only "here I am"), reads the clock's SDP, authenticates with
 * the key, encrypts, the same RFCOMM.  Link supervision 8 s on both; sniff mode (500-656 ms) after 5 s of quiet, left
 * for each message: what keeps a clock's AA batteries going for months */
static void clk_link_up(struct link *l, int paged)
{
    clk.l = l; clk.lcid = clk.my_lcid = 0; clk.rf_tries = 0; clk.l2_at = 0; clk.fresh = 0;
    clk.channel = CLK_CHANNEL; clk.sdp_lcid = 0; clk.sdp_done = 0; clk.sdpn = 0;
    clk.sniff = clk.sniff_asked = clk.exit_asked = 0; clk.active_at = ms(); clk.failures = 0; clk.was_ready = 0;
    clk_rf_reset();
    l->auth_at = paged ? ms() : LLONG_MAX / 2;         /* its call: once its SDP is read (clock_upkeep) */
    l->pend_until = paged ? ms() + 20000 : LLONG_MAX / 2;
    clk.rf_at = ms();                                   /* SDP, then RFCOMM */
    { unsigned char d[4]; put16(d, l->handle); put16(d + 2, 0x3200); later(OP_SUPERVISION, d, 4); }   /* 8 s, the Show's */
}

static void clk_link_gone(void)
{
    if (clk.lcid || wallclock_ready()) wallclock_down();
    clk.l = NULL; clk.lcid = clk.my_lcid = 0; clk.rf_at = 0; clk.l2_at = 0; clk.sdp_lcid = 0;
    clk_rf_reset();
    /* a link that never got a clock on the line (channel refused, no answer: a low battery looks like that) backs off
     * as failed pages do, so a sick clock is not run through the handshake every 15 s */
    if (clk.was_ready) clk.sess_fails = 0; else clk.sess_fails++;
    long long wait = !clk.sess_fails ? 15000 : clk.sess_fails < 3 ? 30000 : clk.sess_fails < 8 ? 120000 : 600000;
    if (clk.next_page < ms() + wait) clk.next_page = ms() + wait;
}

/* an RFCOMM channel opened on the clock's link (ours or its own) */
static void clk_chan_opened(struct link *l, struct chan *c)
{
    if (clk.lcid && clk.lcid != c->lcid) {              /* a second session: one is enough */
        unsigned char d[4]; put16(d, c->rcid); put16(d + 2, c->lcid);
        if (++l->next_id > 255) l->next_id = 1;
        sig_send(l, 0x06, l->next_id, d, 4);
        chan_free(l, c);
        return;
    }
    clk.lcid = c->lcid; clk.l2_at = 0;
    clk.rf.l2mtu = (unsigned)c->rmtu < RX_MTU ? (unsigned)c->rmtu : RX_MTU;
    if (c->lcid == clk.my_lcid) clk_rf_connect();
    else clk.rf_at = ms() + 1000;                       /* its own (none seen so far): its SABM first, then channel 4 in it */
}

static void clk_rf_connect(void) { rfc_connect(&clk.rf, clk.channel ? clk.channel : CLK_CHANNEL, ms()); }

/* our RFCOMM session's L2CAP channel closed, for a fresh one */
static void clk_l2_close(void)
{
    struct chan *c;
    if (clk.l && clk.lcid && (c = chan_by(clk.l, clk.lcid))) {
        unsigned char d[4]; put16(d, c->rcid); put16(d + 2, c->lcid);
        if (++clk.l->next_id > 255) clk.l->next_id = 1;
        sig_send(clk.l, 0x06, clk.l->next_id, d, 4);
        long long at = clk.rf_at;
        chan_free(clk.l, c);
        clk.rf_at = at;
    }
    clk.lcid = 0; clk.l2_at = 0;
    clk_rf_reset();
}

static void clk_chan_closed(struct link *l, struct chan *c)
{
    (void)l;
    if (c->lcid != clk.lcid) return;
    clk.lcid = 0;
    int was = rfc_open(&clk.rf) || clk.rf.dlc;
    clk_rf_reset();
    if (was) clk_rf_state(NULL, 0);
    else if (clk.l && !clk.rf_at) clk.rf_at = ms() + 3000;
}

/* SDP, as the Echo did it every time it connected (Amazon's archived Gadgets docs, "SDP database settings"): the
 * clock's records, the channel of its data service (Generic Networking 0x1201, or the Alexa Gadget UUID) */
static void clk_sdp_ask(struct chan *c, const unsigned char *cont, size_t cn)
{
    unsigned char r[19 + 1 + 16] = { 0x06, 0x00, 0x01, 0, 0, 0x35, 0x03, 0x19, 0x01, 0x00,   /* every record with L2CAP */
                            0x03, 0xf0, 0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff };     /* 1008 bytes a reply, all attributes */
    size_t n = 19;
    if (cn > 16) cn = 16;
    r[n++] = cn; memcpy(r + n, cont, cn); n += cn;
    r[3] = (n - 5) >> 8; r[4] = n - 5;
    l2_send(clk.l, c->rcid, r, n);
}

/* the RFCOMM channel of a record (its 0x0004), 0 none */
static int sdp_rfcomm(const unsigned char *p, size_t n)
{
    unsigned t; size_t len, h;
    while (n) {                                         /* sequences in sequences: an RFCOMM UUID, then a uint8 */
        if (!(h = de(p, n, &t, &len))) return 0;
        if (t == 6 || t == 7) { int c = sdp_rfcomm(p + h, len); if (c) return c; }
        else if (t == 3 && uuid16(p + h, len) == 0x0003 && h + len < n) {
            unsigned t2; size_t l2, h2 = de(p + h + len, n - h - len, &t2, &l2);
            if (h2 && t2 == 1 && l2 == 1) return p[h + len + h2];
        }
        p += h + len; n -= h + len;
    }
    return 0;
}

static void clk_sdp_done(void)
{
    static const unsigned char gadget[16] = { 0x60, 0x88, 0xd2, 0xb3, 0x98, 0x3a, 0x4e, 0xed, 0x9f, 0x94, 0x5a, 0xd1, 0x25, 0x68, 0x16, 0xb7 };
    unsigned t; size_t len, h = de(clk.sdp, clk.sdpn, &t, &len), o; int data = 0, gad = 0;
    for (o = h; h && t == 6 && o < h + len; ) {         /* each record: attribute ID, value, ... */
        unsigned rt; size_t rl, rh = de(clk.sdp + o, h + len - o, &rt, &rl);
        if (!rh || rt != 6) break;
        const unsigned char *r = clk.sdp + o + rh; size_t i = 0; long cls = -1; int isg = 0, ch = 0;
        while (i < rl) {
            unsigned at, vt; size_t al, ah = de(r + i, rl - i, &at, &al), vl, vh;
            if (!ah || at != 1 || al != 2) break;
            unsigned id = r[i + ah] << 8 | r[i + ah + 1];
            i += ah + al;
            if (!(vh = de(r + i, rl - i, &vt, &vl))) break;
            if (id == 0x0001 && vt == 6) {
                for (size_t k = 0; k < vl; ) { unsigned ut; size_t ul, uh = de(r + i + vh + k, vl - k, &ut, &ul); if (!uh) break;
                    if (ut == 3 && ul == 16 && !memcmp(r + i + vh + k + uh, gadget, 16)) isg = 1;
                    else if (ut == 3 && cls < 0) cls = uuid16(r + i + vh + k + uh, ul);
                    k += uh + ul; }
            } else if (id == 0x0004) ch = sdp_rfcomm(r + i + vh, vl);
            i += vh + vl;
        }
        LOGT(LOG_BLUETOOTH, "a2dp: wall clock's SDP: %s%04lx on RFCOMM channel %d\n", isg ? "the Alexa Gadget record, " : "", cls < 0 ? 0 : cls, ch);
        if (cls == 0x1201 && ch) data = ch;
        if (isg && ch) gad = ch;
        o += rh + rl;
    }
    clk.channel = data ? data : gad ? gad : CLK_CHANNEL;
    if (clk.channel < 1 || clk.channel > 30) clk.channel = CLK_CHANNEL;           /* RFCOMM's server channels */
    LOGT(LOG_BLUETOOTH, "a2dp: wall clock: its data on channel %d\n", clk.channel);
}

/* our query over (answered, refused, timed out): its channel closed and forgotten, whatever comes next uses its CID */
static void clk_sdp_close(void)
{
    struct chan *c;
    clk.sdp_done = 1;
    if (clk.l && clk.sdp_lcid && (c = chan_by(clk.l, clk.sdp_lcid))) {
        if (c->cfg_in && c->cfg_out) {
            unsigned char d[4]; put16(d, c->rcid); put16(d + 2, c->lcid);
            if (++clk.l->next_id > 255) clk.l->next_id = 1;
            sig_send(clk.l, 0x06, clk.l->next_id, d, 4);
        }
        clk.sdp_lcid = 0;
        chan_free(clk.l, c);
    }
    clk.sdp_lcid = 0;
}

static void clk_sdp_rx(struct chan *c, const unsigned char *p, size_t n)
{
    if (n < 7 || p[0] != 0x07) { fprintf(stderr, "a2dp: wall clock's SDP answered 0x%02x\n", n ? p[0] : 0); clk_sdp_close(); return; }
    size_t bc = (size_t)(p[5] << 8 | p[6]);
    if (7 + bc + 1 > n) { clk_sdp_close(); return; }
    if (clk.sdpn + bc <= sizeof clk.sdp) { memcpy(clk.sdp + clk.sdpn, p + 7, bc); clk.sdpn += bc; }
    size_t cn = p[7 + bc];
    if (cn && 8 + bc + cn <= n) { clk_sdp_ask(c, p + 8 + bc, cn); return; }
    clk_sdp_done();
    clk_sdp_close();
}

static int clock_upkeep(void)
{
    long long now = ms(); int r, st;
    if ((r = atomic_exchange(&clk_search_req, -1)) >= 0) {
        if (r && !atomic_load(&clk_searching)) {
            atomic_store(&clk_searching, 1); clk_search_until = now + CLK_SEARCH_S * 1000LL; memset(&clk_cand, 0, sizeof clk_cand);
            fprintf(stderr, "a2dp: looking for a wall clock\n");
            if (notify) notify();
        } else if (!r && atomic_load(&clk_searching)) {
            if (inquiring && !atomic_load(&out_searching) && hci_cmd(OP_INQUIRY_CANCEL, NULL, 0) < 0) return -1;
            if (!atomic_load(&out_searching)) inquiring = 0;
            clock_search_end();
        }
    }
    if (atomic_exchange(&clk_forget_req, 0) && clk.addr) {         /* the page's "Forget": unpaired here */
        fprintf(stderr, "a2dp: wall clock %012llx forgotten\n", (unsigned long long)clk.addr);
        clk_disconnect(); key_forget(clk.addr);
        if (clk.prev_addr) { key_forget(clk.prev_addr); clk.prev_addr = 0; }
        clk.addr = 0; clk.pairing = 0; clk.sess_fails = 0; clk_name(""); clock_save();
        if (clk.l) clk_link_gone();
    }
    if (clk.pairing && now > clk.pair_until) { fprintf(stderr, "a2dp: pairing with the wall clock did not finish\n"); clock_pair_failed(); }
    if ((r = atomic_exchange(&clk_on_req, -1)) >= 0 && r != clk.on) {
        clk.on = r; clk.failures = clk.sess_fails = 0; clk.next_page = now;
        if (clk.addr) fprintf(stderr, "a2dp: wall clock %s\n", r ? "on" : "off: letting it go");
        if (!r) { clk.pairing = 0; clk_disconnect(); }
    }
    if (atomic_load(&clk_searching)) {
        if (now > clk_search_until) {
            if (inquiring && !atomic_load(&out_searching) && hci_cmd(OP_INQUIRY_CANCEL, NULL, 0) < 0) return -1;
            if (!atomic_load(&out_searching)) inquiring = 0;
            if (clk_cand.addr) clock_inquiry_done();        /* one answered in the inquiry cut short: taken */
            else fprintf(stderr, "a2dp: no wall clock found\n");
            clock_search_end();
        } else if (!inquiring && !out.paging && !clk.paging && !src_paging) {
            unsigned char p[5] = { 0x33, 0x8b, 0x9e, 4, 0 };    /* general inquiry, 5.12 s, any number of responses */
            inquiring = 1;                                  /* before: hci_cmd handles events while it waits */
            if ((st = hci_cmd(OP_INQUIRY, p, 5)) < 0) return -1;
            if (st) { inquiring = 0; fprintf(stderr, "a2dp: inquiry refused (0x%02x)\n", st); clk_search_until = 0; }
        }
    }
    if (clk.on && clk.addr && !clk.l && !clk.paging && !out.paging && !src_paging && !inquiring && now >= clk.next_page) {
        unsigned char p[13];
        for (int i = 0; i < 6; i++) p[i] = clk.addr >> 8 * i;
        put16(p + 6, 0xcc18); p[8] = clk.psrm <= 2 ? clk.psrm : 1; p[9] = 0; put16(p + 10, clk.clock); p[12] = 1;   /* DM/DH 1-5; role switch ok */
        clk.paging = 1; clk.page_addr = clk.addr;       /* before: the answer may come while hci_cmd waits */
        clk_dump("page", NULL, 0);
        if ((st = hci_cmd(OP_CREATE_CONN, p, 13)) < 0) return -1;
        if (st) { clk.paging = 0; clk.next_page = now + 10000; }
    }
    struct link *l = clk.l;
    int state = !clk.addr ? C_NONE : !clk.on ? C_OFF : wallclock_ready() ? C_READY : l || clk.paging ? C_CONNECTING : C_AWAY;
    if (atomic_exchange(&clk_state, state) != state && notify) notify();
    if (!l || l->dropping) return 0;
    if (!clk.on) { clk_disconnect(); return 0; }
    if (!clk.sdp_done) {                                /* its records first, encrypted or not */
        if (!clk.sdp_lcid && clk.rf_at && now >= clk.rf_at) {
            clk.sdpn = 0; clk.sdp_at = now;
            if (!(clk.sdp_lcid = chan_open(l, PSM_SDP))) clk.sdp_done = 1;
            return 0;
        }
        if (clk.sdp_lcid && !chan_by(l, clk.sdp_lcid)) { clk_sdp_close(); return 0; }        /* refused: channel 4 */
        if (!clk.sdp_lcid || now - clk.sdp_at <= 5000) return 0;
        fprintf(stderr, "a2dp: wall clock: no SDP answer, channel %d\n", CLK_CHANNEL); clk_sdp_close();
    }
    if (!l->enc) {
        if (l->pend_until == LLONG_MAX / 2) { l->auth_at = now; l->pend_until = now + 20000; }   /* its call: security now */
        else if (!l->pend_until) { fprintf(stderr, "a2dp: wall clock: link not encrypted\n"); clk_disconnect(); }
        return 0;
    }
    if (clk.fresh && clk.lcid && clk.rf_at && now >= clk.rf_at) { clk.fresh = 0; clk_l2_close(); }
    if (!clk.lcid && clk.rf_at && now >= clk.rf_at && !clk.l2_at) {
        clk.fresh = 0;
        if (++clk.rf_tries > 6) { fprintf(stderr, "a2dp: wall clock: no channel %d after %d tries\n", CLK_CHANNEL, clk.rf_tries - 1); clk_disconnect(); return 0; }
        clk.rf_at = 0;
        if ((clk.my_lcid = chan_open(l, PSM_RFCOMM))) clk.l2_at = now;
        else clk.rf_at = now + 1000;                    /* no channel free: again (counted) */
    } else if (!clk.lcid && clk.l2_at && now - clk.l2_at > 10000) { clk.l2_at = 0; clk.rf_at = now; }   /* no answer: again */
    if (clk.lcid && !clk.rf.dlc && !clk.rf_at && clk.rf.mux != 1) {     /* a session, no channel: ours (again) */
        if (++clk.rf_tries > 6) { fprintf(stderr, "a2dp: wall clock: no channel %d after %d tries\n", CLK_CHANNEL, clk.rf_tries - 1); clk_disconnect(); return 0; }
        clk_rf_connect();
    }
    if (clk.rf_at && clk.lcid && now >= clk.rf_at) clk.rf_at = 0;
    if (clk.lcid && rfc_tick(&clk.rf, now) < 0) { clk_disconnect(); return 0; }
    if (wallclock_tick(now) < 0) { clk_disconnect(); return 0; }
    if (wallclock_ready()) clk.was_ready = 1;
    if (wallclock_ready() && !clk.sniff && !clk.sniff_asked && now - clk.active_at > 5000) {
        unsigned char d[10]; put16(d, l->handle); put16(d + 2, 0x041a); put16(d + 4, 0x0320); put16(d + 6, 4); put16(d + 8, 1);   /* the Show's */
        later(OP_SNIFF, d, 10); clk.sniff_asked = 1; clk.sniff_at = now;
    }
    /* a refusal (Command Status) brings no Mode Change: asked again after a while, not never */
    if (clk.sniff_asked && !clk.sniff && now - clk.sniff_at > 10000) { clk.sniff_asked = 0; clk.active_at = now; }
    if (clk.exit_asked && now - clk.exit_at > 3000) clk.exit_asked = 0;
    return 0;
}

/* ---------------------------------------------------------------- reconnecting (issue #324)
 * Phones and TV boxes do not call a speaker back after a link loss; they wait for it to page them, and stock Alexa did
 * within seconds.  So every source that opened AVDTP or RFCOMM with us is remembered (state/bt_sources, the most recent
 * first, SRC_MAX), with whether it should be connected now.  It should once it connects; it should not once it left on
 * purpose: it closed its profiles itself (Android's "Disconnect" closes AVDTP and AVRCP and keeps the link a while), or
 * ended the link as its user did (0x13), switching its Bluetooth off (0x15) or short of resources (0x14).  A link that
 * ends any other way (the supervision timeout 0x08 out of range, LMP response timeout 0x22, the Echo's own restart with
 * no event at all) leaves it wanted, and a wanted source that is not connected is paged: SRC_START_MS after the
 * controller is up, SRC_FIRST_MS after the loss, then after 5, 10, 20, 40 s and every minute, after SRC_SLOW_MS of that
 * every 5 min, given up after SRC_GIVE_UP_MS (the next start pages it again).  A link that ends within SRC_STABLE_MS
 * of coming up (at the edge of range, or a device that drops our call back) is no loss of a link that held: its next
 * page comes as a failed one's would, so a link that comes and goes backs off and is given up as a page that finds
 * nobody is.  One page at a time, never beside the speaker's or its search, nor while the pairing window is open or
 * a wake word round listens for the other Echos (ble_quiet: a page has the radio for up to its 5.12 s timeout; one
 * out when the round begins is cancelled), nor during a call (the call's audio, on the radio or on Wi-Fi beside it),
 * nor more than once per SRC_STREAM_MS while music streams either way (unmeasured: what a page costs a stream);
 * phones before other sources.  A source that never had A2DP nor a hands-free connection (a phone refused the
 * hands-free place, lost before it had one) is not paged: there would be nothing to open.  Called back and encrypted, the source gets AVDTP's signalling channel when it
 * had A2DP (it configures the stream, else snk_start does after SNK_INT_MS), and a phone that was a hands-free gateway
 * the hands-free connection, as a car kit makes it (SDP for its channel, RFCOMM, hfp.c hfp_connect).  Setting
 * bluetooth_reconnect (on, as stock). */
#define SRC_MAX 4
#define SRC_START_MS 3000
#define SRC_FIRST_MS 2000
#define SRC_SLOW_MS (10 * 60 * 1000LL)
#define SRC_GIVE_UP_MS (12 * 3600 * 1000LL)
#define SRC_STREAM_MS (5 * 60 * 1000LL)
#define SRC_STABLE_MS 60000             /* a link that lasted this long held: its loss starts the pages anew */
#define CHAN_ASK_MS 10000               /* a channel of ours on a link we paged: the device's answer, surely */
#define SRC_OPEN_MS 1500                /* after encryption: the source opens its own channels first, where it does */
#define SRC_SDP_MS 10000
#define PAGE_MS 15000                   /* a page's Connection Complete: within the page timeout (5.12 s), surely */

static struct src { uint64_t addr; unsigned cod; int want, av, hf, fails; long long next, since; } srcs[SRC_MAX];
static long long src_scale = 1;         /* HASSMIC_RECONNECT_SCALE (tests): every time above and SNK_INT_MS divided by it */
#define SRC_T(ms) ((ms) / src_scale)
static int nsrcs;
static atomic_int reconnect = 1, src_wake_req;
static long long src_paged_at; static int src_cancelled;     /* (src_paging: above out_upkeep) */   /* the page: cancelled for a round */

static int is_phone_cod(unsigned cod) { return (cod >> 8 & 0x1f) == 0x02; }     /* major device class "Phone" */
static struct src *src_of(uint64_t a) { for (int i = 0; i < nsrcs; i++) if (srcs[i].addr == a) return &srcs[i]; return NULL; }
static struct link *link_of(uint64_t a) { for (int i = 0; i < MAX_LINKS; i++) if (links[i].used && links[i].addr == a) return &links[i]; return NULL; }
static int has_chan(const struct link *l, int psm) { for (int i = 0; i < MAX_CHANS; i++) if (l->ch[i].used && l->ch[i].psm == psm) return 1; return 0; }

static const char *sources_path(void)
{
    static char p[256]; const char *d = getenv("HASSMIC_STATE");
    snprintf(p, sizeof p, "%s/bt_sources", d ? d : "/data/local/hassmic/state");
    return p;
}

static void sources_load(void)                  /* one line per source: address class-of-device want a2dp hands-free */
{
    char l[96]; unsigned long long a; unsigned cod; int want, av, hf; FILE *f = fopen(sources_path(), "r");
    if (!f) return;
    while (nsrcs < SRC_MAX && fgets(l, sizeof l, f))
        if (sscanf(l, "%llx %x %d %d %d", &a, &cod, &want, &av, &hf) == 5 && a && !src_of(a))
            srcs[nsrcs++] = (struct src){ .addr = a, .cod = cod, .want = want != 0, .av = av != 0, .hf = hf != 0 };
    fclose(f);
}

static void sources_save(void)
{
    struct statefile s;
    if (statefile_open(&s, sources_path(), 0600)) { fprintf(stderr, "a2dp: cannot write %s.tmp\n", sources_path()); return; }
    for (int i = 0; i < nsrcs; i++)
        fprintf(s.f, "%012llx %06x %d %d %d\n", (unsigned long long)srcs[i].addr, srcs[i].cod, srcs[i].want, srcs[i].av, srcs[i].hf);
    if (statefile_commit(&s)) fprintf(stderr, "a2dp: cannot write %s\n", sources_path());
}

static void src_forget(uint64_t a)
{
    struct src *s = src_of(a);
    if (!s) return;
    memmove(s, s + 1, (size_t)(srcs + nsrcs - s - 1) * sizeof *s); nsrcs--;
    if (src_paging == a) src_paging = 0;            /* (its Connection Complete finds no source: nothing done) */
    sources_save();
}

/* the device opened AVDTP's signalling channel (av), RFCOMM, or its service level connection came up (hf): remembered
 * first, wanted.  The file is written only when that changes something.  Not on a link we are ending: what was on its
 * way when "Disconnect phones" came still arrives until the Disconnection Complete, and would have it called back */
static void src_seen(struct link *l, int av, int hf)
{
    if (l->dropping || is_speaker(l) || is_clock(l) || !key_for(l->addr)) return;
    l->had = 1;
    struct src *s = src_of(l->addr), t = s ? *s : (struct src){ .addr = l->addr };
    int changed = s != srcs || !t.want || (av && !t.av) || (hf && !t.hf) || (l->cod && l->cod != t.cod);
    if (s) { memmove(s, s + 1, (size_t)(srcs + nsrcs - s - 1) * sizeof *s); nsrcs--; }
    if (nsrcs == SRC_MAX) nsrcs--;                  /* the oldest goes */
    memmove(srcs + 1, srcs, (size_t)nsrcs * sizeof *srcs); nsrcs++;
    t.want = 1; t.av |= av; t.hf |= hf; t.next = 0;     /* (fails and since: src_gone judges by how long it held) */
    if (l->cod) t.cod = l->cod;
    srcs[0] = t;
    if (changed) sources_save();
}

static void src_left(struct src *s, const char *how)
{
    if (!s->want) return;
    s->want = 0; s->next = 0;
    LOGT(LOG_BLUETOOTH, "a2dp: %012llx left (%s): not called back\n", (unsigned long long)s->addr, how);
    sources_save();
}

/* a page that found nobody (or a call back that never got encrypted): the next one later */
static void src_failed(struct src *s, long long now)
{
    s->fails++;
    long long d = s->fails >= 5 ? 60000 : 5000LL << (s->fails - 1);
    if (now - s->since > SRC_T(SRC_SLOW_MS)) d = 300000;
    s->next = now + SRC_T(d);
    if (s->fails == 1) LOGT(LOG_BLUETOOTH, "a2dp: %012llx not reachable: trying again\n", (unsigned long long)s->addr);
}

/* the device closed a channel itself: with neither AVDTP's signalling nor RFCOMM left it disconnected its profiles,
 * its user's choice (the link may stay a while) */
static void src_closed(struct link *l, int psm)
{
    struct src *s;
    if ((psm != PSM_AVDTP && psm != PSM_RFCOMM) || l->av_sig || has_chan(l, PSM_RFCOMM) || is_speaker(l) || !(s = src_of(l->addr))) return;
    src_left(s, "closed its profiles");
}

/* its link ended: left on purpose, lost, or a call back of ours that went nowhere */
static void src_gone(struct link *l, int reason)
{
    struct src *s = src_of(l->addr); long long now = ms();
    if (!s || is_speaker(l)) return;
    if (reason == 0x13 || reason == 0x14 || reason == 0x15) { src_left(s, reason == 0x15 ? "switched off" : "disconnected"); return; }
    if (!s->want) return;                           /* it had closed its profiles */
    if (l->paged && !l->had) { src_failed(s, now); return; }      /* (never got as far as a profile: no tight loop) */
    /* one of our call backs that came and went: backs off, given up in time.  Only ours: a link the device made
     * itself is a new episode (since and fails may be an old one's, given up hours ago) */
    if (l->paged && s->since && now - l->up_at < SRC_T(SRC_STABLE_MS)) {
        src_failed(s, now);
        LOGT(LOG_BLUETOOTH, "a2dp: %012llx lost again (0x%02x) after %lld s: called back later\n", (unsigned long long)s->addr, reason, (now - l->up_at) / 1000);
        return;
    }
    s->since = now; s->fails = 0; s->next = now + SRC_T(SRC_FIRST_MS);
    fprintf(stderr, "a2dp: %012llx lost (0x%02x): calling it back\n", (unsigned long long)s->addr, reason);
}

/* every wanted source that is not connected: paged after `after` ms (the controller's start, the setting on) */
static void src_wake(long long after)
{
    long long now = ms();
    for (int i = 0; i < nsrcs; i++) if (srcs[i].want) { srcs[i].next = now + SRC_T(after); srcs[i].since = now; srcs[i].fails = 0; }
}

/* timers of a call back under way (a2dp_busy: the controller's thread looks every 500 ms); the next page is
 * a2dp_wake_in's, which may be minutes away */
static int src_due(void)
{
    if (src_paging || snk.l) return 1;
    for (int i = 0; i < MAX_LINKS; i++) if (links[i].used && (links[i].open_at || links[i].snk_at || links[i].sdp_at)) return 1;
    return 0;
}

int a2dp_wake_in(void)
{
    long long now = ms(), w = -1;
    if (atomic_load(&reconnect)) for (int i = 0; i < nsrcs; i++) if (srcs[i].want && srcs[i].next) {
        long long d = srcs[i].next - now;
        if (a2dp_streaming() && src_paged_at && src_paged_at + SRC_T(SRC_STREAM_MS) - now > d) d = src_paged_at + SRC_T(SRC_STREAM_MS) - now;
        if (d <= 0) d = 2000;                       /* due, but held (another page, a call, no link free; a round's end
                                                       wakes the thread by itself): looked at again */
        if (w < 0 || d < w) w = d;
    }
    if (atomic_load(&src_wake_req)) w = 0;
    return w < 0 ? -1 : w > 3600000 ? 3600000 : (int)w;
}

/* a phone's hands-free gateway channel known (sdp_client_rx): RFCOMM, if hfp.c takes a connection to it now */
static void hf_rfcomm_open(struct link *l)
{
    if (!hfp_listed() || has_chan(l, PSM_RFCOMM) || !hfp_may_connect(l->addr, l->cod)) return;
    if (!chan_open(l, PSM_RFCOMM)) fprintf(stderr, "a2dp: %012llx: no room for RFCOMM\n", (unsigned long long)l->addr);
}

static void link_drop(struct link *l, int reason)
{
    if (l->dropping) return;
    unsigned char d[3]; put16(d, l->handle); d[2] = reason;
    l->dropping = 1; later(OP_DISCONNECT, d, 3);
}

/* a2dp_leave: the sources' links ended, and those being called back no longer (one whose page is out: its Connection
 * Complete ends it).  The speaker we play to stays */
static void src_leave(void)
{
    int n = 0;
    for (int i = 0; i < nsrcs; i++) src_left(&srcs[i], "disconnected here");
    for (int i = 0; i < MAX_LINKS; i++) if (links[i].used && !is_speaker(&links[i]) && !is_clock(&links[i])) { link_drop(&links[i], 0x13); n++; }
    fprintf(stderr, "a2dp: Disconnect phones: %d connected, none called back\n", n);
}

static int src_upkeep(long long now)
{
    if (atomic_exchange(&src_wake_req, 0)) src_wake(1000);
    if (atomic_exchange(&leave_req, 0)) src_leave();
    for (int i = 0; i < MAX_LINKS; i++) {           /* sources called back: their channels */
        struct link *l = &links[i]; struct src *s;
        if (!l->used || !l->paged || l->dropping) continue;
        if (l->open_at && now >= l->open_at) {
            l->open_at = 0;
            if ((s = src_of(l->addr)) && s->av && !l->av_sig && !has_chan(l, PSM_AVDTP)) {
                if (chan_open(l, PSM_AVDTP)) l->snk_at = now + SRC_T(SNK_INT_MS);
            }
            /* (not when the device opened RFCOMM itself; its own SDP query to us is no reason not to ask) */
            if (s && s->hf && hfp_listed() && !has_chan(l, PSM_RFCOMM) && !l->sdp_lcid && hfp_may_connect(l->addr, l->cod)) {
                l->sdp_n = 0;
                if ((l->sdp_lcid = chan_open(l, PSM_SDP))) l->sdp_at = now + SRC_T(SRC_SDP_MS);
            }
        }
        if (l->snk_at && now >= l->snk_at) { l->snk_at = 0; if (l->av_sig && !av.l) snk_start(l); }
        if (l->sdp_at && now >= l->sdp_at) {
            struct chan *c = chan_by(l, l->sdp_lcid);
            fprintf(stderr, "a2dp: %012llx: no answer to our SDP query\n", (unsigned long long)l->addr);
            if (c && c->ours && c->psm == PSM_SDP) chan_close(l, c);
            l->sdp_at = 0; l->sdp_lcid = 0;
        }
        /* a channel of ours the device never answered (one closed meanwhile waits for that answer to go): its slot
         * back.  An answer after this finds nothing and is let be */
        for (int k = 0; k < MAX_CHANS; k++) {
            struct chan *c = &l->ch[k];
            /* (not the stream's media channel: av waits for it, and a2dp's own rules end that) */
            if (c->used && c->ours && c->out_id && now - c->out_at > CHAN_ASK_MS && !(c->psm == PSM_AVDTP && l->av_sig && !c->drop)) { chan_unmark(l, c); memset(c, 0, sizeof *c); }
        }
    }
    if (snk.l && snk.sig && now - snk.sent_at > 5000) snk_fail("no answer");
    if (src_paging && now - src_paged_at > PAGE_MS) {   /* its Connection Complete never came: as a page that failed */
        struct src *s = src_of(src_paging);
        src_paging = 0;
        if (s && !link_of(s->addr)) src_failed(s, now);
    }
    /* a wake word round began while a page is out: the radio is the round's (the page's own end, Connection Complete
     * with "unknown connection" 0x02, is no failure: src_cancelled) */
    if (src_paging && !src_cancelled && ble_quiet_left() > 0) {
        unsigned char a[6]; int st;
        for (int i = 0; i < 6; i++) a[i] = src_paging >> 8 * i;
        src_cancelled = 1;                              /* before the command, as src_paging below */
        if ((st = hci_cmd(OP_CREATE_CONN_CANCEL, a, 6)) < 0) return -1;
        if (st) src_cancelled = 0;                      /* (it had ended already: its Connection Complete says how) */
    }
    if (!atomic_load(&reconnect) || src_paging || out.paging || clk.paging || inquiring || atomic_load(&out_searching) || atomic_load(&clk_searching) || atomic_load(&pairing_on) || ble_quiet_left() > 0) return 0;
    if (call_claimed() != CALL_NOBODY) return 0;
    int room = 0;
    for (int i = 0; i < MAX_LINKS; i++) room += !links[i].used;
    if (out.on && out.addr && !out.l) room--;      /* the speaker's place */
    if (clk.on && clk.addr && !clk.l) room--;      /* the wall clock's */
    if (room < 1 || (a2dp_streaming() && src_paged_at && now - src_paged_at < SRC_T(SRC_STREAM_MS))) return 0;
    struct src *best = NULL;
    for (int i = 0; i < nsrcs; i++) {
        struct src *s = &srcs[i];
        if (!s->want || !s->next || now < s->next) continue;
        if (!s->av && !s->hf) { s->next = 0; continue; }    /* nothing to open on it */
        if (link_of(s->addr) || !key_for(s->addr)) { s->next = 0; continue; }     /* it called us itself; forgotten */
        if (now - s->since > SRC_T(SRC_GIVE_UP_MS)) { s->next = 0; fprintf(stderr, "a2dp: %012llx not reachable for hours: no longer called\n", (unsigned long long)s->addr); continue; }
        if (!best || (is_phone_cod(s->cod) && !is_phone_cod(best->cod))) best = s;   /* (in order: the most recent first) */
    }
    if (!best) return 0;
    unsigned char p[13]; int st;
    for (int i = 0; i < 6; i++) p[i] = best->addr >> 8 * i;
    put16(p + 6, 0xcc18); p[8] = 1; p[9] = 0; put16(p + 10, 0); p[12] = 1;      /* DM/DH 1-5; page scan R1; role switch ok */
    /* Known as out before the command goes: hci_cmd handles what arrives while it waits for the status, and a thread
     * that had no processor for a moment reads the page's end together with it.  Set after, that end was missed and
     * nothing was paged for PAGE_MS.  Those events may also move srcs: by its address from here on */
    uint64_t a = best->addr;
    src_paging = a; src_cancelled = 0; src_paged_at = now;
    if ((st = hci_cmd(OP_CREATE_CONN, p, 13)) < 0) return -1;
    if (!st) LOGT(LOG_BLUETOOTH, "a2dp: calling %012llx back\n", (unsigned long long)a);
    else { src_paging = 0; if ((best = src_of(a)) && !link_of(a)) src_failed(best, now); }    /* (refused as its own connection came up) */
    return 0;
}

/* "Connected to <name>" like stock Alexa, once the device has opened AVDTP (a speaker connection, not just an ACL link)
 * and its name is in.  Phones ask for AVDTP a second or two after connecting; the name takes some 100 ms.  A Pixel
 * "disconnecting" in its Bluetooth settings closes AVDTP and AVRCP but keeps the ACL link up: the announcement follows
 * AVDTP (chan_closed), not the link. */
static void maybe_tell(struct link *l)
{
    if (l->told || !l->av_sig || !l->named) return;
    l->told = 1;
    core_bt_device(l->name, 1);
}

static void chan_opened(struct link *l, struct chan *c)
{
    if (c->psm == PSM_RFCOMM && is_clock(l)) { if (l == clk.l) clk_chan_opened(l, c); return; }     /* the Echo Wall Clock's */
    if (c->psm == PSM_SDP && l == clk.l && c->lcid == clk.sdp_lcid) { clk_sdp_ask(c, NULL, 0); return; }
    if (c->psm == PSM_SDP) { if (c->ours && c->lcid == l->sdp_lcid) sdp_ask(l, c, NULL, 0); return; }     /* (reconnecting) */
    if (c->psm == PSM_RFCOMM) {
        src_seen(l, 0, 0);
        /* ours: a phone called back, connected for calls as a car kit does; one hfp.c does not take now is closed */
        if (c->ours) { if (hfp_connect((int)(l - links), l->addr, l->cod, l->rf_chan)) chan_close(l, c); }
        else hfp_rfcomm_up((int)(l - links), l->addr, l->cod);
        return;
    }
    if (c->psm == PSM_AVCTP && !l->avctp) { l->avctp = c->lcid; l->vol_label = -1; atomic_fetch_add(&avrcp_links, 1);
                                            LOGT(LOG_BLUETOOTH, "a2dp: %012llx: remote control\n", (unsigned long long)l->addr); }
    if (c->psm != PSM_AVDTP) return;
    if (!l->av_sig) {
        l->av_sig = c->lcid;
        if (is_speaker(l)) out.int_at = ms() + (c->lcid == out.sig_lcid ? 0 : 1500);  /* it opened it: let it configure */
        else src_seen(l, 1, 0);
        if (!l->avctp) l->avctp_at = ms() + 2000;
        maybe_tell(l);
        return;
    }
    if (is_speaker(l)) { if (l == out.l && out.phase == O_MEDIA && !out.media) out_media_open(l, c); return; }
    if (av.l == l && av.state == ST_OPEN && !av.media) av.media = c->lcid;
}

static void chan_closed(struct link *l, struct chan *c)
{
    if (c->psm == PSM_RFCOMM && is_clock(l)) { if (l == clk.l) clk_chan_closed(l, c); return; }
    if (c->psm == PSM_RFCOMM) { hfp_rfcomm_down((int)(l - links)); return; }
    if (c->psm == PSM_SDP && l == clk.l && c->lcid == clk.sdp_lcid) { clk.sdp_lcid = 0; clk.sdp_done = 1; return; }
    if (c->lcid == l->avctp) {
        l->avctp = 0; atomic_fetch_sub(&avrcp_links, 1);
        if (l == out.l && out.absvol != A_UNKNOWN) { out.absvol = A_UNKNOWN; btout_absvol(0, 0); }
    }
    if (c->lcid == l->av_sig) {
        l->av_sig = 0; if (av.l == l) av_reset();
        if (snk.l == l) snk_reset();
        if (l == out.l) { out_stream_reset(); out.sig_lcid = 0; out.int_at = 0; }
        if (l->told) { l->told = 0; core_bt_device(l->name, 0); }  /* phones drop the profile, not always the link */
    }
    else if (l == out.l && c->lcid == out.media) { out_stream_reset(); out.int_at = ms() + 2000; }
    else if (av.l == l && c->lcid == av.media) { av.media = 0; if (av.state >= ST_OPEN) { av.state = ST_CONFIGURED; set_streaming(0); } }
}

static void l2_rx(struct link *l, const unsigned char *p, size_t n)
{
    int cid = u16(p + 2); struct chan *c;
    if (is_clock_link(l)) clk_dump("<<", p, n);
    p += 4; n -= 4;
    if (cid == 0x0001) { sig_rx(l, p, n); return; }
    if (!(c = chan_by(l, cid)) || !c->cfg_in || !c->cfg_out) return;
    if (c->psm == PSM_SDP && l == clk.l && c->lcid == clk.sdp_lcid) clk_sdp_rx(c, p, n);
    else if (c->psm == PSM_RFCOMM && is_clock(l)) { if (l == clk.l && cid == clk.lcid) { clk.active_at = ms(); rfc_rx(&clk.rf, p, n, ms()); } }
    else if (c->psm == PSM_SDP) { if (c->ours) sdp_client_rx(l, c, p, n); else sdp_rx(l, c, p, n); }
    else if (c->psm == PSM_RFCOMM) hfp_rfcomm_rx((int)(l - links), p, n);
    else if (cid == l->av_sig) { if (is_speaker(l)) out_rx(l, p, n); else av_rx(l, p, n); }
    else if (cid == l->avctp) avrcp_rx(l, p, n);
    else if (av.l == l && cid == av.media) media_rx(p, n);
}

/* ---------------------------------------------------------------- hooks for ble.c */

static void link_gone(struct link *l)
{
    for (int i = 0; i < MAX_CHANS; i++) if (l->ch[i].used) chan_free(l, &l->ch[i]);
    if (av.l == l) av_reset();
    if (snk.l == l) snk_reset();
    if (out.l == l) out_link_gone();
    if (clk.l == l) clk_link_gone();
    for (struct frag **p = &fhead; *p; ) {
        struct frag *f = *p;
        if (f->handle == l->handle) { *p = f->next; free(f); } else p = &f->next;
    }
    ftail = &fhead; while (*ftail) ftail = &(*ftail)->next;
    credits += l->unacked;
    memset(l, 0, sizeof *l);
}

int a2dp_acl(const unsigned char *p, size_t n)
{
    if (n < 4) return 0;
    struct link *l = link_by(u16(p) & 0x0fff); unsigned pb = p[1] >> 4 & 3; size_t len = u16(p + 2);
    if (!l) return 0;
    if (len > n - 4) return 1;
    p += 4;
    if (pb != 1) { if (len < 4) return 1; l->rxwant = 4 + u16(p); l->rxlen = 0; }
    else if (!l->rxwant) return 1;
    if (l->rxlen + len > sizeof l->rx) { l->rxwant = 0; return 1; }
    memcpy(l->rx + l->rxlen, p, len); l->rxlen += len;
    if (l->rxlen >= l->rxwant) { l->rxwant = 0; l2_rx(l, l->rx, l->rxlen); }
    return 1;
}

int a2dp_completed(unsigned handle, unsigned n)
{
    struct link *l = link_by(handle);
    if (!l) return 0;
    credits += n; if (credits > (int)acl_num) credits = acl_num;
    l->unacked -= n; if (l->unacked < 0) l->unacked = 0;
    acl_flush();
    return 1;
}

int a2dp_event(const unsigned char *e, size_t n)
{
    if (n < 2) return 0;
    const unsigned char *q = e + 2; size_t qn = n - 2; struct link *l;
    int pairing = atomic_load(&pairing_on);
    if (clk.addr && clk_trace > 0) {                    /* the clock's link events, for the trace */
        static const unsigned char codes[] = { EV_CONN_COMPLETE, EV_DISCONNECT, EV_AUTH_COMPLETE, EV_ENC_CHANGE, 0x12, 0x14, EV_LINK_KEY_REQUEST, EV_IO_CAP_REQUEST, 0x1b };
        if (memchr(codes, e[0], sizeof codes)) { char w[8]; snprintf(w, sizeof w, "ev %02x", e[0]); clk_dump(w, q, qn); }
    }
    switch (e[0]) {
    case EV_INQUIRY_COMPLETE: out_inquiry_done(); clock_inquiry_done(); return 1;
    case EV_INQUIRY_RSSI: case EV_INQUIRY_EXT:              /* one response each: count, address, ... */
        if (qn >= 15 && q[0]) { clock_found(q + 1, qn - 1, e[0] == EV_INQUIRY_EXT); out_found(q + 1, qn - 1, e[0] == EV_INQUIRY_EXT); }
        return 1;
    case EV_CONN_REQUEST:                                   /* address, class of device, link type */
        if (qn < 10) return 1;
        {   uint64_t a = addr_of(q); int free_slot = 0;
            if (clk.addr == a) clk_dump("calls", q, qn);
            if (q[9] == 0 || q[9] == 2) {                       /* SCO / eSCO: a phone's call audio (hfp.c), CVSD */
                int codec = hfp_sco_request(a, q[9] == 2);
                if (codec) {                                    /* (scoaudio.c knows what this model's chip takes) */
                    unsigned char s[64]; int n; unsigned op = sco_accept_params(codec, q[9] == 2, s, &n);
                    if (later_addr(op, q, s, n)) hfp_sco_unanswered();     /* (its end is then no link of ours) */
                } else { unsigned char why = 0x0d; later_addr(OP_REJECT_SYNC, q, &why, 1); }
                return 1;
            }
            for (int i = 0; i < MAX_LINKS; i++) free_slot |= !links[i].used;
            if (q[9] == 1 && free_slot && (pairing || key_for(a)) && !(clk.addr == a && !clk.on) && !(clk.prev_addr && clk.prev_addr == a)) {
                unsigned char role = clk.addr == a ? 0x00 : 0x01;   /* the clock's call: master, as the Echo Show takes it */
                later_addr(OP_ACCEPT, q, &role, 1);
                unsigned k = req_cod_n++ % 4;
                req_cod[k].addr = a; req_cod[k].cod = q[6] | q[7] << 8 | q[8] << 16; req_cod[k].at = ms();
            }
            else {
                unsigned char why = q[9] != 1 || !free_slot ? 0x0d : 0x0f;        /* limited resources / unacceptable address */
                fprintf(stderr, "a2dp: connection from %012llx refused\n", (unsigned long long)a);
                later_addr(OP_REJECT, q, &why, 1);
            }
        }
        return 1;
    case EV_CONN_COMPLETE: {                                /* status, handle, address, link type, encryption */
        if (qn < 11) return 1;
        int paged = 0;
        unsigned req_class = 0;                         /* the request's class of device, whatever became of it */
        for (int k = 0; k < 4; k++) if (req_cod[k].addr == addr_of(q + 3)) {
            if (ms() - req_cod[k].at < REQ_COD_MS) req_class = req_cod[k].cod;
            req_cod[k].addr = 0;
        }
        int ours = 0;                                   /* a source we paged ("reconnecting") */
        if (src_paging && addr_of(q + 3) == src_paging) {
            struct src *s = src_of(src_paging);
            src_paging = 0;
            if (q[0]) {                                     /* page timeout (0x04) mostly: away, or off */
                if (s && !link_of(s->addr)) {
                    /* cancelled for a round: again after it.  By its status: a page that had ended by itself as the
                     * cancel went out (src_cancelled is set by then) is a failed one like any other */
                    if (src_cancelled && q[0] == 0x02) s->next = ms() + SRC_T(1000);
                    else src_failed(s, ms());
                }
                return 1;
            }
            ours = !req_class && s;                         /* (its own connection at that moment came as a request) */
        }
        if (out.addr && addr_of(q + 3) == out.addr && out.paging) {
            out.paging = 0; paged = !req_class;             /* (its own connection, as ours above: it may secure the link) */
            if (q[0]) {                                     /* page timeout (0x04) mostly: off, or out of reach */
                if (!out.failures++) fprintf(stderr, "a2dp: speaker %012llx not reachable (0x%02x)\n", (unsigned long long)out.addr, q[0]);
                out.next_page = ms() + (out.failures < 6 ? 10000 : 60000);
                if (out.pairing && out.failures >= 3) { out.pairing = 0; fprintf(stderr, "a2dp: pairing with the speaker failed\n"); }
                return 1;
            }
        }
        if (clk.paging && addr_of(q + 3) == clk.page_addr) {
            clk.paging = 0; paged = !req_class;             /* (its own call at that moment came as a request) */
            if (q[0]) {                                     /* away, no batteries, or paired with something else */
                if (!clk.failures++) fprintf(stderr, "a2dp: wall clock %012llx not reachable (0x%02x)\n", (unsigned long long)clk.addr, q[0]);
                clk.next_page = ms() + (clk.pairing ? 2000 : clk.failures < 4 ? 30000 : clk.failures < 12 ? 60000 : 300000);
                if (clk.pairing && clk.failures >= 5) { fprintf(stderr, "a2dp: pairing with the wall clock failed\n"); clock_pair_failed(); }
                return 1;
            }
        }
        if (q[0] || q[9] != 1) return 1;
        for (int i = 0; i < MAX_LINKS; i++) if (!links[i].used) {
            l = &links[i]; memset(l, 0, sizeof *l);
            l->used = 1; l->handle = u16(q + 1) & 0x0fff; l->addr = addr_of(q + 3); l->enc = q[10];
            l->cod = req_class; l->up_at = ms();
            if (ours) {                                     /* we secure it, then open what it had (src_upkeep) */
                struct src *s = src_of(l->addr);
                l->paged = 1; l->cod = s->cod; l->auth_at = ms(); l->pend_until = ms() + 20000;
                if (l->enc) { l->opened = 1; l->open_at = ms() + SRC_T(SRC_OPEN_MS); }
            }
            LOGT(LOG_BLUETOOTH, "a2dp: %012llx connected%s\n", (unsigned long long)l->addr, ours ? ": called back" : "");
            { unsigned char r[4] = { 0x01, 0, 0, 0 }; later_addr(OP_REMOTE_NAME, q + 3, r, 4); }   /* page scan R1, clock offset unknown */
            if (is_speaker(l)) out_link_up(l, paged);
            else if (is_clock(l) && clk.on) clk_link_up(l, paged);
            else if (paged && clk.page_addr == l->addr) {   /* our page, but the clock was forgotten or switched off meanwhile */
                link_drop(l, 0x13);
            }
            /* let go (src_leave) while our page was out */
            if (ours && !src_of(l->addr)->want) { l->pend_until = 0; link_drop(l, 0x13); }
            return 1;
        }
        { unsigned char d[3]; put16(d, u16(q + 1)); d[2] = 0x14; later(OP_DISCONNECT, d, 3); }  /* no room after all */
        return 1; }
    case EV_SYNC_COMPLETE:                                  /* status, handle, address, link type, ... */
        if (qn >= 9) hfp_sco_up(q[0], u16(q + 1) & 0x0fff, addr_of(q + 3), qn >= 17 ? q[16] : 2);   /* (air mode at 16) */
        return 1;
    case EV_SYNC_CHANGED: return 1;
    case EV_DISCONNECT:
        if (qn >= 4 && !q[0] && !link_by(u16(q + 1) & 0x0fff) && hfp_sco_down(u16(q + 1) & 0x0fff)) return 1;
        if (qn < 4 || q[0] || !(l = link_by(u16(q + 1) & 0x0fff))) return 0;
        LOGT(LOG_BLUETOOTH, "a2dp: %012llx disconnected (0x%02x)\n", (unsigned long long)l->addr, q[3]);
        src_gone(l, q[3]);
        link_gone(l);
        return 1;
    case EV_REMOTE_NAME: {                                  /* status, address, name (UTF-8, NUL padded to 248) */
        if (qn < 7) return 1;
        uint64_t a = addr_of(q + 1); l = NULL;
        for (int i = 0; i < MAX_LINKS; i++) if (links[i].used && links[i].addr == a) l = &links[i];
        if (!l) return 0;                                   /* not ours (ble.c never asks, but let it see) */
        size_t nl = 0, max = qn - 7 < sizeof l->name - 1 ? qn - 7 : sizeof l->name - 1;
        if (!q[0]) while (nl < max && q[7 + nl]) nl++;
        if (nl == max && 7 + nl < qn) while (nl && (q[7 + nl] & 0xc0) == 0x80) nl--;      /* cut: not inside a UTF-8 character */
        memcpy(l->name, q + 7, nl); l->name[nl] = 0;
        for (size_t i = 0; i < nl; i++) if ((unsigned char)l->name[i] < 0x20) l->name[i] = ' ';
        if (is_speaker(l) && nl && strcmp(out.name, l->name)) { out_name(l->name); atomic_store(&out_save_req, 1); if (notify) notify(); }
        if (q[0]) fprintf(stderr, "a2dp: %012llx: no name (0x%02x)\n", (unsigned long long)a, q[0]);
        else LOGT_PRIVATE(LOG_BLUETOOTH, "a2dp: %012llx is \"%s\"", (unsigned long long)a, l->name);
        l->named = 1;
        maybe_tell(l);
        return 1; }
    case EV_LINK_KEY_REQUEST: {
        if (qn < 6) return 1;
        struct key *k = key_for(addr_of(q));
        if (k) later_addr(OP_LINK_KEY_REPLY, q, k->k, 16); else later_addr(OP_LINK_KEY_NEG, q, NULL, 0);
        return 1; }
    case EV_LINK_KEY_NOTIFY: {                              /* address, key, type */
        if (qn < 23) return 1;
        uint64_t a = addr_of(q); struct key *k = key_for(a);
        if (!k) { if (nkeys == MAX_KEYS) key_forget(keys[0].addr); k = &keys[nkeys++]; }
        k->addr = a; memcpy(k->k, q + 6, 16); k->type = q[22];
        keys_save();
        fprintf(stderr, "a2dp: paired with %012llx (key type %u)\n", (unsigned long long)a, q[22]);
        if (out.addr && a == out.addr) out.pairing = 0;
        else if (clk.addr && a == clk.addr) {
            if (clk.pairing) fprintf(stderr, "a2dp: paired with the wall clock\n");
            clk.pairing = 0;
            if (clk.prev_addr && clk.prev_addr != a) { key_forget(clk.prev_addr); clk.prev_addr = 0; }   /* one clock at a time */
        }
        else if (pairing) set_pairing(0);                   /* like the stock speaker: one device per "pair" */
        return 1; }
    case EV_IO_CAP_REQUEST:
        if (qn < 6) return 1;
        if (pairing || out_may_pair(addr_of(q)) || clk_may_pair(addr_of(q))) { unsigned char io[3] = { 0x03, 0x00, 0x04 }; later_addr(OP_IO_CAP_REPLY, q, io, 3); }   /* NoInputNoOutput, no OOB, general bonding */
        else { unsigned char why = 0x18; later_addr(OP_IO_CAP_NEG, q, &why, 1);              /* pairing not allowed */
               fprintf(stderr, "a2dp: %012llx wants to pair, pairing is off\n", (unsigned long long)addr_of(q)); }
        return 1;
    case EV_USER_CONFIRM:
        if (qn < 6) return 1;
        later_addr(pairing || out_may_pair(addr_of(q)) || clk_may_pair(addr_of(q)) ? OP_CONFIRM_REPLY : OP_CONFIRM_NEG, q, NULL, 0);
        return 1;
    case EV_PIN_REQUEST:
        if (qn < 6) return 1;
        if (pairing || out_may_pair(addr_of(q)) || clk_may_pair(addr_of(q))) { unsigned char pin[17] = { 4, '0', '0', '0', '0' }; later_addr(OP_PIN_REPLY, q, pin, 17); }
        else later_addr(OP_PIN_NEG, q, NULL, 0);
        return 1;
    case EV_IO_CAP_RESPONSE: return 1;
    case EV_SSP_COMPLETE:
        if (qn >= 7 && q[0]) fprintf(stderr, "a2dp: pairing with %012llx failed (0x%02x)\n", (unsigned long long)addr_of(q + 1), q[0]);
        return 1;
    case EV_AUTH_COMPLETE:                                  /* status, handle */
        if (qn < 3 || !(l = link_by(u16(q + 1) & 0x0fff))) return 0;
        if (q[0]) {
            fprintf(stderr, "a2dp: %012llx: authentication failed (0x%02x)\n", (unsigned long long)l->addr, q[0]);
            if (q[0] == 0x06 || (q[0] == 0x05 && (is_speaker(l) || is_clock(l)))) key_forget(l->addr);   /* key missing: the device
                                                                forgot us (BlueZ says 0x05); our speaker pairs afresh next time */
            if ((q[0] == 0x05 || q[0] == 0x06) && is_clock(l) && !clk.pairing) {   /* the clock paired with another Echo */
                fprintf(stderr, "a2dp: the wall clock no longer knows this Echo: forgotten\n");
                clk_disconnect(); clk.addr = 0; clk_name(""); clock_save(); clk_link_gone();
                atomic_store(&clk_state, C_NONE);
                if (notify) notify();
            }
            pending_resolve(l, 0);
        } else if (!l->enc) { unsigned char d[3]; put16(d, l->handle); d[2] = 1; later(OP_ENCRYPT, d, 3); }
        else pending_resolve(l, 1);
        return 1;
    case EV_ENC_CHANGE:                                     /* status, handle, on */
        if (qn < 4 || !(l = link_by(u16(q + 1) & 0x0fff))) return 0;
        l->enc = !q[0] && q[3];
        if (l->enc && l->paged && !l->opened) { l->opened = 1; l->open_at = ms() + SRC_T(SRC_OPEN_MS); }
        if (q[0] || l->enc) pending_resolve(l, l->enc);
        return 1;
    case EV_KEY_REFRESH:
        return qn >= 3 && link_by(u16(q + 1) & 0x0fff);
    case EV_MODE_CHANGE:                                    /* status, handle, mode (0 active, 2 sniff), interval */
        if (qn < 4 || !(l = link_by(u16(q + 1) & 0x0fff))) return 0;
        if (l == clk.l && !q[0]) { clk.sniff = q[3] == 2; clk.exit_asked = 0; if (!clk.sniff) clk.sniff_asked = 0; }
        else if (l == clk.l) clk.sniff_asked = clk.exit_asked = 0;
        return 1;
    }
    return 0;
}

int a2dp_upkeep(void)
{
    avrcp_upkeep();
    if (hfp_upkeep() < 0 || class_eir() < 0) return -1;
    if (out_upkeep() < 0) return -1;
    if (src_upkeep(ms()) < 0) return -1;
    if (clock_upkeep() < 0) return -1;
    for (int i = 0; i < npend; i++) {
        int st = hci_cmd(pend[i].op, pend[i].p, pend[i].n);
        if (st < 0) { npend = 0; return -1; }
        /* a chip that refuses Enhanced Accept outright sends no Synchronous Connection Complete: hfp.c's fallback */
        if (st && pend[i].op == 0x043e) { fprintf(stderr, "a2dp: Enhanced Accept refused (0x%02x)\n", st); hfp_sco_up(st, 0, addr_of(pend[i].p), 3); }
    }
    npend = 0;
    int r = atomic_exchange(&pair_req, -1);
    if (r >= 0) set_pairing(r);
    if (pair_until && ms() > pair_until) set_pairing(0);
    for (int i = 0; i < MAX_LINKS; i++) {
        struct link *l = &links[i];
        if (!l->used || !l->pend_until) continue;
        if (ms() > l->pend_until) { fprintf(stderr, "a2dp: %012llx: link never encrypted\n", (unsigned long long)l->addr); pending_resolve(l, 0); continue; }
        if (l->auth_sent || ms() < l->auth_at) continue;
        unsigned char d[2]; put16(d, l->handle); l->auth_sent = 1;
        if (hci_cmd(OP_AUTH, d, 2) < 0) return -1;        /* refused (the phone is at it): its result comes anyway */
    }
    int mode = atomic_load(&pairing_on) ? 3 : nkeys ? 2 : 0;
    if (mode != scan_mode) {
        unsigned char m = mode;
        int st = hci_cmd(OP_SCAN_ENABLE, &m, 1);
        if (st < 0) return -1;
        if (!st) scan_mode = mode;
        else { fprintf(stderr, "a2dp: scan mode refused (0x%02x)\n", st); scan_mode = mode; }
    }
    return 0;
}

/* the keep-awake tone alone does not count: the proxy's scan may cost it packets, and it would keep scanning off for good */
int a2dp_streaming(void) { return atomic_load(&streaming) || (atomic_load(&out_live) && !btout_idle()); }

int a2dp_busy(void)
{
    int b = pair_until != 0 || npend > 0 || atomic_load(&out_searching) || out.paging || (out.on && out.addr) || out.l || src_due()
            || atomic_load(&clk_searching) || clk.paging || (clk.on && clk.addr) || clk.l;
    for (int i = 0; i < MAX_LINKS; i++) b |= links[i].used && (links[i].pend_until || links[i].avctp_at);
    return b || hfp_busy() || hfp_listed() != hf_shown;
}

void a2dp_lost(void)
{
    hfp_lost();
    for (int i = 0; i < MAX_LINKS; i++) if (links[i].used) link_gone(&links[i]);
    for (struct frag *f = fhead, *n; f; f = n) { n = f->next; free(f); }
    fhead = NULL; ftail = &fhead; npend = 0; scan_mode = -1;
    out.paging = 0; inquiring = 0; src_paging = 0; clk.paging = 0; snk_reset();
}

/* Class of device and extended inquiry response, as the phone call feature has it now (hf_shown: what was sent, -1
 * nothing yet).  Audio + rendering, loudspeaker; telephony too with calls.  The EIR names the Echo and the A2DP sink
 * (and Hands-Free) UUIDs, so phones show what it is before they connect */
static int class_eir(void)
{
    static char shown[233];                         /* controller thread; hf_shown is reset on setup */
    char name[249];
    web_bluetooth_name(name, sizeof name);
    size_t nl = strlen(name);
    if (nl > 232) {
        nl = 232;
        while (((unsigned char)name[nl] & 0xc0) == 0x80) nl--;
        name[nl] = 0;
    }
    int hf = hfp_listed();
    if (hf == hf_shown && !strcmp(name, shown)) return 0;
    if (hf_shown < 0 || strcmp(name, shown)) {
        unsigned char local[248] = {0};
        memcpy(local, name, nl);
        if (hci_cmd(OP_LOCAL_NAME, local, sizeof local) < 0) return -1;
    }
    unsigned char cod[3] = { 0x14, 0x04, 0x24 | (hf ? 0x40 : 0) }, b[241];
    if (hci_cmd(OP_CLASS, cod, 3) < 0) return -1;
    memset(b, 0, sizeof b); b[1] = nl + 1; b[2] = 0x09; memcpy(b + 3, name, nl);
    { unsigned char *u = b + 3 + nl; u[0] = hf ? 5 : 3; u[1] = 0x03; u[2] = 0x0b; u[3] = 0x11; if (hf) { u[4] = 0x1e; u[5] = 0x11; } }
    b[0] = 0;                                               /* FEC not required */
    if (hci_cmd(OP_EIR, b, 241) < 0) return -1;
    memcpy(shown, name, nl + 1);
    hf_shown = hf;
    return 0;
}

int a2dp_setup(void)
{
    a2dp_lost();
    if (hci_cmd(OP_READ_BUFFER, NULL, 0) == 0) { const unsigned char *r = hci_ret(); acl_len = u16(r); acl_num = u16(r + 3); }
    if (acl_len < 27) acl_len = 27;
    if (acl_len > 1021) acl_len = 1021;
    if (!acl_num) acl_num = 1;
    credits = acl_num;
    { unsigned char one = 1, two = 2, pol[2] = { 0x05, 0x00 };   /* link policy: role switch, sniff */
      if (hci_cmd(OP_SSP_MODE, &one, 1) < 0 || hci_cmd(OP_INQUIRY_MODE, &two, 1) < 0 ||
          hci_cmd(OP_LINK_POLICY, pol, 2) < 0) return -1; }
    hf_shown = -1;
    if (class_eir() < 0 || sco_chip_setup() < 0) return -1;
    src_wake(SRC_START_MS);                             /* the sources the Echo had: a restart, a controller reset */
    char name[249]; web_bluetooth_name(name, sizeof name);
    log_private("a2dp: ready as \"%s\", ACL %u x %u", name, acl_num, acl_len);      /* (the owner's note, bluetooth_note_name) */
    return 0;
}

/* ---------------------------------------------------------------- for hfp.c (hci.h) */

void a2dp_rfcomm_send(int link, const void *frame, size_t n)
{
    if (link < 0 || link >= MAX_LINKS || !links[link].used) return;
    struct link *l = &links[link];
    for (int i = 0; i < MAX_CHANS; i++)
        if (l->ch[i].used && l->ch[i].psm == PSM_RFCOMM && l->ch[i].cfg_in && l->ch[i].cfg_out) { l2_send(l, l->ch[i].rcid, frame, n); return; }
}
void a2dp_later(unsigned op, const void *par, unsigned n) { later(op, par, n); }
unsigned a2dp_link_handle(int link) { return link >= 0 && link < MAX_LINKS && links[link].used ? (unsigned)links[link].handle : 0; }
const char *a2dp_link_name(int link) { return link >= 0 && link < MAX_LINKS && links[link].used ? links[link].name : ""; }
unsigned a2dp_link_cod(int link) { return link >= 0 && link < MAX_LINKS && links[link].used ? links[link].cod : 0; }
void a2dp_source_hf(int link) { if (link >= 0 && link < MAX_LINKS && links[link].used) src_seen(&links[link], 0, 1); }
void a2dp_rfcomm_close(int link)
{
    if (link < 0 || link >= MAX_LINKS || !links[link].used) return;
    for (int i = 0; i < MAX_CHANS; i++) if (links[link].ch[i].used && links[link].ch[i].psm == PSM_RFCOMM && links[link].ch[i].ours) chan_close(&links[link], &links[link].ch[i]);
}

/* ---------------------------------------------------------------- API */

void a2dp_pair(int on) { atomic_store(&pair_req, on != 0); hci_poke(); }
void a2dp_leave(void) { atomic_store(&leave_req, 1); hci_poke(); }
void a2dp_name_changed(void) { hci_poke(); }            /* a2dp_upkeep's class_eir compares the name */
int a2dp_reconnect(int set)
{
    if (set >= 0 && atomic_exchange(&reconnect, set != 0) != (set != 0)) {
        if (set) atomic_store(&src_wake_req, 1);    /* on again: the wanted ones paged from now */
        hci_poke();
    }
    return atomic_load(&reconnect);
}
void a2dp_volume_changed(int percent) { atomic_store(&echo_volume, percent); atomic_store(&vol_dirty, 1); hci_poke(); }
void a2dp_speaker_volume(int percent) { if (atomic_exchange(&out_volume, percent) != percent) hci_poke(); }

int a2dp_button(int resume)
{
    if (!atomic_load(&avrcp_links)) return 0;
    long long t = atomic_load(&button_paused_at);
    int paused = t && ms() - t < 30 * 60 * 1000LL;          /* by the button, and the device has not started since */
    if (!resume) {                                          /* while it streams: pause, or play if we just paused it (a
                                                               device may stream silence for a while after pausing) */
        if (!atomic_load(&streaming) || atomic_load(&yielded)) return 0;
        atomic_store(&button_paused_at, paused ? 0 : ms()); atomic_store(&key_req, paused ? KEY_PLAY : KEY_PAUSE); hci_poke();
        return 1;
    }
    if (!paused) return 0;
    atomic_store(&button_paused_at, 0); atomic_store(&key_req, KEY_PLAY); hci_poke();
    return 1;
}

/* the action button pressed twice (+1) or three times (-1): the streaming device skips; 1 = sent */
int a2dp_skip(int dir)
{
    if (!atomic_load(&avrcp_links) || !atomic_load(&streaming) || atomic_load(&yielded)) return 0;
    atomic_store(&key_req, dir > 0 ? KEY_FORWARD : KEY_BACKWARD); hci_poke();
    return 1;
}

void a2dp_pause(void)
{
    if (!atomic_load(&streaming)) return;
    atomic_store(&button_paused_at, 0);
    if (atomic_load(&avrcp_links)) { atomic_store(&key_req, KEY_PAUSE); hci_poke(); return; }
    if (!atomic_exchange(&yielded, 1)) LOGT(LOG_MUSIC, "a2dp: no remote control: silent while the other source plays\n");
}

/* "<wake word>, stop": pause as the button does (the button resumes it); without AVRCP, play nothing until the
 * device starts again */
int a2dp_stop(void)
{
    if (!atomic_load(&streaming) || atomic_load(&yielded)) return 0;
    if (atomic_load(&avrcp_links)) { atomic_store(&button_paused_at, ms()); atomic_store(&key_req, KEY_PAUSE); hci_poke(); }
    else atomic_store(&yielded, 1);
    LOGT(LOG_MUSIC, "a2dp: told to stop: %s\n", atomic_load(&avrcp_links) ? "paused" : "no remote control, silent");
    return 1;
}

void a2dp_unyield(void) { if (atomic_exchange(&yielded, 0)) LOGT(LOG_MUSIC, "a2dp: audible again\n"); }

static const struct music_source source = { "bluetooth", a2dp_pause, a2dp_stop, a2dp_button, a2dp_skip, a2dp_volume_changed, a2dp_unyield };
void a2dp_music_join(void) { if (music_src < 0) music_src = music_register(&source); }

void a2dp_out_search(int on) { atomic_store(&out_search_req, on != 0); hci_poke(); }
int  a2dp_out_searching(void) { return atomic_load(&out_searching); }
void a2dp_out_enable(int on) { atomic_store(&out_enabled, on != 0); atomic_store(&out_on_req, on != 0); hci_poke(); }
int  a2dp_out_enabled(void) { return atomic_load(&out_enabled); }
int  a2dp_out_stay(int set) { if (set >= 0) { atomic_store(&out_stay, set != 0); hci_poke(); } return atomic_load(&out_stay); }

int a2dp_out_delay(int set)
{
    if (set >= 0) { atomic_store(&out_delay, set > 2000 ? 2000 : set); atomic_store(&out_save_req, 1); hci_poke(); }
    return atomic_load(&out_delay);
}

void a2dp_out_status(char *buf, unsigned n)
{
    static const char *const words[] = { "None", "Off", "Not reachable", "Connecting", "Connected", "Playing", "Standing by" };
    int st = atomic_load(&out_state);
    if (atomic_load(&out_searching)) { snprintf(buf, n, "Searching..."); return; }
    if (st == S_NONE) { snprintf(buf, n, "%s", words[st]); return; }
    pthread_mutex_lock(&out_lock); snprintf(buf, n, "%s: %s", out.name[0] ? out.name : "Speaker", words[st]); pthread_mutex_unlock(&out_lock);
}
int  a2dp_pairing(void) { return atomic_load(&pairing_on); }

void a2dp_start(void (*changed)(void))
{
    if (changed) notify = changed;
    if (started || !ble_present()) return;
    started = 1;
    pthread_mutex_lock(&core_lock); atomic_store(&echo_volume, core_volume()); pthread_mutex_unlock(&core_lock);
    keys_load();
    { const char *e = getenv("HASSMIC_RECONNECT_SCALE"); if (e && atoll(e) > 0) src_scale = atoll(e); }
    sources_load();
    speaker_load();
    clock_load(); clk_rf_reset(); wallclock_poke(hci_poke); clk_dump(NULL, NULL, 0);   /* reads whether to trace */
    btout_start();
    for (int i = 0; i < a2dp_ncodecs && nseps < (int)(sizeof seps / sizeof *seps); i++) if (a2dp_codecs[i].usable()) seps[nseps++] = i;
    { char names[80] = ""; for (int i = 0; i < nseps; i++) snprintf(names + strlen(names), sizeof names - strlen(names), "%s%s", i ? ", " : "", a2dp_codecs[seps[i]].name);
      fprintf(stderr, "a2dp: codecs %s\n", names); }
    pthread_t t; pthread_create(&t, NULL, player, NULL); pthread_detach(t);
    pthread_create(&t, NULL, volume_thread, NULL); pthread_detach(t);
    ble_start(NULL);
}

void a2dp_clock_search(int on) { atomic_store(&clk_search_req, on != 0); hci_poke(); }
int  a2dp_clock_searching(void) { return atomic_load(&clk_searching); }
void a2dp_clock_enable(int on) { atomic_store(&clk_on_req, on != 0); hci_poke(); }

void a2dp_clock_status(char *buf, unsigned n)
{
    static const char *const words[] = { "None", "Off", "Not reachable", "Connecting", "Connected" };
    int st = atomic_load(&clk_state);
    if (atomic_load(&clk_searching)) { snprintf(buf, n, "Searching..."); return; }
    if (st == C_NONE) { snprintf(buf, n, "%s", words[st]); return; }
    pthread_mutex_lock(&clk_lock); snprintf(buf, n, "%s: %s", clk.name[0] ? clk.name : "Wall clock", words[st]); pthread_mutex_unlock(&clk_lock);
}
void a2dp_clock_forget(void) { atomic_store(&clk_forget_req, 1); hci_poke(); }
int  a2dp_clock_paired(void) { return atomic_load(&clk_state) != C_NONE; }
