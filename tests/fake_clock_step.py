#!/usr/bin/env python3
"""The time of day put right while hassmic runs (an Echo without a battery clock starts with a wrong one; Home Assistant
or NTP set it): what lasts a length of time must not notice.  build/hassmic-host and, as an Echo Show with a stand-in
UI, build/hassmic-host-screen, both with a clock the test steps (tests/clockstep.c), as Home Assistant.
Put back by 20 minutes: an animation on the live ring and the Show's band move on, Music Assistant is tried again after
its 5 s.  Put forward by an hour during a request: it is not given up as one that took longer than 30 s."""
import asyncio, json, os, shutil, signal, struct, subprocess, sys, tempfile, time
from aioesphomeapi import APIClient, VoiceAssistantEventType as Ev

if sys.argv[1:] == ["--ui"]:                            # the Show's UI: up, answers pings, notes when a band frame came
    print("ready 960 470", flush=True)
    for line in iter(sys.stdin.buffer.readline, b""):
        if line.startswith(b"ping "): print("pong", line.split()[1].decode(), flush=True)
        elif line.startswith((b"band ", b"img ", b"art ")):
            n = int(line.split()[-1 if line.startswith((b"band ", b"art ")) else 2]); sys.stdin.buffer.read(n * 4 if line.startswith(b"band ") else n)
            if line.startswith(b"band "): os.write(int(os.environ["BANDS"]), b".")
    sys.exit(0)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fake_ha_ring import stock
from esphome_common import ROOT, assistant, check, until

RING, SHOW, MA = 16995, 16997, 18097
SPIN = {"frames": ["50:" + ",".join("FFFFFF" if i == at else "000000" for i in range(12)) for at in range(12)], "repeat": 0, "brightness": 255}


class Echo:
    def __init__(self, tmp, name, port, binary, **env):
        d = os.path.join(tmp, name); self.state = os.path.join(d, "state"); os.makedirs(self.state)
        self.step_, self.log_, self.port = os.path.join(d, "step"), os.path.join(d, "log"), port
        self.by = 0; self.step(0)
        play, addrs = os.path.join(d, "play.raw"), os.path.join(d, "addrs"); open(play, "wb").close()
        with open(addrs, "w") as f: f.write("127.0.0.1\n")
        with open(os.path.join(self.state, "adopted"), "w") as f: f.write("ha\n")
        with open(os.path.join(self.state, "config"), "w") as f: f.write("ring_live=on\n")
        self.env = dict(os.environ, HASSMIC_LOG_TOPICS="all", HASSMIC_STATE=self.state, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=play,
                        HASSMIC_MDNS_FILE=os.path.join(d, "mdns"), HASSMIC_FAKE_ADDRS=addrs, HASSMIC_ARB_ADDR="127.255.255.255",
                        HASSMIC_MODELS=os.path.join(d, "models"), LD_PRELOAD=f"{ROOT}/build/clockstep.so", CLOCKSTEP=self.step_, **env)
        self.argv = [f"{ROOT}/build/{binary}", "-P", "esphome", "-p", str(port), "-n", name, "-L", "-W", "0", "-a", "0", "-z", "0", "-o", "0"]

    def start(self, **kw): self.proc = subprocess.Popen(self.argv, env=self.env, stderr=open(self.log_, "w"), **kw)
    def wake(self): self.proc.send_signal(signal.SIGUSR1)          # the PC's stand-in for the wake word
    def log(self): return open(self.log_, errors="replace").read()

    def step(self, by):
        self.by += by
        with open(self.step_, "r+b" if os.path.exists(self.step_) else "wb") as f: f.write(struct.pack("q", self.by))

    async def connect(self):
        for _ in range(100):
            try:
                c = APIClient("127.0.0.1", self.port, None); await c.connect(login=True); return c
            except Exception: await asyncio.sleep(0.1)
        raise RuntimeError("no connection")


