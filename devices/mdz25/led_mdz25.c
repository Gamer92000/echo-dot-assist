/* MDZ-25-DA IS31FL3236A adapter. The kernel accepts text commands
 * "<index> 0xBBGGRR" at this sysfs node.
 * The existing L09G light API is retained as an internal Xiaomi-port ABI. */
#include "led_l09g.h"
#include "statefile.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define LEDS 12
#define WAKE_MS 200
#define END_MS 467
#define FRAME_MS 40

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int muted, activity, last_activity, call_state, volume = -1, started, pending;
static long long wake_at, end_at, activity_at;
static struct l09g_light ambient = { 0, 0.5f, 1, 1, 1, 1 };

static float clamp(float v) { return !isfinite(v) || v < 0 ? 0 : v > 1 ? 1 : v; }
static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static void light_path(char *path, size_t size)
{
    const char *state = getenv("HASSMIC_STATE");
    snprintf(path, size, "%s/light-ring", state ? state : "/data/mdz25-assist/state");
}
static void normalize(struct l09g_light *light)
{
    light->on = !!light->on;
    light->brightness = clamp(light->brightness);
    light->color_brightness = clamp(light->color_brightness);
    light->r = clamp(light->r); light->g = clamp(light->g); light->b = clamp(light->b);
}
static void light_load(void)
{
    char path[320]; struct l09g_light value;
    light_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    int n = fscanf(f, "%d %f %f %f %f %f", &value.on, &value.brightness,
                   &value.color_brightness, &value.r, &value.g, &value.b);
    fclose(f);
    if (n == 6) { normalize(&value); ambient = value; }
}
void l09g_light_get(struct l09g_light *light)
{
    if (!light) return;
    pthread_mutex_lock(&lock); *light = ambient; pthread_mutex_unlock(&lock);
}
void l09g_light_set(const struct l09g_light *light)
{
    if (!light) return;
    char path[320], value[160];
    pthread_mutex_lock(&lock);
    ambient = *light; normalize(&ambient);
    light_path(path, sizeof path);
    int n = snprintf(value, sizeof value, "%d %.6f %.6f %.6f %.6f %.6f\n", ambient.on,
                     ambient.brightness, ambient.color_brightness, ambient.r, ambient.g, ambient.b);
    if (n < 0 || (size_t)n >= sizeof value || statefile_write(path, 0600, value, (size_t)n))
        fprintf(stderr, "mdz25 leds: cannot save light state\n");
    pending = 1; pthread_cond_signal(&changed); pthread_mutex_unlock(&lock);
}

