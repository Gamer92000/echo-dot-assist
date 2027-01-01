/* Whether the "stop" an Amazon wake word model reported was said (issue #395).  Its models listen for "stop" in the ~2 s
 * after the wake word and also hear it in commands nobody said it in: on the speech corpus (tools/wakealign/
 * corpus_eval.py, stock Pryon under qemu) alexa-de-DE reported it after 57 of 226 German requests without it, and with
 * music 10 or 20 dB under the voice mixed in after 36 and 40 (aus, Licht aus, lauter, wie spät ist es, schalte die
 * Heizung auf zweiundzwanzig Grad ...).  The firmware's en-US model did so after 3 of 327, amazon-de-DE,
 * computer-de-DE/-en-US, echo-de-DE/-en-US, ziggy-de-DE after none (75 real ones among them).  Acted on, it paused
 * the music, and over a reply or a ring (which the wake word had already cut) it dropped the request.
 *
 * Two things tell a said "stop" from the rest, both the Echo's own (no speech to text: over music it misses the one
 * word, issue #51):
 *   - "stop" is one word: the talker's voice ends within STOPCHECK_END_MS of the keyword's detection.  Every one of
 *     the 86 real ones on the corpus ended by then (alexa-de-DE detects before the word's end, up to 603 ms; the
 *     others by 350 ms), with or without music; of the false ones only the short commands do.
 *   - alexa-de-DE's own score: its false ones scored 0.40 to 0.83 (its threshold is 0.40), the real ones 0.49 to 0.99.
 *     At 0.70 (stopcheck_floor) and the voice ending: 7 of its 10 real ones acted on with music, 1 or 2 of 236
 *     requests without "stop" (none without music); the others are left to Home Assistant's transcript (a bare "stop"
 *     still pauses, main.c core_transcript).  Floors only for models measured to need one.
 * The voice: 20 ms frames within STOPCHECK_MARGIN_DB of the wake word's level (the talker's, as micend.c), unless
 * Amazon's DNN VAD says no speech there. */
#ifndef STOPCHECK_H
#define STOPCHECK_H
#include <stdint.h>

#define STOPCHECK_RATE      16000
#define STOPCHECK_END_MS    750     /* the voice after this (from the detection) is a request going on */
#define STOPCHECK_QUIET_MS  300     /* quiet this long after the voice ended: it said "stop" */
#define STOPCHECK_MARGIN_DB 12.0f   /* under the talker's level: still the talker */
#define STOPCHECK_FLOOR_DB  6.0f    /* over the room before the wake word: not the room */
#define STOPCHECK_FRAME     320     /* 20 ms */

enum { STOPCHECK_WAIT, STOPCHECK_YES, STOPCHECK_NO };

/* The least score MODEL's (a model set's name, e.g. "alexa-de-DE") "stop" is acted on at; 0 where none is needed */
float stopcheck_floor(const char *model);

struct stopcheck {
    uint64_t det;           /* the keyword's detection, in samples fed to the engine (the ring's count) */
    uint64_t voice_end;     /* the end of the last frame of voice seen, det at first */
    float talker_db;        /* the wake word's level, dBFS; > 0: not known (every frame is quiet) */
    float floor_db;         /* the room's before the wake word, dBFS; -200 where not known */
};
void stopcheck_start(struct stopcheck *c, uint64_t det, float talker_db, float floor_db);
/* One frame [A, A + n) after det: DB its level (dBFS), VAD Amazon's word on it (1 speech, 0 none, -1 not known).
 * STOPCHECK_YES once the voice ended in time and stayed quiet, STOPCHECK_NO once it goes on past the end */
int stopcheck_frame(struct stopcheck *c, uint64_t a, uint64_t n, float db, int vad);
#endif
