#!/usr/bin/env python3
"""Words and timers on the Echo Show's screen (issue #104): what hassmic tells its screen UI (screen.c; the UI's
words.c draws it) against build/hassmic-host-screen with tests/fake_screen.py's stand-in UI and Home Assistant over the
ESPHome API:
  - "Speech on screen", "Speech stays for", "Timers on screen" on the settings page, off by default (8 s), told to the
    UI as "wo"
  - off: nothing of what was said reaches the UI
  - on: the transcript ("wh") and the reply ("wr") as Home Assistant sends them, "ws" when the Echo is idle again (how
    long ago), a new request clears them; switched off, cleared
  - "<wake word>, stop" to a ringing timer is never shown, and takes what showed away
  - running timers as "tl" from Home Assistant's started and updated events (left, length, paused, the name or the
    length for one without), cancelled and finished ones gone; ringing ones as the face has them ("timers")
  - the screen held on (a day's timeout) while a timer runs or rings, not for a paused one, back to 5 min after
  - the UI's "words clear" (tapped away) clears them in hassmic; its "timer stop" stops a ring; its "timers hide" lets
    the screen sleep until the timers change
  - the screen saver: "Screen sleeps after" and "Clock when idle" told as "ck"; with the clock on and the UI's
    "front 1" (its face in front) the screen is held on (the UI shows the clock when the timeout is up), with an app
    in front it sleeps as before, 0 minutes never
  - Wi-Fi motion for it: "Motion keeps the screen on", "Motion wakes the screen" told as "mo" with the motion, also
    under Wyoming; the band wakes a dark screen as motion starts and holds it while it lasts,
    neither in Do not disturb, nor wakes one the drawer put out (the UI's "slept") until the UI says it is on again
"""
import asyncio, os, random, re, subprocess, sys, tempfile
from aioesphomeapi import VoiceAssistantEventType as Ev, VoiceAssistantTimerEventType as Tm
from esphome_common import check, until, sync, home_assistant, run, rx_stat_file, ROOT

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17201, 17202, 17203, 17204, 17205

ui_dir = tempfile.mkdtemp(); UI_LOG = os.path.join(ui_dir, "ui.log"); fifo = os.path.join(ui_dir, "ui.fifo")
os.mkfifo(fifo)
runner = os.path.join(ui_dir, "ui.sh")
open(runner, "w").write(f"#!/bin/sh\nexec {sys.executable} {ROOT}/tests/fake_screen.py --ui {ui_dir}\n"); os.chmod(runner, 0o755)


def lines(path=None):
    """the text lines the UI got, the band's rows cut out (band <w> + 4 w bytes)"""
    try: b = open(path or UI_LOG, "rb").read()
    except OSError: return []
    out, i = [], 0
    while i < len(b):
        j = b.find(b"\n", i)
        if j < 0: break
        l = b[i:j].decode("utf-8", "replace"); i = j + 1
        out.append(l)
        m = re.fullmatch(r"band (\d+)", l)
        if m: i += 4 * int(m.group(1))
        m = re.fullmatch(r"art (\d+)", l)
        if m: i += int(m.group(1))
    return out


def since(n): return lines()[n:]
def sleeps(e): return ([int(x) for x in re.findall(r"band: the screen sleeps after (\d+) s", e.log())] or [None])[-1]
def last(prefix, ls=None): return ([l for l in (ls if ls is not None else lines()) if l.startswith(prefix)] or [None])[-1]


