"""tz.c against Python's tzdata: a bionic tzdata file built from it as Android's ZoneCompactor does (header, 52-byte
index, the TZif files as they are), then for every zone's rule (the POSIX TZ string Home Assistant sends,
aioesphomeapi's timezone.py) the zone tz_lookup finds must have that very rule, and be one zone.tab lists; the zone
set is kept when it has it;
a rule no zone has finds none; a file that is not bionic's finds none.  Field 3 of GetTimeResponse, the rule as numbers:
tz_parse against aioesphomeapi's parse_posix_tz, tz_posix's string the same clock for glibc, and the lookup by numbers
the zone the text finds wherever the country is known."""
import os, struct, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from tzdata_file import build

tz_test = sys.argv[1]
path = tempfile.mktemp(suffix=".tzdata")
zones, zonetab, blob = build(path)
names = sorted(zones)
listed = {l.split("\t")[2] for l in zonetab.decode().splitlines() if l and not l.startswith("#")}
rule = lambda n: zones[n].split(b"\n")[-2].decode()

def found(posix, cur=None, cc=None):
    """(zone, how) or ("-", None)"""
    out = subprocess.run([tz_test, path, posix, cur or ""] + ([cc] if cc else []), capture_output=True, text=True, check=True).stdout.split()
    return (out[0], out[1]) if len(out) == 2 else ("-", None)
look = lambda posix, cur=None, cc=None: found(posix, cur, cc)[0]
lookn = lambda posix, cur=None, cc=None: (lambda o: (o[0], o[1]) if len(o) == 2 else ("-", None))(
    subprocess.run([tz_test, "-n", path, posix, cur or ""] + ([cc] if cc else []), capture_output=True, text=True, check=True).stdout.split())

fails = 0
def check(ok, what):
    global fails
    print(("ok   " if ok else "FAIL ") + what)
    fails += not ok

rules = sorted({rule(n) for n in names if rule(n)})
bad = [(r, z) for r in rules if (z := look(r)) == "-" or rule(z) != r]
check(not bad, f"{len(rules)} rules of {len(names)} zones: each finds a zone with that rule {bad[:3]}")
check(look(rule("Europe/Berlin")) == "Europe/Amsterdam", f"Central Europe: the first European zone ({look(rule('Europe/Berlin'))})")
check(look(rule("Europe/Berlin"), "Europe/Berlin") == "Europe/Berlin", "the zone set is kept when it has the rule")
check(look(rule("Europe/Berlin"), "America/Chicago") == "Europe/Amsterdam", "and not when it has another")
check(look(rule("America/Chicago")) == "America/Chicago", f"US Central: an area name ({look(rule('America/Chicago'))})")
aliases = [(n, z) for n in ("Australia/Sydney", "Asia/Kolkata", "Europe/London", "America/New_York") if (z := look(rule(n))) not in listed]
check(not aliases, f"a name zone.tab lists, not an old one (Australia/ACT, Asia/Calcutta) {aliases}")
# the Wi-Fi's country picks among the zones of a rule: zone.tab's first zone of that country with it
check(found(rule("Europe/Berlin")) == ("Europe/Amsterdam", "guess"), "no country, no zone set: a guess")
check(found(rule("Europe/Berlin"), None, "DE") == ("Europe/Berlin", "country"), "DE: Europe/Berlin, by the country")
check(found(rule("Europe/Berlin"), "Europe/Amsterdam", "DE") == ("Europe/Berlin", "country"), "a zone set in another country gives way")
check(found(rule("Europe/Berlin"), "Europe/Busingen", "DE") == ("Europe/Busingen", "country"), "one of the country's zones set: kept")
check(found(rule("Europe/Berlin"), "Europe/Berlin") == ("Europe/Berlin", "kept"), "no country: the zone set kept")
check(found(rule("Europe/Berlin"), "Europe/Amsterdam") == ("Europe/Amsterdam", "guess"), "the zone set is the guess's own: a guess still")
check(found(rule("Europe/Berlin"), None, "US") == ("Europe/Amsterdam", "guess"), "a country with no zone of that rule: as none")
check(found(rule("Europe/Berlin"), "Europe/Paris", "US") == ("Europe/Paris", "kept"), "and the zone set kept then")
check(look(rule("America/Regina"), None, "MX") == "America/Mexico_City", "CST6 in Mexico: America/Mexico_City")
check(look(rule("America/Regina"), None, "CA") == "America/Regina", "CST6 in Canada: America/Regina")
check(found("XYZ5ABC,M3.2.0,M11.1.0", None, "US") == ("America/New_York", "country"), "no zone has the text: by its numbers, US Eastern's")
check(look(rule("Australia/Sydney"), None, "AU").startswith("Australia/"), f"AU with Sydney's rule: an Australia/ zone, not Antarctica/Macquarie ({look(rule('Australia/Sydney'), None, 'AU')})")
check(look(rule("America/Argentina/Buenos_Aires"), None, "AR") == "America/Argentina/Buenos_Aires", "<-03>3 in Argentina")
check(look(rule("America/Sao_Paulo"), None, "BR") in ("America/Belem", "America/Fortaleza", "America/Sao_Paulo"), f"<-03>3 in Brazil: {look(rule('America/Sao_Paulo'), None, 'BR')}")
check(look(rule("Europe/Lisbon"), None, "ES") == "Atlantic/Canary", "WET in Spain: the Canaries")
check(found(rule("Europe/Berlin"), None, "de")[1] == "guess", "a country is two capitals as the element has it")
tab = [l.split("\t") for l in zonetab.decode().splitlines() if l and not l.startswith("#")]
wrong = [(cc, z, got) for cc, _, z, *_ in tab if z in zones and rule(z)
         and not ((got := found(rule(z), None, cc))[1] == "country" and [cc, got[0]] in [[c, n] for c, _, n, *_ in tab])]
