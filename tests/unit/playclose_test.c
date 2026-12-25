/* audio_mixer.c's play_close (issue #226) before a mixer of the test's, on the test's clock: MixerDrain returns at
 * once, as on the device, MixerGetNumBytes falls as the mixer takes the stream, and what it took sounds LATENCY later
 * (the Dot 2's 95 ms, board.music_latency_ms).  A follow-up listens as soon as play_close returns: the speaker has to
 * be silent by then, and the close itself PLAY_TAIL_MS past (the order the reporter tried).  A chime before its
 * message waits for the queue alone, and a wake word, the button or a "stop" meanwhile (core_tts_flushing) ends either
 * wait at once and drops what is left. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(NATIVE_AUDIO_LIPC)
#include <pthread.h>
#include "fake_lipc.h"
#endif

static int t_usleep(unsigned us);
#define usleep t_usleep
#include "../../src/hassmic/audio_mixer.c"
#undef usleep

static int fails;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

#define BPMS 96                     /* 48 kHz mono s16: bytes a millisecond */
#define RING (800 * BPMS)           /* 16 blocks of 50 ms */
#define LATENCY 95

static long now_ms, pickup, cut_at, silent_at, closed_at;
static int stuck, queued, flushed, closed, drained;
static char block[50 * BPMS];
#if defined(NATIVE_AUDIO_LIPC)
static char core_run_output[256];
static pthread_mutex_t spawn_lock = PTHREAD_MUTEX_INITIALIZER;
static int spawn_count;
static int core_run_count;
static char spawn_args[4][128];
static int stock_set_started, stock_set_delay_ms;
static char stock_set_args[3][128];
#endif

/* one millisecond of the mixer's */
static void tick(void)
{
    now_ms++;
    if (stuck || now_ms < pickup || !queued) return;
    queued -= queued < BPMS ? queued : BPMS;
    silent_at = now_ms + LATENCY;
}
static int t_usleep(unsigned us) { for (unsigned i = 0; i < us / 1000; i++) tick(); return 0; }

MixerHandle MixerOpenPlay(unsigned r, unsigned c, unsigned b, const char *type) { (void)r; (void)c; (void)b; (void)type; return block; }
void *MixerGetBufPlay(MixerHandle h, int *status, unsigned *n)
{
    (void)h; *status = 0; *n = sizeof block;
    while (queued + (int)sizeof block > RING) tick();       /* full: waits for a block */
    return block;
}
int MixerReleaseBufPlay(MixerHandle h, unsigned n) { (void)h; queued += (int)n; return 0; }
int MixerDrain(MixerHandle h) { (void)h; drained++; return 0; }
int MixerFlush(MixerHandle h) { (void)h; flushed++; queued = 0; return 0; }
int MixerClose(MixerHandle h) { (void)h; closed++; closed_at = now_ms; return 0; }
unsigned MixerGetNumBytes(MixerHandle h) { (void)h; return (unsigned)queued; }
int core_tts_flushing(void) { return cut_at && now_ms >= cut_at; }

