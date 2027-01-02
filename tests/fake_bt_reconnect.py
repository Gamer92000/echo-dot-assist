#!/usr/bin/env python3
"""Reconnecting (a2dp.c "reconnecting", issue #324), end to end: build/hassmic-host with its Bluetooth on a controller
played here on a pseudo terminal (HASSMIC_BT_DEV, as tests/fake_hfp.py), which answers the Echo's pages for the devices
that are "in range".  Behind it a phone (a hands-free gateway as Android's: SDP with its Hands-Free Audio Gateway record
on RFCOMM channel 3, the gateway's side of RFCOMM as the responder and of the AT exchange) and an Android TV box.
The times are the Echo's divided by HASSMIC_RECONNECT_SCALE.

  - at start: the phone (wanted in state/bt_sources) paged before the box; the box away, paged again later and later;
    the phone's link authenticated and encrypted by the Echo, AVDTP's signalling channel and SDP opened by it, the
    gateway's channel read (an answer in two parts: continuation), RFCOMM opened as the initiator (C/R 1 on its SABM),
    PN with credit based flow control, the DLC on channel 3, the service level connection;
  - the phone configures no stream (as iOS): the Echo does, SBC (discover, capabilities, set configuration, open, its
    media channel);
  - the box back in range: paged, called back; it configures its stream itself (Android): the Echo's endpoint, not
    the Echo's configuring;
  - the phone lost (supervision timeout 0x08): paged again within a moment;
  - a restart: both paged again (state/bt_sources);
  - the phone's user disconnects (0x13), the box closes its profiles and then goes out of range: neither paged again,
    state/bt_sources says so;
  - Home Assistant's "Disconnect phones" (a2dp_leave): phone and box disconnected, still paired, neither paged again,
    also a box whose page is out just then, and one whose answer to the Echo's AVDTP request comes after the press;
  - the box alone: it configures its stream itself and the Echo leaves that to it; lost again and again within a
    second, each call back later (no tight loop), lost after holding: called back at once;
  - the phone opens AVDTP while the Echo's request waits (the phone's channel wins, the Echo closes its own once
    answered); its gateway refuses the hands-free DLC (DM): said, RFCOMM's channel closed;
  - a wake word cancels a page (no failure; one that had just ended by itself is); the speaker paged again after a page
    whose end came with its status, and left the time to secure a link it made itself;
  - the setting off: nothing paged; a device that forgot its key (0x06): forgotten here too."""
import asyncio, os, queue, shutil, signal, struct, subprocess, sys, tempfile, threading, time
os.environ.setdefault("HASSMIC_LOG_TOPICS", "all")     # every topic of the log and its words: tests read the detail (logread.h)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from aioesphomeapi import APIClient
from fake_hfp import Phone, check, wait, fcs
from webclient import wait_port

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT, WEB = 17095, 17096
PHONE = bytes.fromhex("a1b2c3d4e5f6")[::-1]          # as the air has it (least significant octet first)
BOX = bytes.fromhex("0a0b0c0d0e0f")[::-1]
PHONE_COD = bytes([0x0c, 0x02, 0x5a])                # smartphone
BOX_COD = bytes([0x24, 0x04, 0x24])                  # audio/video, set-top box
SCALE = 10
SNK_INT_S = 12 / SCALE                               # a2dp.c SNK_INT_MS, SRC_STABLE_MS, scaled
STABLE_S = 60 / SCALE
AG_CHANNEL = 3


