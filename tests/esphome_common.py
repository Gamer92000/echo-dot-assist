"""What the tests/fake_ha_esphome*.py files share: an Echo (build/hassmic-host) with the state, files and fake devices
those tests give it, Home Assistant's media server (HTTP, HTTPS by a CA the Echo is given, HTTPS self-signed), its
settings page logged in, and Home Assistant's side of the ESPHome native API through the reference `aioesphomeapi`
client (the library Home Assistant itself uses), so framing and protobuf layout are checked by the real parser.
One file was 90 s of mostly waiting; split, tests/run.py runs the parts at once.

    async def main(e): ...                            # e: Echo
    run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT))"""
import asyncio, io, math, os, signal, socket, struct, subprocess, sys, tempfile, threading, time, types, wave
os.environ.setdefault("HASSMIC_LOG_TOPICS", "all")     # every topic of the log and its words: tests read the detail (logread.h)
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from aioesphomeapi import APIClient, MediaPlayerInfo

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tests"))
from webclient import Browser

KEY_HELP, KEY_VOLUMEUP, KEY_VOLUMEDOWN = 138, 115, 114


def tone(rate, seconds, freq=440):
    return b"".join(struct.pack("<h", int(8000 * math.sin(2 * math.pi * freq * i / rate))) for i in range(int(rate * seconds)))


