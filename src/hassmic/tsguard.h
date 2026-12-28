/* AudioTrack's timestamp checked against the slots (issue #408), for audio_android.c t_queued_us.
 *
 * A reading's `d` is the timestamp's queue less the slots': (written - presented) - (written - consumed) = consumed -
 * presented, what AudioTrack took from the slots and has not presented yet, its buffer and the HAL's.  While the slots
 * are being taken at the rate, the output presents at the rate too, so d stays where it is; it moves for real only
 * while they are not (AudioTrack run dry: down by its buffer; a pause long enough for standby and the wake after it:
 * up ~110 ms on checkers) or by at most AudioTrack's buffer when the output stops for a moment and AudioTrack fills
 * up (a route moved to a Bluetooth speaker, guessed).  Only cronos and athena are known to give good timestamps;
 * checkers', crown's and cupcake's may not be, and on a crown (2026.12.08, its player on the normal mixer then) one
 * stream's ran away: right at its first reading (256 ms), then 0.6 s more within a second, in steps about as long as
 * the time since the one before (the position held, the time moving on), 36 s within six minutes, while the slots
 * held 120 ms.  Sendspin took the music for late and dropped it every few seconds, and the 10 s mean, 1466 ms, learnt
 * as the next stream's guess, put that one 1.2 s off.
 *
 * So a reading from a fresh timestamp is held to:
 *  - its d against the d of fresh readings TS_SPAN_MIN_US..TS_SPAN_US before it, where the slots were taken for at
 *    least TS_TAKEN of that time: moved by more than TS_STEP_US, the timestamp is wrong (a stall that real fills only
 *    AudioTrack's buffer, ~96-137 ms on checkers, then the slots stop being taken);
 *  - its d against the stream's anchor (its first reading, TS_FIRST_MIN_US..TS_FIRST_MAX_US): more than TS_BAND_US
 *    away, wrong (a slow drift the step misses).
 * A wrong one ends the timestamp for the stream (sticky: one change of timing, never back and forth): from then on
 * the slots plus `ref` (tsg_steady: the stream's mean where it agrees with the anchor, else the last clean stream's
 * mean where the anchor is that plus its wake, else the anchor).  A stream's mean over TS_WINDOW_US after the anchor
 * is the next stream's guess (behind_us, waking_us); a refusal after it takes it back (TSG_UNLEARNT).  An output or
 * device that changes under the stream (tsg_rebase) starts the judging anew from the next reading.  Where a model's
 * timestamps are trusted (`watch`) nothing is refused: the same is judged and said, the timing is the timestamp's
 * as before the guard.  Readings
 * from a timestamp not new since the last (extrapolated) are not judged: an underrun stops the position for real.
 * Where the slots were not taken for TS_GAP_US (an underrun, a pause, standby), the readings before are forgotten and
 * the step judges none for TS_SETTLE_US: AudioTrack fills up and the output wakes meanwhile.
 * Pure: tests/unit/tsguard_test.c. */
#ifndef TSGUARD_H
#define TSGUARD_H

#include <string.h>

#define TS_FIRST_MIN_US  (-100000LL)    /* consumed counts per slot, presented per frame */
#define TS_FIRST_MAX_US  2000000LL      /* nothing holds 2 s behind the slots */
#define TS_STEP_US       250000LL
#define TS_SPAN_MIN_US   500000LL
#define TS_SPAN_US       2000000LL
#define TS_TAKEN         0.8
#define TS_BAND_US       500000LL
#define TS_WINDOW_US     10000000LL
#define TS_EVERY_US      100000LL       /* fresh readings kept for the step: one per 100 ms */
#define TS_RING          24             /* > TS_SPAN_US / TS_EVERY_US */
#define TS_GAP_US        300000LL       /* the normal mixer may take 96 ms at once */
#define TS_SETTLE_US     1000000LL
#define TS_NEAR_US       100000LL       /* figures this close agree (the normal mixer's 96 ms pieces, the sawtooth) */

enum {                                  /* tsg_reading's events, for the log and the guess */
    TSG_ANCHOR = 1,                     /* the stream's first believable reading */
    TSG_FIRST_REFUSED = 2,              /* a reading before it not believable (once a stream) */
    TSG_REFUSED = 4,                    /* the timestamp wrong: the slots plus `ref` from now on (`why`, `by`) */
    TSG_LEARNT = 8,                     /* the window's mean, clean: `mean` */
    TSG_NOT_LEARNT = 16,                /* the window ended by a refusal */
    TSG_UNLEARNT = 32,                  /* refused after the mean was learnt: the guess it set taken back */
};

struct tsg_sample { long long t, d, c; };

struct tsguard {
    int watch;                          /* 1: judged and said, never refused (the model's timestamps trusted) */
    int have_prior;                     /* the last clean stream's mean and wake (us): tsg_steady */
    long long prior, prior_wake;
    int have, refused, said, learning, learnt, refused_first, taken_seen, rebased;
    long long anchor, ref, from, mean;  /* us; from: the anchor's time */
    long long first_refused_at;         /* when a reading before the anchor was first refused (0: none) */
    const char *why; long long by;      /* the refusal: what, by how much (us) */
    double sum; long n;                 /* the readings in the window */
    struct tsg_sample ring[TS_RING]; int rh, rn;
    long long last_taken, taken_at, settle_until;   /* the slots last taken: how much, when; no step judged before */
};

