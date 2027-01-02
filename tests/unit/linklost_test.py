#!/usr/bin/env python3
"""main.sh's netwatch on a Wi-Fi link that is gone while its address stays (dhcpcd -K keeps it): the linklost block and
netwatch itself, cut out of root's script and run look by look in one shell, with main.sh's own wpa and the real
wifi.sh's count of saved networks.  Stand-ins: init (start, stop, getprop), ifconfig, wpa_cli and the interface's carrier;
what else netwatch calls does nothing.  Its "sleep 10" between two looks waits for the test.  bash stands in for the
Echo's mksh."""
import os, re, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
fails = 0


def check(what, ok, extra=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f"\n     {extra}"))
    fails += 0 if ok else 1


text = open(ROOT + "/scripts/system/main.sh", encoding="utf-8").read()
block = text[text.index("# >>> linklost"):text.index("# <<< linklost")]
start = text.index("\nnetwatch() {\n") + 1
netwatch = text[start:text.index("\n}\n", start) + 3]
wpa = re.search(r"^wpa\(\) \{.*\}$", text, re.M).group(0) + "\n"
# wpa_cli: silent while $T/wpa is empty (wpa_supplicant gone or stuck), to wifi.sh's question as well
WPA_CLI = r'''#!/bin/bash
[ -s $T/wpa ] || exit 255
case "$*" in
*" status") cat $T/wpa;;
*" list_networks") printf 'network id / ssid / bssid / flags\n'; while read -r i; do printf '%s\tHome\tany\t\n' $i; done < $T/saved;;
esac
'''

STUBS = r'''
D=$T; WIFI=$T/wifi; WLAN=wlan0; WPA_SOCKETS=/nonexistent; WIFI_SERVICE=${SVC-wifisvc}; ANDROID=
for f in reach_check rotate_log clock_set tz_set fwcheck kmod wifi_awake dhcp_nudge psk_only roam_look hass_link \
    android_tell ledc_watch alexa_back avahi_start force_speaker; do eval "$f() { :; }"; done
take() { return 1; }
start() { echo "start $1"; echo running > $T/svc; }
stop() { echo "stop $1"; echo stopped > $T/svc; }
getprop() { case $1 in init.svc.wifisvc) cat $T/svc;; esac; }
ifconfig() { [ -s $T/addr ] && echo "          inet addr:$(cat $T/addr)  Bcast:192.168.1.255  Mask:255.255.255.0"; }
sleep() { [ "$1" = 10 ] || return 0; echo "--look"; read -r _ || exit 0; }
'''


