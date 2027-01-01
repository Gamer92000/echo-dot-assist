/* A pause after the wake word, shortened (setting wake_word_in_request, issue #349).
 *
 * With the word in the request and Home Assistant not told how long it is (its WAKE_WORD_AUDIO subscription comes only
 * with its own wake word check, voice_support), its VAD hears the word as the command's start: 0.3 s of speech is
 * enough (assist_pipeline vad.py speech_seconds), and from there 0.7 s of silence in all, short gaps added up, ends the
 * command.  "Alexa", a breath, "wie spät ist es": the request ended in the breath, speech to text got "Alexa" alone.
 * Without the word the same pause is silence before any command, which that VAD waits 15 s through.  HA's own classes
 * on 300 of the speech corpus's requests with the pause stretched (pymicro-vad, VoiceCommandSegmenter): a 0.8 s pause
 * cut 29 of them, 1.2 s 214.
 *
 * So the pause is played faster, in order, by how sure the caller is that each 10 ms of it is no voice (its level over
 * the room's floor, Amazon's DNN VAD, our own sounds: main.c pause_conf): any frame that may be voice (PAUSEMOVE_SURE
 * or more) holds everything from PAUSEMOVE_BEHIND after it to PAUSEMOVE_AHEAD before it at 1x, eased off over
 * PAUSEMOVE_EASE beyond, and a frame less sure slows its own neighbourhood as far as it is sure; so whatever is voice
 * or near it goes out as it was, sample for sample, the room the caller is sure of is left out, and what it is unsure
 * of in between goes faster by as much.  Left out = whole 10 ms frames, a 5 ms crossfade at each join
 * (the room is noise: no pitch to keep).  Where the caller is
 * wrong about a frame (a fading -s, a soft onset taken for the room) that frame plays a little faster in its place,
 * never out of order (the first build moved the pause's middle ahead of the word: a misjudged "s" of the command would
 * have gone out before the word).
 *
 * Fed with the stream as Home Assistant gets it (after the gain), in order; each frame's confidence asked by its place
 * in the capture.  Out of order (earsup's jump, the ring overrun) the caller flushes first. */
#ifndef PAUSEMOVE_H
#define PAUSEMOVE_H
#include <stddef.h>
#include <stdint.h>

#define PAUSEMOVE_FRAME 160                 /* 10 ms */
/* frames: what may be voice holds a frame at 1x this far after it (the word's fading end) and before it (a command's
 * soft onset: s, sch, the closure before a p), then eases off.  Measured (PLAN.md #349): nothing left out inside a
 * word in 2013 + 1427 requests with a pause, the nearest 105 ms before the command */
#define PAUSEMOVE_BEHIND 20
#define PAUSEMOVE_AHEAD 25
#define PAUSEMOVE_EASE 5
#define PAUSEMOVE_FAR (PAUSEMOVE_AHEAD + PAUSEMOVE_EASE)    /* the look ahead */
#define PAUSEMOVE_SURE 50                   /* confidence (0-100) from which a frame may be voice; under it the share of
                                             * frames kept is (confidence / SURE)^2: 25 = 1 in 4, 0 none */
#define PAUSEMOVE_FADE 80                   /* samples of crossfade at a join */
#define PAUSEMOVE_ONSET 3                   /* frames of voice in a row after a pause: the command, shortening ends */
/* only a pause that begins (its first frame under SURE) within this of the word's end as found: the room after a
 * short command said in one breath ("Alexa, on.") is no pause before a command, and shortened it would hold back Home
 * Assistant's end of the request by as much.  Voice after the word (ONSET frames) ends a pause begun before it.
 * Measured on the corpus with the chain's own answers (PLAN.md #349): 100 to 200 ms shorten the same 3 of 2776 one
 * breath requests (each where the word's end was found after the command) and 86 % of the pauses; 250 ms 11, 300 ms 26.
 * The word's end as found is up to ~170 ms early in a pause (p5) */
#ifndef PAUSEMOVE_LOOK
#define PAUSEMOVE_LOOK (16000 * 200 / 1000)
#endif
/* ...and is looked for from 0.4 s ahead of it: the aligner's answer is the middle of the pause it found (wakealign.c:
 * anywhere in a pause was right for a replay from there), up to ~0.35 s into it; the word's own frames hold every
 * frame near them at 1x */
