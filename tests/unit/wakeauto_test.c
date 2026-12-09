/* The wake sound only after a pause (wakeauto.c) on synthetic audio: a talker's syllables (a 4 Hz envelope on a
 * 220 Hz tone, as micend_test.c) at the keyword's level over a -67 dBFS room, after the word or not; a quieter voice,
 * a click, our own sound, Amazon's VAD. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "wakeauto.h"

#define RATE 16000
static int bad;
static int16_t buf[RATE * 10];

static void check(int ok, const char *what, double v) { printf("%s %s: %.2f\n", ok ? "ok  " : "FAIL", what, v); if (!ok) bad = 1; }

static double noise(void) { return (rand() / (double)RAND_MAX - 0.5) * 2 * 32768 * pow(10, -67 / 20.0) * 1.73; }

static size_t make(size_t at, double sec, double rms_db)     /* syllables at rms_db (below -100: the room only) */
{
    size_t n = (size_t)(sec * RATE);
    double a = rms_db > -100 ? 32768 * pow(10, rms_db / 20) * 2 / sqrt(0.75) : 0;
    for (size_t i = 0; i < n; i++) {
        double t = (double)(at + i) / RATE, env = 0.5 + 0.5 * sin(2 * M_PI * 4 * t);
        double v = a * env * env * sin(2 * M_PI * 220 * t) + noise();
        buf[at + i] = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
    }
    return at + n;
}

/* the word's tail: a steady vowel decaying from db0 to db1 (the room's reverb), no syllables in it; ripple: +- that
 * many dB, a new random level every 10 ms (a room's modes) */
static double ripple;
static size_t tail(size_t at, double sec, double db0, double db1)
{
    size_t n = (size_t)(sec * RATE);
    double r = 0;
    for (size_t i = 0; i < n; i++) {
        if (i % 160 == 0) r = ripple * (rand() / (double)RAND_MAX * 2 - 1);
        double t = (double)(at + i) / RATE, db = db0 + (db1 - db0) * i / n + r;
        double v = 32768 * pow(10, db / 20) * sqrt(2) * sin(2 * M_PI * 220 * t) + noise();
        buf[at + i] = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
    }
    return at + n;
}

static double vad_from = -1, vad_to = -1;              /* Amazon's VAD: speech in [vad_from, vad_to) s; < 0: none */
static int vad(uint64_t from, uint64_t to)
{
    if (vad_from < 0) return -1;
    double a = (double)from / RATE, b = (double)to / RATE;
    return b > vad_from && a < vad_to;
}

/* what it decided, and at how many seconds of audio; word: [0, word) s is the wake word; own: [own_from, own_to) s */
static int run(float talker, double word, size_t n, double own_from, double own_to, double *at)
{
    struct wakeauto w; wakeauto_start(&w, talker, -67, 0, (uint64_t)(word * RATE), WAKEAUTO_WAIT_MS, vad);
    for (size_t i = 0; i < n; i += 800) {               /* 50 ms blocks, as the capture */
        double t = (double)i / RATE;
        int r = wakeauto_run(&w, buf + i, n - i < 800 ? n - i : 800, t >= own_from && t < own_to);
        if (r) { *at = (double)w.at / RATE; return r; }
    }
    *at = -1;
    return 0;
}

