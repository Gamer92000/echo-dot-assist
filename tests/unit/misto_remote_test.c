#include "remote_misto.h"
#include "msbc.h"
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    enum { FRAMES = 200 };
    struct msbc_tx tx; struct misto_msbc rx;
    int16_t input[MSBC_SAMPLES], out[(FRAMES + 4) * MSBC_SAMPLES];
    uint8_t bytes[FRAMES * MSBC_PACKET * 2];
    msbc_tx_init(&tx); misto_msbc_init(&rx);
    for (int j = 0; j < FRAMES; j++) {
        for (int i = 0; i < MSBC_SAMPLES; i++) input[i] = i % 40 < 20 ? 2500 : -2500;
        msbc_tx(&tx, input, bytes + j * MSBC_PACKET * 2);
        memset(bytes + j * MSBC_PACKET * 2 + MSBC_PACKET, 0, MSBC_PACKET);
    }
    size_t written = 0;
    for (size_t i = 0; i < sizeof bytes;) {
        size_t n = (i * 13 + 19) % 103 + 1;
        if (n > sizeof bytes - i) n = sizeof bytes - i;
        written += misto_msbc_feed(&rx, bytes + i, n, out + written,
                                   sizeof out / sizeof *out - written);
        i += n;
    }
    if (rx.frames != FRAMES || rx.invalid || written != FRAMES * MSBC_SAMPLES) {
        fprintf(stderr, "frames=%u invalid=%u samples=%zu\n", rx.frames, rx.invalid, written);
        return 1;
    }
    long long power = 0;
    for (size_t i = 0; i < written; i++) power += out[i] < 0 ? -out[i] : out[i];
    if (power / (long long)written < 1000) { fprintf(stderr, "decoded audio too quiet\n"); return 1; }
    printf("ok: %u frames decoded without filler becoming silence\n", rx.frames);
    /* A damaged or interrupted remote may send arbitrary bytes after a valid
     * H2 header. Exercise them without ever reading past a complete frame. */
    misto_msbc_init(&rx);
    unsigned random = 0x12345678;
    uint8_t damaged[MSBC_PACKET];
    for (int j = 0; j < 5000; j++) {
        for (size_t i = 0; i < sizeof damaged; i++) { random = random * 1664525u + 1013904223u; damaged[i] = random >> 24; }
        damaged[0] = 1; damaged[1] = 8; damaged[2] = 0xad;
        size_t k = misto_msbc_feed(&rx, damaged, sizeof damaged, out, sizeof out / sizeof *out);
        if (k > sizeof out / sizeof *out) return 1;
    }
    if (!rx.invalid) { fprintf(stderr, "invalid frames were not detected\n"); return 1; }
    printf("ok: interrupted and malformed frames handled safely\n");
    if (argc > 1) {
        signal(SIGCHLD, SIG_IGN);       /* same child lifetime rules as hassmic */
        char path[] = "/tmp/misto-remote-pid.XXXXXX";
        int temp = mkstemp(path);
        if (temp < 0) return 1;
        close(temp); unlink(path);
        setenv("MISTO_TEST_PID_FILE", path, 1);
        setenv("MISTO_PAREC", argv[1], 1);
        if (!misto_remote_begin()) { fprintf(stderr, "worker did not start\n"); return 1; }
        for (int i = 0; i < 100 && !misto_remote_ready(); i++) usleep(20000);
        if (!misto_remote_ready()) { fprintf(stderr, "worker did not deliver audio\n"); misto_remote_end(); return 1; }
        misto_remote_take(out, 800);
        long long amount = 0;
        for (int i = 0; i < 800; i++) amount += out[i] < 0 ? -out[i] : out[i];
        if (amount < 100000) { fprintf(stderr, "worker delivered silence\n"); misto_remote_end(); return 1; }
        misto_remote_release(); misto_remote_end();
        memset(out, 1, 800 * sizeof *out); misto_remote_take(out, 800);
        for (int i = 0; i < 800; i++) if (out[i]) { fprintf(stderr, "audio remained after end\n"); return 1; }
        FILE *f = fopen(path, "r"); long child = 0;
        if (!f || fscanf(f, "%ld", &child) != 1 || child <= 1) { if (f) fclose(f); unlink(path); return 1; }
        fclose(f); unlink(path);
        int gone = 0;
        for (int i = 0; i < 100; i++) {
            if (kill((pid_t)child, 0) < 0 && errno == ESRCH) { gone = 1; break; }
            usleep(20000);
        }
        if (!gone) { fprintf(stderr, "worker left its audio process running\n"); return 1; }
        printf("ok: worker delivers decoded audio, clears its queue and stops its child\n");
        /* A source that never delivers data must stop on release too. */
        char path2[] = "/tmp/misto-remote-held.XXXXXX";
        temp = mkstemp(path2); if (temp < 0) return 1;
        close(temp); unlink(path2);
        setenv("MISTO_TEST_PID_FILE", path2, 1);
        setenv("MISTO_TEST_HOLD", "1", 1);
        int started = 0;
        for (int i = 0; i < 100 && !started; i++) { started = misto_remote_begin(); if (!started) usleep(20000); }
        if (!started) { fprintf(stderr, "worker could not restart\n"); return 1; }
        for (int i = 0; i < 100 && access(path2, F_OK); i++) usleep(20000);
        f = fopen(path2, "r"); child = 0;
        if (!f || fscanf(f, "%ld", &child) != 1 || child <= 1) { if (f) fclose(f); unlink(path2); misto_remote_end(); return 1; }
        fclose(f); unlink(path2);
        if (misto_remote_ready()) { fprintf(stderr, "empty source became ready\n"); misto_remote_end(); return 1; }
        misto_remote_release();
        gone = 0;
        for (int i = 0; i < 150; i++) {
            if (kill((pid_t)child, 0) < 0 && errno == ESRCH) { gone = 1; break; }
            usleep(20000);
        }
        misto_remote_end();
        if (!gone) { fprintf(stderr, "silent source survived release\n"); return 1; }
        printf("ok: release stops a silent audio source\n");
        /* Repeated short presses and dropped transports must not leave a
         * child behind or permanently block the next session. */
        for (int attempt = 0; attempt < 12; attempt++) {
            char path3[] = "/tmp/misto-remote-repeat.XXXXXX";
            temp = mkstemp(path3); if (temp < 0) return 1;
            close(temp); unlink(path3); setenv("MISTO_TEST_PID_FILE", path3, 1);
            started = 0;
            for (int i = 0; i < 100 && !started; i++) { started = misto_remote_begin(); if (!started) usleep(20000); }
            if (!started) { fprintf(stderr, "repeat %d: worker stuck\n", attempt); return 1; }
            for (int i = 0; i < 100 && access(path3, F_OK); i++) usleep(20000);
            f = fopen(path3, "r"); child = 0;
            if (!f || fscanf(f, "%ld", &child) != 1 || child <= 1) { if (f) fclose(f); unlink(path3); misto_remote_end(); return 1; }
            fclose(f); unlink(path3); misto_remote_release();
            gone = 0;
            for (int i = 0; i < 150; i++) {
                if (kill((pid_t)child, 0) < 0 && errno == ESRCH) { gone = 1; break; }
                usleep(20000);
            }
            misto_remote_end();
            if (!gone) { fprintf(stderr, "repeat %d: child survived\n", attempt); return 1; }
        }
        printf("ok: repeated interrupted sessions clean up and restart\n");
    }
    return 0;
}
