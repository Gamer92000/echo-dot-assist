/*
 * Home Assistant's time zone, as a name Android knows.
 *
 * Home Assistant says its zone with the time (GetTimeResponse field 2, aioesphomeapi's timezone.py), but as a POSIX TZ
 * string ("CET-1CEST,M3.5.0,M10.5.0/3"), the rule its zone follows from now on: the name (Europe/Berlin) stays in
 * Home Assistant.  bionic takes such a string in persist.sys.timezone as it is (tzcode's tzparse when no zone has that
 * name), but Android's Java side (Echo Show screens, AlarmManager) only names: it falls back to GMT.  So the Echo looks
 * for a zone with that rule in its own time zone data, bionic's one-file tzdata: a header ("tzdata2016j\0", then the
 * offsets of the index, the data and zone.tab, big-endian), an index of 52-byte entries (40-byte name, start, length,
 * unused) and every zone's TZif file as zic wrote it, which since TZif version 2 ends in "\n<POSIX TZ string>\n".
 *
 * Many zones share a rule (Europe/Amsterdam, Europe/Berlin, Europe/Paris...): any of them shows the right time from
 * now on, which is all the Echo needs; only the name differs, and the name is what says the language (main.c
 * speech_locale, the Echo Show's date).  So the Wi-Fi's country (apcountry.c: the access point's 802.11d element)
 * picks among them where it has one of them: zone.tab (the file's last part) gives each zone its country, area order
 * and then the order of a country's lines its main zone (DE: Europe/Berlin, not Busingen; AU: Australia/..., not
 * Antarctica/Macquarie).  Without it the zone already set is kept when it
 * is one of them, else the first of the most usual area among those zone.tab lists: a guess (CET: Europe/Amsterdam
 * for all of Central Europe; tzdata2025a on the Dot 3, issue #176's review).  The data holds old names as
 * zones of their own (Australia/ACT, Asia/Calcutta, US/Eastern; Dot 3's tzdata2025a: 596 zones, all with the string).  A rule the Echo's (older) data does not have, as a zone that changed it
 * since the firmware was built (Mexico's 2022 end of summer time), finds a zone with that rule elsewhere, or none:
 * then the string itself goes to root, which native code (and the logs' local time, if any) still gets right.
 *
 * ESPHome 2026.9 deprecated field 2 for field 3, ParsedTimezone: the same rule as numbers, which aioesphomeapi makes of
 * the string (posix_tz.py) and sends beside it.  Should a Home Assistant send field 3 alone, the Echo takes that
 * (proto_esphome.c): tz_posix writes it as a rule with numeric names, and the lookup compares each zone's rule by its
 * numbers (tz_parse, tz_rule_eq); Home Assistant's text too, where no zone has it as text (Ireland's, tz_rule_eq).  The abbreviations are lost, and with them what told some zones apart (London's
 * GMT0BST from Lisbon's WET0WEST, Perth's AWST-8 from Hong Kong's HKT-8: 88 rules of zone1970.tab's zones are 63 as
 * numbers, tzdata 2026f): within a country the zone is the same, without one the guess is wider.
 */
#include "tz.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NAME_LEN   40
#define ENTRY_LEN  52
#define FOOTER_MAX 128
#define ZONETAB_MAX (1 << 20)               /* 17 kB in tzdata2025a */

static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static int area(const char *n)
{
    static const char *const areas[] = { "Europe/", "America/", "Asia/", "Australia/", "Africa/", "Pacific/", "Atlantic/",
                                         "Indian/", "Antarctica/" };
    for (size_t i = 0; i < sizeof areas / sizeof *areas; i++) if (!strncmp(n, areas[i], strlen(areas[i]))) return (int)i;
    return strchr(n, '/') && strncmp(n, "Etc/", 4) ? 20 : 30;
}

/* zone.tab lists it: "CC<tab>coordinates<tab>name[<tab>comment]" */
static int listed(const char *tab, const char *n)
{
    size_t l = strlen(n);
    for (const char *p = tab; (p = strstr(p, n)); p += l)
        if (p > tab && p[-1] == '\t' && (p[l] == '\t' || p[l] == '\n' || !p[l])) return 1;
    return 0;
}

/* the line of zone.tab that lists n for country cc ("CC<tab>coordinates<tab>name..."), counting from 0; -1 none */
static int country_line(const char *tab, const char *cc, const char *n)
{
    size_t l = strlen(n); int line = 0;
    for (const char *p = tab; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL, line++) {
        const char *c = strchr(p, '\t'), *z = c ? strchr(c + 1, '\t') : NULL, *e = strchr(p, '\n');
        if (!z || (e && z > e) || c - p != 2 || memcmp(p, cc, 2)) continue;
        if (!strncmp(z + 1, n, l) && (z[1 + l] == '\t' || z[1 + l] == '\n' || !z[1 + l])) return line;
    }
    return -1;
}

