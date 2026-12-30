/* Fire OS admits a second recorder beside the assistant on HOTWORD. */
#include "android_capture.h"
#include <assert.h>

int main(void)
{
    assert(!android_want_hot(0, 0, 1, 0));
    assert(android_want_hot(0, 1, 1, 0));   /* idle assistant, Kiosk microphone enabled */
    assert(android_want_hot(1, 0, 1, 0));
    assert(android_want_hot(1, 1, 1, 0));
    assert(!android_want_hot(0, 1, 0, 0));  /* board without the parallel recorder */
    assert(!android_want_hot(1, 1, 1, 1));  /* HOTWORD failed on this Echo */
    return 0;
}
