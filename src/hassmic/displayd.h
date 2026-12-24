#ifndef DISPLAYD_H
#define DISPLAYD_H
#include <stddef.h>

int displayd_start(void);
int displayd_present(void);
int displayd_on(int set);          /* -1 reads; set returns the queued state, or -1 on failure */
int displayd_timezone(const char *zone);
int displayd_time_format(int hours24);
int displayd_brightness(int set, int cause);  /* -1 reads; set is 1..100, cause is DisplayD LOCAL or CLOUD */
int displayd_adaptive(int set);    /* -1 reads; set is 0 or 1, or -1 on failure */
int displayd_render(const char *text, int timeout_seconds);
int displayd_media_title(const char *artist, const char *title);
int displayd_timer_set(long long left_ms);
int displayd_timer_clear(void);
int displayd_volume(int level);
int displayd_text_valid(const char *text, size_t *bytes);

#endif