/* lower is more usual: a name zone.tab lists, then by area; names without an area (CET, EST5EDT, Poland) and Etc/ last */
static int rank(const char *tab, const char *n) { return area(n) + (tab && !listed(tab, n) ? 40 : 0); }

/* the POSIX TZ string at the end of the TZif data at off..off+len, into f; 0 if it has none (TZif version 1) */
static int footer(FILE *fp, long off, uint32_t len, char *f)
{
    unsigned char b[FOOTER_MAX + 2]; size_t n = len < sizeof b ? len : sizeof b, i;
    if (len < 2 || fseek(fp, off + (long)(len - n), SEEK_SET) || fread(b, 1, n, fp) != n || b[n - 1] != '\n') return 0;
    for (i = n - 1; i > 0 && b[i - 1] != '\n'; i--) ;
    if (!i) return 0;                                  /* no newline before it within reach: not a footer of ours */
    memcpy(f, b + i, n - 1 - i); f[n - 1 - i] = 0;
    return 1;
}

/* ---------------------------------------------------------------- a rule as numbers: posix_tz.py, in C */

static int alpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int digit(char c) { return c >= '0' && c <= '9'; }

static int skip_name(const char **s)                    /* letters (3 or more) or <...> */
{
    const char *p = *s;
    if (*p == '<') { p = strchr(p, '>'); if (!p) return 0; *s = p + 1; return 1; }
    while (alpha(*p)) p++;
    if (p - *s < 3) return 0;
    *s = p; return 1;
}

static int uint_(const char **s, long long *v)          /* digits; bounded (posix_tz.py's are not: no rule comes near) */
{
    const char *p = *s; *v = 0;
    while (digit(*p)) { *v = *v * 10 + (*p++ - '0'); if (*v > 1000000) return 0; }
    if (p == *s) return 0;
    *s = p; return 1;
}

static int offset(const char **s, int32_t *out)         /* [+-]hh[:mm[:ss]] in seconds */
{
    long long sign = 1, h, m = 0, sec = 0;
    if (**s == '-') { sign = -1; (*s)++; } else if (**s == '+') (*s)++;
    if (!uint_(s, &h)) return 0;
    if (**s == ':') { (*s)++; if (!uint_(s, &m)) return 0; if (**s == ':') { (*s)++; if (!uint_(s, &sec)) return 0; } }
    long long v = sign * (h * 3600 + m * 60 + sec);
    if (v > INT32_MAX || v < INT32_MIN) return 0;
    *out = (int32_t)v; return 1;
}

static int dst_rule(const char **s, struct tz_dst *d)
{
    long long v;
    memset(d, 0, sizeof *d);
    if (**s == 'M' || **s == 'm') {
        d->type = TZ_DST_MWD; (*s)++;
        if (!uint_(s, &v) || v < 1 || v > 12 || **s != '.') return 0;
        d->month = (uint32_t)v; (*s)++;
        if (!uint_(s, &v) || v < 1 || v > 5 || **s != '.') return 0;
        d->week = (uint32_t)v; (*s)++;
        if (!uint_(s, &v) || v > 6) return 0;
        d->wday = (uint32_t)v;
    } else if (**s == 'J' || **s == 'j') {
        d->type = TZ_DST_JULIAN; (*s)++;
        if (!uint_(s, &v) || v < 1 || v > 365) return 0;
        d->day = (uint32_t)v;
    } else if (digit(**s)) {
        d->type = TZ_DST_DAY;
        if (!uint_(s, &v) || v > 365) return 0;
        d->day = (uint32_t)v;
    } else return 0;
    d->time = 2 * 3600;
    if (**s == '/') { (*s)++; if (!offset(s, &d->time)) return 0; }
    return 1;
}

int tz_parse(const char *posix, struct tz_rule *r)
{
    const char *s = posix;
    memset(r, 0, sizeof *r);
    if (!*s || !skip_name(&s)) return 0;
    if (!digit(*s) && *s != '+' && *s != '-') return 0;
    if (!offset(&s, &r->std)) return 0;
    if (!*s) return 1;                                  /* no summer time */
    if (*s == ',') return 0;
    if (!alpha(*s) && *s != '<') return 1;              /* the rest ignored, as posix_tz.py does */
    if (!skip_name(&s)) return 0;
    if (*s && *s != ',' && (digit(*s) || *s == '+' || *s == '-')) { if (!offset(&s, &r->dst)) return 0; }
    else r->dst = r->std - 3600;
    if (*s != ',') return 1;                            /* a summer name without rules: none */
    s++;
    if (!dst_rule(&s, &r->start) || *s != ',') return 0;
    s++;
    return dst_rule(&s, &r->end);
}

