/* On an Echo 1: the vendor backend, real helper, and synthetic 16 kHz PCM. */
#include "wake.h"
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

static uint64_t position;
static atomic_int hits;
uint64_t wake_fed(void) { return position; }
static void heard(int slot, const char *word, uint64_t begin, uint64_t end) {
    if (slot == 0 && !strcmp(word, "ALEXA") && end > begin) {
        atomic_fetch_add(&hits, 1);
        printf("detected %s %llu-%llu\n", word, (unsigned long long)begin, (unsigned long long)end);
    }
}
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    signal(SIGPIPE, SIG_IGN); signal(SIGCHLD, SIG_IGN);
    for (int pass = 0; pass < 2; pass++) {
        FILE *f = fopen(argv[2], "rb"); int16_t pcm[800]; size_t n;
        if (!f || wake_vendor.open(0, argv[1], heard)) return 3;
        position = 0; atomic_store(&hits, 0);
        while ((n = fread(pcm, sizeof pcm[0], 800, f))) {
            wake_vendor.feed(0, pcm, n); position += n; usleep((unsigned)(n * 1000000 / 16000));
        }
        fclose(f); sleep(2); wake_vendor.close(0);
        printf("pass %d: %d detections\n", pass + 1, atomic_load(&hits));
        if (atomic_load(&hits) < 1) return 4;
    }
    return 0;
}
