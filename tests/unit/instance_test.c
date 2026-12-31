/* instance.c (issue #507): one holder at a time, let go however it ends, not kept by a child of its, a killed one whose
 * files live on (as with a thread stuck in a driver) passed over, and never a start kept down by a file it cannot use. */
#define _GNU_SOURCE
#include "instance.h"
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char dir[] = "/tmp/instance_test.XXXXXX", path[96];
static int fails;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }
static long now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }

/* a process that takes the lock, tells the result and stays; with CHILD it forks one that outlives it */
static pid_t holder(int wait_ms, int *got, pid_t *child)
{
    int p[2]; pid_t h;
    if (pipe(p)) exit(2);
    if (!(h = fork())) {
        pid_t who, out[2] = { 0, 0 };
        out[0] = instance_take(path, wait_ms, &who);
        if (child && !(out[1] = fork())) { close(p[1]); pause(); _exit(0); }
        if (write(p[1], out, sizeof out) != sizeof out) _exit(2);
        close(p[1]); pause(); _exit(0);
    }
    close(p[1]);
    pid_t in[2] = { -2, 0 };
    if (read(p[0], in, sizeof in) != sizeof in) in[0] = -2;
    close(p[0]);
    *got = in[0]; if (child) *child = in[1];
    return h;
}
static void end(pid_t p) { kill(p, SIGKILL); waitpid(p, NULL, 0); }
/* instance_take in a process of its own (a record lock is the process's) */
static int take(int wait_ms, pid_t *who)
{
    int p[2]; pid_t c, out[2] = { -2, 0 };
    if (pipe(p)) exit(2);
    if (!(c = fork())) { pid_t w = 0; out[0] = instance_take(path, wait_ms, &w); out[1] = w; if (write(p[1], out, sizeof out) < 0) _exit(1); _exit(0); }
    close(p[1]); if (read(p[0], out, sizeof out) != sizeof out) out[0] = -2;
    close(p[0]); waitpid(c, NULL, 0);
    if (who) *who = out[1];
    return out[0];
}
static int sleeper(void *arg) { (void)arg; pause(); return 0; }

int main(void)
{
    int got; pid_t a, b, who, child; long t;
    if (!mkdtemp(dir)) return 2;
    snprintf(path, sizeof path, "%s/running", dir);

    a = holder(0, &got, NULL); check(got == 0, "the first one takes it");
    t = now(); check(take(300, &who) == -1 && who == a, "a second one is refused and told the pid");
    check(now() - t >= 300, "... after the time it gives one that is ending");
    if (!(b = fork())) { usleep(300000); kill(a, SIGKILL); _exit(0); }
    /* (a is this process's child: reaped only below, so it is a zombie meanwhile, its files closed) */
    check(take(3000, NULL) == 0, "one that ends meanwhile makes room");
    waitpid(b, NULL, 0); waitpid(a, NULL, 0);
    check(take(0, NULL) == 0, "free again after a kill -9");

    a = holder(0, &got, &child); end(a);
    check(got == 0 && kill(child, 0) == 0 && take(0, NULL) == 0, "a child that outlives the holder does not keep it");
    kill(child, SIGKILL);

    /* the stuck one: a zombie whose files another task still has (CLONE_FILES), as a thread in state D does */
    { int p[2]; pid_t x = 0; if (pipe(p)) return 2;
      if (!(a = fork())) {
          static char stack[65536] __attribute__((aligned(16)));
          int r = instance_take(path, 0, &who);
          x = clone(sleeper, stack + sizeof stack, CLONE_FILES | SIGCHLD, NULL);
          if (r || write(p[1], &x, sizeof x) < 0) _exit(1);
          _exit(0);
      }
      close(p[1]); if (read(p[0], &x, sizeof x) != sizeof x) x = 0;
      close(p[0]); siginfo_t si; waitid(P_PID, a, &si, WEXITED | WNOWAIT);          /* ended, not reaped */
      int fd = open(path, O_RDWR); struct flock l = { .l_type = F_WRLCK, .l_whence = SEEK_SET, .l_len = 1 };
      fcntl(fd, F_GETLK, &l); close(fd);
      check(x > 0 && l.l_type != F_UNLCK && l.l_pid == a, "(the test's stuck one holds the lock as a zombie)");
      t = now(); b = holder(400, &got, NULL);
      check(got == 0 && now() - t >= 400, "a stuck one is waited for, then passed over");
      check(take(0, &who) == -1 && who == b, "... and the one after it still keeps others out");
      end(b);
      /* what the Echo's /proc hides, root names: here the living one stands in for it */
      b = holder(400, &got, NULL); check(got == 0 && take(0, NULL) == -1, "(one that runs keeps others out)");
      { char e[40]; snprintf(e, sizeof e, " %d %d", (int)a, (int)b); setenv("HASSMIC_STUCK", e, 1);
        check(take(0, NULL) == 0, "one root names in HASSMIC_STUCK is passed over");
        snprintf(e, sizeof e, "%d1 x %d", (int)b, (int)b); setenv("HASSMIC_STUCK", e, 1);
        check(take(0, NULL) == -1, "... by its whole pid only"); unsetenv("HASSMIC_STUCK"); }
      if (x > 0) kill(x, SIGKILL);
      waitpid(a, NULL, 0); usleep(100000);
      check(take(0, &who) == -1 && who == b, "... also once the stuck one is gone");
      end(b); }

    /* many at once: exactly one */
    { pid_t p[20]; int ok = 0, fd[2]; if (pipe(fd)) return 2;
      for (int i = 0; i < 20; i++) if (!(p[i] = fork())) { pid_t w; char r = instance_take(path, 0, &w) ? 'n' : 'y'; if (write(fd[1], &r, 1) < 0) _exit(1); pause(); }
      for (int i = 0; i < 20; i++) { char r = 0; if (read(fd[0], &r, 1) == 1 && r == 'y') ok++; }
      for (int i = 0; i < 20; i++) end(p[i]);
      check(ok == 1, "twenty that start together: one runs"); }

    unlink(path); if (mkfifo(path, 0600)) return 2;
    t = now(); check(take(0, NULL) == 0 && now() - t < 1000, "a FIFO by that name: the start goes on, and does not hang");
    unlink(path); if (symlink("/dev/null", path)) return 2;
    check(take(0, NULL) == 0, "a link: not followed, the start goes on");
    unlink(path); rmdir(dir);
    check(take(0, NULL) == 0, "no such folder: the start goes on");
    printf(fails ? "%d FAILED\n" : "instance: all passed\n", fails);
    return fails != 0;
}
