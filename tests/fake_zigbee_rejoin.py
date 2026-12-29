#!/usr/bin/env python3
"""Sleepy devices that lost the network key and rejoin without it (a trust center rejoin: src/zigbee/nwk.c, mac.c), on
the simulated medium (tests/zbair.py).  The devices are scripted here, frame by frame, since zigbeed's own end device
only rejoins secured: an unsecured rejoin request, then polls, as a battery device sends them; it stays awake after a
poll only where the ack says a frame waits (the RCP's source match).  Each has to get the rejoin response first, at a
poll by the address it has, then the network key, at a poll by the address it was told, sealed with its link key:
  S1 a device of the network's, joining closed; it repeats its request, and still gets one of each;
  S2 one the coordinator knows by another address: told that one;
  S3 a stranger, joining open, whose address another device has: a new one, the key under the global link key;
  S4 through a router: the response from it, the key tunnelled by the trust center;
  S5 to S8 four at once;
  S9 an awake device told another address, which it sets only 40 ms after the response (the key goes again);
  T1 a sleepy child whose address someone without a key uses for rejoins in another device's name: still our child;
  T2 a device's rejoin while strangers' refused associations wait, and one in its own name: it gets both all the same;
  T3 rejoins past the places for them: no key without its response;
  S10 an awake device that never sets it: the last try goes by its EUI-64;
  T5 rejoins forged on and on in a sleepy child's name: its own frames reach it all the same;
  T6 one forged with another capability, the device's own frame behind it: its entry stays; T7 the same for another
     router's child that we hear broadcasting: not our child;
  T8 a device known as a router that rejoins as a sleepy one and announces itself: our child, by its announce;
  T9 a rejoin with frames more than half their time old waiting: the response still first; T10 another router's child's
     announce handed on by a router to us alone: not our child.
  T4 a rejoin with older frames waiting: the response and the key first.  ZIGBEED=<binary> tries another build."""
import asyncio, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.ciphers.aead import AESCCM
from zbair import Air

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("ZIGBEED", os.path.join(ROOT, "build", "zigbeed-host"))
PAN, CH, EPAN, C_IEEE, R_IEEE = 0x1C1C, 15, 0xCCCC00000000000C, 0xC, 0x102
NWK_KEY, GLOBAL = bytes([0x1C] * 16), b"ZigBeeAlliance09"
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


def mmo(m):
    bits = len(m) * 8
    m += b"\x80"; m += b"\0" * (-(len(m) + 2) % 16) + struct.pack(">H", bits)
    h = bytes(16)
    for i in range(0, len(m), 16):
        e = Cipher(algorithms.AES(h), modes.ECB()).encryptor()
        h = bytes(a ^ b for a, b in zip(e.update(m[i:i + 16]), m[i:i + 16]))
    return h


def keyed(key, x): return mmo(bytes(k ^ 0x5C for k in key) + mmo(bytes(k ^ 0x36 for k in key) + bytes([x])))


class Zigbeed:
    def __init__(self, air, tmp, name, role, eui, state=None):
        self.name, self.role, self.dir = name, role, os.path.join(tmp, name)
        os.makedirs(self.dir)
        self.rcp, self.ctl, self.logf = (os.path.join(tmp, f"{name}.{x}") for x in ("rcp", "ctl", "log"))
        if state: open(os.path.join(self.dir, "zb.state"), "w").write("zigbeed 1\n" + state)
        self.air = air.node(name, eui, sock=self.rcp); self.p = None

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


