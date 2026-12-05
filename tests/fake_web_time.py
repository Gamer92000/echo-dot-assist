#!/usr/bin/env python3
"""Time from the internet (sntp.c, discussion #268), end to end: build/hassmic-host against a stand-in NTP server on
loopback (HASSMIC_NTP_PORT), the settings page's calls as tests/webclient.py makes them, and root's side played by the
test (HASSMIC_CLOCK_FROM: the file stands for root's hassmic.clock.from property).  The page's warning after the grace
time (HASSMIC_CLOCK_GRACE_MS) and not before, nothing asked while the setting is off, the server's time in state/clock
for root with "ntp" after it, the warning gone once root set the clock, the server named on the page and refused when it
names none, answers that do not count (another question's nonce, Kiss-o'-Death, a server whose clock is not
synchronised, a time before 2026), Home Assistant's time first (nothing asked once it set the clock).  Then root's
main.sh clock_set itself, cut out of the script and run with stand-ins for date, getprop and setprop: Home Assistant's
line, an NTP line, an NTP line while Home Assistant's time stands, a third word that is none of ours."""
import json, os, re, signal, socket, struct, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from webclient import wait_port, Browser, req

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB, NTP = 16991, 16993
T0 = int(time.time()) + 86400            # the stand-in server's time at its start: a day ahead of the PC's
NTP_UNIX = 2208988800


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: check.failed = True
check.failed = False


class FakeNtp:
    """answers each question as `mode` says: good, nonce (another question's originate), kod, unsync, old, silent"""
    def __init__(self, port):
        self.mode = "good"; self.asked = 0; self.start = time.monotonic()
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); self.s.bind(("127.0.0.1", port))
        threading.Thread(target=self.run, daemon=True).start()

    def now(self):
        return T0 + (time.monotonic() - self.start)

    @staticmethod
    def ts(t):
        s = int(t); return struct.pack(">II", (s + NTP_UNIX) & 0xffffffff, int((t - s) * 2**32))

    def run(self):
        while True:
            q, a = self.s.recvfrom(512)
            self.asked += 1
            if len(q) < 48 or self.mode == "silent": continue
            li, stratum, origin, t = 0, 2, q[40:48], self.now()
            if self.mode == "nonce": origin = bytes(b ^ 0xff for b in origin)
            if self.mode == "kod": stratum = 0
            if self.mode == "unsync": li = 3
            if self.mode == "old": t = 1577836800.0          # 2020
            refid = b"RATE" if self.mode == "kod" else b"GPS\0"
            r = bytes([li << 6 | 4 << 3 | 4, stratum, 6, 0xec]) + b"\0" * 8 + refid + self.ts(t - 1) + origin + self.ts(t) + self.ts(t)
            self.s.sendto(r, a)


