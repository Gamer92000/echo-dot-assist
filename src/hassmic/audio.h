/* Audio backend: Amazon mixer daemon on the device, files on the PC (for protocol tests). */
#ifndef AUDIO_H
#define AUDIO_H
#include <stddef.h>
#include <stdint.h>
#include <limits.h>

#define CAP_RATE 16000

/* Blocks until the next block of 16 kHz mono s16le is available.  Returns bytes, 0 on timeout, -1 on fatal error.
 * *data stays valid until the next call. */
int  cap_open(void);
int  cap_read(const void **data);
void cap_close(void);

int  play_open(unsigned rate, unsigned channels);
int  play_write(const void *data, size_t len);      /* blocks at playback speed */
void audio_tts_gain(float gain);                    /* as audio_music_gain (below), for this stream: replies */
/* How the voice stream ends: what is queued dropped; played to its end, another stream following (a chime and then its
 * message); or the end of a reply, an announcement or media, where a follow-up's microphone may open next: played to
 * its end and the Echo's own speaker given the time to fall silent.  Blocks for the last two; on the mixer a cut
 * meanwhile (core_tts_flushing) ends the wait and drops the rest.  Not with core_lock held */
enum play_end { PLAY_CUT, PLAY_NEXT, PLAY_OUT };
void play_close(enum play_end how);

/* Second, independent playback stream for music (Sendspin); mixes with the voice stream.  One at a time.
 * music_write blocks while the device buffer is full; music_queued_us is how much written audio has not played yet. */
int       music_open(unsigned rate, unsigned channels);
int       music_write(const void *data, size_t len);
long long music_queued_us(void);
void      music_close(void);
/* Silence a freshly opened music output wants before music_queued_us says what is in front of the speaker: 0 where
 * the queue drains as it plays (the Dots' mixer); audio_android.c's player takes AudioTrack's buffer's worth at once */
long long music_prime_us(void);
/* What plays before the next frame written: music_queued_us where the backend knows nothing better (the Dots' model
 * steered onto the mixer's count); audio_android.c from AudioTrack's presentation timestamp, the slots, which
 * music_queued_us counts and the writer paces itself by, and whatever AudioTrack and the HAL hold behind them */
long long music_ahead_us(void);
/* How far the music queue's model was moved since its reference (audio_mixer.c, mixsteer.h: the mixer's own count
 * against the model), for the log; MUSIC_UNSTEERED where nothing steers it (other backends, before the reference) */
#define MUSIC_UNSTEERED LLONG_MIN
long long music_steered_us(void);

/* What the music and Bluetooth streams' PCM is multiplied by before the mixer gets it: 1, or less while the volumes
 * are separate and MainVolume is louder than the music's (main.c); audio_call_gain the same for the Voip stream (Drop
 * In's far end).  Any thread */
void      audio_music_gain(float gain);
void      audio_call_gain(float gain);

/* A music plugin's stream (plugin.c, docs/plugins.md 3.5): like the music stream, beside it.  Not Sendspin's own:
 * its player thread writes the music stream without a lock and blocks in the write at playback speed, so a second
 * writer would need a hand-over inside sendspin.c; a stream of its own needs none, and "the newest source wins" is
 * kept by pausing the others (main.c core_music), as for a phone's Bluetooth stream beside Sendspin.  One at a time:
 * plugin.c gives it to the newest plugin that opens one */
int       plug_open(unsigned rate, unsigned channels);
int       plug_write(const void *data, size_t len);
long long plug_queued_us(void);
void      plug_close(void);

/* Bluetooth speaker stream: like the music stream, beside it */
int       bt_open(unsigned rate, unsigned channels);
int       bt_write(const void *data, size_t len);
long long bt_queued_us(void);
void      bt_close(void);

/* Playing to a Bluetooth speaker (btout.c): btout.c serves the A2DP HAL's sockets (audio.a2dp.default.so, AOSP's
 * audio_a2dp_hw) in Fluoride's place; the backend moves what the Echo plays onto that HAL and back.  The Dots: the
 * mixer's LIPC property A2DPSourceConnect; Android: AudioPolicy's connection state of an A2DP device.
 * audio_a2dp_route blocks until the backend confirms the requested output: 0 confirmed, -1 not confirmed.  audio_a2dp_lost: 1 the route is gone without
 * being asked (audioserver restarted: its policy starts from nothing), 0 it is there, -1 no answer (yet).  audio_a2dp_reset, once at start: a route an earlier
 * hassmic left goes back.  audio_a2dp_aipc: the route asks btmanagerd's AIPC service things (the mixer), which btout.c
 * then answers. */
int  audio_a2dp_route(int on, uint64_t addr, const char *name);
int  audio_a2dp_lost(uint64_t addr);
void audio_a2dp_reset(void);
int  audio_a2dp_aipc(void);

