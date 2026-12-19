/* The wake word's score with this Echo's own sound taken out (issue #395; main.c afe_score, wake_score).
 *
 * The arbitration score is the wake word's signal to noise, voice energy over the room's in the half second before it
 * (dB x 100).  An Echo that plays music hears what its echo canceller leaves of it in both, and in a quiet room that
 * residue is most of the "room": its score comes out lower than its distance to the talker deserves, and an Echo
 * farther away answers.  Most of what is said to a playing Echo is about the music ("Alexa, lauter", "Alexa, stop"),
 * and only the Echo that plays can tell its own transcript from the keyword's false "stop" (main.c stop_held).
 *
 * Not a priority: an Echo that barely heard the word must not win over one the talker stands next to.  So the music's
 * share is measured and taken out of both energies: each Echo learns its quiet room, the room energy at wake words
 * heard while nothing of its own plays (SB_LEARN_N of them before it is used; down quickly, up slowly, so a talker or
 * the TV before a wake word does not lift it much), and at a wake word over its own sound the excess over that is the
 * sound: score = (voice - SB_MARGIN x excess) / quiet.  Only where the voice stood SB_MIN_HEARD over the music as
 * heard: an Echo that barely heard the talker (its "voice" mostly the music) keeps its score, and the margin keeps
 * the music's own ups and downs from passing for voice.  Never lower than as heard, never more than SB_CAP higher:
 * what is over the quiet room while it plays need not all be its music (a TV in its room), and an Echo in the same
 * room hears that music without cancelling it (not measured on Echos yet: PLAN.md).
 * Per source: the front end's energies (SB_AFE) and the mic stream's levels (SB_RING) are on scales of their own.
 * Nothing to set or measure per Echo; kept in a state file over restarts (written at most once a minute, never on
 * the caller's thread: the capture thread scores the mic stream).  A reading of no room at all is not learnt, and
 * one far under the quiet room moves it SB_DOWN_MAX at most. */
#ifndef SCOREBIAS_H
#define SCOREBIAS_H

enum { SB_AFE, SB_RING, SB_SOURCES };
#define SB_CAP       600    /* dB x 100: at most this much above the score as heard */
#define SB_MIN_HEARD 300    /* dB x 100: the voice over the music as heard, for any correction */
#define SB_MARGIN    1.5    /* the music's share taken out of the voice window: this times what it was before */
#define SB_LEARN_N   3      /* quiet wake words before the quiet room is used */

/* The score (dB x 100) for VOICE and AMBIENT energies of SRC; PLAYING: this Echo's own sound was on while they were
 * measured.  Not playing: the quiet room learnt from AMBIENT.  *HEARD (may be NULL) the score as heard.  Thread-safe. */
int  scorebias_score(int src, double voice, double ambient, int playing, int *heard);
/* The quiet rooms from PATH (none: learnt anew); the file is written there at each change ("<src> <dB x 100> <n>") */
void scorebias_load(const char *path);

#endif