def clock_set_test():
    """root's clock_set from scripts/system/main.sh, with date/getprop/setprop/hwclock/take as shell functions"""
    print("--- root's clock_set (main.sh)")
    src = open(f"{ROOT}/scripts/system/main.sh").read()
    body = re.search(r"\nclock_set\(\) \{\n.*?\n\}\n", src, re.S).group(0)
    tmp = tempfile.mkdtemp()
    # The uptime fixed: CI's machines are minutes old, so "long ago in this boot" (over 600 s) may not exist there.
    assert body.count("/proc/uptime") == 1
    body = body.replace("/proc/uptime", f"{tmp}/uptime")
    up = "5000.00"
    open(os.path.join(tmp, "uptime"), "w").write(f"{up} 9000.00\n")
    stubs = f"""
P={tmp}
take() {{ [ -f $P/clock ] && {{ mv $P/clock $P/taken; echo $P/taken; }}; }}
getprop() {{ cat $P/prop.$1 2>/dev/null; }}
setprop() {{ echo "$2" > $P/prop.$1; }}
hwclock() {{ :; }}
date() {{ case "$1" in -u) case "$2" in @*) echo ${{2#@}} > $P/now;; esac;; +%s) cat $P/now 2>/dev/null || echo 0;; esac; }}
"""
    def run(line, from_=None):
        for f in ("prop.hassmic.clock.from", "prop.hassmic.clock.synced", "now"):
            try: os.unlink(os.path.join(tmp, f))
            except FileNotFoundError: pass
        if from_: open(os.path.join(tmp, "prop.hassmic.clock.from"), "w").write(from_ + "\n"); open(os.path.join(tmp, "prop.hassmic.clock.synced"), "w").write("1\n")
        open(os.path.join(tmp, "clock"), "w").write(line)
        o = subprocess.run(["sh", "-c", stubs + body + "clock_set"], capture_output=True, text=True).stdout
        prop = lambda n: open(os.path.join(tmp, f"prop.hassmic.clock.{n}")).read().strip() if os.path.exists(os.path.join(tmp, f"prop.hassmic.clock.{n}")) else ""
        now = open(os.path.join(tmp, "now")).read().strip() if os.path.exists(os.path.join(tmp, "now")) else ""
        return o.strip(), prop("from"), prop("synced"), now
    o, fr, sy, now = run(f"{T0} {up}\n")
    check("set from Home Assistant" in o and fr == "ha" and sy == "1" and abs(int(now or 0) - T0) <= 1, f"Home Assistant's line: set, from=ha ({o!r} {fr} {now})")
    o, fr, sy, now = run(f"{T0} {up} ntp\n")
    check("set from the internet (NTP)" in o and fr == "ntp" and sy == "1" and abs(int(now or 0) - T0) <= 1, f"an NTP line: set, from=ntp ({o!r} {fr})")
    o, fr, sy, now = run(f"{T0} {up} ntp\n", from_="ha")
    check("Home Assistant's time stands" in o and fr == "ha" and not now, f"an NTP line while Home Assistant's time stands: ignored ({o!r})")
    o, fr, sy, now = run(f"{T0} {up}\n", from_="ntp")
    check("set from Home Assistant" in o and fr == "ha", f"Home Assistant's line over an NTP time: taken ({o!r} {fr})")
    o, fr, sy, now = run(f"{T0} {up} gps\n")
    check("not understood" in o and not now, f"a third word that is none of ours: ignored ({o!r})")
    o, fr, sy, now = run(f"{T0} 1.00 ntp\n")
    check("stale" in o and not now, f"an NTP time from long ago in this boot: stale ({o!r})")
    o, fr, sy, now = run(f"{T0} 6000.00 ntp\n")
    check("stale" in o and not now, f"a time from later in this boot than now: stale ({o!r})")
    # Android 5.1 toolbox date (rook): takes a bare epoch; with "@epoch" strtoumax() sets 0 (1970) and exits 0
    tb_stubs = stubs + 'readlink() { echo toolbox; }\ndate() { case "$1" in -u) case "$2" in @*) echo 0 > $P/now;; *) echo "$2" > $P/now;; esac;; +%s) cat $P/now 2>/dev/null || echo 0;; esac; }\n'
    for f in ("prop.hassmic.clock.from", "prop.hassmic.clock.synced", "now"):
        try: os.unlink(os.path.join(tmp, f))
        except FileNotFoundError: pass
    open(os.path.join(tmp, "clock"), "w").write(f"{T0} {up}\n")
    o = subprocess.run(["sh", "-c", tb_stubs + body + "clock_set"], capture_output=True, text=True).stdout.strip()
    sy = open(os.path.join(tmp, "prop.hassmic.clock.synced")).read().strip() if os.path.exists(os.path.join(tmp, "prop.hassmic.clock.synced")) else ""
    now = open(os.path.join(tmp, "now")).read().strip() if os.path.exists(os.path.join(tmp, "now")) else ""
    check("set from Home Assistant" in o and sy == "1" and abs(int(now or 0) - T0) <= 1, f"Android 5.1 toolbox date: bare epoch set ({o!r} {sy} {now})")
    # A date command that exits 0 while leaving the clock at 1970 (negative delta) must be caught as a failure
    bad_stubs = stubs + 'date() { case "$1" in -u) echo 0 > $P/now;; +%s) cat $P/now 2>/dev/null || echo 0;; esac; }\n'
    for f in ("prop.hassmic.clock.from", "prop.hassmic.clock.synced", "now"):
        try: os.unlink(os.path.join(tmp, f))
        except FileNotFoundError: pass
    open(os.path.join(tmp, "clock"), "w").write(f"{T0} {up}\n")
    o = subprocess.run(["sh", "-c", bad_stubs + body + "clock_set"], capture_output=True, text=True).stdout.strip()
    sy = open(os.path.join(tmp, "prop.hassmic.clock.synced")).read().strip() if os.path.exists(os.path.join(tmp, "prop.hassmic.clock.synced")) else ""
    check("could not be set" in o and not sy, f"date stuck at 1970 while exiting 0: refused ({o!r} synced={sy!r})")


