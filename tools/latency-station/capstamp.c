/* capstamp: the latency station's capture (docs/sendspin-latency.md), on the station's Pi.
 *
 * Records the I2S microphone and, beside the samples, where the capture stood on CLOCK_MONOTONIC: ALSA's status
 * (hw_ptr and its timestamp) polled every POLL_US, one line each time the position moved.  A line is "<frame> <ns>":
 * frame = the count of frames captured at that moment (frames read + avail), ns = the status timestamp.  The
 * timestamp is taken when the kernel looks at the DMA position, which is at or after the moment the position got
 * there, never before: the fit (fit.py) takes the early edge of the cloud.
 *
 *   capstamp [-D hw:1,0] [-r 48000] [-s seconds] [-M] [-w audio.raw] stamps.txt
 *
 * Stamps on CLOCK_MONOTONIC_RAW, the clock aiosendspin's server keeps (clock.py RawMonotonicClock): the crystal as it
 * is.  On a Pi 4 the I2S clock comes from the same crystal, measured -0.03 ppm against it, the same run after run.
 * -M: CLOCK_MONOTONIC instead, which runs at the rate NTP steers it to (timesyncd: -12 ppm, changed between runs).
 *
 * audio.raw: the left channel (the INMP441 with L/R to ground) as little-endian int32, from frame 0 on.
 * SIGTERM or SIGINT ends it early, files whole: the run's caller stops it once the player is done. */
#define _GNU_SOURCE
#include <alsa/asoundlib.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

#define POLL_US 25       /* the position moves in DMA bursts (16 frames, 333 us on a Pi 4); polled every 250 us
                          * plus the default 50 us timer slack, the looks locked to the bursts and most stamps came
                          * at one delay after the step: well under a burst, the first look after each step falls
                          * anywhere in [0, POLL_US + wake-up] and the edge is sharp */
#define PERIOD 480       /* 10 ms: reads, not the timing; the timing comes from the polled status */
#define PERIODS 16       /* 160 ms of buffer: a late wake-up of this process loses nothing */

static volatile sig_atomic_t stop;
static void on_stop(int sig) { (void)sig; stop = 1; }

static void die(const char *what, int e) { fprintf(stderr, "capstamp: %s: %s\n", what, snd_strerror(e)); exit(1); }

int main(int argc, char **argv)
{
    const char *dev = "hw:1,0", *wav = NULL; unsigned rate = 48000; double secs = 60; int o, raw = 1;
    while ((o = getopt(argc, argv, "D:r:s:w:M")) != -1)
        switch (o) {
        case 'D': dev = optarg; break;
        case 'r': rate = (unsigned)atoi(optarg); break;
        case 's': secs = atof(optarg); break;
        case 'w': wav = optarg; break;
        case 'M': raw = 0; break;
        default: fprintf(stderr, "usage: capstamp [-D dev] [-r rate] [-s secs] [-M] [-w audio.raw] stamps.txt\n"); return 2;
        }
    if (optind != argc - 1) { fprintf(stderr, "capstamp: one output file for the stamps\n"); return 2; }
    FILE *st_out = fopen(argv[optind], "w"), *au_out = wav ? fopen(wav, "wb") : NULL;
    if (!st_out || (wav && !au_out)) { perror("capstamp: open"); return 1; }

    snd_pcm_t *pcm; snd_pcm_hw_params_t *hw; snd_pcm_sw_params_t *sw; int e;
    if ((e = snd_pcm_open(&pcm, dev, SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK)) < 0) die("open", e);
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(pcm, hw);
    /* no plugin between us and the hardware: hw: device, its own rate, no resampling */
    if ((e = snd_pcm_hw_params_set_rate_resample(pcm, hw, 0)) < 0) die("resample off", e);
    if ((e = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0) die("access", e);
    if ((e = snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S32_LE)) < 0) die("format", e);
    if ((e = snd_pcm_hw_params_set_channels(pcm, hw, 2)) < 0) die("channels", e);   /* 64 bit clocks a frame */
    if ((e = snd_pcm_hw_params_set_rate(pcm, hw, rate, 0)) < 0) die("rate", e);
    snd_pcm_uframes_t period = PERIOD, buffer = PERIOD * PERIODS;
    if ((e = snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, 0)) < 0) die("period", e);
    if ((e = snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer)) < 0) die("buffer", e);
    if ((e = snd_pcm_hw_params(pcm, hw)) < 0) die("hw params", e);
    snd_pcm_sw_params_alloca(&sw);
    snd_pcm_sw_params_current(pcm, sw);
    if ((e = snd_pcm_sw_params_set_tstamp_mode(pcm, sw, SND_PCM_TSTAMP_ENABLE)) < 0) die("tstamp mode", e);
    if ((e = snd_pcm_sw_params_set_tstamp_type(pcm, sw, raw ? SND_PCM_TSTAMP_TYPE_MONOTONIC_RAW : SND_PCM_TSTAMP_TYPE_MONOTONIC)) < 0) die("tstamp type", e);
    if ((e = snd_pcm_sw_params(pcm, sw)) < 0) die("sw params", e);
    fprintf(st_out, "# dev %s rate %u period %lu buffer %lu clock %s\n", dev, rate, period, buffer, raw ? "monotonic_raw" : "monotonic");

    int32_t *buf = malloc(period * 2 * sizeof *buf), *left = malloc(period * sizeof *left);
    snd_pcm_status_t *status; snd_pcm_status_alloca(&status);
    unsigned long long done = 0, last = ~0ULL, want = (unsigned long long)(secs * rate), lines = 0;
    struct sigaction sa = { .sa_handler = on_stop };
    sigaction(SIGTERM, &sa, NULL); sigaction(SIGINT, &sa, NULL);
    if ((e = snd_pcm_start(pcm)) < 0) die("start", e);
    prctl(PR_SET_TIMERSLACK, 1UL);   /* the nap as asked, not rounded up by 50 us */
    struct timespec nap = { 0, POLL_US * 1000L };
    while (done < want && !stop) {
        if ((e = snd_pcm_status(pcm, status)) < 0) die("status", e);
        if (snd_pcm_status_get_state(status) == SND_PCM_STATE_XRUN) { fprintf(stderr, "capstamp: overrun at frame %llu\n", done); return 1; }
        snd_htimestamp_t ts; snd_pcm_status_get_htstamp(status, &ts);
        unsigned long long pos = done + snd_pcm_status_get_avail(status);
        if (pos != last && (ts.tv_sec || ts.tv_nsec)) {
            fprintf(st_out, "%llu %lld\n", pos, (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec);
            last = pos; lines++;
        }
        snd_pcm_sframes_t n = snd_pcm_readi(pcm, buf, period);
        if (n == -EAGAIN || n == -EINTR) { nanosleep(&nap, NULL); continue; }
        if (n < 0) die("read", (int)n);
        if (au_out) { for (snd_pcm_sframes_t i = 0; i < n; i++) left[i] = buf[2 * i]; fwrite(left, sizeof *left, n, au_out); }
        done += n;
    }
    fprintf(stderr, "capstamp: %llu frames, %llu stamps\n", done, lines);
    snd_pcm_close(pcm); fclose(st_out); if (au_out) fclose(au_out);
    return 0;
}