class Echo:
    def __init__(self, tmp, svc="stopped", env=None, state=None):
        self.t = tmp
        for d in ("wifi", "bin", "net/wlan0"): os.makedirs(f"{tmp}/{d}")
        self.put("wifi.sh", f'case $1 in saved) exec sh "{ROOT}/scripts/device/wifi.sh" saved "$T/state" "$T/wifi";; esac\n')
        self.put("bin/wpa_cli", WPA_CLI); os.chmod(tmp + "/bin/wpa_cli", 0o755)
        self.put("saved", "0\n"); self.put("svc", svc + "\n"); self.addr("192.168.1.59"); self.wpa("COMPLETED")
        for f, v in (state or {}).items(): getattr(self, f)(v)
        self.put("run.sh", STUBS + wpa + block.replace("/sys/class/net/", "$T/net/") + netwatch + "netwatch\n")
        self.p = subprocess.Popen([shutil.which("bash"), tmp + "/run.sh"],
                                  env=dict(os.environ, T=tmp, PATH=f"{tmp}/bin:{os.environ['PATH']}", **(env or {})), text=True,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.first = self.out()

    def put(self, f, s):
        with open(os.path.join(self.t, f), "w", newline="\n") as fh: fh.write(s)

    def addr(self, a): self.put("addr", a)
    def wpa(self, s):
        self.put("wpa", f"wpa_state={s}\nip_address=192.168.1.59\n" if s else "")
        if s: self.carrier(s == "COMPLETED")
    def carrier(self, on): self.put("net/wlan0/carrier", f"{int(on)}\n")

    def out(self):
        o = []
        while True:
            l = self.p.stdout.readline()
            if not l or l.rstrip("\n") == "--look": return "\n".join(o)
            o.append(l.rstrip("\n"))

    def looks(self, n=1):
        o = []
        for _ in range(n):
            self.p.stdin.write("\n"); self.p.stdin.flush(); o.append(self.out())
        return [x for x in o if x]

    def end(self): self.p.stdin.close(); self.p.wait(10)


tmp = tempfile.mkdtemp(prefix="linklost-").replace("\\", "/")
n = 0


def echo(**kw):
    global n
    n += 1
    os.makedirs(f"{tmp}/{n}")
    return Echo(f"{tmp}/{n}", **kw)


try:
    e = echo(svc="running")
    check("link up at a start: wifisvc stopped", "stop wifisvc" in e.first and "link up, wifisvc stopped" in e.first, e.first)
    check("link up: nothing done for an hour", e.looks(360) == [])

    e.wpa("SCANNING")
    check("link lost, address kept: 50 s are waited", e.looks(5) == [])
    o = e.looks()
    check("... after 60 s wifisvc is started, the state said", len(o) == 1 and "start wifisvc" in o[0] and "address kept (wpa_state SCANNING)" in o[0], o)
    o = e.looks(360)
    check("... and left to work while the link is down, started once", o == [], o)
    e.wpa("COMPLETED")
    o = e.looks()
    check("the link is back: wifisvc stopped", len(o) == 1 and "stop wifisvc" in o[0], o)
    check("... and nothing more", e.looks(20) == [])

    for i in range(4): e.wpa("DISCONNECTED"); a = e.looks(5); e.wpa("COMPLETED"); a += e.looks(); check(f"a gap of 50 s, {i + 1}: left alone", a == [], a)

    e.wpa("SCANNING"); e.looks(6); e.put("svc", "stopped\n")
    check("wifisvc ended by itself: not before another 60 s", e.looks(5) == [])
    o = e.looks(); check("... then started again", len(o) == 1 and "start wifisvc" in o[0], o)
    e.end()

    e = echo(svc="running", state={"wpa": ""})
    check("wpa_supplicant does not answer, the carrier is there: wifisvc stopped as on a link", "stop wifisvc" in e.first, e.first)
    check("... and not started again", e.looks(30) == [])
    e.carrier(0); e.put("svc", "running\n")
    check("no answer, no carrier: a running wifisvc is left to work", e.looks(30) == [])
    os.remove(e.t + "/net/wlan0/carrier")
    check("... also with the interface gone", e.looks(5) == [])
    e.put("svc", "stopped\n")
    check("... one that does not run is not started: nothing says a network is saved", e.looks(30) == [])
    e.wpa("SCANNING"); o = e.looks()
    check("... until wpa_supplicant answers", len(o) == 1 and "start wifisvc" in o[0], o)
    e.end()

    e = echo(); e.wpa("DISCONNECTED"); e.carrier(1); o = e.looks(6)
    check("an answer goes before the carrier: off the network with a carrier is a lost link", len(o) == 1 and "start wifisvc" in o[0], o)
    e.end()

    e = echo(); e.wpa("SCANNING"); e.looks(5); os.makedirs(e.t + "/wifi/lock")
    check("a switch of networks (wifi.sh's lock): left alone", e.looks(30) == [])
    os.rmdir(e.t + "/wifi/lock")
    check("... and the count starts again after it", e.looks(5) == [] and len(e.looks()) == 1)
    e.end()

    e = echo(); e.wpa("SCANNING"); e.looks(5); os.makedirs(e.t + "/wifi/lock"); e.addr(""); e.looks(); os.rmdir(e.t + "/wifi/lock"); e.addr("192.168.1.59")
    check("a switch that takes the address: the count starts again after it", e.looks(5) == [] and len(e.looks()) == 1)
    e.end()

    e = echo(); e.wpa("SCANNING"); e.looks(5); e.addr(""); e.looks(); e.addr("192.168.1.59")
    check("the address gone for a look: the count starts again", e.looks(5) == [] and len(e.looks()) == 1)
    e.end()

    e = echo(); e.put("saved", "0\n1\n2\n"); e.wpa("SCANNING")
    check("several saved networks: wifisvc started as with one", e.looks(5) == [] and len(e.looks()) == 1)
    e.end()

    e = echo(); e.put("saved", ""); e.wpa("INACTIVE")
    check("no saved network (a reset): nothing to start", e.looks(30) == [])
    e.end()

    e = echo(env={"SVC": ""}); e.wpa("SCANNING")
    check("a model without wifisvc: left alone", e.looks(30) == [])
    e.end()

    e = echo(); e.wpa("SCANNING"); e.addr("")
    o = e.looks(6)
    check("no address either: as before", len(o) == 1 and "no address for 60 s, wifisvc started" in o[0], o)
    e.addr("192.168.1.59")
    check("an address, the link not up yet: wifisvc keeps running", e.looks(3) == [])
    e.wpa("COMPLETED"); o = e.looks()
    check("... and is stopped once it is", len(o) == 1 and "stop wifisvc" in o[0], o)
    e.end()
finally:
    shutil.rmtree(tmp, ignore_errors=True)
print("linklost: " + ("ok" if not fails else f"{fails} failed"))
sys.exit(1 if fails else 0)
