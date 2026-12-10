/* Host-side pipe/startup checks without the proprietary library or device. */
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int lx05_vpm_open(void);
int lx05_vpm_read(const void **);
void lx05_vpm_close(void);

int __wrap_execl(const char *path, const char *arg, ...) {
    (void)path; (void)arg;
    if (getenv("TEST_WORKER_FAIL")) _exit(127);
    char p[512]; memset(p, 0x5a, sizeof p);
    for (int i=0;i<4;i++) if (write(3,p,sizeof p)!=(ssize_t)sizeof p) _exit(4);
    sleep(1); _exit(0);
}
int main(void) {
    signal(SIGCHLD, SIG_IGN);
    if (lx05_vpm_open()) return 1;
    const void *data = NULL;
    int n = lx05_vpm_read(&data);
    if (n != 1600 || !data) return 2;
    const unsigned char *p = data;
    for (int i=0;i<n;i++) if (p[i]!=0x5a) return 3;
    /* Only 448 bytes remain: EOF must fail, not return a partial or raw block. */
    if (lx05_vpm_read(&data) >= 0) return 4;
    lx05_vpm_close();
    setenv("TEST_WORKER_FAIL","1",1);
    if (lx05_vpm_open() == 0) return 5;
    puts("VPM parent pipe and failure behavior passed");
    return 0;
}