/* the rest of audio_mixer.c's calls, not used here */
MixerHandle MixerOpenRec(const char *t) { (void)t; return NULL; }
void *MixerGetBufRec(MixerHandle h, int *s, unsigned *n) { (void)h; (void)s; (void)n; return NULL; }
int MixerReleaseBufRec(MixerHandle h) { (void)h; return 0; }
unsigned MixerGetRate(MixerHandle h) { (void)h; return 0; }
unsigned MixerGetNumCh(MixerHandle h) { (void)h; return 0; }
unsigned MixerGetSampleSizeBits(MixerHandle h) { (void)h; return 0; }
#if defined(NATIVE_AUDIO_LIPC)
void core_run(char *const argv[], char *out, size_t n)
{
    pthread_mutex_lock(&spawn_lock); core_run_count++; pthread_mutex_unlock(&spawn_lock);
    if (argv[0] && !strcmp(argv[0], "/system/bin/audio_manager_set_prop")) {
        struct timespec delay;
        int ms;
        pthread_mutex_lock(&spawn_lock);
        for (int i = 0; i < 3; i++) snprintf(stock_set_args[i], sizeof stock_set_args[i], "%s", argv[i] ? argv[i] : "");
        stock_set_started++; ms = stock_set_delay_ms;
        pthread_mutex_unlock(&spawn_lock);
        delay.tv_sec = ms / 1000; delay.tv_nsec = (long)(ms % 1000) * 1000000L;
        if (ms) nanosleep(&delay, NULL);
        FakeLipcSetValue(argv[1], atoi(argv[2]));
    } else if (argv[0] && !strcmp(argv[0], "/system/bin/lipc-set-prop") && argv[3] &&
               !strcmp(argv[3], "A2DPSourceConnect") && argv[4]) {
        FakeLipcSetOutputDevice(argv[4][0] == '1' ? "BT##Test" : "SPEAKER##");
        if (n) snprintf(out, n, "Success\n");
    } else if (argv[0] && !strcmp(argv[0], "/system/bin/lipc-set-prop") && argv[1] &&
               !strcmp(argv[1], "-s") && argv[2] && !strcmp(argv[2], "com.doppler.lasp") && argv[3] &&
               !strcmp(argv[3], "LASP_CMD_SET_USER_EQ_INFO") && argv[4]) {
        FakeLipcSetEqJson(argv[4]);
        if (n) snprintf(out, n, "Success\n");
    } else if (argv[0] && !strcmp(argv[0], "/system/bin/lipc-set-prop") && argv[1] &&
               !strcmp(argv[1], "-i") && argv[2] && !strcmp(argv[2], "com.doppler.lasp") && argv[3] && argv[4]) {
        if (!strcmp(argv[3], "LASP_CMD_SET_LISTENING_MODE")) FakeLipcSetListeningMode(atoi(argv[4]));
        else if (!strcmp(argv[3], "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED")) FakeLipcStreamStopped();
        if (n) snprintf(out, n, "Success\n");
    } else if (n) snprintf(out, n, "%s", core_run_output);
}
void core_spawn(char *const argv[])
{
    pthread_mutex_lock(&spawn_lock);
    for (int i = 0; i < 4; i++) snprintf(spawn_args[i], sizeof spawn_args[i], "%s", argv[i] ? argv[i] : "");
    spawn_count++;
    pthread_mutex_unlock(&spawn_lock);
}
#else
void core_run(char *const argv[], char *out, size_t n) { (void)argv; if (n) out[0] = 0; }
void core_spawn(char *const argv[]) { (void)argv; }
#endif
const struct board board;

#if defined(NATIVE_AUDIO_LIPC)
static long elapsed_ms(struct timespec start, struct timespec end)
{
    return (end.tv_sec - start.tv_sec) * 1000 + (end.tv_nsec - start.tv_nsec) / 1000000;
}

static int wait_for_value(const char *property, int wanted)
{
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 1000000L };
    for (int i = 0; i < 2000; i++) {
        if (FakeLipcGetValue(property) == wanted) return 1;
        nanosleep(&pause, NULL);
    }
    return 0;
}

static int wait_for_set_started(int count)
{
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 1000000L };
    for (int i = 0; i < 2000; i++) {
        if (FakeLipcSetStarted() >= count) return 1;
        nanosleep(&pause, NULL);
    }
    return 0;
}

static int wait_for_lasp_set_calls(int count, int timeout_ms)
{
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 1000000L };
    for (int i = 0; i < timeout_ms; i++) {
        if (FakeLipcLaspSetCalls() >= count) return 1;
        nanosleep(&pause, NULL);
    }
    return 0;
}

static int wait_for_lasp_state(int wanted, int timeout_ms)
{
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 1000000L };
    for (int i = 0; i < timeout_ms; i++) {
        if (FakeLipcGetListeningMode() == wanted) return 1;
        nanosleep(&pause, NULL);
    }
    return 0;
}

static int wait_for_lasp_events(int count, int timeout_ms)
{
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 1000000L };
    for (int i = 0; i < timeout_ms; i++) {
        if (FakeLipcLaspEventCount() >= count) return 1;
        nanosleep(&pause, NULL);
    }
    return 0;
}

