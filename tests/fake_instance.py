#!/usr/bin/env python3
"""One satellite at a time, and --version (issue #507): build/hassmic-host started twice on one state folder, -V (the
volume left alone, taken for the version there) included; the second ends with 75 and touches nothing of the first's;
one that takes over waits for the one before it.  What instance.c does with stuck ones: tests/unit/instance_test.c.
Then main.sh's loop around hassmic, cut out of the script, with a stand-in for hassmic: 75 is no exit that puts an
update back, others still are."""
import os, signal, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = f"{ROOT}/build/hassmic-host"
PORT, OTHER = 16995, 16996


def check(cond, what, extra=""):
    print(("ok   " if cond else "FAIL ") + what + ("" if cond else f"\n     {extra}"))
    if not cond: check.failed = True
check.failed = False


tmp = tempfile.mkdtemp(); state = tmp + "/state"; os.mkdir(state)
env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_ARB_ADDR="127.255.255.255", HASSMIC_MODELS=tmp + "/models",
           HASSMIC_MDNS_FILE=tmp + "/mdns", HASSMIC_LOG=tmp + "/log")


def start(log, *args):
    return subprocess.Popen([BIN, *args], env=env, stdout=open(log, "a"), stderr=subprocess.STDOUT)


def up(port, secs=15):
    end = time.monotonic() + secs
    while time.monotonic() < end:
        try: socket.create_connection(("127.0.0.1", port), 1).close(); return True
        except OSError: time.sleep(0.1)
    return False


r = subprocess.run([BIN, "--version"], env=env, capture_output=True, text=True, timeout=10)
check(r.returncode == 0 and r.stdout.startswith("hassmic 20") and r.stdout.count("\n") == 1 and not r.stderr, "--version: one line, the version", r)
r = subprocess.run([BIN, "-V", "--version"], env=env, capture_output=True, text=True, timeout=10)
check(r.returncode == 0 and r.stdout.startswith("hassmic 20"), "... wherever it stands", r)
check(os.listdir(state) == [], "... and nothing started or written", os.listdir(state))

first = start(tmp + "/log1", "-P", "esphome", "-p", str(PORT))
second = third = None
try:
    check(up(PORT), "the first one runs", open(tmp + "/log1").read()[-2000:])
    end = time.monotonic() + 40                     # the first one's own self test writes its folder a moment after the start
    while not os.path.exists(state + "/ota") and time.monotonic() < end: time.sleep(0.1)
    before = sorted(os.listdir(state))
    t = time.monotonic()
    r = subprocess.run([BIN, "-V", "-P", "wyoming", "-p", str(OTHER)], env=env, capture_output=True, text=True, timeout=30)
    check(r.returncode == 75 and time.monotonic() - t < 10, "a second one, with -V: ends with 75", r)
    check(f"another hassmic is running already (pid {first.pid}: {BIN} -P esphome -p {PORT})" in r.stderr and "--version" in r.stderr, "... naming the first", r.stderr)
    check(first.poll() is None and up(PORT, 2), "... which runs on")
    check(sorted(os.listdir(state)) == before, "... its state as it was", (before, os.listdir(state)))
    r = subprocess.run([BIN, "-P", "esphome", "-S"], env=env, capture_output=True, text=True, timeout=10)
    check(r.returncode == 0 and "_esphomelib._tcp" in r.stdout, "-S (main.sh, beside the satellite) still answers", r)

    second = start(tmp + "/log2", "-P", "esphome", "-p", str(PORT))
    time.sleep(1); first.send_signal(signal.SIGTERM); first.wait(10)
    check(up(PORT) and second.poll() is None, "one started as the first ends takes over", open(tmp + "/log2").read()[-2000:])
    second.kill(); second.wait()
    third = start(tmp + "/log3", "-P", "esphome", "-p", str(PORT))
    check(up(PORT) and "another hassmic" not in open(tmp + "/log3").read(), "and after a kill -9 the next one starts")
finally:
    for p in (first, second, third):
        if p and p.poll() is None: p.kill(); p.wait()

# main.sh's loop: hassmic's exit codes from a list, sleeps only written down
text = open(ROOT + "/scripts/system/main.sh").read()
a = text.index("    fast=0 stuck=\n    while :; do\n"); b = text.index("\n    done\n", a) + len("\n    done\n")


