#!/usr/bin/env python3
"""main.sh's hasslink block (issue #367): a Wi-Fi link that stays up while nothing comes back, joined again.  The block
is cut out of root's script and driven look by look in one shell, as netwatch calls hass_link, with a stand-in clock
(/proc/uptime), wpa (a function), ping and otatool's arp (scripts answering per address) and /proc/net files.  Then
otatool's arp itself between two network namespaces.  Adapted from the reporter's tests/fake_hass_link.py.  bash stands in for the Echo's mksh (dash has no ${x:o:l} or 16#)."""
import os, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
fails = 0


def check(what, ok, extra=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f"\n     {extra}"))
    fails += 0 if ok else 1


text = open(ROOT + "/scripts/system/main.sh").read()
block = text[text.index("# >>> hasslink"):text.index("# <<< hasslink")]

DRIVER = r'''
T=$1; D=$T/bin; WIFI=$T/wifi; WLAN=wlan0; WIFI_SERVICE=${NO_SVC-wifisvc}; addr=192.168.1.59
wpa() { echo "wpa $*" >> $T/calls; case $1 in status) cat $T/wpa_state;; reconnect) [ -f $T/reconnect-fails ] || echo OK;; esac; }
sleep() { :; }
. "$2"
HL_TCP=$T/tcp HL_ROUTE=$T/route HL_UPTIME=$T/uptime
while read -r cmd arg; do
    case $cmd in
    look) hass_link;;
    addr) addr=$arg;;
    vars) echo "due=$hl_due wait=$hl_wait peer=$hl_peer";;
    esac
    echo "--end"
done
'''
PING = '#!/bin/sh\nfor a; do :; done\necho "ping $a" >> "$T/calls"\ngrep -qxF "$a" "$T/up"\n'
ARP = '#!/bin/sh\necho "$*" >> "$T/arps"\ngrep -qxF "$3" "$T/quiet"\n'          # who ignores ping
TCP_HEAD = "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
HA = "   0: 3B01A8C0:65C5 A501A8C0:B1F2 01 00000000:00000000 00:00000000 00000000  1000        0 1 1\n"     # 192.168.1.165
WYO = "   0: 3B01A8C0:413C A601A8C0:B1F2 01 00000000:00000000 00:00000000 00000000  1000        0 1 1\n"    # 192.168.1.166
PUBLIC = "   0: 3B01A8C0:65C5 0A0A0A0B:B1F2 01 00000000:00000000 00:00000000 00000000  1000        0 1 1\n"  # 11.10.10.10
LOCAL = "   1: 0100007F:65C5 0100007F:9C40 01 00000000:00000000 00:00000000 00000000  1000        0 2 1\n"
LISTEN = "   2: 00000000:65C5 00000000:0000 0A 00000000:00000000 00:00000000 00000000  1000        0 3 1\n"
OTHER = "   3: 3B01A8C0:7100 A501A8C0:B1F3 01 00000000:00000000 00:00000000 00000000  1000        0 4 1\n"    # Sendspin
ROUTE = ("Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n"
         "wlan0\t00000000\t0101A8C0\t0003\t0\t0\t207\t00000000\t0\t0\t0\n"
         "wlan0\t0001A8C0\t00000000\t0001\t0\t0\t207\t00FFFFFF\t0\t0\t0\n")
GW, HAIP = "192.168.1.1", "192.168.1.165"
JOIN = ["wpa disconnect", "wpa reconnect"]


