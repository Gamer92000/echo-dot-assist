/* A pause after the wake word shortened (pausemove.c), on a stream whose samples are their own index divided by 4:
 * what goes out says where each part came from, and whether it went out as it was.  The caller's confidence per 10 ms
 * of the capture comes from a map (cf[]: 100 voice, 0 the room, PAUSEMOVE_OWN our sound). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pausemove.h"

#define F PAUSEMOVE_FRAME
#define MS(x) ((uint64_t)(x) * 16)
static int bad;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) bad = 1; }

static int cf[4000];                    /* per 10 ms of the capture */
static int16_t got[16000 * 40]; static size_t ngot;
static struct pausemove pm;
static int dc;                          /* the stream: 0 its index / 4, else this value throughout */

static int conf(void *arg, uint64_t from, uint64_t to) { (void)arg; (void)to; return cf[from / F]; }
static void out(void *arg, const int16_t *pcm, size_t n) { (void)arg; memcpy(got + ngot, pcm, n * 2); ngot += n; }

/* the capture: voice everywhere but [a, b) ms and [c, d), clicks (voice) at the ms in clk */
static void map(int a, int b, int c, int d, const int *clk)
{
    for (int i = 0; i < 4000; i++) cf[i] = (i * 10 >= a && i * 10 < b) || (i * 10 >= c && i * 10 < d) ? 0 : 100;
    for (; clk && *clk >= 0; clk++) cf[*clk / 10] = 100;
}

/* the run: from at (ms) to stop (ms) in pieces of k, the word's end as found at look (ms) */
static void run(int at, int look, int stop, size_t k)
{
    static int16_t piece[2048];
    ngot = 0;
    pausemove_start(&pm, MS(at), MS(look), conf, out, NULL);
    for (uint64_t s = MS(at); s < MS(stop); s += k) {
        size_t n = s + k > MS(stop) ? (size_t)(MS(stop) - s) : k;
        for (size_t i = 0; i < n; i++) piece[i] = dc ? (int16_t)dc : (int16_t)((s + i) / 4);
        pausemove_put(&pm, piece, n);
    }
}

/* the capture's [a, b) ms as it was, from got's sample pos on */
static int exact(size_t pos, int a, int b)
{
    if (pos + MS(b) - MS(a) > ngot) return 0;
    for (uint64_t i = MS(a); i < MS(b); i++) if (got[pos + i - MS(a)] != (int16_t)(i / 4)) return 0;
    return 1;
}
/* the run from at to stop: [at, w) at its start and [c, stop) at its end as they were, every sample out or left out */
static int kept(int at, int w, int c, int stop)
{
    return exact(0, at, w) && ngot >= MS(stop - c) && exact(ngot - MS(stop - c), c, stop) && ngot + pm.removed == MS(stop - at);
}
static int ms(uint64_t n) { return (int)(n / 16); }

