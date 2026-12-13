/* Hold an ESPHome socket write until the test releases it. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/uio.h>
#include <unistd.h>

ssize_t writev(int fd, const struct iovec *iov, int count)
{
    ssize_t (*real_writev)(int, const struct iovec *, int) = dlsym(RTLD_NEXT, "writev");
    const char *hold = getenv("HASSMIC_TEST_ESPHOME_WRITE");
    static atomic_flag claimed = ATOMIC_FLAG_INIT;
    if (hold && access(hold, F_OK) == 0 && !atomic_flag_test_and_set(&claimed)) {
        fprintf(stderr, "test: held ESPHome write\n");
        for (int i = 0; i < 800 && access(hold, F_OK) == 0; i++) usleep(10000);
    }
    return real_writev(fd, iov, count);
}
