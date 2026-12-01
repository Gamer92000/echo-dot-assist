/* Ambient noise level: the AFE metadata records (afemeta.h) every 128-sample
 * frame of the micAsr stream carries the frame's level in dBFS.  Fed from the
 * capture thread; a slow EMA becomes the sensor, dB relative to full scale
 * (0 is clipping, a quiet room reads about -80 .. -60).  Frames the Echo's own
 * playback or the mic mute mark are left out.  The value is only what the
 * wake word hears: no absolute sound pressure. */
#ifndef AMBNOISE_H
#define AMBNOISE_H

#include <stdint.h>

int   ambnoise_present(void);                /* board.afe_meta: the micAsr stream carries records; probed once */
void  ambnoise_start(void (*changed)(void)); /* changed(): ambnoise_db() changed, no locks */
int   ambnoise_enable(int set);              /* -1: query */
void  ambnoise_feed(const int16_t *s, int n); /* capture thread: the micAsr samples, with their metadata bits */
float ambnoise_db(void);                     /* NAN while off or before the first frames */

/* The filter, pure for tests (tests/unit/ambnoise_test.c): one 128-sample
 * frame's level in.  skip: playback/mute frame, its level not the room's.
 * Returns the new EMA. */
float ambnoise_filter(float ema, int valid, float rms_db);

#endif
