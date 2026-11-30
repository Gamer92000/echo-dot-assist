/* appcfg.c: an app's own settings as the UI lists them, checked values, what goes back to the UI, what the page gets */
#include "appcfg.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char sent[16384]; static size_t nsent;
void screen_line(const char *l) { nsent += (size_t)snprintf(sent + nsent, sizeof sent - nsent, "%s\n", l); }

static char js[65536];
static const char *json(void) { appcfg_json(js, sizeof js); return js; }

int main(void)
{
    char dir[] = "/tmp/appcfg-XXXXXX"; assert(mkdtemp(dir)); setenv("HASSMIC_STATE", dir, 1);
    char why[160];
    /* a listing: Echo-Wall with five kinds, a hostile one with junk */
    appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\tAnother time zone\tfalse");
    appcfg_ui_line("cfg io.github.nt_f.echowall\tlock_min\t5\tLock screen after\t\t5");
    appcfg_ui_line("cfg io.github.nt_f.echowall\tdashboard\t2\tDashboard\t\toverview");
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tdashboard\toverview\tOverview");
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tdashboard\tpool\tPool \"deck\"");
    appcfg_ui_line("cfg io.github.nt_f.echowall\tpages\t4\tPages\t\t");
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tpages\trooms\tRooms");
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tpages\tcams\tCameras");
    appcfg_ui_line("cfg io.github.nt_f.echowall\timmich_key\t6\tImmich API key\t\t");
    appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tagain\t\t");          /* a key twice: the first stands */
    appcfg_ui_line("cfg io.github.nt_f.echowall\tnested\t7\tA bundle\t\t");        /* bundles: not taken */
    appcfg_ui_line("cfg ../etc\tx\t1\tbad package\t\t");                         /* no such package name */
    appcfg_ui_line("cfg too.few\tfields");
    appcfg_ui_done(1);
    assert(nsent == 0);                                                          /* nothing kept yet: nothing to hand */
    const char *j = json();
    assert(strstr(j, "\"pkg\":\"io.github.nt_f.echowall\""));
    assert(strstr(j, "\"key\":\"clock2\",\"kind\":\"bool\",\"title\":\"Second clock\""));
    assert(strstr(j, "[\"pool\",\"Pool \\\"deck\\\"\"]"));
    assert(strstr(j, "\"key\":\"immich_key\",\"kind\":\"string\",\"title\":\"Immich API key\",\"about\":\"\",\"secret\":true"));
    assert(!strstr(j, "nested") && !strstr(j, "again") && !strstr(j, "etc") && !strstr(j, "too.few"));

    /* values: each of its kind */
    assert(appcfg_set("io.github.nt_f.echowall", "clock2=true\nlock_min=12\ndashboard=pool\npages=rooms\x1f" "cams", why, sizeof why) == 0);
    assert(strstr(sent, "cfgv io.github.nt_f.echowall\tclock2\t1\ttrue\n") && strstr(sent, "cfgv io.github.nt_f.echowall\tlock_min\t5\t12\n")
           && strstr(sent, "cfgv io.github.nt_f.echowall\tpages\t4\trooms\x1f" "cams\n") && strstr(sent, "cfgset io.github.nt_f.echowall\n"));
    j = json();
    assert(strstr(j, "\"key\":\"lock_min\",\"kind\":\"int\",\"title\":\"Lock screen after\",\"about\":\"\",\"secret\":false,\"default\":\"5\",\"value\":\"12\""));
    /* refused, and nothing of the request kept */
    nsent = 0;
    assert(appcfg_set("io.github.nt_f.echowall", "clock2=false\nclock2=maybe", why, sizeof why) == -1 && strstr(why, "Second clock"));
    assert(appcfg_set("io.github.nt_f.echowall", "dashboard=garage", why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "pages=rooms\x1frooms", why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "lock_min=99999999999", why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "nested=1", why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=a\tb", why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=\xf0\x9f\x98\x80", why, sizeof why) == -1);   /* (JNI's UTF-8) */
    assert(appcfg_set("org.other.app", "x=1", why, sizeof why) == -1);
    assert(nsent == 0 && strstr(json(), "\"key\":\"clock2\",\"kind\":\"bool\",\"title\":\"Second clock\",\"about\":\"Another time zone\",\"secret\":false,\"default\":\"false\",\"value\":\"true\""));
    /* a secret: kept, never shown */
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=s3cr3t-k3y", why, sizeof why) == 0);
    assert(strstr(json(), "\"secret\":true,\"set\":true") && !strstr(json(), "s3cr3t"));
    /* a UI starting again hands everything to the app again; the same UI listing again does not */
    nsent = 0; appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse"); appcfg_ui_done(1);
    assert(nsent == 0);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse");
    appcfg_ui_line("cfg io.github.nt_f.echowall\timmich_key\t6\tImmich API key\t\t");
    appcfg_ui_done(2);
    assert(strstr(sent, "\tclock2\t1\ttrue\n") && strstr(sent, "\timmich_key\t6\ts3cr3t-k3y\n") && !strstr(sent, "lock_min"));   /* (a key the list no longer has: dropped) */
    /* reset: an empty bundle */
    nsent = 0; assert(appcfg_set("io.github.nt_f.echowall", "reset", why, sizeof why) == 0);
    assert(!strcmp(sent, "cfgset io.github.nt_f.echowall\n") && strstr(json(), "\"set\":false"));
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}
    puts("appcfg_test: ok");
    return 0;
}