static inline void tsg_reset(struct tsguard *g, int watch, int have_prior, long long prior, long long prior_wake)
{
    memset(g, 0, sizeof *g);
    g->watch = watch; g->have_prior = have_prior; g->prior = prior; g->prior_wake = prior_wake;
}

static inline long long tsg_abs(long long v) { return v < 0 ? -v : v; }

/* what a refused stream is timed by: its mean where it agrees with its first reading (a drift pulls the mean away),
 * else the last clean stream's mean where the first reading is that plus that stream's wake (the output woke from
 * standby: the first reading high by it, ~110 ms on checkers), else the first reading */
static inline long long tsg_steady(const struct tsguard *g)
{
    if (g->learnt && tsg_abs(g->mean - g->anchor) <= TS_NEAR_US) return g->mean;
    if (g->have_prior && tsg_abs(g->anchor - g->prior - g->prior_wake) <= TS_NEAR_US) return g->prior;
    return g->anchor;
}

/* a wrong reading: refused for good, or (watch) said once */
static inline int tsg_wrong(struct tsguard *g, const char *why, long long by, int *ev)
{
    if (g->watch) {
        if (!g->said) { g->said = 1; g->why = why; g->by = by; *ev |= TSG_REFUSED; }
        return 1;
    }
    g->refused = 1; g->why = why; g->by = by; *ev |= TSG_REFUSED;
    g->ref = tsg_steady(g);
    if (g->learning) { g->learning = 0; *ev |= TSG_NOT_LEARNT; }
    if (g->learnt) *ev |= TSG_UNLEARNT;
    return 0;
}

/* The output or the device changed under the stream (a Bluetooth speaker): what AudioTrack holds may change for real.
 * Judged anew from the next fresh reading, as at a start; until then `ref`.  Not learnt (two routes in one mean); the
 * last stream's mean is another route's.  1: its window ended here.  Nothing where refused already or watching */
static inline int tsg_rebase(struct tsguard *g, long long now)
{
    if (g->watch || g->refused || !g->have) return 0;
    int ended = g->learning;
    g->have = 0; g->rebased = 1; g->learning = 0; g->have_prior = 0;
    g->rn = 0; g->settle_until = now + TS_SETTLE_US;
    return ended;
}

/* now: us, any monotonic clock.  d: the reading's queue behind the slots (us).  fresh: from a timestamp new since the
 * reading before.  taken: what the player took from the slots since its start (us of audio).  1: believed */
static inline int tsg_reading(struct tsguard *g, long long now, long long d, int fresh, long long taken, int *ev)
{
    *ev = 0;
    if (g->refused) return 0;
    if (!g->taken_seen || taken != g->last_taken) {
        if (g->taken_seen && now - g->taken_at > TS_GAP_US) { g->rn = 0; g->settle_until = now + TS_SETTLE_US; }
        g->last_taken = taken; g->taken_at = now; g->taken_seen = 1;
    }
    if (!g->have) {
        if (!fresh) return 0;
        if (d < TS_FIRST_MIN_US || d > TS_FIRST_MAX_US) {
            if (!g->refused_first) { g->refused_first = 1; g->first_refused_at = now; *ev |= TSG_FIRST_REFUSED; }
            if (!g->watch) return 0;
        }
        g->have = 1; g->anchor = d; g->from = now;
        if (!g->rebased) { g->learning = 1; g->ref = d; }
        else if (!g->learnt) g->ref = d;
        *ev |= TSG_ANCHOR;
    }
    if (fresh) {
        if (d - g->anchor > TS_BAND_US || g->anchor - d > TS_BAND_US) {
            if (!tsg_wrong(g, "from its first", d - g->anchor, ev)) return 0;
        } else {
            while (g->rn && now - g->ring[g->rh].t > TS_SPAN_US) { g->rh = (g->rh + 1) % TS_RING; g->rn--; }
            if (g->rn && now >= g->settle_until) {
                const struct tsg_sample *o = &g->ring[g->rh];
                long long span = now - o->t;
                if (span >= TS_SPAN_MIN_US && (double)(taken - o->c) >= TS_TAKEN * (double)span &&
                    (d - o->d > TS_STEP_US || o->d - d > TS_STEP_US) && !tsg_wrong(g, "within", d - o->d, ev))
                    return 0;
            }
        }
        while (g->rn && now - g->ring[g->rh].t > TS_SPAN_US) { g->rh = (g->rh + 1) % TS_RING; g->rn--; }
        if (now >= g->settle_until && (!g->rn || now - g->ring[(g->rh + g->rn - 1) % TS_RING].t >= TS_EVERY_US)) {
            if (g->rn == TS_RING) { g->rh = (g->rh + 1) % TS_RING; g->rn--; }
            g->ring[(g->rh + g->rn) % TS_RING] = (struct tsg_sample){ now, d, taken }; g->rn++;
        }
    }
    if (g->learning) {
        g->sum += (double)d; g->n++;
        if (now - g->from > TS_WINDOW_US) {
            g->learning = 0; g->learnt = 1;
            g->mean = (long long)(g->sum / g->n + (g->sum >= 0 ? 0.5 : -0.5));
            g->ref = g->mean; *ev |= TSG_LEARNT;
        }
    }
    return 1;
}

#endif
