/* A stand-in for hassmic's own tests (tests/fake_plugins_listen.py): what docs/plugins.md 4.6's net.listen and
 * net.announce give a plugin, used the way #206's AirPlay receiver would, against the SDK's client.  It listens on its
 * TCP port, announces it as the setting `name` says (empty: withdrawn) and answers each connection's first line with
 * "echo <line>", then closes it.  Its stderr says what it did, line by line, for the test to read in hassmic's log
 * ("plugin testlisten: ..."). */
#include "hassmic_plugin.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static char name[64], said[64] = "\001";
static int port;

static void on_config(void *ctx, const struct hm_setting *s, int n)
{
    (void)ctx;
    for (int i = 0; i < n; i++) if (!strcmp(s[i].name, "name")) snprintf(name, sizeof name, "%s", s[i].value);
}

static void on_read(void *ctx, int fd)
{
    char b[200], out[220]; ssize_t r = read(fd, b, sizeof b - 1);
    (void)ctx;
    if (r > 0) {
        int k;
        b[r] = 0; b[strcspn(b, "\r\n")] = 0;
        k = snprintf(out, sizeof out, "echo %s\n", b);
        if (write(fd, out, (size_t)k) != k) hm_log("answer not written");
        hm_log("read: %s", b);
    }
    hm_unwatch(fd); close(fd);
}

static void on_accepted(void *ctx, int entry, int fd, uint32_t a, int from)
{
    (void)ctx;
    hm_log("accepted %d from %u.%u.%u.%u:%d", entry, a >> 24, a >> 16 & 255, a >> 8 & 255, a & 255, from);
    if (hm_watch(fd, on_read)) { hm_log("not watched"); close(fd); }
}

static void on_tick(void *ctx)
{
    static const char *const txt[] = { "tp=TCP", "v=1" }; int why = 0, r;
    (void)ctx;
    if (!port) { r = hm_listen(0, &port, &why); hm_log("listen: %d port %d (%d)", r, port, why); if (r) { port = 0; return; } }
    if (strcmp(name, said)) {
        if (name[0]) { r = hm_announce(0, name, txt, 2, &why); hm_log("announce %s: %d (%d)", name, r, why); }
        else { r = hm_withdraw(0); hm_log("withdraw: %d", r); }
        snprintf(said, sizeof said, "%s", name);
    }
}

int main(void)
{
    static const struct hm_callbacks cb = { .config = on_config, .tick = on_tick, .accepted = on_accepted };
    return hm_run(&cb, NULL) ? 1 : 0;
}
