/* The time from an NTP server, for an Echo that Home Assistant gives none (Wyoming, or no link).  See sntp.c. */
#ifndef SNTP_H
#define SNTP_H
#include <stddef.h>

#define SNTP_DEFAULT "pool.ntp.org"

int    sntp_enabled(int set);           /* setting "internet_time" (off by default); -1 reads.  Any lock may be held */
void   sntp_start(void);                /* once, before settings_load: the server from state/ntp_server, the thread */
/* the server the page names: "" (or SNTP_DEFAULT) the default; a host name or an IPv4 address.  0 saved, -1 refused
 * (err says why).  Any lock may be held: the file is written by the caller's thread, the thread poked */
int    sntp_server_set(const char *name, char *err, size_t cap);
void   sntp_server_get(char *out, size_t cap);   /* the server set, "" the default.  Any lock may be held */
/* the export's line for it (settings.c): "internet_time_server=<name>", empty for the default.  The switch is
 * exported, so what it asks goes with it */
#define SNTP_SERVER_KEY "internet_time_server"
/* {"on":,"server":,"default":,"state":,"error":,"warn":} for the page's /api/state.  state: "off", "ha" (Home
 * Assistant's time stands: nothing asked), "asking", "set" (handed to root), "failed" (error says why).  warn: the
 * clock is not set from anywhere and hassmic has run past the grace time (the page's warning on every page) */
size_t sntp_json(char *o, size_t cap);
#endif