async def wyoming_motion(e):
    """Wi-Fi motion reaches the screen under Wyoming, where no ESPHome link ever comes: main.c starts the poller, which
    only Home Assistant's first ESPHome link did before (in an Echo of its own: the harness's port probe is such a link)"""
    st = tempfile.mkdtemp(); ulog = os.path.join(st, "ui.log"); ufifo = os.path.join(st, "ui.fifo"); os.mkfifo(ufifo)
    rx, logp = os.path.join(st, "rx_stat"), os.path.join(st, "hassmic.log"); rx_stat_file(rx, 112)
    open(os.path.join(st, "config"), "w").write("wifi_motion=on\n")
    play = os.path.join(st, "play.raw"); open(play, "wb").close()
    own = {k: os.path.join(st, n) for k, n in (("HASSMIC_SETTINGS", "settings"), ("HASSMIC_MDNS_FILE", "mdns"), ("HASSMIC_MODELS", "models"),
                                               ("HASSMIC_ADB_OPEN", "adb-open.root"), ("HASSMIC_LUX", "calibrated_lux"), ("HASSMIC_FAKE_ADDRS", "addrs"),
                                               ("HASSMIC_FAKE_COUNTRY", "country"))}
    open(own["HASSMIC_FAKE_ADDRS"], "w").write("127.0.0.1\n"); open(own["HASSMIC_LUX"], "w").write("67\n")
    proc = subprocess.Popen([f"{ROOT}/build/hassmic-host-screen", "-P", "wyoming", "-p", "17206", "-z", "17207", "-L", "-W", "0",
                             "-o", "0", "-a", "0", "-i", "0"],
                            env=dict(e.env, **own, HASSMIC_STATE=st, HASSMIC_PLAY=play, HASSMIC_FAKE_WIFI=rx, FAKE_UI_LOG=ulog, FAKE_UI_FIFO=ufifo),
                            stderr=open(logp, "w"))
    def told(): return last("mo ", lines(ulog))
    try:
        ok = await until(lambda: told() == "mo 0 0 0", 10)
        check(ok, f"Wyoming: the UI told: {told()}")
        if ok:
            await asyncio.sleep(1)
            for _ in range(60):
                rx_stat_file(rx, random.randint(106, 118)); await asyncio.sleep(0.1)
                if told() == "mo 1 0 0": break
            rx_stat_file(rx, 112)
            ok = told() == "mo 1 0 0"
            check(ok, f"Wyoming: motion told to the UI: {told()}")
        if not ok: print("     the Wyoming Echo's log, last lines:\n" + "".join("       " + l for l in open(logp, errors="replace").readlines()[-30:]))
    finally:
        proc.terminate()
        try: proc.wait(5)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait()


async def request(e, ha, heard, reply):
    """a wake word, then Home Assistant's run: the transcript, the reply, its end"""
    cli, va = ha.cli, ha.va
    va.started.clear(); e.wake()
    await asyncio.wait_for(va.started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": heard})
    if reply is not None:
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"conversation_id": "x", "continue_conversation": "0"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_START, {"text": reply})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(cli)


