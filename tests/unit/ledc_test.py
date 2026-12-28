#!/usr/bin/env python3
"""ledcontroller with libhmled.so on the Echo Dot 5 (issue #424: its LED manager did not start, and the ring stayed dark
until a reboot).  First main.sh's ledc block, cut out of root's script and run with stand-ins for init (stop, start,
getprop), pidof, runas and logcat: the one before gone before ours starts, two starts at once one after the other, one
that ended started again, init's at the third.  Then src/ledshim/ledshim.c built for the PC and preloaded into a
stand-in for the HAL's init loop: the process ends once init failed for good, never while the HAL still tries.  bash
stands in for the Echo's mksh."""
import os, shutil, signal, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
fails = 0


def check(what, ok, extra=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f"\n     {extra}"))
    fails += 0 if ok else 1


text = open(ROOT + "/scripts/system/main.sh").read()
block = text[text.index("# >>> ledc\n"):text.index("# <<< ledc\n")]

# A program that runs is a file $T/run/<name>.<pid> naming a real process.  "ledcontroller" is init's: `stop` ends it
# only $T/stop-secs later, as init does it behind the caller's back.  $T/events has each start and end, in order
STUBS = r'''
export T
D=$T/cur DAEMON_USER=root
stop() { echo stopped > $T/prop; for f in $T/run/ledcontroller.*; do [ -e "$f" ] && ( sleep $(cat $T/stop-secs); kill -9 ${f##*.} ) & done; return 0; }
start() { echo running > $T/prop; echo "init starts" >> $T/events; }
getprop() { cat $T/prop; }
pidof() { local f p o=; for f in $T/run/$1.*; do p=${f##*.}; [ -e "$f" ] && if kill -0 $p 2>/dev/null; then o="$o $p"; else rm -f $f; fi; done; [ -n "$o" ] && echo $o; }
ledlock_live() { return 1; }
'''
# runas -C WAKE_ALARM ledcontroller aipc,dbus,als env LD_PRELOAD=... HASSMIC_LED_UID=... <ledcontroller-hm>
RUNAS = r'''#!/bin/bash
sleep 0.3
for f in $T/run/*; do [ -e "$f" ] && kill -0 ${f##*.} 2>/dev/null && echo "OVERLAP ${f##*/}" >> $T/events; done
echo "ours starts" >> $T/events
[ -L /proc/$$/fd/9 ] && echo "LOCK HELD" >> $T/events
echo > $T/run/ledcontroller-hm.$$
case $(cat $T/term) in
now) exec sleep 60;;
late) trap 'sleep 1; exit' TERM;;          # as one that ends in order, 1 s after it was asked
never) trap '' TERM;;
esac
while :; do sleep 0.1; done
'''