#define PAUSEMOVE_BACK (16000 * 400 / 1000)
#define PAUSEMOVE_SPAN (16000 * 5 / 2)      /* shortened at most this far after the word's end as found: nothing said,
                                             * Home Assistant's VAD times out on the room nearly as soon as without */
/* conf() of a frame with our own sound in it (the wake sound, its echo): the level says nothing there, and a talker
 * may go on under it and end under it: voice, everywhere.  Kept, with the margins (the room after the sound once stood
 * for the frames under it, and "an" of "Alexa, Licht an" said through the wake sound was left out: the review's
 * catch), and it ends a pause as a word would: "Alexa", a comma's breath, "turn on the light" under the 0.65 s sound,
 * the room after it, looks like a pause there, and shortened Home Assistant's end of it came up to 2 s later.  So the
 * wake sound in the pause (On: it begins ~0.1-0.3 s after the word) leaves the pause as it was; one that comes later
 * (after an arbitration round) ends the shortening begun before it.  Not so Automatic's, after 1 s of quiet: Home
 * Assistant gets silence for it, so main.c says 0 (pause_conf) and the pause is shortened through it */
#define PAUSEMOVE_OWN (-1)
#define PAUSEMOVE_BUF 8192                  /* held: PAUSEMOVE_FAR frames and the one coming */
#define PAUSEMOVE_RING 128                  /* confidences kept, frames (> FAR + BEHIND + EASE + 2) */

enum { PAUSEMOVE_OFF, PAUSEMOVE_ON, PAUSEMOVE_DONE };

struct pausemove {
    int state;
    uint64_t at;                            /* the capture's index of the first sample put */
    uint64_t in;                            /* ...of the next sample put */
    int64_t look_f, begin_f, span_f;        /* frames (from at): looked at from look_f; a pause begun before begin_f,
                                             * shortened up to span_f */
    int64_t run;                            /* the first frame of the quiet run under way (under SURE), or -1 */
    int64_t fd, fn;                         /* the next frame to go out; the next frame whose confidence is asked */
    uint8_t conf[PAUSEMOVE_RING];           /* by frame number */
    int16_t buf[PAUSEMOVE_BUF];             /* the samples from frame fd's first on */
    size_t n;
    int found, voiced;                      /* a frame went faster than 1x was asked; frames of voice in a row */
    double acc;                             /* frames owed: one goes out each time it reaches 1 */
    int dropping;                           /* frames are being left out: the next one out joins on with cont */
    int16_t cont[PAUSEMOVE_FADE];           /* what followed the last frame out (the first frame left out's start) */
    uint64_t removed;                       /* samples left out */
    int (*conf_of)(void *arg, uint64_t from, uint64_t to);  /* the frame [from, to): 0-100 voice, or PAUSEMOVE_OWN */
    void (*out)(void *arg, const int16_t *pcm, size_t n);   /* on to Home Assistant */
    void *arg;
};

/* at: the capture's index of the first sample pausemove_put will get (the replay's start, ahead of the word); look:
 * where the word ends as found (main.c talker_from) */
void pausemove_start(struct pausemove *p, uint64_t at, uint64_t look,
                     int (*conf_of)(void *arg, uint64_t from, uint64_t to),
                     void (*out)(void *arg, const int16_t *pcm, size_t n), void *arg);
/* the pause is known to go on (Automatic's wake sound plays in it): shortened up to `to`, not only PAUSEMOVE_SPAN */
void pausemove_extend(struct pausemove *p, uint64_t to);
/* the stream's next n samples; out() gets what goes now (done: everything at once).  The k-th sample put is taken for
 * the capture's at + k: the chain before it (earsup, RNNoise, the gain) delays but never drops or reorders while
 * shortening runs; where it would (earsup's jump, the ring overrun) the caller flushes first.  RNNoise's delay (~a
 * frame) is within NEAR */
void pausemove_put(struct pausemove *p, const int16_t *pcm, size_t n);
/* the run's audio ends here (the Echo heard the end), or the stream no longer matches the capture: what is held goes,
 * in order, as it was; then done */
void pausemove_flush(struct pausemove *p);
/* the run is over: what is held is dropped */
static inline void pausemove_stop(struct pausemove *p) { p->state = PAUSEMOVE_OFF; p->n = 0; }
static inline int pausemove_active(const struct pausemove *p) { return p->state == PAUSEMOVE_ON; }
#endif
