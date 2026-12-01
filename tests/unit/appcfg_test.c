/* appcfg.c: an app's own settings as the UI lists them, checked values, what goes back to the UI, what the page gets */
#include "appcfg.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char sent[16384]; static size_t nsent;
void screen_line(const char *l) { nsent += (size_t)snprintf(sent + nsent, sizeof sent - nsent, "%s\n", l); }

#define SIG  "cfgsig io.github.nt_f.echowall\t" "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
#define SIG2 "cfgsig io.github.nt_f.echowall\t" "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210"
#define G 1u

static char js[65536];
static const char *json(void) { appcfg_json(js, sizeof js); return js; }

int main(void)
{
    char dir[] = "/tmp/appcfg-XXXXXX"; assert(mkdtemp(dir)); setenv("HASSMIC_STATE", dir, 1);
    char why[160];
    /* a listing: Echo-Wall with five kinds, a hostile one with junk */
    appcfg_ui_line(SIG, G);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\tAnother time zone\tfalse", G);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tlock_min\t5\tLock screen after\t\t5", G);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tdashboard\t2\tDashboard\t\toverview", G);
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tdashboard\toverview\tOverview", G);
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tdashboard\tpool\tPool \"deck\"", G);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tpages\t4\tPages\t\t", G);
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tpages\trooms\tRooms", G);
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tpages\tcams\tCameras", G);
    appcfg_ui_line("cfg io.github.nt_f.echowall\timmich_key\t6\tImmich API key\t\t", G);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tagain\t\t", G);          /* a key twice: the first stands */
    appcfg_ui_line("cfg io.github.nt_f.echowall\tnested\t7\tA bundle\t\t", G);        /* bundles: not taken */
    appcfg_ui_line("cfg ../etc\tx\t1\tbad package\t\t", G);                         /* no such package name */
    appcfg_ui_line("cfg too.few\tfields", G);
    appcfg_ui_done(1);
    assert(nsent == 0);                                                          /* nothing kept yet: nothing to hand */
    const char *j = json();
    assert(strstr(j, "\"pkg\":\"io.github.nt_f.echowall\""));
    assert(strstr(j, "\"key\":\"clock2\",\"kind\":\"bool\",\"title\":\"Second clock\""));
    assert(strstr(j, "[\"pool\",\"Pool \\\"deck\\\"\"]"));
    assert(strstr(j, "\"key\":\"immich_key\",\"kind\":\"string\",\"title\":\"Immich API key\",\"about\":\"\",\"secret\":true"));
    assert(!strstr(j, "nested") && !strstr(j, "again") && !strstr(j, "etc") && !strstr(j, "too.few"));

    /* values: each of its kind */
    assert(appcfg_set("io.github.nt_f.echowall", "clock2=true\nlock_min=12\ndashboard=pool\npages=rooms\x1f" "cams", 0, why, sizeof why) == 0);
    assert(strstr(sent, "cfgv io.github.nt_f.echowall\tclock2\t1\ttrue\n") && strstr(sent, "cfgv io.github.nt_f.echowall\tlock_min\t5\t12\n")
           && strstr(sent, "cfgv io.github.nt_f.echowall\tpages\t4\trooms\x1f" "cams\n") && strstr(sent, "cfgset io.github.nt_f.echowall\n"));
    j = json();
    assert(strstr(j, "\"key\":\"lock_min\",\"kind\":\"int\",\"title\":\"Lock screen after\",\"about\":\"\",\"secret\":false,\"default\":\"5\",\"value\":\"12\""));
    /* refused, and nothing of the request kept */
    nsent = 0;
    assert(appcfg_set("io.github.nt_f.echowall", "clock2=false\nclock2=maybe", 0, why, sizeof why) == -1 && strstr(why, "Second clock"));
    assert(appcfg_set("io.github.nt_f.echowall", "dashboard=garage", 0, why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "pages=rooms\x1frooms", 0, why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "lock_min=99999999999", 0, why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "nested=1", 0, why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=a\tb", 1, why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=\xf0\x9f\x98\x80", 1, why, sizeof why) == -1);   /* (JNI's UTF-8) */
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=x\nclock2=false", 1, why, sizeof why) == -1);   /* (sealed: one value) */
    assert(appcfg_set("org.other.app", "x=1", 0, why, sizeof why) == -1);
    assert(nsent == 0 && strstr(json(), "\"key\":\"clock2\",\"kind\":\"bool\",\"title\":\"Second clock\",\"about\":\"Another time zone\",\"secret\":false,\"default\":\"false\",\"value\":\"true\""));
    /* a secret: only sealed, kept, never shown */
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=s3cr3t-k3y", 0, why, sizeof why) == -1 && strstr(why, "sealed"));
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=", 0, why, sizeof why) == -1);
    assert(appcfg_set("io.github.nt_f.echowall", "immich_key=s3cr3t-k3y", 1, why, sizeof why) == 0);
    assert(strstr(json(), "\"secret\":true,\"set\":true") && !strstr(json(), "s3cr3t"));
    /* a UI starting again hands everything to the app again; the same UI listing again does not */
    nsent = 0; appcfg_ui_line(SIG, G); appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse", G); appcfg_ui_done(1);
    assert(nsent == 0);
    appcfg_ui_line(SIG, 2);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse", 2);
    appcfg_ui_line("cfg io.github.nt_f.echowall\timmich_key\t6\tImmich API key\t\t", 2);
    appcfg_ui_done(2);
    assert(strstr(sent, "\tclock2\t1\ttrue\n") && strstr(sent, "\timmich_key\t6\ts3cr3t-k3y\n") && !strstr(sent, "lock_min"));   /* (a key the list no longer has: dropped) */
    /* reset: an empty bundle */
    nsent = 0; assert(appcfg_set("io.github.nt_f.echowall", "reset", 0, why, sizeof why) == 0);
    assert(!strcmp(sent, "cfgset io.github.nt_f.echowall\n") && strstr(json(), "\"set\":false"));

    /* secrets by their words: a word key or one ending in it, pin as a word, pass/pwd/secret/token/auth/cred anywhere */
    const char *yes[] = { "apikey", "access_key", "licenseKey", "Licence key", "x.key", "userPin", "pin", "wifi_pass", "pwd",
                          "passphrase", "clientSecret", "bearer-token", "oauth", "credentials", "my.password" };
    const char *no[] = { "keyboard", "spinner", "pinned", "keys_shown", "server", "album", "url", "minutes" };
    char l[200];
    for (unsigned g = 0; g < 2; g++) {
        const char **w = g ? no : yes; size_t nw = g ? sizeof no / sizeof *no : sizeof yes / sizeof *yes;
        for (size_t i = 0; i < nw; i++) {
            snprintf(l, sizeof l, "cfgsig org.words.t%u\t%064d", g, 0); appcfg_ui_line(l, 3);
            snprintf(l, sizeof l, "cfg org.words.t%u\t%s\t6\tA text\t\t", g, w[i]); appcfg_ui_line(l, 3);
            snprintf(l, sizeof l, "cfg org.words.t%u\tother%zu\t6\tThe %s here\t\t", g, i, w[i]); appcfg_ui_line(l, 3);   /* (by its title) */
        }
    }
    appcfg_ui_done(3);
    j = json();
    for (unsigned g = 0; g < 2; g++) {
        size_t nw = g ? sizeof no / sizeof *no : sizeof yes / sizeof *yes;
        for (size_t i = 0; i < nw; i++) {
            const char *w = g ? no[i] : yes[i];
            snprintf(l, sizeof l, "\"key\":\"%s\",\"kind\":\"string\",\"title\":\"A text\",\"about\":\"\",\"secret\":%s", w, g ? "false" : "true");
            if (!strstr(j, l)) { fprintf(stderr, "secret? %s: %s\n", w, g ? "should not be" : "should be"); return 1; }
            snprintf(l, sizeof l, "\"title\":\"The %s here\",\"about\":\"\",\"secret\":%s", w, g ? "false" : "true");
            if (!strstr(j, l)) { fprintf(stderr, "secret by title? %s\n", w); return 1; }
        }
    }

    /* whose values: kept with the signer; another signer under that name finds none, and the file is gone */
    appcfg_ui_line(SIG, 4); appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse", 4); appcfg_ui_done(4);
    assert(appcfg_set("io.github.nt_f.echowall", "clock2=true", 0, why, sizeof why) == 0);
    char f[300]; snprintf(f, sizeof f, "%s/appcfg/io.github.nt_f.echowall", dir);
    FILE *fp = fopen(f, "r"); char first[100] = ""; assert(fp && fgets(first, sizeof first, fp)); fclose(fp);
    assert(!strncmp(first, "sig 0123456789abcdef", 20));
    nsent = 0; appcfg_ui_line(SIG2, 5); appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse", 5); appcfg_ui_done(5);
    assert(nsent == 0 && access(f, F_OK) && !strstr(json(), "\"value\""));
    /* no signer: neither kept nor taken */
    appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse", 6); appcfg_ui_done(6);
    assert(appcfg_set("io.github.nt_f.echowall", "clock2=true", 0, why, sizeof why) == -1 && strstr(why, "signed"));
    /* removed: forgotten */
    appcfg_ui_line(SIG, 7); appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse", 7); appcfg_ui_done(7);
    assert(appcfg_set("io.github.nt_f.echowall", "clock2=true", 0, why, sizeof why) == 0 && !access(f, F_OK));
    appcfg_forget("io.github.nt_f.echowall");
    assert(access(f, F_OK) && !strstr(json(), "\"value\""));

    /* a UI that died half way through its list: the next one's listing has nothing of it; a late line of the old one
       neither */
    appcfg_ui_line("cfgsig org.half.app\t" "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", 8);
    appcfg_ui_line("cfg org.half.app\thalf\t1\tHalf\t\tfalse", 8);
    appcfg_ui_line(SIG, 9); appcfg_ui_line("cfg io.github.nt_f.echowall\tclock2\t1\tSecond clock\t\tfalse", 9);
    appcfg_ui_line("cfg org.half.app\tlate\t1\tLate\t\tfalse", 8);
    appcfg_ui_done(8); appcfg_ui_done(9);
    j = json(); assert(!strstr(j, "org.half.app") && strstr(j, "clock2"));

    /* a choice listed twice (two launcher activities): once; a multi-select's default keeps its \x1f */
    appcfg_ui_line(SIG, 10);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tpages\t4\tPages\t\trooms\x1f" "cams", 10);
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tpages\trooms\tRooms", 10);
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tpages\tcams\tCameras", 10);
    appcfg_ui_line("cfgc io.github.nt_f.echowall\tpages\trooms\tRooms again", 10);
    appcfg_ui_line("cfg io.github.nt_f.echowall\tmode\t2\tMode\t\ta\x1f" "b", 10);   /* (not a multi: a space) */
    appcfg_ui_done(10);
    j = json();
    assert(strstr(j, "\"default\":\"rooms\\u001fcams\",\"choices\":[[\"rooms\",\"Rooms\"],[\"cams\",\"Cameras\"]]}"));
    assert(strstr(j, "\"default\":\"a b\""));

    /* the page's answer never fails for one app: one that does not fit is left out and named */
    char big[700]; memset(big, 'x', 300); big[300] = 0;
    for (int a = 0; a < 3; a++) {
        snprintf(l, sizeof l, "cfgsig org.big.a%d\t%064d", a, 0); appcfg_ui_line(l, 11);
        for (int k = 0; k < (a == 1 ? 32 : 1); k++) {
            char line[1000]; snprintf(line, sizeof line, "cfg org.big.a%d\tk%d\t6\tTitle\t%s\t", a, k, big); appcfg_ui_line(line, 11);
        }
    }
    appcfg_ui_done(11);
    static char small[6000];
    size_t n = appcfg_json(small, sizeof small);
    assert(n < sizeof small && strstr(small, "\"pkg\":\"org.big.a0\"") && strstr(small, "\"pkg\":\"org.big.a2\"")
           && !strstr(small, "\"pkg\":\"org.big.a1\"") && strstr(small, ",\"omitted\":[\"org.big.a1\"]}"));
    assert(strstr(small, "]}},{\"pkg\":\"org.big.a2\"") || strstr(small, "]},{\"pkg\":\"org.big.a2\""));
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}
    puts("appcfg_test: ok");
    return 0;
}
