/*
 * sltime - what an OpenSL ES player's slots say is queued, against AudioTrack's own presentation timestamp
 * (AudioTrack::getTimestamp: the frame the HAL says it is presenting, and when, CLOCK_MONOTONIC).  The Android models'
 * music queue (audio_android.c s_queued_us) counts 20 ms slots not taken back yet; whatever AudioTrack and the HAL hold
 * behind them is taken as a steady latency.  The latency station found it is not steady from one stream to the next on
 * the Echo Show 5 (2026-12-02: six streams 7.7 ms apart, each steady within 0.2 ms).  This plays streams as
 * audio_android.c and sendspin.c do (150 ms of silence first, then 20 ms slots whenever the slots hold 120 ms or less)
 * and says, per stream, how far the timestamp's queue lies behind the slots' one.
 *
 * OpenSL ES has no timestamp; the player's AudioTrack is found inside libwilhelm's CAudioPlayer (SLObjectItf points at
 * its start) as the word that points at an object whose vtable is AudioTrack's (dladdr), every word probed readable
 * first.  Not in `all`.
 *
 * -N asks the players for SL_ANDROID_PERFORMANCE_NONE, AudioFlinger's normal mixer, as board.sl_perf_none has hassmic's
 * do (athena); without it OpenSL ES's default, the fast track.  The two place the timestamp differently against the
 * slots (the Show 5: 160-163 ms on the fast track, 251-258 ms on the normal mixer; issue #396).
 *
 *   sltime [-N] [-n streams] [-s seconds] [-r rate] [-c channels]
 */
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NBUF 8
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int busy, head;
static long long consumed, lens[NBUF];

static void done(SLAndroidSimpleBufferQueueItf q, void *ctx)
{
    (void)q; (void)ctx;
    pthread_mutex_lock(&lock);
    if (busy) { busy--; consumed += lens[head]; head = (head + 1) % NBUF; }
    pthread_mutex_unlock(&lock);
}

static long long mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }

struct ats { uint32_t pos; struct timespec time; char spare[64]; };     /* android::AudioTimestamp, room to spare */
static int (*get_ts)(void *track, struct ats *ts);
static int (*get_pos)(void *track, uint32_t *pos);

static int readable(const void *p)
{
    static int fd[2] = { -1, -1 };
    if (fd[0] < 0 && pipe(fd)) return 0;
    int ok = write(fd[1], p, sizeof(void *)) == sizeof(void *);
    char b[8]; if (ok) read(fd[0], b, sizeof(void *));
    return ok;
}

static void *find_track(SLObjectItf po)
{
    void *m = dlopen("libmedia.so", RTLD_NOW);
    if (!m) return NULL;
    *(void **)&get_ts = dlsym(m, "_ZN7android10AudioTrack12getTimestampERNS_14AudioTimestampE");
    *(void **)&get_pos = dlsym(m, "_ZN7android10AudioTrack11getPositionEPj");
    if (!get_ts || !get_pos) return NULL;
    char *base = (char *)po;
    for (int off = 0; off < 8192; off += sizeof(void *)) {
        if (!readable(base + off)) break;
        void *cand = *(void **)(base + off);
        if (!cand || ((uintptr_t)cand & 3) || !readable(cand)) continue;
        void *vt = *(void **)cand; Dl_info di;
        if (!vt || !dladdr(vt, &di) || !di.dli_sname) continue;
        if (strcmp(di.dli_sname, "_ZTVN7android10AudioTrackE")) continue;
        int user = -1;                          /* libwilhelm's callback user data: the CAudioPlayer (= po) */
        for (int k = 0; k < 1024 && readable((char *)cand + k); k += sizeof(void *)) if (*(void **)((char *)cand + k) == (void *)po) { user = k; break; }
        fprintf(stderr, "sltime: AudioTrack at +%d, the player as its user data at +%d\n", off, user);
        return cand;
    }
    return NULL;
}

