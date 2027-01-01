/* One satellite per state folder (issue #507).  Several at once take the microphone, the ports and the Bluetooth
 * controller from each other: the mixer feeds micAsr to one client only, so each reopened it for good ("micAsr delivers
 * nothing"), and Home Assistant reached whichever had bound the port.  Seen on an Echo Dot 2 where -V (leave the volume
 * alone) had been taken for the version.
 *
 * A record lock (fcntl), not flock and not a pid file: the kernel lets go of it however the process ends, a fork does
 * not take it along (clock.c's log reader outlives hassmic by a moment), and it names its holder.  It goes with the
 * first close of any descriptor of the file, so nothing else in hassmic may open it.
 *
 * A process that was killed while one of its threads is stuck in a driver (state D, that Echo's Bluetooth) keeps its
 * files, and with them this lock, until the Echo restarts.  It must not keep the satellite down for as long: a holder
 * that will never run again does not count, and the next one takes the next of SLOTS bytes.  GUARD is held only while
 * the slots are looked at, so that two starting together do not both find them free. */
#include "instance.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SLOTS 16
#define GUARD SLOTS
#define STEP_MS 100

static int lock_byte(int fd, int cmd, short type, int at, pid_t *holder)
{
    struct flock l;
    memset(&l, 0, sizeof l); l.l_type = type; l.l_whence = SEEK_SET; l.l_start = at; l.l_len = 1;
    if (fcntl(fd, cmd, &l)) return -1;
    if (holder) *holder = l.l_type == F_UNLCK ? 0 : l.l_pid > 0 ? l.l_pid : -1;     /* (-1: of another pid namespace) */
    return 0;
}

/* Whether PID will never run again: gone, without memory (a zombie, or one that is stuck as it ends) or with SIGKILL
 * waiting for it.  On an Echo hassmic may not look: /proc is mounted hidepid=2, which hides root's processes and, as
 * hassmic's real group is not its effective one, its own user's too.  So root looks (main.sh hm_look, after an exit with
 * INSTANCE_EXIT) and names those that ended in HASSMIC_STUCK for the next start.  Any other that cannot be read counts
 * as running. */
static int root_says(pid_t pid)
{
    const char *s = getenv("HASSMIC_STUCK"); char *e;
    while (s && *s) {
        long v = strtol(s, &e, 10);
        if (e == s) break;
        if (v == pid) return 1;
        s = e;
    }
    return 0;
}
static int ended(pid_t pid)
{
    char p[40], line[256]; FILE *f; int mem = 0, killed = 0, lines = 0;
    if (pid <= 0) return 0;
    if (root_says(pid)) return 1;
    snprintf(p, sizeof p, "/proc/%d/status", (int)pid);
    if (!(f = fopen(p, "re"))) return kill(pid, 0) && errno == ESRCH;
    while (fgets(line, sizeof line, f)) {
        lines++;
        if (!strncmp(line, "VmSize:", 7)) mem = 1;
        if ((!strncmp(line, "SigPnd:", 7) || !strncmp(line, "ShdPnd:", 7)) && (strtoull(line + 7, NULL, 16) >> (SIGKILL - 1) & 1)) killed = 1;
    }
    fclose(f);
    return lines ? !mem || killed : kill(pid, 0) && errno == ESRCH;
}

/* The file, made where it is missing; never through a link, and never waiting (a FIFO) */
static int lock_open(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644); struct stat st;
    if (fd >= 0) return fd;
    if (errno != EEXIST) return -1;
    if ((fd = open(path, O_RDWR | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)) < 0) return -1;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); errno = EINVAL; return -1; }
    return fd;
}

int instance_take(const char *path, int wait_ms, pid_t *pid)
{
    int fd = lock_open(path), waited = 0;
    *pid = 0;
    if (fd < 0) { fprintf(stderr, "instance: %s: %s, not looked whether another hassmic runs\n", path, strerror(errno)); return 0; }
    for (;; waited += STEP_MS) {
        int last = waited >= wait_ms, slot = -1, busy = 0; pid_t live = 0, stuck = 0, h;
        if (!lock_byte(fd, F_SETLK, F_WRLCK, GUARD, NULL)) {
            for (int i = 0; i < SLOTS; i++) {
                if (lock_byte(fd, F_GETLK, F_WRLCK, i, &h)) goto failed;
                if (!h) { if (slot < 0) slot = i; }
                else if (ended(h)) stuck = h;
                else { busy = 1; live = h; }
            }
            /* one that is ending gets its time: it still has the ports and the microphone */
            if (!busy && slot >= 0 && (!stuck || last)) {
                if (lock_byte(fd, F_SETLK, F_WRLCK, slot, NULL)) goto failed;
                lock_byte(fd, F_SETLK, F_UNLCK, GUARD, NULL);
                if (stuck) fprintf(stderr, "instance: hassmic %d ended but is stuck in the kernel and may keep its ports, the microphone or Bluetooth: only unplugging the Echo clears that\n", (int)stuck);
                return 0;                       /* fd stays open: the lock lives as long as this process */
            }
            lock_byte(fd, F_SETLK, F_UNLCK, GUARD, NULL);
            if (!busy && slot < 0 && last) { errno = ENOLCK; goto failed; }      /* 16 stuck ones: go on all the same */
        } else if (errno != EACCES && errno != EAGAIN) goto failed;
        else if (last) lock_byte(fd, F_GETLK, F_WRLCK, GUARD, &live);
        if (last) { *pid = live > 0 ? live : 0; close(fd); return -1; }
        { struct timespec t = { 0, STEP_MS * 1000000L }; nanosleep(&t, NULL); }
    }
failed:
    fprintf(stderr, "instance: %s: %s, not looked whether another hassmic runs\n", path, strerror(errno));
    close(fd);
    return 0;
}
