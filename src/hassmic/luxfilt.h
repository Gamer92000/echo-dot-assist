/* The light sensor's readings on their way to Home Assistant (proto_esphome.c light_thread; tests/unit/lux_test.c). */
#ifndef LUXFILT_H
#define LUXFILT_H
#include <stdlib.h>

/* What goes to Home Assistant (proto_esphome.c light_thread): the median of the last LUX_WINDOW one-second readings, so
 * a lone wrong one (a 0, a spike) never gets out and a light switched on shows within 3 s; then only a change of 20 %
 * (at least 2 lx), or any change after LUX_DRIFT_S.  Before (10 %, at least 1 lx, any change after a minute) a room at
 * 24-27 lx sent a value every few seconds and made Illuminance the second largest entity of a recorder within a week
 * (forum, 2026-12-23): the sensors' own flicker is a few lux at that level, and lux are seen on a log scale anyway. */
#define LUX_WINDOW  5
#define LUX_DRIFT_S 600
struct lux_filter { float v[LUX_WINDOW]; int n, at; };

static inline int lux_cmp(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* a reading in (NAN: none this second, which counts as one); the median of the window's readings when at least 3 of the
 * LUX_WINDOW are there, else NAN */
static inline float lux_filter_put(struct lux_filter *f, float lux)
{
    float s[LUX_WINDOW]; int k = 0;
    f->v[f->at] = lux; f->at = (f->at + 1) % LUX_WINDOW; if (f->n < LUX_WINDOW) f->n++;
    for (int i = 0; i < f->n; i++) if (f->v[i] == f->v[i]) s[k++] = f->v[i];
    if (k < 3) return 0.0f / 0.0f;
    qsort(s, k, sizeof s[0], lux_cmp);
    return k % 2 ? s[k / 2] : (s[k / 2 - 1] + s[k / 2]) / 2;
}

/* whether LUX (filtered) goes out, SENT having gone out AGE_S seconds ago (NAN: nothing sent yet) */
static inline int lux_send(float lux, float sent, long age_s)
{
    float d;
    if (lux != lux) return 0;
    if (sent != sent) return 1;
    d = lux > sent ? lux - sent : sent - lux;
    return d >= (sent / 5 > 2 ? sent / 5 : 2) || (d > 0 && age_s >= LUX_DRIFT_S);
}

#endif
