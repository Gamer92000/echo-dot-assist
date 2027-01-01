#!/usr/bin/env python3
"""Home Assistant's side of the ESPHome native API against build/hassmic-host (tests/esphome_common.py): the wake sound
as a select, Off, On or Automatic (issue #313: wakeauto.c, the sound only when nothing is said within 1 s of the wake
word).  The capture, looped: a talker's syllables for 2.5 s at -48 dBFS, then the room for 5 s.  The PC's wake word
(SIGUSR1) is the last 0.6 s of it, so it is sent where the loop has what the run is about (at()).  Each run is judged by
what Home Assistant got after the lead-in, which starts where the word ended: the talker in its first 0.7 s, no sound;
nothing in its first 1.1 s, the sound once the second is over, the run going on.  Waking again until both were seen."""
import asyncio, math, os, random, re, struct, tempfile
from aioesphomeapi import SelectInfo, SelectState, VoiceAssistantEventType as Ev
from esphome_common import check, until, sync, home_assistant, run, LEAD_IN
from webclient import cap_pos

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17261, 17262, 17263, 17264, 17265
TALKER, ROOM = 2.5, 5.0


def capture(path):
    rnd, out = random.Random(1), []
    a = 32768 * 10 ** (-48 / 20) * 2 / math.sqrt(0.75)
    for i in range(int(TALKER * 16000)):                # a 4 Hz envelope on a tone (tests/unit/wakeauto_test.c)
        t = i / 16000; env = 0.5 + 0.5 * math.sin(2 * math.pi * 4 * t)
        out.append(max(-32768, min(32767, int(a * env * env * math.sin(2 * math.pi * 220 * t) + rnd.uniform(-8, 8)))))
    out += [int(rnd.uniform(-8, 8)) for _ in range(int(ROOM * 16000))]
    with open(path, "wb") as f: f.write(struct.pack(f"<{len(out)}h", *out))


def power(x, hz):                                        # Goertzel, as dBFS of a sine
    k = 2 * math.cos(2 * math.pi * hz / 16000); s1 = s2 = 0.0
    for y in x: s1, s2 = y + k * s1 - s2, s1
    return 10 * math.log10((s1 * s1 + s2 * s2 - k * s1 * s2) * 2 / len(x) ** 2 / 32768 ** 2 + 1e-12)