def wav_bytes(rate, seconds):
    b = io.BytesIO()
    with wave.open(b, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(tone(rate, seconds))
    return b.getvalue()


def _crc8(b):
    c = 0
    for x in b:
        c ^= x
        for _ in range(8): c = ((c << 1) ^ 0x07) & 0xFF if c & 0x80 else (c << 1) & 0xFF
    return c


def _crc16(b):
    c = 0
    for x in b:
        c ^= x << 8
        for _ in range(8): c = ((c << 1) ^ 0x8005) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def id3(size=300):
    """An ID3v2.4 tag of size bytes after its header (its padding), as taggers put in front of MP3 and FLAC"""
    return b"ID3\x04\x00\x00" + bytes([size >> 21 & 0x7F, size >> 14 & 0x7F, size >> 7 & 0x7F, size & 0x7F]) + b"\0" * size


def flac_frames(pcm, rate=48000, block=4096, channels=1, seektable=0):
    """Uncompressed FLAC (VERBATIM subframes, 16-bit mono at 48 kHz) as Voice Alarms (hass_alarm's FlacWriter) streams
    its alarm: the header with STREAMINFO (total samples 0: a stream of unknown length), then one frame per block.
    channels: what STREAMINFO says (the frames stay mono); seektable: a SEEKTABLE of that many seek points after it"""
    n = len(pcm) // 2
    info = struct.pack(">HH", block, block) + b"\0" * 6               # block sizes, frame sizes unknown
    info += ((rate << 44) | (channels - 1 << 41) | (15 << 36) | 0).to_bytes(8, "big") + b"\0" * 16   # 16 bit, 0 samples, MD5
    if seektable:                                                       # placeholder points: first sample all ones
        st = (b"\xff" * 8 + b"\0" * 10) * seektable
        head = b"fLaC" + bytes([0x00, 0, 0, 34]) + info + bytes([0x83]) + len(st).to_bytes(3, "big") + st
    else: head = b"fLaC" + bytes([0x80, 0, 0, 34]) + info                # the last metadata block: STREAMINFO
    frames = []
    for k, at in enumerate(range(0, n, block)):
        m = min(block, n - at)
        bs = 12 if m == block else 7                                     # 4096, else 16-bit size - 1 after the number
        h = bytes([0xFF, 0xF8, (bs << 4) | 10, 0x08])                    # 48 kHz; mono, 16 bit
        h += bytes([k]) if k < 0x80 else bytes([0xC0 | k >> 6, 0x80 | k & 0x3F])   # the frame number, UTF-8 coded
        if bs == 7: h += struct.pack(">H", m - 1)
        h += bytes([_crc8(h)])
        samples = struct.unpack("<%dh" % m, pcm[at * 2:(at + m) * 2])
        f = h + b"\x02" + struct.pack(">%dh" % m, *samples)             # VERBATIM
        frames.append(f + struct.pack(">H", _crc16(f)))
    return head, frames, block / rate


late_asked, late_done = threading.Event(), threading.Event()
stall_go = threading.Event()                          # /stall.wav: hold back the last quarter second
fetches = Counter()                                   # by path, including failed attempts


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        fetches[self.path] += 1
        if self.path.startswith("/moved"):            # Home Assistant behind a proxy that redirects
            self.send_response(302); self.send_header("Location", "/a.wav"); self.send_header("Content-Length", "0"); self.end_headers(); return
        if "slow" in self.path:                         # TTS still rendering: not even a status line for a while
            time.sleep(1.5)
        first = "once" in self.path and fetches[self.path] == 1
        if "missing" in self.path and ("once" not in self.path or first):    # a failed TTS engine or a file gone
            self.send_response(404); self.send_header("Content-Length", "0"); self.end_headers(); return
        seconds = 3 if "s=3" in self.path else 6 if "s=6" in self.path else 0.5
        body = wav_bytes(48000, 0 if first and "empty" in self.path else seconds)
        if self.path.endswith(".flac"):                 # Voice Alarms' alarm: FLAC, each frame when it is due
            # tagged: an ID3 tag in front and a SEEKTABLE of 10000 points (180 kB, ~240 kB in dr_flac had it kept
            # it); ch6: STREAMINFO says six channels
            head, frames, dt = flac_frames(tone(48000, 2.0), channels=6 if "ch6" in self.path else 1,
                                           seektable=10000 if "tagged" in self.path else 0)
            if "tagged" in self.path: head = id3() + head
            if "cut" in self.path: head = flac_frames(tone(48000, 0.1), seektable=10000)[0][:5000]
            self.send_response(200); self.send_header("Content-Type", "audio/flac"); self.end_headers()
            try:
                self.wfile.write(head); self.wfile.flush()
                if "cut" in self.path: return           # the head alone, cut inside its seek table (below)
                if "stall" in self.path:                # a reply whose second half waits, as /stall.wav's rest
                    first = 0 if "head" in self.path else 12    # (head: its header alone, the TTS still rendering)
                    self.wfile.write(b"".join(frames[:first])); self.wfile.flush()
                    if not stall_go.is_set(): stall_go.wait(30)
                    self.wfile.write(b"".join(frames[first:])); return
                for f in frames: self.wfile.write(f); self.wfile.flush(); time.sleep(dt)
            except OSError: pass
            return
        if self.path.endswith(".mp3"):                  # what Home Assistant sends for a TTS announcement before any pipeline ran
            # 1 s of 440 Hz, 24 kHz mono: ffmpeg -bitexact -f lavfi -i sine=frequency=440:duration=1 -ar 24000 -ac 1
            # -map_metadata -1 -f mp3 (kept as a file: ffmpeg was most of CI's package install)
            with open(os.path.join(ROOT, "testdata", "sine440_24k.mp3"), "rb") as f: body = f.read()
            if "tagged" in self.path: body = id3(40000) + body          # (a tag with its cover: past minimp3's buffer)
        self.send_response(200); self.send_header("Content-Type", "audio/wav")
        if "longhead" in self.path:                     # a header line of 1023 bytes and its "\r": cut at 1023, its end
            self.send_header("X-Pad", "p" * 1016)       # passed for the end of the head (issue #375)
        self.end_headers()                              # no length: like a transcoding proxy
        if "late" in self.path:                         # streamed TTS while the LLM still works: the audio comes later
            late_asked.set(); self.wfile.flush(); time.sleep(3)
        try:
            if "stall" in self.path and not stall_go.is_set():    # a slow tool call after the first words: the rest waits
                cut = 20 if "head" in self.path else len(body) - 24000      # (head: no whole frame, no whole header)
                self.wfile.write(body[:cut]); self.wfile.flush(); stall_go.wait(30); body = body[cut:]
            self.wfile.write(body)
        except OSError: pass                            # the Echo hung up
        finally:
            if "late" in self.path: late_done.set()
    def log_message(self, *a): pass


def tls_files(d):
    """A CA and a certificate it signed for 127.0.0.1, and a self-signed one for the same address (Home Assistant with
    its own certificate): PEM files in d."""
    import datetime, ipaddress
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.x509.oid import NameOID
    now = datetime.datetime.now(datetime.timezone.utc)
    def cert(name, key, issuer, issuer_key, ca):
        b = (x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, name)]))
             .issuer_name(issuer).public_key(key.public_key()).serial_number(x509.random_serial_number())
             .not_valid_before(now - datetime.timedelta(days=1)).not_valid_after(now + datetime.timedelta(days=30))
             .add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True))
        if not ca: b = b.add_extension(x509.SubjectAlternativeName([x509.IPAddress(ipaddress.ip_address("127.0.0.1"))]), critical=False)
        return b.sign(issuer_key, hashes.SHA256())
    def write(name, *objs):
        with open(os.path.join(d, name), "wb") as f:
            for o in objs:
                f.write(o.public_bytes(serialization.Encoding.PEM) if isinstance(o, x509.Certificate) else
                        o.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
        return os.path.join(d, name)
    ca_key, key, self_key = (ec.generate_private_key(ec.SECP256R1()) for _ in range(3))
    ca_name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "hassmic test CA")])
    ca = cert("hassmic test CA", ca_key, ca_name, ca_key, True)
    srv = cert("127.0.0.1", key, ca_name, ca_key, False)
    own = cert("127.0.0.1", self_key, x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "127.0.0.1")]), self_key, False)
    return write("ca.pem", ca), write("srv.pem", srv, key), write("self.pem", own, self_key)