check(not wrong, f"every zone.tab country, every rule of its zones: a zone of that country {wrong[:3]}")
open(path, "wb").write(blob[:-len(zonetab)])
check(look(rule("Europe/Berlin")) == "Europe/Amsterdam", "without zone.tab: area order alone")
check(found(rule("Europe/Berlin"), None, "DE") == ("Europe/Amsterdam", "guess"), "without zone.tab: no country either")
check(look("XYZ5:17ABC,M3.2.0,M11.1.0") == "-", "a rule no zone has: none")
open(path, "wb").write(b"not tzdata" + blob[10:])
check(look(rule("Europe/Berlin")) == "-", "not bionic's file: none")

# hand-made files: one or two zones, the index and data as tz.c must not trust them
def make(entries, misalign=0, tab=b""):
    idx, dat = b"", b""
    for name, start, blobdata in entries:
        idx += struct.pack(">40siii", name, len(dat) if start is None else start, len(blobdata), 0)
        dat += blobdata
    idx += b"\0" * misalign
    open(path, "wb").write(struct.pack(">12siii", b"tzdata2026e\0", 24, 24 + len(idx), 24 + len(idx) + len(dat)) + idx + dat + tab)
tzif = lambda r: b"TZif2" + b"\0" * 40 + b"\n" + r + b"\n"
make([(b"Europe/Berlin", None, tzif(b"CET-1CEST,M3.5.0,M10.5.0/3"))])
check(look("CET-1CEST,M3.5.0,M10.5.0/3") == "Europe/Berlin", "hand-made file: found")
# Ireland: Python's tzdata (what Home Assistant sends) has the main form, every Echo's bionic data the rearguard one
make([(b"Europe/London", None, tzif(b"GMT0BST,M3.5.0/1,M10.5.0")), (b"Europe/Dublin", None, tzif(b"GMT0IST,M3.5.0/1,M10.5.0"))],
     tab=b"GB\t+513030-0000731\tEurope/London\nIE\t+5320-00615\tEurope/Dublin\n")   # London first: the country decides
check(look("IST-1GMT0,M10.5.0,M3.5.0/1", None, "IE") == "Europe/Dublin", "Ireland's main form finds the rearguard zone (by numbers, swapped)")
check(lookn("<+01>-1<+00>0,M10.5.0,M3.5.0/1", None, "IE")[0] == "Europe/Dublin", "and as field 3's numbers")
check(look("IST-1GMT0,M10.5.0,M3.5.0/2") == "-", "swapped with another time: none")
make([(b"Europe/Berlin", None, tzif(b"CET-1CEST,M3.5.0,M10.5.0/3"))], misalign=4)
check(look("CET-1CEST,M3.5.0,M10.5.0/3") == "-", "an index that is not whole entries: none")
make([(b"Europe/Berlin", 1 << 30, tzif(b"CET-1CEST,M3.5.0,M10.5.0/3"))])
check(look("CET-1CEST,M3.5.0,M10.5.0/3") == "-", "an entry pointing past the data: skipped")
make([(b"A" * 40, None, tzif(b"CET-1CEST,M3.5.0,M10.5.0/3"))])
check(look("CET-1CEST,M3.5.0,M10.5.0/3") == "A" * 40, "a name of all 40 bytes, no NUL: read as 40")
long_rule = b"X" * 200
make([(b"Europe/Long", None, tzif(long_rule))])
check(look(long_rule.decode()) == "-", "a footer longer than tz.c reads: no match")

