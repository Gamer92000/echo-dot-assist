/* Upstream Echo packages do not contain the MDZ25 bridge and launcher. */
#include "update.h"
#include <stdio.h>
#include <string.h>
const char *const update_channels[3] = { "off", "beta", "release" };
void update_start(void (*changed)(void)) { (void)changed; }
int update_channel(int ch) { (void)ch; return UPDATE_OFF; }
void update_check(void) {}
void update_install(void) {}
/* Plugin downloads share the upstream updater's transport.  This port does
 * not yet provide that transport; fail closed instead of enabling Echo OTA. */
int update_fetch(const char *url, size_t max, long secs, const volatile int *stop,
                 unsigned char **data, size_t *len, char *err, size_t cap)
{
    (void)url; (void)max; (void)secs; (void)stop;
    *data = NULL; *len = 0;
    if (cap) snprintf(err, cap, "Plugin downloads are not supported on MDZ25");
    return -1;
}
int update_fetch_lan(const char *url, const char *const *hdrs, size_t max,
                     long secs, unsigned char **data, size_t *len, char *err, size_t cap)
{
    (void)hdrs;
    return update_fetch(url, max, secs, NULL, data, len, err, cap);
}
int update_probe(char *err, size_t n)
{
    if (n) snprintf(err, n, "MDZ25 requires a device-specific manual update");
    return -1;
}
void update_get(struct update_state *s)
{
    memset(s, 0, sizeof *s);
    snprintf(s->current, sizeof s->current, "%s+%s", VERSION, BUILD);
    snprintf(s->latest, sizeof s->latest, "%s", s->current);
    snprintf(s->summary, sizeof s->summary, "MDZ25: manual device-specific updates only");
}
