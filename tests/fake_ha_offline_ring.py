#!/usr/bin/env python3
"""The ring while Home Assistant is away (main.c offline_tick, setting offline_ring, discussion #498) against
build/hassmic-host, by what goes to ledctrl (HASSMIC_FAKE_LED): off by default, shown once the voice assistant's link has
been gone for a while (HASSMIC_OFFLINE_MS), taken off at once as it is back, before any other pattern of the Echo's own
and not beside one, never while muted, in do not disturb or before the Echo is set up."""
import asyncio, os, signal, subprocess, sys, tempfile
os.environ.setdefault("HASSMIC_LOG_TOPICS", "all")     # every topic of the log and its words: tests read the detail (logread.h)
from webclient import Browser, wait_port
from aioesphomeapi import APIClient

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT, WEB, WAIT = 16997, 28931, 1.5
RED = "anim_start_error_looping"


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: check.failed = True
check.failed = False


async def until(cond, timeout=5.0):
    end = asyncio.get_running_loop().time() + timeout
    while not cond() and asyncio.get_running_loop().time() < end:
        await asyncio.sleep(0.02)
    return cond()


async def main():
    tmp = tempfile.mkdtemp(); state = os.path.join(tmp, "state"); leds = os.path.join(tmp, "led"); os.makedirs(state)
    env = dict(os.environ, HASSMIC_FAKE_LED=leds, HASSMIC_LED_ROOT=tmp, HASSMIC_STATE=state, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw",
               HASSMIC_PLAY=os.path.join(tmp, "play.raw"), HASSMIC_MDNS_FILE=os.path.join(tmp, "mdns"), HASSMIC_FAKE_ADDRS=os.path.join(tmp, "addrs"),
               HASSMIC_ARB_ADDR="127.255.255.255", HASSMIC_MODELS=os.path.join(tmp, "models"), HASSMIC_OFFLINE_MS=str(int(WAIT * 1000)))
    open(env["HASSMIC_FAKE_ADDRS"], "w").write("127.0.0.1\n"); open(env["HASSMIC_PLAY"], "wb").close()
    adopted = os.path.join(state, "adopted"); open(adopted, "w").write("ha\n")

    def start():
        open(leds, "w").close()
        return subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", str(PORT), "-n", "Echo Dot", "-W", str(WEB), "-a", "0", "-z", "0", "-o", "0"],
                                env=env, stderr=open(os.path.join(tmp, "log"), "a"))
    log = lambda: [tuple(l.split()) for l in open(leds).read().splitlines()]
    sets = lambda: log().count(("-s", RED))

    def on():                                               # the red as it stands after the calls so far
        ops = [op for op, n in log() if n == RED]
        return bool(ops) and ops[-1] == "-s"

    async def link(voice=True):
        for _ in range(100):
            try: c = APIClient("127.0.0.1", PORT, None); await c.connect(login=True); break
            except Exception: await asyncio.sleep(0.1)
        if voice: c.subscribe_voice_assistant(handle_start=lambda *a: asyncio.sleep(0, 0), handle_stop=lambda *a: asyncio.sleep(0), handle_audio=None)
        return c

    now = asyncio.get_running_loop().time
    proc = start()
    try:
        wait_port(WEB); b = Browser(WEB); check(b.login_with_button(proc), "the page: logged in")
        await asyncio.sleep(WAIT + 1)
        check(sets() == 0, "off by default: nothing on the ring without Home Assistant")
        b.set(offline_ring="on")
        check(await until(on, 1), "switched on while it is away: red")
        check("offline_ring=on" in open(os.path.join(state, "config")).read() and "offline_ring=on" in b.call("GET", "/api/export")[2].decode(), "kept, and exported")

        c = await link(voice=False); await asyncio.sleep(0.6)
        check(on(), "a client without a voice assistant: still red")
        await c.disconnect(); c = await link()
        check(await until(lambda: not on(), 1), "Home Assistant is back: off")
        await asyncio.sleep(WAIT + 0.8); check(not on(), "and stays off")
        await c.disconnect(); t = now()
        check(await until(on, WAIT + 2) and now() - t >= WAIT - 0.1, f"gone: red after the wait ({now() - t:.1f} s)")

        open(leds, "w").close(); proc.send_signal(signal.SIGUSR1)
        check(await until(lambda: ("-s", "anim_start_error_short") in log(), 3), "the wake word without Home Assistant: the error")
        l = log(); check(l.index(("-u", RED)) < l.index(("-s", "anim_start_error_short")), f"the red went before it ({l})")
        check(await until(on, 4), "and is back after it")

        b.set(mute="on"); check(await until(lambda: ("-s", "mics-off_on") in log() and not on(), 2), "muted: the mute ring alone")
        n = sets(); await asyncio.sleep(1.5); check(sets() == n, "nothing of it while muted")
        b.set(mute="off"); check(await until(on, 4), "unmuted: red again")
        b.set(do_not_disturb="on"); check(await until(lambda: not on(), 2), "do not disturb: off")
        await asyncio.sleep(1); check(not on(), "and stays off")
        b.set(do_not_disturb="off"); check(await until(on, 2), "do not disturb off: red again")
        b.set(offline_ring="off"); check(await until(lambda: not on(), 1), "switched off: off at once")
        b.set(offline_ring="on"); await until(on, 1)
        proc.kill(); proc.wait()

        proc = start()
        check(await until(lambda: ("-u", RED) in log()), "started again: what the last run left on is taken off")
        t = now(); check(not on() and await until(on, WAIT + 3), "and the wait begins anew")
        proc.terminate(); proc.wait()

        os.remove(adopted); proc = start()
        check(await until(lambda: ("-s", "setup-mode") in log()), "not set up: the setup spinner")
        await asyncio.sleep(WAIT + 1); check(sets() == 0, "and no red beside it")
    finally:
        proc.kill(); proc.wait()
    if check.failed: print(open(os.path.join(tmp, "log")).read()[-4000:])
    return check.failed


if __name__ == "__main__":
    sys.exit(1 if asyncio.run(main()) else 0)