class Chip(Phone):
    """the controller: answers Create Connection for the devices in range, authentication and encryption for those
    linked, Disconnect from the host"""
    def __init__(self):
        self.devlist = []
        super().__init__(addr=bytes(6), handle=0x0fff, name="chip")
        self.pages = []                                                          # (address, time)
        self.page_hold = None                                                    # an Event: a page is out until it is set
        self.at_once = False                                                     # a page nobody answers ends in one write with its status
        self.held = False; self.cancel = None                                    # pages stay out until cancelled; what a cancel is
                                                                                 # answered with: (its status, the page's)
        self.crossed = None                                                      # a device whose own connection comes up as it is paged
        self.reject = {}                                                         # device addr -> pages still answered 0x0d (limited resources)
        self.auths = []                                                          # (handle, time) of the Echo's authentication requests

    def command(self, op, par):
        status = lambda st: bytes([4, 0x0f, 4]) + struct.pack("<BBH", st, 1, op)
        done = lambda st, a, h=0: bytes([4, 0x03, 11, st]) + struct.pack("<H", h) + a + bytes([1, 0])
        if op == 0x0411: self.auths.append((struct.unpack("<H", par[:2])[0], time.time()))
        if op == 0x0405 and self.held:
            self.pages.append((par[:6], time.time())); self.send(status(0)); return
        if op == 0x0408 and self.cancel:                                         # the cancel's answer and the page's end at once
            mine, pages = self.cancel; self.cancel = None
            end, ans = done(pages, par[:6]), bytes([4, 0x0e, 10]) + struct.pack("<BHB", 1, op, mine) + par[:6]
            self.send(end + ans if mine else ans + end); return
        if op == 0x0405 and self.crossed and self.crossed.addr == par[:6]:
            d, self.crossed = self.crossed, None; self.pages.append((d.addr, time.time())); d.linked = True
            self.send(bytes([4, 0x04, 10]) + d.addr + d.cod + bytes([1]) + done(0, d.addr, d.handle) + status(0x0b)); return
        if op == 0x0405 and self.at_once and not any(d.addr == par[:6] and d.present for d in self.devlist):
            # hassmic reads both at once, as when its thread had no processor for a moment (seen under load: the page's
            # end was missed, and the next one waited for PAGE_MS)
            self.pages.append((par[:6], time.time())); self.cmds.put((op, par))
            self.send(status(0) + done(0x04, par[:6]))
            return
        if op == 0x0411 or op == 0x0413:                                         # (status first, as Phone does it)
            super().command(op, par)
            h = struct.unpack("<H", par[:2])[0]; d = self.devs.get(h)
            if not d: return
            if op == 0x0411: self.event(0x06, bytes([d.auth_status]) + struct.pack("<H", h))
            else: self.event(0x08, bytes([0]) + struct.pack("<H", h) + bytes([1]))
            return
        super().command(op, par)
        if op == 0x0405:
            d = next((x for x in self.devlist if x.addr == par[:6]), None)
            self.pages.append((par[:6], time.time()))
            def complete():
                time.sleep(0.05)
                if self.page_hold: self.page_hold.wait(15)
                if self.reject.get(par[:6], 0) > 0:                              # the device answers, not ready yet
                    self.reject[par[:6]] -= 1
                    self.event(0x03, bytes([0x0d]) + struct.pack("<H", 0) + par[:6] + bytes([1, 0]))
                elif d and d.present and not d.linked:
                    d.linked = True
                    self.event(0x03, bytes([0]) + struct.pack("<H", d.handle) + d.addr + bytes([1, 0]))
                else: self.event(0x03, bytes([0x04]) + struct.pack("<H", 0) + par[:6] + bytes([1, 0]))   # page timeout
            threading.Thread(target=complete, daemon=True).start()
        elif op == 0x0406:
            h = struct.unpack("<H", par[:2])[0]; d = self.devs.get(h)
            if d and d.late:                                                     # its answer first, then the link's end
                def end(p=d.late):
                    d.av_late = False; d.sig_in(p); time.sleep(0.3); d.drop(0x16)
                threading.Thread(target=end, daemon=True).start()
            elif d: d.drop(0x16)


