#include "msbc.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* A stand-in for parec: the same H2 frames and filler seen on Echo 1. */
int main(void)
{
    struct msbc_tx tx; int16_t pcm[MSBC_SAMPLES]; uint8_t frame[MSBC_PACKET], pad[MSBC_PACKET];
    const char *path = getenv("MISTO_TEST_PID_FILE");
    if (path) { FILE *f = fopen(path, "w"); if (!f) return 1; fprintf(f, "%ld\n", (long)getpid()); fclose(f); }
    if (getenv("MISTO_TEST_HOLD")) for (;;) pause();
    msbc_tx_init(&tx); memset(pad, 0, sizeof pad);
    for (int j = 0; j < 200; j++) {
        for (int i = 0; i < MSBC_SAMPLES; i++) pcm[i] = i % 40 < 20 ? 2500 : -2500;
        msbc_tx(&tx, pcm, frame);
        if (fwrite(frame, 1, sizeof frame, stdout) != sizeof frame || fwrite(pad, 1, sizeof pad, stdout) != sizeof pad) break;
    }
    fflush(stdout);
    for (;;) pause();
    return 0;
}