static int dst_eq(const struct tz_dst *a, const struct tz_dst *b)
{
    if (a->type != b->type || a->time != b->time) return 0;
    return a->type == TZ_DST_MWD ? a->month == b->month && a->week == b->week && a->wday == b->wday : a->day == b->day;
}

/* Also the same clock written the other way round: Ireland's IST-1GMT0,M10.5.0,M3.5.0/1 (tzdata's main form, "winter
 * time" as the summer one: Python's tzdata, so what Home Assistant sends) is GMT0IST,M3.5.0/1,M10.5.0 (the rearguard
 * form, every Echo's bionic data).  A start's time is in the time before it and an end's in the time it ends, so with
 * the two offsets and the two rules exchanged the times stay as they are.  (Not the same clock in a year where start
 * and end fall on one instant: an empty summer, each side then on its own std.  No zone's rule does that.) */
int tz_rule_eq(const struct tz_rule *a, const struct tz_rule *b)
{
    int sa = a->start.type != TZ_DST_NONE, sb = b->start.type != TZ_DST_NONE;
    if (sa != sb) return 0;
    if (!sa) return a->std == b->std;
    return (a->std == b->std && a->dst == b->dst && dst_eq(&a->start, &b->start) && dst_eq(&a->end, &b->end)) ||
           (a->std == b->dst && a->dst == b->std && dst_eq(&a->start, &b->end) && dst_eq(&a->end, &b->start));
}

static int dst_ok(const struct tz_dst *d)               /* a rule tz_parse takes, its time within RFC 8536's +-167 h */
{
    if (d->time > 167 * 3600 + 3599 || d->time < -(167 * 3600 + 3599)) return 0;
    switch (d->type) {
    case TZ_DST_MWD: return d->month >= 1 && d->month <= 12 && d->week >= 1 && d->week <= 5 && d->wday <= 6;
    case TZ_DST_JULIAN: return d->day >= 1 && d->day <= 365;
    case TZ_DST_DAY: return d->day <= 365;
    default: return 0;
    }
}

