/* stopcheck.c: whether "<wake word>, stop" was said, by the voice after the keyword's detection (issue #395) */
#include "stopcheck.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } else { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define DET 160000u                     /* 10 s into the stream */
#define FMS (STOPCHECK_FRAME * 1000 / STOPCHECK_RATE)

/* frames of 20 ms from the detection on: LEVEL(i) dBFS, VAD(i); the answer and the time it came at (ms after DET) */
struct run { int r, ms; };
static struct run run(float talker, float floor, float (*level)(int), int (*vad)(int))
{
    struct stopcheck c; struct run out = { STOPCHECK_WAIT, -1 };
    stopcheck_start(&c, DET, talker, floor);
    for (int i = 0; i < 200 && out.r == STOPCHECK_WAIT; i++) {
        out.r = stopcheck_frame(&c, DET + (uint64_t)i * STOPCHECK_FRAME, STOPCHECK_FRAME, level(i), vad ? vad(i) : -1);
        out.ms = (i + 1) * FMS;
    }
    return out;
}

/* a quiet room (-60 dBFS) and a talker at -30 */
static float stop_word(int i) { return i * FMS < 300 ? -32 : -60; }          /* "stop": its last 300 ms, then nothing */
static float goes_on(int i) { return i * FMS < 1500 ? -31 : -60; }           /* "lauter, bitte, im Wohnzimmer" */
static float late_end(int i) { return i * FMS < 700 ? -33 : -60; }           /* alexa-de-DE detects early: up to 603 ms */
static float last_moment(int i) { return i * FMS < STOPCHECK_END_MS - FMS ? -33 : -60; }    /* voice in the last frame begun before the end */
static float pause_then(int i) { return i * FMS < 200 || (i * FMS >= 400 && i * FMS < 1200) ? -31 : -60; }   /* "aus ... im Flur" */
static float tail_quiet(int i) { return i * FMS < 300 ? -32 : -43; }         /* the room's echo 13 dB under the voice */
/* music 10 dB under the voice, not the Echo's own (no echo canceller): its beats come within 12 dB of the talker */
static float music(int i) { return (i % 25 == 0 ? -36.0f : -40.0f) + (i * FMS < 300 ? 10 : 0); }
static float music_on(int i) { return (i % 25 == 0 ? -36.0f : -40.0f) + (i * FMS < 1200 ? 10 : 0); }
static int vad_none(int i) { (void)i; return 0; }
static int vad_word(int i) { return i * FMS < 300; }

int main(void)
{
    struct run r;
    r = run(-30, -60, stop_word, NULL);
    CHECK(r.r == STOPCHECK_YES && r.ms == 300 + STOPCHECK_QUIET_MS, "a word alone: said, %d ms after the detection", r.ms);
    r = run(-30, -60, goes_on, NULL);
    CHECK(r.r == STOPCHECK_NO && r.ms <= STOPCHECK_END_MS + 2 * FMS, "the voice goes on: a request, %d ms after", r.ms);   /* the first frame begun after the end */
    r = run(-30, -60, late_end, NULL);
    CHECK(r.r == STOPCHECK_YES, "the word ends 700 ms after an early detection: said");
    r = run(-30, -60, pause_then, NULL);
    CHECK(r.r == STOPCHECK_NO, "a pause shorter than %d ms, then more: a request", STOPCHECK_QUIET_MS);
    r = run(-30, -60, tail_quiet, NULL);
    CHECK(r.r == STOPCHECK_YES, "what is left 13 dB under the talker is not the talker");
    r = run(-30, -40, music, NULL);
    CHECK(r.r == STOPCHECK_YES, "music 10 dB under the voice, the room's term: said");
    r = run(-30, -200, music, NULL);
    CHECK(r.r == STOPCHECK_NO, "the same without the room's level: its beats pass for the voice (why the term)");
    r = run(-30, -40, music_on, NULL);
    CHECK(r.r == STOPCHECK_NO, "music 10 dB under the voice, the voice going on: a request");
    r = run(-30, -60, goes_on, vad_none);
    CHECK(r.r == STOPCHECK_YES, "Amazon's VAD says no speech after it: not the voice, whatever its level");
    r = run(-30, -60, goes_on, vad_word);
    CHECK(r.r == STOPCHECK_YES, "Amazon's VAD: speech only in the word");
    r = run(1, -60, goes_on, NULL);
    CHECK(r.r == STOPCHECK_YES && r.ms == STOPCHECK_QUIET_MS, "the talker's level not known: said, %d ms after", r.ms);
    r = run(-30, -60, last_moment, NULL);
    CHECK(r.r == STOPCHECK_YES && r.ms <= STOPCHECK_END_MS + STOPCHECK_QUIET_MS + 2 * FMS, "an answer within %d ms", STOPCHECK_END_MS + STOPCHECK_QUIET_MS + 2 * FMS);

    CHECK(fabsf(stopcheck_floor("alexa-de-DE") - 0.70f) < 1e-6, "alexa-de-DE's floor");
    CHECK(stopcheck_floor("alexa") == 0 && stopcheck_floor("echo-de-DE") == 0 && stopcheck_floor("") == 0 && stopcheck_floor(NULL) == 0,
          "no floor for the others");
    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
