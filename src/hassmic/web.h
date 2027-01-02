/* The settings page: HTTP on one port (default 28931, inside the firewall's 16384-32767), served by hassmic itself.
 * See web.c for the login (approved with the action button) and how requests are signed. */
#ifndef WEB_H
#define WEB_H

#include <stddef.h>

#define NOTE_MAX 80                 /* bytes; the page cuts at a character's end */

void web_note_load(void);                       /* at startup, before Bluetooth can advertise */
void web_bluetooth_name(char *out, size_t cap); /* note if opted in and nonempty, otherwise the fixed name */
void web_sendspin_name(char *out, size_t cap);  /* note if nonempty, otherwise the fixed name */

struct web_hooks {
    void (*attention)(int what);        /* something waits for the action button: show it on the ring.  1 a login or
                                         * adb, 2 a plugin's install or a copied plugin's note (a pattern of its own);
                                         * 0 nothing any more */
    void (*approved)(int ok);           /* the press (a note: the hold) approved one (1), or a login was refused or ran out (0) */
};

int  web_start(int port, const struct web_hooks *h);     /* 0 = listening */
/* The action button: 1 if a login was waiting and is approved now (the press is used up), 0 otherwise.  ELSEWHERE
 * (main.c press_ends): 1, the press ends something that rings or a call at the Echo, so it is no wait's here: 0, and a
 * login that waited is over, not approved.  2, it comes right after such an end: the same for a login, while an approved
 * browser's wait (adb, a plugin's install) is served.  Any lock. */
int  web_approve(int elsewhere);
/* The action button held for a second, down since DOWN_MS (monotonic ms): 1 if a copied plugin's note waited for
 * that, armed before the button went down, and is dismissed now (the hold is used up: not Home Assistant's "Button"
 * event), 0 otherwise.  A press never serves that wait.  Any lock. */
int  web_hold(long long down_ms);
/* A wait for the action button that is not this page's (a phone's setup, improv.c) is over, by the press or without
 * one: no login of a browser that is not approved is armed for the quiet time after it, as after a wait of the
 * page's, and one armed before it ends.  Only leaves a mark (web.c applies it before it next looks at its waits):
 * takes no lock and waits for nothing, any thread, any lock held (improv.c's is). */
void web_quiet(void);
/* Such a wait began: what a restart of hassmic is to keep of it goes onto the flash now (web.c hold_save).  As
 * web_quiet: no lock, nothing waited for. */
void web_phone(void);
/* A timer's or an alarm's ring or a call at the Echo is over, by a press or without one: a login that waited beside it
 * ends, not approved.  As web_quiet: only a mark, no lock, nothing waited for. */
void web_rang(void);
/* A plugin's package from the push port (ota.c, web.c "packages the Echo brings itself"), installed only where
 * nothing is to be accepted; blocks until it is installed or refused, RES the port's answer */
#include <stddef.h>
#include <stdint.h>
int  web_plugin_push(const uint8_t *data, size_t len, char *res, size_t cap);
#endif
