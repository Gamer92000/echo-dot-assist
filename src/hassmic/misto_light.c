#include "core.h"
#include "misto_lipc.h"
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define CHANNELS 36
static const char mute_dim[] = "/sys/class/gpio/gpio194/value";
static unsigned maximum[CHANNELS];
static atomic_int applied = -1;

int misto_led_auto_level(void)
{
    return atomic_load(&applied);
}

static void channel_path(char *path, size_t size, int channel, const char *entry)
{
    snprintf(path, size, "/sys/class/leds/lp5523:%d:channel%d/%s",
             channel / 9, channel % 9, entry);
}

static int read_value(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int value;
    int parsed = fscanf(f, "%d", &value);
    fclose(f);
    return parsed == 1 ? value : -1;
}

static int write_value(const char *path, unsigned value)
{
    char text[16];
    int length = snprintf(text, sizeof text, "%u\n", value);
    int fd = open(path, O_WRONLY);
    if (fd < 0) return -1;
    ssize_t written = write(fd, text, length);
    int closed = close(fd);
    return written == length && !closed ? 0 : -1;
}

static unsigned current(int channel, int percent)
{
    return (maximum[channel] * percent + 50) / 100;
}

static int set_current(int percent)
{
    int failed = 0;
    for (int i = 0; i < CHANNELS; i++) {
        char path[80];
        channel_path(path, sizeof path, i, "led_current");
        failed |= write_value(path, current(i, percent)) < 0;
    }
    return failed ? -1 : 0;
}

static void *light_worker(void *arg)
{
    (void)arg;
    const char *service = "com.doppler.ledd";
    char first[80];
    channel_path(first, sizeof first, 0, "led_current");
    float filtered = NAN;
    int owned = 0, previous = -1, dim = 0;
    unsigned tick = 0;
    for (;; sleep(1), tick++) {
        /* ledd still owns patterns and volume. Disable its competing current
         * updates if an image started the factory ALS engine. */
        int check = !owned || tick % 5 == 0;
        if (!owned || tick % 30 == 0) {
            int enabled, off = 0;
            owned = !misto_lipc_int(service, "AlsLedEnabled", NULL, &enabled) &&
                    (!enabled || !misto_lipc_int(service, "AlsLedEnabled", &off, NULL));
            if (!owned) continue;
        }

        float sample = core_light_reading();
        if (isnan(sample)) filtered = NAN;
        else if (isnan(filtered)) filtered = sample;
        else filtered += (sample - filtered) / 3;

        int automatic = core_led_auto(-1);
        /* Approximate curve for the uncalibrated Echo 1 ADC. A covered sensor
         * measured about 50 counts, and a flashlight about 140 counts. */
        float fraction = (filtered - 55) / (140 - 55);
        int level = automatic ? (isnan(fraction) ? 100 : 25 + lroundf(75 * fminf(1, fmaxf(0, fraction))))
                              : core_led_brightness(-1);
        if (level != previous && (!automatic || previous < 0 || abs(level - previous) >= 3))
            check = 1;
        else if (previous >= 0)
            level = previous;

        if (check && (level != previous || read_value(first) != (int)current(0, level))) {
            if (!set_current(level)) {
                previous = level;
                atomic_store(&applied, level);
            } else {
                previous = -1;  /* retry a partial write on the next sample */
            }
        }

        /* GPIO 194 selects the factory dim resistor (1) or bright (0).
         * It does not enable the LED or control the microphone. */
        if (level <= 40) dim = 1;
        else if (level >= 50) dim = 0;
        int old_dim = read_value(mute_dim);
        if (old_dim >= 0 && old_dim != dim) write_value(mute_dim, dim);
    }
    return NULL;
}

void misto_led_brightness_start(void)
{
    const char *adc_enable = "/sys/bus/i2c/devices/2-0032/int_adc_enable";
    if (read_value(adc_enable) == 0) write_value(adc_enable, 1);
    for (int i = 0; i < CHANNELS; i++) {
        char path[80];
        channel_path(path, sizeof path, i, "max_current");
        int value = read_value(path);
        if (value <= 0 || value > 255) return;
        maximum[i] = value;
        channel_path(path, sizeof path, i, "led_current");
        if (access(path, W_OK) < 0) return;
    }
    pthread_t thread;
    atomic_store(&applied, 100);
    if (pthread_create(&thread, NULL, light_worker, NULL)) atomic_store(&applied, -1);
    else pthread_detach(thread);
}
