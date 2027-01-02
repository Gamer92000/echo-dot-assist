#!/usr/bin/env python3
"""The clock display (display.c; the Echo Dot 5 with clock) as Home Assistant and the settings file have it, against
build/hassmic-host-clock with stand-ins of an AW21036's files: the entities, the action clock_show, a level of its own and
auto brightness, a running and a ringing timer, a restart keeping it all, and none of it without root's files.  What each
dot shows is tests/unit/display_test.c's."""
import asyncio, os, re, subprocess, sys, tempfile
os.environ.setdefault("HASSMIC_LOG_TOPICS", "all")     # every topic of the log and its words: tests read the detail (logread.h)
from webclient import Browser, wait_port
from aioesphomeapi import APIClient, VoiceAssistantTimerEventType as Tm

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT, WEB = 16994, 28931
NAMES = {"clock_display", "clock_brightness", "clock_face", "clock_timers", "clock_12h", "clock_auto_brightness"}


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
    tmp = tempfile.mkdtemp(); state = os.path.join(tmp, "state"); leds = os.path.join(tmp, "leds"); os.makedirs(state)
    for n in range(3):
        d = f"{leds}/aw21036:frame_{n}"; os.makedirs(d + "/device")
        for f, t in (("frame", ""), ("brightness", "9"), ("device/whitebalance", "1 1 1")): open(f"{d}/{f}", "w").write(t + "\n")
    lux = os.path.join(tmp, "lux"); open(lux, "w").write("0\n")
    env = dict(os.environ, HASSMIC_FAKE_DISPLAY=leds, HASSMIC_LED_ROOT=tmp, HASSMIC_LUX=lux, HASSMIC_STATE=state, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw",
               HASSMIC_PLAY=os.path.join(tmp, "play.raw"), HASSMIC_MDNS_FILE=os.path.join(tmp, "mdns"), HASSMIC_FAKE_ADDRS=os.path.join(tmp, "addrs"),
               HASSMIC_ARB_ADDR="127.255.255.255", HASSMIC_MODELS=os.path.join(tmp, "models"))
    open(env["HASSMIC_FAKE_ADDRS"], "w").write("127.0.0.1\n"); open(os.path.join(state, "adopted"), "w").write("ha\n")
    open(env["HASSMIC_PLAY"], "wb").close()
    frames = lambda: [open(f"{leds}/aw21036:frame_{n}/frame").read().split("\n")[0] for n in range(3)]
    bright = lambda: [open(f"{leds}/aw21036:frame_{n}/brightness").read().split("\n")[0] for n in range(3)]
    dark = lambda: frames() == ["0" * 72] * 3
    lit = lambda: "".join(frames()).count("6f")                 # no table here: 111 a dot
    conf = lambda: dict(l.strip().split("=", 1) for l in open(os.path.join(state, "config")) if "=" in l)
    logs = []

    def start(**more):
        logs.append(os.path.join(tmp, f"log{len(logs)}"))
        return subprocess.Popen([f"{ROOT}/build/hassmic-host-clock", "-P", "esphome", "-p", str(PORT), "-n", "Echo Dot", "-W", str(WEB), "-a", "0", "-z", "0", "-o", "0"],
                                env=dict(env, **more), stderr=open(logs[-1], "w"))

    async def connect():
        for _ in range(100):
            try:
                c = APIClient("127.0.0.1", PORT, None); await c.connect(login=True); break
            except Exception: await asyncio.sleep(0.1)
        ents, services = await c.list_entities_services()
        c.now = {}; c.subscribe_states(lambda s: c.now.__setitem__(s.key, getattr(s, "state", None)))
        c.key = {e.object_id: e.key for e in ents}
        c.val = lambda n: c.now.get(c.key[n])
        c.svc = {s.name: s for s in services}
        return c

    proc = start()
    try:
        c = await connect()
        check(NAMES <= set(c.key) and {n for n in c.key if n.startswith("clock")} == NAMES and "clock_show" in c.svc, f"the clock's entities and action ({sorted(n for n in c.key if 'clock' in n)})")
        check(await until(lambda: lit() > 10 and len(set(bright())) == 1), "the time is drawn")
        check(await until(lambda: c.val("clock_auto_brightness") is True and c.val("clock_brightness") == 100), "auto at first, the owner's level 100")
        low = int(bright()[0]); check(low == 77, f"a dark room: the darkest level, 30 % ({low})")
        open(lux, "w").write("2000\n"); check(await until(lambda: bright() == ["255"] * 3), "a bright room: all of it")

        c.number_command(c.key["clock_brightness"], 40)
        check(await until(lambda: c.val("clock_auto_brightness") is False and c.val("clock_brightness") == 40 and bright() == ["102"] * 3), f"a level of its own: auto off ({bright()})")
        check(await until(lambda: conf().get("clock_brightness") == "40" and conf().get("clock_auto_brightness") == "off"), "kept")
        c.switch_command(c.key["clock_auto_brightness"], True)
        check(await until(lambda: c.val("clock_auto_brightness") is True and bright() == ["255"] * 3) and c.val("clock_brightness") == 40, "auto again: the owner's 40 stands")
        c.number_command(c.key["clock_brightness"], 40)

        c.switch_command(c.key["clock_display"], False); check(await until(lambda: dark() and bright() == ["0"] * 3), "off: dark")
        c.switch_command(c.key["clock_display"], True); check(await until(lambda: lit() > 10), "on again")

        await c.execute_service(c.svc["clock_show"], {"text": "8", "hold": 2})
        check(await until(lambda: lit() == 16), f"clock_show: an 8, 16 dots ({lit()})")
        check(await until(lambda: lit() not in (0, 16), 4), "gone after its 2 s")
        await c.execute_service(c.svc["clock_show"], {"text": "21 bogus", "hold": 2})
        check(await until(lambda: "nothing it can show from character 4 of the text on" in open(logs[-1]).read()) and "bogus" not in open(logs[-1]).read(), "a text it cannot show: said where, without the text")
        await c.execute_service(c.svc["clock_show"], {"text": "8", "hold": 0})
        c.select_command(c.key["clock_face"], "Time and temperature")
        check(await until(lambda: lit() == 16, 11) and await until(lambda: lit() not in (0, 16), 11), "the face Time and temperature: the text kept and the time in turns")
        c.select_command(c.key["clock_face"], "Time"); await until(lambda: lit() not in (0, 16))

        c.subscribe_voice_assistant(handle_start=lambda *a: asyncio.sleep(0, 0), handle_stop=lambda *a: asyncio.sleep(0), handle_audio=None)
        c.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t1", "tea", 3, 3, True)
        # 00:01: three zeros of 14, a colon's 2 dots, a 1 of 5 and the timer's dot
        check(await until(lambda: lit() == 50, 4), f"a running timer counts ({lit()})")
        c.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t1", "tea", 3, 0, False)
        check(await until(lambda: lit() == 59, 3) and await until(lambda: lit() == 1, 6), "a ringing one pulses 00:00, its dot steady")
        c.switch_command(c.key["clock_timers"], False)
        await asyncio.sleep(1.2); seen = []
        for _ in range(25): seen.append(lit() in (0, 1, 59)); await asyncio.sleep(0.1)
        check(not any(seen), "Timers on the clock off: the time while it rings, no pulse")
        c.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_CANCELLED, "t1", "tea", 3, 0, False)
        os.rename(lux, lux + ".gone")                       # a sensor that does not answer as a setting is saved
        c.switch_command(c.key["clock_12h"], True); await until(lambda: conf().get("clock_12h") == "on")
        check(conf().get("clock_auto_brightness") == "off", "the light sensor's file gone: auto's setting kept all the same")
        os.rename(lux + ".gone", lux)
        await c.disconnect(); proc.terminate(); proc.wait()
        check(dark(), "ended by SIGTERM: dark, no time that stands still")

        proc = start()
        c = await connect()
        check(await until(lambda: c.val("clock_12h") is True) and c.val("clock_timers") is False and c.val("clock_brightness") == 40 and c.val("clock_auto_brightness") is False,
              "all of it after a restart")
        check(await until(lambda: bright() == ["102"] * 3), "and its level")
        await c.disconnect(); proc.terminate(); proc.wait()

        # switched off: not a dot from the start on
        cfg = open(os.path.join(state, "config")).read().replace("clock_display=on", "clock_display=off"); open(os.path.join(state, "config"), "w").write(cfg)
        for n in range(3): open(f"{leds}/aw21036:frame_{n}/frame", "w").write("0" * 72 + "\n")
        proc = start(); lights = 0
        for _ in range(300): lights += not dark(); await asyncio.sleep(0.005)
        check(lights == 0 and "clock display: the time is" in open(logs[-1]).read(), "switched off before the start: never lit")
        proc.terminate(); proc.wait()

        # an import with auto before the level: auto all the same
        open(os.path.join(state, "preset"), "w").write("clock_display=on\nclock_auto_brightness=on\nclock_brightness=20\n")
        proc = start()
        # The level is saved before auto. Read both from one snapshot after the import finishes.
        applied = await until(lambda: os.path.exists(os.path.join(state, "preset.applied")))
        saved = conf()
        check(applied and saved.get("clock_brightness") == "20" and saved.get("clock_auto_brightness") == "on",
              "a preset naming auto before the level: auto on, the level kept")
        # an export names the level only where it is what shows: setting it on another Echo would end the auto there
        wait_port(WEB); b = Browser(WEB); check(b.login_with_button(proc), "the page: logged in")
        exported = lambda: {l.split("=")[0]: l.split("=")[1] for l in b.call("GET", "/api/export")[2].decode().splitlines() if l.startswith("clock_")}
        got = exported(); check(got.get("clock_auto_brightness") == "on" and "clock_brightness" not in got, f"an export with auto on: without the level ({got})")
        b.set(clock_auto_brightness="off"); got = exported()
        check(got.get("clock_auto_brightness") == "off" and got.get("clock_brightness") == "20", "with auto off: with it")
        proc.terminate(); proc.wait()

        # nobody set the clock since boot: dashes until somebody does; the darkest level set on the page
        src = os.path.join(tmp, "from"); open(src, "w").close(); open(lux, "w").write("0\n")
        proc = start(HASSMIC_CLOCK_FROM=src); wait_port(WEB)       # (the browser let in above)
        check(await until(lambda: lit() == 18) and "the time is" not in open(logs[-1]).read(), f"the clock not set: dashes ({lit()})")
        b.set(clock_auto_brightness="on"); b.set(clock_darkest=10)
        check(await until(lambda: bright() == ["26"] * 3) and conf().get("clock_darkest") == "10" and conf().get("clock_auto_brightness") == "on", f"the darkest level: 10 % in the dark ({bright()})")
        check(exported().get("clock_darkest") == "10", "and exported")
        open(src, "w").write("ha\n"); check(await until(lambda: lit() not in (0, 18) and "clock display: the time is" in open(logs[-1]).read()), "set: the time")
        proc.terminate(); proc.wait()
        # the firmware empties the zone at every boot: the last one to root at the start, dashes while it is not set
        open(os.path.join(state, "zone"), "w").write("Europe/Berlin home DE DE DE\n")
        proc = start(HASSMIC_TIMEZONE=""); tz = os.path.join(state, "timezone")
        check(await until(lambda: lit() == 18 and os.path.exists(tz)) and open(tz).read() == "Europe/Berlin\n", "no zone after a boot: the last one handed to root, dashes until it is set")
        proc.terminate(); proc.wait(); os.unlink(tz)
        proc = start(HASSMIC_TIMEZONE="Europe/Paris"); check(await until(lambda: lit() not in (0, 18)) and not os.path.exists(tz), "a zone that is set: left alone")
        proc.terminate(); proc.wait()

        proc = start(HASSMIC_FAKE_DISPLAY=os.path.join(tmp, "nowhere"))
        c = await connect()
        check(not any(n.startswith("clock_") for n in c.key) and "clock_show" not in c.svc, "no driver's files: no clock settings, no action")
        was = {k: v for k, v in conf().items() if k.startswith("clock_")}; mute = "mute"
        before = os.stat(os.path.join(state, "config")).st_mtime_ns; c.switch_command(c.key[mute], True)
        check(await until(lambda: os.stat(os.path.join(state, "config")).st_mtime_ns != before) and len(was) == 7 and {k: v for k, v in conf().items() if k.startswith("clock_")} == was,
              "another setting saved meanwhile: the clock's stay in the file")
        await c.disconnect()
        for l in logs:
            check(not re.search(r"Sanitizer|runtime error", open(l).read()), "no complaint in the log")
    finally:
        proc.kill()
        if check.failed: print(open(logs[-1]).read()[-3000:])
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)


asyncio.run(main())
