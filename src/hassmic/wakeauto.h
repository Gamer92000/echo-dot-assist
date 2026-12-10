/* The wake sound only after a pause (setting wake_sound "auto", issue #313).
 *
 * The wake sound's echo lands in the request (issue #82: after the echo canceller as loud as a quiet talker), and
 * someone who says the wake word and goes straight on needs no sound.  Someone who says it and waits (on the sofa,
 * the ring out of sight) does.  So with "auto" a wake word's run starts without the sound and this listens to what
 * follows the word: speech within the wait, no sound at all; none, the sound then, in the pause, while the run goes
 * on.  The run is Home Assistant's as always: its VAD waits 15 s for speech to begin (assist_pipeline vad.py
 * timeout_seconds), so the sound after 1 s leaves time to talk, and nothing here ends or holds back a request.  What
 * a wrong call costs: a sound over speech too quiet to count (as "on" every time), or none in a pause (as "off").
 * So it leans to speech: any 80 ms of it within the wait and no sound.
 *
 * A 10 ms frame is speech when it reaches the talker's level less 15 dB (micend.c's relaxed margin and 3 dB more:
 * vowels peak ~5 dB over the keyword's rms, a command 6 dB quieter than its wake word still gets there), or 6 dB
 * over the room's floor where Amazon's VAD says speech (afemeta.h; none on the PC or where a HAL drops it); never
 * under the floor + 6 dB (a far talker's keyword can be 5 dB over the room: -62 over -67).  Frames with our own
 * sounds in them count as time, not speech.  The word's tail (its last vowel, the room's reverb) is passed over
 * first: counting starts after 30 ms under the line or 400 ms after the word's end, and at once where the level rises
 * 8 dB over the tail's low for two frames (the next syllable: a tail only falls). */
#ifndef WAKEAUTO_H
#define WAKEAUTO_H
#include <stddef.h>
#include <stdint.h>

#define WAKEAUTO_WAIT_MS 1000           /* people pause 200-500 ms after "Alexa," and go on: past that, a pause */

enum { WAKEAUTO_OFF, WAKEAUTO_WAIT, WAKEAUTO_SPEECH, WAKEAUTO_PAUSE };

struct wakeauto {
    int state;
    float level_db, floor_db;           /* a frame at or over level_db is speech; over floor_db with the VAD's yes too */
    int frames, wait, heard;            /* 10 ms frames after from; the wait in frames; speech frames among them */
    int tail, quiet, rise;              /* still in the word's tail (wakeauto.c); frames under the line, risen, in a row */
    float low_db;                       /* the tail's lowest frame so far */
    double acc; int acc_n;              /* the frame being summed */
    uint64_t at, from;                  /* the stream's sample index of the next sample; where the word ended */
    int (*speech)(uint64_t from, uint64_t to);   /* may be NULL: speech in samples [from, to)? 1, 0, -1 not known */
};

/* talker_db: the talker's level (the keyword's rms), floor_db the room's, dBFS.  at: the stream's sample index of the
 * first sample wakeauto_run will get; from: where the wake word ended (frames before it are the word) */
void wakeauto_start(struct wakeauto *w, float talker_db, float floor_db, uint64_t at, uint64_t from, int wait_ms,
                    int (*speech)(uint64_t from, uint64_t to));
/* 16 kHz mono, the level as heard (before the gain); own: our sounds are in it.  WAKEAUTO_SPEECH or WAKEAUTO_PAUSE in
 * the call that decided it (once), else 0 */
int wakeauto_run(struct wakeauto *w, const int16_t *pcm, size_t n, int own);
#endif
