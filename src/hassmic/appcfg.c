/* An app's own settings, as Android's managed configurations (appcfg.h).  Why that and not a list of the app's own
 * over the home app contract (kiosk.c): it is how any Android app declares settings someone else sets for it (an
 * enterprise's device manager does it), so every app that has one works without being made for hassmic, and the
 * app needs no line of hassmic's to read them; the framework parses the list and resolves its words in the Echo's
 * language.  Android has no secret kind: a string whose key or title says password, secret, token or key is taken as
 * one (sent sealed, never shown again; appcfg_json says "set" only).
 *
 * What the UI said of an app is hostile input as much as the page's values are: every field cut to its bound, an
 * app's list at most ENTRIES with CHOICES each, APPS apps; a value only of its entry's kind (a choice one of its
 * values, a multi-select only those, a number within 32 bits, a string without control characters or what JNI's
 * modified UTF-8 cannot take: 4-byte sequences, kept from NewStringUTF in the UI).  Values of keys the list no longer
 * has are dropped when the app's list comes.
 *
 * The values go to the UI as "cfgv <pkg>\t<key>\t<kind>\t<value>" lines and "cfgset <pkg>" (the whole bundle: Android
 * replaces an app's restrictions as one), whenever they change and whenever an app is newly listed by a UI (its
 * start, an install: Android forgets an app's restrictions when it is removed). */
#include "appcfg.h"
#include "screen.h"
#include "statefile.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define APPS    16
#define ENTRIES 32
#define CHOICES 24

struct choice { char v[64], l[64]; };
struct entry { char key[64], title[96], about[320], def[256]; int kind, secret, nc; struct choice c[CHOICES]; char val[256]; int has; };
struct app { char pkg[96]; int n; struct entry e[ENTRIES]; int pushed; };

static const char *state_dir(void) { const char *e = getenv("HASSMIC_STATE"); return e ? e : "/data/local/hassmic/state"; }

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static struct app *apps[APPS], *fresh[APPS];       /* fresh: the listing under way */
static int napps, nfresh;
static unsigned seen_gen;

static int eq(const char *a, const char *b) { return !strcmp(a, b); }

static int pkg_ok(const char *p)
{
    size_t n = strlen(p);
    if (!n || n > 95 || !isalpha((unsigned char)p[0])) return 0;
    for (size_t i = 0; i < n; i++) if (!isalnum((unsigned char)p[i]) && p[i] != '.' && p[i] != '_') return 0;
    return 1;
}

/* a value's text: no control characters, valid UTF-8 of 1 to 3 bytes a character (JNI's NewStringUTF) */
static int text_ok(const char *s)
{
    const unsigned char *u = (const unsigned char *)s;
    while (*u) {
        if (*u < 0x20 || *u == 0x7F) return 0;
        int k = *u < 0x80 ? 0 : (*u & 0xE0) == 0xC0 ? 1 : (*u & 0xF0) == 0xE0 ? 2 : -1;
        if (k < 0 || (k == 1 && *u < 0xC2)) return 0;
        for (int i = 1; i <= k; i++) if ((u[i] & 0xC0) != 0x80) return 0;
        u += k + 1;
    }
    return 1;
}

static void cut(char *out, size_t n, const char *in, size_t len)
{
    size_t k = 0;
    for (size_t i = 0; i < len && k + 1 < n; i++) out[k++] = (unsigned char)in[i] < 0x20 || in[i] == 0x7F ? ' ' : in[i];
    if (k < len) {                                       /* cut: never half a character at the end */
        while (k && (out[k - 1] & 0xC0) == 0x80) k--;
        if (k && (unsigned char)out[k - 1] >= 0xC0) k--;
    }
    out[k] = 0;
}

static int secretish(const struct entry *e)
{
    char t[420]; snprintf(t, sizeof t, "%s %s", e->key, e->title);
    for (char *c = t; *c; c++) *c = (char)tolower((unsigned char)*c);
    return e->kind == AC_STRING && (strstr(t, "password") || strstr(t, "secret") || strstr(t, "token") || strstr(t, "apikey")
                                    || strstr(t, "api_key") || strstr(t, "api key") || strstr(t, "passphrase"));
}