class Dev(Phone):
    """a paired source behind the chip.  ROLE: "android" configures its stream itself once the Echo opened AVDTP's
    signalling channel; "quiet" waits to be configured.  GATEWAY: a hands-free audio gateway (SDP, RFCOMM, AT).
    COLLIDE: it opens AVDTP's signalling channel itself while the Echo's request for one waits for its answer.
    RF_REFUSE: its gateway refuses the hands-free DLC (DM).
    AV_LATE: it answers the Echo's AVDTP request only once the Echo ends the link"""
    def __init__(self, chip, addr, handle, cod, name, role, gateway):
        super().__init__(ctl=chip, addr=addr, handle=handle, cod=cod, name=name)
        chip.devlist.append(self)
        self.role, self.gateway = role, gateway
        self.present = self.linked = False; self.auth_status = 0; self.collide = self.rf_refuse = self.av_late = False
        self.ev = queue.Queue(); self.reset()

    def reset(self):
        self.ch = {}; self.frames = []; self.at_lines = []; self.av_set = []; self.configured_by_echo = False; self.slc_done = False; self.rf_cid = None
        self.sig = queue.Queue(); self.opens = []; self.closes = []; self.collided = False; self.own_av = None; self.late = None

    def drop(self, reason):
        if not self.linked: return
        self.linked = False
        self.event(0x05, bytes([0]) + struct.pack("<H", self.handle) + bytes([reason]))
        self.reset()

    # ------------------------------------------------ L2CAP, both ways
    def l2(self, cid, pdu):
        if cid == 1: self.sig_in(pdu); return
        c = self.ch.get(cid)
        if c: self.on_data(cid, c, pdu)

    def sig_in(self, p):
        while len(p) >= 4:
            code, ident, ln = p[0], p[1], p[2] | p[3] << 8
            d, p = p[4:4 + ln], p[4 + ln:]
            if code == 0x02:                                                     # the Echo opens a channel
                if self.av_late and d[:2] == b"\x19\x00": self.late = bytes([code, ident]) + struct.pack("<H", ln) + d; continue
                psm, scid = struct.unpack("<HH", d[:4]); our = self.next_cid; self.next_cid += 1
                self.ch[our] = dict(psm=psm, dcid=scid, q=queue.Queue())
                self.opens.append((psm, our))
                if psm == 0x19 and self.collide and not self.collided:
                    self.collided = True                                         # ours first, then its answer
                    threading.Thread(target=self.collision, args=(ident, our, scid), daemon=True).start()
                    continue
                self.acl(1, bytes([0x03, ident]) + struct.pack("<HHHHH", 8, our, scid, 0, 0))
                self.sig_cmd(0x04, struct.pack("<HH", scid, 0))
                self.ev.put(("open", psm, our))
                if psm == 0x19 and self.role == "android" and sum(1 for c in self.ch.values() if c["psm"] == 0x19) == 1:
                    threading.Thread(target=self.android_config, args=(our,), daemon=True).start()
                if psm == 3: self.rf_cid = our
            elif code == 0x04:                                                   # its configuration: taken
                dcid = struct.unpack("<H", d[:2])[0]; c = self.ch.get(dcid)
                self.acl(1, bytes([0x05, ident]) + struct.pack("<HHHH", 6, c["dcid"] if c else 0, 0, 0))
            elif code == 0x06:                                                   # it closes one
                dcid, scid = struct.unpack("<HH", d[:4])
                self.acl(1, bytes([0x07, ident]) + struct.pack("<HHH", 4, dcid, scid))
                c = self.ch.pop(dcid, None)
                self.closes.append((c["psm"] if c else None, dcid))
                self.ev.put(("closed", c["psm"] if c else None, dcid))
            else:
                if code == 0x03:                                                 # to ours: its CID, at once
                    dcid, scid = struct.unpack("<HH", d[:4])
                    if scid in self.ch: self.ch[scid]["dcid"] = dcid
                self.sig.put(bytes([code, ident]) + struct.pack("<H", ln) + d)

    def collision(self, ident, our, scid):
        self.own_av = self.open_chan(0x19)
        self.acl(1, bytes([0x03, ident]) + struct.pack("<HHHHH", 8, our, scid, 0, 0))     # the Echo's, answered late
        self.sig_cmd(0x04, struct.pack("<HH", scid, 0))

    def open_chan(self, psm):
        cid = self.next_cid; self.next_cid += 1; self.ch[cid] = dict(psm=psm, dcid=None, q=queue.Queue())
        self.sig_cmd(0x02, struct.pack("<HH", psm, cid))
        r = self.sig_get(0x03)
        while r and struct.unpack("<HHHH", r[4:12])[2] == 1: r = self.sig_get(0x03)
        if not r or struct.unpack("<HHHH", r[4:12])[2]: return None
        self.sig_cmd(0x04, struct.pack("<HH", self.ch[cid]["dcid"], 0)); self.sig_get(0x05)
        return cid

    def put(self, cid, pdu):
        c = self.ch.get(cid)                                                     # (gone with a link dropped meanwhile)
        if c: self.acl(c["dcid"], pdu)

    def close_chan(self, cid):
        c = self.ch.pop(cid)
        self.sig_cmd(0x06, struct.pack("<HH", c["dcid"], cid)); self.sig_get(0x07)

    def on_data(self, cid, c, p):
        if c["psm"] == 1: self.sdp(cid, p)
        elif c["psm"] == 0x19: self.avdtp(cid, p)
        elif c["psm"] == 3: self.rfcomm(cid, p)

    # ------------------------------------------------ SDP: the Hands-Free Audio Gateway record, in two parts
    def sdp(self, cid, p):
        if p[0] != 0x06: return
        if bytes([0x19, 0x11, 0x1f]) not in p or not self.gateway:
            body = bytes([0x35, 0])
        else:
            pdl = bytes([0x35, 0x0c, 0x35, 0x03, 0x19, 0x01, 0x00, 0x35, 0x05, 0x19, 0x00, 0x03, 0x08, AG_CHANNEL])
            rec = bytes([0x09, 0x00, 0x04]) + pdl
            body = bytes([0x35, len(rec) + 2, 0x35, len(rec)]) + rec
        i = 5 + 2 + p[6] + 2                                                      # pattern, the most it takes
        i += 2 + p[i + 1]                                                         # the attributes
        off = p[i + 1] if p[i] else 0                                             # continuation: ours, an offset
        part = body[off:off + 10] if self.gateway else body
        more = off + len(part) < len(body)
        r = bytes([0x07, p[1], p[2]]) + struct.pack(">H", 2 + len(part) + (2 if more else 1)) + struct.pack(">H", len(part)) + part
        r += bytes([1, off + len(part)]) if more else bytes([0])
        self.put(cid, r)

    # ------------------------------------------------ AVDTP
    def avdtp(self, cid, p):
        if sum(1 for k, c in self.ch.items() if c["psm"] == 0x19 and k < cid): return     # the media channel
        label, msg, sig = p[0] >> 4, p[0] & 3, p[1] & 0x3f
        if msg != 0: self.ch[cid]["q"].put(p); return                           # answers to ours
        ok = lambda d=b"": self.put(cid, bytes([label << 4 | 2, sig]) + d)
        if sig == 1: ok(bytes([1 << 2, 0x00]))                                   # discover: seid 1, audio source
        elif sig == 2: ok(bytes([1, 0, 7, 6, 0x00, 0x00, 0xff, 0xff, 2, 53]))  # capabilities: SBC, all of it
        elif sig == 3: self.av_set.append(p[2:]); self.configured_by_echo = True; ok()
        else: ok()

    def av_cmd(self, cid, sig, d=b"", label=[0]):
        label[0] = (label[0] + 1) & 15
        self.put(cid, bytes([label[0] << 4, sig]) + d)
        try: return self.ch[cid]["q"].get(timeout=3)
        except (queue.Empty, KeyError): return None

    def android_config(self, cid):
        time.sleep(0.3)
        r = self.av_cmd(cid, 1)
        if not r or r[0] & 3 != 2: self.ev.put(("android", "discover", r)); return
        seps = [(r[i] >> 2, r[i] & 2, r[i + 1]) for i in range(2, len(r) - 1, 2)]
        free = [s for s in seps if not s[1] and s[2] & 8]
        if not free: self.ev.put(("android", "in use", r)); return
        seid = free[0][0]
        r = self.av_cmd(cid, 2, bytes([seid << 2]))
        r = self.av_cmd(cid, 3, bytes([seid << 2, 1 << 2, 1, 0, 7, 6, 0x00, 0x00, 0x21, 0x15, 2, 53]))
        if not r or r[0] & 3 != 2: self.ev.put(("android", "set conf", r)); return
        r = self.av_cmd(cid, 6, bytes([seid << 2]))
        mc = self.open_chan(0x19)
        self.ev.put(("android", "configured", mc))

    # ------------------------------------------------ RFCOMM, the gateway as responder
    def rf(self, dlci, cr, ctrl, info=b"", credits=None):
        h = bytes([dlci << 2 | cr << 1 | 1, ctrl | (0x10 if credits is not None else 0)])
        ln = bytes([len(info) << 1 | 1]) if len(info) < 128 else bytes([(len(info) & 0x7f) << 1, len(info) >> 7])
        body = h + ln + (bytes([credits]) if credits is not None else b"") + info
        self.put(self.rf_cid, body + bytes([fcs(h if ctrl & 0xef == 0xef else h + ln)]))

    def rfcomm(self, cid, p):
        dlci, cr, ctrl = p[0] >> 2, p[0] >> 1 & 1, p[1] & 0xef
        ln, h = (p[2] >> 1, 3) if p[2] & 1 else (p[2] >> 1 | p[3] << 7, 4)
        cred = p[h] if ctrl == 0xef and p[1] & 0x10 and dlci else None
        info = p[h + (cred is not None):h + (cred is not None) + ln]
        self.frames.append((dlci, cr, ctrl, info))
        if ctrl == 0x2f and dlci and self.rf_refuse: self.rf(dlci, 1, 0x0f | 0x10)  # the DLC refused: DM
        elif ctrl in (0x2f, 0x43): self.rf(dlci, 1, 0x63 | 0x10)                 # SABM, DISC: UA (a response: C/R 1)
        elif ctrl == 0xef and dlci == 0 and info:
            t, cmd = info[0] >> 2, info[0] >> 1 & 1
            v = info[2:2 + (info[1] >> 1)]
            if cmd and t == 0x20:                                                # PN: credit flow taken, 7 credits
                self.rf(0, 0, 0xef, bytes([0x81, 0x11, v[0], 0xe0, v[2], 0, v[4], v[5], 0, 7]))
            elif cmd and t == 0x38:                                              # MSC: answered, then ours
                self.rf(0, 0, 0xef, bytes([0xe1]) + info[1:])
                self.rf(0, 0, 0xef, bytes([0xe3, 0x05, v[0], 0x8d]))
        elif ctrl == 0xef and dlci and info:
            for line in info.decode(errors="replace").replace("\n", "\r").split("\r"):
                if line: self.at_in(dlci, line)
            self.rf(dlci, 0, 0xef, credits=1)

    def at_in(self, dlci, line):
        self.at_lines.append(line)
        say = lambda *ls: self.rf(dlci, 0, 0xef, "".join(f"\r\n{l}\r\n" for l in ls).encode())
        if line.startswith("AT+BRSF="): say(f"+BRSF: {871 & ~0x200}", "OK")
        elif line == "AT+CIND=?": say('+CIND: ("call",(0,1)),("callsetup",(0-3)),("service",(0-1)),("signal",(0-5)),("roam",(0,1)),("battchg",(0-5)),("callheld",(0-2))', "OK")
        elif line == "AT+CIND?": say("+CIND: 0,0,1,4,0,5,0", "OK")
        elif line == "AT+CHLD=?": say("+CHLD: (0,1,1x,2,2x,3,4)", "OK")
        else:
            say("OK")
            if line == "AT+NREC=0": self.slc_done = True


