/* A pause after the wake word, shortened: see pausemove.h. */
#include "pausemove.h"
#include <math.h>
#include <string.h>

void pausemove_start(struct pausemove *p, uint64_t at, uint64_t look,
                     int (*conf_of)(void *arg, uint64_t from, uint64_t to),
                     void (*out)(void *arg, const int16_t *pcm, size_t n), void *arg)
{
    p->state = PAUSEMOVE_ON;
    p->at = p->in = at;
    int64_t end = look > at ? (int64_t)(look - at) : 0;                   /* the word's end as found, from at */
    p->look_f = (end > PAUSEMOVE_BACK ? end - PAUSEMOVE_BACK : 0) / PAUSEMOVE_FRAME;
    p->begin_f = (end + PAUSEMOVE_LOOK) / PAUSEMOVE_FRAME;
    p->run = -1;
    p->span_f = (end + PAUSEMOVE_SPAN) / PAUSEMOVE_FRAME;
    p->fd = p->fn = 0;
    p->n = 0;
    p->found = p->voiced = 0;
    p->acc = 1;                             /* owed one: at a speed just over 1x the first frame goes */
    p->dropping = 0;
    p->removed = 0;
    p->conf_of = conf_of; p->out = out; p->arg = arg;
}

void pausemove_extend(struct pausemove *p, uint64_t to)
{
    if (p->state != PAUSEMOVE_ON || to <= p->at) return;
    int64_t f = (int64_t)(to - p->at) / PAUSEMOVE_FRAME;
    if (f > p->span_f) p->span_f = f;
}

static int conf_at(const struct pausemove *p, int64_t f)
{
    if (f < 0 || f >= p->fn) return 100;    /* before the replay (the word's side) or not heard yet: voice */
    return p->conf[f % PAUSEMOVE_RING];
}

/* how near voice is: the most confident frame from BEHIND before f to AHEAD after it, weighed down over EASE beyond */
static int envelope(const struct pausemove *p, int64_t f)
{
    int e = 0;
    for (int k = -(PAUSEMOVE_BEHIND + PAUSEMOVE_EASE); k <= PAUSEMOVE_AHEAD + PAUSEMOVE_EASE; k++) {
        int c = conf_at(p, f + k), past = k < 0 ? -k - PAUSEMOVE_BEHIND : k - PAUSEMOVE_AHEAD;
        if (past > 0) c = c * (PAUSEMOVE_EASE + 1 - past) / (PAUSEMOVE_EASE + 1);
        if (c > e) e = c;
    }
    return e;
}

/* frame fd (buf's first) goes out: as it is, or joined on to what went before after frames left out */
static void emit(struct pausemove *p, size_t len)
{
    if (p->dropping) {
        size_t k = len < PAUSEMOVE_FADE ? len : PAUSEMOVE_FADE;
        for (size_t i = 0; i < k; i++) {    /* equal gain (raised cosine): never louder than either side, where both
                                             * carry the same (hum, an offset) as where they do not (the room's noise:
                                             * 3 dB less for 2.5 ms) */
            double w = 0.5 - 0.5 * cos((i + 0.5) / PAUSEMOVE_FADE * 3.141592653589793);
            double v = p->buf[i] * w + p->cont[i] * (1 - w);
            p->buf[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrint(v));
        }
        p->dropping = 0;
    }
    p->out(p->arg, p->buf, len);
}

static void advance(struct pausemove *p)
{
    memmove(p->buf, p->buf + PAUSEMOVE_FRAME, (p->n - PAUSEMOVE_FRAME) * sizeof p->buf[0]);
    p->n -= PAUSEMOVE_FRAME; p->fd++;
}

static void done(struct pausemove *p)       /* the rest as it was: what is held, then everything as it comes */
{
    if (p->n) emit(p, p->n);
    p->n = 0;
    p->state = PAUSEMOVE_DONE;
}

static void decide(struct pausemove *p)
{
    int64_t f = p->fd;
    int keep = 1, e = 100;
    if (f >= p->look_f) {
        if (f >= p->span_f) { done(p); return; }
        if (conf_at(p, f) >= PAUSEMOVE_SURE) {
            if (++p->voiced >= PAUSEMOVE_ONSET) {
                if (p->found) { done(p); return; }  /* the command: shortening ends with it, its own pauses are its own */
                p->run = -1;                        /* voice: whatever quiet comes next begins anew */
            }
        } else {
            p->voiced = 0;
            if (p->run < 0) p->run = f;
        }
        /* no pause begun in time: nothing to do (a run under way may still have begun in time) */
        if (!p->found && f >= p->begin_f && (p->run < 0 || p->run >= p->begin_f)) { done(p); return; }
        e = envelope(p, f);
        if (e < PAUSEMOVE_SURE && p->run >= 0 && p->run < p->begin_f) {
            p->found = 1;
            double q = (double)e / PAUSEMOVE_SURE;
            p->acc += q * q;
            if (p->acc >= 1) p->acc -= 1; else keep = 0;
        } else p->acc = 1;                  /* at 1x: the next frame faster goes all the same */
    }
#ifdef PAUSEMOVE_TRACE
    PAUSEMOVE_TRACE(p, f, keep, e);
#endif
    if (keep) emit(p, PAUSEMOVE_FRAME);
    else {
        if (!p->dropping) memcpy(p->cont, p->buf, sizeof p->cont);
        p->dropping = 1;
        p->removed += PAUSEMOVE_FRAME;
    }
    advance(p);
}

void pausemove_flush(struct pausemove *p)
{
    if (p->state == PAUSEMOVE_ON) done(p);
}

void pausemove_put(struct pausemove *p, const int16_t *pcm, size_t n)
{
    while (n && p->state == PAUSEMOVE_ON) {
        size_t k = PAUSEMOVE_BUF - p->n;    /* room: deciding frees it, FAR frames and the one coming are held */
        if (k > n) k = n;
        memcpy(p->buf + p->n, pcm, k * sizeof *pcm);
        p->n += k; p->in += k; pcm += k; n -= k;
        for (;;) {
            uint64_t from = p->at + (uint64_t)p->fn * PAUSEMOVE_FRAME;
            if (from + PAUSEMOVE_FRAME > p->in) break;
            int c = p->conf_of(p->arg, from, from + PAUSEMOVE_FRAME);
            c = c == PAUSEMOVE_OWN ? 100 : c < 0 ? 0 : c > 100 ? 100 : c;    /* our sound: voice (pausemove.h) */
            p->conf[p->fn % PAUSEMOVE_RING] = (uint8_t)c;
            p->fn++;
        }
        /* a frame goes once FAR frames after it are known (or before look_f: nothing to know) */
        while (p->state == PAUSEMOVE_ON && p->fd < p->fn && (p->fd < p->look_f || p->fd + PAUSEMOVE_FAR < p->fn))
            decide(p);
    }
    if (n && p->out) p->out(p->arg, pcm, n);
}