static int wait_for_stock_set(int count)
{
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 1000000L };
    for (int i = 0; i < 2000; i++) {
        int current;
        pthread_mutex_lock(&spawn_lock); current = stock_set_started; pthread_mutex_unlock(&spawn_lock);
        if (current >= count) return 1;
        nanosleep(&pause, NULL);
    }
    return 0;
}

static int wait_for_values(const char *a, int av, const char *b, int bv, int timeout_ms)
{
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 1000000L };
    for (int i = 0; i < timeout_ms; i++) {
        if (FakeLipcGetValue(a) == av && FakeLipcGetValue(b) == bv) return 1;
        nanosleep(&pause, NULL);
    }
    return 0;
}

static void *volume_producer(void *unused)
{
    (void)unused;
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 2000000L };
    for (int i = 0; i < 500; i++) { vol_write(VOL_MAIN, i % 100); nanosleep(&pause, NULL); }
    return NULL;
}

static void volume_tests(void)
{
    struct timespec start, end;
    int before;
    FakeLipcReset();
    check(vol_read(VOL_MAIN, 7) == 20, "native volume getter reads MainVolume");
    FakeLipcSetValue("MainVolume", 101);
    snprintf(core_run_output, sizeof core_run_output, "73\n");
    check(vol_read(VOL_MAIN, 7) == 73, "invalid native value falls back to the stock wrapper");
    FakeLipcFailGet(1);
    check(vol_read(VOL_MAIN, 7) == 73, "native getter errors fall back to the stock wrapper");

    FakeLipcReset(); FakeLipcSetDelayMs(250);
    clock_gettime(CLOCK_MONOTONIC, &start);
    vol_write(VOL_MAIN, 30);
    clock_gettime(CLOCK_MONOTONIC, &end);
    check(elapsed_ms(start, end) < 100, "native setter returns without waiting for LIPC");
    check(wait_for_set_started(1), "native setter worker starts the first write");
    vol_write(VOL_MAIN, 31); vol_write(VOL_MAIN, 32);
    check(wait_for_value("MainVolume", 32), "queued writes preserve the latest requested volume");

    FakeLipcReset(); FakeLipcSetDelayMs(40);
    vol_write(VOL_MAIN, 10);
    check(wait_for_set_started(1), "second test starts a new native write");
    vol_write(VOL_TTS, 33); vol_write(VOL_MUTE, 1);
    pthread_t producer;
    int producer_rc = pthread_create(&producer, NULL, volume_producer, NULL);
    check(!producer_rc, "continuous MainVolume writer starts");
    if (!producer_rc) {
        check(wait_for_values("TTSVolume", 33, "Mute", 1, 500), "round-robin queue serves TTS and Mute during continuous volume writes");
        pthread_join(producer, NULL);
        check(wait_for_value("MainVolume", 99), "continuous writer's final volume is retained");
    }

    FakeLipcReset(); FakeLipcFailSet(1);
    pthread_mutex_lock(&spawn_lock); before = stock_set_started; stock_set_delay_ms = 250; pthread_mutex_unlock(&spawn_lock);
    vol_write(VOL_MAIN, 30);
    check(wait_for_stock_set(before + 1), "failed native setter uses a synchronous wrapper fallback in the worker");
    vol_write(VOL_MAIN, 31);
    check(wait_for_value("MainVolume", 31), "newer LIPC write follows and wins over a delayed wrapper fallback");

    FakeLipcFailSet(1);
    pthread_mutex_lock(&spawn_lock); before = stock_set_started; stock_set_delay_ms = 0; pthread_mutex_unlock(&spawn_lock);
    vol_write(VOL_TTS, 44);
    check(wait_for_stock_set(before + 1), "failed native TTS setter falls back to the stock wrapper");
    pthread_mutex_lock(&spawn_lock);
    check(!strcmp(stock_set_args[0], "/system/bin/audio_manager_set_prop") &&
          !strcmp(stock_set_args[1], "TTSVolume") && !strcmp(stock_set_args[2], "44"),
          "setter fallback preserves property and value");
    pthread_mutex_unlock(&spawn_lock);
    check(wait_for_value("TTSVolume", 44), "stock fallback finishes before route tests");
}