# ---- GetTimeResponse field 3 (ParsedTimezone): the rule as numbers, as aioesphomeapi makes it of the string
from aioesphomeapi.posix_tz import parse_posix_tz
import time
zones, zonetab, blob = build(path)
def pyparsed(r):
    try: t = parse_posix_tz(r)
    except ValueError: return None
    d = lambda x: (int(x.type), x.time_seconds, x.day, x.month, x.week, x.day_of_week)
    return (t.std_offset_seconds, t.dst_offset_seconds) + d(t.dst_start) + d(t.dst_end)
def cparsed(rs):
    out = subprocess.run([tz_test, "-p"] + rs, capture_output=True, text=True, check=True).stdout.splitlines()
    return [None if l == "-" else (tuple(int(x) for x in l.split()[:14]), l.split()[14]) for l in out]
def same(a, b):                                       # tz_rule_eq: no summer time, its offset aside; or swapped
    if a is None or b is None: return a is b
    if (a[2] != 0) != (b[2] != 0): return False
    if a[2] == 0: return a[0] == b[0]
    return a == b or (a[0], a[1]) == (b[1], b[0]) and a[2:8] == b[8:14] and a[8:14] == b[2:8]
edge = ["CET-1CEST,M3.5.0,M10.5.0/3", "<-02>2<-01>,M3.5.0/-1,M10.5.0/0", "EST5EDT,J60,300/1:30", "IST-5:30", "<+0545>-5:45",
        "XX5", "CET-1,", "CET", "CET-1CEST", "CET-1CEST,M3.5.0", "CET-1CEST,M13.1.0,M10.5.0", "CET-1CEST,J0,J5", "EST5EDT4:30,M3.2.0,M11.1.0",
        "<+00>0", "UTC0", "<-03>3 trailing", "EST+5EDT,M3.2.0/2:00:00,M11.1.0/02:00", "AAA25:59:59", "<x", ""]
rules = sorted({rule(n) for n in zones if rule(n)})
allr = rules + edge
got = cparsed(allr)
bad = [(r, g and g[0], pyparsed(r)) for r, g in zip(allr, got) if (g and g[0]) != pyparsed(r)]
check(not bad, f"tz_parse = aioesphomeapi's parse_posix_tz on {len(rules)} zones' rules and {len(edge)} others {bad[:3]}")
# tz_posix's string: the same numbers again, and the same clock for glibc through two years
made = {r: g[1] for r, g in zip(allr, got) if g and g[1] != "-"}
bad = [(r, m) for r, m in made.items() if not same(pyparsed(m), pyparsed(r))]
check(not bad and all(r in made for r in rules), f"tz_posix of each: parsed again, the same rule {bad[:3]}")
def offsets(tzs):
    os.environ["TZ"] = tzs; time.tzset()
    return [time.localtime(t).tm_gmtoff for t in range(1767225600, 1767225600 + 2 * 366 * 86400, 6 * 3600)]
bad = [(r, made[r]) for r in rules if offsets(r) != offsets(made[r])]
os.environ.pop("TZ"); time.tzset()
check(not bad, f"tz_posix of each zone's rule: glibc's clock the same every 6 h through 2026 and 2027 {bad[:3]}")
bad = [(r, z) for r in rules if (z := lookn(made[r])[0]) == "-" or not same(pyparsed(rule(z)), pyparsed(r))]
check(not bad, f"by numbers: each of {len(rules)} rules finds a zone with that rule's numbers {bad[:3]}")
# within the country, the numbers find the zone the text finds (that is what the names told apart: other countries)
diff = [(cc, z, found(rule(z), None, cc)[0], lookn(made[rule(z)], None, cc)[0]) for cc, _, z, *_ in tab if z in zones and rule(z)
        if found(rule(z), None, cc) != lookn(made[rule(z)], None, cc)]
check(not diff, f"every zone.tab country, every rule of its zones: by numbers the zone the text finds {diff[:3]}")
check(lookn(made[rule("Europe/London")], None, "GB") == ("Europe/London", "country") and
      lookn(made[rule("Europe/London")], None, "PT") == ("Europe/Lisbon", "country"), "GMT0BST and WET0WEST as numbers: the country tells")
check(lookn(made[rule("Europe/Berlin")], "Europe/Berlin") == ("Europe/Berlin", "kept"), "by numbers: the zone set kept")
hk = rule("Asia/Hong_Kong")
check(found(made[hk])[0] != "Asia/Hong_Kong" and lookn(made[hk], None, "HK")[0] == "Asia/Hong_Kong",
      f"names 1 takes the numeric names as text ({found(made[hk])[0]}); names 0 by the numbers: HKT-8 in HK")
check(lookn("XX5")[0] == "-" and lookn("<+1245>-12:45")[0] == "-", "by numbers: a rule that does not parse, or no zone has: none")
os.unlink(path)
sys.exit(1 if fails else 0)
