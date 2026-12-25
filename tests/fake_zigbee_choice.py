#!/usr/bin/env python3
"""Which network zigbeed's router joins (src/zigbee/nwk.c; issue #426), on the simulated medium (tests/zbair.py), all
at once, each router an Echo of its own.  Three coordinators open for joining: A, the strongest, and D, whose trust centers seal
the network key with a link key no joiner has (they let a device associate and the key never comes, as a network that
wants an install code), and B, the weakest, an ordinary one.
  R1 chose A, got no key, then chooses B: it joins B;
  R2 starts from the state such an Echo saved before the fix (A as its network, not joined, B chosen): it joins B;
  R3 chose none: A is tried first, then D, then B;
  R4 chooses B while it waits for A's key: A is given up at once.
A's status counts none of them as its devices (issue #389), B's all four,
and not one its host only gave an install code's key for, over a restart too.  ZIGBEED=<binary> tries another build."""
import asyncio, json, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zbair import Air

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("ZIGBEED", os.path.join(ROOT, "build", "zigbeed-host"))
A, B, D = 0xAAAA00000000000A, 0xBBBB00000000000B, 0xDDDD00000000000D
fails = 0


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: fails += 1


async def until(cond, secs):
    end = time.monotonic() + secs
    while time.monotonic() < end:
        if cond(): return True
        await asyncio.sleep(0.05)
    return bool(cond())


class Node:
    def __init__(self, air, tmp, name, role, eui, state=None):
        self.name, self.role, self.dir = name, role, os.path.join(tmp, name)
        os.makedirs(self.dir)
        self.rcp, self.ctl, self.logf = (os.path.join(tmp, f"{name}.{x}") for x in ("rcp", "ctl", "log"))
        if state: open(os.path.join(self.dir, "zb.state"), "w").write("zigbeed 1\n" + state)
        air.node(name, eui, sock=self.rcp); self.p = None

    def start(self):
        self.p = subprocess.Popen([BIN, "-r", self.role, "-R", self.rcp, "-d", self.dir, "-C", self.ctl, "-H", self.ctl + ".host"],
                                  stderr=open(self.logf, "a"), env=dict(os.environ, ZIGBEED_CLOCK_MS="30000"))

    def text(self): return open(self.logf).read() if os.path.exists(self.logf) else ""

    async def cmd(self, line):
        def ask():
            c = socket.socket(socket.AF_UNIX); c.settimeout(5); c.connect(self.ctl); c.sendall(line.encode() + b"\n")
            out = b""
            while (d := c.recv(4096)): out += d
            c.close(); return out.decode()
        return await asyncio.to_thread(ask)             # zigbeed may be waiting for its RCP: this loop


async def install_key(path, ieee, key):
    """the host gives a device's own link key ahead of its joining (deCONZ: write parameter 0x19); its status"""
    v = struct.pack("<Q", ieee) + key
    f = bytes([0x0B, 1, 0]) + struct.pack("<HHB", 5 + 3 + len(v), 1 + len(v), 0x19) + v
    f += struct.pack("<H", -sum(f) & 0xFFFF)
    r, w = await asyncio.open_unix_connection(path)
    w.write(b"\xc0" + f.replace(b"\xdb", b"\xdb\xdd").replace(b"\xc0", b"\xdb\xdc") + b"\xc0"); await w.drain()
    await r.readexactly(1)
    a = await asyncio.wait_for(r.readuntil(b"\xc0"), 5)
    w.close()
    return a[0], a[2]


def coordinator(epan, pan, channel, tclk):
    return (f"role 0\nieee {epan & 0xFFFF:016x}\nnwk 0000\npan {pan:04x}\nepan {epan:016x}\nchannel {channel}\nmask 03fff800\n"
            f"nwkkey {'%02x' % (pan & 0xFF) * 16}\nkeyseq 0\ntclk {tclk}\npredefined 1\nconnected 1\n")


