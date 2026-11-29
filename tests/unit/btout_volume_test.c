/* The real asynchronous btout route thread, with only hardware and core callbacks replaced. */
#define _GNU_SOURCE
#include <assert.h>
#include "../../src/hassmic/btout.c"

static atomic_int software;
static pthread_mutex_t seen_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t seen_cv = PTHREAD_COND_INITIALIZER;
static int seen = -1;
int a2dp_out_software_volume(int set) { if (set >= 0) atomic_store(&software, set); return atomic_load(&software); }
void audio_a2dp_reset(void) {}
int audio_a2dp_route(int on, uint64_t addr, const char *name) { (void)on; (void)addr; (void)name; return 0; }
int audio_a2dp_lost(uint64_t addr) { (void)addr; return 0; }
size_t sbc_enc_len(int bitpool) { (void)bitpool; return 128; }
void log_private(const char *fmt, ...) { (void)fmt; }
void core_speaker(int mode, int pct)
{
    (void)pct;
    pthread_mutex_lock(&seen_lock); seen = mode; pthread_cond_signal(&seen_cv); pthread_mutex_unlock(&seen_lock);
}
static void wait_mode(int mode)
{
    struct timespec until; clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += 3;
    pthread_mutex_lock(&seen_lock);
    while (seen != mode) assert(pthread_cond_timedwait(&seen_cv, &seen_lock, &until) == 0);
    pthread_mutex_unlock(&seen_lock);
}
int main(void)
{
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, route_thread, NULL));
    btout_ready(1, "test speaker", 53, 672);
    wait_mode(SPEAKER_MIXER);              /* unchanged default fallback */
    btout_absvol(1, 30);
    wait_mode(SPEAKER_ABSOLUTE);
    a2dp_out_software_volume(1);
    btout_absvol(0, 0);
    wait_mode(SPEAKER_SOFTWARE);           /* live checkbox publishes the distinct core mode */
    a2dp_out_software_volume(0);
    btout_absvol(0, 0);
    wait_mode(SPEAKER_MIXER);              /* off restores normal fallback before a new absolute handshake */
    btout_route(0);
    wait_mode(SPEAKER_NONE);
    pthread_cancel(thread); pthread_join(thread, NULL);
    puts("ok: real route thread publishes mixer, absolute, software, fallback and internal modes");
    return 0;
}