class Sleepy:
    """a battery device: what the air brings to its address, its own frames by hand"""
    def __init__(self, air, name, eui, was, parent, key=GLOBAL):
        self.air, self.name, self.eui, self.was, self.parent, self.key = air, name, eui, was, parent, key
        self.node = air.node(name, eui)
        self.node.enabled, self.node.channel, self.node.pan, self.node.short = True, CH, PAN, was
        self.node.rx = lambda psdu, lqi: psdu[3 + 2:3 + 4] != b"\xff\xff" and self.got.append(bytes(psdu))     # (no broadcasts)
        self.got, self.seq, self.fc = [], 0, 100

    def send(self, fcf, payload):
        self.seq = (self.seq + 1) & 0xFF
        psdu = struct.pack("<HBHHH", fcf, self.seq, PAN, self.parent_nwk() if fcf != 0x8841 else 0xFFFF, self.node.short) + payload + b"\0\0"
        waits = self.parent.air.ack_pending(psdu)       # what the ack of the parent's RCP says
        self.air.inject(self.name, psdu, CH)
        return waits

    def parent_nwk(self): return self.parent.air.short

    def rejoin(self, cap=0x80):
        self.send(0x8861, struct.pack("<HHHBBQ", 0x0009 | 1 << 12, self.parent_nwk(), self.node.short, 1, self.seq, self.eui) + bytes([6, cap]))

    async def poll(self):
        """a data request; (the ack's frame pending, the frame that came or None)"""
        self.got.clear()
        waits = self.send(0x8863, b"\x04")
        if waits: await until(lambda: self.got, 0.5)
        return waits, self.got[0] if self.got else None

    def parse(self, f):
        """("response", address told, more waits), ("key", the network key it opens to, more waits) or the frame's hex"""
        fcf = f[0] | f[1] << 8
        k = 3 + 2 + (2 if fcf >> 10 & 3 == 2 else 8) + 2; more = bool(fcf & 0x10)
        nf = f[k] | f[k + 1] << 8
        if nf >> 9 & 1: return ("secured", f.hex(), more)
        dst = f[k + 2] | f[k + 3] << 8
        k += 8 + (8 if nf & 0x0800 else 0) + (8 if nf & 0x1000 else 0)
        p = f[k:-2]
        if nf & 3 == 1 and p[0] == 0x07 and p[3] == 0: self.dst = dst; return ("response", p[1] | p[2] << 8, more)
        if nf & 3 == 0 and p[0] == 0x21 and p[2] == 0x30:
            fc, src = p[3:7], p[7:15]
            try: c = AESCCM(keyed(self.key, 0), tag_length=4).decrypt(src + fc + b"\x35", p[15:], p[:2] + b"\x35" + p[3:15])
            except Exception: return ("key", "does not open", more)
            return ("key", c[2:18] if c[:2] == b"\x05\x01" and c[19:27] == struct.pack("<Q", self.eui) else c.hex(), more)
        return ("other", f.hex(), more)

    def announce(self, cap, hop=None, of=None):
        """of: the address of the device announced, where a router (hop) sends it on"""
        self.prove(hop=hop, src=of, aps=b"\x08\x00\x13\x00\x00\x00\x00\x02\x01" + struct.pack("<HQB", of or self.node.short, self.eui, cap), dst=0xFFFD)

    def prove(self, broadcast=False, aps=b"\x00\x00\x13\x00\x00\x00\x00\x01", dst=None, hop=None, src=None):
        """a frame under the network key (any: what counts is that it holds); hop: who secured it, itself or a router"""
        self.fc += 1; hop = hop or self.eui
        h = struct.pack("<HHHBBQ", 0x0008 | 1 << 9 | 1 << 12, self.parent_nwk() if dst is None else dst, src or self.node.short, 1, self.seq, self.eui)
        aux = struct.pack("<IQ", self.fc, hop) + b"\0"
        self.send(0x8841 if broadcast else 0x8861, h + b"\x28" + aux + AESCCM(NWK_KEY, tag_length=4).encrypt(struct.pack("<QI", hop, self.fc) + b"\x2d", aps, h + b"\x2d" + aux))

    async def run(self, told, repeat=False):
        """the whole rejoin; told: the address it must be told (None: one other than its own)"""
        self.rejoin(); await asyncio.sleep(0.3)
        if repeat:
            await asyncio.sleep(2.2); self.rejoin(); await asyncio.sleep(0.3)     # (its repeats within 2 s count as one)
        seen = []; ok = True
        w, f = await self.poll()
        r = self.parse(f) if f else None; seen.append((w, r))
        if not (r and r[0] == "response" and (r[1] == told if told is not None else r[1] != self.was)): ok = False
        else: self.node.short = r[1]
        check(ok, f"{self.name}: its first poll, by {self.was:04x}, brings the rejoin response{'' if ok else f': {seen}'}")
        check(ok and self.dst == self.was, "  addressed at the NWK layer to the address it has")
        check(ok and r[2], "  with the frame pending bit: the key waits")
        for _ in range(20 if self.parent.role == "router" else 1):      # tunnelled: a moment later
            w, f = await self.poll()
            if f: break
            await asyncio.sleep(0.1)
        k = self.parse(f) if f else None
        check(w and k is not None and k[:2] == ("key", NWK_KEY), f"{self.name}: its next poll, by {self.node.short:04x}, the network key under its link key" + ("" if k and k[1] == NWK_KEY else f": {w} {k}"))
        w, f = await self.poll()
        check(not w and f is None, f"{self.name}: and nothing more waits" + (f": {w} {f and self.parse(f)}" if w or f else ""))
        self.prove()
        check(await until(lambda: f"{self.eui:016x} proved the key after its rejoin: our child" in self.parent.text(), 2), f"{self.name}: a frame under the key: {self.parent.name}'s child")


