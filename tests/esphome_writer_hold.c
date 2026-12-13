/* Make one ESPHome socket report backpressure until the test releases it. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

static atomic_int held_fd = -1;

ssize_t send(int fd, const void *buf, size_t len, int flags)
{
    ssize_t (*real_send)(int, const void *, size_t, int) = dlsym(RTLD_NEXT, "send");
    const char *hold = getenv("HASSMIC_TEST_ESPHOME_WRITE");
    if (hold && (flags & MSG_DONTWAIT) && access(hold, F_OK) == 0) {
        int unclaimed = -1;
        if (atomic_compare_exchange_strong(&held_fd, &unclaimed, fd)) fprintf(stderr, "test: held ESPHome write\n");
        if (atomic_load(&held_fd) == fd) { errno = EAGAIN; return -1; }
    }
    if (getenv("HASSMIC_TEST_ESPHOME_SMALL_BUFFER") && (flags & MSG_DONTWAIT)) {
        int small = 8192;
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &small, sizeof small);
        ssize_t sent = real_send(fd, buf, len, flags);
        if (sent < 0 && errno == EAGAIN) {
            fprintf(stderr, "test: ESPHome send buffer filled\n");
            errno = EAGAIN;
        }
        return sent;
    }
    return real_send(fd, buf, len, flags);
}

int poll(struct pollfd *fds, nfds_t n, int timeout)
{
    int (*real_poll)(struct pollfd *, nfds_t, int) = dlsym(RTLD_NEXT, "poll");
    const char *hold = getenv("HASSMIC_TEST_ESPHOME_WRITE");
    if (hold && n == 1 && fds[0].fd == atomic_load(&held_fd) && fds[0].events == POLLOUT) {
        for (int i = 0; i < 800 && access(hold, F_OK) == 0; i++) {
            int ready = real_poll(fds, n, 0);
            if (ready < 0 || fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) return ready;
            usleep(10000);
        }
    }
    return real_poll(fds, n, timeout);
}
