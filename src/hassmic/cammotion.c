/*
 * Camera motion (experimental): the Echo Show's camera as a motion sensor.
 *
 * The camera is a HAL1 device that only Java's android.hardware.Camera reaches, so the picture comes from a child:
 * src/cammotion/android.c (libhmcammotion.so) in an app_process through screen.dex, which prints the preview (176 x 144, 6 frames a
 * second) as a 32 x 24 grid of luma averages, one "g <hex>" line a frame.  Nothing else leaves that process: no picture
 * is kept or sent anywhere, only the count of cells that changed.
 *
 * Measured on crown (Echo Show 8 1st gen, 2026-12-08, daylight, a white wall at 1-3 m), the grid from screenshots of
 * an IP camera app's preview, frame to frame: an empty room changes 0-5 cells of 768 by more than 12 (the mean change
 * 0.5-0.8 of 255); someone walking past changes 144-768, a hand in front of the lens 754.  The device has no camera
 * light.
 *
 * The detector compares each frame with a background that follows slowly (so a person who stays is taken into it
 * after some 10 s, and light that changes over minutes is too), first scaled by the median ratio of the two (the
 * auto exposure moves the whole picture when a lamp goes on: that is no motion).  Motion = enough cells off the
 * background in two frames running; it holds 30 s as Wi-Fi motion's does.  Too dark to see (the lens shutter
 * closed, a dark room: no infrared) = unknown, not still.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "cammotion.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define HOLD_MS 30000
#define DARK 8                  /* mean luma under this: nothing to see */
#define LEARN 6                 /* frames that only set the background (1 s) */

static atomic_int enabled, sensitivity = CAMMOTION_SENS_DEFAULT, motion = -1, level = -1;
static void (*changed_cb)(void);
static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static pid_t child = -1;

static long long mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }

/* ---------------------------------------------------------------- detector */

void cm_reset(struct cm_det *d) { memset(d, 0, sizeof *d); d->last_ms = LLONG_MIN / 2; }

static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

int cm_feed(struct cm_det *d, const unsigned char *c, long long now_ms, int sens, int hold_ms, int *changed)
{
    float mean = 0; *changed = 0;
    for (int i = 0; i < CM_CELLS; i++) mean += c[i];
    mean /= CM_CELLS;
    if (mean < DARK) { d->n = 0; return -1; }                    /* learn anew once there is light again */
    if (d->n < LEARN) {
        for (int i = 0; i < CM_CELLS; i++) d->bg[i] = d->n ? d->bg[i] * 0.5f + c[i] * 0.5f : c[i];
        d->n++;
        return now_ms - d->last_ms < hold_ms;
    }
    static float r[CM_CELLS]; int m = 0;                         /* (one detector per process) */
    for (int i = 0; i < CM_CELLS; i++) if (c[i] > 4 && d->bg[i] > 4) r[m++] = d->bg[i] / c[i];
    qsort(r, m, sizeof *r, cmpf);
    float k = m ? r[m / 2] : 1;
    if (k < 0.33f) k = 0.33f; else if (k > 3) k = 3;
    int n = 0;
    for (int i = 0; i < CM_CELLS; i++) {
        float v = c[i] * k, diff = fabsf(v - d->bg[i]);
        int off = diff > 10 + 0.1f * d->bg[i];
        n += off;
        d->bg[i] += (v - d->bg[i]) * (off ? 0.02f : 0.1f);
    }
    *changed = n;
    /* sensitivity 5: 20 cells (2.6 % of the picture; an empty room moves 0-5); each step 30 % */
    float thr = 20 * powf(1.3f, (float)(CAMMOTION_SENS_DEFAULT - sens));
    int above = n >= thr;
    if (above && d->n > LEARN) d->last_ms = now_ms;              /* two frames running */
    d->n = above ? LEARN + 1 : LEARN;
    return now_ms - d->last_ms < hold_ms;
}

int cm_parse(const char *l, unsigned char *c)
{
    if (l[0] != 'g' || l[1] != ' ') return -1;
    l += 2;
    for (int i = 0; i < CM_CELLS; i++) {
        int v = 0;
        for (int j = 0; j < 2; j++) {
            char ch = *l++; v <<= 4;
            if (ch >= '0' && ch <= '9') v |= ch - '0'; else if (ch >= 'a' && ch <= 'f') v |= ch - 'a' + 10; else return -1;
        }
        c[i] = (unsigned char)v;
    }
    return 0;
}

/* ---------------------------------------------------------------- the helper */

static const char *next_to_me(const char *file, char *buf, size_t n)
{
    char self[PATH_MAX - 64]; ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k <= 0) { snprintf(buf, n, "%s", file); return buf; }
    self[k] = 0;
    char *s = strrchr(self, '/'); if (s) *s = 0;
    snprintf(buf, n, "%s/%s", self, file);
    return buf;
}

int cammotion_present(void)
{
    static int p = -1;
    if (p < 0) {
        char a[PATH_MAX], b[PATH_MAX];
        p = getenv("HASSMIC_CAMHELPER") ? 1 : !access(next_to_me("screen.dex", a, sizeof a), R_OK) && !access(next_to_me("libhmcammotion.so", b, sizeof b), R_OK);
    }
    return p;
}