class Echo:
    def __init__(self, tmp, env=None):
        self.t, self.now = tmp, 100
        os.makedirs(tmp + "/bin"); os.makedirs(tmp + "/wifi"); os.makedirs(tmp + "/state")
        with open(tmp + "/bin/ping", "w") as f: f.write(PING)
        with open(tmp + "/bin/otatool", "w") as f: f.write(ARP)
        for x in ("ping", "otatool"): os.chmod(tmp + "/bin/" + x, 0o755)
        self.put("quiet", ""); self.put("arps", "")
        self.put("route", ROUTE); self.put("state/adopted", ""); self.put("calls", "")
        self.state("COMPLETED"); self.up(GW, HAIP); self.tcp(HA); self.clock()
        with open(tmp + "/block.sh", "w") as f: f.write(block.replace("/data/local/hassmic", tmp))
        with open(tmp + "/drive.sh", "w") as f: f.write(DRIVER)
        e = dict(os.environ, PATH=tmp + "/bin:" + os.environ["PATH"], T=tmp, **(env or {}))
        self.p = subprocess.Popen(["bash", tmp + "/drive.sh", tmp, tmp + "/block.sh"], env=e, text=True,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    def put(self, f, s):
        with open(os.path.join(self.t, f), "w") as fh: fh.write(s)

    def clock(self): self.put("uptime", f"{self.now}.37 1234.56\n")
    def state(self, s): self.put("wpa_state", f"bssid=aa:00:00:00:00:01\nwpa_state={s}\nip_address=192.168.1.59\n")
    def up(self, *a): self.put("up", "".join(x + "\n" for x in a))
    def tcp(self, *rows): self.put("tcp", TCP_HEAD + "".join(rows))

    def cmd(self, c):
        self.p.stdin.write(c + "\n"); self.p.stdin.flush(); out = []
        while True:
            l = self.p.stdout.readline()
            if not l or l.rstrip("\n") == "--end": return "\n".join(out)
            out.append(l.rstrip("\n"))

    def look(self, secs=0, n=1, step=10):
        """n looks, `step` s apart, after `secs` s: the calls made (wpa status left out) and the lines said"""
        self.put("calls", "")
        said = []
        self.now += secs
        for i in range(n):
            if i: self.now += step
            self.clock()
            s = self.cmd("look")
            if s: said.append(s)
        with open(self.t + "/calls") as f: calls = [c for c in f.read().splitlines() if c != "wpa status"]
        return calls, said

    def close(self): self.p.stdin.close(); self.p.wait(5)


tmp = tempfile.mkdtemp(prefix="hassmic-hasslink.")
try:
    # ------------------------------------------------------------------ connected
    e = Echo(tmp + "/a")
    calls, said = e.look(n=40)
    check("Home Assistant connected: 40 looks, no ping, no word", calls == [] and said == [], (calls, said))
    check("its address kept", f"peer={HAIP}" in e.cmd("vars"), e.cmd("vars"))

    # ------------------------------------------------------------------ the stuck link
    e.tcp(LOCAL, LISTEN, OTHER); e.up()
    calls, said = e.look(10, n=30)                  # first look without it at +10 s: due 300 s later
    check("nothing within 5 min (loopback, a listener, Sendspin are no Home Assistant)", calls == [] and said == [], calls)
    calls, said = e.look(10)
    check("at 5 min: the gateway, then Home Assistant pinged, joined again", calls == [f"ping {GW}", f"ping {HAIP}"] + JOIN, calls)
    check("said so, naming both", said == [f"netwatch: no Home Assistant for a while and no answer from {GW} {HAIP}: Wi-Fi joined again"], said)
    for wait in (600, 1200, 2400, 3600, 3600):
        calls, _ = e.look(wait - 10)
        check(f"{(wait - 10) // 60} min later: nothing yet", calls == [], calls)
        calls, _ = e.look(10)
        check(f"{wait // 60} min after the last: joined again", calls[-2:] == JOIN, calls)

    # slow looks: the clock counts, not the looks
    e.tcp(HA); e.look(10); e.tcp()
    calls, _ = e.look(30, n=10, step=30)
    check("looks 30 s apart: the first and 4.5 min after it, nothing", calls == [], calls)
    calls, _ = e.look(30)
    check("the look past 5 min: joined again", calls[-2:] == JOIN, calls)

    # ------------------------------------------------------------------ back
    e.tcp(HA); e.up(GW, HAIP)
    calls, said = e.look(10)
    check("Home Assistant back: said, nothing done", said == ["netwatch: Home Assistant connected again"] and calls == [], (calls, said))
    check("the backoff from the start", "due= wait=600" in e.cmd("vars"), e.cmd("vars"))
    _, said = e.look(10, n=5)
    check("said once", said == [], said)

    # ------------------------------------------------------------------ something answers: left alone
    e.tcp(); e.up(GW)
    calls, said = e.look(10)
    calls, said = e.look(300)
    check("the gateway answers: pinged it alone, left alone", calls == [f"ping {GW}"], calls)
    check("said once", said == [f"netwatch: no Home Assistant for a while, but {GW} answers: Wi-Fi left alone"], said)
    e.up(HAIP)
    calls, said = e.look(600)
    check("only Home Assistant answers (a gateway that ignores ping): left alone, not said again",
          calls == [f"ping {GW}", f"ping {HAIP}"] and said == [], (calls, said))
    e.close()

    # ------------------------------------------------------------------ other links' hosts
    MA = "   4: 3B01A8C0:7100 AA01A8C0:C1F2 01 00000000:00000000 00:00000000 00000000  1000        0 5 1\n"   # .170, Sendspin
    WEB = ["   %d: 3B01A8C0:7103 %02X01A8C0:C1F%d 01 00000000:00000000 00:00000000 00000000  1000        0 6 1\n" % (5 + i, 0xB0 + i, i)
           for i in range(4)]                                                                               # .176-.179
    o = Echo(tmp + "/k"); o.look(); o.tcp(MA, MA.replace(":C1F2", ":C1F3"), LOCAL, LISTEN); o.up("192.168.1.170")
    calls, _ = o.look(10); calls, said = o.look(300)
    check("Music Assistant streaming answers: pinged after the gateway and Home Assistant, left alone",
          calls == [f"ping {GW}", f"ping {HAIP}", "ping 192.168.1.170"] and said == ["netwatch: no Home Assistant for a while, but 192.168.1.170 answers: Wi-Fi left alone"], (calls, said))
    o.tcp(MA, *WEB); o.up()
    calls, _ = o.look(600)
    check("nothing answers: three other hosts at most, then joined again",
          calls == [f"ping {GW}", f"ping {HAIP}", "ping 192.168.1.170", "ping 192.168.1.176", "ping 192.168.1.177"] + JOIN, calls)
    PUB = ["   %d: 3B01A8C0:%04X %02X0A0A0B:01BB 01 00000000:00000000 00:00000000 00000000  1000        0 7 1\n" % (9 + i, 40000 + i, i + 1)
           for i in range(4)]                                                                               # 11.10.10.x:443
    SELF = "   13: 3B01A8C0:C350 3B01A8C0:7103 01 00000000:00000000 00:00000000 00000000  1000        0 8 1\n"  # to itself
    P172 = "   14: 3B01A8C0:7100 01001FAC:C1F2 01 00000000:00000000 00:00000000 00000000  1000        0 9 1\n"  # 172.31.0.1
    P173 = "   15: 3B01A8C0:7100 010020AC:C1F2 01 00000000:00000000 00:00000000 00000000  1000        0 9 1\n"  # 172.32.0.1
    o.tcp(*PUB, SELF, P173, P172, MA); o.up("192.168.1.170")
    calls, said = o.look(1200)
    check("links to the internet, to itself and to 172.32 take no place: 172.31 and Music Assistant asked",
          calls == [f"ping {GW}", f"ping {HAIP}", "ping 172.31.0.1", "ping 192.168.1.170"], calls)
    o.close()

    # ------------------------------------------------------------------ a router that ignores ping, and no Home Assistant
    q = Echo(tmp + "/q", env={}); q.tcp(); q.up(); q.put("quiet", GW + "\n")
    calls, said = q.look(n=6 * 360)
    check("no Home Assistant for six hours, the router ignores ping: the Wi-Fi is left alone, said once",
          not [c for c in calls if c.startswith("wpa")] and said == [f"netwatch: no Home Assistant for a while, but {GW} answers: Wi-Fi left alone"], (calls, said))
    with open(q.t + "/arps") as f: arps = set(f.read().splitlines())
    check("asked by ARP, on the Wi-Fi", arps == {f"arp wlan0 {GW}"}, arps)
    q.put("quiet", ""); calls, _ = q.look(3600)
    check("the link gets stuck: joined again", calls == [f"ping {GW}"] + JOIN, calls)
    q.close()

    # ------------------------------------------------------------------ addresses
    f = Echo(tmp + "/b"); f.tcp(WYO); f.look(); f.tcp(); f.up()
    calls, _ = f.look(10); calls, _ = f.look(300)
    check("Wyoming's link counts, its address pinged", calls == [f"ping {GW}", "ping 192.168.1.166"] + JOIN, calls)
    f.close()
    g = Echo(tmp + "/c"); g.tcp(PUBLIC); g.look(); g.tcp(); g.up()
    calls, _ = g.look(10); calls, _ = g.look(300)
    check("a public Home Assistant address is not pinged (root reaches local ones only)", calls == [f"ping {GW}"] + JOIN, calls)
    g.close()
    h = Echo(tmp + "/d"); h.tcp(); h.up()
    calls, _ = h.look(10); calls, _ = h.look(300)
    check("no Home Assistant address known yet: the gateway alone", calls == [f"ping {GW}"] + JOIN, calls)
    h.tcp("   0: 3B01A8C0:65C5 0101A8C0:B1F2 01 00000000:00000000 00:00000000 00000000  1000        0 1 1\n"); h.look(10); h.tcp()
    calls, _ = h.look(10); calls, _ = h.look(300)
    check("Home Assistant on the gateway's address: asked once", calls == [f"ping {GW}"] + JOIN, calls)
    h.put("route", ROUTE.splitlines()[0] + "\n")
    h.tcp(PUBLIC); h.look(10); h.tcp()
    calls, said = h.look(10); calls, said = h.look(300)
    check("nobody to ask: left alone, said", calls == [] and said == ["netwatch: no Home Assistant for a while, and no address on the network to ask: left alone"], (calls, said))
    h.close()

    # ------------------------------------------------------------------ guards
    i = Echo(tmp + "/e"); i.tcp(); i.up()
    os.remove(i.t + "/state/adopted")
    calls, _ = i.look(n=60)
    check("not set up: nothing in 10 min", calls == [], calls)
    i.put("state/adopted", ""); os.makedirs(i.t + "/wifi/lock")
    calls, _ = i.look(10, n=60)
    check("under wifi.sh's lock: nothing", calls == [], calls)
    os.rmdir(i.t + "/wifi/lock"); i.state("SCANNING")
    calls, _ = i.look(10, n=60)
    check("not associated: nothing (psk_only's)", calls == [], calls)
    i.state("COMPLETED"); i.cmd("addr")
    calls, _ = i.look(10, n=60)
    check("no address: nothing (dhcp_nudge's)", calls == [], calls)
    i.cmd("addr 192.168.1.59")
    calls, _ = i.look(10, n=30)
    check("all well again: 5 min from then", calls == [], calls)
    calls, _ = i.look(10)
    check("then joined again", calls[-2:] == JOIN, calls)
    # the rejoin's own gap: a look without the association keeps the backoff, the next check 10 min on
    i.state("ASSOCIATING"); calls, _ = i.look(10)
    i.state("COMPLETED")
    calls, _ = i.look(10, n=58)
    check("a look in the rejoin's gap does not bring the next one forward", calls == [], calls)
    calls, _ = i.look(10)
    check("10 min after it: joined again", calls[-2:] == JOIN, calls)
    # a long loss of the link: the check 5 min after it is back, the backoff kept
    i.state("DISCONNECTED"); i.look(10, n=200)
    i.state("COMPLETED")
    calls, _ = i.look(10, n=29)
    check("back after a long loss: not at once", calls == [], calls)
    calls, _ = i.look(10)
    check("5 min after: joined again", calls[-2:] == JOIN, calls)
    i.close()
    j = Echo(tmp + "/f", env={"NO_SVC": ""}); j.tcp(); j.up()
    calls, _ = j.look(n=60)
    check("a model without WIFI_SERVICE (Android's framework): nothing", calls == [], calls)
    j.close()

    # ------------------------------------------------------------------ a rejoin cut off
    k = Echo(tmp + "/g"); k.tcp(); k.up()
    k.put("reconnect-fails", "")
    calls, _ = k.look(10); calls, said = k.look(300)
    check("the reconnect fails: the mark stays", calls[-2:] == JOIN and os.path.exists(k.t + "/wifi-rejoin"), calls)
    calls, said = k.look(10)
    check("still failing: asked again at the next look, nothing said", calls == ["wpa reconnect"] and said == [], (calls, said))
    os.remove(k.t + "/reconnect-fails"); os.makedirs(k.t + "/wifi/lock")
    calls, _ = k.look(10)
    check("not under wifi.sh's lock", calls == [], calls)
    os.rmdir(k.t + "/wifi/lock"); k.state("DISCONNECTED")
    calls, said = k.look(10)
    check("answered OK: the mark gone, said (not associated: the rest waits)",
          calls == ["wpa reconnect"] and said == ["netwatch: Wi-Fi told to join again (a rejoin was cut off)"]
          and not os.path.exists(k.t + "/wifi-rejoin"), (calls, said))
    calls, _ = k.look(10, n=5)
    check("then no more", calls == [], calls)
    k.close()
    m = Echo(tmp + "/h"); m.put("wifi-rejoin", ""); m.state("DISCONNECTED"); m.cmd("addr")
    calls, said = m.look()
    check("a mark a netwatch before left (ended in the 2 s): reconnect at the first look",
          calls == ["wpa reconnect"] and not os.path.exists(m.t + "/wifi-rejoin"), (calls, said))
    m.close()

    # ------------------------------------------------------------------ hassmic's port from ARGS
    P6053 = "   0: 3B01A8C0:17A5 A701A8C0:B1F2 01 00000000:00000000 00:00000000 00000000  1000        0 1 1\n"  # 192.168.1.167
    for args in ("-p 6053", "-w remote -p6053 -a 0"):
        n = Echo(tmp + "/i" + str(len(args)), env={"ARGS": args}); n.tcp(P6053); n.up()
        calls, said = n.look(n=60)
        check(f"ARGS {args!r}: a link on 6053 counts", calls == [] and "peer=192.168.1.167" in n.cmd("vars"), calls)
        n.close()
    n = Echo(tmp + "/j"); n.tcp(P6053); n.up()
    calls, _ = n.look(); calls, _ = n.look(300)
    check("without -p, 6053 is no Home Assistant link", calls[-2:] == JOIN, calls)
    n.close()

    # ------------------------------------------------------------------ otatool arp, on a network
    NET = r'''
ip link add wlan0 type veth peer name r0; unshare -n sleep 60 & R=$!; trap "kill $R" EXIT
until [ "$(readlink /proc/$R/ns/net)" != "$(readlink /proc/$$/ns/net)" ]; do sleep 0.05; done; ip link set r0 netns $R
router() { nsenter -t $R -n "$@"; }
ip addr add 10.9.0.2/24 dev wlan0; ip link set wlan0 up; router ip addr add 10.9.0.1/24 dev r0; router ip link set r0 up
router sh -c 'echo 1 > /proc/sys/net/ipv4/icmp_echo_ignore_all'
table() { grep -q '^10.9.0.1 .* 0x2 ' /proc/net/arp && echo listed; }
ping -c 1 -W 1 10.9.0.1 > /dev/null && echo pinged
"$1" arp wlan0 10.9.0.1; echo "quiet $?" $(table)
"$1" arp wlan0 10.9.0.9; echo "nobody $?"
"$1" arp wlan9 10.9.0.1 2> /dev/null; echo "interface $?"
router ip link set r0 arp off; router "$2" -c '
import socket, time
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW); s.bind(("r0", 0x806)); me = s.getsockname()[4]
for i in range(50): s.send(b"\\xff" * 6 + me + bytes.fromhex("0806 0001 0800 06 04 0001") + me + bytes([10, 9, 0, 1]) + bytes(6) + bytes([10, 9, 0, 2])); time.sleep(0.1)' &
ping -c 2 -W 1 10.9.0.1 > /dev/null; "$1" arp wlan0 10.9.0.1; echo "stuck $?" $(table)
'''
    tool = ROOT + "/build/otatool-host"
    if subprocess.run(["unshare", "-rn", "true"], capture_output=True).returncode: print("skip otatool arp: no unshare -rn here")
    else:
        r = subprocess.run(["unshare", "-rn", "bash", "-c", NET, "sh", tool, sys.executable], capture_output=True, text=True, timeout=60); got = r.stdout.splitlines()
        check("a router that ignores ping answers ARP", got[:1] == ["quiet 0 listed"], r)
        check("an address nobody has, an interface that is not there: no answer", got[1:3] == ["nobody 1", "interface 2"], r)
        check("a stuck link, over which only the router's own broadcasts come: no answer, though the kernel's table has it", got[3:] == ["stuck 1 listed"], r)
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print("hasslink: %s" % ("all ok" if not fails else f"{fails} failed"))
sys.exit(1 if fails else 0)
