/* A Wyoming text-to-speech server on the Echo's own voice (speech.h), for Home Assistant: see wyoming_tts.c */
#ifndef WYOMING_TTS_H
#define WYOMING_TTS_H
#include <stddef.h>

#define WYTTS_PORT 16710            /* inbound TCP 16384-32767 only (lockdown.sh); 16700 is the Wyoming satellite's */

void wytts_start(int port);         /* where a voice is installed: listens in a thread of its own */
/* KEY's string in a JSON text as UTF-8 (escapes and \uXXXX undone); 0, or -1 */
int  wytts_json_text(const char *json, const char *key, char *out, size_t cap);
/* The length of the first whole sentence of S (N bytes), 0 while it may go on; FINAL: no more text comes */
size_t wytts_sentence(const char *s, size_t n, int final);
/* N, or less where a cut after N bytes of S would leave a UTF-8 character in two */
size_t wytts_char_start(const char *s, size_t n);
#endif