def node_line(ieee, nwk, key, timeout=256, cap=0x80): return f"node {ieee:016x} {nwk:04x} {cap:02x} {15 if cap == 0x80 else 14} {key.hex()} {timeout} 0000 0 0\n"      # a child, its own link key, verified


async def haste(s, told, sets=True):
    """an awake device: the frames come by themselves; it filters by its old short address until 40 ms after the response"""
    got = []
    def rx(psdu, lqi):
        if psdu[5:7] == b"\xff\xff": return
        got.append(s.parse(bytes(psdu)))
        if got[-1][0] == "response" and sets: asyncio.get_running_loop().call_later(0.04, lambda: setattr(s.node, "short", got[0][1]))
    s.node.rx = rx
    s.rejoin(0x8E)
    ok = await until(lambda: any(g[0] == "key" for g in got), 2)
    check(ok and [g[:2] for g in got] == [("response", told), ("key", NWK_KEY)], f"{s.name}: awake, {'slow to take' if sets else 'never takes'} its new address: the response, then the key ({[g[0] for g in got]})")


async def kinds(s, n):
    """what n polls bring"""
    out = []
    for _ in range(n):
        _, f = await s.poll()
        out.append(s.parse(f)[0] if f else None)
    return out


def associate(air, name, eui, seq):
    air.inject(name, struct.pack("<HBHHHQ", 0xC823, seq, PAN, 0, 0xFFFF, eui) + b"\x01\x80\0\0", CH)


async def spoofed(c, v, a):
    """V polls every 2.4 s, its timeout 1 s (and 30 s of grace); A's rejoins come from V's address all the while"""
    end = time.monotonic() + 52
    a.node.enabled = False
    while time.monotonic() < end:
        a.rejoin(); await asyncio.sleep(0.4)
        await v.poll()
        await asyncio.sleep(2)
    check("no longer our child" not in c.text(), "T1: polling, it stays our child")


async def slow_poller(c, s, old):
    """S polls every 3 s, a rejoin forged in its name before each poll, frames of its own (a new network key's) waiting;
    nearly alone at its coordinator: a rotation's frames for a dozen children that never poll fill the queue's 32 places"""
    ok = (await c.cmd("rotate")).strip() == "ok"
    async def rejoins():
        await asyncio.sleep(5); old.rejoin(); await asyncio.sleep(0.2)
        return await kinds(old, 4)
    t9 = asyncio.create_task(rejoins()); g = []
    for _ in range(2):
        await asyncio.sleep(2.8); s.rejoin(); await asyncio.sleep(0.2); g += await kinds(s, 1)
    check(ok and g == ["response", "secured"], f"T5: the same, polling every 3 s only: its own at the second poll ({g})")
    g = await t9
    check(g[0] == "response" and "key" in g and g.count("secured") == 2, f"T9: a rejoin, its own frames waiting for 4.6 s: the response first, the key and they too ({g})")


