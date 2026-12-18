/* Private pipe protocol between the musl satellite and the glibc helper. */
#ifndef MISTO_PRYON_PROTOCOL_H
#define MISTO_PRYON_PROTOCOL_H
#include <stdint.h>
#define MISTO_PRYON_SAMPLES 800
#define MISTO_PRYON_READY 0x50525952u
#define MISTO_PRYON_RESULT 0x50525957u
struct misto_pryon_audio { uint32_t count, start_lo, start_hi; int16_t pcm[MISTO_PRYON_SAMPLES]; };
struct misto_pryon_event { uint32_t kind, status, begin_lo, begin_hi, end_lo, end_hi; char word[32]; };
#endif