/* Drop In (dropin.c): the mixer's "Voip" stream.  Opening one puts Amazon's front end into its call mode (libasp "VoIP
 * mode 1": the canceller tuned for calls, noise dependent volume), which takes 10 dB more of the far end out of micAsr
 * than the TTS stream gets (2026-10-08, biscuit: the same speech at -48 dBFS in micRaw left -60..-66 dBFS in micAsr on
 * Voip, -45..-58 on TTS, over a -72 floor).  Like the music stream otherwise; voip_queued_us is what has not played. */
int       voip_open(unsigned rate, unsigned channels);
/* A call's own microphone (call.c): on the Dots the mixer's micHfp, which carries Amazon's "Voice" pipeline while the
 * front end is in call mode (a Voip stream open; AFE.cfg: VoIP echo canceller, residual echo suppressor, noise
 * reduction, comfort noise, AGC to -22 dBFS, a presence EQ, a limiter; no beamformer) and the bare mic otherwise
 * (2026-11-13, donut: speech -20 dBFS against -43 in its pauses, where micAsr had -48 and -65; little left over 4 kHz).
 * 16 kHz mono s16 in 50 ms blocks.  callmic_present: the backend has one (board.call_mic; Android's: its HAL's call
 * pipeline as stock's calls record it).  callmic_read: bytes, 0 nothing yet, -1 the stream is gone */
int       callmic_present(void);
/* the echo estimate's cap on that path (call.c), dB under what plays (board.call_echo_cap_db: measured, -30 on the
 * Dots); 0: none, the estimate learns up to 0 dB as on micAsr */
float     callmic_echo_cap(void);
int       callmic_open(void);
int       callmic_read(const void **data);
void      callmic_close(void);
int       voip_write(const void *data, size_t len);
long long voip_queued_us(void);
void      voip_close(void);

/* Phone calls over Bluetooth (scoaudio.c): 1 where the model's own audio devices are this backend's (the Echo: its
 * board.sco path), 0 on the PC (audio_file.c: only SCO over HCI, which the tests ask for) */
int  audio_sco_native(void);

/* Volume, 0..100.  VOL_MAIN: music, sounds and calls (what the keys move); VOL_TTS: the assistant's replies; VOL_MUTE:
 * a global mute the backend keeps (1 = set; nothing of ours sets it, main.c clears it).  vol_read gives fallback when
 * the backend cannot tell.  The Dots: the mixer's MainVolume, TTSVolume and Mute (audio_manager_*_prop, kept by the
 * mixer across reboots); Cheesecake uses liblipc for these with the stock wrapper as fallback.  Android: a gain on each
 * player, kept in state/volume; the PC: in memory. */
enum vol { VOL_MAIN, VOL_TTS, VOL_MUTE };
int  vol_read(enum vol which, int fallback);
void vol_write(enum vol which, int v);
#if defined(NATIVE_AUDIO_LIPC)
/* True once when an audiod volume or global-mute event asks the core to resync authoritative properties. */
int  audio_volume_event_pending(void);
#endif

/* Amazon's front end (the mixer's libasp on the Dots, the audio HAL's on Android; main.c listening() and afe_score()).
 * afe_listening: its utterance flag, which holds the cancellers still while a command is spoken (FINDINGS.md "Listening
 * mode"); afe_arbitration: the wake word's place on its clock (ms), then its energies as JSON into json (1 = valid data);
 * afe_stream_stopped: the end of a command, which also ends the diagnostics that reading the energies starts.  Nothing
 * on the PC. `attempted` is set once the side-effectful arbitration getter is dispatched, even if its reply is invalid,
 * so main.c can still call `afe_done()` and stop AFE diagnostics. */
void afe_listening(int on);
int  afe_arbitration(long ts, long te, char *json, size_t n, int *attempted);
void afe_stream_stopped(void);
/* Its user equalizer, {"bands":[{"name":"BASS","level":n},..]} both ways (main.c core_eq): get = 1 when json got one */
int  afe_eq_get(char *json, size_t n);
void afe_eq_set(const char *json);

/* Short UI sound on its own stream; mixes with whatever else plays.  Blocks for the length of the sound. */
void play_earcon(const short *pcm, size_t samples, unsigned rate);
/* The same, cut off (flushed) as soon as go() returns 0: ringtones, 4 to 6 s long, that stop when the call is answered */
void play_earcon_while(const short *pcm, size_t samples, unsigned rate, int (*go)(void));
/* Set by the core: called when the mixer has taken a sound (it starts consuming the stream), from the playing thread.
 * lead_ms: silence queued in front of the sound (audio_android.c, a cold output), so the sound itself starts that much later */
extern void (*audio_earcon_started)(unsigned lead_ms);
#endif
