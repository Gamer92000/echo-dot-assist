/* tz.c from the command line, driven by tz_ref.py (which builds a tzdata file from Python's as bionic's ZoneCompactor
 * does):
 *   tz_test <tzdata> <posix> [<zone set> [<country>]]     tz_lookup: the zone found and how (country, kept, guess), or "-"
 *   tz_test -n <tzdata> <posix> [...]                      the same with names 0 (by the rule's numbers)
 *   tz_test -p <posix>...                                  tz_parse per line: "std dst <start> <end> <tz_posix>", or "-"
 *                                                          (a rule: "type time day month week wday") */
#include "tz.h"
#include <stdio.h>
#include <string.h>

static void dst(const struct tz_dst *d) { printf(" %u %d %u %u %u %u", d->type, d->time, d->day, d->month, d->week, d->wday); }

int main(int argc, char **argv)
{
    static const char *const hows[] = { "country", "kept", "guess" };
    char z[128]; int how = -1, names = 1;
    if (argc > 1 && !strcmp(argv[1], "-p")) {
        for (int i = 2; i < argc; i++) {
            struct tz_rule r;
            if (!tz_parse(argv[i], &r)) { puts("-"); continue; }
            printf("%d %d", r.std, r.dst); dst(&r.start); dst(&r.end);
            printf(" %s\n", tz_posix(&r, z, sizeof z) ? z : "-");
        }
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "-n")) { names = 0; argv++; argc--; }
    if (argc < 3) { fprintf(stderr, "usage: tz_test [-n] <tzdata> <posix> [<zone set> [<country>]] | -p <posix>...\n"); return 2; }
    if (tz_lookup(argv[1], argv[2], names, argc > 3 && argv[3][0] ? argv[3] : NULL, argc > 4 ? argv[4] : NULL, z, sizeof z, &how))
        printf("%s %s\n", z, how >= 0 && how < 3 ? hows[how] : "?");
    else puts("-");
    return 0;
}