struct visual {
    int muted, activity, call_state, volume;
    long long wake_at, end_at, activity_at;
    struct l09g_light light;
};
static struct visual snapshot(void)
{
    return (struct visual){ muted, activity, call_state, volume, wake_at, end_at, activity_at, ambient };
}
static int animating(const struct visual *s, long long now)
{
    return s->call_state == 1 || s->call_state == 2 || s->activity == 2 || s->activity == 3 ||
           (s->activity == 1 && s->wake_at && now - s->wake_at < WAKE_MS) ||
           (!s->activity && s->end_at && now - s->end_at < END_MS);
}
static void render(uint8_t data[LEDS * 3], const struct visual *s, long long now)
{
    memset(data, 0, LEDS * 3);
    long long wake_age = now - s->wake_at, end_age = now - s->end_at;
    int waking = s->activity == 1 && s->wake_at && wake_age >= 0 && wake_age < WAKE_MS;
    int ending = !s->activity && s->end_at && end_age >= 0 && end_age < END_MS;
    long long age = now > s->activity_at ? now - s->activity_at : 0;
    float pulse = 0.04f + 0.96f * (0.5f + 0.5f * sinf((float)(now % 1200) * 6.2831853f / 1200));
    for (int i = 0; i < LEDS; i++) {
        uint8_t *p = data + i * 3;
        if (s->muted) p[0] = 100;
        else if (s->call_state == 2) { p[1] = (uint8_t)(220 * pulse); p[2] = (uint8_t)(24 * pulse); }
        else if (s->activity == 1) {
            p[1] = 30; p[2] = 255;
            if (waking && i == (7 + (int)(wake_age / 33)) % LEDS) { p[0] = 150; p[1] = p[2] = 255; }
        } else if (s->activity == 2) {
            /* Stock thinking effect: two opposite highlights chase over blue. */
            p[1] = 30; p[2] = 255;
            int step = (int)((age / 200) % 6), phase = (int)((age % 200) / 50);
            int idx = i % 6;
            if (idx == step) { p[0] = 30 + 30 * phase; p[1] = p[2] = 55 + 50 * phase; }
            else if (idx == (step + 5) % 6) { p[0] = 120 - 30 * phase; p[1] = p[2] = 205 - 50 * phase; }
        } else if (s->activity == 3) {
            /* Stock reply effect: the whole ring moves gently between two blues. */
            int phase = (int)((age % 2400) / 100);
            int n = phase < 10 ? phase : phase < 12 ? 9 : phase < 22 ? 21 - phase : 0;
            p[0] = 6 * n; p[1] = 30 + 10 * n; p[2] = 255 - 10 * n;
        }
        else if (ending) { float fade = 1.0f - (float)end_age / END_MS; p[1] = (uint8_t)(35 * fade); p[2] = (uint8_t)(150 * fade); }
        else if (s->volume >= 0) { if (i * 24 < s->volume * LEDS) p[0] = p[1] = p[2] = 70; }
        else if (s->call_state == 1) { p[1] = (uint8_t)(120 * pulse); p[2] = (uint8_t)(20 * pulse); }
        else if (s->call_state == 3) { p[1] = 110; p[2] = 20; }
        else if (s->light.on) {
            float level = 255 * s->light.brightness * s->light.color_brightness;
            p[0] = (uint8_t)(level * s->light.r + 0.5f);
            p[1] = (uint8_t)(level * s->light.g + 0.5f);
            p[2] = (uint8_t)(level * s->light.b + 0.5f);
        }
    }
}
static int put_pixel(int fd, int index, const uint8_t pixel[3])
{
    char command[40];
    int n = snprintf(command, sizeof command, "%d 0x%02x%02x%02x\n", index, pixel[2], pixel[1], pixel[0]);
    if (n <= 0 || (size_t)n >= sizeof command) { errno = EOVERFLOW; return -1; }
    if (lseek(fd, 0, SEEK_SET) < 0) return -1;
    ssize_t written;
    do { written = write(fd, command, (size_t)n); } while (written < 0 && errno == EINTR);
    if (written == n) return 0;
    if (written >= 0) errno = EIO;
    return -1;
}
static void *worker(void *arg)
{
    (void)arg;
    const char *path = getenv("MDZ25_LED_PATH");
    if (!path || !*path) path = "/sys/devices/i2c-3/3-003c/led_rgb";
    int fd = -1, retry = 0;
    long long report_at = 0;
    uint8_t last[LEDS * 3], valid[LEDS] = {0};
    for (;;) {
        pthread_mutex_lock(&lock);
        while (!pending) {
            struct visual s = snapshot();
            if (retry || animating(&s, now_ms())) {
                struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
                until.tv_nsec += (retry ? 1000 : FRAME_MS) * 1000000L;
                while (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
                pthread_cond_timedwait(&changed, &lock, &until);
                break;
            }
            pthread_cond_wait(&changed, &lock);
        }
        pending = 0; struct visual s = snapshot();
        pthread_mutex_unlock(&lock);
        uint8_t data[LEDS * 3]; render(data, &s, now_ms());
        retry = 0;
        if (fd < 0) { fd = open(path, O_WRONLY | O_CLOEXEC); memset(valid, 0, sizeof valid); }
        if (fd < 0) retry = 1;
        else for (int i = 0; i < LEDS; i++) if (!valid[i] || memcmp(data + i * 3, last + i * 3, 3)) {
            if (put_pixel(fd, i, data + i * 3)) { int error = errno; close(fd); errno = error; fd = -1; retry = 1; break; }
            memcpy(last + i * 3, data + i * 3, 3);
            valid[i] = 1;
        }
        if (retry && (!report_at || now_ms() - report_at >= 10000)) {
            fprintf(stderr, "mdz25 leds: frame failed: %s\n", strerror(errno)); report_at = now_ms();
        }
    }
    return NULL;
}
int l09g_led_start(void)
{
    pthread_mutex_lock(&lock);
    if (started) { pthread_mutex_unlock(&lock); return 0; }
    light_load();
    const char *enabled = getenv("HASSMIC_LED_ENABLE");
    if (!enabled || strcmp(enabled, "1")) {
        started = 1;
        pthread_mutex_unlock(&lock);
        fprintf(stderr, "mdz25 leds: hardware writes disabled pending physical mapping probe\n");
        return 0;
    }
    pthread_t thread;
    pending = 1;
    if (pthread_create(&thread, NULL, worker, NULL)) { pthread_mutex_unlock(&lock); return -1; }
    started = 1; pthread_detach(thread); pthread_mutex_unlock(&lock);
    return 0;
}
void l09g_led_event(const char *op, const char *pattern)
{
    if (!op || !pattern) return;
    int set = !strcmp(op, "-s");
    pthread_mutex_lock(&lock);
    if (!strcmp(pattern, "mics-off_on")) muted = set;
    else if (!strcmp(pattern, "active-start")) { if (set) { activity = 1; activity_at = wake_at = now_ms(); end_at = 0; } else if (activity == 1) { last_activity = 1; activity = 0; } }
    else if (!strcmp(pattern, "active-thinking")) { if (set) { activity = 2; activity_at = now_ms(); end_at = 0; } else if (activity == 2) { last_activity = 2; activity = 0; } }
    else if (!strcmp(pattern, "active-talking")) { if (set) { activity = 3; activity_at = now_ms(); end_at = 0; } else if (activity == 3) { last_activity = 3; activity = 0; } }
    else if (!strcmp(pattern, "active-end") && set) { activity = 0; end_at = last_activity == 3 ? now_ms() : 0; wake_at = 0; }
    else if (!strcmp(pattern, "call_outbound_ringing")) { if (set) call_state = 1; else if (call_state == 1) call_state = 0; }
    else if (!strcmp(pattern, "call_incoming")) { if (set) call_state = 2; else if (call_state == 2) call_state = 0; }
    else if (!strcmp(pattern, "call_connected")) { if (set) call_state = 3; else if (call_state == 3) call_state = 0; }
    else if (!strncmp(pattern, "volume_step-", 12)) {
        int n = atoi(pattern + 12); if (n < 0) n = 0; if (n > 24) n = 24;
        if (set) volume = n; else if (volume == n) volume = -1;
    }
    pending = 1; pthread_cond_signal(&changed); pthread_mutex_unlock(&lock);
}
