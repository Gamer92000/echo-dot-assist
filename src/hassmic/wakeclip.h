/* Wake word clips (issue #356): what the wake word engine was fed before each wake word it took, and before each of
 * Amazon's near misses, kept on the Echo for the owner to download from the settings page and train false wakes away.
 * Setting wake_clips (off).  See wakeclip.c. */
#ifndef WAKECLIP_H
#define WAKECLIP_H
#include <stddef.h>
#include <stdint.h>

#define WAKECLIP_BEFORE_S 7     /* seconds before the word's end; main.c's ring holds 8 */
#define WAKECLIP_AFTER_MS 500   /* and after it */
#define WAKECLIP_MAX 50         /* clips kept, the oldest dropped first */
#define WAKECLIP_DAYS 7         /* and none older than that (where the clock is set) */

enum wakeclip_kind { WAKECLIP_DETECTED, WAKECLIP_NEAR_MISS };

/* The folder (state/wakeclips) read and tidied, the writer thread started.  main(), before settings_load */
void wakeclip_start(void);
/* -1: asks.  Off: nothing new is kept (the clips there stay until deleted or too old) */
int wakeclip_enable(int v);
/* A detection (or a near miss) whose word ended at sample END of the engine's stream, by slot, with the word's name;
 * KEEP 0 (muted, off): no clip.  Any thread.  The clip's id, 0 for none */
unsigned wakeclip_mark(enum wakeclip_kind kind, int slot, uint64_t end, const char *word, int keep);
/* The capture thread, after each block went into the ring (RING, LEN samples, N fed so far): a clip whose end has
 * come is copied out of it here and written by the writer thread */
void wakeclip_feed(const int16_t *ring, size_t len, uint64_t n);
/* What came of the wake word that ended at sample END (core_wake_events: no_speech, rejected, answered_elsewhere): onto
 * that detection's own clip, if it has one with no outcome yet.  By the end, not by the last mark: a wake word heard
 * again while a run listens, or while its round runs, starts nothing, and the run's outcome is the first one's (a
 * review of d3e760da, 1).  END 0 (the button, a follow-up): none.  Any thread, core_lock held or not: no flash, no disk */
void wakeclip_outcome(uint64_t end, const char *event);

/* The settings page (web.c): the list as JSON into O (0 if it does not fit), a clip as a WAV (malloc'd, NULL: none),
 * every clip deleted (0, -1) */
size_t wakeclip_json(char *o, size_t cap);
unsigned char *wakeclip_wav(unsigned id, size_t *n);
int wakeclip_delete_all(void);
#endif
