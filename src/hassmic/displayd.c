#include "displayd.h"
#include "board.h"
#include "clock.h"
#include "displayd_native.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

static int ready, power = 1, brightness = 50, adaptive = 1, hours24;
static pthread_mutex_t start_lock = PTHREAD_MUTEX_INITIALIZER;

int displayd_text_valid(const char *s, size_t *bytes)
{
    size_t n;
    if (!s || (n = strlen(s)) > 255) return 0;
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 && c != '\n') return 0;
        if (c < 0x80) { i++; continue; }
        unsigned count = c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
        if (!count || i + count > n) return 0;
        for (unsigned j = 1; j < count; j++) if (((unsigned char)s[i + j] & 0xc0) != 0x80) return 0;
        unsigned char d = (unsigned char)s[i + 1];
        if ((c == 0xe0 && d < 0xa0) || (c == 0xed && d >= 0xa0) ||
            (c == 0xf0 && d < 0x90) || (c == 0xf4 && d >= 0x90)) return 0;
        i += count;
    }
    if (bytes) *bytes = n;
    return 1;
}

static void displayd_text_symbols(char *out, const char *in)
{
    while (*in) {
        /* This font has one glyph per code point; emoji presentation selectors otherwise become tofu boxes. */
        if ((unsigned char)in[0] == 0xef && (unsigned char)in[1] == 0xb8 &&
            ((unsigned char)in[2] == 0x8e || (unsigned char)in[2] == 0x8f)) { in += 3; continue; }
        *out++ = *in++;
    }
    *out = 0;
}

#if !defined(__ANDROID__) || !defined(HASSMIC_DISPLAYD)
static void fake_call(const char *what, const char *value)
{
    const char *path = getenv("HASSMIC_FAKE_DISPLAYD_LOG"); FILE *f;
    if (!path || !(f = fopen(path, "a"))) return;
    fprintf(f, "%s %s\n", what, value); fclose(f);
}
#endif

int displayd_start(void)
{
    pthread_mutex_lock(&start_lock);
    if (ready) { pthread_mutex_unlock(&start_lock); return 1; }
    if (!board.displayd && !getenv("HASSMIC_FAKE_DISPLAYD")) { pthread_mutex_unlock(&start_lock); return 0; }
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    ready = displayd_native_start();
#else
    ready = getenv("HASSMIC_FAKE_DISPLAYD") != NULL;
#endif
    if (ready) {
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
        int v;
        if (displayd_native_get_brightness(&v) && v >= 1 && v <= 100) brightness = v;
        if (displayd_native_get_adaptive(&v) && (v == 0 || v == 1)) adaptive = v;
#endif
    }
    pthread_mutex_unlock(&start_lock);
    return ready;
}

int displayd_present(void) { return displayd_start(); }

int displayd_timezone(const char *zone)
{
    size_t n;
    if (!board.displayd || !zone || !(n = strnlen(zone, 92)) || n > 91 ||
        strspn(zone, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+./,:<>-") != n || !displayd_start()) return -1;
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    return displayd_native_timezone(zone) ? 0 : -1;
#else
    fake_call("timezone", zone); return 0;
#endif
}

int displayd_time_format(int set)
{
    if (!displayd_start()) return -1;
    if (set < 0) return hours24;
    if (set > 1) return -1;
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    if (!displayd_native_time_format(set)) return -1;
#else
    { char v[8]; snprintf(v, sizeof v, "%d", set); fake_call("time_format", v); }
#endif
    return hours24 = set;
}

int displayd_on(int set)
{
    if (!displayd_start()) return -1;
    if (set < 0) return power;
    if (set > 1) return -1;
    if (set) {
        char zone[128], countries[3][3]; const char *how;
        if (clock_zone_info(zone, sizeof zone, &how, countries)) displayd_timezone(zone);
        displayd_time_format(hours24);
    }
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    if (!displayd_native_power(set)) return -1;
#else
    { char v[8]; snprintf(v, sizeof v, "%d", set); fake_call("power", v); }
#endif
    return power = set;
}

int displayd_brightness(int set, int cause)
{
    if (!displayd_start()) return -1;
    if (set < 0) {
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
        int v; if (displayd_native_get_brightness(&v) && v >= 1 && v <= 100) brightness = v;
#endif
        return brightness;
    }
    if (set > 100 || (cause != 1 && cause != 2)) return -1;
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    if (!displayd_native_brightness(set, cause)) return -1;
#else
    { char v[32]; snprintf(v, sizeof v, "%d cause %d", set, cause); fake_call("brightness", v); }
#endif
    return brightness = set;
}

int displayd_adaptive(int set)
{
    if (!displayd_start()) return -1;
    if (set < 0) {
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
        int v; if (displayd_native_get_adaptive(&v) && (v == 0 || v == 1)) adaptive = v;
#endif
        return adaptive;
    }
    if (set > 1) return -1;
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    if (!displayd_native_adaptive(set, 1)) return -1;
#else
    { char v[8]; snprintf(v, sizeof v, "%d", set); fake_call("adaptive", v); }
#endif
    return adaptive = set;
}

int displayd_render(const char *text, int timeout_seconds)
{
    char symbols[256]; size_t n;
    if (!displayd_start() || !displayd_text_valid(text, &n) || timeout_seconds < 0 || timeout_seconds > 300) return -1;
    displayd_text_symbols(symbols, text); n = strlen(symbols);
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    return displayd_native_render(symbols, timeout_seconds * 1000) ? 0 : -1;
#else
    char *hex = malloc(n * 2 + 1), *p; if (!hex) return -1;
    p = hex;
    for (size_t i = 0; i < n; i++) { snprintf(p, 3, "%02x", (unsigned char)symbols[i]); p += 2; }
    { char v[520]; snprintf(v, sizeof v, "%d %s", timeout_seconds, hex); fake_call("render", v); }
    free(hex); return 0;
#endif
}

int displayd_media_title(const char *artist, const char *title)
{
    char text[256]; int n;
    if (!title || !*title) return 0;
    n = artist && *artist ? snprintf(text, sizeof text, "%s - %s", artist, title) : snprintf(text, sizeof text, "%s", title);
    return n < 0 || n >= (int)sizeof text ? -1 : displayd_render(text, 0);
}

int displayd_timer_set(long long left_ms)
{
    if (left_ms < 0 || !displayd_start()) return -1;
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    return displayd_native_timer_set(left_ms) ? 0 : -1;
#else
    { char v[32]; snprintf(v, sizeof v, "%lld", left_ms); fake_call("timer", v); return 0; }
#endif
}

int displayd_timer_clear(void)
{
    if (!displayd_start()) return -1;
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    return displayd_native_timer_clear() ? 0 : -1;
#else
    fake_call("timer-clear", ""); return 0;
#endif
}

int displayd_volume(int level)
{
    if (level < 0 || level > 100 || !displayd_start()) return -1;
#if defined(__ANDROID__) && defined(HASSMIC_DISPLAYD)
    return displayd_native_volume(level) ? 0 : -1;
#else
    { char v[8]; snprintf(v, sizeof v, "%d", level); fake_call("volume", v); return 0; }
#endif
}
