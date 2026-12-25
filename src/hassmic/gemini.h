/* Gemini Live API client (WebSocket BidiGenerateContent): hybrid dual wake word routing.
 * One wake word slot continues to route to Home Assistant (proto_esphome / proto_wyoming); the slot assigned to
 * Gemini streams 16 kHz mono s16le PCM directly to wss://generativelanguage.googleapis.com and plays back Gemini's
 * 24 kHz mono s16le native audio reply.  Credentials live in state/gemini (0600), sealed over the web API. */
#ifndef GEMINI_H
#define GEMINI_H
#include <stddef.h>

#define GEMINI_KEY_MAX    256
#define GEMINI_MODEL_MAX  128
#define GEMINI_VOICE_MAX   64
#define GEMINI_PROMPT_MAX 1024

void   gemini_start(void);                      /* load state/gemini and start idle worker thread */
void   gemini_stop(void);                       /* close active session and wipe key from memory */

int    gemini_handles_slot(int slot);           /* any thread: 1 if enabled, key set, and slot matches */
int    gemini_configured(void);                 /* any thread: 1 if enabled and key is set */

/* All below: called with core_lock held (never block on network) */
void   gemini_turn_start(void);                 /* begin a voice turn on the configured Gemini session */
void   gemini_audio(const void *pcm, size_t len); /* enqueue 16 kHz mono s16le mic audio for the active turn */
void   gemini_end_input(void);                  /* Echo VAD heard end of speech: queue audioStreamEnd */
void   gemini_cancel(void);                     /* abort active turn (button, stop, mute, barge-in) */
void   gemini_played(void);                     /* playback finished draining Gemini reply */

/* Update configuration and save to state/gemini (0600).
 * KEY: "-" clears the stored key, "" keeps the existing key, else replaces it.
 * Returns 0 on success, -1 with reason in ERR.  No core_lock needed. */
int    gemini_set(int enabled, int slot, const char *model, const char *voice, const char *prompt,
                  const char *key, char *err, size_t errsz);

/* JSON summary for /api/state and /api/gemini.  Never includes the API key itself. */
size_t gemini_status_json(char *o, size_t cap);

#endif
