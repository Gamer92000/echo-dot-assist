#!/usr/bin/env python3
"""The clock display's files (display.c): device.conf's DISPLAY_LEDS and board.c's display_chips name the same drivers and
files on every model; and main.sh's display block, cut out of root's script and run on a stand-in of /sys/class/leds: the
files of the driver that is there given to hassmic, stock's displayd stopped only then, and again when it comes back.
bash stands in for the Echo's mksh."""
import os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
fails = 0


def check(what, ok, extra=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f"\n     {extra}"))
    fails += 0 if ok else 1


LEDS = None
for m in sorted(os.listdir(f"{ROOT}/devices")):
    d = f"{ROOT}/devices/{m}"
    if not os.path.isfile(f"{d}/board.c"): continue
    board, conf, mk = (open(f"{d}/{f}").read() for f in ("board.c", "device.conf", "device.mk"))
    b = re.search(r"\.display_chips\s*=\s*\(const struct display_chip\[\]\)\{(.*?)\{ 0 \} \}", board, re.S)
    chips = [led + (f":{glob}" if glob else "") for led, glob in
             re.findall(r'\{ "([^"]*)", "[^"]*", (?:"([^"]*)"|NULL) \}', b.group(1))] if b else []
    c = re.search(r'^DISPLAY_LEDS="([^"]*)"', conf, re.M)
    have = c.group(1).split() if c else []
    check(f"{m}: board.c {' '.join(chips) or '-'}, device.conf {' '.join(have) or '-'}",
          chips == have and bool(chips) == bool(re.search(r"^CLOCK_DISPLAY :=.*/display\.c", mk, re.M)) == bool(re.search(r"^DISPLAY_SERVICE=", conf, re.M)))
    if m == "cheesecake": LEDS = c.group(1)

text = open(ROOT + "/scripts/system/main.sh").read()
block = text[text.index("# >>> display"):text.index("# <<< display")].replace("/data/local/hassmic/", "$T/")
STANDINS = r'''
D=$T; LED_GID=3991; LEDS_CLASS=$T/leds
getprop() { cat "$T/$1" 2>/dev/null; }
stop() { echo "stop $1" >> $T/calls; printf stopped > $T/init.svc.$1; }
svc_stop() { stop $1; }
'''


class Echo:
    def __init__(self, tmp, led=None, glob="", without=(), refuse=""):
        self.t = tmp
        os.makedirs(tmp + "/leds")
        for n in range(3):
            for f in ("frame", "brightness", glob):
                p = f"{tmp}/leds/{led}:frame_{n}/{f}"
                if not led or not f or f"{n}/{f}" in without: continue
                os.makedirs(os.path.dirname(p), exist_ok=True)
                open(p, "w").close(); os.chmod(p, 0o600)
        with open(tmp + "/otatool", "w") as f:
            f.write(f'#!/bin/sh\n[ "$1 $2" = "chgrp 3991" ] || exit 1\ncase "$3" in *"{refuse or "//"}") exit 1;; esac\necho "$3" >> {tmp}/given\n')
        os.chmod(tmp + "/otatool", 0o755)
        self.put("init.svc.displayd", "running")

    def put(self, f, s): open(f"{self.t}/{f}", "w").write(s)
    def get(self, f): return open(f"{self.t}/{f}").read() if os.path.exists(f"{self.t}/{f}") else ""

    def run(self, what):
        self.put("calls", ""); self.put("given", "")
        # the watch's loop once: its sleep ends it
        done = subprocess.run(["bash", "-c", STANDINS + "sleep() { exit 0; }\n" + block + "\n" + what], text=True, capture_output=True, timeout=20,
                              env=dict(os.environ, T=self.t, DISPLAY_LEDS=LEDS, DISPLAY_SERVICE="displayd"))
        self.out = done.stdout + done.stderr
        return self.get("calls").split("\n")[:-1]


with tempfile.TemporaryDirectory() as tmp:
    for led, glob in (("lp5036", ""), ("is31fl3246", "device/global_current"), ("aw21036", "device/whitebalance")):
        e = Echo(f"{tmp}/{led}", led, glob)
        calls = e.run("display_frame 2>&1 | cat")          # as the satellite's start has it: in a pipeline
        given = sorted(e.get("given").split())
        want = sorted(f"{e.t}/leds/{led}:frame_{n}/{f}" for n in range(3) for f in ("frame", "brightness", glob) if f)
        check(f"{led}: its {len(want)} files given, displayd stopped", given == want and calls == ["stop displayd"]
              and all(os.stat(p).st_mode & 0o777 == 0o664 for p in want), e.out + str(given))
        check(f"{led}: displayd left alone while it is down", e.run("displayd_watch") == [], e.out)
        e.put("init.svc.displayd", "running")
        check(f"{led}: and stopped again when it is back", e.run("displayd_watch") == ["stop displayd"], e.out)
    e = Echo(tmp + "/noglobal", "aw21036", "device/whitebalance", without=("1/device/whitebalance",))
    check("a global file missing: said, hassmic's all the same", e.run("display_frame") == ["stop displayd"] and "frame_1/device/whitebalance could not" in e.out, e.out)
    for name, kw in (("a frame file missing", dict(without=("2/frame",))), ("a brightness file not given", dict(refuse="frame_1/brightness"))):
        e = Echo(f"{tmp}/{name.replace(' ', '-')}", "aw21036", "device/whitebalance", **kw)
        check(f"{name}: stock's clock stays", e.run("display_frame") == [] and "stock's stays" in e.out and e.run("displayd_watch") == [], e.out)
    e = Echo(tmp + "/none")
    e.put("display-ours", "")                               # a start before had it
    check("no driver there: stock's stays, the mark of a start before gone", e.run("display_frame") == [] and e.run("displayd_watch") == [], e.out)

print("display_root_test: " + ("FAILED" if fails else "all ok"))
sys.exit(1 if fails else 0)
