/* The wake sound only after a pause: see wakeauto.h. */
#include "wakeauto.h"
#include <math.h>

#define FRAME 160                       /* 10 ms */
#define MARGIN_DB 15.0f                 /* under the talker's level that still counts as the talker */
#define OVER_FLOOR_DB 6.0f
#define SPEECH_FRAMES 8                 /* 80 ms of speech within the wait: the talker went on */
/* The word's tail first: its last vowel and the room's reverb stay over the line for 90-150 ms after the aligned end,
 * Amazon's VAD says speech for 130-210 ms (a German "Alexa" from 3 m, 12 runs of micAsr, issue #313), and counted as
 * speech they took every pause for the talker going on (0 of 5).  So frames count only once the level was under the
 * line for TAIL_QUIET frames (the reporter's replay of wakeauto.c: 4 -> 12 of 12 right).  How long a tail lasts says
 * little (a vowel 5 dB over the talker's rms in a room of RT60 1 s: 20 dB to the line, 333 ms), and a short command
 * said in one breath is as long as one; what tells them apart is the shape: a tail only falls, the talker going on
 * rises at the next syllable.  RISE_FRAMES frames RISE_DB over the lowest the tail came to end it as the talker, and
 * count from there.  At TAIL_MAX counting starts afresh whatever the level (a rippling tail can hover at the line past
 * it and was not to count; a talker who never rose counts from there, decided 480 ms after the word at the soonest).
 * What it cannot tell: one syllable glued to the word that only falls (no rise, then quiet) is a tail by its level:
 * the sound after it, as "on" would have, the request whole.  A tail whose level jumps +-6 dB from frame to frame can rise
 * 8 dB over its low and pass for speech (synthetic: PLAN.md): no sound, as before #313.  Real rooms' ripple is not
 * measured.  Our own sound in the
 * tail is neither speech nor quiet */
#define TAIL_QUIET 3                    /* 30 ms under the line: the tail is over */
#define TAIL_MAX 40                     /* 400 ms */
#define RISE_DB 8.0f                    /* a syllable's onset over the tail's low: reverb ripples +-3 dB a frame */
#define RISE_FRAMES 2

void wakeauto_start(struct wakeauto *w, float talker_db, float floor_db, uint64_t at, uint64_t from, int wait_ms,
                    int (*speech)(uint64_t from, uint64_t to))
{
    w->floor_db = floor_db + OVER_FLOOR_DB;
    w->level_db = talker_db - MARGIN_DB;
    if (w->level_db < w->floor_db) w->level_db = w->floor_db;
    w->frames = w->heard = w->quiet = w->rise = 0;
    w->tail = 1; w->low_db = 0;
    w->wait = (wait_ms + 9) / 10;
    w->acc = 0; w->acc_n = 0;
    w->at = at; w->from = from > at ? from : at;
    w->speech = speech;
    w->state = WAKEAUTO_WAIT;
}

int wakeauto_run(struct wakeauto *w, const int16_t *pcm, size_t n, int own)
{
    if (w->state != WAKEAUTO_WAIT) return 0;
    for (size_t i = 0; i < n; i++, w->at++) {
        if (w->at < w->from) continue;                  /* the word itself: neither speech nor the wait */
        w->acc += (double)pcm[i] * pcm[i];
        if (++w->acc_n < FRAME) continue;
        double db = 10 * log10(w->acc / FRAME / (32768.0 * 32768.0) + 1e-10);
        w->acc = 0; w->acc_n = 0;
        w->frames++;
        int speech = !own && db >= w->floor_db
                     && (db >= w->level_db || (w->speech && w->speech(w->at + 1 - FRAME, w->at + 1) == 1));
        if (w->tail) {                                  /* the word's tail: its speech counts only from a rise */
            if (own) w->rise = 0;                       /* our own sound: time, neither speech nor quiet nor a rise */
            else {
                if (speech) { w->quiet = 0; w->heard++; } else w->quiet++;
                w->rise = speech && db >= w->low_db + RISE_DB ? w->rise + 1 : 0;
                if (db < w->low_db) w->low_db = (float)db;     /* 0 to start with: any frame is under it */
            }
            if (w->rise >= RISE_FRAMES) { w->tail = 0; w->heard = w->rise; }    /* it rose again: the talker, from here */
            else if (w->quiet >= TAIL_QUIET || w->frames >= TAIL_MAX) w->tail = w->heard = 0;   /* it was the word's */
            if (!w->tail && w->heard >= SPEECH_FRAMES) { w->at++; return w->state = WAKEAUTO_SPEECH; }
        } else if (speech && ++w->heard >= SPEECH_FRAMES) {
            w->at++;
            return w->state = WAKEAUTO_SPEECH;
        }
        if (w->frames >= w->wait) { w->at++; return w->state = WAKEAUTO_PAUSE; }
    }
    return 0;
}