static struct app *find(struct app **l, int n, const char *pkg)
{
    for (int i = 0; i < n; i++) if (eq(l[i]->pkg, pkg)) return l[i];
    return NULL;
}
static struct entry *entry_of(struct app *a, const char *key)
{
    for (int i = 0; i < a->n; i++) if (eq(a->e[i].key, key)) return &a->e[i];
    return NULL;
}

/* is v a value of e's kind */
static int value_ok(const struct entry *e, const char *v)
{
    if (strlen(v) >= sizeof e->val || (e->kind != AC_MULTI && !text_ok(v))) return 0;
    switch (e->kind) {
    case AC_BOOL: return eq(v, "true") || eq(v, "false");
    case AC_INT: { char *end; errno = 0; long long x = strtoll(v, &end, 10); return *v && !*end && !errno && x >= -2147483648LL && x <= 2147483647LL; }
    case AC_STRING: return 1;
    case AC_CHOICE: for (int i = 0; i < e->nc; i++) if (eq(e->c[i].v, v)) return 1; return 0;
    case AC_MULTI: {                                     /* values joined by \x1f, each one of the choices, once */
        char b[256]; snprintf(b, sizeof b, "%s", v);
        int seen[CHOICES] = { 0 };
        if (!*b) return 1;
        for (char *p = b, *q; p; p = q) {
            q = strchr(p, 0x1f); if (q) *q++ = 0;
            int hit = -1;
            for (int i = 0; i < e->nc; i++) if (eq(e->c[i].v, p)) hit = i;
            if (hit < 0 || seen[hit]++ || !text_ok(p)) return 0;
        }
        return 1;
    }
    }
    return 0;
}

/* ---------------------------------------------------------------- kept values: state/appcfg/<pkg>, "<key>=<value>" */

static void path_of(const char *pkg, char *p, size_t cap) { snprintf(p, cap, "%s/appcfg/%s", state_dir(), pkg); }

static void load(struct app *a)
{
    char p[400]; path_of(a->pkg, p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    char l[400];
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        char *eqs = strchr(l, '=');
        if (!eqs) continue;
        *eqs = 0;
        struct entry *e = entry_of(a, l);
        if (e && value_ok(e, eqs + 1)) { snprintf(e->val, sizeof e->val, "%s", eqs + 1); e->has = 1; }
    }
    fclose(f);
}

static int save(const struct app *a)
{
    char d[400]; snprintf(d, sizeof d, "%s/appcfg", state_dir());
    mkdir(d, 0700);
    char p[400]; path_of(a->pkg, p, sizeof p);
    char *b = malloc(ENTRIES * 330); size_t n = 0;
    if (!b) return -1;
    for (int i = 0; i < a->n; i++) if (a->e[i].has) n += (size_t)snprintf(b + n, ENTRIES * 330 - n, "%s=%s\n", a->e[i].key, a->e[i].val);
    int r = statefile_write(p, 0600, b, n);
    free(b);
    return r;
}

/* the whole bundle to the UI (lock held: screen_line takes only screen.c's own) */
static void push(struct app *a)
{
    char l[512];
    for (int i = 0; i < a->n; i++) {
        if (!a->e[i].has) continue;
        snprintf(l, sizeof l, "cfgv %s\t%s\t%d\t%s", a->pkg, a->e[i].key, a->e[i].kind, a->e[i].val);
        screen_line(l);
    }
    snprintf(l, sizeof l, "cfgset %s", a->pkg);
    screen_line(l);
    a->pushed = 1;
}

/* ---------------------------------------------------------------- what the UI says */