def sources(state):
    p = os.path.join(state, "bt_sources")
    return {l.split()[0]: l.split()[1:] for l in open(p)} if os.path.exists(p) else {}


def echo(state, config, extra=None, arb=0):
    with open(os.path.join(state, "config"), "w") as f: f.write(config)
    chip = Chip()
    phone = Dev(chip, PHONE, 0x0010, PHONE_COD, "Pixel Test", "quiet", True)
    box = Dev(chip, BOX, 0x0011, BOX_COD, "Mi Box", "android", False)
    echo.n += 1; log = os.path.join(state, f"log.{echo.n}")
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(state, "play.raw"),
               HASSMIC_MDNS_FILE=os.path.join(state, "none"), HASSMIC_MODELS=os.path.join(state, "models"),
               HASSMIC_ADB_OPEN=os.path.join(state, "adb-open"), HASSMIC_BT_DEV=chip.path, HASSMIC_SCO="hci",
               HASSMIC_RECONNECT_SCALE=str(SCALE), **(extra or {}))
    proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", str(PORT), "-n", "Echo Back", "-L", "-z", "0", "-o", "0",
                             "-a", str(arb), "-W", str(WEB)], env=env, stderr=open(log, "w"))
    return proc, chip, phone, box, log
echo.n = 0