static void audio_event_tests(void)
{
    struct timespec pause = { .tv_sec = 0, .tv_nsec = 1000000L };
    FakeLipcReset();
    for (int i = 0; i < 1000 && !FakeLipcSubscribeCount(); i++) {
        audio_volume_event_pending();
        nanosleep(&pause, NULL);
    }
    check(FakeLipcSubscribeCount() == 1, "native audiod event client subscribes once");
    FakeLipcEmitEvent("com.doppler.audiod", "UnrelatedEvent");
    check(!audio_volume_event_pending(), "unrelated audiod events do not request volume synchronization");
    FakeLipcEmitEvent("com.doppler.audiod", "MainVolumeChanged");
    FakeLipcEmitEvent("com.doppler.audiod", "DebouncedMainVolumeChanged");
    check(audio_volume_event_pending() && !audio_volume_event_pending(), "volume notifications coalesce into one sync request");
    FakeLipcEmitEvent("com.doppler.audiod", "TTSVolumeChanged");
    check(audio_volume_event_pending(), "TTSVolumeChanged requests authoritative volume synchronization");
    FakeLipcEmitEvent("com.doppler.audiod", "MuteChanged");
    check(audio_volume_event_pending(), "MuteChanged requests playback-mute synchronization");
    FakeLipcEmitEvent("com.doppler.other", "MainVolumeChanged");
    check(!audio_volume_event_pending(), "same-named events from another source are ignored");
    FakeLipcEmitEvent(NULL, "MainVolumeChanged");
    check(audio_volume_event_pending(), "subscribed events with unavailable publisher metadata use the subscription scope");
}

static void route_tests(void)
{
    FakeLipcReset();
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    audio_a2dp_reset();
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 0 && FakeLipcStringGetCalls() == 1,
          "native OutputDevice getter avoids a subprocess when already on the Echo speaker");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset(); FakeLipcSetOutputDevice("BT##Test");
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    audio_a2dp_reset();
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 0 && !strcmp(FakeLipcGetOutputDevice(), "SPEAKER##") && FakeLipcStringGetCalls() == 2 &&
          FakeLipcStringSetCalls() == 1 && !strcmp(FakeLipcA2dpRequest(), "0:000000000000"),
          "reset disconnects through native LIPC and verifies the Echo route");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset();
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    int route_status = audio_a2dp_route(1, 0x001122334455ULL, "Test");
    pthread_mutex_lock(&spawn_lock);
    check(route_status == 0 && core_run_count == 0 && !strcmp(FakeLipcGetOutputDevice(), "BT##Test") && FakeLipcStringGetCalls() == 1 &&
          FakeLipcStringSetCalls() == 1 && !strcmp(FakeLipcA2dpRequest(), "1:001122334455"),
          "route connect uses native LIPC and polls OutputDevice");
    pthread_mutex_unlock(&spawn_lock);
    route_status = audio_a2dp_route(0, 0x001122334455ULL, "Test");
    check(route_status == 0 && !strcmp(FakeLipcGetOutputDevice(), "SPEAKER##") && !strcmp(FakeLipcA2dpRequest(), "0:001122334455"),
          "native route disconnect returns to the Echo speaker");

    FakeLipcReset(); FakeLipcHoldOutputDevice(1);
    route_status = audio_a2dp_route(1, 0x001122334455ULL, "Test");
    check(route_status == -1 && !strcmp(FakeLipcGetOutputDevice(), "SPEAKER##") &&
          !strcmp(FakeLipcA2dpRequest(), "1:001122334455"),
          "native route connect reports failure when OutputDevice does not move");

    FakeLipcReset(); FakeLipcFailStringSet(1);
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    audio_a2dp_route(1, 0x001122334455ULL, "Test");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 1 && FakeLipcStringSetCalls() == 1 &&
          !strcmp(FakeLipcGetOutputDevice(), "BT##Test"),
          "failed native route setter falls back to one stock CLI call");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset(); FakeLipcFailStringGet(1);
    snprintf(core_run_output, sizeof core_run_output, "SPEAKER##\n");
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    audio_a2dp_reset();
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 1 && FakeLipcStringGetCalls() == 1,
          "failed native OutputDevice getter falls back to the stock CLI");
    pthread_mutex_unlock(&spawn_lock);
}

