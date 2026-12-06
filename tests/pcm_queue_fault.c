/* Host-test preload. Fail the first PCM allocation and its spool write on the media decoder's thread. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

static atomic_int armed = 1;
static _Thread_local enum { NONE, ALLOCATION, SPOOL_WRITE } fault;

ssize_t read(int fd, void *buf, size_t len)
{
    ssize_t n = syscall(SYS_read, fd, buf, len);
    /* play_url reads 12 bytes before handing the stream to either decoder. */
    const char *p = buf;
    if (n == 12 && (!memcmp(p, "ID3", 3) || (!memcmp(p, "RIFF", 4) && !memcmp(p + 8, "WAVE", 4))) &&
        atomic_exchange(&armed, 0))
        fault = ALLOCATION;
    return n;
}

/* The glibc entry point also works before the dynamic loader has finished resolving symbols. */
extern void *__libc_malloc(size_t size);

static int from_executable(void *caller)
{
    Dl_info info;
    void *extra;
    return dladdr1(caller, &info, &extra, RTLD_DL_LINKMAP) && !((struct link_map *)extra)->l_name[0];
}

void *malloc(size_t size)
{
    /* Skip libc's I/O buffers and the MP3 decoder's own larger allocation. */
    if (fault == ALLOCATION && size >= 1024 && size <= 9 * 1024 && from_executable(__builtin_return_address(0))) {
        fault = SPOOL_WRITE;
        errno = ENOMEM;
        return NULL;
    }
    return __libc_malloc(size);
}

ssize_t pwrite(int fd, const void *buf, size_t len, off_t off)
{
    if (fault == SPOOL_WRITE) {
        fault = NONE;
        static const char message[] = "test: failed PCM spool write\n";
        (void)write(STDERR_FILENO, message, sizeof message - 1);
        errno = EIO;
        return -1;
    }
    ssize_t (*real_pwrite)(int, const void *, size_t, off_t) = dlsym(RTLD_NEXT, "pwrite");
    return real_pwrite(fd, buf, len, off);
}
