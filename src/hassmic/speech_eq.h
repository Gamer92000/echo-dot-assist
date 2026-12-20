#ifndef HASSMIC_SPEECH_EQ_H
#define HASSMIC_SPEECH_EQ_H

/* Three biquads for the non-media reply queue. No change to the stock mixer,
 * its echo-cancellation reference or the Bluetooth/Sendspin music streams.
 * Coefficients and histories belong to a single playback thread and stream. */
#include <math.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define SPEECH_EQ_CHANNELS 8
struct speech_eq_biquad {
    double b0, b1, b2, a1, a2;
    double z1[SPEECH_EQ_CHANNELS], z2[SPEECH_EQ_CHANNELS];
};
struct speech_eq {
    struct speech_eq_biquad band[3];
    double headroom;
    unsigned channels, channel;
    int active;
};

/* Standard low shelf (200 Hz), peaking mid (1 kHz, Q=.8), high shelf
 * (2.5 kHz). Slope 1 on shelves. All coefficients normalized by a0. */
static inline void speech_eq_band(struct speech_eq_biquad *b, unsigned rate, int band, int db)
{
    if (!db) { b->b0 = 1; return; }
    double f = band == 0 ? 200 : band == 1 ? 1000 : 2500;
    if (f > 0.4 * rate) f = 0.4 * rate;
    double w = 6.283185307179586 * f / rate, c = cos(w), sn = sin(w);
    double A = pow(10.0, db / 40.0), a0;
    if (band == 1) {
        double al = sn / 1.6;
        b->b0 = 1 + al * A; b->b1 = -2 * c; b->b2 = 1 - al * A;
        a0 = 1 + al / A; b->a1 = -2 * c; b->a2 = 1 - al / A;
    } else {
        double k = sqrt(2 * A) * sn, ap = A + 1, am = A - 1;
        if (band == 0) {
            b->b0 = A * (ap - am * c + k);
            b->b1 = 2 * A * (am - ap * c);
            b->b2 = A * (ap - am * c - k);
            a0 = ap + am * c + k; b->a1 = -2 * (am + ap * c); b->a2 = ap + am * c - k;
        } else {
            b->b0 = A * (ap + am * c + k);
            b->b1 = -2 * A * (am + ap * c);
            b->b2 = A * (ap + am * c - k);
            a0 = ap - am * c + k; b->a1 = 2 * (am - ap * c); b->a2 = ap - am * c - k;
        }
    }
    b->b0 /= a0; b->b1 /= a0; b->b2 /= a0; b->a1 /= a0; b->a2 /= a0;
}

static inline void speech_eq_init(struct speech_eq *eq, unsigned rate, unsigned channels, const int db[3])
{
    memset(eq, 0, sizeof *eq);
    if (!channels || channels > SPEECH_EQ_CHANNELS || rate < 8000 || rate > 192000) return;
    eq->channels = channels;
    int boost = 0;
    for (int i = 0; i < 3; i++) {
        int d = db[i] < -6 ? -6 : db[i] > 6 ? 6 : db[i];
        speech_eq_band(&eq->band[i], rate, i, d);
        if (d) eq->active = 1;
        if (d > 0) boost += d;
    }
    /* Leave room for boosts before filtering. The final PCM conversion also
     * saturates any transient overshoot, never wraps. Flat is bit-identical. */
    eq->headroom = pow(10.0, -boost / 20.0);
}

static inline void speech_eq_process(struct speech_eq *eq, int16_t *pcm, size_t samples)
{
    if (!eq->active) return;
    unsigned ch = eq->channel;
    for (size_t i = 0; i < samples; i++) {
        double x = pcm[i] * eq->headroom;
        for (int k = 0; k < 3; k++) {
            struct speech_eq_biquad *b = &eq->band[k];
            double y = b->b0 * x + b->z1[ch];
            b->z1[ch] = b->b1 * x - b->a1 * y + b->z2[ch];
            b->z2[ch] = b->b2 * x - b->a2 * y;
            x = y;
        }
        pcm[i] = (int16_t)(x >= 32767 ? 32767 : x <= -32768 ? -32768 : lrint(x));
        if (++ch == eq->channels) ch = 0;
    }
    eq->channel = ch;
}
#endif