static void eq_lipc_tests(void)
{
    static const char eq[] = "{\"bands\":[{\"name\":\"BASS\",\"level\":0},{\"name\":\"MIDRANGE\",\"level\":0},{\"name\":\"TREBLE\",\"level\":0}]}";
    char out[256];
    FakeLipcReset();
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    check(afe_eq_get(out, sizeof out) && !strcmp(out, eq), "native LASP EQ getter returns the exact JSON value");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 0 && FakeLipcStringGetCalls() == 1,
          "native LASP EQ getter avoids a subprocess");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset(); FakeLipcFailStringGet(1);
    snprintf(core_run_output, sizeof core_run_output, "%s\n", eq);
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    check(afe_eq_get(out, sizeof out) && !strncmp(out, eq, strlen(eq)) && out[strlen(eq)] == '\n',
          "failed native LASP EQ getter falls back to the stock CLI");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 1 && FakeLipcStringGetCalls() == 1,
          "LASP EQ fallback runs once after a failed native getter");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset();
    snprintf(core_run_output, sizeof core_run_output, "%s\n", eq);
    char small[8];
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    int eq_small_ok = afe_eq_get(small, sizeof small);
    pthread_mutex_lock(&spawn_lock);
    check(eq_small_ok && core_run_count == 1,
          "undersized native EQ result falls back to the bounded stock CLI output");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset();
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    check(!afe_eq_get(out, 0), "LASP EQ getter rejects an empty output buffer");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 0 && FakeLipcStringGetCalls() == 0,
          "empty LASP EQ output does not call LIPC or the stock CLI");
    pthread_mutex_unlock(&spawn_lock);
}