def main():
    print("--- hassmic and the page")
    tmp = tempfile.mkdtemp(); state = os.path.join(tmp, "state"); os.makedirs(state)
    log = os.path.join(tmp, "log"); frm = os.path.join(tmp, "clock-from"); open(frm, "w").close()
    ntp = FakeNtp(NTP)
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(tmp, "play.raw"),
               HASSMIC_MDNS_FILE=os.path.join(tmp, "none"), HASSMIC_ARB_ADDR="127.255.255.255", HASSMIC_MODELS=os.path.join(tmp, "models"),
               HASSMIC_ADB_OPEN=os.path.join(tmp, "adb-open"), HASSMIC_LOG=log, HASSMIC_CLOCK_FROM=frm, HASSMIC_NTP_PORT=str(NTP),
               HASSMIC_CLOCK_GRACE_MS="2000")
    proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "wyoming", "-p", "16990", "-n", "Echo Time", "-L", "-z", "0", "-o", "0",
                             "-a", "16992", "-W", str(WEB)], env=env, stderr=open(log, "w"))
    clockf = os.path.join(state, "clock")
    def clock(): return (b.state() or {}).get("clock", {})
    def until(f, secs):
        end = time.monotonic() + secs
        while time.monotonic() < end:
            v = f()
            if v: return v
            time.sleep(0.1)
        return f()
    def root_takes(who):                    # root's netwatch: the file taken, the property set
        os.unlink(clockf); open(frm, "w").write(who + "\n")
    try:
        wait_port(WEB)
        b = Browser(WEB)
        check(b.login_with_button(proc), "logged in with the action button")
        c = clock()
        check(c.get("on") is False and c.get("state") == "off" and c.get("from") == "" and c.get("default") == "pool.ntp.org" and c.get("server") == "",
              f"off by default, the default server pool.ntp.org: {c}")
        check(c.get("warn") is False, "no warning within the grace time")
        check(until(lambda: clock().get("warn"), 5), "the clock not set past the grace time: the page warns")
        check(ntp.asked == 0 and not os.path.exists(clockf), "the setting off: no server asked, nothing for root")

        check(req(WEB, "POST", "/api/time", b"server 127.0.0.1")[0] == 401, "unsigned: refused")
        for bad in ("bad..name", "-x.org", "a b", "x" * 300, "host:123", "ex_ample.org"):
            st, _, d = b.call("POST", "/api/time", f"server {bad}".encode())
            check(st == 200 and json.loads(d)["time"] == "refused", f"server {bad[:20]!r}: refused ({d[:80]!r})")
        st, _, d = b.call("POST", "/api/time", b"server 127.0.0.1")
        check(st == 200 and json.loads(d)["time"] == "saved" and open(os.path.join(state, "ntp_server")).read() == "127.0.0.1\n",
              "server 127.0.0.1: saved in state/ntp_server")
        check(ntp.asked == 0, "a server named while the setting is off: still nothing asked")

        r = b.set(internet_time="on")
        check(r.get("applied") == 1, f"internet_time on: {r}")
        check("internet_time=on" in open(os.path.join(state, "config")).read(), "kept in state/config")
        line = until(lambda: os.path.exists(clockf) and open(clockf).read(), 6)
        w = (line or "").split()
        boot = time.clock_gettime(time.CLOCK_BOOTTIME)
        ok = len(w) == 3 and w[2] == "ntp"
        check(ok, f"the server's time in state/clock for root, marked ntp: {line!r}")
        if ok:
            t = int(w[0]) + (boot - float(w[1]))            # what root would set now
            check(abs(t - ntp.now()) < 0.5, f"the time root would set is the server's: off by {t - ntp.now():+.3f} s")
        c = clock()
        check(c.get("state") == "set" and c.get("warn") is True and c.get("server") == "127.0.0.1", f"handed to root, not set yet: still warned ({c})")
        root_takes("ntp")
        c = until(lambda: (lambda x: x if not x.get("warn") else None)(clock()), 3) or clock()
        check(c.get("warn") is False and c.get("from") == "ntp", f"root set it: no warning, from ntp ({c})")

        # answers that do not count: a poke (the server changed) asks again; the clock as root left it again
        open(frm, "w").close()
        for mode, want, host in (("nonce", "no answer in 2 s", "localhost"), ("kod", "the server refused (RATE)", "127.0.0.1"),
                                 ("unsync", "not synchronised", "localhost"), ("old", "not a time of ours", "127.0.0.1"),
                                 ("silent", "no answer in 2 s", "localhost")):
            ntp.mode = mode; n = ntp.asked
            b.call("POST", "/api/time", f"server {host}".encode())
            c = until(lambda: (lambda x: x if x.get("state") == "failed" and want in x.get("error", "") else None)(clock()), 8) or clock()
            check(ntp.asked > n and c.get("state") == "failed" and want in c.get("error", ""), f"{mode}: not taken, the page says why ({c.get('error')!r})")
            check(not os.path.exists(clockf), f"{mode}: nothing for root")
        check(clock().get("warn") is True, "still not set: the page warns")

        # Home Assistant's line in state/clock that root has not taken yet: no NTP time over it
        ntp.mode = "good"; ha_line = f"{T0} 12.34\n"; open(clockf, "w").write(ha_line)
        n = ntp.asked
        b.call("POST", "/api/time", b"server 127.0.0.1")       # (a change: the last step's was localhost)
        until(lambda: ntp.asked > n and "waiting for root" in clock().get("error", ""), 5)
        c = clock()
        check(ntp.asked > n and open(clockf).read() == ha_line and c.get("state") == "failed" and "waiting for root" in c.get("error", "")
              and not os.path.exists(clockf + ".ntp"),
              f"Home Assistant's line waiting for root: the server's time not written over it, asked again soon ({c.get('error')!r})")
        os.unlink(clockf)

        # Home Assistant's time first
        open(frm, "w").write("ha\n")
        n = ntp.asked
        b.call("POST", "/api/time", b"server 127.0.0.1")
        time.sleep(2.5)
        c = clock()
        check(ntp.asked == n and c.get("state") == "ha" and c.get("from") == "ha" and c.get("warn") is False and not os.path.exists(clockf),
              f"Home Assistant set the clock: nothing asked, nothing for root ({c})")

        st, _, d = b.call("POST", "/api/time", b"server")
        check(json.loads(d)["time"] == "saved" and not os.path.exists(os.path.join(state, "ntp_server")) and clock().get("server") == "",
              "an empty server: the default again, the file gone")
        b.set(internet_time="on")
        # exported with the switch, right after it, and taken from an import (the page's Import, a preset, Compare & copy)
        b.call("POST", "/api/time", b"server time.example.lan")
        ex = b.call("GET", "/api/export")[2].decode()
        check("internet_time=on\ninternet_time_server=time.example.lan\n" in ex, "the export: the server right after the switch")
        st, _, d = b.call("POST", "/api/set", b"# hassmic settings, exported from elsewhere\ninternet_time=on\ninternet_time_server=ntp.other.lan\n")
        r = json.loads(d)
        check(r.get("applied") == 2 and not r.get("errors") and clock().get("server") == "ntp.other.lan"
              and open(os.path.join(state, "ntp_server")).read() == "ntp.other.lan\n", f"an import sets the server: {r}")
        r = b.set(internet_time_server="bad..name")
        check(r.get("applied") == 0 and "internet_time_server" in r.get("errors", "") and clock().get("server") == "ntp.other.lan",
              f"an import's bad server: refused, said, the one before kept ({r.get('errors')!r})")
        r = b.set(internet_time_server="")
        check(r.get("applied") == 1 and clock().get("server") == "" and "internet_time_server=\n" in b.call("GET", "/api/export")[2].decode(),
              "an empty line: the default, exported empty")
        b.set(internet_time="off")
        check(clock().get("state") == "off" and "internet_time=off" in open(os.path.join(state, "config")).read(), "switched off")
    finally:
        proc.send_signal(signal.SIGTERM)
        try: proc.wait(5)
        except subprocess.TimeoutExpired: proc.kill()
    if check.failed:
        print(open(log).read()[-4000:])


if __name__ == "__main__":
    clock_set_test()
    main()
    sys.exit(1 if check.failed else 0)