la = text.index("HM_PROC=/proc\n"); look = text[la:text.index("\n}\n", la) + 3]


def loop(codes, procs={}):
    """PROCS: pid -> (Name, the rest of its status, cmdline), the /proc root sees"""
    d = tempfile.mkdtemp(); os.makedirs(d + "/sys")
    for pid, (name, status, cmd) in procs.items():
        os.makedirs(f"{d}/proc/{pid}"); open(f"{d}/proc/{pid}/status", "w").write(f"Name:\t{name}\n{status}")
        open(f"{d}/proc/{pid}/cmdline", "w").write(cmd)
    open(d + "/codes", "w").write("".join(f"{c}\n" for c in codes))
    open(d + "/runas", "w").write(f"#!/bin/sh\nread -r c < {d}/codes || {{ kill -9 $PPID; exit; }}\nsed -i 1d {d}/codes\necho \"start stuck=[$HASSMIC_STUCK]\" >> {d}/log\nexit $c\n"); os.chmod(d + "/runas", 0o755)
    open(d + "/alexa-off.sh", "w").close(); open(d + "/sys/boot.sh", "w").write(f"echo factory copy >> {d}/log\n")
    sh = (f"D={d} SYS={d}/sys OTA={d} LOG={d}/log BIN={d}/hassmic TRIAL={d}/trial PLUGINS=0 DAEMON_USER=u DAEMON_GROUPS=g\n"
          "say() { echo \"$*\"; }; quiet() { :; }; sleep() { echo \"sleep $1\" >> $LOG; }\n" + look.replace("HM_PROC=/proc", f"HM_PROC={d}/proc") + text[a:b])
    subprocess.run(["sh", "-c", sh], capture_output=True, timeout=30)
    return open(d + "/log").read()


RUNS = "State:\tS (sleeping)\nVmSize:\t  99 kB\nSigPnd:\t0000000000000000\nShdPnd:\t0000000000000000\nSigBlk:\t0000000000000100\n"
log = loop([75] * 7, {21792: ("hassmic", RUNS, "hassmic\0-P\0wyoming\0"), 21793: ("hassmic-log", RUNS, "hassmic\0")})
check(log.count("another hassmic is running, started by hand? pid 21792: hassmic -P wyoming") == 7 and "21793" not in log and "stuck=[ " not in log and log.count("sleep 10") == 7 and "factory copy" not in log, "main.sh: seven times 75: tried again each time, the update stays", log)
log = loop([75, 75, 1], {5739: ("hassmic", "State:\tZ (zombie)\nSigPnd:\t0000000000000000\n", ""), 5740: ("kworker", "State:\tS\n", ""),
                         29415: ("hassmic", RUNS.replace("ShdPnd:\t0000000000000000", "ShdPnd:\t0000000000004100"), "hassmic\0-V\0")})
starts = [l for l in log.splitlines() if l.startswith("start ")]
check(starts[0] == "start stuck=[]" and sorted(starts[1][13:-1].split()) == ["29415", "5739"] and "stuck in the kernel" in log and "sleep 10" not in log,
      "main.sh: a zombie and one killed but not gone are named to the next start", log)
log = loop([75] * 2, {5739: ("hassmic", "State:\tZ (zombie)\n", ""), 21792: ("hassmic", RUNS, "hassmic\0")})
check(log.count("sleep 10") == 2 and "sleep 1\n" not in log, "main.sh: a stuck one beside one that runs: no hurry", log)
log = loop([75, 1, 1], {5739: ("hassmic", "State:\tZ (zombie)\n", "")})
check([l for l in log.splitlines() if l.startswith("start ")][2] == "start stuck=[]", "main.sh: only to the next one (a pid is used again)", log)
log = loop([1] * 5)
check("running the factory copy" in log and "hassmic exited rc=1, restart in 3 s" in log, "main.sh: five fast exits of another kind: the factory copy as before", log)
log = loop([1, 1, 75, 1, 1, 1])
check("running the factory copy" in log, "main.sh: 75 in between neither counts nor starts the count anew", log)

print("FAILED" if check.failed else "all passed")
sys.exit(1 if check.failed else 0)
