/* Home Assistant's time zone as a zone name of the Echo's own time zone data.  See tz.c. */
#ifndef TZ_H
#define TZ_H
#include <stddef.h>
#include <stdint.h>

enum { TZ_COUNTRY, TZ_KEPT, TZ_GUESS };     /* how tz_lookup found it */

/* A POSIX TZ rule as numbers, as ESPHome's ParsedTimezone has it (GetTimeResponse field 3, api.proto; aioesphomeapi's
 * posix_tz.py, which tz_parse follows to the field): offsets in seconds west of UTC, a rule's time in seconds after
 * midnight (may be negative or past 24 h).  No names: the abbreviations are not in it. */
enum { TZ_DST_NONE, TZ_DST_MWD, TZ_DST_JULIAN, TZ_DST_DAY };     /* Mm.w.d, Jn (no Feb 29), n (counting it) */
struct tz_dst { int32_t time; uint32_t day, type, month, week, wday; };
struct tz_rule { int32_t std, dst; struct tz_dst start, end; };

int tz_parse(const char *posix, struct tz_rule *r);  /* 1 if posix_tz.py would parse it (and the values it gives), else 0 */
int tz_rule_eq(const struct tz_rule *a, const struct tz_rule *b);    /* the same clock: names, unused fields and which of
                                                                       the two is called summer time aside */
/* r as a POSIX TZ string with numeric names ("<+01>-1<+02>-2,M3.5.0,M10.5.0/3"): 1, or 0 if r holds a value no rule
 * has (out untouched) or it does not fit */
int tz_posix(const struct tz_rule *r, char *out, size_t cap);

/* The zone of the bionic tzdata file `path` whose rule (the POSIX TZ string at the end of its TZif data) is `posix`,
 * into out, *how saying how it was picked: one zone.tab lists for `country` (two letters, "DE"; NULL or "" none),
 * `cur` when it is in that country (or no zone of that country has the rule), else the country's first by area, then
 * zone.tab's order (TZ_COUNTRY); else `cur` when it has the rule (TZ_KEPT, TZ_GUESS when it is the one a guess gives); else
 * the most usual name of those (Europe/..., America/... before the rest: TZ_GUESS).  1 if one was found; 0 if none was (or the file is not bionic's), out
 * untouched.  Matched as text, or by tz_rule_eq where no zone of the file has the text (Ireland's IST-1GMT0, the
 * Echos' GMT0IST).  `names` 0: posix's names are not Home Assistant's (tz_posix made them of ParsedTimezone's
 * numbers), so by tz_rule_eq only: London's GMT0BST and Lisbon's WET0WEST alike, the country tells. */
int tz_lookup(const char *path, const char *posix, int names, const char *cur, const char *country, char *out, size_t cap, int *how);
#endif
