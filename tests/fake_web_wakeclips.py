#!/usr/bin/env python3
"""Wake word clips (wakeclip.c, issue #356) against build/hassmic-host: off by default, not exported; on, each wake
word (SIGUSR1) and each near miss (SIGTTOU) leaves a clip of 7.5 s of what the engine was fed, the 7 s before the
word's end and 0.5 s after it, sample for sample as the capture had it (a counting pattern as the microphone, its
period prime to the ring's and the file's, so each sample says where it came from); Home Assistant's word on the run
onto its own word's clip (rejected, nothing said), never onto an earlier one nor a later one; none while muted, none
when switched off; the newest kept (HASSMIC_WAKECLIP_MAX), none older than 7 days, what the index does not name removed at start; kept
over a restart; deleted all at once; the page's requests signed."""
import asyncio, io, json, os, re, signal, struct, subprocess, sys, tempfile, time, wave
from aioesphomeapi import APIClient, VoiceAssistantEventType as Ev

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tests"))
from webclient import Browser, req, wait_port
from esphome_common import assistant, sync
PORT, WEB = 17401, 17402
PERIOD = 32749                     # the microphone: a ramp of a prime period (the ring's 128000 and the file's 160000 share no factor)
FILE = 16000 * 10                  # 200 whole capture blocks, then audio_file.c's block of silence as it starts the file again
MAX = 4

def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: check.failed = True
check.failed = False


async def until(cond, timeout=5.0):
    end = asyncio.get_running_loop().time() + timeout
    while not cond() and asyncio.get_running_loop().time() < end:
        await asyncio.sleep(0.05)
    return cond()


class Echo:
    def __init__(self, tmp):
        self.tmp, self.state = tmp, os.path.join(tmp, "state")
        os.makedirs(self.state, exist_ok=True)
        if not os.path.exists(os.path.join(self.state, "adopted")): open(os.path.join(self.state, "adopted"), "w").write("ha\n")
        self.cap = os.path.join(tmp, "cap.raw")
        if not os.path.exists(self.cap):
            with open(self.cap, "wb") as f: f.write(struct.pack(f"<{FILE}h", *[mic(i) for i in range(FILE)]))
        self.log = open(os.path.join(tmp, "log"), "a+")
        addrs = os.path.join(tmp, "addrs"); open(addrs, "w").write("127.0.0.1\n")
        env = dict(os.environ, HASSMIC_STATE=self.state, HASSMIC_CAP=self.cap, HASSMIC_PLAY=os.path.join(tmp, "play.raw"),
                   HASSMIC_MDNS_FILE=os.path.join(tmp, "mdns"), HASSMIC_FAKE_ADDRS=addrs, HASSMIC_ARB_ADDR="127.255.255.255",
                   HASSMIC_MODELS=os.path.join(tmp, "models"), HASSMIC_LED_ROOT=os.path.join(tmp, "etc"),
                   HASSMIC_WAKECLIP_MAX=str(MAX), HASSMIC_LOGIN_MS="60000:300")
        keys = os.path.join(tmp, "keypad")
        if not os.path.exists(keys): os.mkfifo(keys)
        self.keypad = os.open(keys, os.O_RDWR)
        self.started = time.monotonic()
        self.proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", str(PORT), "-n", "Echo Dot", "-W", str(WEB), "-b", keys],
                                     env=env, stderr=self.log)

    def text(self): self.log.seek(0); return self.log.read()
    def stop(self): self.proc.terminate(); self.proc.wait(5); self.log.close(); os.close(self.keypad)
    def files(self): return sorted(os.listdir(os.path.join(self.state, "wakeclips")))

    def page(self):
        wait_port(PORT, WEB)
        b = Browser(WEB)
        if not b.login_with_button(self.proc): raise RuntimeError("page login")
        return b

    async def full_ring(self):                    # 8 s of audio in the ring, so a clip is whole
        await asyncio.sleep(max(0, 8.5 - (time.monotonic() - self.started)))


def clips(page):
    st, _, data = page.call("GET", "/api/wakeclips")
    return json.loads(data) if st == 200 else {"status": st}


def mic(i): return (i % PERIOD) - PERIOD // 2

def heard(i):
    """what the engine was fed as its sample i (the ring's index): the file, 800 zeros, the file again"""
    k = i % (FILE + 800)
    return mic(k) if k < FILE else 0

def word_end(e, cid):
    m = re.search(rf"wake clip {cid}: the word ended at sample (\d+)", e.text())
    return int(m.group(1)) if m else None


