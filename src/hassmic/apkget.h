/* Apps made for the Echo Show's screen, fetched by the Echo itself (the settings page's Apps card, "Get"): the newest
 * GitHub release of each, its signer checked against the one pinned here, then installed as any APK of the Apps card
 * (apps.c, root's apps.sh).  apkget.c says what is checked and why. */
#ifndef APKGET_H
#define APKGET_H
#include <stddef.h>
#include <stdint.h>

/* the apps it knows: id ("echo-wall", "kiosk-satellite"), name, package */
struct apkget_app { const char *id, *name, *package, *about; };
const struct apkget_app *apkget_app(int i);       /* NULL past the last */
extern const int apkget_napps;

/* fetch and install the newest release of app ID in a thread of its own: 0 started, -1 (why in err) unknown, busy */
int    apkget_start(const char *id, char *err, size_t cap);
/* {"state":"idle|looking|downloading|checking|installing|done|failed","id","version","progress","error"} */
size_t apkget_json(char *out, size_t cap);

/* The APK at path is signed by want (the SHA-256 of the signing certificate) and nobody else, as Android will check it:
 * a v2 block there, every signer of every v2/v3 block that certificate.  0, or -1 and why */
int    apkget_cert_ok(const char *path, const uint8_t want[32], char *why, size_t cap);
#endif
