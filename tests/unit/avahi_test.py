#!/usr/bin/env python3
"""main.sh's avahi block (issue #386): avahi's configuration made from stock's, IPv4 only.  After a reboot avahi
announced the Echo with its SLAAC address before DHCP gave it IPv4, and Home Assistant stored that as the host.
The block is cut out of root's script and run with sh on stock's file (every model's where firmware/ is unpacked,
else the stand-in below, which is what all eleven have)."""
import glob, os, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
fails = 0


def check(what, ok, extra=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f"\n     {extra}"))
    fails += 0 if ok else 1


STOCK = """[server]
use-ipv4=yes
use-ipv6=yes
ratelimit-interval-usec=1000000
ratelimit-burst=1000

[wide-area]
enable-wide-area=yes

[publish]
publish-hinfo=no
publish-workstation=no

[reflector]

[rlimits]
rlimit-core=0
rlimit-nproc=3
"""

text = open(ROOT + "/scripts/system/main.sh").read()
block = text[text.index("# >>> avahi"):text.index("# <<< avahi")]


def make(tmp, stock, node="echo-dot-3-95269e"):
    with open(tmp + "/stock.conf", "w") as f: f.write(stock)
    with open(tmp + "/b.sh", "w") as f: f.write(block + f'\navahi_conf "{tmp}/stock.conf" {node}\n')
    o = subprocess.run(["sh", tmp + "/b.sh"], capture_output=True, text=True)
    if o.returncode or o.stderr: print(o.stdout, o.stderr, file=sys.stderr)
    return o.stdout


def groups(conf):
    """avahi's ini reading: [group] -> [(key, value)], in order; a group named twice is two groups"""
    out, cur = [], None
    for l in conf.splitlines():
        l = l.strip()
        if not l or l.startswith("#"): continue
        if l.startswith("["): cur = (l[1:-1], []); out.append(cur); continue
        k, _, v = l.partition("=")
        cur[1].append((k.strip(), v.strip()))
    return out


def key(conf, group, k):
    vals = [v for g, kv in groups(conf) if g == group for kk, v in kv if kk == k]
    return vals


stocks = {"stand-in": STOCK}
for p in sorted(glob.glob(ROOT + "/firmware/*/rootfs/system/etc/avahi-daemon.conf")):
    stocks[p.split("/")[-5]] = open(p).read()

with tempfile.TemporaryDirectory() as tmp:
    for name, stock in stocks.items():
        c = make(tmp, stock)
        names = [g for g, _ in groups(c)]
        check(f"{name}: every group once, [server] first", names[0] == "server" and len(names) == len(set(names)), names)
        check(f"{name}: IPv4 only, once", key(c, "server", "use-ipv6") == ["no"] and key(c, "server", "use-ipv4") == ["yes"], c)
        check(f"{name}: no AAAA over IPv4", key(c, "publish", "publish-aaaa-on-ipv4") == ["no"], c)
        check(f"{name}: host name and D-Bus", key(c, "server", "host-name") == ["echo-dot-3-95269e"]
              and key(c, "server", "enable-dbus") == ["warn"], c)
        # every other line of stock's kept, in its group
        theirs = {(g, k, v) for g, kv in groups(stock) for k, v in kv if k not in ("use-ipv6", "enable-dbus")}
        ours = {(g, k, v) for g, kv in groups(c) for k, v in kv}
        check(f"{name}: stock's other keys kept where they were", theirs <= ours, theirs - ours)

    # an owner's hand edit (the issue's workaround), a D-Bus line, a last line without its newline
    c = make(tmp, STOCK.replace("use-ipv6=yes", "use-ipv6=no\nenable-dbus=yes")
             .replace("publish-workstation=no", "publish-aaaa-on-ipv4=yes\npublish-workstation=no") + "rlimit-stack=4194304")
    check("hand edits: one value each, ours", key(c, "server", "use-ipv6") == ["no"] and key(c, "server", "enable-dbus") == ["warn"]
          and key(c, "publish", "publish-aaaa-on-ipv4") == ["no"], c)
    check("a last line without a newline kept", key(c, "rlimits", "rlimit-stack") == ["4194304"], c)

    # main.sh as it is: avahi_start writes avahi_conf's output (no other writer of the file)
    start = text[text.index("avahi_start() {"):]
    start = start[:start.index("\n}\n")]
    check("avahi_start writes the file through avahi_conf",
          "avahi_conf $conf $node > /data/misc/avahi/avahi-daemon.conf" in start and start.count("avahi-daemon.conf") == 3, start)

print("avahi: %s" % ("all ok" if not fails else f"{fails} failed"))
sys.exit(1 if fails else 0)