class Echo:
    def __init__(self, tmp, stop_secs="0"):
        self.t = tmp
        for d in ("run", "cur", "bin"): os.makedirs(f"{tmp}/{d}")
        self.put("stop-secs", stop_secs); self.put("prop", "stopped"); self.put("term", "now"); self.put("events", ""); self.put("cur/libhmled.so", "")
        self.put("cur/runas", RUNAS); self.put("bin/logcat", "#!/bin/sh\ncat $T/logcat 2>/dev/null\n"); self.put("bin/ledcontroller", "x")
        for f in ("cur/runas", "bin/ledcontroller", "bin/logcat"): os.chmod(f"{tmp}/{f}", 0o755)
        self.put("block.sh", STUBS + block.replace("/data/local/hassmic", tmp).replace("/system/bin/", tmp + "/bin/"))
        self.procs = []

    def put(self, f, s):
        with open(f"{self.t}/{f}", "w") as fh: fh.write(s)

    def events(self):
        with open(self.t + "/events") as f: return f.read().splitlines()

    def init_runs(self):
        p = subprocess.Popen(["sleep", "60"]); self.procs.append(p)
        self.put(f"run/ledcontroller.{p.pid}", ""); self.put("prop", "running")
        return p

    def ours(self):
        o = []
        for f in os.listdir(self.t + "/run"):
            n, p = f.rsplit(".", 1)
            try: os.kill(int(p), 0)
            except OSError: continue
            if n == "ledcontroller-hm": o.append(int(p))
        return o

    def end_ours(self):
        for p in self.ours(): os.kill(p, signal.SIGKILL)
        end = time.time() + 3
        while self.ours() and time.time() < end: time.sleep(0.02)

    def sh(self, script):
        return subprocess.Popen(["bash", "-c", f". {self.t}/block.sh\n{script}"], env=dict(os.environ, T=self.t, PATH=self.t + "/bin:" + os.environ["PATH"]), text=True,
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    def run(self, script): return self.sh(script).communicate(timeout=60)[0]

    def close(self):
        self.end_ours()
        for p in self.procs: p.kill(); p.wait()


tmp = tempfile.mkdtemp(prefix="hassmic-ledc.")
echos = []
def echo(name, **k): e = Echo(f"{tmp}/{name}", **k); echos.append(e); return e
try:
    e = echo("a", stop_secs="1")
    e.init_runs()
    # reaped as init does, or the process would stay (a zombie answers kill -0)
    signal.signal(signal.SIGCHLD, lambda *a: [p.poll() for p in e.procs])
    out = e.run("ledc_start")
    check("init's ledcontroller takes 1 s to end: ours starts only after it", e.events() == ["ours starts"] and len(e.ours()) == 1, (e.events(), out))
    out = e.run("ledc_start missing")
    check("one runs already: not started again where only a missing one is to be", e.events() == ["ours starts"], (e.events(), out))
    was = e.ours()
    out = e.run("ledc_restart")
    check("a restart: the old one gone, then a new one", e.events() == ["ours starts"] * 2 and len(e.ours()) == 1 and e.ours() != was, (e.events(), out))
    for how, what in (("late", "ours takes 1 s to end"), ("never", "ours does not end when asked: killed")):
        e.end_ours(); e.put("term", how); e.put("events", "")
        out = e.run("ledc_start; ledc_restart")
        check(f"a restart, {what}: the new one only after it", e.events() == ["ours starts"] * 2 and len(e.ours()) == 1, (e.events(), out))
    e.end_ours(); e.put("term", "now"); e.put("events", "")
    two = [e.sh("ledc_start missing") for _ in range(2)]
    outs = [p.communicate(timeout=60)[0] for p in two]
    check("the satellite's start and netwatch at once: one ledcontroller, started once", e.events() == ["ours starts"] and len(e.ours()) == 1, (e.events(), outs))

    # netwatch's looks, in one shell: it counts
    e = echo("b")
    e.put("logcat", "12-24 10:00:00.000   300   300 E hassmic-led: aceLedMgr_init: -2, ledcontroller ends to be started again\n")
    p = e.sh("ledc_start\nwhile read -r l; do ledc_watch; echo --end; done")
    def look():
        p.stdin.write("look\n"); p.stdin.flush(); o = []
        while (l := p.stdout.readline().rstrip("\n")) != "--end":
            if "Killed" not in l: o.append(l)         # bash's own word on its child
            if p.poll() is not None: break
        return o
    check("running: a look says and does nothing", look() == [] and e.events() == ["ours starts"], e.events())
    for n in (1, 2):
        e.end_ours(); o = look()
        check(f"ended, time {n}: why, and started again", len(o) == 2 and "aceLedMgr_init: -2" in o[0] and "was gone, starting ours" in o[1] and len(e.ours()) == 1, (o, e.events()))
    e.end_ours(); o = look()
    check("ended a third time: init's runs, and what to do if it stays dark", "died 3 times, init's runs; if the ring stays dark, restart the Echo" in o[-1]
          and e.events()[-1] == "init starts" and not e.ours(), (o, e.events()))
    check("left at that", look() == [] and not e.ours(), e.events())
    p.stdin.close(); p.wait(10)

    # ------------------------------------------------------------------ libhmled.so's aceLedMgr_init
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    s = tmp + "/shim"; os.makedirs(s + "/android")
    def put(f, x):
        with open(f"{s}/{f}", "w") as fh: fh.write(x)
    put("android/log.h", "#include <stdio.h>\n#define ANDROID_LOG_ERROR 6\n#define ANDROID_LOG_WARN 5\n#define ANDROID_LOG_INFO 4\n"
        '#define __android_log_print(p, t, ...) ((p) == ANDROID_LOG_ERROR ? (void)(fprintf(stderr, __VA_ARGS__), fputc(10, stderr)) : (void)0)\n')
    # the LED manager: its answers in turn from $ANSWERS
    put("mgr.c", '#include <stdlib.h>\nint aceLedMgr_init(void *d) { static char *p; (void)d; if (!p) p = getenv("ANSWERS"); return (int)strtol(p, &p, 10); }\n'
        "int aceLedMgr_updateAnimationData(const char *n, const void *d) { (void)n; (void)d; return 0; }\n"
        "int aceLedMgr_getLedState(unsigned char l, void *o) { (void)l; (void)o; return atoi(getenv(\"STATE\")); }\n")
    # the HAL's led_initAnimation: again after a -1, five times
    put("hal.c", '#include <stdio.h>\nint aceLedMgr_init(void *);\nint main(void) { int d, rc = aceLedMgr_init(&d); for (int i = 0; rc == -1 && i < 5; i++) rc = aceLedMgr_init(&d);\n'
        ' printf("%d\\n", rc); return 0; }\n')
    for a in (["-shared", "-fPIC", "mgr.c", "-o", "libmgr.so"], ["hal.c", "-o", "hal", "-L.", "-lmgr", "-Wl,-rpath," + s],
              ["-Wall", "-Wextra", "-Werror", "-shared", "-fPIC", "-I.", ROOT + "/src/ledshim/ledshim.c", "-o", "libhmled.so", "-ldl", "-lpthread"]):
        r = subprocess.run([cc, *a], cwd=s, capture_output=True, text=True)
        if r.returncode: check("built: " + a[-1], False, r.stderr)
    def hal(answers): return subprocess.run([s + "/hal"], env=dict(os.environ, LD_PRELOAD=s + "/libhmled.so", ANSWERS=answers), capture_output=True, text=True)
    for answers, what in (("0", "started"), ("-26", "already initialised"), ("-1 -1 0", "the HAL's own tries"), ("-1 -1 -1 -1 -1 0", "its last try")):
        r = hal(answers)
        check(f"init {answers}: left alone ({what})", r.returncode == 0 and r.stdout == answers.split()[-1] + "\n" and not r.stderr, r)
    for answers, last in (("-2", "-2"), ("-1 -2", "-2"), ("-1 -1 -1 -1 -1 -1", "-1")):
        r = hal(answers)
        check(f"init {answers}: failed for good, the process ends and says {last}", r.returncode == 1 and not r.stdout and f"aceLedMgr_init: {last}," in r.stderr, r)
    # "?up" as hassmic asks it (ring.c level_check), on the real socket
    put("wait.c", "#include <unistd.h>\nint aceLedMgr_init(void *);\nint main(void) { int d; aceLedMgr_init(&d); sleep(20); return 0; }\n")
    subprocess.run([cc, "wait.c", "-o", "wait", "-L.", "-lmgr", "-Wl,-rpath," + s], cwd=s, check=True)
    for state in ("0", "-25"):
        q = subprocess.Popen([s + "/wait"], env=dict(os.environ, LD_PRELOAD=s + "/libhmled.so", ANSWERS="0", STATE=state, HASSMIC_LED_UID=str(os.getuid())))
        r = None; end = time.time() + 5
        while r is None and time.time() < end:
            try:
                with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as c:
                    c.settimeout(2); c.connect("\0hassmic-led"); c.send(b"?up\0"); r = c.recv(100)
            except OSError: time.sleep(0.05)
        check(f"?up: the LED manager's answer {state}", r == state.encode(), r)
        q.kill(); q.wait()
finally:
    for e in echos: e.close()
    shutil.rmtree(tmp, ignore_errors=True)
print("FAILED" if fails else "all good")
sys.exit(1 if fails else 0)
