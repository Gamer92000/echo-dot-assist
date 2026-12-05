#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>
int main(void) {
    struct input_absinfo a;
    int f = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
    if (f < 0) { perror("open"); return 1; }
    if (ioctl(f, EVIOCGABS(ABS_X), &a)) { perror("EVIOCGABS"); return 1; }
    printf("ABS_X min=%d max=%d value=%d fuzz=%d flat=%d\n", a.minimum,a.maximum,a.value,a.fuzz,a.flat);
    close(f); return 0;
}