def pages_of(chip, dev, since=0): return [t for a, t in list(chip.pages) if a == dev.addr and t >= since]
def text(log): return open(log, errors="replace").read()


def press(oid):
    """Home Assistant presses one of the Echo's buttons"""
    async def go():
        cli = APIClient("127.0.0.1", PORT, None); await asyncio.wait_for(cli.connect(login=True), 5)
        key = next(e.key for e in (await cli.list_entities_services())[0] if e.object_id == oid)
        cli.button_command(key); await cli.device_info(); await cli.disconnect()
    asyncio.run(go())


class Listener:
    """Home Assistant with its voice assistant subscribed: without one a wake word starts no round, and cancels no page"""
    def __init__(self):
        self.loop = asyncio.new_event_loop(); threading.Thread(target=self.loop.run_forever, daemon=True).start()
        self.cli = self.run(self.up())

    def run(self, c): return asyncio.run_coroutine_threadsafe(c, self.loop).result(10)

    async def up(self):
        cli = APIClient("127.0.0.1", PORT, None); await asyncio.wait_for(cli.connect(login=True), 5)
        async def start(*a): return 0
        async def stop(*a): pass
        async def audio(*a, **k): pass
        cli.subscribe_voice_assistant(handle_start=start, handle_stop=stop, handle_audio=audio)
        await cli.device_info(); return cli

    def close(self): self.run(self.cli.disconnect()); self.loop.call_soon_threadsafe(self.loop.stop)


def ev_wait(dev, kind, what=None, secs=5):
    end = time.time() + secs
    while time.time() < end:
        try: e = dev.ev.get(timeout=max(0.01, end - time.time()))
        except queue.Empty: break
        if e[0] == kind and (what is None or e[1] == what): return e
    return None


def stop(proc):
    proc.send_signal(signal.SIGTERM)
    try: proc.wait(5)
    except subprocess.TimeoutExpired: proc.kill(); proc.wait()