def blips(b):                                           # 50 ms frames of b with the PC's wake sound in them (880 + 1320 Hz)
    v = struct.unpack(f"<{len(b) // 2}h", b[:len(b) // 2 * 2])
    return sum(1 for i in range(0, len(v) - 799, 800) if max(power(v[i:i + 800], 880), power(v[i:i + 800], 1320)) > -60)

def talker_at(b):                                       # seconds into b of the first 50 ms with the talker's pitch, or None
    v = struct.unpack(f"<{len(b) // 2}h", b[:len(b) // 2 * 2])
    for i in range(0, len(v) - 799, 800):
        p = power(v[i:i + 800], 220)
        if p > -60 and p > power(v[i:i + 800], 1500) + 15: return i / 16000
    return None


def wake_level(log):                                    # the last wake word's level and the room's, as hassmic logged them
    m = re.findall(r"wake: level (-?[\d.]+) dBFS over noise (-?[\d.]+) dBFS", log)
    return (float(m[-1][0]), float(m[-1][1])) if m else (None, None)


async def at(e, lo, hi):
    """until the capture is LO to HI s into its loop, the last wake sound's echo gone: in what comes before a word it
    passed for the room's level"""
    await asyncio.sleep(1)
    size = int((TALKER + ROOM) * 32000)
    await until(lambda: lo * 32000 <= (cap_pos(e.proc.pid, cap) or 0) % size < hi * 32000, 2 * (TALKER + ROOM))

BEGINS, QUIET = (0.45, 0.65), (3.5, 4.5)                 # the word: the talker's first syllables after the room; nobody any more


async def main(e):
    ha = await home_assistant(e)
    c, va, by = ha.cli, ha.va, ha.by
    ws = by.get("wake_sound")
    check(isinstance(ws, SelectInfo) and ws.options == ["Off", "On", "Automatic"] and int(ws.entity_category) == 1,
          f"the wake sound is a select in Home Assistant: {type(ws).__name__} {getattr(ws, 'options', None)}")
    await until(lambda: ha.last(ws.key, SelectState) is not None)
    check(ha.last(ws.key, SelectState) == "On" and e.pv("wake_sound") == 1, "an Echo whose settings are from before stays On (a new one: Automatic, fake_web_sounds.py)")
    c.select_command(ws.key, "Automatic")
    await until(lambda: ha.last(ws.key, SelectState) == "Automatic")
    check(e.conf().get("wake_sound") == "auto" and e.pv("wake_sound") == 2, f"Automatic from Home Assistant, kept: {e.conf().get('wake_sound')}")
    e.page.set(wake_sound="off"); await until(lambda: ha.last(ws.key, SelectState) == "Off")
    check(ha.last(ws.key, SelectState) == "Off", "Off from the page reaches Home Assistant")
    e.page.set(wake_sound="true"); await until(lambda: e.conf().get("wake_sound") == "on")
    check(e.conf().get("wake_sound") == "on", "a switch's word (true) still taken: On")
    e.page.set(wake_sound="auto"); await until(lambda: ha.last(ws.key, SelectState) == "Automatic")

    seen = set()
    for attempt in range(6):
        if seen == {"speech", "pause"}: break
        log = e.log(); n_dec = len(re.findall(r"wake sound: (nothing said|speech followed)", log)); n_ear = log.count("earcon: ")
        await at(e, *(QUIET if "speech" in seen else BEGINS))
        va.started.clear(); va.mic.clear(); va.stopped.clear()
        e.wake()
        await asyncio.wait_for(va.started.wait(), 5)
        await until(lambda: len(re.findall(r"wake sound: (nothing said|speech followed)", e.log())) > n_dec, 5)
        log = e.log(); dec = re.findall(r"wake sound: (nothing said|speech followed)", log)[n_dec:]
        before = log[:log.rfind("wake sound: ")].count("earcon: ")
        check(len(dec) == 1 and before == n_ear, f"run {attempt}: one decision, no sound before it ({dec}, {before - n_ear} sounds)")
        await until(lambda: len(va.mic) >= LEAD_IN + int(1.3 * 32000), 10)
        t = talker_at(bytes(va.mic[LEAD_IN:LEAD_IN + int(1.3 * 32000)]))
        if dec[0] == "speech followed":
            await asyncio.sleep(1)
            check(t is not None and t < 1.0 and e.log().count("earcon: ") == n_ear,
                  f"run {attempt}: speech after the word (the talker at {t} s): no sound")
            if t is not None and t < 0.7: seen.add("speech")
        else:
            await until(lambda: e.log().count("earcon: ") > n_ear, 3)
            lv, room = wake_level(e.log())
            if t is not None and t < 0.7 and lv is not None and lv - room < 3:
                # the word came after 2 s of the talker straight on, and the room's level had become the talker's: no
                # speech over it, rightly (a TV that talks on does the same); not a case to judge, wake again (CI)
                print(f"(run {attempt}: the word within the talker, the room's level its own ({lv} over {room}): not judged)")
                c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
                c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(c); continue
            check((t is None or t > 0.9) and e.log().count("earcon: ") == n_ear + 1,
                  f"run {attempt}: nothing said after the word (the talker at {t} s): the sound, once")
            n = len(va.mic); await asyncio.sleep(0.5)
            check(not va.stopped and len(va.mic) > n, f"run {attempt}: the run listens on after the sound: {va.stopped}, {len(va.mic) - n} bytes")
            if t is None or t > 1.1: seen.add("pause")
            # its echo (HASSMIC_FAKE_ECHO) not in what Home Assistant gets: there its VAD took it for speech and ended
            # the run on the quiet after it ("nothing said", Dot 4)
            await asyncio.sleep(1)
            check(blips(bytes(va.mic[LEAD_IN:])) == 0 and "silence to Home Assistant" in e.log(),
                  f"run {attempt}: the sound's echo kept from Home Assistant ({blips(bytes(va.mic[LEAD_IN:]))} frames of it)")
        c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
        c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        await sync(c)
    check(seen == {"speech", "pause"}, f"both seen: {sorted(seen)}")

    # On: the sound at once, as before
    e.page.set(wake_sound="on"); await until(lambda: ha.last(ws.key, SelectState) == "On")
    # The word where the talker begins: one in the room's part has the room's level, and the sound's echo after it
    # (HASSMIC_FAKE_ECHO, louder than such a "word") passes for the word's tail, which the replay then leaves out
    # (wordtail.c: "400 ms ... (a pause)"; CI).  A real word is over the room: woken again until one is
    for attempt in range(4):
        await at(e, *BEGINS)
        n_ear = e.log().count("earcon: ")
        va.started.clear(); va.mic.clear(); va.stopped.clear()
        e.wake()
        await asyncio.wait_for(va.started.wait(), 5)
        await until(lambda: e.log().count("earcon: ") > n_ear, 3)
        lv, room = wake_level(e.log())
        if lv is not None and lv - room >= 3: break
        c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
        c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        await sync(c)
    check(lv is not None and lv - room >= 3, f"On: a word over the room ({lv} over {room} dBFS)")
    check(e.log().count("earcon: ") == n_ear + 1 and "wake sound: after" not in e.log()[-2000:], "On: the sound at once, no wait")
    await asyncio.sleep(1.5)
    check(blips(bytes(va.mic[LEAD_IN:])) > 0, f"On: its echo in Home Assistant's audio as before ({blips(bytes(va.mic[LEAD_IN:]))} frames; people may be talking over it)")
    c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(c)

if __name__ == "__main__":
    cap = tempfile.mktemp(suffix=".raw"); capture(cap)
    try: run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT), {"HASSMIC_CAP": cap, "HASSMIC_FAKE_KEYWORD": "1", "HASSMIC_FAKE_ECHO": "90:-20"}, log=True)
    finally: os.unlink(cap)
