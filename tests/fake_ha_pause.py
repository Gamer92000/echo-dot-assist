#!/usr/bin/env python3
"""Home Assistant's side of the ESPHome native API against build/hassmic-host (tests/esphome_common.py): "Wake word in
the request" with a pause after the word, shortened (pausemove.c, issue #349).  The capture, looped (12 s): a "word" at 220 Hz
(1.0-1.5 s), a pause of 1.2 s, a "command" at 440 Hz (2.7-3.7 s); then the word again (4.0-4.5 s) with its command
right after it, said in one breath (4.55-5.3 s); and the word with a pause of 2.4 s (6.0-6.5, 8.9-9.9 s), in which
Automatic's wake sound plays; the room around them.  The PC's wake word waits for its place in the
loop (HASSMIC_FAKE_WAKE_PHASE) and has a level (HASSMIC_FAKE_KEYWORD), as Pryon's.  What Home Assistant gets after the
lead-in, in 20 ms frames: with the pause, in order, the pause about 0.5 s long (also with noise reduction); in one
breath, as it was said.  Neither when Home Assistant takes the word's audio itself (WAKE_WORD_AUDIO), nor with the
setting off."""
import asyncio, math, os, random, re, struct, tempfile
from aioesphomeapi import VoiceAssistantEventType as Ev
from esphome_common import check, until, sync, home_assistant, run, LEAD_IN

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17291, 17292, 17293, 17294, 17295
R, LOOP = 16000, 12.0
WORD, CMD = (1.0, 1.5), (2.7, 3.7)                      # the pause: 1.2 s
WORD2, CMD2 = (4.0, 4.5), (4.55, 5.3)                   # one breath: 50 ms between
WORD3, CMD3 = (6.0, 6.5), (8.9, 9.9)                    # 2.4 s: Automatic's sound, 1 s after the word, in it
# the PC's word: the last 0.6 s before SIGUSR1's block, ending 128 ms before it (main.c): at a block (800 samples) that
# puts its end within 30 ms after the word's
PHASE, PHASE2, PHASE3 = 26400, 74400, 106400                            # word ends at 24352 (1.522 s), 72352 (4.522 s)


def capture(path):
    rnd = random.Random(1); out = [int(rnd.uniform(-8, 8)) for _ in range(int(LOOP * R))]
    def tone(span, hz):                                 # syllables that never fall silent within (no pause in a word)
        a = 32768 * 10 ** (-40 / 20) * math.sqrt(2)
        for i in range(int(span[0] * R), int(span[1] * R)):
            t = i / R; env = 0.6 + 0.4 * math.sin(2 * math.pi * 4 * t)
            out[i] += int(a * env * math.sin(2 * math.pi * hz * t))
    tone(WORD, 220); tone(CMD, 440); tone(WORD2, 220); tone(CMD2, 440); tone(WORD3, 220); tone(CMD3, 440)
    with open(path, "wb") as f: f.write(struct.pack(f"<{len(out)}h", *out))


def power(x, hz):                                       # Goertzel, as dBFS of a sine
    k = 2 * math.cos(2 * math.pi * hz / 16000); s1 = s2 = 0.0
    for y in x: s1, s2 = y + k * s1 - s2, s1
    return 10 * math.log10((s1 * s1 + s2 * s2 - k * s1 * s2) * 2 / len(x) ** 2 / 32768 ** 2 + 1e-12)