def main():
    tmp = tempfile.mkdtemp(); state = os.path.join(tmp, "state"); os.makedirs(state)
    with open(os.path.join(state, "bt_keys"), "w") as f:
        for a in (PHONE, BOX): f.write(a[::-1].hex() + " 4 " + "11" * 16 + "\n")
    with open(os.path.join(state, "bt_sources"), "w") as f:                    # the box the most recent, the phone too
        f.write(f"{BOX[::-1].hex()} 240424 1 1 0\n{PHONE[::-1].hex()} 5a020c 1 1 1\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n")
    phone.present = True; chip.at_once = True
    try:
        # at start: the phone first, though the box is the more recent
        check(wait(lambda: pages_of(chip, phone) and pages_of(chip, box), 5), "at start: both paged")
        check(pages_of(chip, phone) and pages_of(chip, box) and pages_of(chip, phone)[0] < pages_of(chip, box)[0], "a phone before other sources")
        check(chip.expect_cmd(0x0411, 3) is not None, "the call back authenticated by the Echo")
        check(wait(lambda: ("open", 0x19) in [(e[0], e[1]) for e in list(phone.ev.queue)], 3), "AVDTP's signalling channel opened by the Echo")
        check(wait(lambda: "hands-free gateway on RFCOMM channel 3" in text(log), 3), "SDP: the gateway's channel read (an answer in two parts)")
        check(wait(lambda: phone.slc_done, 5), f"RFCOMM as the initiator up to the service level connection ({phone.at_lines})")
        sabm0 = next((f for f in phone.frames if f[0] == 0 and f[2] == 0x2f), None)
        check(sabm0 is not None and sabm0[1] == 1, f"the Echo's SABM on DLCI 0 a command of the initiator: C/R 1 ({sabm0})")
        pn = next((f for f in phone.frames if f[0] == 0 and f[2] == 0xef and f[3][:1] == b"\x83"), None)
        check(pn is not None and pn[3][2] == AG_CHANNEL << 1 and pn[3][3] == 0xf0, f"PN for DLCI {AG_CHANNEL << 1}, credit based flow asked ({pn})")
        check(any(f[0] == AG_CHANNEL << 1 and f[2] == 0x2f and f[1] == 1 for f in phone.frames), "the DLC on the gateway's channel (direction bit 0)")
        check(wait(lambda: "Pixel Test connected for calls" in text(log), 3), "the phone connected for calls")
        check(wait(lambda: phone.configured_by_echo, 3), "the phone configured nothing: the Echo did (SNK_INT_MS)")
        sc = phone.av_set[0] if phone.av_set else b""
        check(sc[:1] == bytes([1 << 2]) and sc[4:8] == bytes([7, 6, 0, 0]) and sc[8:10] == bytes([0x21, 0x15]),
              f"SBC: 44.1 kHz joint stereo, 16 blocks, 8 subbands, loudness ({sc.hex()})")
        check(wait(lambda: [p for p, _ in phone.opens].count(0x19) == 2, 3), f"its media channel opened by the Echo ({phone.opens})")
        check(wait(lambda: "configured SBC" in text(log), 2), "configured SBC, in the log")

        # the box away: paged again later and later
        check(wait(lambda: len(pages_of(chip, box)) >= 3, 5), f"the box away: paged again ({len(pages_of(chip, box))})")
        t = pages_of(chip, box)
        check(len(t) >= 3 and t[2] - t[1] > t[1] - t[0] + 0.2, f"each time later ({[round(b - a, 2) for a, b in zip(t, t[1:])]})")
        chip.at_once = False
        # back in range: called back; Android configures its own stream (the Echo's endpoint in use by the phone's:
        # refused, as before)
        box.present = True
        check(wait(lambda: box.linked, 5), "the box in range again: called back")
        e = ev_wait(box, "android", None, 5)                                    # (the phone's stream has the endpoint: in use)
        check(e is not None and e[1] in ("configured", "in use"), f"the box opens its stream itself once the Echo opened AVDTP ({e and e[1]})")
        check(not box.configured_by_echo, "the Echo does not configure the box's stream")
        check(not any(p in (1, 3) for p, _ in box.opens), f"no SDP or RFCOMM to a box that never was a gateway ({box.opens})")

        # the phone lost (supervision timeout): paged again at once
        t0 = time.time(); phone.drop(0x08)
        check(wait(lambda: phone.linked, 3), "the phone lost (0x08): called back")
        check(pages_of(chip, phone, t0) and pages_of(chip, phone, t0)[0] - t0 < 1.0, "within a moment (SRC_FIRST_MS)")
        check(wait(lambda: phone.slc_done, 6), "connected for calls again")
        src = sources(state)
        check(src.get(PHONE[::-1].hex(), [None])[1:2] == ["1"] and src[PHONE[::-1].hex()][3] == "1", f"state/bt_sources: the phone wanted, a gateway ({src})")
    finally:
        stop(proc)

    # a restart: both paged again
    phone.linked = box.linked = False
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n")
    phone.present = box.present = True
    try:
        check(wait(lambda: phone.linked and box.linked, 5), "after a restart: both called back")
        check(wait(lambda: phone.slc_done, 6), "the phone connected for calls again")
        # the phone's user disconnects: not paged again
        t0 = time.time(); phone.drop(0x13)
        time.sleep(1.5)
        check(not pages_of(chip, phone, t0), "disconnected by its user (0x13): not called back")
        check(sources(state)[PHONE[::-1].hex()][1] == "0", "state/bt_sources: the phone not wanted")
        # the box closes its profiles, then goes out of range: not paged again
        avs = [k for k, c in box.ch.items() if c["psm"] == 0x19]
        for k in sorted(avs, reverse=True): box.close_chan(k)
        check(wait(lambda: "0a0b0c0d0e0f left (closed its profiles)" in text(log), 3), "the box closed its profiles: left")
        t0 = time.time(); box.drop(0x08)
        time.sleep(1.5)
        check(not pages_of(chip, box, t0), "then out of range: not called back")
    finally:
        stop(proc)

    # Home Assistant's "Disconnect phones": both let go as if their users had
    both = f"{PHONE[::-1].hex()} 5a020c 1 1 1\n{BOX[::-1].hex()} 240424 1 1 0\n"
    with open(os.path.join(state, "bt_sources"), "w") as f: f.write(both)
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n")
    phone.present = box.present = True
    try:
        check(wait(lambda: phone.linked and box.linked, 5), "both called back")
        t0 = time.time(); press("disconnect_phones")
        check(wait(lambda: not phone.linked and not box.linked, 3), "Disconnect phones: both disconnected")
        time.sleep(1.5)
        check(not pages_of(chip, phone, t0) and not pages_of(chip, box, t0), "neither called back")
        check([v[1] for v in sources(state).values()] == ["0", "0"], f"state/bt_sources: neither wanted ({sources(state)})")
        check(all(a[::-1].hex() in open(os.path.join(state, "bt_keys")).read() for a in (PHONE, BOX)), "both still paired")
    finally:
        stop(proc)

    # pressed while the box's page is out
    with open(os.path.join(state, "bt_sources"), "w") as f: f.write(f"{BOX[::-1].hex()} 240424 1 1 0\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n")
    box.present = True; chip.page_hold = threading.Event()
    try:
        check(wait(lambda: pages_of(chip, box), 5) and not box.linked, "the box being called")
        press("disconnect_phones")
        check(wait(lambda: "left (disconnected here)" in text(log), 5) and not box.linked, "(pressed before it answered)")
        chip.page_hold.set()
        check(wait(lambda: "0a0b0c0d0e0f disconnected" in text(log), 4) and not box.linked, "it answers: disconnected again")
        time.sleep(1)
        check(len(pages_of(chip, box)) == 1, "and not called back")
    finally:
        stop(proc)

    # pressed while the box's answer to the Echo's AVDTP request is on its way: it comes before the link's end
    with open(os.path.join(state, "bt_sources"), "w") as f: f.write(f"{BOX[::-1].hex()} 240424 1 1 0\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n")
    box.present = box.av_late = True
    try:
        check(wait(lambda: box.late, 5), "the box asked for AVDTP, no answer yet")
        press("disconnect_phones")
        check(wait(lambda: "0a0b0c0d0e0f disconnected" in text(log), 4), "it answers, then the link ends")
        time.sleep(1.5)
        check(len(pages_of(chip, box)) == 1 and not box.linked, "not called back all the same")
        check([v[1] for v in sources(state).values()] == ["0"], f"state/bt_sources: not wanted ({sources(state)})")
    finally:
        stop(proc)

    # a wake word cancels the page (ble_quiet), and what the controller says to it is read in one go: cancelled, which
    # is no failure; then one that had ended by itself just before, which is
    with open(os.path.join(state, "bt_sources"), "w") as f: f.write(f"{BOX[::-1].hex()} 240424 1 1 0\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n", dict(HASSMIC_ARB_ADDR="127.255.255.255"), arb=28930)
    chip.held = True; chip.cancel = (0, 0x02)
    try:
        check(wait(lambda: len(pages_of(chip, box)) == 1, 5), "a page out")
        wait_port(PORT); ha = Listener()
        proc.send_signal(signal.SIGUSR1)
        check(wait(lambda: len(pages_of(chip, box)) == 2, 5), "cancelled for a wake word: paged again after it")
        check("not reachable" not in text(log), "and not counted as a failure")
        time.sleep(0.5); chip.cancel = (0x02, 0x04); proc.send_signal(signal.SIGUSR1)
        check(wait(lambda: "not reachable" in text(log), 5), "one that had ended by itself as the cancel went out: a failure")
        check(wait(lambda: len(pages_of(chip, box)) == 3, 5), "and paged again")
        ha.close()
    finally:
        stop(proc)

    # the speaker: a page whose end is read with its status is followed by the next (10 s on, not scaled), and one that
    # connects by itself just as it is paged (the page refused) is left the time to secure the link itself
    os.remove(os.path.join(state, "bt_sources"))
    with open(os.path.join(state, "bt_speaker"), "w") as f: f.write(f"{BOX[::-1].hex()} 1 100 Box\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_speaker=on\n")
    chip.at_once = True
    try:
        check(wait(lambda: len(pages_of(chip, box)) == 1, 5), "the speaker paged")
        chip.crossed = box
        check(wait(lambda: len(pages_of(chip, box)) == 2, 13), "away: paged again")
        check(wait(lambda: any(h == box.handle for h, _ in chip.auths), 4), "it connected by itself meanwhile: secured by the Echo in the end")
        gap = next((t for h, t in chip.auths if h == box.handle), 0) - pages_of(chip, box)[-1]
        check(gap > 1.2, f"but not at once ({gap:.1f} s)")
    finally:
        stop(proc)
        os.remove(os.path.join(state, "bt_speaker"))

    # a speaker answering "rejected, limited resources" (0x0d) as a receiver leaving Bluetooth standby: paged again in
    # a second, and once the rejections end it connects; a page timeout (0x04) keeps the 10 s backoff
    with open(os.path.join(state, "bt_speaker"), "w") as f: f.write(f"{BOX[::-1].hex()} 1 100 Box\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_speaker=on\n")
    chip.reject[BOX] = 2
    try:
        check(wait(lambda: len(pages_of(chip, box)) == 1, 5), "speaker paged (0x0d)")
        check(wait(lambda: len(pages_of(chip, box)) == 2, 2.5), "rejected (0x0d): paged again within a moment")
        check(wait(lambda: len(pages_of(chip, box)) == 3, 2.5), "rejected again: paged again within a moment")
        gap = pages_of(chip, box)[2] - pages_of(chip, box)[1]
        check("not reachable (0x0d)" in text(log), "and the log says 0x0d")
    finally:
        stop(proc)
        os.remove(os.path.join(state, "bt_speaker"))

    # the box alone: Android configures its stream itself, the Echo waits for it; a link that comes and goes backs off
    with open(os.path.join(state, "bt_sources"), "w") as f: f.write(f"{BOX[::-1].hex()} 240424 1 1 0\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n")
    box.present = True
    try:
        e = ev_wait(box, "android", None, 5)
        check(e is not None and e[1] == "configured", f"the box called back configures its stream itself ({e and e[1]})")
        time.sleep(SNK_INT_S + 0.5)
        check(not box.configured_by_echo and "has not configured a stream" not in text(log), "the Echo left it to the box (SNK_INT_MS)")
        check(wait(lambda: "configured SBC" in text(log), 1), "the box's configuration taken")
        downs = []
        for i in range(3):                                                      # lost within a second, three times
            check(wait(lambda: box.linked and any(p == 0x19 for p, _ in box.opens), 6), f"called back ({i + 1})")
            time.sleep(0.3); downs.append(time.time()); box.drop(0x08)
        check(wait(lambda: box.linked, 8), "called back once more")
        gaps = [round(pages_of(chip, box, t)[0] - t, 2) if pages_of(chip, box, t) else None for t in downs]
        check(None not in gaps and gaps[0] < gaps[1] < gaps[2], f"a link that comes and goes: each call back later ({gaps})")
        check("lost again (0x08)" in text(log), "and said so")
        time.sleep(STABLE_S + 0.5); t0 = time.time(); box.drop(0x08)            # one that held: called back at once
        check(wait(lambda: pages_of(chip, box, t0), 2) and pages_of(chip, box, t0)[0] - t0 < 0.6, "a link that held, lost: called back within a moment")
        # away for a while (pages that fail), then it connects itself and is lost within a second: a new loss, not
        # one of our call backs coming and going (the backoff of the pages before is not its)
        check(wait(lambda: box.linked, 3), "(linked again)")
        box.present = False; box.drop(0x08)
        check(wait(lambda: len(pages_of(chip, box, time.time() - 3)) >= 3, 6), "(away: paged in vain)")
        box.reset(); check(box.connect(), "it connects itself"); box.linked = True
        time.sleep(0.3); box.present = True; t0 = time.time(); box.drop(0x08)
        check(wait(lambda: pages_of(chip, box, t0), 2) and pages_of(chip, box, t0)[0] - t0 < 0.6,
              f"its own link lost within a second: called back within a moment ({[round(t - t0, 2) for t in pages_of(chip, box, t0)]})")
    finally:
        stop(proc)

    # both sides open AVDTP at once (the phone's own wins, ours goes); its gateway refuses the hands-free DLC
    box.present = False
    with open(os.path.join(state, "bt_sources"), "w") as f: f.write(f"{PHONE[::-1].hex()} 5a020c 1 1 1\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n")
    phone.present = True; phone.collide = phone.rf_refuse = True
    try:
        check(wait(lambda: phone.own_av is not None, 5), "the phone opened AVDTP itself while ours waited")
        first = next((c for p, c in phone.opens if p == 0x19), None)
        check(wait(lambda: (0x19, first) in phone.closes, 3), f"the Echo closed its own once answered ({phone.closes})")
        check(wait(lambda: phone.configured_by_echo, 3), "its stream configured on the phone's own channel")
        check(wait(lambda: "connecting for calls: refused" in text(log), 3), "the hands-free DLC refused: said")
        check(wait(lambda: any(p == 3 for p, _ in phone.closes), 2), "and our RFCOMM channel closed")
        check(not phone.slc_done and "connected for calls" not in text(log), "no hands-free connection")
    finally:
        stop(proc)

    # the setting off: nothing paged; a device that forgot us: forgotten
    with open(os.path.join(state, "bt_sources"), "w") as f:
        f.write(f"{PHONE[::-1].hex()} 5a020c 1 1 1\n{BOX[::-1].hex()} 240424 1 1 0\n")
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\nbluetooth_reconnect=off\n")
    phone.present = box.present = True
    try:
        time.sleep(1.5)
        check(not chip.pages, "bluetooth_reconnect off: nothing paged")
    finally:
        stop(proc)
    proc, chip, phone, box, log = echo(state, "bluetooth_calls=on\n")
    phone.present = True; phone.auth_status = 0x06
    try:
        check(wait(lambda: "forgetting a1b2c3d4e5f6" in text(log), 5), "the phone forgot its key (0x06): forgotten")
        check(wait(lambda: PHONE[::-1].hex() not in sources(state), 2), "and gone from state/bt_sources")
        n = len(pages_of(chip, phone)); time.sleep(1.5)
        check(len(pages_of(chip, phone)) == n, "and no longer paged")
    finally:
        stop(proc)
    if check.failed: print("     the Echo's log, last lines:\n" + "".join("       " + l for l in text(log).splitlines(True)[-40:]))
    shutil.rmtree(tmp, ignore_errors=True)
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)


if __name__ == "__main__":
    main()