static void afe_lasp_tests(void)
{
    struct timespec start, end;
    static const char eq[] = "{\"bands\":[{\"name\":\"BASS\",\"level\":1},{\"name\":\"MIDRANGE\",\"level\":0},{\"name\":\"TREBLE\",\"level\":0}]}";
    FakeLipcReset(); FakeLipcSetDelayMs(150);
    clock_gettime(CLOCK_MONOTONIC, &start);
    afe_listening(1);
    clock_gettime(CLOCK_MONOTONIC, &end);
    check(elapsed_ms(start, end) < 100, "LASP listening setter does not block the core-lock caller");
    clock_gettime(CLOCK_MONOTONIC, &start);
    afe_listening(0);
    clock_gettime(CLOCK_MONOTONIC, &end);
    check(elapsed_ms(start, end) < 100, "queued LASP transition also returns promptly");
    check(wait_for_lasp_set_calls(2, 2000) && FakeLipcLaspSetValueAt(0) == 1 &&
          FakeLipcLaspSetValueAt(1) == 0 && FakeLipcGetListeningMode() == 0,
          "native LASP listening transitions retain FIFO order");

    FakeLipcReset(); FakeLipcFailSet(1);
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    afe_listening(1);
    check(wait_for_lasp_state(1, 2000), "failed native LASP setter falls back to the stock command");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 1, "LASP setter fallback completes in its worker before the next task");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset();
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    afe_listening(1); afe_stream_stopped(); afe_listening(1);
    check(wait_for_lasp_set_calls(3, 2000) && FakeLipcGetListeningMode() == 1,
          "native stream-stopped stays ordered between native listening commands");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 0, "native stream-stopped avoids the stock CLI on success");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset(); FakeLipcSetDelayMs(150);
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    clock_gettime(CLOCK_MONOTONIC, &start);
    afe_eq_set(eq);
    clock_gettime(CLOCK_MONOTONIC, &end);
    check(elapsed_ms(start, end) < 100, "native EQ setter does not block the core-lock caller");
    check(wait_for_lasp_events(1, 2000) && FakeLipcStringSetCalls() == 1 && !strcmp(FakeLipcGetEqJson(), eq),
          "native EQ update is copied into the worker and applied through LIPC");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 0, "successful native EQ setter avoids a subprocess");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset(); FakeLipcFailStringSet(1);
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    afe_eq_set(eq);
    check(wait_for_lasp_events(1, 2000) && !strcmp(FakeLipcLaspEventAt(0), "eq-wrapper") &&
          !strcmp(FakeLipcGetEqJson(), eq), "failed native EQ setter falls back to the stock command");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 1, "EQ fallback completes in the ordered worker");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset();
    afe_listening(1); afe_eq_set(eq); afe_stream_stopped(); afe_listening(1);
    check(wait_for_lasp_events(4, 2000) &&
          !strcmp(FakeLipcLaspEventAt(0), "listening-on") && !strcmp(FakeLipcLaspEventAt(1), "eq-set") &&
          !strcmp(FakeLipcLaspEventAt(2), "stream-stopped") && !strcmp(FakeLipcLaspEventAt(3), "listening-on"),
          "native EQ writes stay ordered with LASP listening and stream-stopped commands");

    FakeLipcReset();
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    afe_listening(1); afe_eq_set(eq);
    char arbitration[512]; int attempted = 0;
    int got = afe_arbitration(1234, 1456, arbitration, sizeof arbitration, &attempted);
    check(got && attempted && strstr(arbitration, "\"voiceEnergy\":8717") &&
          !strcmp(FakeLipcGetWakewordMetadata(), "{\"timestamp_before_ww_start\":1234,\"timestamp_before_ww_end\":1456}"),
          "native wake arbitration sets exact mic-clock metadata and returns the bounded JSON reply");
    afe_stream_stopped(); afe_listening(1);
    check(wait_for_lasp_events(6, 2000) &&
          !strcmp(FakeLipcLaspEventAt(0), "listening-on") && !strcmp(FakeLipcLaspEventAt(1), "eq-set") &&
          !strcmp(FakeLipcLaspEventAt(2), "metadata-set") && !strcmp(FakeLipcLaspEventAt(3), "arbitration-get") &&
          !strcmp(FakeLipcLaspEventAt(4), "stream-stopped") && !strcmp(FakeLipcLaspEventAt(5), "listening-on"),
          "metadata, side-effectful arbitration, stream cleanup and listening transitions retain FIFO order");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 0 && FakeLipcArbitrationGetCalls() == 1,
          "native arbitration path avoids subprocesses and calls the side-effectful getter once");
    pthread_mutex_unlock(&spawn_lock);

    FakeLipcReset(); FakeLipcFailArbitrationGet(1);
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    attempted = 0;
    check(!afe_arbitration(2000, 2200, arbitration, sizeof arbitration, &attempted) && attempted &&
          FakeLipcGetListeningMode() == 1 && FakeLipcArbitrationGetCalls() == 1,
          "failed arbitration getter still reports that its side effect may have started diagnostics");
    if (attempted) afe_stream_stopped(); /* main.c does this even when the response is unusable */
    check(wait_for_lasp_events(3, 2000) && !strcmp(FakeLipcLaspEventAt(2), "stream-stopped") &&
          FakeLipcGetListeningMode() == 0,
          "getter error still queues stream-stopped cleanup");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 0 && FakeLipcArbitrationGetCalls() == 1,
          "failed side-effectful getter is never retried through the CLI");
    pthread_mutex_unlock(&spawn_lock);

    const char *bad_replies[] = { "not-json", "{\"voiceEnergy\":7junk,\"ambientEnergy\":2}", "{\"voiceEnergy\":7}",
                                  "{\"voiceEnergy\":-1,\"ambientEnergy\":2}" };
    for (size_t i = 0; i < sizeof bad_replies / sizeof bad_replies[0]; i++) {
        FakeLipcReset(); FakeLipcSetArbitrationJson(bad_replies[i]);
        attempted = 0;
        check(!afe_arbitration(3000, 3200, arbitration, sizeof arbitration, &attempted) && attempted,
              i == 2 ? "missing arbitration field is rejected after the getter was attempted" :
                  "malformed arbitration JSON is rejected after the getter was attempted");
        if (attempted) afe_stream_stopped();
        check(wait_for_lasp_events(3, 2000) && FakeLipcGetListeningMode() == 0 &&
              !strcmp(FakeLipcLaspEventAt(2), "stream-stopped"),
              "malformed arbitration result still receives cleanup");
    }

    FakeLipcReset();
    char tiny[8]; attempted = 0;
    check(!afe_arbitration(4000, 4200, tiny, sizeof tiny, &attempted) && attempted && !tiny[0] &&
          FakeLipcArbitrationGetCalls() == 1,
          "oversized arbitration reply is rejected, cleared and not fetched a second time");
    if (attempted) afe_stream_stopped();
    check(wait_for_lasp_events(3, 2000) && FakeLipcGetListeningMode() == 0,
          "oversized arbitration reply still receives cleanup");

    FakeLipcReset(); FakeLipcSetListeningMode(1); FakeLipcFailSet(1);
    pthread_mutex_lock(&spawn_lock); core_run_count = 0; pthread_mutex_unlock(&spawn_lock);
    afe_stream_stopped();
    check(wait_for_lasp_events(2, 2000) &&
          !strcmp(FakeLipcLaspEventAt(0), "stream-stopped-fail") &&
          !strcmp(FakeLipcLaspEventAt(1), "stream-stopped-cli") && FakeLipcGetListeningMode() == 0,
          "failed native stream-stopped setter falls back to the stock command");
    pthread_mutex_lock(&spawn_lock);
    check(core_run_count == 1, "stream-stopped fallback runs once in the ordered worker");
    pthread_mutex_unlock(&spawn_lock);
}
#endif