async def main():
    tmp = tempfile.mkdtemp(); etc = os.path.join(tmp, "etc"); frame = os.path.join(tmp, "frame"); als = os.path.join(tmp, "als")
    stock(etc)
    with open(os.path.join(etc, "led_mute_ring_config.json"), "w") as f:
        json.dump({"cap_color": [{"color": "black", "cap_color_number": 0}], "rgbTable": {"black": [{"pwm": 0.1 + i / 113, "current": 0} for i in range(102)]}}, f)
    with open(frame, "w") as f: f.write("0" * 72 + "\n")
    with open(als, "w") as f: f.write("alsgain=03 alstime=690 capcolor=0\n")
    ring = Echo(tmp, "ring", RING, "hassmic-host", HASSMIC_LED_ROOT=etc, HASSMIC_FAKE_LED=os.path.join(tmp, "leds"),
                HASSMIC_FAKE_FRAME=frame, HASSMIC_FAKE_ALSPARAMS=als)

    ui = os.path.join(tmp, "ui"); bands = os.path.join(tmp, "bands"); band_fd = os.open(bands, os.O_WRONLY | os.O_CREAT | os.O_APPEND)
    with open(ui, "w") as f: f.write(f"#!/bin/sh\nexec {sys.executable} {os.path.abspath(__file__)} --ui 9>>{bands}\n")
    os.chmod(ui, 0o755)
    show = Echo(tmp, "show", SHOW, "hassmic-host-screen", HASSMIC_SCREEN=ui, BANDS="9")
    dials = []                                          # Music Assistant, whose server hangs up at once (still starting)
    async def hang_up(r, w): dials.append(time.monotonic()); w.close()
    ma = await asyncio.start_server(hang_up, "127.0.0.1", MA)
    with open(os.path.join(show.state, "mass"), "w") as f: f.write(f"url=http://127.0.0.1:{MA}\ntoken=x\n")

    ring.start(); show.start()
    try:
        # an animation of Home Assistant's on the live ring; a request on the Show, whose band moves while it thinks
        c = await ring.connect(); _, services = await c.list_entities_services()
        await c.execute_service(next(x for x in services if x.name == "light_ring_animation"), SPIN)
        s = await show.connect(); va = assistant(s)
        read, size = lambda: open(frame).read(), lambda: os.path.getsize(bands)
        async def moving():                             # frames in half a second: different ones on the ring, the band's
            seen, n, end = set(), size(), time.monotonic() + 0.5
            while time.monotonic() < end: seen.add(read()); await asyncio.sleep(0.02)
            return len(seen), size() - n
        await until(lambda: "live: on the ring" in ring.log(), 5); await until(lambda: dials and "screen: up" in show.log(), 10)
        show.wake(); await asyncio.wait_for(va.started.wait(), 5)
        s.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        s.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "nothing"})             # it thinks: a band that never rests
        await until(lambda: "-> THINKING" in show.log().upper(), 5); await asyncio.sleep(0.5)
        n, b = await moving(); known, back = len(dials), time.monotonic()
        check(n > 3 and b > 5 and known, f"before: the ring's animation moves ({n} frames), the Show's band too ({b}), Music Assistant dialed ({known})")

        ring.step(-1200); show.step(-1200)
        await asyncio.sleep(0.3)                        # what was under way as the clock stepped
        n, b = await moving()
        check(n > 3, f"the clock put back by 20 minutes: the ring's animation moves on ({n} frames)")
        check(b > 5, f"  the Show's band too ({b})")

        va = assistant(c); ring.wake(); await asyncio.wait_for(va.started.wait(), 5)
        ring.step(3600); await asyncio.sleep(1)
        check("pipeline timeout" not in ring.log() and not va.stopped, "put forward by an hour during a request: it is not given up")

        # (the wait after the Nth hang-up is 5 s, 10 s, ...: the one under way as the clock stepped ends in its time)
        wait = 5 * 2 ** (known - 1)
        await until(lambda: len(dials) > known, wait + 3 - (time.monotonic() - back))
        check(len(dials) > known, f"Music Assistant tried again after its {wait} s, not 20 minutes later")
        await c.disconnect(); await s.disconnect()
    finally:
        for e in (ring, show): e.proc.terminate()
        for e in (ring, show): e.proc.wait(10)
        ma.close(); os.close(band_fd)
    if check.failed:
        for e in (ring, show): print("     the log's end:\n" + "".join("       " + l for l in e.log().splitlines(True)[-30:]))
    shutil.rmtree(tmp, ignore_errors=True)
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)


if __name__ == "__main__": asyncio.run(main())