/* as screen.c starts the UI: everything made before the fork, every other descriptor closed in the child */
static pid_t spawn(int *out, int *in)
{
    char dex[PATH_MAX], lib[PATH_MAX], cp[PATH_MAX + 16];
    const char *fake = getenv("HASSMIC_CAMHELPER");
    next_to_me("screen.dex", dex, sizeof dex); next_to_me("libhmcammotion.so", lib, sizeof lib);
    snprintf(cp, sizeof cp, "CLASSPATH=%s", dex);
    extern char **environ;
    size_t ne = 0; while (environ[ne]) ne++;
    char **envp = malloc((ne + 2) * sizeof *envp);
    if (!envp) return -1;
    size_t m = 0; envp[m++] = cp;
    for (size_t i = 0; i < ne; i++) if (strncmp(environ[i], "CLASSPATH=", 10)) envp[m++] = environ[i];
    envp[m] = NULL;
    char *argv_[5] = { NULL }; const char *prog;
    if (fake) { prog = fake; argv_[0] = (char *)fake; }
    else { prog = "/system/bin/app_process"; argv_[0] = "app_process"; argv_[1] = "/"; argv_[2] = "Screen"; argv_[3] = lib; }
    long maxfd = sysconf(_SC_OPEN_MAX); if (maxfd < 0 || maxfd > 65536) maxfd = 65536;
    int pin[2], pout[2];
    if (pipe2(pin, O_CLOEXEC)) { free(envp); return -1; }
    if (pipe2(pout, O_CLOEXEC)) { close(pin[0]); close(pin[1]); free(envp); return -1; }
    pid_t pid = fork();
    if (pid == 0) {
        int i = fcntl(pin[0], F_DUPFD, 3), o = fcntl(pout[1], F_DUPFD, 3);
        if (i < 0 || o < 0 || dup2(i, 0) < 0 || dup2(o, 1) < 0) _exit(127);
        for (long d = 3; d < maxfd; d++) close((int)d);
        execve(prog, argv_, envp);
        _exit(127);
    }
    free(envp);
    close(pin[0]); close(pout[1]);
    if (pid < 0) { close(pin[1]); close(pout[0]); return -1; }
    *in = pin[1];               /* held open: its end ends the helper (hassmic gone: the camera released) */
    *out = pout[0];
    return pid;
}

static void set(int mo, int lv)
{
    int a = atomic_exchange(&motion, mo) != mo, b = atomic_exchange(&level, lv) != lv;
    if ((a || b) && changed_cb) changed_cb();
}

static void *run(void *x)
{
    (void)x;
    static char line[4 + CM_CELLS * 2 + 64];
    unsigned char cells[CM_CELLS];
    struct cm_det det;
    for (;;) {
        pthread_mutex_lock(&lk);
        while (!atomic_load(&enabled)) pthread_cond_wait(&cv, &lk);
        pthread_mutex_unlock(&lk);
        int fd, wfd; pid_t pid = spawn(&fd, &wfd);
        if (pid < 0) { sleep(10); continue; }
        pthread_mutex_lock(&lk); child = pid; pthread_mutex_unlock(&lk);
        fprintf(stderr, "cammotion: camera helper started (pid %d)\n", pid);
        FILE *f = fdopen(fd, "r");
        cm_reset(&det);
        long long lv_at = 0; int lv_sent = -1;
        while (f && fgets(line, sizeof line, f)) {
            if (!atomic_load(&enabled)) break;
            if (!strncmp(line, "ready", 5)) { fprintf(stderr, "cammotion: %s", line); continue; }
            if (cm_parse(line, cells)) continue;
            int n, mo = cm_feed(&det, cells, mono_ms(), atomic_load(&sensitivity), HOLD_MS, &n);
            long long now = mono_ms();
            int lv = mo < 0 ? -1 : n;
            if (lv != lv_sent && (now - lv_at >= 1000 || mo != atomic_load(&motion))) { lv_sent = lv; lv_at = now; set(mo, lv); }
            else if (mo != atomic_load(&motion)) set(mo, atomic_load(&level));
        }
        if (f) fclose(f); else close(fd);
        close(wfd);
        pthread_mutex_lock(&lk);
        if (child > 0) kill(child, SIGKILL);
        child = -1;
        pthread_mutex_unlock(&lk);
        int st; waitpid(pid, &st, 0);
        set(-1, -1);
        if (atomic_load(&enabled)) {
            fprintf(stderr, "cammotion: camera helper ended (%s %d), again in 10 s\n", WIFEXITED(st) ? "exit" : "signal", WIFEXITED(st) ? WEXITSTATUS(st) : WTERMSIG(st));
            sleep(10);
        } else fprintf(stderr, "cammotion: camera released\n");
    }
    return NULL;
}

void cammotion_start(void (*changed)(void))
{
    static int started;
    if (started++ || !cammotion_present()) return;
    changed_cb = changed;
    pthread_t t;
    if (!pthread_create(&t, NULL, run, NULL)) pthread_detach(t);
}

int cammotion_enable(int s)
{
    if (s >= 0) {
        pthread_mutex_lock(&lk);
        atomic_store(&enabled, s != 0);
        if (!s && child > 0) kill(child, SIGKILL);              /* the reader sees its pipe end and releases */
        pthread_cond_broadcast(&cv);
        pthread_mutex_unlock(&lk);
    }
    return atomic_load(&enabled);
}

int cammotion_sensitivity(int s)
{
    if (s >= 0) atomic_store(&sensitivity, s < CAMMOTION_SENS_MIN ? CAMMOTION_SENS_MIN : s > CAMMOTION_SENS_MAX ? CAMMOTION_SENS_MAX : s);
    return atomic_load(&sensitivity);
}

int cammotion_motion(void) { return atomic_load(&enabled) ? atomic_load(&motion) : -1; }
float cammotion_level(void) { int l = atomic_load(&level); return atomic_load(&enabled) && l >= 0 ? (float)l : NAN; }