/* ms of a reply written, then closed; returns how long the close took.  cut: that long into the close */
static long reply(int ms, enum play_end how, long cut)
{
    static char pcm[3000 * BPMS];
    now_ms = 1000; queued = flushed = closed = drained = 0; cut_at = 0; silent_at = 0; pickup = now_ms + 20;
    play_open(48000, 1);
    play_write(pcm, (size_t)ms * BPMS);
    long t = now_ms;
    if (cut >= 0) cut_at = t + cut;
    play_close(how);
    play_close(how);                                        /* closed already: nothing */
    return now_ms - t;
}

int main(void)
{
#if defined(NATIVE_AUDIO_LIPC)
    volume_tests();
    route_tests();
    eq_lipc_tests();
    afe_lasp_tests();
    audio_event_tests();
#endif
    long t = reply(2500, PLAY_OUT, -1);
    printf("     a reply of 2.5 s: closed after %ld ms, the speaker silent %ld ms before\n", t, now_ms - silent_at);
    check(!queued && silent_at && now_ms >= silent_at, "a reply's end: the speaker is silent before the close returns");
    check(t <= 800 + PLAY_TAIL_MS + 2 * PLAY_STEP_MS, "... within the ring and the tail");
    check(drained == 1 && closed == 1 && !flushed, "... drained, closed once, nothing dropped");
    check(now_ms - closed_at >= PLAY_TAIL_MS, "... the tail after the close, not before it");

    t = reply(120, PLAY_OUT, -1);
    check(!queued && silent_at && now_ms >= silent_at && t < 400, "a reply of 120 ms, not picked up yet at the close: heard out too");

    t = reply(400, PLAY_NEXT, -1);
    check(!queued && !flushed && t >= 400 && t <= 400 + 20 + PLAY_STEP_MS, "a chime before its message: the queue alone, no tail");

    t = reply(2500, PLAY_OUT, 100);
    check(t <= 100 + PLAY_STEP_MS && flushed == 1 && closed == 1 && !queued, "a wake word while the queue drains: the rest dropped, at once");
    t = reply(2500, PLAY_OUT, 0);
    check(t == 0 && flushed == 1 && closed == 1, "... cut as the close begins: no wait at all");
    t = reply(400, PLAY_NEXT, 50);
    check(t <= 50 + PLAY_STEP_MS && flushed == 1, "... during a chime");
    t = reply(120, PLAY_OUT, 200);
    check(t <= 200 + PLAY_STEP_MS && closed == 1 && now_ms > closed_at && now_ms - closed_at < PLAY_TAIL_MS, "... in the tail: the tail ends");

    t = reply(700, PLAY_CUT, -1);
    check(t == 0 && flushed == 1 && !drained && closed == 1, "a cut: dropped and closed without a wait");

    stuck = 1;
    t = reply(700, PLAY_OUT, -1);
    check(t == PLAY_DRAIN_MS + PLAY_TAIL_MS && closed == 1, "a mixer that takes nothing: given up after PLAY_DRAIN_MS");

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