static int put(char **o, char *end, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static int put(char **o, char *end, const char *fmt, ...)
{
    va_list a; va_start(a, fmt);
    int n = vsnprintf(*o, (size_t)(end - *o), fmt, a);
    va_end(a);
    if (n < 0 || n >= end - *o) return 0;
    *o += n; return 1;
}

static int put_offset(char **o, char *end, int32_t v)  /* [-]h[:mm[:ss]] */
{
    long long a = v < 0 ? -(long long)v : v;
    int h = (int)(a / 3600), m = (int)(a / 60 % 60), sec = (int)(a % 60);
    return put(o, end, "%s%d", v < 0 ? "-" : "", h) && (!m && !sec ? 1 : put(o, end, ":%02d", m)) && (!sec || put(o, end, ":%02d", sec));
}

static int put_name(char **o, char *end, int32_t v)    /* <+hh[mm[ss]]>: the UTC offset, east positive */
{
    long long a = v < 0 ? -(long long)v : v;
    int h = (int)(a / 3600), m = (int)(a / 60 % 60), sec = (int)(a % 60);
    return put(o, end, "<%c%02d", v <= 0 ? '+' : '-', h) && (!m && !sec ? 1 : put(o, end, "%02d", m)) &&
           (!sec || put(o, end, "%02d", sec)) && put(o, end, ">");
}

static int put_rule(char **o, char *end, const struct tz_dst *d)
{
    int ok = d->type == TZ_DST_MWD ? put(o, end, ",M%u.%u.%u", d->month, d->week, d->wday)
           : put(o, end, d->type == TZ_DST_JULIAN ? ",J%u" : ",%u", d->day);
    return ok && (d->time == 2 * 3600 || (put(o, end, "/") && put_offset(o, end, d->time)));
}

int tz_posix(const struct tz_rule *r, char *out, size_t cap)
{
    const int32_t most = 24 * 3600 + 3599;              /* POSIX: hours 0 to 24 */
    char b[FOOTER_MAX], *o = b, *end = b + sizeof b;
    int dst = r->start.type != TZ_DST_NONE;
    if (r->std > most || r->std < -most || (dst && (r->dst > most || r->dst < -most || !dst_ok(&r->start) || !dst_ok(&r->end))))
        return 0;
    if (!put_name(&o, end, r->std) || !put_offset(&o, end, r->std)) return 0;
    if (dst && (!put_name(&o, end, r->dst) || !put_offset(&o, end, r->dst) || !put_rule(&o, end, &r->start) || !put_rule(&o, end, &r->end)))
        return 0;
    if ((size_t)(o - b) >= cap) return 0;
    memcpy(out, b, (size_t)(o - b) + 1);
    return 1;
}

/* ---------------------------------------------------------------- the lookup */

int tz_lookup(const char *path, const char *posix, int names, const char *cur, const char *country, char *out, size_t cap, int *how)
{
    struct tz_rule want, got;
    /* by text first where the text is Home Assistant's; by numbers where it is not, and where no zone has that text:
     * Python's tzdata (aioesphomeapi's timezone.py) and the Echos' bionic data write Ireland's rule two ways */
    int by_text = names, numbers = tz_parse(posix, &want);
    if (!names && !numbers) return 0;
    unsigned char h[24], e[ENTRY_LEN];
    char f[FOOTER_MAX + 1], best[NAME_LEN + 1] = "", ccbest[NAME_LEN + 1] = "", name[NAME_LEN + 1];
    int best_rank = 999, cc_line = -1, cc_rank = 999, found = 0, has_cur = 0, cur_in = 0;
    const char *cc = country && strlen(country) == 2 ? country : NULL;
    char *tab = NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    if (fread(h, 1, sizeof h, fp) != sizeof h || memcmp(h, "tzdata", 6) || h[11]) { fclose(fp); return 0; }
    uint32_t idx = be32(h + 12), data = be32(h + 16), zt = be32(h + 20);
    if (idx > data || data > zt || (data - idx) % ENTRY_LEN) { fclose(fp); return 0; }
    long size = !fseek(fp, 0, SEEK_END) ? ftell(fp) : -1;
    unsigned long long tl = size > 0 && (unsigned long long)size > zt ? (unsigned long long)size - zt : 0;   /* 32-bit long */
    if (tl && tl <= ZONETAB_MAX && zt <= 0x7fffffffu && !fseek(fp, (long)zt, SEEK_SET) && (tab = malloc((size_t)tl + 1))) {
        size_t n = fread(tab, 1, (size_t)tl, fp);
        tab[n] = 0;
        if (!n) { free(tab); tab = NULL; }
    }                                                   /* none (or absurd): area order alone */
again:
    for (uint32_t at = idx; at < data; at += ENTRY_LEN) {
        if (fseek(fp, (long)at, SEEK_SET) || fread(e, 1, sizeof e, fp) != sizeof e) break;
        memcpy(name, e, NAME_LEN); name[NAME_LEN] = 0;
        uint32_t start = be32(e + NAME_LEN), len = be32(e + NAME_LEN + 4);
        if (!name[0] || start > zt - data || len > zt - data - start) continue;
        if (!footer(fp, (long)(data + start), len, f)) continue;
        if (by_text ? strcmp(f, posix) != 0 : !tz_parse(f, &got) || !tz_rule_eq(&got, &want)) continue;
        found = 1;
        int cl = cc && tab ? country_line(tab, cc, name) : -1, r = rank(tab, name);
        if (cur && !strcmp(name, cur)) { has_cur = 1; cur_in = cl >= 0; }
        /* the country's: by area first (AU with Sydney's rule: Australia/Hobart, not Antarctica/Macquarie, zone.tab's
         * first AU line of that rule), then zone.tab's order */
        if (cl >= 0 && (cc_line < 0 || r < cc_rank || (r == cc_rank && cl < cc_line))) { cc_line = cl; cc_rank = r; snprintf(ccbest, sizeof ccbest, "%s", name); }
        if (r < best_rank) { best_rank = r; snprintf(best, sizeof best, "%s", name); }
    }
    if (!found && by_text && numbers) { by_text = 0; goto again; }
    fclose(fp); free(tab);
    if (!found) return 0;
    int h_ = TZ_GUESS;
    /* the zone set kept; the one a guess gives counts as a guess still: an older hassmic set it so (the Dot 3 keeps its
     * properties), and a guess gives no language */
    if (has_cur && (cur_in || cc_line < 0)) { h_ = cur_in ? TZ_COUNTRY : strcmp(cur, best) ? TZ_KEPT : TZ_GUESS; snprintf(best, sizeof best, "%s", cur); }
    else if (cc_line >= 0) { snprintf(best, sizeof best, "%s", ccbest); h_ = TZ_COUNTRY; }
    if (strlen(best) >= cap) return 0;
    memcpy(out, best, strlen(best) + 1);
    if (how) *how = h_;
    return 1;
}
