/* The clock display where a model has none (display.h).  No settings exist for it here (settings.c present()),
 * so nothing asks these; they answer for the linker. */
#include "display.h"
#include <stdio.h>
#include <string.h>

int  display_present(void) { return 0; }
void display_start(void) {}
void display_shutdown(void) {}
int  display_on(int set) { return set >= 0 ? 0 : 0; }
int  display_level(int set) { return set >= 0 ? 0 : 0; }
int  display_mode(int set) { return set >= 0 ? 0 : DISPLAY_CLOCK; }
int  display_timers(int set) { return set >= 0 ? 0 : 0; }
int  display_auto(int set) { return set >= 0 ? 0 : 0; }
int  display_12h(int set) { return set >= 0 ? 0 : 0; }
int  display_replies(int set) { return set >= 0 ? 0 : 0; }
void display_reply(const char *text) { (void)text; }
int  display_show(const char *text, int hold_s, char *err, size_t cap)
{
    (void)text; (void)hold_s;
    snprintf(err, cap, "this Echo has no clock display");
    return -1;
}