void appcfg_ui_line(const char *l)
{
    int c = !strncmp(l, "cfgc ", 5);
    const char *f[7]; size_t fl[7]; int nf = 0;
    const char *p = l + (c ? 5 : 4);
    while (nf < 7) {
        const char *t = strchr(p, '\t');
        f[nf] = p; fl[nf] = t ? (size_t)(t - p) : strlen(p); nf++;
        if (!t) break;
        p = t + 1;
    }
    char pkg[96]; cut(pkg, sizeof pkg, f[0], fl[0]);
    if (!pkg_ok(pkg)) return;
    pthread_mutex_lock(&mu);
    struct app *a = find(fresh, nfresh, pkg);
    if (!c && nf == 6) {
        if (!a && nfresh < APPS && (a = calloc(1, sizeof *a))) { snprintf(a->pkg, sizeof a->pkg, "%s", pkg); fresh[nfresh++] = a; }
        if (a && a->n < ENTRIES) {
            struct entry *e = &a->e[a->n];
            memset(e, 0, sizeof *e);
            cut(e->key, sizeof e->key, f[1], fl[1]);
            char k[8]; cut(k, sizeof k, f[2], fl[2]); e->kind = atoi(k);
            cut(e->title, sizeof e->title, f[3], fl[3]); cut(e->about, sizeof e->about, f[4], fl[4]); cut(e->def, sizeof e->def, f[5], fl[5]);
            int kind_ok = e->kind == AC_BOOL || e->kind == AC_CHOICE || e->kind == AC_MULTI || e->kind == AC_INT || e->kind == AC_STRING;
            if (e->key[0] && text_ok(e->key) && kind_ok && !entry_of(a, e->key)) {
                if (!e->title[0]) memcpy(e->title, e->key, strlen(e->key) + 1);   /* (key 64 < title 96) */
                e->secret = secretish(e); a->n++;
            }
        }
    } else if (c && nf == 4 && a) {
        char key[64]; cut(key, sizeof key, f[1], fl[1]);
        struct entry *e = entry_of(a, key);
        if (e && e->nc < CHOICES && (e->kind == AC_CHOICE || e->kind == AC_MULTI)) {
            struct choice *ch = &e->c[e->nc];
            cut(ch->v, sizeof ch->v, f[2], fl[2]); cut(ch->l, sizeof ch->l, f[3], fl[3]);
            if (ch->v[0] && strlen(ch->v) == fl[2]) { if (!ch->l[0]) memcpy(ch->l, ch->v, sizeof ch->l); e->nc++; }
        }
    }
    pthread_mutex_unlock(&mu);
}

void appcfg_ui_done(unsigned gen)
{
    pthread_mutex_lock(&mu);
    int new_ui = gen != seen_gen; seen_gen = gen;
    for (int i = 0; i < nfresh; i++) {
        struct app *a = fresh[i], *was = find(apps, napps, a->pkg);
        load(a);
        a->pushed = was && was->pushed && !new_ui;
        if (!a->pushed) {
            int any = 0;
            for (int k = 0; k < a->n; k++) any |= a->e[k].has;
            if (any) { push(a); fprintf(stderr, "apps: %s's settings handed to it (%d of its own)\n", a->pkg, a->n); }
            else a->pushed = 1;
        }
    }
    for (int i = 0; i < napps; i++) free(apps[i]);
    memcpy(apps, fresh, sizeof apps); napps = nfresh; nfresh = 0;
    memset(fresh, 0, sizeof fresh);
    pthread_mutex_unlock(&mu);
}

/* ---------------------------------------------------------------- the settings page */

static size_t js(char *o, size_t cap, size_t n, const char *s)
{
    if (n < cap) o[n] = '"';
    n++;
    for (const unsigned char *u = (const unsigned char *)s; *u; u++) {
        char b[8]; const char *w = b;
        if (*u == '"' || *u == '\\') snprintf(b, sizeof b, "\\%c", *u);
        else if (*u < 0x20) snprintf(b, sizeof b, "\\u%04x", *u);
        else { b[0] = (char)*u; b[1] = 0; }
        for (; *w; w++) { if (n < cap) o[n] = *w; n++; }
    }
    if (n < cap) o[n] = '"';
    return n + 1;
}
#define P(...) (n += (size_t)snprintf(n < cap ? o + n : NULL, n < cap ? cap - n : 0, __VA_ARGS__))
#define S(x) (n = js(o, cap, n, (x)))

