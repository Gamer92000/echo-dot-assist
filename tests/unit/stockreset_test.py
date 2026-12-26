#!/usr/bin/env python3
"""main.sh's stockreset block (issue #429): with the setting button_reset off, what carries out Amazon's own factory
reset (the action button held 21 s) is stopped, and never started again before the next boot.  The block is cut out of root's script and
run look by look with stand-ins for init (a file per service).  bash stands in for the Echo's mksh."""
import os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
fails = 0


def check(what, ok, extra=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f"\n     {extra}"))
    fails += 0 if ok else 1


text = open(ROOT + "/scripts/system/main.sh").read()
block = text[text.index("# >>> stockreset"):text.index("# <<< stockreset")]
STANDINS = r'''
cfg() { if [ -f $T/config ]; then echo $T/config; else echo /dev/null; fi; }
getprop() { cat "$T/$1" 2>/dev/null; }
setprop() { echo "setprop $1" >> $T/calls; printf '%s' "$2" > "$T/$1"; }
stop() { echo "stop $1" >> $T/calls; printf stopped > $T/init.svc.$1; }
start() { echo "start $1" >> $T/calls; printf running > $T/init.svc.$1; }
pkill() { echo "pkill $*" >> $T/calls; return 1; }
'''
ALL = "neo-coordinator neo-init factory-reset"


class Echo:
    def __init__(self, tmp, services, **running):
        self.t, self.services = tmp, services
        os.makedirs(tmp)
        for s, v in running.items(): self.put("init.svc." + s.replace("_", "-"), v)

    def put(self, f, s): open(f"{self.t}/{f}", "w").write(s)
    def get(self, f): return open(f"{self.t}/{f}").read() if os.path.exists(f"{self.t}/{f}") else ""

    def look(self, config=None):
        if config is not None: self.put("config", config)
        self.put("calls", "")
        out = subprocess.run(["bash", "-c", STANDINS + block + "\nstock_reset"], text=True, capture_output=True,
                             env=dict(os.environ, T=self.t, STOCK_RESET_SERVICES=self.services))
        self.out = out.stdout + out.stderr
        return [c for c in self.get("calls").split("\n") if c.startswith(("stop ", "start "))]


with tempfile.TemporaryDirectory() as tmp:
    e = Echo(tmp + "/donut", ALL, factory_reset="stopped", neo_coordinator="running", neo_init="running")
    check("no state/config yet: nothing done", e.look() == [] and e.out == "" and e.get("calls") == "", e.out)
    check("on: nothing done", e.look("button_reset=on\n") == [] and e.get("calls") == "")
    check("off, the daemon handed over already (a Dot 3 after some minutes): the NEO services stopped",
          e.look("button_reset=off\n") == ["stop neo-coordinator", "stop neo-init"] and "Amazon's stopped too" in e.out, e.out)
    # the one form the Echos' toybox takes (a Dot 3: "-KILL" printed its usage and killed nothing); the stand-in takes any
    check("... and the app that may run killed by its user", "pkill -l KILL -u factory_reset" in e.get("calls"), e.get("calls"))
    check("the next look: nothing to stop, nothing said", e.look() == [] and e.out == "", e.out)
    e.put("init.svc.factory-reset", "running")
    check("one that comes up later is stopped too", e.look() == ["stop factory-reset"], e.out)
    # switched on during a hold that began with it off, buttons.c gives that hold no reset at 10 s: a daemon started
    # here would hear its 21 s
    check("on again: not started before the next boot", e.look("button_reset=on") == [] and e.get("calls") == "" and e.out == "", e.out)
    e.look("button_reset=off\n"); os.remove(e.t + "/config")
    check("a factory reset forgets the setting: not started either", e.look() == [], e.out)

    e = Echo(tmp + "/brownie", "factory-reset", factory_reset="stopped", neo_init="stopped")
    check("a service that ended by itself: not stopped", e.look("button_reset=off\n") == [] and e.out == "", e.out)

    e = Echo(tmp + "/checkers", "")
    check("a model without them: nothing at all", e.look("button_reset=off\n") == [] and e.get("calls") == "")

# ota_watch calls it, at its first look and every fifth: the loop's own lines, run with a stand-in
loop = text[text.index("\nota_watch() {"):]
head = loop[loop.index("    srn=0\n"):loop.index("        # artifacts another Echo's page copied here")]
out = subprocess.run(["bash", "-c", "n=0; sleep() { n=$((n + 1)); [ $n -le 11 ]; }; healthy() { :; }; stamped() { cat; }\n"
                      "stock_reset() { echo look $n; }\n" + head + "    done"], text=True, capture_output=True)
check("ota_watch looks at once and then every fifth round (10 s)", out.stdout.split("\n")[:-1] == ["look 1", "look 6", "look 11"], out.stdout + out.stderr)

# device.conf: every model with acebuttond has the list, and where Amazon's daemon hands over to a NEO app that can
# still be started (the neo services not among those lockdown.sh stops), they are in it
for m in sorted(os.listdir(ROOT + "/devices")):
    p = f"{ROOT}/devices/{m}/device.conf"
    if not os.path.exists(p): continue
    conf = dict(re.findall(r'^([A-Z_]+)="?([^"\n]*)"?$', open(p).read(), re.M))
    if "neo-init" in conf.get("STOCK_RESET_SERVICES", ""):
        check(f"{m}: both neo services in the list", conf["STOCK_RESET_SERVICES"].split() == ALL.split())
    elif "oobed_on_press" in conf.get("SETUP_SERVICES", ""):
        check(f"{m}: Amazon's daemon in the list", conf.get("STOCK_RESET_SERVICES") == "factory-reset")
        fw = f"{ROOT}/firmware/{m}/rootfs/system/priv-app"
        if os.path.isdir(fw) and os.path.isdir(fw + "/com.amazon.factory_reset.neo"):
            check(f"{m}: the NEO app's services stopped anyway", "neo-init" in conf["CLOUD_SERVICES"].split() and "neo-coordinator" in conf["CLOUD_SERVICES"].split())
sys.exit(1 if fails else 0)
