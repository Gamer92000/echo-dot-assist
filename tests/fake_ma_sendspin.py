#!/usr/bin/env python3
"""Plays Music Assistant's side of Sendspin against build/hassmic-host with the reference server library: dials the
player, approves it unpaired, streams a sine, sends volume and delay commands, and checks what reaches the player's
audio backend.  Then pairing, a second server and unpairing.  Beside it, at once, players of their own for a restart of
the server (the player asks for mDNS announcements until one is back, issue #28), for unpaired access off (the default),
for unpaired access switched on while the server waits, for "<wake word>, stop" to music (issue #51, with Home Assistant's voice assistant over the ESPHome API beside the
server), and for the phone's Bluetooth audio into Music Assistant (sendspin_source, the source role: the phone is
HASSMIC_SOURCE_PCM, the server's own source role asks it to stream and hands the PCM back out bit-exact; the Home
Assistant switch moves it).

    tests/fake_ma_sendspin.py             aiosendspin 10.2.1 from .venv (Music Assistant 2.10.8): spec 1.0's wire
    tests/fake_ma_sendspin.py --legacy    aiosendspin 9.1.1 (Music Assistant up to 2.10.6): the wire before it, from
                                          build/aiosendspin-9.1.1, which --setup makes (tests/run.py does)
    tests/fake_ma_sendspin.py --v14       aiosendspin 14.0.0 (Music Assistant 2.11) from build/aiosendspin-14.0.0 (--setup
                                          too), and with it the multichannel group of 2.11's sets: offered to paired
                                          servers (or any while the player holds no pairing record), stored, reported,
                                          kept over a restart, taken away; never set by an unpaired one beside a record

The server is strict either way (allow_noncompliant_clients=False): a deviation the library would only log in Music
Assistant (issue #64) closes the connection here."""
import re, asyncio, json, contextvars, inspect, logging, math, os, signal, struct, subprocess, sys, tempfile, time, traceback

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIB9 = os.path.join(ROOT, "build", "aiosendspin-9.1.1")
LIB14 = os.path.join(ROOT, "build", "aiosendspin-14.0.0")
# the wheel uv.lock pinned before 10.2.1; pure Python with the same requirements as 10.2.1, so it runs on .venv's
LIB9_REQ = "aiosendspin==9.1.1 --hash=sha256:cb7227f70a8c6cfea450fb92ad26ed6fe3d86e883620700e2cde9372ad8c995b"
# Music Assistant 2.11.0's (its sendspin provider's manifest); pure Python, what it requires .venv has
LIB14_REQ = "aiosendspin==14.0.0 --hash=sha256:cd3fb83a815f2fa95886fed4f057058e4103b3b8052e0fdef4aca74a280fa8f8"
LEGACY = "--legacy" in sys.argv
V14 = "--v14" in sys.argv


def setup():
    import shutil
    for lib, req_line, ver in ((LIB9, LIB9_REQ, "9.1.1"), (LIB14, LIB14_REQ, "14.0.0")):
        if os.path.isdir(os.path.join(lib, f"aiosendspin-{ver}.dist-info")): continue
        uv = shutil.which("uv") or sys.exit("--setup needs uv (https://docs.astral.sh/uv/)")
        with tempfile.NamedTemporaryFile("w", suffix=".txt") as req:
            req.write(req_line + "\n"); req.flush()
            subprocess.run([uv, "pip", "install", "--python", sys.executable, "--no-deps", "--require-hashes",
                            "--target", lib, "-r", req.name], check=True)

if "--setup" in sys.argv: setup(); sys.exit(0)
for on, lib, ver in ((LEGACY, LIB9, "9.1.1"), (V14, LIB14, "14.0.0")):
    if not on: continue
    if not os.path.isdir(os.path.join(lib, "aiosendspin")): sys.exit(f"no aiosendspin {ver} in {lib}: run {sys.argv[0]} --setup")
    sys.path.insert(0, lib)

import numpy as np
import aiosendspin.noise as noise
from aiosendspin.noise import Identity, InMemoryServerPairingStore
from aiosendspin.noise.pairing import PairingAttempt
from aiosendspin.models.types import PairMethod, MediaCommand
from aiosendspin.server import SendspinServer, AudioFormat, ClientAddedEvent
from aioesphomeapi import APIClient, SwitchState, VoiceAssistantEventType as Ev, VoiceAssistantTimerEventType as Tm
if not LEGACY:                                          # the source role is 10.x's and 14's; the 9.1.1 wheel has none
    from aiosendspin.models.types import SignalState
    from aiosendspin.server.roles.source.events import SourceSignalChangedEvent, SourceStreamEndedEvent, SourceStreamStartedEvent

sys.path.insert(0, os.path.join(ROOT, "tests"))
import sendspin_compat                           # set_multichannel_group before aiosendspin 14
from webclient import wait_port, Browser
from esphome_common import assistant, sync

# What changed in the library's API between the two versions
decode_token = getattr(noise, "decode_psk_token", None) or noise.decode_token
def server_of(loop, ident, name, store):
    return SendspinServer(loop, ident, name, pairing_store=store, allow_noncompliant_clients=False)
def psk_attempt(tok):
    """pairing with the token; 10.x also wants the client_id it names"""
    kw = {"client_id": tok.client_id} if "client_id" in inspect.signature(PairingAttempt).parameters else {}
    return PairingAttempt(method=PairMethod.PAIRING_PSK, pairing_psk=tok.pairing_psk, **kw)
def delay_of(p): return p.output_delay_ms if hasattr(p, "output_delay_ms") else p.static_delay_ms
def set_delay(p, ms): (p.set_output_delay if hasattr(p, "set_output_delay") else p.set_static_delay)(ms)
def dial(server, url, again=True):
    """the server dials the player; again: until it answers and after every loss (14 does the latter by itself and has
    no retry_indefinitely)"""
    kw = {"retry_indefinitely": again} if "retry_indefinitely" in inspect.signature(server.connect_to_client).parameters else {}
    server.connect_to_client(url, retry_initial_connection=again, **kw)
async def approve(server, cid):
    """the operator approves the unpaired device (14: approve_unpaired)"""
    await (server.approve_unpaired if hasattr(server, "approve_unpaired") else server.trust_unpaired)(cid)

PORT, PORT2, PORT3, PORT4, PORT5, PORT6 = 16958, 16960, 16963, 16965, 16968, 16971      # the six players' Sendspin ports
PORT_SRC, PORT_SRC_HTTP, PORT_SRC_SRV = 16992, 16993, 16994      # the source part's (the phone's audio into Music Assistant)


# what a part checks, kept until the end and printed part by part: the parts run at once
out = contextvars.ContextVar("out", default=None)
def check(cond, what):
    line = ("ok   " if cond else "FAIL ") + what
    if out.get() is None: print(line)
    else: out.get().append(line)
    if not cond: check.failed = True
check.failed = False


async def until(cond, secs=5.0, step=0.05):
    """cond() polled every step until true or secs passed; what it last returned.  cond may be a coroutine function"""
    t0 = time.monotonic()
    while True:
        r = cond()
        if asyncio.iscoroutine(r): r = await r
        if r or time.monotonic() - t0 >= secs: return r
        await asyncio.sleep(step)


async def pair(server, cid, tok, ok, secs=10):
    """initiate_pairing, then OK() awaited.  aiosendspin 9.1.1 (--legacy) starts the re-handshake unannounced and takes
    the next frame from the player as Noise message 2: a client/time hassmic had on the wire already broke it now and
    then ("malformed noise/handshake (Noise message 2)", CI; 10.x drops such frames, discard_old_key_messages).  There,
    once more, as an owner would"""
    await server.initiate_pairing(cid, psk_attempt(tok))
    if await until(ok, secs) or not LEGACY: return
    print("(aiosendspin 9.1.1's pairing failed, as it may: asked once more)", flush=True)
    await until(lambda: server.get_client(cid) is not None, 10)
    try: await server.initiate_pairing(cid, psk_attempt(tok))
    except Exception as e: print(f"(asked again: {e!r})", flush=True)
    await until(ok, secs)