async def main():
    tmp = tempfile.mkdtemp(prefix="zbj")
    logs = os.path.join(ROOT, "build", "test-logs"); os.makedirs(logs, exist_ok=True)
    air = Air(os.path.join(logs, "zigbee-rejoin.pcap"))
    keys = {i: bytes([0x40 + i] * 16) for i in range(1, 20)}
    head = (f"role 0\nieee {C_IEEE:016x}\nnwk 0000\npan {PAN:04x}\nepan {EPAN:016x}\nchannel {CH}\nmask 03fff800\nnwkkey {NWK_KEY.hex()}\nkeyseq 0\n"
             f"tclk {GLOBAL.hex()}\npredefined 1\nconnected 1\n")
    state = (head + node_line(0x201, 0x2001, keys[1]) + node_line(0x202, 0x2002, keys[2]) + node_line(0x2FF, 0x2003, keys[8])
             + "".join(node_line(0x200 + i, 0x2000 + i, keys[i]) for i in (5, 6, 7, 8, 11, 12, 13, 14, 15, 17))
             + node_line(0x209, 0x2009, keys[9], cap=0x8E) + node_line(0x210, 0x2010, keys[16], cap=0x8E) + node_line(0x213, 0x2013, keys[19], cap=0x8E)
             + node_line(0x212, 0x2012, keys[18]).replace(" 80 15 ", " 80 14 "))
    c = Zigbeed(air, tmp, "C", "coordinator", C_IEEE, state); r = Zigbeed(air, tmp, "R", "router", R_IEEE)
    s1 = Sleepy(air, "S1", 0x201, 0x2001, c, keys[1])
    s2 = Sleepy(air, "S2", 0x202, 0x3002, c, keys[2])
    s3 = Sleepy(air, "S3", 0x203, 0x2003, c)
    s4 = Sleepy(air, "S4", 0x204, 0x2004, r)
    four = [Sleepy(air, f"S{i}", 0x200 + i, 0x2000 + i, c, keys[i]) for i in (5, 6, 7, 8)]
    s9 = Sleepy(air, "S9", 0x209, 0x3009, c, keys[9])
    air2 = Air(); c2 = Zigbeed(air2, tmp, "C2", "coordinator", C_IEEE, state + node_line(0x20A, 0x200A, keys[10], timeout=1))     # T1's, apart
    v = Sleepy(air2, "V", 0x20A, 0x200A, c2, keys[10]); a = Sleepy(air2, "A", 0x20B, 0x200A, c2, keys[11])
    air2.link("C2", "V"); air2.link("C2", "A")
    air3 = Air(); c3 = Zigbeed(air3, tmp, "C3", "coordinator", C_IEEE, head + node_line(0x20C, 0x200C, keys[12]) + node_line(0x20D, 0x200D, keys[13]))      # the slow poller's
    slow = Sleepy(air3, "slow", 0x20C, 0x200C, c3, keys[12]); air3.link("C3", "slow", 220)
    old = Sleepy(air3, "old", 0x20D, 0x200D, c3, keys[13]); air3.link("C3", "old", 220)
    late = [Sleepy(air, f"T{i}", 0x200 + i, 0x2000 + i, c, keys[i]) for i in (12, 13, 14, 15)]
    s10 = Sleepy(air, "S10", 0x210, 0x3010, c, keys[16])
    t6 = Sleepy(air, "T6", 0x211, 0x2011, c, keys[17]); t7 = Sleepy(air, "T7", 0x212, 0x2012, c, keys[18]); t8 = Sleepy(air, "T8", 0x213, 0x2013, c, keys[19])
    router = Sleepy(air, "T10", 0x212, 0x2012, c, keys[18])     # another router, sending on T7's device's announce
    router.fc = 200; router.seq = 100
    x = air.node("X", 0xDEAD)                                   # a stranger
    for n in ("S9", "S10", "T6", "T7", "T8", "T10", "X", *(s.name for s in late)): air.link("C", n, 220)
    air.link("C", "R", 230); air.link("R", "S4", 220)
    for s in (s1, s2, s3, *four): air.link("C", s.name, 220)
    await air.start(); await air2.start(); await air3.start()
    try:
        c.start(); c2.start(); c3.start()
        check(await until(lambda: all("network up" in n.text() and os.path.exists(n.ctl) for n in (c, c2, c3)), 10), "the coordinator up, joining closed")
        t1 = asyncio.create_task(spoofed(c2, v, a)); t5 = asyncio.create_task(slow_poller(c3, slow, old))
        await s1.run(0x2001, repeat=True)
        await s2.run(0x2002)
        await asyncio.gather(haste(s9, 0x2009), haste(s10, 0x2010, sets=False))
        t6.rejoin(0x8E); await asyncio.sleep(0.4); t6.prove()
        t7.rejoin(); await asyncio.sleep(0.4); await kinds(t7, 2); t7.prove(broadcast=True); router.node.short = 0x3333; router.announce(0x80, hop=0x3333, of=0x2012)
        t8.rejoin(); await asyncio.sleep(0.4); await kinds(t8, 2); t8.announce(0x80)
        await asyncio.sleep(2.5)                                # saved by then
        st = open(os.path.join(c.dir, "zb.state")).read()
        check("node 0000000000000211 2011 80 15 " in st, "T6: a rejoin in its name as a router, then a frame of its own: still our sleepy child")
        check("node 0000000000000212 2012 80 14 " in st, "T7, T10: another router's child heard broadcasting after one, its announce handed on by a router: not ours")
        check("node 0000000000000213 2013 80 15 " in st, "T8: known as a router, back as a sleepy device: our child by its announce")
        await asyncio.gather(*(s.run(s.was) for s in four))
        t = late[0]
        for i in range(6): associate(air, "X", 0x9900 + i, i)
        t.rejoin(); await asyncio.sleep(0.2)
        associate(air, "X", t.eui, 9); await asyncio.sleep(0.2)
        g = await kinds(t, 2)
        check(g == ["response", "key"], f"T2: refused associations waiting, one in its own name: the response, then the key ({g})")
        await asyncio.sleep(8)                                  # what waits is gone
        full = [*late, four[0]]
        for s in full: s.rejoin()
        await asyncio.sleep(0.3)
        for s in full: s.g = await kinds(s, 2)
        check(sorted(map(str, (s.g for s in full))) == [str(["response", "key"])] * 4 + [str([None, None])], f"T3: five rejoins, four places: four get both, one neither ({[s.g for s in full]})")
        await asyncio.sleep(8)
        await c.cmd("permit 254")
        await s3.run(None)
        r.start()
        ok = await until(lambda: "confirmed our link key" in r.text(), 30)
        await c.cmd("permit 254"); await r.cmd("permit 254"); await asyncio.sleep(0.5)
        check(ok, "a router joined, joining open")
        await s4.run(0x2004)
        await t1
        await c.cmd("rotate"); await asyncio.sleep(0.5)
        g0 = late[1]; g0.rejoin(); await asyncio.sleep(0.3)
        g = await kinds(g0, 3)
        check(g == ["response", "key", "secured"], f"T4: a new network key's frames waiting from before: the response and the key go first ({g})")
        g0 = late[2]; g = []
        for _ in range(4):
            g0.rejoin(); await asyncio.sleep(0.2); g += await kinds(g0, 1); await asyncio.sleep(1.9)
        check("secured" in g, f"T5: a rejoin forged in its name before each poll: its own frames come through ({g})")
        await t5
    finally:
        for n in (c, c2, c3, r):
            if n.p and n.p.poll() is None:
                n.p.send_signal(signal.SIGTERM)
                try: n.p.wait(5)
                except subprocess.TimeoutExpired: n.p.kill()
            if os.path.exists(n.logf): shutil.copy(n.logf, os.path.join(logs, f"zigbee-rejoin-{n.name}.log"))
        await air.stop(); await air2.stop(); await air3.stop()
        if fails:
            for n in (c, c2, c3, r): print(f"--- {n.name}:\n" + "".join(n.text().splitlines(True)[-40:]))
        shutil.rmtree(tmp, ignore_errors=True)
    print("FAILED" if fails else "all good")
    sys.exit(1 if fails else 0)


asyncio.run(main())