async def one_more(e, page, sig=signal.SIGUSR1):
    n = len(clips(page)["clips"]); top = (clips(page)["clips"] or [{"id": 0}])[0]["id"]
    e.proc.send_signal(sig)
    ok = await until(lambda: (clips(page)["clips"] or [{"id": 0}])[0]["id"] > top, 5)
    return clips(page)["clips"][0] if ok else None


async def main():
    tmp = tempfile.mkdtemp()
    d = os.path.join(tmp, "state", "wakeclips"); os.makedirs(d)
    now = int(time.time())
    empty_wav = lambda: b"RIFF" + struct.pack("<I", 36 + 3200) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 16000, 32000, 2, 16) + b"data" + struct.pack("<I", 3200) + bytes(3200)
    for n in (3, 4, 7): open(os.path.join(d, f"{n}.wav"), "wb").write(empty_wav())
    open(os.path.join(d, "9.wav.tmp1"), "wb").write(b"cut")
    with open(os.path.join(d, "index"), "w") as f:
        f.write(f"3 {now - 8 * 86400} d 0 no_speech alexa\n4 {now - 86400} n 0 near_miss alexa\n")
    e = Echo(tmp)
    try:
        page = e.page()
        # what an earlier run left: the week-old clip and what the index does not name gone, the day-old one kept
        c = clips(page)
        await until(lambda: e.files() == ["4.wav", "index"])
        check([x["id"] for x in c["clips"]] == [4] and c["clips"][0]["kind"] == "near_miss" and c["clips"][0]["ms"] == 100
              and c["max"] == 50 and c["days"] == 7 and c["on"] is False, f"at start: the clip of a day ago kept, nothing else listed ({c})")
        check(e.files() == ["4.wav", "index"], f"the week-old clip, one the index does not name and a cut write removed ({e.files()})")

        st, _, _ = req(WEB, "GET", "/api/wakeclips")
        check(st == 401, f"the list only for an approved browser ({st})")
        st, _, _ = req(WEB, "GET", "/api/wakeclips/4")
        check(st == 401, f"a clip neither ({st})")

        # off by default: a wake word keeps nothing
        s = {x["name"]: x for x in page.state()["settings"]}
        check(s.get("wake_clips", {}).get("value") == 0 and s["wake_clips"]["group"] == "Wake word", f"the setting, off, on the Wake word page ({s.get('wake_clips')})")
        await e.full_ring()
        e.proc.send_signal(signal.SIGUSR1); await asyncio.sleep(1.5)
        check([x["id"] for x in clips(page)["clips"]] == [4], "off: a wake word keeps no clip")

        r = page.set(wake_clips="on")
        check(not r.get("errors") and clips(page)["on"] is True, f"switched on from the page ({r})")
        st, _, exp = page.call("GET", "/api/export")
        check(st == 200 and b"wake_clips" not in exp, "not in an export: each Echo's owner switches it there")

        # a wake word: 7 s before its end and 0.5 s after it, as the engine was fed
        c = await one_more(e, page)
        check(c and c["kind"] == "detected" and c["outcome"] == "detected" and c["ms"] == 7500 and abs(c["time"] - time.time()) < 5,
              f"a wake word: a clip of 7.5 s, its time ({c})")
        st, h, data = page.call("GET", f"/api/wakeclips/{c['id']}")
        with wave.open(io.BytesIO(data)) as w:
            fmt = (w.getframerate(), w.getnchannels(), w.getsampwidth(), w.getnframes())
            pcm = struct.unpack(f"<{w.getnframes()}h", w.readframes(w.getnframes()))
        check(st == 200 and h.get("Content-Type") == "audio/wav" and fmt == (16000, 1, 2, 120000), f"as a WAV: 16 kHz mono, 120000 samples ({st}, {fmt})")
        end = word_end(e, c["id"])
        want = [heard(i) for i in range(end - 112000, end + 8000)] if end else None
        check(end and list(pcm) == want, f"exactly samples [end - 7 s, end + 0.5 s) of what the engine was fed, no gain (the word's end {end})")
        st, _, _ = page.call("GET", "/api/wakeclips/99999")
        check(st == 404, f"no such clip: 404 ({st})")

        # what Home Assistant made of it, onto the clip
        cli = APIClient("127.0.0.1", PORT, None); await cli.connect(login=True)
        va = assistant(cli); await sync(cli)
        va.started.clear(); c = await one_more(e, page); await asyncio.wait_for(va.started.wait(), 5)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_REJECTED, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        ok = await until(lambda: clips(page)["clips"][0]["outcome"] == "rejected")
        check(ok, f"Home Assistant refused the word: the clip says rejected ({clips(page)['clips'][0]})")
        va.started.clear(); c = await one_more(e, page); await asyncio.wait_for(va.started.wait(), 5)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized", "message": "No text recognized"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        ok = await until(lambda: clips(page)["clips"][0]["outcome"] == "no_speech")
        check(ok, f"nothing said after it: no_speech ({clips(page)['clips'][0]})")
        before = [(x["id"], x["outcome"]) for x in clips(page)["clips"]]
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized", "message": "No text recognized"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        await sync(cli); await asyncio.sleep(0.5)
        check([(x["id"], x["outcome"]) for x in clips(page)["clips"]] == before, "an outcome only once: the next one changes nothing")
        # a request that went on: its clip keeps no outcome; the next wake word keeps no clip (switched off), and what
        # comes of that one is not put onto the clip before it
        va.started.clear(); ok_clip = await one_more(e, page); await asyncio.wait_for(va.started.wait(), 5)
        for ev, d in ((Ev.VOICE_ASSISTANT_RUN_START, None), (Ev.VOICE_ASSISTANT_STT_END, {"text": "lights on"}), (Ev.VOICE_ASSISTANT_RUN_END, None)):
            cli.send_voice_assistant_event(ev, d)
        await sync(cli); await asyncio.sleep(0.5)
        page.set(wake_clips="off"); va.started.clear()
        e.proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(va.started.wait(), 5)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized", "message": "No text recognized"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        await sync(cli); await asyncio.sleep(0.5)
        top = clips(page)["clips"][0]
        check(ok_clip and top["id"] == ok_clip["id"] and top["outcome"] == "detected",
              f"a run that went on keeps none, and a later wake word's 'nothing said' does not land on it ({top})")
        page.set(wake_clips="on")
        # the wake word again while the run listens: it starts nothing, and what comes of the run is the first one's
        # (a review of d3e760da: outcomes went to the newest detection)
        va.started.clear(); first = await one_more(e, page); await asyncio.wait_for(va.started.wait(), 5)
        second = await one_more(e, page)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized", "message": "No text recognized"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        ok = await until(lambda: {x["id"]: x["outcome"] for x in clips(page)["clips"]}.get(first and first["id"]) == "no_speech")
        got = {x["id"]: x["outcome"] for x in clips(page)["clips"]}
        check(ok and first and second and got.get(second["id"]) == "detected",
              f"a wake word heard while a run listens: the run's outcome onto its own word's clip ({first and got.get(first['id'])}, {second and got.get(second['id'])})")
        await cli.disconnect()

        # a near miss
        c = await one_more(e, page, signal.SIGTTOU)
        check(c and c["kind"] == "near_miss" and c["outcome"] == "near_miss" and c["ms"] == 7500, f"a near miss: a clip too ({c})")
        st, _, data = page.call("GET", f"/api/wakeclips/{c['id']}"); end = word_end(e, c["id"])
        pcm = struct.unpack(f"<{(len(data) - 44) // 2}h", data[44:])
        check(end and list(pcm) == [heard(i) for i in range(end - 112000, end + 8000)], f"its window as a wake word's (the end {end})")

        # the newest MAX kept
        ids = [x["id"] for x in clips(page)["clips"]]
        check(len(ids) == MAX and 4 not in ids, f"{MAX} clips at most, the oldest gone ({ids})")
        check(e.files() == sorted([f"{i}.wav" for i in ids] + ["index"]), f"their files and nothing else ({e.files()})")

        # muted: none
        page.set(mute="on"); n0 = clips(page)["clips"][0]["id"]
        e.proc.send_signal(signal.SIGUSR1); await asyncio.sleep(1.5)
        check(clips(page)["clips"][0]["id"] == n0, "muted: no clip")
        page.set(mute="off")

        # kept over a restart, outcomes and all
        before = clips(page)["clips"]
        e.stop(); e = Echo(tmp); page = e.page()
        after = clips(page)["clips"]
        check(after == before and clips(page)["on"] is True, f"kept over a restart ({[(x['id'], x['outcome']) for x in after]})")

        # switched off: nothing new, the clips stay
        page.set(wake_clips="off"); await e.full_ring()
        e.proc.send_signal(signal.SIGUSR1); await asyncio.sleep(1.5)
        check(clips(page)["clips"] == after, "switched off: no new clip, the ones there stay")

        # delete all
        st, _, _ = req(WEB, "POST", "/api/wakeclips/delete")
        check(st == 401 and len(clips(page)["clips"]) == MAX, f"deleting refused unsigned ({st})")
        st, _, data = page.call("POST", "/api/wakeclips/delete")
        check(st == 200 and clips(page)["clips"] == [] and e.files() == ["index"], f"deleted, every file ({st}, {e.files()})")
        check("wake clips: all deleted from the settings page" in e.text(), "said in the log")
    finally:
        e.stop()
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)


asyncio.run(main())
