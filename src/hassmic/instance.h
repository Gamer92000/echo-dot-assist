/* One satellite per state folder.  See instance.c. */
#ifndef INSTANCE_H
#define INSTANCE_H
#include <sys/types.h>

/* main()'s exit code for "another one is running": main.sh does not take it for a build that does not stay up */
#define INSTANCE_EXIT 75

/* Takes the lock file PATH for the life of this process, waiting WAIT_MS at most for one that is ending.  0: taken, or
 * nothing can be said (no such folder, no right to it: said on stderr, the start goes on).  -1: another one runs; its
 * pid in *PID (0: not known). */
int instance_take(const char *path, int wait_ms, pid_t *pid);
#endif
