#ifndef REMOTE_MISTO_H
#define REMOTE_MISTO_H
#include "sbc.h"
#include <stddef.h>
#include <stdint.h>

/* Echo 1's Bluetooth PCM carries mSBC packets separated by hardware filler.
 * This is not msbc_rx's loss model: filler must not create artificial silence. */
struct misto_msbc {
    struct sbc decoder;
    uint8_t input[8192];
    size_t used;
    unsigned frames, invalid;
};
void misto_msbc_init(struct misto_msbc *s);
size_t misto_msbc_feed(struct misto_msbc *s, const uint8_t *in, size_t n,
                       int16_t *out, size_t capacity);

/* The remote source is separate from the always-on Echo microphone. */
int misto_remote_begin(void);
void misto_remote_release(void);
int misto_remote_ready(void);
void misto_remote_take(int16_t *out, size_t samples);
void misto_remote_end(void);
#endif