size_t appcfg_json(char *o, size_t cap)
{
    size_t n = 0;
    pthread_mutex_lock(&mu);
    P("{\"apps\":[");
    for (int i = 0; i < napps; i++) {
        struct app *a = apps[i];
        P("%s{\"pkg\":", i ? "," : ""); S(a->pkg); P(",\"entries\":[");
        for (int k = 0; k < a->n; k++) {
            struct entry *e = &a->e[k];
            P("%s{\"key\":", k ? "," : ""); S(e->key);
            P(",\"kind\":\"%s\",\"title\":", e->kind == AC_BOOL ? "bool" : e->kind == AC_INT ? "int" : e->kind == AC_CHOICE ? "choice" : e->kind == AC_MULTI ? "multi" : "string");
            S(e->title); P(",\"about\":"); S(e->about);
            P(",\"secret\":%s", e->secret ? "true" : "false");
            if (!e->secret) { P(",\"default\":"); S(e->def); }
            if (e->nc) {
                P(",\"choices\":[");
                for (int c = 0; c < e->nc; c++) { P("%s[", c ? "," : ""); S(e->c[c].v); P(","); S(e->c[c].l); P("]"); }
                P("]");
            }
            if (e->secret) P(",\"set\":%s", e->has && e->val[0] ? "true" : "false");
            else if (e->has) { P(",\"value\":"); S(e->val); }
            P("}");
        }
        P("]}");
    }
    P("]}");
    pthread_mutex_unlock(&mu);
    if (n >= cap && cap) o[cap - 1] = 0;
    return n;
}

int appcfg_set(const char *pkg, const char *lines, char *why, size_t cap)
{
    if (!pkg_ok(pkg)) { snprintf(why, cap, "no such app"); return -1; }
    pthread_mutex_lock(&mu);
    struct app *a = find(apps, napps, pkg);
    if (!a) { pthread_mutex_unlock(&mu); snprintf(why, cap, "the screen has not listed that app's settings"); return -1; }
    struct entry was[ENTRIES]; memcpy(was, a->e, sizeof was);
    int bad = 0;
    if (!strcmp(lines, "reset")) for (int k = 0; k < a->n; k++) { a->e[k].has = 0; a->e[k].val[0] = 0; }
    else {
        const char *p = lines;
        while (*p && !bad) {
            const char *end = strchr(p, '\n'); size_t len = end ? (size_t)(end - p) : strlen(p);
            char l[400];
            if (len >= sizeof l) { snprintf(why, cap, "a value too long"); bad = 1; break; }
            memcpy(l, p, len); l[len] = 0;
            p += len + (end ? 1 : 0);
            if (!l[0]) continue;
            char *eqs = strchr(l, '=');
            if (!eqs) { snprintf(why, cap, "not key=value"); bad = 1; break; }
            *eqs = 0;
            struct entry *e = entry_of(a, l);
            if (!e) { snprintf(why, cap, "%s is not a setting of that app", l); bad = 1; break; }
            if (!*(eqs + 1) && e->kind != AC_STRING && e->kind != AC_MULTI) { e->has = 0; e->val[0] = 0; continue; }   /* back to the app's default */
            if (!value_ok(e, eqs + 1)) { snprintf(why, cap, "%s: not a value it takes", e->title); bad = 1; break; }
            snprintf(e->val, sizeof e->val, "%s", eqs + 1); e->has = 1;
        }
    }
    if (!bad && save(a)) { snprintf(why, cap, "cannot write it"); bad = 1; }
    if (bad) memcpy(a->e, was, sizeof was);
    else push(a);
    pthread_mutex_unlock(&mu);
    return bad ? -1 : 0;
}
