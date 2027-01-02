/* Transcript system-data stripping: see saystrip.h (issue #467). */
#include "saystrip.h"
#include <regex.h>
#include <stdio.h>
#include <string.h>

/* Lock held by every caller (settings.c, main.c core_transcript) */
static char pat[SAYSTRIP_MAX + 1];
static regex_t re;
static int have;

static int check(const char *p, regex_t *out, char *err, size_t cap)
{
    size_t n = strlen(p);
    if (n > SAYSTRIP_MAX) { snprintf(err, cap, "at most %d characters", SAYSTRIP_MAX); return -1; }
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)p[i] < 0x20 || (unsigned char)p[i] == 0x7f) { snprintf(err, cap, "control characters are not allowed"); return -1; }
    if (!n) return 0;
    int e = regcomp(out, p, REG_EXTENDED);
    if (e) {
        char msg[120];
        regerror(e, out, msg, sizeof msg);
        snprintf(err, cap, "not a regular expression: %s", msg);
        return -1;
    }
    return 0;
}

int saystrip_set(const char *p, char *err, size_t cap)
{
    regex_t nr;
    if (check(p, &nr, err, cap)) return -1;
    if (have) regfree(&re);
    have = *p != 0;
    snprintf(pat, sizeof pat, "%s", p);
    if (have) re = nr;
    return 0;
}

const char *saystrip_get(void) { return pat; }

int saystrip_apply(const char *in, char *out, size_t cap)
{
    if (!have || !cap) return 0;
    size_t w = 0;
    const char *src = in;
    int notbol = 0;
    while (*src) {
        regmatch_t m;
        if (regexec(&re, src, 1, &m, notbol ? REG_NOTBOL : 0) || m.rm_so < 0) break;
        size_t a = (size_t)m.rm_so, b = (size_t)m.rm_eo;
        for (size_t i = 0; i < a && w + 1 < cap; i++) out[w++] = src[i];
        if (b == a) {                                  /* an empty match: keep one character and go on, a match of nothing matches for ever */
            if (!src[a]) { src += a; break; }          /* (at the end: nothing left to keep) */
            if (w + 1 < cap) out[w++] = src[a];
            src += a + 1;
        } else src += b;
        notbol = 1;                                    /* ^ must not match again at the start of what is left */
    }
    for (; *src && w + 1 < cap; src++) out[w++] = *src;
    out[w] = 0;
    return 1;
}