async def main():
    tmp = tempfile.mkdtemp(prefix="zbc")
    logs = os.path.join(ROOT, "build", "test-logs"); os.makedirs(logs, exist_ok=True)
    air = Air(os.path.join(logs, "zigbee-choice.pcap"))
    a = Node(air, tmp, "A", "coordinator", 0xA, coordinator(A, 0x1A1A, 20, "5a" * 16))
    b = Node(air, tmp, "B", "coordinator", 0xB, coordinator(B, 0x1B1B, 15, b"ZigBeeAlliance09".hex()))
    stale = f"role 1\nnwk ffff\npan 1a1a\nepan {A:016x}\nchannel 20\nmask 03fff800\nconnected 0\njoined 0\nprefer {B:016x}\n"
    d = Node(air, tmp, "D", "coordinator", 0xD, coordinator(D, 0x1D1D, 25, "a5" * 16))
    rs = [Node(air, tmp, f"R{i}", "router", 0x100 + i, stale if i == 2 else None) for i in range(1, 5)]
    r1, r2, r3, r4 = rs
    for r in rs: air.link("A", r.name, 240); air.link("D", r.name, 210); air.link("B", r.name, 180)
    await air.start()
    joined = lambda r, e: f"joined the network {e:016x}" in r.text()
    try:
        a.start(); b.start(); d.start()
        await until(lambda: all("network up" in n.text() and os.path.exists(n.ctl) for n in (a, b, d)), 10)
        check([await n.cmd("permit 254") for n in (a, b, d)] == ["ok\n"] * 3, "three networks, A, D and B, open for joining")
        for r in rs: r.start()
        await until(lambda: all(os.path.exists(r.ctl) for r in rs), 10)
        for r in (r1, r4): await r.cmd(f"prefer {A:016x}")

        async def one():
            ok = await until(lambda: "the network key never came" in r1.text(), 30)
            check(ok and f"joining {A:016x}" in r1.text(), "R1 associated with A, which it chose: the key never came")
            s = json.loads(await a.cmd("status"))
            check(s["devices"] == 0 and s["joiners"] >= 1 if "joiners" in s else False, f"A counts it as joining, not as a device ({s['devices']}, {s.get('joiners')})")
            await r1.cmd(f"prefer {B:016x}")
            check(await until(lambda: joined(r1, B), 30), "then B chosen: it joins B (issue #426)")

        async def two():
            check(await until(lambda: joined(r2, B), 40), "R2, started from the state of an Echo stuck on A: it joins B, its choice")
            check(f"joining {A:016x}" not in r2.text(), "without asking A")

        async def three():
            check(await until(lambda: joined(r3, B), 60), "R3, any network: it joins B")
            t = r3.text()
            check(0 <= t.find(f"joining {A:016x}") < t.find(f"joining {D:016x}") < t.find(f"joining {B:016x}"), "after A and D, both stronger, gave it no key")

        async def four():
            ok = await until(lambda: "waiting for the network key" in r4.text(), 30)
            await r4.cmd(f"prefer {B:016x}")
            check(ok and f"joining {A:016x} given up for it" in r4.text() and "key never came" not in r4.text(), "R4 chose B while it waited for A's key: A given up at once")
            check(await until(lambda: joined(r4, B), 30), "and it joins B")

        await asyncio.gather(one(), two(), three(), four())
        await until(lambda: all("confirmed our link key" in r.text() for r in rs), 20)
        check(all("confirmed our link key" in r.text() for r in rs), "all four have a link key of their own, confirmed by B")
        s = json.loads(await b.cmd("status"))
        check(s["devices"] == 4 and s.get("joiners") == 0, f"B counts four devices, none still joining ({s['devices']}, {s.get('joiners')})")
        check(await install_key(b.ctl + ".host", 0x5E, bytes(range(16))) == (0x0B, 0), "B's host gives an install code's key for a device to come")
        s = json.loads(await b.cmd("status"))
        check(s["devices"] == 4, f"which is not counted before it joined ({s['devices']})")
        b.p.send_signal(signal.SIGTERM); b.p.wait(5); os.unlink(b.ctl); b.start()
        await until(lambda: os.path.exists(b.ctl) and b.text().count("network up") == 2, 10)
        s = json.loads(await b.cmd("status"))
        check(s["devices"] == 4 and "node 000000000000005e" in open(os.path.join(b.dir, "zb.state")).read(), f"nor after B's restart, which kept its key ({s['devices']})")
        check(not any(joined(r, A) or joined(r, D) for r in rs), "none ever took A for joined")
    finally:
        for n in (a, b, d, *rs):
            if n.p and n.p.poll() is None:
                n.p.send_signal(signal.SIGTERM)
                try: n.p.wait(5)
                except subprocess.TimeoutExpired: n.p.kill()
            if os.path.exists(n.logf): shutil.copy(n.logf, os.path.join(logs, f"zigbee-choice-{n.name}.log"))
        await air.stop()
        if fails:
            for n in (a, b, d, *rs): print(f"--- {n.name}:\n" + "".join(n.text().splitlines(True)[-30:]))
        shutil.rmtree(tmp, ignore_errors=True)
    print("FAILED" if fails else "all good")
    sys.exit(1 if fails else 0)


asyncio.run(main())