int main(void)
{
    char what[200];
    static int16_t first[16000 * 40]; size_t nfirst;

    /* the word to 1000 ms, a pause of 1200 ms, the command from 2200: out in order, the word and 200 ms after it and
     * the command and 250 ms before it as they were, the middle left out (eased in over 50 ms each side) */
    map(1000, 2200, 0, 0, NULL);
    run(300, 1000, 3500, 1024);
    snprintf(what, sizeof what, "a 1.2 s pause: the word and 200 ms, 250 ms and the command as they were, %d ms left out", ms(pm.removed));
    check(kept(300, 1200, 1950, 3500) && pm.removed >= MS(600) && pm.removed <= MS(700) && pm.state == PAUSEMOVE_DONE, what);
    memcpy(first, got, ngot * 2); nfirst = ngot;

    /* the stream in odd pieces (denoise's 480, earsup's holds): the same */
    run(300, 1000, 3500, 333);
    check(ngot == nfirst && !memcmp(first, got, ngot * 2), "pieces of 333 samples: the same result");

    /* said in one breath: nothing changed */
    map(0, 0, 0, 0, NULL);
    run(300, 1000, 3500, 1024);
    check(kept(300, 3500, 3500, 3500) && pm.removed == 0, "one breath: as it was");

    /* pauses of 250 and 500 ms: within the margins, as they were (Home Assistant's 0.7 s ends neither) */
    map(1000, 1250, 0, 0, NULL);
    run(300, 1000, 3500, 1024);
    check(kept(300, 3500, 3500, 3500), "a 250 ms pause: as it was");
    map(1000, 1500, 0, 0, NULL);
    run(300, 1000, 3500, 1024);
    check(kept(300, 3500, 3500, 3500), "a 500 ms pause: as it was");

    /* the word's end found 350 ms into the pause (the aligner answers with its middle), or 150 ms early: the same */
    map(1000, 2200, 0, 0, NULL);
    run(300, 1350, 3500, 1024);
    check(ngot == nfirst && !memcmp(first, got, ngot * 2), "the word's end found in the pause's middle: the same");
    run(300, 850, 3500, 1024);
    check(ngot == nfirst && !memcmp(first, got, ngot * 2), "the word's end found 150 ms early: the same");
    /* 400 ms early (the pause begins past LOOK): left as it was, never shortened elsewhere */
    run(300, 600, 3500, 1024);
    check(kept(300, 3500, 3500, 3500), "the word's end found 400 ms early: as it was");

    /* a closure within the word (100 ms of quiet 300 ms before its end): the same */
    map(700, 800, 1000, 2200, NULL);
    run(300, 1000, 3500, 1024);
    check(ngot == nfirst && !memcmp(first, got, ngot * 2), "a quiet stretch within the word: the same");

    /* the room after a short command said in one breath (from 1300 ms, 300 ms after the word): the request's end, as
     * it was (shortened, Home Assistant's end of it would come that much later) */
    map(1300, 4000, 0, 0, NULL);
    run(300, 1000, 4000, 1024);
    check(kept(300, 4000, 4000, 4000), "the room after a short command: as it was");
    /* a short pause, a command, the room after it: voice after the word ends the pause begun before it */
    map(1000, 1300, 1800, 4000, NULL);
    run(300, 1000, 4000, 1024);
    check(kept(300, 4000, 4000, 4000), "a short pause, a short command, the room: as it was");

    /* a click (20 ms) in the pause: kept as it was, with 250 ms before and 200 after it; less left out */
    { static const int clk[] = { 1600, 1610, -1 };
      map(1000, 2200, 0, 0, clk);
      run(300, 1000, 3500, 1024);
      int found = 0;
      for (size_t i = 0; i + MS(20) <= ngot && !found; i++) found = got[i] == (int16_t)(MS(1600) / 4) && exact(i, 1600, 1620);
      snprintf(what, sizeof what, "a 20 ms click in the pause: kept as it was, %d ms left out", ms(pm.removed));
      check(found && kept(300, 1200, 1950, 3500) && pm.removed > 0 && pm.removed < MS(400), what); }

    /* 30 ms of voice in the pause: the talker, shortening ends, the rest as it was from 250 ms before it */
    map(1000, 1600, 1630, 2200, NULL);
    run(300, 1000, 3500, 1024);
    snprintf(what, sizeof what, "30 ms of voice in the pause: the rest as it was from 250 ms before it (%d ms left out)", ms(pm.removed));
    check(kept(300, 1200, 1350, 3500) && pm.removed > 0 && pm.removed <= MS(110), what);

    /* our own sound (the wake sound) in a pause after the word (quiet 100 ms, the sound 300 ms, quiet, the command):
     * voice, the pause ends there, as it was (under it a command may have been said) */
#define OWN(a, b) for (int i = (a) / 10; i < (b) / 10; i++) cf[i] = PAUSEMOVE_OWN
    map(1000, 2600, 0, 0, NULL); OWN(1100, 1400);
    run(300, 1000, 3900, 1024);
    check(kept(300, 3900, 3900, 3900), "our sound early in the pause: as it was");
    /* the sound later (after an arbitration round): the pause shortened up to 250 ms before
     * it, the sound and the rest as they were */
    map(1000, 3500, 0, 0, NULL); OWN(2000, 2300);
    run(300, 1000, 4800, 1024);
    snprintf(what, sizeof what, "our sound later in the pause: shortened before it, the rest as it was (%d ms)", ms(pm.removed));
    check(kept(300, 1200, 1750, 4800) && pm.removed >= MS(400), what);
    /* a longer one (700 ms, past the look ahead): the same */
    map(1000, 3000, 0, 0, NULL); OWN(1100, 1800);
    run(300, 1000, 4300, 1024);
    check(kept(300, 4300, 4300, 4300), "a longer sound early in the pause: as it was");
    /* the sound right on the word's end, no quiet before it: nothing begun in time, the pause after it as it was */
    map(1300, 2500, 0, 0, NULL); OWN(1000, 1300);
    run(300, 1000, 3800, 1024);
    check(kept(300, 3800, 3800, 3800), "our sound on the word's end: as it was");
    /* "Alexa, Licht an" through the sound: the command goes on under it and ends under it, the room after it; the
     * room after the sound stood for what it covers and the command's end was left out (the review's case) */
    map(1500, 4000, 0, 0, NULL); OWN(1210, 1500);
    run(300, 1000, 4000, 1024);
    check(kept(300, 4000, 4000, 4000), "a command ending under our sound: as it was");
    run(300, 1000, 4000, 333);
    check(kept(300, 4000, 4000, 4000), "the same in pieces of 333: as it was");
    /* a short command, the room, then the sound (after an arbitration round): the room after the command no pause
     * (its time once counted, and Home Assistant's end came 1.9 s later) */
    map(1350, 4000, 0, 0, NULL); OWN(1400, 1800);
    run(300, 1000, 4000, 1024);
    check(kept(300, 4000, 4000, 4000), "a short command, then our sound: as it was");
    /* the talker goes on under the sound and after it: as it was */
    map(0, 0, 0, 0, NULL); OWN(1000, 1300);
    run(300, 1000, 3800, 1024);
    check(kept(300, 3800, 3800, 3800), "the command begun under our sound: as it was");
#undef OWN

    /* nothing said after the word: the room shortened up to 2.5 s after the word's end, then as it was (its first 5 ms
     * the join) */
    map(1000, 4000 * 10, 0, 0, NULL);
    run(300, 1000, 6000, 1024);
    snprintf(what, sizeof what, "nothing said: shortened up to 2.5 s after the word (%d ms left out), the rest as it was", ms(pm.removed));
    check(kept(300, 1200, 3505, 6000) && pm.removed >= MS(2100) && pm.removed <= MS(2300) && pm.state == PAUSEMOVE_DONE, what);

    /* Automatic's wake sound 1 s into the pause (main.c says 0 for it: Home Assistant gets silence) and the time
     * extended as it plays: shortened through the sound and on, the command 4 s after the word as it was */
    map(1000, 5000, 0, 0, NULL);
    ngot = 0;
    pausemove_start(&pm, MS(300), MS(1000), conf, out, NULL);
    for (uint64_t s = MS(300); s < MS(6000); s += F) {
        int16_t piece[F];
        if (s == MS(2000)) pausemove_extend(&pm, MS(7000));
        for (int i = 0; i < F; i++) piece[i] = (int16_t)((s + i) / 4);
        pausemove_put(&pm, piece, F);
    }
    snprintf(what, sizeof what, "Automatic's sound in a 4 s pause: %d ms left out, word and command as they were", ms(pm.removed));
    check(kept(300, 1200, 4750, 6000) && pm.removed >= MS(3400), what);
    /* extending never shortens the time, and does nothing once done */
    { int64_t was = pm.span_f; pausemove_extend(&pm, MS(9000)); check(pm.span_f == was, "extended after the command: nothing"); }
    pausemove_start(&pm, MS(300), MS(1000), conf, out, NULL);
    { int64_t was = pm.span_f; pausemove_extend(&pm, MS(1200)); check(pm.span_f == was, "extended to earlier than its own time: nothing"); }

    /* flushed in the pause (the end heard here): what is held goes, every sample out or left out */
    map(1000, 2200, 0, 0, NULL);
    run(300, 1000, 1800, 1024);
    pausemove_flush(&pm);
    check(pm.state == PAUSEMOVE_DONE && exact(0, 300, 1200) && ngot + pm.removed == MS(1500), "flushed in the pause: the rest out");

    /* a join never louder than either side: a constant stream comes out as constant */
    map(1000, 2200, 0, 0, NULL);
    dc = 12000;
    run(300, 1000, 3500, 1024);
    dc = 0;
    { int same = pm.removed > 0;
      for (size_t i = 0; i < ngot; i++) if (got[i] != 12000) same = 0;
      check(same, "the joins: a constant stays constant (equal gain)"); }

    /* stopped: the held audio is dropped, what comes after is not ours */
    run(300, 1000, 1500, 1024);
    pausemove_stop(&pm); size_t before = ngot;
    int16_t z[160] = { 0 }; pausemove_put(&pm, z, 160);
    check(ngot == before + 160 && pm.state == PAUSEMOVE_OFF, "stopped: what comes after goes through, nothing held");
    return bad;
}