def https_server(port, pem, tls=None, handler=Handler):
    """tls "1.3": TLS 1.3 alone (Home Assistant's "Modern" SSL profile, issue #236), "1.2": TLS 1.2 alone, else both"""
    import ssl
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(pem)
    if tls == "1.3": ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    if tls == "1.2": ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    class TLSServer(ThreadingHTTPServer):
        def shutdown_request(self, request):        # close_notify at the end, as aiohttp sends it: the body ends there
            try: request.unwrap()
            except (OSError, ValueError): pass
            super().shutdown_request(request)
    httpd = TLSServer(("127.0.0.1", port), handler)
    httpd.socket = ctx.wrap_socket(httpd.socket, server_side=True)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    return httpd


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: check.failed = True
check.failed = False


# Waiting: for what should happen, until() polls (and gives up after its timeout: the check after it then fails);
# sync() is a request/answer round trip on that connection, so everything sent before it has been handled.  Fixed
# sleeps are left only where a check is that something does NOT happen.
async def until(cond, timeout=5.0):
    end = asyncio.get_running_loop().time() + timeout
    while not cond() and asyncio.get_running_loop().time() < end:
        await asyncio.sleep(0.02)
    return cond()

async def sync(c): await asyncio.wait_for(c.device_info(), 5)

def peak(b): return max(abs(v) for v in struct.unpack(f"<{len(b) // 2}h", b[:len(b) // 2 * 2])) if b else 0

# every run with the wake word on the Echo opens with 800 ms of silence (main.c lead_in, issue #80), in 2048-byte chunks
LEAD_IN = 800 * 32

async def speech(mic):
    # testdata/alexa_espeak.raw loops at real time, 8.4 s with 3.8 s of silence: wait for 1 s of audio with speech in
    # it, wherever in the loop the pipeline started
    await until(lambda: len(mic) > 16000 and peak(mic) > 8000, 12)

async def settled(path, quiet=0.4, timeout=5.0):
    # playback has stopped: the file did not grow for `quiet` s (audio_file.c writes at real-time speed, stdio-buffered:
    # it grows in steps of a few KB, under 0.1 s of audio each)
    end = asyncio.get_running_loop().time() + timeout; n, t = -1, 0.0
    while asyncio.get_running_loop().time() < end:
        m = os.path.getsize(path)
        if m != n: n, t = m, asyncio.get_running_loop().time()
        elif asyncio.get_running_loop().time() - t >= quiet: return
        await asyncio.sleep(0.02)

def port_open(port):
    try: socket.create_connection(("127.0.0.1", port), 0.2).close(); return True
    except OSError: return False


def assistant(cli):
    """Home Assistant's voice assistant on that connection: every run's mic audio, starts, stops, announcements"""
    va = types.SimpleNamespace(started=asyncio.Event(), mic=bytearray(), chunks=[], stopped=[], finished=[])
    async def handle_start(conv_id, flags, settings, phrase):
        handle_start.args = (flags, phrase); handle_start.audio = (settings.noise_suppression_level, settings.auto_gain, round(settings.volume_multiplier, 2)); va.started.set(); return 0           # 0 = audio over the API connection
    async def handle_stop(abort): va.stopped.append(abort)
    async def handle_audio(data, *_): va.mic.extend(data); va.chunks.append(len(data))
    async def handle_finished(msg): va.finished.append(msg.success)
    va.handle_start, va.handle_stop, va.handle_audio, va.handle_finished = handle_start, handle_stop, handle_audio, handle_finished
    va.subscribe = lambda c: c.subscribe_voice_assistant(handle_start=handle_start, handle_stop=handle_stop, handle_audio=handle_audio,
                                                         handle_announcement_finished=handle_finished)
    va.unsub = va.subscribe(cli)
    return va


async def home_assistant(e):
    """Home Assistant connected in plaintext: entities listed, states and the voice assistant subscribed"""
    cli = APIClient("127.0.0.1", e.PORT, None)
    await cli.connect(login=True)
    entities, _ = await cli.list_entities_services()
    states = []; cli.subscribe_states(states.append)
    ha = types.SimpleNamespace(cli=cli, entities=entities, states=states, by={x.object_id: x for x in entities},
                               mp=[x for x in entities if isinstance(x, MediaPlayerInfo)], va=assistant(cli))
    ha.last = lambda k, t: ([x.state for x in states if isinstance(x, t) and x.key == k] or [None])[-1]
    await sync(cli)
    return ha


def rx_stat_file(p, rcpi):                     # what the Wi-Fi driver answers RX_STAT (HASSMIC_FAKE_WIFI): whole or not
    with open(p + ".new", "w") as f: f.write(f"RX Stat:\nRX SNR (dB)          = 32\nRCPI RX0             = {rcpi}\n")
    os.replace(p + ".new", p)                  # at all, the poller reads it every 100 ms


class Echo:
    """build/hassmic-host as the tests know it: its state in a temp directory, a settings file from before the mic
    level, installed wake word models, a keypad (a FIFO), the light sensor and Wi-Fi driver's files, the settings page
    logged in"""
    def __init__(self, ports, extra_env=None, log=False, binary="hassmic-host"):
        self.PORT, self.HTTP_PORT, self.WEB, self.HTTPS_PORT, self.SELF_PORT = ports
        self.play = tempfile.mktemp(suffix=".raw"); open(self.play, "wb").close()   # its size is polled before the first reply
        self.settings = tempfile.mktemp(suffix=".settings")
        self.state = state = tempfile.mkdtemp(); self.mdns = os.path.join(state, "hassmic.service")
        with open(self.settings, "w") as f: f.write("3 9 4.00 0 1 1 0 en\n")    # from before the mic level: gain values for HA
        self.env = env = dict(os.environ, HASSMIC_LOGIN_MS="60000:300",     # (browsers log in one after the other here: web.c keeps others back 0.3 s after a press, not 30)
                                          HASSMIC_STATE=state, HASSMIC_SETTINGS=self.settings, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=self.play,
                   HASSMIC_MDNS_FILE=self.mdns, HASSMIC_ARB_ADDR="127.255.255.255",  # arbitration beacons stay on this PC
                   HASSMIC_MODELS=os.path.join(state, "models"),
                   HASSMIC_ADB_OPEN=os.path.join(state, "adb-open.root"),      # on the Echo: in a directory only root writes
                   HASSMIC_LUX=os.path.join(state, "calibrated_lux"),          # the light sensor's sysfs file
                   HASSMIC_FAKE_SOUND="dogBark",                                # every window "hears" a dog (sound_none.c)
                   HASSMIC_FAKE_WHISPER="1",                                    # a model, and every request whispered (whisper_none.c)
                   HASSMIC_FAKE_WIFI=os.path.join(state, "rx_stat"),            # what the Wi-Fi driver answers RX_STAT (wifimotion.c)
                   HASSMIC_CLOCK_SYNCED="0",                                    # an Echo whose clock nobody set (clock.c)
                   HASSMIC_FAKE_ADDRS=os.path.join(state, "addrs"),             # the Echo's addresses (netaddr.c)
                   HASSMIC_FAKE_COUNTRY=os.path.join(state, "country"),         # the Wi-Fi's country (apcountry.c): none
                   HASSMIC_ANNOUNCE_TIMES="3 6")                                # mDNS again after 3 s without a client (100 s)
        env.update(extra_env or {})
        with open(env["HASSMIC_FAKE_ADDRS"], "w") as f: f.write("127.0.0.1\n")
        ca_pem, self.srv_pem, self.self_pem = tls_files(state)
        env["HASSMIC_CA_FILE"] = ca_pem                                     # the CAs the Echo trusts (https.c)
        self.rx_stat(112)
        with open(env["HASSMIC_LUX"], "w") as f: f.write("67\n")
        for m in ("echo-de", "computer-en-US", "computer-de-DE", "alexa-en-US"):   # installed wake word models (the PC build loads none of them)
            os.makedirs(os.path.join(state, "models", m)); open(os.path.join(state, "models", m, "pryon.manifest"), "w").close()
        with open(self.mdns, "w") as f:                     # what main.sh does at boot
            subprocess.run([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", str(self.PORT), "-n", "Echo Dot", "-S"], env=env, stdout=f, check=True)
        keys = os.path.join(state, "keypad"); os.mkfifo(keys)    # the keypad (-b): input events written by the test
        self.keypad = os.open(keys, os.O_RDWR)                   # opened first: hassmic's open() would wait for a writer
        # log: what it writes into a file (log()) rather than this test's output, which gets its last lines on a failure
        self.logpath = os.path.join(state, "hassmic.log") if log else None
        self.proc = subprocess.Popen([f"{ROOT}/build/{binary}", "-P", "esphome", "-p", str(self.PORT), "-n", "Echo Dot", "-L", "-W", str(self.WEB), "-b", keys],
                                     env=env, stderr=open(self.logpath, "w") if log else None)
        self.httpd = ThreadingHTTPServer(("127.0.0.1", self.HTTP_PORT), Handler)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        # Home Assistant on its "Modern" SSL profile: TLS 1.3 and nothing else (issue #236); the self-signed one both
        self.httpsd, self.selfd = https_server(self.HTTPS_PORT, self.srv_pem, "1.3"), https_server(self.SELF_PORT, self.self_pem)

    def keyev(self, code, value): os.write(self.keypad, struct.pack("llHHi", 0, 0, 1, code, value))     # struct input_event, EV_KEY
    def rx_stat(self, rcpi): rx_stat_file(self.env["HASSMIC_FAKE_WIFI"], rcpi)
    def wake(self): self.proc.send_signal(signal.SIGUSR1)          # the PC's stand-in for the wake word
    def log(self): return open(self.logpath, errors="replace").read() if self.logpath else ""

    def conf(self):                                       # state/config: name=value lines (settings.c)
        try: return dict(l.strip().split("=", 1) for l in open(os.path.join(self.state, "config")) if "=" in l and not l.startswith("#"))
        except OSError: return {}

    def pv(self, name):                                   # a setting's value as the settings page has it
        return next((x["value"] for x in self.page.state()["settings"] if x["name"] == name), None)

    def close(self):
        self.proc.terminate(); self.httpd.shutdown(); self.httpsd.shutdown(); self.selfd.shutdown(); os.close(self.keypad)
        for f in (self.play, self.settings):
            if os.path.exists(f): os.unlink(f)


def run(main, ports, extra_env=None, log=False, binary="hassmic-host"):
    """main(e) against a fresh Echo; prints the verdict and exits with it (log: Echo's log(), its end printed on a failure;
    binary: build/hassmic-host-screen for a model with a screen)"""
    e = None
    async def go():
        nonlocal e
        e = Echo(ports, extra_env, log, binary)
        await until(lambda: port_open(e.PORT) and port_open(e.WEB))
        try:
            e.page = Browser(e.WEB)                         # the settings page: what is no longer in Home Assistant
            check(e.page.login_with_button(e.proc), "settings page: logged in with the action button")
            await main(e)
        finally:
            e.close()
    asyncio.run(go())
    if check.failed and e and e.logpath: print("     the Echo's log, last lines:\n" + "".join("       " + l for l in e.log().splitlines(True)[-40:]))
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)
