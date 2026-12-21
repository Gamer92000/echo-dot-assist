/* tsguard.h (issue #408): AudioTrack's timestamp checked against the slots.  Readings every 20 ms, as sendspin.c asks
 * per chunk.  A scenario says, over time, whether the player takes the slots (paced; the normal mixer in 96 ms pieces),
 * what AudioTrack and the HAL truly hold behind them (`hold`), and what the timestamp gets wrong (`err`) and whether
 * it is new (`fresh`); the slots' sawtooth (+-8 ms against AudioFlinger's 24 ms cycle) on every reading.  What
 * t_queued_us times by: the reading where believed, else the slots plus `ref`, else the guess; its distance from
 * the truth is what Sendspin plays off by.  The healthy figures are checkers' and the issue's crown's: nothing of
 * cronos or athena is measured (the athena one is made up, with a ramp at the start, to be refused by nothing).
 * `watch` (the models whose timestamps are trusted) is held to the timing before the guard, computed beside it as
 * audio_android.c did then: the first reading on, the mean of every reading over the window. */
#include <math.h>
#include <stdio.h>
#include "tsguard.h"

static int fails;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

#define MS 1000.0
#define TICK 0.020

struct scen {
    double secs, guess;
    int pieces;                                     /* the normal mixer: the slots taken 96 ms at a time */
    double (*hold)(double t);
    int (*taking)(double t);                        /* 0: not taken (paused, run dry) */
    double (*err)(double t);
    int (*fresh)(double t);
};
struct opt {
    int watch, have_prior; double prior, prior_wake;    /* tsg_reset's */
    double rebase_at;                                   /* the output changed then (tsg_rebase); 0: never */
};
struct res {
    int anchor, first_refused, refused, learnt, not_learnt, unlearnt, rebase_ended, as_before;
    double refused_at, max_err, end_err, mean, anchor_v;
};

static double saw(double t) { double ph = fmod(t, 0.024) / 0.024; return (ph < 0.5 ? ph * 4 - 1 : 3 - ph * 4) * 8 * MS; }
static double none(double t) { (void)t; return 0; }

static struct res run_o(struct scen s, struct opt o)
{
    struct tsguard g; struct res r = { 0 }; r.refused_at = -1;
    double taken = 0, owed = 0, hsum = 0; long hn = 0; long long hfrom = -1, hmean = 0; int hdone = 0, rebased = 0;
    tsg_reset(&g, o.watch, o.have_prior, llround(o.prior), llround(o.prior_wake));
    r.as_before = 1;
    for (double t = 0; t < s.secs; t += TICK) {
        long long now = llround(t * 1e6) + 1000000;
        if (o.rebase_at && !rebased && t >= o.rebase_at) { rebased = 1; r.rebase_ended += tsg_rebase(&g, now); }
        if (!s.taking || s.taking(t)) {
            owed += TICK * 1e6;
            double piece = s.pieces ? 96 * MS : TICK * 1e6;
            while (owed >= piece) { taken += piece; owed -= piece; }
        }
        double truth = s.hold(t) + saw(t), d = truth + (s.err ? s.err(t) : 0);
        int fresh = s.fresh ? s.fresh(t) : 1, ev;
        int ok = tsg_reading(&g, now, llround(d), fresh, llround(taken), &ev);
        if (hfrom < 0 && fresh) hfrom = now;                                    /* before the guard */
        if (hfrom >= 0 && !hdone) {
            hsum += (double)llround(d); hn++;
            if (now - hfrom > TS_WINDOW_US) { hdone = 1; hmean = llround(hsum / hn); }
        }
        if (o.watch && (hfrom >= 0) != (ok != 0)) r.as_before = 0;             /* timed by the reading as before */
        if (ev & TSG_ANCHOR) { r.anchor++; r.anchor_v = g.anchor; }
        if (ev & TSG_FIRST_REFUSED) r.first_refused++;
        if (ev & TSG_REFUSED) { r.refused++; r.refused_at = t; }
        if (ev & TSG_LEARNT) { r.learnt++; r.mean = g.mean; }
        if (ev & TSG_NOT_LEARNT) r.not_learnt++;
        if (ev & TSG_UNLEARNT) r.unlearnt++;
        double used = ok ? d : g.have || g.rebased ? g.ref : s.guess, e = fabs(used - truth);
        if (e > r.max_err) r.max_err = e;
        r.end_err = used - truth;
    }
    if (o.watch && (hdone != g.learnt || (hdone && hmean != g.mean))) r.as_before = 0;  /* the same mean learnt */
    return r;
}
static struct res run(struct scen s) { return run_o(s, (struct opt){ 0 }); }