def player(state, port, http, env, web=0, logname="log"):
    """a hassmic-host with Sendspin on port, its log in state/log (or logname); no push updates or arbitration, and no
    settings page unless web: several run at once"""
    # the log appending (O_APPEND), read through another open file: with one for both, a read's seek(0) moved
    # hassmic's next line to the file's start, over what was there (tests/fake_ha_volumes.py found it)
    path = os.path.join(state, logname); open(path, "w").close(); log = open(path, "a")
    proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-p", str(http), "-z", str(port), "-L", "-o", "0", "-a", "0", "-W", str(web)],
                            env=env, stderr=log)
    wait_port(port, http, *([web] if web else []))
    def text():
        with open(path) as f: return f.read()
    return proc, text


TONE_S = 8


async def paired(env, state):
    music = env["HASSMIC_MUSIC"]
    # the output's clock 500 ppm slow (the Echo Show 5's is ~350): followed by the rate, no frame skipped or repeated,
    # which the continuity check below sees (6 frames nudged at once measured 0.23 rad)
    # and AudioTrack's buffer as on the Echo Shows: 137 ms of the queue gone at once as it starts, then hidden (the first
    # chunk timed before that made the second resync 137 ms early; the output primed with silence first)
    env = dict(env, HASSMIC_FAKE_MUSIC_PPM="-500", HASSMIC_FAKE_MUSIC_BURST_MS="137")
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")     # unpaired access switched on for this part
    mreq = os.path.join(state, "mdns")                  # root's cue to restart avahi (main.sh netwatch)
    proc, log = player(state, PORT, 16959, env)
    await asyncio.sleep(0.5)
    loop = asyncio.get_running_loop()
    ident, store = Identity.generate(), InMemoryServerPairingStore()     # what Music Assistant keeps across its restarts
    server = server_of(loop, ident, "fake-ma", store)
    added = asyncio.Queue(); events = []
    def on_event(_srv, ev):
        if isinstance(ev, ClientAddedEvent): added.put_nowait(ev.client_id)
    server.add_event_listener(on_event)
    try:
        await server.start_server(port=16957, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{PORT}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        client = server.get_client(cid)
        check(re.fullmatch(r"Echo Dot 3( [0-9a-f]{6})?", client.info.name or "") and "player@v1" in client.info.supported_roles, f"hello over the encrypted session: {client.info.name!r} {client.info.supported_roles}")
        check(open(os.path.join(state, "sendspin.key"), "rb").read().__len__() == 32, "identity key persisted")
        dialect = "aiosendspin 9 dialect" if LEGACY else "spec 1.0"
        check(await until(lambda: f"encrypted session up (sentinel key, {dialect})" in log()),     # through the log reader
              f"the player speaks the server's dialect: {dialect}")
        client.add_event_listener(lambda c, e: events.append(type(e).__name__))
        check(client.role("player@v1") is None, "no role before the operator approves the unpaired device")
        await approve(server, cid)
        await until(lambda: client.role("player@v1") is not None and client.role("controller@v1") is not None)
        player_ = client.role("player@v1")
        check(player_ is not None and client.role("controller@v1") is not None, "player and controller roles active after approval")
        await until(lambda: player_.required_lead_time_ms == 300)
        check((player_.required_lead_time_ms, player_.min_buffer_ms, delay_of(player_)) == (300, 300, 0), f"initial client/state received: lead {player_.required_lead_time_ms}, buffer {player_.min_buffer_ms}, delay {delay_of(player_)}")
        if not LEGACY and not V14:                       # 10.2.1: the command it does not know, and only that, let through
            check(sendspin_compat.tolerated > 0, f"10.2.1 (Music Assistant 2.10.8): set_multichannel_group offered, the one warning Music Assistant logs ({sendspin_compat.tolerated} let through)")

        fmt = AudioFormat(sample_rate=48000, bit_depth=16, channels=2)
        ctl_events = []
        client.group.add_event_listener(lambda g, e: ctl_events.append(type(e).__name__))
        client.group.group_role("controller").set_supported_commands([MediaCommand.PLAY, MediaCommand.PAUSE, MediaCommand.NEXT])
        stream = client.group.start_stream()
        n, phase = 4800, 0
        # 8 s of 440 Hz (the rate's integral is held for 5 s after the start's snap: time for it to learn after that), then
        # 0.3 s of silence: the server's FLAC encoder holds back what does not fill a block of 4608
        # samples until the stream ends, which was the tone's last 64 ms (played 3.936 s of 4, never "out")
        for i in range(TONE_S * 10 + 3):
            k = np.arange(phase, phase + n); s = (8000 * np.sin(2 * np.pi * 440 * k / 48000) * (i < TONE_S * 10)).astype("<i2")
            phase += n
            stream.prepare_audio(np.repeat(s, 2).tobytes(), fmt)
            await stream.commit_audio()
            await stream.sleep_to_limit_buffer(1_000_000)
            if i == 15: player_.set_volume(30)
            if i == 25: proc.send_signal(signal.SIGUSR2)      # action button while music plays
        # the last second sent is still queued in the player: played out once the file holds silence after the tone
        # (audio_file.c writes at real time)
        def tone_out():
            pcm = np.frombuffer(open(music, "rb").read(), dtype="<i2")
            nz = np.flatnonzero(np.abs(pcm) > 100)
            return len(nz) > 0 and len(pcm) - nz[-1] > 2 * 4800
        await until(lambda: "ControllerPauseEvent" in ctl_events and player_.volume == 30 and tone_out())
        check("ControllerPauseEvent" in ctl_events, f"action button during playback sends controller pause: {ctl_events}")
        check(player_.volume == 30, f"volume command applied and echoed in client/state: {player_.volume}")
        await client.group.stop()
        await until(lambda: "sendspin: stream end" in log())
        check(not os.path.exists(mreq), "a server connected all along: no mDNS announcements")
        # what the rate learnt of the slow clock, kept when the output closes: the Echo's ppm, a Bluetooth speaker's
        dfile = os.path.join(state, "sendspin.drift")
        await until(lambda: "sendspin: output closed" in log() and os.path.exists(dfile))
        drift = open(dfile).read().split() if os.path.exists(dfile) else []
        # (the integral is slow by design, and held for the first 5 s: slow is what counts here)
        check(len(drift) == 2 and -2000 <= float(drift[0]) < 0 and float(drift[1]) == 0,
              f"the drift learnt kept as the output closes: {drift} (ppm: the Echo's speaker, a Bluetooth one)")
        set_delay(player_, 120)                         # after the tone: the new delay resyncs, a jump in it
        saved = lambda: open(os.path.join(state, "sendspin.delay")).read().strip() if os.path.exists(os.path.join(state, "sendspin.delay")) else ""
        await until(lambda: delay_of(player_) == 120 and saved() == "120")
        check(delay_of(player_) == 120 and saved() == "120", f"delay command applied, kept and echoed in client/state: {delay_of(player_)} ms, saved {saved()!r}")

        pcm = np.frombuffer(open(music, "rb").read(), dtype="<i2").reshape(-1, 2)[:, 0].astype(float)
        nz = np.flatnonzero(np.abs(pcm) > 100)
        tone = pcm[nz[0]:nz[-1] + 1] if len(nz) else pcm[:0]
        dur = len(tone) / 48000
        check(TONE_S - 0.1 <= dur <= TONE_S + 0.05, f"played {dur:.3f} s of tone (sent {TONE_S:.3f} s) as {env['HASSMIC_SENDSPIN_CODECS']}")
        # continuity: a dropped or repeated frame shows as a phase jump of the 440 Hz sine
        if len(tone) > 48000:
            ph = np.unwrap(np.angle(np.fft.ifft(np.fft.fft(tone) * (np.fft.fftfreq(len(tone)) > 0) * 2)))     # analytic signal
            jumps = np.abs(np.diff(ph) - 2 * np.pi * 440 / 48000)
            # 0.000 as FLAC, Opus and PCM; 6 frames nudged at once showed as 0.23 (the analytic signal spreads a step)
            check(jumps[2000:-2000].max() < 0.03, f"tone is continuous (max phase step error {jumps[2000:-2000].max():.3f} rad)")
        resyncs = [l for l in log().splitlines() if "resynced" in l]
        check(not resyncs, f"an output clock 500 ppm slow is followed without a resync: {resyncs[:2]}")
        lead = nz[0] / 48000 if len(nz) else -1
        check(0 <= lead < 2.0, f"silence padded before the scheduled start: {lead:.3f} s")

        # ---- pairing with the token, re-handshake to the long-term key, reconnect paired, unpair
        token = subprocess.run([f"{ROOT}/build/hassmic-host", "-T"], env=env, capture_output=True, text=True).stdout.strip()
        tok = decode_token(token)
        check(token.startswith("SP:0") and tok.client_id == cid, f"pairing token decodes to this player: {token[:14]}…")
        records = os.path.join(state, "sendspin.records")
        async def done():
            return (len(await server.pairing_store.list_records()) == 1 and os.path.exists(records) and os.path.getsize(records) > 0
                    and (c := server.get_client(cid)) is not None and "long" in str(c.connection_security.psk_category).lower())
        await pair(server, cid, tok, done, 5)
        recs = await server.pairing_store.list_records()
        sec = server.get_client(cid).connection_security
        check(len(recs) == 1 and os.path.getsize(records) > 0, "pairing finalised: record on both sides")
        check("long" in str(sec.psk_category).lower(), f"session re-handshaken to the long-term key: {sec.psk_category}")
        await until(lambda: "sendspin: player role active (paired)" in log() and server.get_client(cid).role("player@v1") is not None)
        check(server.get_client(cid).role("player@v1") is not None, "player role active on the paired session")

        # a second server dials while the first one is idle: it never played here, so it is turned away
        other = server_of(loop, Identity.generate(), "intruder", InMemoryServerPairingStore())
        await other.start_server(port=16956, discover_clients=False)
        dial(other, f"ws://127.0.0.1:{PORT}/sendspin", again=False)
        await until(lambda: "second server turned away" in log())
        await until(lambda: (oc := other.get_client(cid)) is None or not oc.is_connected, 3)
        oc = other.get_client(cid)
        check("second server turned away" in log() and (oc is None or not oc.is_connected),
              "idle second server is turned away (concurrent_attempt)")
        check(server.get_client(cid).is_connected, "first server keeps its connection")
        await other.close()

        await server.unpair(cid)
        await until(lambda: os.path.getsize(records) == 0)
        check(os.path.getsize(records) == 0, "server/unpair deletes the record on the player")
    finally:
        proc.terminate(); await server.close()
    # started again on that state, the player begins from what it learnt
    proc.wait()
    proc, log = player(state, PORT, 16959, env, logname="log.restart")       # state/log: the first one's, for a failure
    try:
        want = f"output clock as learnt before: {float(drift[0]):+.1f} ppm (Echo)" if len(drift) == 2 else "?"
        await until(lambda: want in log())
        check(want in log(), f"a restart starts from the drift kept: {want!r}")
    finally:
        proc.terminate()


async def server_restart(env, state):
    # Music Assistant restarting (issue #28): its session ends, and the new instance only browses mDNS, which may not
    # reach the Echo.  While no server that played here is connected, root is asked to announce again, at growing
    # intervals (HASSMIC_ANNOUNCE_TIMES: 2 s, then 4; 30 s, then doubling, on the Echo); a server back stops it.
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    mreq = os.path.join(state, "mdns")
    proc, log = player(state, PORT3, 16961, env)
    await asyncio.sleep(0.5)
    loop = asyncio.get_running_loop()
    ident, store = Identity.generate(), InMemoryServerPairingStore()     # what Music Assistant keeps across its restarts
    added = asyncio.Queue()
    def on_event(_srv, ev):
        if isinstance(ev, ClientAddedEvent): added.put_nowait(ev.client_id)
    server = server_of(loop, ident, "fake-ma", store); server.add_event_listener(on_event)
    try:
        await server.start_server(port=16962, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{PORT3}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        await approve(server, cid)                # paired, as the part above does it: the server comes back to it
        tok = decode_token(subprocess.run([f"{ROOT}/build/hassmic-host", "-T"], env=env, capture_output=True, text=True).stdout.strip())
        await pair(server, cid, tok, lambda: "sendspin: player role active (paired)" in log())
        check("sendspin: player role active (paired)" in log() and not os.path.exists(mreq),
              "another player, paired with its server, which holds its role: no mDNS announcements")
        await server.close()
        await until(lambda: os.path.exists(mreq), 6)
        why = open(mreq).read().strip() if os.path.exists(mreq) else "nothing"
        check(why.startswith("no Sendspin server for "), f"server gone: root asked to announce mDNS again ({why})")
        if os.path.exists(mreq): os.remove(mreq)
        t0 = time.monotonic(); await until(lambda: os.path.exists(mreq), 8); dt = time.monotonic() - t0
        check(os.path.exists(mreq) and dt > 2.5, f"still gone: announced again, after a longer wait ({dt:.1f} s)")
        server = server_of(loop, ident, "fake-ma", store)
        added = asyncio.Queue(); server.add_event_listener(on_event)
        await server.start_server(port=16962, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{PORT3}/sendspin")
        check(await asyncio.wait_for(added.get(), 15) == cid, "the restarted server finds the player again")
        await until(lambda: server.get_client(cid).role("player@v1") is not None)
        check(server.get_client(cid).role("player@v1") is not None, "and it plays again, paired")
        if os.path.exists(mreq): os.remove(mreq)
        await asyncio.sleep(5)                          # past the 4 s the next announcement would have taken
        check(not os.path.exists(mreq), "server back: no more announcements")
    finally:
        proc.terminate(); await server.close()


async def unpaired_off(env, state):
    # ---- unpaired access off, the default (the Home Assistant switch, kept in state/sendspin.unpaired): approving the device
    # unpaired gives it no role; pairing with the token still works and then it plays
    proc, _ = player(state, PORT2, 16954, env)       # no sendspin.unpaired file: the default
    await asyncio.sleep(0.5)
    server = server_of(asyncio.get_running_loop(), Identity.generate(), "fake-ma", InMemoryServerPairingStore())
    added = asyncio.Queue()
    server.add_event_listener(lambda _s, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    try:
        await server.start_server(port=16955, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{PORT2}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        await approve(server, cid)
        await asyncio.sleep(2)                          # the server activates nothing it saw refused in the hello: no event
        check(server.get_client(cid).role("player@v1") is None,
              "unpaired access off: approved unpaired, still no player role")
        tok = decode_token(subprocess.run([f"{ROOT}/build/hassmic-host", "-T"], env=env, capture_output=True, text=True).stdout.strip())
        await pair(server, cid, tok, lambda: (c := server.get_client(cid)) is not None and c.role("player@v1") is not None)
        check(server.get_client(cid).role("player@v1") is not None, "unpaired access off: plays once paired with the token")
    finally:
        proc.terminate(); await server.close()


async def unpaired_switch(env, state):
    # ---- unpaired access switched on (on the settings page) while the server waits for a pairing token: the server read
    # the refusal in our hello and does not ask again, so the idle session is closed; on its redial it gets the roles
    proc, log = player(state, 16950, 16951, env, web=16953)     # unpaired access off: the default
    page = Browser(16953)
    check(await asyncio.to_thread(page.login_with_button, proc), "settings page logged in")
    server = server_of(asyncio.get_running_loop(), Identity.generate(), "fake-ma", InMemoryServerPairingStore())
    added = asyncio.Queue()
    server.add_event_listener(lambda _s, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    try:
        await server.start_server(port=16952, discover_clients=False)
        dial(server, "ws://127.0.0.1:16950/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        await approve(server, cid)
        await asyncio.sleep(2)
        check(server.get_client(cid).role("player@v1") is None, "unpaired access off: the server waits, approved unpaired, no role")
        r = await asyncio.to_thread(page.set, sendspin_unpaired="on")
        check(r.get("applied") == 1 and await until(lambda: "sendspin: session closed" in log(), 5),
              f"switched on from the page: the waiting session is closed ({r})")
        check(await until(lambda: (c := server.get_client(cid)) is not None and c.role("player@v1") is not None, 15),
              "the server dials back and plays, unpaired")
    finally:
        proc.terminate(); await server.close()


CHECK_QUIET, CHECK_VOICE, CHECK_TAIL = 2.0, 6.0, 2.0      # the capture of stop_checked, looped: s


def voice_capture(path):
    """a quiet room, then a talker that goes on (a 4 Hz envelope on 220 Hz at -30 dBFS), then quiet again"""
    rnd, out = np.random.default_rng(1), []
    t = np.arange(int(CHECK_VOICE * 16000)) / 16000
    env = (0.5 + 0.5 * np.sin(2 * np.pi * 4 * t)) ** 2
    voice = 32768 * 10 ** (-30 / 20) * 2 / math.sqrt(0.75) * env * np.sin(2 * np.pi * 220 * t)
    x = np.concatenate([np.zeros(int(CHECK_QUIET * 16000)), voice, np.zeros(int(CHECK_TAIL * 16000))])
    (x + rnd.uniform(-8, 8, len(x))).round().clip(-32768, 32767).astype("<i2").tofile(path)


def cap_pos(pid, path):
    """where hassmic-host's capture is in the file it loops (bytes), from its descriptor's offset"""
    for fd in os.listdir(f"/proc/{pid}/fd"):
        try:
            if os.readlink(f"/proc/{pid}/fd/{fd}") == path:
                return int(next(l for l in open(f"/proc/{pid}/fdinfo/{fd}") if l.startswith("pos:")).split()[1])
        except OSError: pass
    return None


async def stop_checked(env, state, mode="checked"):
    """"<wake word>, stop" is checked before it is acted on (issue #395, main.c stop_keyword, stopcheck.h): the talker
    going on after it is a request ("Alexa, lauter" was taken for "Alexa, stop" and paused the music), so the music
    plays on and the run goes to Home Assistant; with the setting stop_check off (mode "off") it pauses at once, as
    before.  Mode "low": alexa-de-DE's score under its floor (HASSMIC_FAKE_STOP): not acted on, Home Assistant's
    transcript "Stop." pauses it then.
    The wake word on the PC is the 0.6 s up to 128 ms before SIGUSR1 (its level the talker's, HASSMIC_FAKE_KEYWORD),
    the room the half second ending 100 ms before that: SIGUSR1 is sent as the capture is 0.4 to 0.55 s into the
    talker (the file's offset, cap_pos), so that the word is the talker and the room is quiet"""
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    env = dict(env)
    if mode == "off": open(os.path.join(state, "config"), "w").write("stop_check=off\n")
    if mode == "low": env["HASSMIC_FAKE_STOP"] = "0.5 alexa-de-DE"
    else:
        cap = os.path.join(state, "voice.raw"); voice_capture(cap)
        env.update(HASSMIC_CAP=cap, HASSMIC_FAKE_KEYWORD="1")
    port, http, srv = {"checked": (16983, 16984, 16985), "off": (16986, 16987, 16988), "low": (16989, 16990, 16991)}[mode]
    proc, log = player(state, port, http, env)
    loop = asyncio.get_running_loop()
    cli = APIClient("127.0.0.1", http, None)
    await cli.connect(login=True); await cli.list_entities_services()
    va = assistant(cli); await sync(cli)
    server = server_of(loop, Identity.generate(), "fake-ma", InMemoryServerPairingStore())
    added = asyncio.Queue()
    server.add_event_listener(lambda _srv, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    feeder = None
    try:
        await server.start_server(port=srv, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{port}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        client = server.get_client(cid)
        await approve(server, cid)
        await until(lambda: client.role("player@v1") is not None and client.role("controller@v1") is not None)
        ctl = []
        client.group.add_event_listener(lambda g, e: ctl.append(type(e).__name__))
        client.group.group_role("controller").set_supported_commands([MediaCommand.PLAY, MediaCommand.PAUSE])
        fmt = AudioFormat(sample_rate=48000, bit_depth=16, channels=2)
        async def play():
            stream = client.group.start_stream(); phase = 0
            while True:
                k = np.arange(phase, phase + 4800); phase += 4800
                stream.prepare_audio(np.repeat((8000 * np.sin(2 * np.pi * 440 * k / 48000)).astype("<i2"), 2).tobytes(), fmt)
                await stream.commit_audio(); await stream.sleep_to_limit_buffer(500_000)
        feeder = asyncio.create_task(play())
        await until(lambda: "sendspin: stream start" in log())
        if mode != "low":                       # the capture 0.4 to 0.55 s into the talker: the block read next is the ring's
            loop_bytes = int((CHECK_QUIET + CHECK_VOICE + CHECK_TAIL) * 32000)
            lo, hi = int((CHECK_QUIET + 0.4) * 32000), int((CHECK_QUIET + 0.55) * 32000)
            check(await until(lambda: lo <= (cap_pos(proc.pid, cap) or 0) % loop_bytes < hi, 3 * (CHECK_QUIET + CHECK_VOICE + CHECK_TAIL), 0.005),
                  "the capture's place in its file found")
        va.started.clear(); proc.send_signal(signal.SIGUSR1)          # the wake word over the music
        await asyncio.wait_for(va.started.wait(), 5)
        proc.send_signal(signal.SIGHUP)                               # its "stop", as Pryon reports it
        if mode == "checked":
            await until(lambda: "stop: the voice went on" in log())
            await asyncio.sleep(0.5)
            m = re.search(r"stop: the voice went on past 750 ms: a request, not a stop \(talker (-?\d+) dBFS, room (-?\d+)\)", log())
            check(m and -36 <= int(m[1]) <= -28 and int(m[2]) < -60 and "ControllerPauseEvent" not in ctl and not va.stopped,
                  f'"<wake word>, stop" with the talker going on: a request, the music plays on, the run goes on: {m and m[0]}, {ctl}, stops {va.stopped}')
        elif mode == "off":
            await until(lambda: "ControllerPauseEvent" in ctl)
            check("ControllerPauseEvent" in ctl and "stop: the voice" not in log(),
                  f'stop_check off: the same "stop" pauses the music at once, unchecked: {ctl}')
        else:
            await until(lambda: "under 0.70" in log()); await asyncio.sleep(0.5)
            check("stop: alexa-de-DE scored it 0.50, under 0.70: not acted on, the transcript decides" in log() and "ControllerPauseEvent" not in ctl,
                  f'alexa-de-DE\'s "stop" scored under its floor: not acted on: {ctl}')
            cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None); cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
            cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "Stop."})
            await until(lambda: "ControllerPauseEvent" in ctl and va.stopped)
            check("ControllerPauseEvent" in ctl and bool(va.stopped) and "said stop: music paused, run cancelled" in log(),
                  f'then the transcript "Stop." pauses it, and its run is cancelled: {ctl}, stops {va.stopped}')
    finally:
        if feeder: feeder.cancel()
        proc.terminate(); await server.close()


async def stop_music(env, state, quiet=False):
    """"<wake word>, stop" pauses Sendspin music itself (issue #51): its pipeline goes on, a bare "stop" transcript is
    cancelled, the button resumes; without the keyword (microWakeWord) the transcript "stop" pauses.  That with the
    setting stop_ends_listening off (the default); on (quiet) the same stop also ends the run quietly (main.c stop_word)"""
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    if quiet: open(os.path.join(state, "config"), "w").write("stop_ends_listening=on\n")
    port, http, srv = (PORT5, 16969, 16970) if quiet else (PORT4, 16966, 16964)
    proc, log = player(state, port, http, env)
    loop = asyncio.get_running_loop()
    cli = APIClient("127.0.0.1", http, None)
    await cli.connect(login=True); await cli.list_entities_services()
    va = assistant(cli); await sync(cli)
    server = server_of(loop, Identity.generate(), "fake-ma", InMemoryServerPairingStore())
    added = asyncio.Queue()
    server.add_event_listener(lambda _srv, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    feeder = None
    try:
        await server.start_server(port=srv, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{port}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        client = server.get_client(cid)
        await approve(server, cid)
        await until(lambda: client.role("player@v1") is not None and client.role("controller@v1") is not None)
        ctl = []
        client.group.add_event_listener(lambda g, e: ctl.append(type(e).__name__))
        client.group.group_role("controller").set_supported_commands([MediaCommand.PLAY, MediaCommand.PAUSE])
        fmt = AudioFormat(sample_rate=48000, bit_depth=16, channels=2)

        async def play():                       # 440 Hz until cancelled, at real time
            stream = client.group.start_stream(); phase = 0
            while True:
                k = np.arange(phase, phase + 4800); phase += 4800
                stream.prepare_audio(np.repeat((8000 * np.sin(2 * np.pi * 440 * k / 48000)).astype("<i2"), 2).tobytes(), fmt)
                await stream.commit_audio(); await stream.sleep_to_limit_buffer(500_000)
        async def pause():                      # what Music Assistant does on the controller's pause
            nonlocal feeder
            feeder.cancel(); feeder = None
            n = log().count("sendspin: stream end")
            await client.group.stop(); await until(lambda: log().count("sendspin: stream end") > n)

        feeder = asyncio.create_task(play())
        await until(lambda: "sendspin: stream start" in log())
        va.started.clear(); proc.send_signal(signal.SIGUSR1)          # the wake word over the music
        await asyncio.wait_for(va.started.wait(), 5)
        proc.send_signal(signal.SIGHUP)                               # its "stop"
        await until(lambda: "ControllerPauseEvent" in ctl)
        check("stop: the voice ended 0 ms after it: said" in log(), 'the "stop" checked first: the voice ended at once (the PC\'s silence)')
        await asyncio.sleep(0.5)
        if quiet:
            va.started.clear(); await asyncio.sleep(0.5)
            check("ControllerPauseEvent" in ctl and va.stopped == [True] and "stop: listening ended" in log() and not va.started.is_set(),
                  f'stop_ends_listening on: "<wake word>, stop" pauses the music and ends its run quietly: {ctl}, stops {va.stopped}')
            # the check's verdict after Home Assistant's VAD ended the run (a device: up to a second after the keyword):
            # the run, THINKING now, is the stop's own and still ended quietly
            await pause()
            cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli); await asyncio.sleep(0.3)
            n = log().count("stop: listening ended")
            va.started.clear(); va.stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(va.started.wait(), 5)
            cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None); cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
            cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None); await sync(cli); await asyncio.sleep(0.3)
            proc.send_signal(signal.SIGHUP)
            await until(lambda: log().count("stop: listening ended") > n)
            check(log().count("stop: listening ended") > n and va.stopped == [True],
                  f'its run already thinking when the "stop" is judged: ended quietly all the same: stops {va.stopped}')
            return
        check("ControllerPauseEvent" in ctl and not va.stopped, f'"<wake word>, stop" pauses the music, its pipeline goes on: {ctl}, stops {va.stopped}')
        await pause()
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None); cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "Stop."})
        await until(lambda: va.stopped and "said stop: music paused, run cancelled" in log())
        check(bool(va.stopped) and "said stop: music paused, run cancelled" in log(), f'the transcript "Stop." after it is cancelled, not answered: stops {va.stopped}')
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)

        n = len(ctl); proc.send_signal(signal.SIGUSR2)               # the action button
        await until(lambda: "ControllerPlayEvent" in ctl[n:])
        check("ControllerPlayEvent" in ctl[n:], f"the action button resumes what the stop paused: {ctl[n:]}")

        # a "stop" the check takes (main.c stop_keyword: the PC's capture is silence, so the voice ended at once) pauses
        # the music; a transcript after it that says more than "stop" is Home Assistant's
        n = log().count("sendspin: stream start"); feeder = asyncio.create_task(play())
        await until(lambda: log().count("sendspin: stream start") > n)
        n = len(ctl)
        va.started.clear(); va.stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(va.started.wait(), 5)
        proc.send_signal(signal.SIGHUP)
        await until(lambda: "ControllerPauseEvent" in ctl[n:])
        await pause()
        said = log().count("said stop")
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None); cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "stop the timer"})
        await sync(cli); await asyncio.sleep(0.5)
        check("ControllerPauseEvent" in ctl[n:] and not va.stopped and log().count("said stop") == said,
              f'"<wake word>, stop the timer" over music: paused, the transcript goes to Home Assistant: {ctl[n:]}, stops {va.stopped}')
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)

        # an engine without the "stop" keyword (microWakeWord): the transcript "stop" pauses and is cancelled
        n = log().count("sendspin: stream start"); feeder = asyncio.create_task(play())
        await until(lambda: log().count("sendspin: stream start") > n)
        n = len(ctl)
        va.started.clear(); va.stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(va.started.wait(), 5)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None); cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "Stop!"})
        await until(lambda: va.stopped and "ControllerPauseEvent" in ctl[n:])
        check(bool(va.stopped) and "ControllerPauseEvent" in ctl[n:], f'without the keyword, the transcript "Stop!" pauses the music and is cancelled: {ctl[n:]}, stops {va.stopped}')
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)

        # a timer rings over the music: the action button stops the ring and leaves the music playing (it used to
        # pause the music and leave the timer ringing)
        await pause()
        n = log().count("sendspin: stream start"); feeder = asyncio.create_task(play())
        await until(lambda: log().count("sendspin: stream start") > n)
        cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t1", "tea", 60, 0, False); await sync(cli)
        await asyncio.sleep(0.5)
        n, off = len(ctl), log().count("alarm: off (button)")
        proc.send_signal(signal.SIGUSR2)
        await until(lambda: log().count("alarm: off (button)") > off); await asyncio.sleep(0.5)
        check(log().count("alarm: off (button)") > off and "ControllerPauseEvent" not in ctl[n:],
              f"the action button over music stops a ringing timer, the music plays on: {ctl[n:]}")
        n = len(ctl); proc.send_signal(signal.SIGUSR2)
        await until(lambda: "ControllerPauseEvent" in ctl[n:])
        check("ControllerPauseEvent" in ctl[n:], f"with the ring stopped, the next press pauses the music again: {ctl[n:]}")
    finally:
        if feeder: feeder.cancel()
        await cli.disconnect(); proc.terminate(); await server.close()


