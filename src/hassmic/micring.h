/* Crumpet's optional micRaw indicator. Only the LED owner consumes this hint. */
#ifndef MICRING_H
#define MICRING_H

#include <stdatomic.h>

void micring_start(atomic_int *quit);
int micring_red(long long now_ms);

#endif