/* what AudioTrack and the HAL hold */
static double crown(double t) { (void)t; return 256 * MS; }
static double athena(double t) { return 452 * MS + (t < 2 ? t * 75 * MS : 150 * MS); }
static double checkers(double t) { return 160 * MS + 110 * MS * exp(-t / 0.15); }
static int dry(double t) { return !(t >= 40 && t < 40.3); }                     /* run dry 0.3 s at 40 s */
static double dry_hold(double t)
{
    if (t >= 40 && t < 40.3) return fmax(30 * MS, 256 * MS - (t - 40) * 1e6);  /* presented on, nothing taken */
    if (t >= 40.3 && t < 40.45) return 30 * MS + (t - 40.3) / 0.15 * 226 * MS; /* filled again */
    return 256 * MS;
}
static int paused(double t) { return !(t >= 30 && t < 34); }                   /* 4 s: standby, the wake after it */
static double paused_hold(double t)
{
    if (t >= 30 && t < 34) return fmax(30 * MS, 256 * MS - (t - 30) * 1e6);
    if (t >= 34) return 256 * MS + 110 * MS * exp(-(t - 34) / 0.15);
    return 256 * MS;
}
static double route200(double t) { return 256 * MS + (t >= 30 ? fmin(200 * MS, (t - 30) * 1e6 * 0.8) : 0); }

/* what the timestamp gets wrong */
static double frozen_fresh(double t)            /* issue #408: the position held, its time moving on, in steps */
{
    /* from its first reading on (58.114 in the log; -613 ms at 58.771), then about as long as since each resync */
    static const double at[] = { 0.04, 1.62, 2.51, 4.31, 6.11 }, len[] = { 0.61, 0.94, 0.96, 1.75, 1.82 };
    double e = 0;
    for (int i = 0; i < 5; i++) if (t >= at[i]) e += fmin(t - at[i], len[i]) * 1e6;
    return e;
}
static int stale_window(double t) { return !(t >= 0.66 && t < 1.27); }         /* the same with its time held too */
static double stale_then_jump(double t) { return t >= 1.27 ? 610 * MS : 0; }
static double glitch(double t) { return t >= 20 && t < 22 ? 600 * MS : 0; }
static double shift220(double t) { return t >= 30 ? 220 * MS : 0; }   /* + the sawtooth: under TS_STEP_US */
static double shift260(double t) { return t >= 30 ? 260 * MS : 0; }
static double creep50(double t) { return t * 50 * MS; }
static double drift25(double t) { return t * 25 * MS; }            /* under the step, past the band at 20 s */
static double glitch3(double t) { return t >= 3 ? 600 * MS : 0; }
static double route400(double t) { return 256 * MS + (t >= 30 ? 400 * MS : 0); }  /* a Bluetooth speaker's 400 ms */
static double ahead(double t) { return t >= 15 ? -400 * MS : 0; }
static double first_bad(double t) { return t < 0.1 ? 2300 * MS : 0; }
static double all_bad(double t) { return 2300 * MS + t * 1e6; }
static int stale_dry(double t) { return dry(t); }                               /* no new timestamp while run dry */
static double extrapolated_dry(double t)                                        /* ours runs on, the position does not */
{
    return t >= 40 && t < 40.3 ? -(t - 40) * 1e6 - (dry_hold(t) - 256 * MS) : 0;
}