int main(int argc, char **argv)
{
    unsigned rate = 48000, ch = 2; int o, streams = 6, secs = 10, perf_none = 0;
    while ((o = getopt(argc, argv, "Nn:s:r:c:")) != -1) {
        if (o == 'N') perf_none = 1;
        else if (o == 'n') streams = atoi(optarg);
        else if (o == 's') secs = atoi(optarg);
        else if (o == 'r') rate = (unsigned)atoi(optarg);
        else if (o == 'c') ch = (unsigned)atoi(optarg);
        else { fprintf(stderr, "usage: sltime [-N] [-n streams] [-s seconds] [-r rate] [-c channels]\n"); return 2; }
    }
    SLObjectItf eo, mo; SLEngineItf e;
    if (slCreateEngine(&eo, 0, NULL, 0, NULL, NULL) || (*eo)->Realize(eo, SL_BOOLEAN_FALSE) || (*eo)->GetInterface(eo, SL_IID_ENGINE, &e) ||
        (*e)->CreateOutputMix(e, &mo, 0, NULL, NULL) || (*mo)->Realize(mo, SL_BOOLEAN_FALSE)) { fprintf(stderr, "sltime: no engine\n"); return 1; }
    unsigned fsz = ch * 2, slot = rate * fsz / 50 & ~3u;
    char *buf = calloc(NBUF, slot);
    for (int k = 0; k < streams; k++) {
        SLObjectItf po; SLPlayItf play; SLAndroidSimpleBufferQueueItf q;
        SLDataLocator_AndroidSimpleBufferQueue loc = { SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, NBUF };
        SLDataFormat_PCM fmt = { SL_DATAFORMAT_PCM, ch, rate * 1000, SL_PCMSAMPLEFORMAT_FIXED_16, SL_PCMSAMPLEFORMAT_FIXED_16,
                                 ch == 2 ? SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT : SL_SPEAKER_FRONT_CENTER, SL_BYTEORDER_LITTLEENDIAN };
        SLDataSource src = { &loc, &fmt };
        SLDataLocator_OutputMix out = { SL_DATALOCATOR_OUTPUTMIX, mo };
        SLDataSink sink = { &out, NULL };
        const SLInterfaceID ids[] = { SL_IID_ANDROIDSIMPLEBUFFERQUEUE, SL_IID_ANDROIDCONFIGURATION };
        const SLboolean req[] = { SL_BOOLEAN_TRUE, SL_BOOLEAN_TRUE };
        if ((*e)->CreateAudioPlayer(e, &po, &src, &sink, 2, ids, req)) { fprintf(stderr, "sltime: no player\n"); return 1; }
        SLAndroidConfigurationItf cfg; SLint32 type = SL_ANDROID_STREAM_MEDIA; SLuint32 perf = SL_ANDROID_PERFORMANCE_NONE;
        if (!(*po)->GetInterface(po, SL_IID_ANDROIDCONFIGURATION, &cfg)) {
            (*cfg)->SetConfiguration(cfg, SL_ANDROID_KEY_STREAM_TYPE, &type, sizeof type);
            if (perf_none) (*cfg)->SetConfiguration(cfg, SL_ANDROID_KEY_PERFORMANCE_MODE, &perf, sizeof perf);
        }
        if ((*po)->Realize(po, SL_BOOLEAN_FALSE) || (*po)->GetInterface(po, SL_IID_PLAY, &play) ||
            (*po)->GetInterface(po, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &q) || (*q)->RegisterCallback(q, done, NULL)) { fprintf(stderr, "sltime: player refused\n"); return 1; }
        void *track = find_track(po);
        if (!track) { fprintf(stderr, "sltime: no AudioTrack found\n"); return 1; }
        busy = head = 0; consumed = 0; long long written = 0; int next = 0;
        (*play)->SetPlayState(play, SL_PLAYSTATE_PLAYING);
        long long t0 = mono_ns(), prime = (long long)rate * fsz * 150 / 1000;
        double sum = 0, sq = 0, mn = 1e9, mx = -1e9; int n = 0, bad = 0; long long first_ok = 0;
        while (mono_ns() - t0 < secs * 1000000000LL) {
            pthread_mutex_lock(&lock);
            long long queued = written - consumed; int full = busy == NBUF;
            pthread_mutex_unlock(&lock);
            if (full || (written >= prime && queued > (long long)rate * fsz * 120 / 1000)) { usleep(5000); continue; }
            /* about to write, as sendspin.c times a chunk: the slots' queue against the timestamp's */
            struct ats ts; memset(&ts, 0, sizeof ts);
            long long now = mono_ns();
            if (written >= prime && !get_ts(track, &ts) && ts.time.tv_sec) {
                long long tsn = ts.time.tv_sec * 1000000000LL + ts.time.tv_nsec;
                double presented = ts.pos + (now - tsn) * 1e-9 * rate;               /* frames at the grille by now */
                double q_ts = (written / fsz - presented) * 1000.0 / rate, q_sl = queued / (double)fsz * 1000.0 / rate;
                double d = q_ts - q_sl;
                if (now - t0 > 2000000000LL) { sum += d; sq += d * d; n++; if (d < mn) mn = d; if (d > mx) mx = d; }
                if (!first_ok) first_ok = now;
            } else if (written >= prime) bad++;
            pthread_mutex_lock(&lock);
            if ((*q)->Enqueue(q, buf + next * slot, slot)) { pthread_mutex_unlock(&lock); fprintf(stderr, "sltime: enqueue failed\n"); break; }
            lens[next] = slot; busy++; next = (next + 1) % NBUF; written += slot;
            pthread_mutex_unlock(&lock);
        }
        uint32_t pos = 0; get_pos(track, &pos);
        double m = n ? sum / n : NAN;
        printf("stream %d: timestamp minus slots %+.2f ms (std %.2f, %+.2f..%+.2f, %d samples, %d without a timestamp, first after %.0f ms), position %u\n",
               k + 1, m, n ? sqrt(sq / n - m * m) : NAN, mn, mx, n, bad, first_ok ? (first_ok - t0) / 1e6 : -1, pos);
        fflush(stdout);
        (*play)->SetPlayState(play, SL_PLAYSTATE_STOPPED);
        (*q)->Clear(q);
        (*po)->Destroy(po);
        usleep(500000);
    }
    (*mo)->Destroy(mo); (*eo)->Destroy(eo);
    return 0;
}