async def main(e):
    ha = await home_assistant(e); cli = ha.cli
    check(await until(lambda: last("wo ") is not None, 8), f"the UI is told the settings: {last('wo ')}")
    check(last("wo ") == "wo 0 0 8" and e.pv("screen_text") == 0 and e.pv("screen_timers") == 0 and e.pv("screen_text_seconds") == 8,
          f"off by default, 8 s: {last('wo ')}, page {e.pv('screen_text')} {e.pv('screen_timers')} {e.pv('screen_text_seconds')}")

    # off: what was said never reaches the UI
    await request(e, ha, "my secret words", "my secret reply")
    await asyncio.sleep(1)
    check(not any("secret" in l for l in lines()), "off: neither the transcript nor the reply goes to the UI")

    e.page.set(screen_text="on", screen_timers="on", screen_text_seconds=5)
    check(await until(lambda: last("wo ") == "wo 1 1 5", 5), f"switched on from the page: {last('wo ')}")
    n = len(lines())
    await request(e, ha, "turn on the light", "Done, the light is on")
    ok = await until(lambda: last("ws ", since(n)) not in (None, "ws -1"), 5)
    got = [l for l in since(n) if l[:3] in ("wh ", "wr ", "ws ")]
    check(ok and "wh turn on the light" in got and "wr Done, the light is on" in got,
          f"the transcript and the reply as they come, then idle: {got}")
    i_h, i_r = got.index("wh turn on the light"), got.index("wr Done, the light is on")
    check(i_h < i_r and int(got[-1].split()[1]) >= 0, f"in order, idle last: {got[-3:]}")
    # a new request takes them away at once
    n = len(lines())
    ha.va.started.clear(); e.wake(); await asyncio.wait_for(ha.va.started.wait(), 5)
    check(await until(lambda: "wh " in since(n) and "wr " in since(n), 5), f"a new request clears them: {since(n)[-6:]}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)

    # a ringing timer: as the face has it; "<wake word>, stop" ends it and is never shown
    n = len(lines())
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t1", "tea", 60, 0, False)
    check(await until(lambda: last("timers ") == "timers tea", 5), f"ringing: {last('timers ')}")
    await request(e, ha, "stop", None)
    check(await until(lambda: last("timers ") == "timers ", 5), f"stopped: {last('timers ')}")
    await asyncio.sleep(0.5)
    check(not any(l.startswith("wh stop") or l.startswith("wh Stop") for l in since(n)), "the \"stop\" that ended it is not shown")

    # running timers: what is left, the length, paused or not; the name, or the length for one without
    n = len(lines())
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t2", "pizza", 600, 600, True)
    check(await until(lambda: (last("tl ") or "").endswith(" 600 1 pizza"), 5), f"a timer started: {last('tl ')}")
    m = re.fullmatch(r"tl 1 \d+\t(\d+) 600 1 pizza", last("tl ") or "")
    check(m and 595000 <= int(m.group(1)) <= 600000, f"its time left in ms: {last('tl ')}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t3", "", 300, 300, True)
    check(await until(lambda: (last("tl ") or "").startswith("tl 2 ") and (last("tl ") or "").endswith(" 300 1 5 min"), 5),
          f"one without a name: its length: {last('tl ')}")
    check(await until(lambda: sleeps(e) == 86400, 5), f"timers run: the screen held on: sleeps after {sleeps(e)} s")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_UPDATED, "t2", "pizza", 600, 420, False)
    check(await until(lambda: "\t420000 600 0 pizza" in (last("tl ") or ""), 5), f"paused: what is left, as told: {last('tl ')}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_CANCELLED, "t3", "", 300, 300, False)
    check(await until(lambda: sleeps(e) == 300, 5), f"a paused one alone: the screen not held on: sleeps after {sleeps(e)} s")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t3", "", 300, 300, True)
    check(await until(lambda: sleeps(e) == 86400, 5), f"one running again: held on: sleeps after {sleeps(e)} s")
    seq = last("tl ").split("\t")[0].split()[2]                  # the list the UI has
    with open(fifo, "wb") as q: q.write(f"timers hide {int(seq) - 1}\n".encode())   # (an older one: nothing hidden)
    await asyncio.sleep(1.5)
    check(sleeps(e) == 86400, f"tapped away on an older list: still held on: sleeps after {sleeps(e)} s")
    with open(fifo, "wb") as q: q.write(f"timers hide {seq}\n".encode())
    check(await until(lambda: sleeps(e) == 300, 5), f"tapped away on the screen: not held on: sleeps after {sleeps(e)} s")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_UPDATED, "t3", "", 300, 250, True)
    check(await until(lambda: sleeps(e) == 86400, 5), f"a change shows them again: held on: sleeps after {sleeps(e)} s")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_CANCELLED, "t2", "pizza", 600, 420, False)
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t3", "", 300, 0, False)
    check(await until(lambda: (last("tl ") or "").startswith("tl 0 "), 5), f"cancelled and finished: gone: {last('tl ')}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_CANCELLED, "t3", "", 300, 0, False)
    check(await until(lambda: last("timers ") == "timers ", 5), f"its ring gone with it: {last('timers ')}")
    check(await until(lambda: sleeps(e) == 300, 5), f"none left: stock's 5 min again: sleeps after {sleeps(e)} s")
    tls = [l for l in since(n) if l.startswith("tl ")]
    check(len(tls) <= 8, f"told on a change only, not every second: {len(tls)} lines")

    # tapped away on the screen: gone in hassmic too
    await request(e, ha, "what time is it", "It is noon")
    check(await until(lambda: last("wr ") == "wr It is noon", 5), f"shown: {last('wr ')}")
    with open(fifo, "wb") as q: q.write(b"words clear\n")
    check(await until(lambda: last("wh ") == "wh " and last("wr ") == "wr ", 5), f"the UI's words clear: {last('wh ')}, {last('wr ')}")
    # a ring stopped by the UI's Stop
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t4", "eggs", 300, 0, False)
    check(await until(lambda: last("timers ") == "timers eggs", 5), f"ringing: {last('timers ')}")
    with open(fifo, "wb") as q: q.write(b"timer stop\n")
    check(await until(lambda: last("timers ") == "timers ", 5), f"the UI's Stop stops it: {last('timers ')}")

    # off again: what showed goes
    await request(e, ha, "what time is it", "It is noon")
    check(await until(lambda: last("wr ") == "wr It is noon", 5), f"shown: {last('wr ')}")
    e.page.set(screen_text="off")
    check(await until(lambda: last("wo ") == "wo 0 1 5" and last("wh ") == "wh " and last("wr ") == "wr ", 5),
          f"switched off: told, the words cleared: {last('wo ')}, {last('wh ')}, {last('wr ')}")

    # the screen saver: "Screen sleeps after" and "Clock when idle", told as "ck"; the clock on and our own screen in
    # front (the UI's "front"): the screen stays on, the UI counts the timeout and shows the clock; an app in front:
    # dark after the timeout as before; 0 minutes: never either way
    NEVER = 2147483                                              # INT_MAX ms, as the log words it in s
    check(last("ck ") == "ck 0 5" and sleeps(e) == 300, f"off and 5 min by default: {last('ck ')}, sleeps after {sleeps(e)} s")
    e.page.set(screen_sleep_minutes=2)
    check(await until(lambda: last("ck ") == "ck 0 2" and sleeps(e) == 120, 5), f"2 min: {last('ck ')}, sleeps after {sleeps(e)} s")
    e.page.set(screen_clock="on")
    check(await until(lambda: last("ck ") == "ck 1 2", 5), f"the clock on: told {last('ck ')}")
    await asyncio.sleep(1.5)
    check(sleeps(e) == 120, f"the UI has not said our screen is in front: it sleeps as before, after {sleeps(e)} s")
    with open(fifo, "wb") as q: q.write(b"front 1\n")
    check(await until(lambda: sleeps(e) == NEVER, 5), f"our own screen in front: held on, the UI shows the clock: {sleeps(e)} s")
    with open(fifo, "wb") as q: q.write(b"front 0\n")
    check(await until(lambda: sleeps(e) == 120, 5), f"an app in front: dark after 2 min as before: {sleeps(e)} s")
    with open(fifo, "wb") as q: q.write(b"front 1\n")
    check(await until(lambda: sleeps(e) == NEVER, 5), f"our screen again: held on: {sleeps(e)} s")
    e.page.set(screen_clock="off")
    check(await until(lambda: last("ck ") == "ck 0 2" and sleeps(e) == 120, 5), f"the clock off: dark after 2 min: {sleeps(e)} s")
    e.page.set(screen_sleep_minutes=0)
    check(await until(lambda: last("ck ") == "ck 0 0" and sleeps(e) == NEVER, 5), f"0 min: never: {sleeps(e)} s")
    e.page.set(screen_sleep_minutes=5)
    check(await until(lambda: sleeps(e) == 300, 5), f"5 min again: {sleeps(e)} s")

    # Wi-Fi motion for the idle screen: "Motion keeps the screen on" and "Motion wakes the screen", off by default, told
    # as "mo" with whether it moves; motion starting wakes a dark screen (the band), while it lasts the screen is held
    # (userActivity), and its end starts the timeout; neither in Do not disturb
    check(e.pv("screen_motion_keep") == 0 and e.pv("screen_motion_wake") == 0, "the motion settings: off by default")
    e.page.set(wifi_motion="on", screen_motion_keep="on", screen_motion_wake="on")
    check(await until(lambda: last("mo ") == "mo 0 1 1", 5), f"told: {last('mo ')}")
    async def walk():
        for _ in range(60):                                       # someone walking through the path: 6 s at most
            e.rx_stat(random.randint(106, 118)); await asyncio.sleep(0.1)
            if last("mo ") == "mo 1 1 1": break
        e.rx_stat(112)
    e.rx_stat(112); await asyncio.sleep(1)
    await walk()
    check(last("mo ") == "mo 1 1 1", f"motion told to the UI: {last('mo ')}")
    check(await until(lambda: "band: motion wakes the screen" in e.log() and "band: motion keeps the screen on" in e.log(), 3),
          "the band wakes the screen and holds it while it moves")
    check(await until(lambda: last("mo ") == "mo 0 1 1" and "band: motion no more: the timeout from now" in e.log(), 10),
          f"still again (3 s on the PC): told, the timeout from now: {last('mo ')}")
    n = e.log().count("band: motion wakes the screen")
    e.page.set(do_not_disturb="on")
    await walk()
    check(last("mo ") == "mo 1 1 1", f"in Do not disturb the UI still hears it: {last('mo ')}")
    await asyncio.sleep(1.5)
    check(e.log().count("band: motion wakes the screen") == n and e.log().count("band: motion keeps the screen on") == 1,
          "in Do not disturb: no wake, nothing held")
    await until(lambda: last("mo ") == "mo 0 1 1", 10)
    e.page.set(do_not_disturb="off")
    # the drawer's Screen off (the UI's "slept 1"): motion leaves that screen dark until the UI says it is on again
    with open(fifo, "wb") as q: q.write(b"slept 1\n")
    check(await until(lambda: "screen: put out from the drawer" in e.log(), 5), "the drawer's Screen off heard")
    n = e.log().count("band: motion wakes the screen")
    await walk()
    check(await until(lambda: "band: motion, the screen left dark (put out from the drawer)" in e.log(), 3)
          and e.log().count("band: motion wakes the screen") == n, "put out from the drawer: motion leaves it dark")
    await until(lambda: last("mo ") == "mo 0 1 1", 10)
    with open(fifo, "wb") as q: q.write(b"slept 0\n")
    check(await until(lambda: "screen: on again after the drawer's Screen off" in e.log(), 5), "the screen on again: heard")
    await walk()
    check(await until(lambda: e.log().count("band: motion wakes the screen") == n + 1, 3), "on again since: motion wakes it")
    await until(lambda: last("mo ") == "mo 0 1 1", 10)
    await walk()
    check(last("mo ") == "mo 1 1 1", f"moving again: {last('mo ')}")
    wobbling = True
    async def wobble():                                          # on moving while Wi-Fi motion is switched off
        while wobbling:
            e.rx_stat(random.randint(106, 118)); await asyncio.sleep(0.1)
    task = asyncio.ensure_future(wobble())
    e.page.set(wifi_motion="off")
    check(await until(lambda: last("mo ") == "mo 0 1 1", 5), f"Wi-Fi motion off while it moves: not moving: {last('mo ')}")
    wobbling = False; await task; e.rx_stat(112)
    await wyoming_motion(e)

    # the date's language: "Language you speak", told as "lg"; Automatic: the zone's, else none ("-": English)
    e.page.set(speech_language="ro")
    check(await until(lambda: last("lg ") == "lg ro", 5), f"Romanian: told {last('lg ')}")
    e.page.set(speech_language="es", date_language="pt")
    check(await until(lambda: last("lg ") == "lg pt", 5), f"Portuguese date: told {last('lg ')}")
    speech = next(s for s in e.page.state()["settings"] if s["name"] == "speech_language")
    check(speech["choices"][speech["value"]] == "es", "Spanish for the wake word")
    date = next(s for s in e.page.state()["settings"] if s["name"] == "date_language")
    check(date["choices"] == [c for c in speech["choices"] if c != "ja"], f"the date's languages: all but Japanese (no kanji): {date['choices']}")
    e.page.set(date_language="auto")
    check(await until(lambda: last("lg ") == "lg es", 5), f"follow speech again: told {last('lg ')}")
    e.page.set(speech_language="auto")
    check(await until(lambda: last("lg ") != "lg es", 5), f"automatic again: told {last('lg ')}")
    # the zone by its whole name or folder, never by prefix: America/Bahia is Brazil's, America/Bahia_Banderas (tz.c's
    # pick for Mexico's CST6) Mexico's, never Brazil's; America/Argentina/ a folder, America/Chicago only "America/"'s
    # (state/zone written as clock.c keeps it, the setting set to tell it); a zone guessed among those of a rule says no
    # language
    for z, want in (("America/Bahia home BR BR -", "lg pt"), ("America/Bahia_Banderas kept", "lg es"),
                    ("America/Argentina/Buenos_Aires home AR AR -", "lg es"), ("America/Chicago kept", "lg en"),
                    ("America/Bahia guess", "lg -")):
        open(os.path.join(e.state, "zone"), "w").write(z + "\n")
        e.page.set(speech_language="ro"); await until(lambda: last("lg ") == "lg ro", 5)
        e.page.set(speech_language="auto")
        check(await until(lambda: last("lg ") == want, 5), f"time zone {z}: {want} (told {last('lg ')})")


run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT),
    {"HASSMIC_SCREEN": runner, "FAKE_UI_LOG": UI_LOG, "FAKE_UI_FIFO": fifo, "HASSMIC_SCREEN_READY_MS": "5000"},
    log=True, binary="hassmic-host-screen")