async def source_input(env, state):
    """The Echo as Music Assistant's input (sendspin_source, the Sendspin source role, Music Assistant 2.11's aiosendspin
    14): the phone's Bluetooth audio streams up once the server asks, the decoded PCM comes back out of the server's
    stream handle bit-exact, the input's name as the server set it, the server's stop ended and a later start opened
    again, the signal absent when the phone stops, and the Home Assistant switch moves the whole thing (sendspin.c).
    The phone is HASSMIC_SOURCE_PCM, a2dp.c's decode stood in for (a PC has no Bluetooth).  Only a paired server gets
    the role, so this pairs with the token first, as the player above does."""
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    open(os.path.join(state, "sendspin.source"), "w").write("1")       # the switch on for this start (load_identity)
    pcm_file = os.path.join(state, "phone.raw")
    # 3 s of noise, stereo s16le at 44100 Hz, looped by the feeder until the test unlinks it: no period shorter than
    # the file, so a block lost or repeated shows in the bit-exact check
    sent = np.random.default_rng(364).integers(-8000, 8000, 44100 * 3 * 2).astype("<i2").tobytes()
    open(pcm_file, "wb").write(sent)
    proc, log = player(state, PORT_SRC, PORT_SRC_HTTP, dict(env, HASSMIC_SOURCE_PCM=f"{pcm_file}:44100:2"))
    loop = asyncio.get_running_loop()
    cli = APIClient("127.0.0.1", PORT_SRC_HTTP, None)
    ident, store = Identity.generate(), InMemoryServerPairingStore()
    server = server_of(loop, ident, "fake-ma", store)
    added = asyncio.Queue()
    server.add_event_listener(lambda _s, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    try:
        await server.start_server(port=PORT_SRC_SRV, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{PORT_SRC}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        await approve(server, cid)
        await until(lambda: (c := server.get_client(cid)) is not None and c.role("player@v1") is not None)
        client = server.get_client(cid)
        check("source@v1" in (client.info.supported_roles or []), f"the hello lists the source role: {client.info.supported_roles}")
        check(client.role("source@v1") is None and "goes to Music Assistant" not in log(),
              "unpaired: no source role, and the phone's audio stays on this Echo")
        if "approved_roles" in inspect.signature(server.approve_unpaired).parameters:
            # the owner approves the unpaired session for the source role too (14): the server grants it, hassmic does
            # not route the phone there all the same
            await server.approve_unpaired(cid, approved_roles={"source"})
            await until(lambda: (c := server.get_client(cid)) is not None and c.role("source@v1") is not None, 10)
            await asyncio.sleep(1)
            check(server.get_client(cid).role("source@v1") is not None and "goes to Music Assistant" not in log(),
                  "unpaired with the source role approved: still not routed there")
            # set_name goes where the delay does (keeps_offered, 14's _paired_or_holds_no_record): the Echo holds no
            # pairing record yet, so this one may name the input (the record's case is the code's, not tried here)
            urole = server.get_client(cid).role("source@v1")
            await until(lambda: urole.supported_commands, 5)
            check(any("set_name" in str(c).lower() for c in urole.supported_commands),
                  f"  and offered set_name, no pairing record held yet: {urole.supported_commands}")
            ustarted = []
            server.get_client(cid).add_event_listener(lambda _c, ev: isinstance(ev, SourceStreamStartedEvent) and ustarted.append(ev))
            closed = log().count("sendspin: source stream closed")
            urole.request_start()
            check(await until(lambda: log().count("sendspin: source stream closed") > closed, 10) and not ustarted,
                  "  its start declined at once (client-stream/end, no stream), so the server waits for nothing")
            check(server.get_client(cid).is_connected, "  a strict server kept the connection")

        # the Home Assistant switch is there and on, the setting's wiring end to end
        await cli.connect(login=True); ents, _ = await cli.list_entities_services()
        sw = [e for e in ents if getattr(e, "object_id", "") == "bluetooth_to_music_assistant"]
        check(len(sw) == 1, f"Home Assistant's switch listed: {sw}")
        sts = []; cli.subscribe_states(sts.append); await sync(cli)
        swstate = lambda: ([x.state for x in sts if isinstance(x, SwitchState) and x.key == sw[0].key] or [None])[-1]
        await until(lambda: swstate() is not None, 5)
        check(swstate() is True, f"the switch is on: {swstate()}")

        # paired: the server activates source@v1 on a paired session only
        token = subprocess.run([f"{ROOT}/build/hassmic-host", "-T"], env=env, capture_output=True, text=True).stdout.strip()
        tok = decode_token(token)
        await server.initiate_pairing(cid, psk_attempt(tok))
        await until(lambda: "long" in str(server.get_client(cid).connection_security.psk_category).lower(), 15)
        await until(lambda: server.get_client(cid).role("source@v1") is not None, 10)
        client = server.get_client(cid)
        role = client.role("source@v1")
        check(role is not None, "source@v1 active on the paired session")
        check(await until(lambda: "sendspin: a phone's audio goes to Music Assistant" in log()), "the phone's audio routed there, off the speaker")

        started, signal_events, ended, names = asyncio.Queue(), [], asyncio.Queue(), []
        def on_event(_c, ev):
            if isinstance(ev, SourceStreamStartedEvent): started.put_nowait(ev)
            elif isinstance(ev, SourceSignalChangedEvent): signal_events.append(ev.signal)
            elif isinstance(ev, SourceStreamEndedEvent): ended.put_nowait(ev)
            elif type(ev).__name__ == "SourceNameChangedEvent": names.append(ev.name)
        client.add_event_listener(on_event)

        async def stream_a_second(what):
            """a start, its format, a second of the phone's audio bit-exact, timestamps monotone ~20 ms apart"""
            role.request_start()                   # queued until our clock is synced and the state's source object came
            ev = await asyncio.wait_for(started.get(), 20)
            fmt = ev.audio_format
            check((fmt.sample_rate, fmt.channels, fmt.bit_depth) == (44100, 2, 16), f"{what}: stream start in the phone's own format: {fmt}")
            got, stamps, t0 = bytearray(), [], time.monotonic()
            async for chunk, ts in ev.handle:
                got += chunk; stamps.append(ts)
                if len(got) >= 44100 * 2 * 2 or time.monotonic() - t0 > 20: break
            gotb = bytes(got)
            at = sent.find(gotb[:400])
            check(at >= 0 and gotb == (sent * 2)[at:at + len(gotb)], f"{what}: the phone's audio arrives bit-exact ({len(got)} bytes, from {at} into the file)")
            check(len(got) >= 44100 * 2 * 2, f"{what}: a second of audio streamed within {time.monotonic() - t0:.1f} s (real time)")
            steps = np.diff(np.array(stamps, dtype=np.int64)) / 1000.0
            check(len(steps) > 0 and steps.min() > 0 and 15 < steps.mean() < 25, f"{what}: timestamps rise ~20 ms a chunk, ms: {steps.mean() if len(steps) else 0:.1f}")

        await stream_a_second("first start")
        check("sendspin: source stream open (pcm 44100 Hz x2)" in log(), "the player says so")

        # the input's name as Music Assistant sets it, quotes and all (escaped on the way back)
        if hasattr(role, "set_name"):
            name = 'Wohnzimmer "Hi-Fi" \\ Küche'
            role.set_name(name)
            await until(lambda: name in names, 5)
            check(name in names, f"set_name: the name comes back in the source state: {names}")

        # the server's stop ends the stream (our client-stream/end answers it), and its next start opens a new one
        role.request_stop()
        await asyncio.wait_for(ended.get(), 5)
        check(True, "server stop: the source stream ended")
        await asyncio.sleep(0.5)
        check(started.empty(), "and nothing opens again by itself")
        await stream_a_second("a start after the stop")

        # the phone stops (its file unlinked): the signal goes absent, the stream stays open for its return
        os.remove(pcm_file)
        await until(lambda: any(s == SignalState.ABSENT for s in signal_events), 8)
        check(any(s == SignalState.ABSENT for s in signal_events), f"signal absent once the phone's stream ends: {[str(s) for s in signal_events]}")
        role.request_stop()
        await asyncio.wait_for(ended.get(), 5)
        check(client.is_connected, "a strict server kept the connection throughout (no chunk after an end)")

        # the switch moves the role (sessions closed, re-hello) and the phone back onto this Echo: a line of its own
        # after the switch (the one at the start does not count)
        here = lambda: log().count("sendspin: a phone's audio plays on this Echo")
        here0 = here()
        cli.switch_command(sw[0].key, False)
        await until(lambda: swstate() is False, 5)
        check(swstate() is False, f"the switch went off in Home Assistant: {swstate()}")
        await until(lambda: (c := server.get_client(cid)) is not None and c.is_connected and "source@v1" not in (c.info.supported_roles or []), 15)
        c = server.get_client(cid)
        check(c is not None and "source@v1" not in (c.info.supported_roles or []), f"switch off: the re-hello lists no source role ({c.info.supported_roles if c else None})")
        check(open(os.path.join(state, "sendspin.source")).read() == "0", "the switch is kept in the state")
        check(await until(lambda: here() > here0), "switch off: the phone's audio back on this Echo")
        cli.switch_command(sw[0].key, True)
        await until(lambda: swstate() is True, 5)
        check(swstate() is True, f"the switch is on again: {swstate()}")
        await until(lambda: (c := server.get_client(cid)) is not None and c.is_connected and "source@v1" in (c.info.supported_roles or []), 15)
        c = server.get_client(cid)
        check(c is not None and "source@v1" in (c.info.supported_roles or []), f"switch on: the role is advertised again ({c.info.supported_roles if c else None})")
    finally:
        await cli.disconnect(); proc.terminate(); await server.close()


async def source_input_10(env, state):
    """Music Assistant 2.10.8 (aiosendspin 10.2.1) wants a source@v1_support object in the hello, which the spec removed
    (spec-pr-335) and 14 flags: hassmic sends none, so 10.2.1 withholds the role.  Its default, a tolerant server (as
    Music Assistant runs it), keeps the player all the same, and the phone's audio stays on this Echo"""
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    open(os.path.join(state, "sendspin.source"), "w").write("1")
    proc, log = player(state, PORT_SRC, PORT_SRC_HTTP, env)
    loop = asyncio.get_running_loop()
    server = SendspinServer(loop, Identity.generate(), "fake-ma", pairing_store=InMemoryServerPairingStore())
    added = asyncio.Queue()
    server.add_event_listener(lambda _s, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    try:
        await server.start_server(port=PORT_SRC_SRV, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{PORT_SRC}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        await approve(server, cid)
        token = subprocess.run([f"{ROOT}/build/hassmic-host", "-T"], env=env, capture_output=True, text=True).stdout.strip()
        await server.initiate_pairing(cid, psk_attempt(decode_token(token)))
        await until(lambda: "long" in str(server.get_client(cid).connection_security.psk_category).lower(), 15)
        await until(lambda: (c := server.get_client(cid)) is not None and c.is_connected and c.role("player@v1") is not None, 10)
        await asyncio.sleep(1)
        c = server.get_client(cid)
        check(c is not None and c.is_connected and c.role("player@v1") is not None and c.role("source@v1") is None,
              "10.2.1, the switch on: the player kept, the source role withheld")
        check("goes to Music Assistant" not in log(), "and the phone's audio stays on this Echo")
    finally:
        proc.terminate(); await server.close()


async def stale_link(env, state):
    # ---- the server's side of an idle link dies and nothing reaches the player (issue #382: Music Assistant's heartbeat
    # gave up, close_code=1006, no FIN came through).  The server dials again within a second, while the player still
    # holds the old session (75 s receive timeout).  Turned away as a second server (concurrent_attempt), 10.2.1 and 14
    # never dialled again; now the old one is asked (client/time), says nothing, and the new one replaces it, quietly
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    port, http, relay, srv = 16975, 16976, 16977, 16978
    proc, log = player(state, port, http, env)
    links = []                                          # [server side's writer, live, player side's]: the relay's
    async def relay_one(r, w):                          # (the player's side held: a writer let go closes its socket)
        er, ew = await asyncio.open_connection("127.0.0.1", port)
        link = [w, True, ew]; links.append(link)
        async def pipe(src, dst):
            try:
                while d := await src.read(65536):
                    if link[1]: dst.write(d); await dst.drain()     # dead: swallowed, the player hears nothing
            except (ConnectionError, OSError): pass
        await asyncio.gather(pipe(r, ew), pipe(er, w))
    rs = await asyncio.start_server(relay_one, "127.0.0.1", relay)
    loop = asyncio.get_running_loop()
    server = server_of(loop, Identity.generate(), "fake-ma", InMemoryServerPairingStore())
    added = asyncio.Queue()
    server.add_event_listener(lambda _srv, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    fmt = AudioFormat(sample_rate=48000, bit_depth=16, channels=2)
    async def play_a_moment(client):
        stream = client.group.start_stream()
        for _ in range(10):
            stream.prepare_audio(b"\0" * 4800 * 4, fmt); await stream.commit_audio(); await asyncio.sleep(0.1)
        await client.group.stop()
    try:
        await server.start_server(port=srv, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{relay}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        client = server.get_client(cid)
        await approve(server, cid)
        await until(lambda: client.role("player@v1") is not None)
        await play_a_moment(client)                     # this server is the one that last played here; then idle
        await until(lambda: "sendspin: stream end" in log())
        await asyncio.sleep(1)
        links[-1][1] = False; links[-1][0].transport.abort()
        await until(lambda: len(links) > 1 and server.get_client(cid) is not None and server.get_client(cid).is_connected
                    and server.get_client(cid).role("player@v1") is not None, 15)
        c = server.get_client(cid)
        check(c is not None and c.is_connected and c.role("player@v1") is not None and "second server turned away" not in log(),
              f"the server's side died: its next connection is taken ({len(links)} connections, "
              f"{'turned away' if 'second server turned away' in log() else 'not turned away'})")
        check(await until(lambda: "sendspin: the server connected again, its old session did not answer" in log()),
              "the old session asked and closed at once, not after the receive timeout")
        starts = log().count("sendspin: stream start")
        await play_a_moment(c)
        check(await until(lambda: log().count("sendspin: stream start") > starts), "and it plays again")
    finally:
        proc.terminate(); await server.close(); rs.close()


async def same_key(env, state):
    # ---- two servers with one identity key (Music Assistant's data restored on a second host): the same-server takeover
    # (issue #382) must not let them push each other off for ever.  The first answers the player's question, so the
    # second is turned away as before (concurrent_attempt), each time it dials (9.1.1 and a configured URL: again and
    # again), and never takes over
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    port, http, srv_a, srv_b = 16979, 16980, 16981, 16982
    proc, log = player(state, port, http, env)
    loop = asyncio.get_running_loop()
    ident = Identity.generate()
    a = server_of(loop, ident, "fake-ma", InMemoryServerPairingStore())
    b = server_of(loop, ident, "fake-ma", InMemoryServerPairingStore())
    added = asyncio.Queue()
    a.add_event_listener(lambda _srv, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    try:
        await a.start_server(port=srv_a, discover_clients=False)
        await b.start_server(port=srv_b, discover_clients=False)
        dial(a, f"ws://127.0.0.1:{port}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        await approve(a, cid)
        await until(lambda: "player role active" in log())
        dial(b, f"ws://127.0.0.1:{port}/sendspin")
        await asyncio.sleep(20)
        took, away = log().count("the server connected again"), log().count("second server turned away")
        up = [s for s in (a, b) if s.get_client(cid) is not None and s.get_client(cid).is_connected]
        check(took == 0 and away >= 1 and len(up) == 1 and up[0] is a,
              f"one key, two servers: the first keeps the player ({took} takeovers, {away} turned away, "
              f"{'the first' if up == [a] else up} connected after 20 s)")
    finally:
        proc.terminate(); await a.close(); await b.close()


async def multichannel(env, state):
    # ---- Music Assistant 2.11's sets (aiosendspin 14): the group the server stores on a speaker, which mass.c finds the
    # set's player by (issue #385).  Offered while the player holds no pairing record (as set_output_delay), then only
    # to paired servers; reported to every server; kept over a restart; taken away with null
    import secrets
    from aiosendspin.models.player import MultichannelGroup, MultichannelSpeaker
    from aiosendspin.models.types import PlayerCommand
    open(os.path.join(state, "sendspin.unpaired"), "w").write("1")
    kept = os.path.join(state, "sendspin.mcgroup")
    proc, log = player(state, PORT6, 16972, env)
    await asyncio.sleep(0.5)
    loop = asyncio.get_running_loop()
    ident, store = Identity.generate(), InMemoryServerPairingStore()
    added = asyncio.Queue()
    def on_event(_srv, ev):
        if isinstance(ev, ClientAddedEvent): added.put_nowait(ev.client_id)
    server = server_of(loop, ident, "fake-ma", store); server.add_event_listener(on_event)
    other = None
    MC = PlayerCommand.SET_MULTICHANNEL_GROUP
    def role(srv, cid): return (c := srv.get_client(cid)) is not None and c.role("player@v1")
    def offered(srv, cid): return (r := role(srv, cid)) and MC in r.state_supported_commands
    try:
        await server.start_server(port=16973, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{PORT6}/sendspin")
        cid = await asyncio.wait_for(added.get(), 15)
        await approve(server, cid)
        await until(lambda: role(server, cid) and role(server, cid).state_supported_commands)
        check(offered(server, cid) and PlayerCommand.SET_OUTPUT_DELAY in role(server, cid).state_supported_commands,
              f"no pairing record held: set_multichannel_group offered to an unpaired server ({role(server, cid) and role(server, cid).state_supported_commands})")
        tok = decode_token(subprocess.run([f"{ROOT}/build/hassmic-host", "-T"], env=env, capture_output=True, text=True).stdout.strip())
        await pair(server, cid, tok, lambda: "sendspin: player role active (paired)" in log() and offered(server, cid))
        check(offered(server, cid), "paired: offered")
        group = MultichannelGroup(id=secrets.token_urlsafe(32), name="Wohnzimmer Paar", speakers=[MultichannelSpeaker(channel="front_left")])
        role(server, cid).set_multichannel_group(group)
        await until(lambda: role(server, cid).multichannel_group == group and os.path.exists(kept))
        check(role(server, cid).multichannel_group == group and os.path.exists(kept) and group.id in open(kept).read(),
              f"the group stored on the player, kept, and reported back in client/state ({role(server, cid).multichannel_group})")
        # (a private line: the set's name and channel as their lengths unless the log keeps words, which tests/run.py's
        # HASSMIC_LOG_TOPICS=all turns on)
        check('a speaker of the set "(15 characters, not logged)" now, (10 characters, not logged)' in log()
              or 'a speaker of the set "Wohnzimmer Paar" now, front_left' in log(), "said in the log, a private line")
        both = MultichannelGroup(id=group.id, name=None, speakers=[MultichannelSpeaker(channel="front_left"), MultichannelSpeaker(channel="front_right")])
        role(server, cid).set_multichannel_group(both)
        await until(lambda: role(server, cid).multichannel_group == both)
        check(role(server, cid).multichannel_group == both, "two speakers on one player (its stereo format), no name: taken as they are")
        role(server, cid).set_multichannel_group(group)
        await until(lambda: role(server, cid).multichannel_group == group)
        # a restart: the player reports the group it kept on the next connection
        proc.terminate(); proc.wait()
        await until(lambda: not server.get_client(cid).is_connected, 10)
        proc, log = player(state, PORT6, 16972, env, logname="log.restart")
        await until(lambda: server.get_client(cid).is_connected and role(server, cid) and role(server, cid).multichannel_group == group, 20)
        check(role(server, cid).multichannel_group == group, "after a restart: the group kept is reported again")
        # an unpaired server while the player holds a record: not offered, and the group reported to it all the same
        closed = log().count("sendspin: session closed")
        await server.close()
        await until(lambda: log().count("sendspin: session closed") > closed, 10)   # else the busier one turns it away
        other = server_of(loop, Identity.generate(), "other", InMemoryServerPairingStore()); added = asyncio.Queue(); other.add_event_listener(on_event)
        await other.start_server(port=16974, discover_clients=False)
        dial(other, f"ws://127.0.0.1:{PORT6}/sendspin")
        await asyncio.wait_for(added.get(), 15)
        await approve(other, cid)
        await until(lambda: role(other, cid) and role(other, cid).state_supported_commands)
        r = role(other, cid)
        check(r and MC not in r.state_supported_commands and PlayerCommand.SET_OUTPUT_DELAY not in r.state_supported_commands
              and PlayerCommand.VOLUME in r.state_supported_commands,
              f"an unpaired server beside a pairing record: neither the group nor the delay offered ({r and r.state_supported_commands})")
        check(r and r.multichannel_group == group, "but the group reported to it (Music Assistant finds the set by it)")
        # sent all the same (raw: the library sends neither unoffered): refused, nothing changed
        class Raw:
            def __init__(self, d): self.d = d
            def to_json(self): return json.dumps(self.d)
        stranger = MultichannelGroup(id=secrets.token_urlsafe(32), name="Fremd", speakers=[MultichannelSpeaker(channel="front_right")])
        other.get_client(cid).send_message(Raw({"type": "server/command", "payload": {"player": {
            "command": "set_multichannel_group", "multichannel_group": stranger.to_dict()}}}))
        other.get_client(cid).send_message(Raw({"type": "server/command", "payload": {"player": {
            "command": "set_output_delay", "output_delay_ms": 777}}}))
        await until(lambda: "a multichannel group from a server that may not set one, ignored" in log(), 5); await asyncio.sleep(1)
        delay = os.path.join(state, "sendspin.delay")
        check("a multichannel group from a server that may not set one, ignored" in log() and group.id in open(kept).read()
              and role(other, cid).multichannel_group == group and not (os.path.exists(delay) and "777" in open(delay).read())
              and delay_of(role(other, cid)) != 777 and other.get_client(cid).is_connected,
              "an unpaired server beside a record sends them all the same: both refused, the group and the delay kept")
        await other.close(); other = None
        # the paired one back: the group taken away
        server = server_of(loop, ident, "fake-ma", store); added = asyncio.Queue(); server.add_event_listener(on_event)
        await server.start_server(port=16973, discover_clients=False)
        dial(server, f"ws://127.0.0.1:{PORT6}/sendspin")
        await asyncio.wait_for(added.get(), 15)
        await until(lambda: offered(server, cid), 15)
        role(server, cid).set_multichannel_group(None)
        await until(lambda: role(server, cid).multichannel_group is None and not os.path.exists(kept))
        check(role(server, cid).multichannel_group is None and not os.path.exists(kept) and "a speaker of no set now" in log(),
              "taken away: no longer reported, the file gone")
        check(server.get_client(cid).is_connected, "a strict server kept the connection throughout")
    finally:
        proc.terminate(); await server.close()
        if other: await other.close()


async def main():
    if "-v" in sys.argv: logging.basicConfig(level=logging.DEBUG)
    want = os.environ.get("CODEC", "flac")         # CODEC=flac|opus|pcm: what the player lists first
    async def part(f):
        lines = []; out.set(lines)
        state = tempfile.mkdtemp()
        env = dict(os.environ, HASSMIC_SENDSPIN_CODECS=want, HASSMIC_STATE=state, HASSMIC_MUSIC=os.path.join(state, "music.raw"),
                   HASSMIC_SETTINGS=os.path.join(state, "settings"), HASSMIC_OUTPUT_LATENCY_MS="0",
                   HASSMIC_ANNOUNCE_TIMES="2 4",    # mDNS again after 2 s without a server that played here (30 s), then 4
                   HASSMIC_FAKE_ADDRS=os.path.join(state, "addrs"))
        # the Echo's addresses: netaddr.c announces only while it has one besides loopback, which tests/run.py's network
        # namespace does not have
        with open(env["HASSMIC_FAKE_ADDRS"], "w") as a: a.write("127.0.0.1\n")
        try: await f(env, state)
        except Exception:
            lines.append("FAIL " + traceback.format_exc().rstrip().replace("\n", "\n     ")); check.failed = True
        if any(l.startswith("FAIL") for l in lines) and os.path.exists(os.path.join(state, "log")):
            tail = open(os.path.join(state, "log"), errors="replace").read().splitlines()[-40:]
            lines.append("     the player's log, last lines:\n" + "\n".join("       " + l for l in tail))
        return lines
    parts = [part(paired), part(server_restart), part(unpaired_off), part(unpaired_switch), part(stop_music),
             part(lambda env, state: stop_music(env, state, quiet=True)), part(stop_checked),
             part(lambda env, state: stop_checked(env, state, "off")), part(lambda env, state: stop_checked(env, state, "low")), part(stale_link), part(same_key)] + ([part(multichannel)] if V14 else []) + ([part(source_input)] if V14 else [] if LEGACY else [part(source_input_10)])
    for lines in await asyncio.gather(*parts):
        print("\n".join(lines))
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)

asyncio.run(main())
