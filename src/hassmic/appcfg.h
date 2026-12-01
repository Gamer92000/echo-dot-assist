/* The settings an Android app on the Echo's screen declares for itself, as Android's managed configurations (an
 * "android.content.APP_RESTRICTIONS" meta-data in its manifest: a list of keys, kinds, titles, choices and defaults),
 * on the settings page as the Echo's own settings; the values go back to the app as Android's application
 * restrictions, which it reads with RestrictionsManager.getApplicationRestrictions() and hears changed by
 * ACTION_APPLICATION_RESTRICTIONS_CHANGED.  The screen UI (uid system, which may set them) reads each app's list from
 * its APK and sets the values (src/ui/android.c "app settings"); hassmic keeps the values (state/appcfg/<pkg>, 0600)
 * with its signer's identity and checks every one against the list.  docs/screen-apps.md "Settings". */
#ifndef APPCFG_H
#define APPCFG_H
#include <stddef.h>

/* from the UI (screen.c), of UI generation gen: "cfgsig <pkg>\t<SHA-256 of its signing certificates, hex>" first, then
 * "cfg <pkg>\t<key>\t<kind>\t<title>\t<description>\t<default>" (a multi-select's default: values joined by \x1f),
 * "cfgc <pkg>\t<key>\t<value>\t<label>" (a choice), each app's after its "app" line; "apps." ends the listing.  A line
 * of a newer generation drops what an older one began (a UI that died half way), an older one's is dropped */
void   appcfg_ui_line(const char *l, unsigned gen);
void   appcfg_ui_done(unsigned gen);
/* the app was removed (apps.c, root's answer to an uninstall): its values deleted */
void   appcfg_forget(const char *pkg);

/* the settings page: {"apps":[{"pkg","entries":[{"key","kind","title","about","default","choices":[[v,l]],"secret",
 * "value"|"set"}]}],"omitted":[pkg...]} (a secret's value never: "set" true/false; "omitted", where there are any: apps
 * whose settings did not fit in cap beside the others; never the whole answer for one app) */
size_t appcfg_json(char *o, size_t cap);
/* "<key>=<value>" lines, or "reset": checked against the app's list, kept, handed to the app; a secret only with sealed
 * (one "<key>=<value>", the plain text the caller unsealed: web.c's "secret" request), refused in plain lines.  0, or
 * -1 and why */
int    appcfg_set(const char *pkg, const char *lines, int sealed, char *why, size_t cap);

/* (for tests and the PC build: the kinds, as RestrictionEntry's TYPE_*) */
enum { AC_BOOL = 1, AC_CHOICE = 2, AC_MULTI = 4, AC_INT = 5, AC_STRING = 6 };
#endif
