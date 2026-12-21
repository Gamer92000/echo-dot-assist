#ifndef DISPLAYD_NATIVE_H
#define DISPLAYD_NATIVE_H

#ifdef __cplusplus
extern "C" {
#endif

int displayd_native_start(void);
int displayd_native_power(int on);
int displayd_native_timezone(const char *zone);
int displayd_native_time_format(int hours24);
int displayd_native_brightness(int value, int cause);
int displayd_native_adaptive(int on, int cause);
int displayd_native_get_brightness(int *value);
int displayd_native_get_adaptive(int *on);
int displayd_native_render(const char *text, int timeout_ms);
int displayd_native_timer_set(long long left_ms);
int displayd_native_timer_clear(void);
int displayd_native_volume(int level);

#ifdef __cplusplus
}
#endif
#endif
