/* Parent side of LX05 stock voice front end; never falls back to raw capture. */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>

static int pcm_fd = -1;
static pid_t worker = -1;
static unsigned char block[1600];

void lx05_vpm_close(void) {
    if (pcm_fd >= 0) { close(pcm_fd); pcm_fd = -1; }
    if (worker > 0) { kill(worker, SIGTERM); worker = -1; }
}
int lx05_vpm_open(void) {
    int p[2];
    if (pipe(p)) { perror("lx05 vpm: pipe"); return -1; }
    pid_t pid = fork();
    if (pid < 0) { perror("lx05 vpm: fork"); close(p[0]); close(p[1]); return -1; }
    if (!pid) {
        if (p[1] != 3 && dup2(p[1], 3) < 0) _exit(126);
        if (p[0] != 3) close(p[0]);
        if (p[1] != 3) close(p[1]);
        execl("/data/lx05-assist/lib/ld-musl-armhf.so.1", "ld-musl-armhf.so.1",
              "--library-path", "/data/lx05-assist/lib:/lib:/usr/lib",
              "/data/lx05-assist/lx05-vpm-worker", (char *)NULL);
        _exit(127);
    }
    close(p[1]); pcm_fd = p[0]; worker = pid;
    struct pollfd f = { .fd = pcm_fd, .events = POLLIN };
    int n;
    do { n = poll(&f, 1, 15000); } while (n < 0 && errno == EINTR);
    if (n <= 0 || !(f.revents & POLLIN)) {
        if (f.revents & POLLHUP) worker = -1;
        fprintf(stderr, "lx05 vpm: no audio from worker (poll=%d events=%x)\n", n, f.revents);
        lx05_vpm_close(); return -1;
    }
    fprintf(stderr, "lx05 vpm: processed microphone ready\n");
    return 0;
}
int lx05_vpm_read(const void **data) {
    size_t at = 0;
    while (at < sizeof block) {
        struct pollfd f = { .fd = pcm_fd, .events = POLLIN };
        int n;
        do { n = poll(&f, 1, 5000); } while (n < 0 && errno == EINTR);
        if (n <= 0 || !(f.revents & POLLIN)) {
            if (f.revents & POLLHUP) worker = -1;
            fprintf(stderr, "lx05 vpm: audio stopped (poll=%d events=%x)\n", n, f.revents);
            return -1;
        }
        ssize_t got = read(pcm_fd, block + at, sizeof block - at);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) { fprintf(stderr, "lx05 vpm: worker pipe closed\n"); return -1; }
        at += (size_t)got;
    }
    *data = block;
    return (int)sizeof block;
}
