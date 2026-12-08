/* The wake sound only after a pause: see wakeauto.h. */
#include "wakeauto.h"
#include <math.h>

#define FRAME 160                       /* 10 ms */
#define MARGIN_DB 15.0f                 /* under the talker's level that still counts as the talker */
#define OVER_FLOOR_DB 6.0f
#define SPEECH_FRAMES 8                 /* 80 ms of speech within the wait: the talker went on */

void wakeauto_start(struct wakeauto *w, float talker_db, float floor_db, uint64_t at, uint64_t from, int wait_ms,
                    int (*speech)(uint64_t from, uint64_t to))
{
    w->floor_db = floor_db + OVER_FLOOR_DB;
    w->level_db = talker_db - MARGIN_DB;
    if (w->level_db < w->floor_db) w->level_db = w->floor_db;
    w->frames = w->heard = 0;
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
        if (!own && db >= w->floor_db
            && (db >= w->level_db || (w->speech && w->speech(w->at + 1 - FRAME, w->at + 1) == 1))
            && ++w->heard >= SPEECH_FRAMES) {
            w->at++;
            return w->state = WAKEAUTO_SPEECH;
        }
        if (w->frames >= w->wait) { w->at++; return w->state = WAKEAUTO_PAUSE; }
    }
    return 0;
}