int main(void)
{
    char w[300]; struct res r;

    r = run((struct scen){ 120, 260 * MS, 0, crown, NULL, NULL, NULL });
    snprintf(w, sizeof w, "crown's good timestamp, 2 min: believed (refused %d), learnt %.1f ms", r.refused, r.mean / MS);
    check(r.anchor == 1 && !r.refused && r.learnt == 1 && fabs(r.mean - 256 * MS) < 2 * MS && r.max_err < 1, w);

    r = run((struct scen){ 120, 0, 1, athena, NULL, NULL, NULL });
    snprintf(w, sizeof w, "the normal mixer's 96 ms pieces, 452 ms and a ramp of +150 ms over the first 2 s: believed "
             "(refused %d), learnt (%d)", r.refused, r.learnt);
    check(!r.refused && r.learnt == 1, w);

    r = run((struct scen){ 60, 0, 0, checkers, NULL, NULL, NULL });
    snprintf(w, sizeof w, "checkers' wake at the start (+110 ms, gone in 0.5 s): believed (refused %d), learnt %.1f ms, "
             "%.1f ms more at the first", r.refused, r.mean / MS, (r.anchor_v - r.mean) / MS);
    check(!r.refused && r.learnt == 1 && fabs(r.mean - 162 * MS) < 4 * MS && r.anchor_v - r.mean > 90 * MS, w);

    r = run((struct scen){ 60, 260 * MS, 0, dry_hold, dry, NULL, NULL });
    snprintf(w, sizeof w, "AudioTrack run dry 0.3 s and filled again: believed (refused %d)", r.refused);
    check(!r.refused, w);

    r = run((struct scen){ 60, 260 * MS, 1, dry_hold, dry, NULL, NULL });
    snprintf(w, sizeof w, "the same on the normal mixer's pieces: believed (refused %d)", r.refused);
    check(!r.refused, w);

    r = run((struct scen){ 60, 260 * MS, 0, dry_hold, dry, extrapolated_dry, stale_dry });
    snprintf(w, sizeof w, "run dry with no new timestamp meanwhile (ours extrapolated): not judged, believed (refused %d)", r.refused);
    check(!r.refused, w);

    r = run((struct scen){ 60, 260 * MS, 0, paused_hold, paused, NULL, NULL });
    snprintf(w, sizeof w, "a 4 s pause, standby and the wake after it (+110 ms): believed (refused %d)", r.refused);
    check(!r.refused, w);

    r = run((struct scen){ 60, 260 * MS, 0, route200, NULL, NULL, NULL });
    snprintf(w, sizeof w, "a route that holds 200 ms more from 30 s: believed (refused %d)", r.refused);
    check(!r.refused, w);

    r = run((struct scen){ 360, 260 * MS, 0, crown, NULL, frozen_fresh, NULL });
    snprintf(w, sizeof w, "issue #408, the position held with fresh times: wrong at %.2f s, %.0f ms off at worst, %.1f ms "
             "at the end, not learnt (%d), refused once (%d)", r.refused_at, r.max_err / MS, r.end_err / MS, r.not_learnt, r.refused);
    check(r.refused == 1 && r.refused_at < 0.6 && r.max_err <= TS_BAND_US + 30 * MS && fabs(r.end_err) < 10 * MS &&
          r.not_learnt == 1 && !r.learnt, w);

    r = run((struct scen){ 360, 260 * MS, 0, crown, NULL, stale_then_jump, stale_window });
    snprintf(w, sizeof w, "issue #408, the timestamp held whole then 610 ms on: wrong at %.2f s, %.1f ms off at worst",
             r.refused_at, r.max_err / MS);
    check(r.refused == 1 && fabs(r.refused_at - 1.27) < 0.03 && r.max_err < 20 * MS, w);

    r = run((struct scen){ 60, 260 * MS, 0, crown, NULL, glitch, NULL });
    snprintf(w, sizeof w, "a jump of +600 ms at 20 s: wrong at %.2f s, %.1f ms off at worst, once (%d), 0 after (%.1f)",
             r.refused_at, r.max_err / MS, r.refused, r.end_err / MS);
    check(r.refused == 1 && r.refused_at >= 20 && r.refused_at < 20.03 && r.max_err < 20 * MS && fabs(r.end_err) < 10 * MS, w);

    r = run((struct scen){ 60, 260 * MS, 0, crown, NULL, shift220, NULL });
    snprintf(w, sizeof w, "a wrong step of 220 ms, under TS_STEP_US: believed (refused %d), %.0f ms off", r.refused, r.max_err / MS);
    check(!r.refused, w);

    r = run((struct scen){ 60, 260 * MS, 0, crown, NULL, shift260, NULL });
    snprintf(w, sizeof w, "a wrong step of 260 ms: refused at once (%.2f s), %.1f ms off after", r.refused_at, r.end_err / MS);
    check(r.refused == 1 && r.refused_at < 30.03 && fabs(r.end_err) < 10 * MS, w);

    r = run((struct scen){ 60, 260 * MS, 0, crown, NULL, ahead, NULL });
    snprintf(w, sizeof w, "a step 400 ms ahead: refused at %.2f s", r.refused_at);
    check(r.refused == 1 && r.refused_at < 15.03, w);

    r = run((struct scen){ 60, 260 * MS, 0, crown, NULL, creep50, NULL });
    snprintf(w, sizeof w, "a creep of 50 ms a second: refused at %.1f s from its first, %.0f ms off at worst", r.refused_at, r.max_err / MS);
    check(r.refused == 1 && r.max_err <= TS_BAND_US + 30 * MS, w);

    r = run((struct scen){ 30, 260 * MS, 0, crown, NULL, first_bad, NULL });
    snprintf(w, sizeof w, "a first reading 2.5 s behind: refused (%d), the next the anchor (%.1f ms)", r.first_refused, r.anchor_v / MS);
    check(r.first_refused == 1 && r.anchor == 1 && fabs(r.anchor_v - 256 * MS) < 10 * MS && !r.refused, w);

    r = run((struct scen){ 2, 260 * MS, 0, crown, NULL, all_bad, NULL });
    snprintf(w, sizeof w, "readings never believable: no anchor (%d), said once (%d)", r.anchor, r.first_refused);
    check(!r.anchor && r.first_refused == 1, w);

    r = run((struct scen){ 60, 260 * MS, 0, crown, NULL, none, NULL });
    check(!r.refused && r.learnt == 1, "a timestamp that is right: nothing refused, learnt");

    /* the review's (2026-12-21) */
    r = run((struct scen){ 60, 260 * MS, 0, crown, NULL, drift25, NULL });
    snprintf(w, sizeof w, "a drift of 25 ms a second, past the window: refused at %.1f s, the mean taken back (%d), "
             "%.1f ms off after (the first reading, not the drifted mean %.0f ms)", r.refused_at, r.unlearnt, r.end_err / MS, r.mean / MS);
    check(r.refused == 1 && r.learnt == 1 && r.unlearnt == 1 && fabs(r.end_err) < 10 * MS, w);

    r = run_o((struct scen){ 60, 260 * MS, 0, crown, NULL, drift25, NULL }, (struct opt){ .have_prior = 1, .prior = 256 * MS });
    snprintf(w, sizeof w, "the same after a clean stream: %.1f ms off after", r.end_err / MS);
    check(r.refused == 1 && fabs(r.end_err) < 10 * MS, w);

    r = run_o((struct scen){ 60, 260 * MS, 0, checkers, NULL, glitch3, NULL }, (struct opt){ .have_prior = 1, .prior = 162 * MS, .prior_wake = 108 * MS });
    snprintf(w, sizeof w, "checkers' wake, a jump at 3 s, after a clean stream: refused, %.1f ms off after (its mean, not "
             "the first reading's wake)", r.end_err / MS);
    check(r.refused == 1 && fabs(r.end_err) < 15 * MS, w);

    r = run((struct scen){ 60, 260 * MS, 0, checkers, NULL, glitch3, NULL });
    snprintf(w, sizeof w, "the same as the first stream: %.1f ms off after (the first reading's wake: nothing better known)",
             r.end_err / MS);
    check(r.refused == 1 && r.end_err > 90 * MS && r.end_err < 125 * MS, w);

    r = run_o((struct scen){ 60, 260 * MS, 0, route400, NULL, NULL, NULL }, (struct opt){ .rebase_at = 29.99 });
    snprintf(w, sizeof w, "a Bluetooth speaker 400 ms longer at 30 s, the output's change seen: believed (refused %d), the "
             "window ended before (%d), %.1f ms off at the end", r.refused, r.rebase_ended, r.end_err / MS);
    check(!r.refused && r.anchor == 2 && fabs(r.end_err) < 10 * MS, w);

    r = run((struct scen){ 60, 260 * MS, 0, route400, NULL, NULL, NULL });
    snprintf(w, sizeof w, "the same with the change not seen: refused (%d)", r.refused);
    check(r.refused == 1, w);

    r = run_o((struct scen){ 20, 260 * MS, 0, route400, NULL, NULL, NULL }, (struct opt){ .rebase_at = 5 });
    snprintf(w, sizeof w, "an output change in the window: the mean not learnt (ended %d, learnt %d)", r.rebase_ended, r.learnt);
    check(r.rebase_ended == 1 && !r.learnt, w);

    /* watch: the models whose timestamps are trusted, timed as before the guard whatever it says */
    r = run_o((struct scen){ 360, 260 * MS, 0, crown, NULL, frozen_fresh, NULL }, (struct opt){ .watch = 1 });
    snprintf(w, sizeof w, "watching, issue #408: said once (%d), timed and learnt as before (%d), %.0f ms off at the end",
             r.refused, r.as_before, r.end_err / MS);
    check(r.refused == 1 && r.as_before && r.learnt == 1, w);

    r = run_o((struct scen){ 30, 260 * MS, 0, crown, NULL, first_bad, NULL }, (struct opt){ .watch = 1 });
    snprintf(w, sizeof w, "watching, a first reading 2.5 s behind: said (%d), the anchor all the same, as before (%d)",
             r.first_refused, r.as_before);
    check(r.first_refused == 1 && r.anchor == 1 && r.as_before, w);

    r = run_o((struct scen){ 60, 260 * MS, 0, crown, NULL, drift25, NULL }, (struct opt){ .watch = 1, .have_prior = 1, .prior = 256 * MS, .rebase_at = 5 });
    snprintf(w, sizeof w, "watching, a drift and an output change: nothing changed (%d)", r.as_before);
    check(r.as_before && !r.rebase_ended, w);

    r = run_o((struct scen){ 120, 0, 1, athena, NULL, NULL, NULL }, (struct opt){ .watch = 1 });
    snprintf(w, sizeof w, "watching, the normal mixer: as before (%d), nothing said (%d)", r.as_before, r.refused);
    check(r.as_before && !r.refused, w);

    return fails ? 1 : 0;
}