def frames(b):                                          # each 20 ms after the lead-in: "w" the word, "c" the command, "." neither
    v = struct.unpack(f"<{len(b) // 2}h", b[:len(b) // 2 * 2]); out = ""
    for i in range(0, len(v) - 319, 320):
        w, c = power(v[i:i + 320], 220), power(v[i:i + 320], 440)
        out += "w" if w > -50 and w > c + 10 else "c" if c > -50 and c > w + 10 else "."
    return out

def spans(f, ch):                                       # seconds of the first run of ch frames: its start and end
    if ch not in f: return None, None
    i = f.index(ch); j = i
    while j < len(f) and f[j] == ch: j += 1
    return i * 0.02, j * 0.02


async def one(e, ha, phase, n_log):
    """a run woken at phase; (frames of what HA got after the lead-in, the log since)"""
    va, c = ha.va, ha.cli
    open(e.phase, "w").write(f"{int(LOOP * R)} {phase}\n")
    va.started.clear(); va.mic.clear(); va.stopped.clear()
    e.wake()
    await asyncio.wait_for(va.started.wait(), 10)
    await until(lambda: len(va.mic) >= LEAD_IN + int(3.5 * 32000), 15)
    c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
    c.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(c); await asyncio.sleep(0.3)
    return frames(bytes(va.mic[LEAD_IN:LEAD_IN + int(3.5 * 32000)])), e.log()[n_log:]


async def main(e):
    e.phase = e.env["HASSMIC_FAKE_WAKE_PHASE"]
    ha = await home_assistant(e)
    e.page.set(wake_word_in_request="on")
    e.page.set(wake_sound="on")
    # the wake sound On plays inside this pause: our own sound counts as voice (pausemove.h), the pause stays
    # as it was said; the shortening is what a pause without the sound gets: Off from here on
    f, log = await one(e, ha, PHASE, len(e.log()))
    (w0, w1), (c0, c1) = spans(f, "w"), spans(f, "c")
    print(f"sound:   {f}")
    check("the pause after it shortened" not in log and w1 is not None and c0 is not None and c0 - w1 >= 1.0,
          f"the wake sound in the pause: nothing left out, {c0 and w1 and round(c0 - w1, 2)} s to the command as said")
    e.page.set(wake_sound="off")

    # the pause: the word, the pause shortened to about 0.5 s, the command; in order, both whole
    f, log = await one(e, ha, PHASE, len(e.log()))
    m = re.search(r"wake word in the request: the pause after it shortened by (\d+) ms", log)
    (w0, w1), (c0, c1) = spans(f, "w"), spans(f, "c")
    print(f"pause:   {f}")
    check(m and 550 <= int(m.group(1)) <= 750, f"the pause shortened: {m and m.group(1)} ms left out")
    r = re.search(r"a pause after the word is shortened \(room (-?\d+) dBFS, sure of the room under (-?\d+)\)", log)   # the capture's: -79, under -75
    check(r and int(r.group(1)) == -75 and int(r.group(2)) == -72,
          f"the room's floor from the ring before the word, -75 dBFS at least, sure of the room 3 dB over it: {r and r.groups()}")
    check(w0 is not None and w0 <= 0.3 and f[:int(w0 / 0.02)].count("c") == 0, f"in order: the word first, from {w0} s after the lead-in")
    check(c0 is not None and w1 is not None and 0.4 <= c0 - w1 <= 0.6, f"about 0.5 s of the pause between word and command: {c0 and w1 and round(c0 - w1, 2)} s")
    check(w1 is not None and c1 is not None and w1 - w0 >= 0.45 and c1 - c0 >= 0.95,
          f"the word and the command whole: {w1 and round(w1 - w0, 2)} s, {c1 and round(c1 - c0, 2)} s")

    # the same with noise reduction (RNNoise delays the stream by about a frame against the capture: within the margins)
    e.page.set(noise_reduction="medium")
    f, log = await one(e, ha, PHASE, len(e.log()))
    m = re.search(r"wake word in the request: the pause after it shortened by (\d+) ms", log)
    r = re.search(r"\(room (-?\d+) dBFS", log)
    (w0, w1), (c0, c1) = spans(f, "w"), spans(f, "c")
    print(f"denoise: {f}, room {r and r.group(1)} dBFS")
    check(m and 550 <= int(m.group(1)) <= 750 and w0 is not None and w0 <= 0.3 and c0 is not None and 0.4 <= c0 - w1 <= 0.6
          and w1 - w0 >= 0.45 and c1 - c0 >= 0.95,
          f"with noise reduction: {m and m.group(1)} ms left out, the word from {w0} s, {c0 and w1 and round(c0 - w1, 2)} s to the command")
    e.page.set(noise_reduction="off")

    # Automatic: its sound plays 1 s into the pause, Home Assistant gets silence for it, and the pause is shortened
    # through it and on to the command
    e.page.set(wake_sound="auto")
    f, log = await one(e, ha, PHASE3, len(e.log()))
    m = re.search(r"wake word in the request: the pause after it shortened by (\d+) ms", log)
    (w0, w1), (c0, c1) = spans(f, "w"), spans(f, "c")
    print(f"auto:    {f}")
    check("wake sound: nothing said within" in log, "Automatic: the sound in the pause")
    check(m and 1700 <= int(m.group(1)) <= 2000 and c0 is not None and w1 is not None and 0.4 <= c0 - w1 <= 0.6 and c1 - c0 >= 0.95,
          f"Automatic: {m and m.group(1)} ms left out, {c0 and w1 and round(c0 - w1, 2)} s between word and command, both whole")
    e.page.set(wake_sound="off")

    # one breath: as it was said
    f, log = await one(e, ha, PHASE2, len(e.log()))
    (w0, w1), (c0, c1) = spans(f, "w"), spans(f, "c")
    print(f"breath:  {f}")
    check("wake word in the request: no pause after it to shorten" in log, "one breath: nothing shortened, said so")
    check(w0 is not None and w0 <= 0.2 and c0 is not None and c0 - w1 <= 0.1, f"one breath: the word at once ({w0} s), the command right after it ({c0} s)")

    # setting off: no word, nothing held
    e.page.set(wake_word_in_request="off")
    f, log = await one(e, ha, PHASE, len(e.log()))
    print(f"off:     {f}")
    check("pause after the word" not in log and "wake word in the request:" not in log and "w" not in f[:5],
          "the setting off: the word not sent, nothing shortened")
    e.page.set(wake_word_in_request="on")

    # Home Assistant takes the word's audio (WAKE_WORD_AUDIO): it leaves the word out ahead of its VAD itself, the
    # stream as before
    ha.va.unsub(); await sync(ha.cli)
    async def start_ww(conv_id, flags, settings, phrase, wake_word_audio):
        ha.va.started.set(); return 0
    ha.va.unsub = ha.cli.subscribe_voice_assistant(handle_start=start_ww, handle_stop=ha.va.handle_stop, handle_audio=ha.va.handle_audio,
                                                   handle_announcement_finished=ha.va.handle_finished, wake_word_audio=True)
    await sync(ha.cli)
    n = len(e.log())
    open(e.phase, "w").write(f"{int(LOOP * R)} {PHASE}\n")
    ha.va.started.clear(); ha.va.mic.clear()
    e.wake()
    await asyncio.wait_for(ha.va.started.wait(), 10)
    await until(lambda: len(ha.va.mic) >= int(3.5 * 32000), 15)
    log = e.log()[n:]
    check("Home Assistant told the first" in log and "pause after the word" not in log and "wake word in the request:" not in log,
          "Home Assistant takes the word's audio: nothing shortened")
    ha.cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(ha.cli)


if __name__ == "__main__":
    cap = tempfile.mktemp(suffix=".raw"); capture(cap); phase = tempfile.mktemp(suffix=".phase")
    try: run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT),
             {"HASSMIC_CAP": cap, "HASSMIC_FAKE_KEYWORD": "1", "HASSMIC_FAKE_WAKE_PHASE": phase}, log=True)
    finally:
        os.unlink(cap)
        if os.path.exists(phase): os.unlink(phase)
