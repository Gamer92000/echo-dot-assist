#!/usr/bin/env python3
"""board.c's clock_frame and clock_brightness (hassmic writes the Echo Dot 4 with clock's readout, segclock.c) and
device.conf's CLOCK_FRAME and CLOCK_BRIGHTNESS (root's main.sh gives them to hassmic) name the same files on every
model, files in sysfs, and only on a model with the clock; with the clock, device.conf names displayd as CLOCK_SERVICE
and the scripts stop, start and hand over the clock's files."""
import os, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
fails = 0
main_sh = open(f"{ROOT}/scripts/system/main.sh").read()
off_sh = open(f"{ROOT}/scripts/device/alexa-off.sh").read()
on_sh = open(f"{ROOT}/scripts/device/alexa-on.sh").read()
for m in sorted(os.listdir(f"{ROOT}/devices")):
    d = f"{ROOT}/devices/{m}"
    if not os.path.isfile(f"{d}/board.c"):
        continue
    board = open(f"{d}/board.c").read()
    conf = open(f"{d}/device.conf").read()
    fr = re.search(r'\.clock_frame\s*=\s*"([^"]*)"', board)
    br = re.search(r'\.clock_brightness\s*=\s*"([^"]*)"', board)
    want = [x.group(1) for x in (fr, br) if x]
    cf = re.search(r'^CLOCK_FRAME=(?:"([^"]*)"|(\S*))', conf, re.M)
    cb = re.search(r'^CLOCK_BRIGHTNESS=(?:"([^"]*)"|(\S*))', conf, re.M)
    have = []
    for c in (cf, cb):
        if c:
            v = c.group(1) if c.group(1) is not None else c.group(2)
            if v:
                have.append(v)
    svc = re.search(r'^CLOCK_SERVICE=(\S*)', conf, re.M)
    ok = want == have and (not fr or br) and (not br or fr) \
        and (not want or (all(f.startswith("/sys/") for f in want)
                          and svc and svc.group(1) == "displayd"
                          and "clock_frame" in main_sh and "CLOCK_FRAME" in main_sh and "CLOCK_BRIGHTNESS" in main_sh
                          and "CLOCK_SERVICE" in off_sh and "CLOCK_SERVICE" in on_sh))
    print(f"{'ok  ' if ok else 'FAIL'} {m}: board.c {' '.join(want) or '-'}, device.conf {' '.join(have) or '-'}")
    fails += not ok
print("segclock_conf: " + ("FAILED" if fails else "all ok"))
sys.exit(1 if fails else 0)
