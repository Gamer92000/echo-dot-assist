#include "speech_eq.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define RATE 24000
static int16_t pcm[RATE], split[RATE];
static double tone(int hz, const int db[3])
{
    struct speech_eq eq;
    speech_eq_init(&eq, RATE, 1, db);
    double before = 0, after = 0;
    for (int i = 0; i < RATE; i++) pcm[i] = (int16_t)lrint(8000 * sin(6.283185307179586 * hz * i / RATE));
    for (int i = RATE / 2; i < RATE; i++) before += (double)pcm[i] * pcm[i];
    speech_eq_process(&eq, pcm, RATE);
    for (int i = RATE / 2; i < RATE; i++) after += (double)pcm[i] * pcm[i];
    return 10 * log10(after / before);
}

int main(void)
{
    const int flat[3] = {0, 0, 0}, bass[3] = {-6, 0, 0}, mid[3] = {0, -6, 0}, high[3] = {0, 0, -6};
    const int boost[3] = {6, 6, 6}, highboost[3] = {0, 0, 6};
    struct speech_eq a, b;
    speech_eq_init(&a, RATE, 2, flat);
    for (int i = 0; i < RATE; i++) pcm[i] = split[i] = (int16_t)(i * 13);
    speech_eq_process(&a, pcm, RATE);
    assert(!memcmp(pcm, split, sizeof pcm));
    assert(tone(50, bass) < -5.5 && tone(6000, bass) > -0.5);
    assert(tone(1000, mid) < -5.5 && tone(50, mid) > -0.5 && tone(6000, mid) > -0.5);
    assert(tone(7000, high) < -5.5 && tone(100, high) > -0.5);
    assert(tone(7000, highboost) - tone(100, highboost) > 5.5);
    printf("Flat is bit-identical; bass, midrange and treble correctly shaped; boost headroom OK\n");
    speech_eq_init(&a, RATE, 2, boost);
    speech_eq_init(&b, RATE, 2, boost);
    for (int i = 0; i < RATE; i++) pcm[i] = split[i] = i % 2 ? 0 : (int16_t)((i * 191) % 65536 - 32768);
    speech_eq_process(&a, pcm, RATE);
    for (int i = 0; i < RATE; i += 127) speech_eq_process(&b, split + i, RATE - i < 127 ? (size_t)(RATE - i) : 127);
    assert(!memcmp(pcm, split, sizeof pcm));
    for (int i = 1; i < RATE; i += 2) assert(pcm[i] == 0);
    printf("Stereo isolation, irregular chunk boundaries and full-scale input OK\n");
    speech_eq_init(&a, 0, 1, boost);
    memcpy(split, pcm, sizeof pcm);
    speech_eq_process(&a, pcm, RATE);
    assert(!memcmp(pcm, split, sizeof pcm));
    for (unsigned rate = 8000; rate <= 192000; rate *= 2) {
        speech_eq_init(&a, rate, 1, boost);
        for (int i = 0; i < RATE; i++) pcm[i] = i & 1 ? 32767 : -32768;
        speech_eq_process(&a, pcm, RATE);
        for (int j = 0; j < 3; j++) assert(isfinite(a.band[j].z1[0]) && isfinite(a.band[j].z2[0]));
    }
    puts("Invalid format safely bypassed; filter state finite across sample rates");
}