int main(void)
{
    srand(1);
    size_t n; double at; int r;

    /* the wake word (0.6 s), then the room: the sound once the wait is over, counted from the word's end */
    n = make(0, 0.6, -50); n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE && fabs(at - 1.6) < 0.02, "a pause: the sound 1 s after the word's end, at", at);
    /* the same without telling it where the word ends: the word is the talker going on */
    r = run(-50, 0, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH && at < 0.5, "the word itself counted: speech within the tail's time, at", at);

    /* straight on: the command right after the word, none */
    n = make(0, 0.6, -50); n = make(n, 2, -50);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH && at < 0.9, "straight on: no sound, decided at", at);
    /* after a natural pause of 400 ms */
    n = make(0, 0.6, -50); n = make(n, 0.4, -200); n = make(n, 2, -50);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH && at < 1.3, "after 400 ms: no sound, decided at", at);
    /* a command 10 dB quieter than the word still counts */
    n = make(0, 0.6, -50); n = make(n, 2, -60);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH, "10 dB under the word: no sound", at);
    /* a far talker: the word 5 dB over the room, the command at its level (the floor + 6 dB is the line, not 15 under) */
    n = make(0, 0.6, -62); n = make(n, 2, -60);
    r = run(-62, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH, "a far talker going on: no sound", at);
    /* a voice 25 dB under the talker elsewhere in the room: a pause all the same */
    n = make(0, 0.6, -40); n = make(n, 2, -65);
    r = run(-40, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE, "another voice 25 dB under: the sound", at);
    /* a click (30 ms) in the pause: under 80 ms, the sound */
    n = make(0, 0.6, -50); n = make(n, 0.3, -200); n = make(n, 0.03, -30); n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE, "a click in the pause: the sound", at);
    /* our own sound in the pause: time, not speech */
    n = make(0, 0.6, -50); n = make(n, 0.2, -200); n = make(n, 0.5, -45); n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0.8, 1.3, &at);
    check(r == WAKEAUTO_PAUSE && fabs(at - 1.6) < 0.02, "our own sound: the sound when the wait is over, at", at);
    /* quiet speech the level misses but Amazon's VAD hears (over the floor + 6 dB): no sound */
    n = make(0, 0.6, -40); n = make(n, 2, -62);              /* 22 dB under, 5 over the room */
    r = run(-40, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE, "quiet speech, no VAD: the sound", at);
    vad_from = 0.6; vad_to = 3;
    r = run(-40, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH, "quiet speech the VAD hears: no sound", at);
    /* the VAD saying speech in the room's own noise is no speech: never under the floor + 6 dB */
    n = make(0, 0.6, -40); n = make(n, 2, -200);
    r = run(-40, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE, "the VAD in the room's noise: the sound", at);
    vad_from = vad_to = -1;

    /* the word's tail (issue #313, a German "Alexa" from 3 m): 90-150 ms over the line after the aligned end, Amazon's
     * VAD saying speech for up to 210 ms; then the room.  A pause, not the talker going on */
    n = make(0, 0.6, -50); n = tail(n, 0.2, -50, -75); n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE && fabs(at - 1.6) < 0.02, "the word's tail, then a pause: the sound, at", at);
    /* a near talker (-40: the line 15 dB under, at -55, over the floor + 6 dB), the VAD's speech on the tail between
     * the two (-55 to -61): it keeps the tail from being quiet a little longer, still the word's */
    n = make(0, 0.6, -40); n = tail(n, 0.3, -40, -75); n = make(n, 2, -200);
    vad_from = 0.6; vad_to = 0.81;
    r = run(-40, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE, "the tail with Amazon's VAD on it: the sound", at);
    vad_from = vad_to = -1;
    /* a loud vowel (5 dB over the talker) in a room of RT60 1 s: 333 ms over the line, then the room */
    n = make(0, 0.6, -40); n = tail(n, 0.6, -35, -71); n = make(n, 2, -200);
    r = run(-40, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE, "a loud vowel's long tail, then a pause: the sound", at);
    /* the same with the room's ripple on it (+-3 dB a frame): no rise */
    ripple = 3;
    for (int k = 0; k < 20; k++) {
        n = make(0, 0.6, -40); n = tail(n, 0.6, -35, -71); n = make(n, 2, -200);
        r = run(-40, 0.6, n, 0, 0, &at);
        if (r != WAKEAUTO_PAUSE) break;
    }
    check(r == WAKEAUTO_PAUSE, "a rippling tail, 20 times: the sound", at);
    ripple = 0;
    /* the tail, then the command 230 ms after the word's end */
    n = make(0, 0.6, -50); n = tail(n, 0.2, -50, -75); n = make(n, 0.03, -200); n = make(n, 2, -50);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH && at < 1.3, "the tail, then the command: no sound, decided at", at);
    /* straight on, no 30 ms under the line nor a rise at all: counted from 400 ms on, 80 ms later decided */
    n = make(0, 0.6, -50); n = tail(n, 2, -50, -50);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH && fabs(at - 1.08) < 0.02, "never quiet, never rising: speech 80 ms after the tail's time, at", at);
    /* short commands in one breath: the word falls 8 dB in 60 ms (a syllable boundary's articulation, no reverb:
     * never under the line), the next syllable rises 10 dB, lasts 100-350 ms, then the room: no sound after any */
    for (double len = 0.1; len < 0.36; len += 0.05) {
        n = make(0, 0.6, -50); n = tail(n, 0.06, -50, -58); n = tail(n, len, -48, -48); n = make(n, 2, -200);
        r = run(-50, 0.6, n, 0, 0, &at);
        char what[80]; snprintf(what, sizeof what, "a command of %.0f ms in one breath: no sound, at", len * 1000);
        check(r == WAKEAUTO_SPEECH && at < 0.85, what, at);
    }
    /* the limit: one syllable glued to the word, at its peak as the word ends and only falling (45 dB/s from 3 dB over
     * the talker: 330 ms over the line, no rise anywhere) is a tail by its level: the sound after it (as "on"; the
     * request whole).  Long enough that without the tail's rule it would be speech (33 frames over the line) */
    n = make(0, 0.6, -50); n = tail(n, 0.5, -47, -69.5); n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE && fabs(at - 1.6) < 0.02, "known limit: one falling syllable glued to the word: the sound after it, at", at);
    /* TAIL_QUIET is 30 ms: the tail falls, 30 ms under the line, then a weak voice 4 dB over that (no rise) for 100 ms:
     * the tail was over, the voice counts; 20 ms under the line is not yet quiet, and the voice is still the tail's */
    n = make(0, 0.6, -50); n = tail(n, 0.15, -50, -60); n = tail(n, 0.03, -64, -64); n = tail(n, 0.1, -60, -60);
    n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_SPEECH, "30 ms under the line ends the tail: the voice after it counts", at);
    n = make(0, 0.6, -50); n = tail(n, 0.15, -50, -60); n = tail(n, 0.02, -64, -64); n = tail(n, 0.1, -60, -60);
    n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE, "20 ms under the line does not: the voice is the tail's", at);
    /* our own sound (a reply's echo after a barge-in) in the tail: neither quiet nor speech, the tail still passed over */
    n = make(0, 0.6, -50); n = tail(n, 0.4, -50, -75); n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0.6, 0.62, &at);
    check(r == WAKEAUTO_PAUSE && fabs(at - 1.6) < 0.02, "our own sound in the tail: the sound, at", at);
    r = run(-50, 0.6, n, 0.6, 1.2, &at);
    check(r == WAKEAUTO_PAUSE, "our own sound through the tail's time: the sound", at);
    /* the long tail's case before: ~220 ms over the line */
    n = make(0, 0.6, -50); n = tail(n, 0.3, -50, -65); n = make(n, 2, -200);
    r = run(-50, 0.6, n, 0, 0, &at);
    check(r == WAKEAUTO_PAUSE, "a long tail, then a pause: the sound", at);

    /* once decided, it says nothing more */
    {
        struct wakeauto w; wakeauto_start(&w, -50, -67, 0, 0, 100, NULL);
        n = make(0, 1, -200);
        int first = wakeauto_run(&w, buf, n, 0), again = wakeauto_run(&w, buf, n, 0);
        check(first == WAKEAUTO_PAUSE && again == 0, "decided once", first);
    }
    return bad;
}
