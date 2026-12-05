/* ARM64 firmware ships glibc 2.17. Newer toolchain aliases of the float
 * functions require 2.27; compute them through the older double ABI. */
#include <math.h>
#include <stddef.h>
float __wrap_expf(float x) { return (float)exp((double)x); }
float __wrap_logf(float x) { return (float)log((double)x); }
float __wrap_log2f(float x) { return (float)(log((double)x) / 0.69314718055994530942); }
float __wrap_powf(float x, float y) { return (float)pow((double)x, (double)y); }

/* The build toolchain has explicit_bzero (glibc 2.25), but the speaker's
 * libc predates it.  Volatile writes must not be removed by the compiler. */
void __wrap_explicit_bzero(void *buffer, size_t length)
{
    volatile unsigned char *p = buffer;
    while (length--) *p++ = 0;
}
