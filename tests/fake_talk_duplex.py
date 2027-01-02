#!/usr/bin/env python3
"""-D (duplex) over Wyoming against build/hassmic-host: the microphone keeps streaming while a reply plays, and the run
ends at audio-stop as before.  Without -D the same reply stops the microphone, which is checked too.  The action
button still cuts a reply with -D (barge-in, a new run), after a reply the talker is as loud as before it, what the echo
canceller leaves of a reply is not turned up, a client that keeps one stream open for all its replies is told of the
button and of a "stop" and its next reply plays, and -D under ESPHome is ignored."""
import array, asyncio, contextlib, math, os, random, shutil, signal, subprocess, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from webclient import wait_port
from wyoming.asr import Transcript
from wyoming.audio import AudioChunk, AudioStart, AudioStop
from wyoming.client import AsyncTcpClient
from wyoming.pipeline import RunPipeline
from wyoming.satellite import RunSatellite
from wyoming.snd import Played
from wyoming.wake import Detection

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 16798
RATE = 24000


@contextlib.contextmanager
def echo(*args):
    """build/hassmic-host with args, in a folder of its own (state, playback, LEDs, stderr) removed afterwards"""
    tmp = tempfile.mkdtemp()
    state = os.path.join(tmp, "state"); os.mkdir(state)
    with open(os.path.join(state, "config"), "w") as f: f.write("even_volume=off\nstop_check=off\n")   # "stop" at once: SIGHUP says it into silence
    play, log = os.path.join(tmp, "play.raw"), os.path.join(tmp, "stderr.log")
    env = dict(os.environ, HASSMIC_PLAY=play, HASSMIC_FAKE_LED=os.path.join(tmp, "led"), HASSMIC_STATE=state)
    with open(log, "w") as err:
        proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-p", str(PORT), "-n", "Test Dot", *args], env=env,
                                start_new_session=True, stderr=err)
    try:
        wait_port(PORT, secs=20)
        assert proc.poll() is None, f"hassmic did not start ({proc.returncode})"
        yield proc, play, log
    finally:
        try:
            proc.send_signal(signal.SIGTERM)
            try: proc.wait(timeout=5)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        finally: shutil.rmtree(tmp, ignore_errors=True)


def logged(log, text, secs=10):
    """Whether text reaches the log within secs: a reader process of hassmic's own writes it (clock.c), later"""
    end = time.monotonic() + secs
    while True:
        with open(log) as f:
            if text in f.read(): return True
        if time.monotonic() > end: return False
        time.sleep(0.05)


async def mic_chunks_during(client, seconds):
    """Microphone chunks the Echo sends within `seconds`, whether it said played, and how many runs it began"""
    n, played, runs = 0, False, 0
    async def loop():
        nonlocal n, played, runs
        while True:
            ev = await client.read_event()
            assert ev is not None, "connection closed"
            if AudioChunk.is_type(ev.type): n += 1
            if Played.is_type(ev.type): played = True
            if RunPipeline.is_type(ev.type): runs += 1
    try: await asyncio.wait_for(loop(), seconds)
    except asyncio.TimeoutError: pass
    return n, played, runs


async def one(duplex):
    with echo("-P", "wyoming", *(["-D"] if duplex else [])) as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            await asyncio.sleep(0.2)
            proc.send_signal(signal.SIGUSR1)                    # the wake word
            while not RunPipeline.is_type((ev := await asyncio.wait_for(client.read_event(), 5)).type): pass
            before, *_ = await mic_chunks_during(client, 0.5)
            assert before > 0, "no microphone after the wake word"

            await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
            for _ in range(10):                                  # one second of reply, sent as it plays
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\0\0" * (RATE // 10)).event())
                await asyncio.sleep(0.1)
            await mic_chunks_during(client, 0.2)                 # in flight from before audio-start reached it
            during, *_ = await mic_chunks_during(client, 0.5)
            if duplex: assert during > 0, "duplex: the microphone stopped when the reply began"
            else: assert during == 0, f"without -D the reply stops the microphone ({during} chunks)"
            if duplex:                                           # the wake word mid-reply is the client's to handle
                played_before = os.path.getsize(play)
                proc.send_signal(signal.SIGUSR1)
                await asyncio.sleep(0.3)
                for _ in range(5):
                    await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1\0" * (RATE // 10)).event())
                    await asyncio.sleep(0.1)
                mid, _, runs = await mic_chunks_during(client, 0.5)  # every event since the wake word, buffered
                assert mid > 0, "duplex: the wake word mid-reply stopped the microphone"
                assert runs == 0, "duplex: the wake word mid-reply began another run"
                assert logged(log, "left to the client (-D)"), "duplex: the wake word mid-reply not left to the client"
                assert os.path.getsize(play) > played_before, "duplex: the wake word mid-reply cut playback"

            await client.write_event(AudioStop().event())
            _, played, _ = await mic_chunks_during(client, 2)
            assert played, "no played after audio-stop"
            after, *_ = await mic_chunks_during(client, 0.5)
            assert after == 0, "the microphone still streams after the run ended"
            print(f"ok   {'-D' if duplex else 'no -D'}: microphone chunks before {before}, while speaking {during}, after the run 0")


async def button():
    """-D: the action button (SIGUSR2) during a reply cuts it, as without -D: played long before the reply's 4 s, a new run"""
    with echo("-P", "wyoming", "-D") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            await asyncio.sleep(0.2)
            proc.send_signal(signal.SIGUSR1)
            while not RunPipeline.is_type((await asyncio.wait_for(client.read_event(), 5)).type): pass
            await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
            for _ in range(40):                                  # 4 s of reply, sent at once
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1\0" * (RATE // 10)).event())
            await client.write_event(AudioStop().event())
            await asyncio.sleep(0.5)
            t0 = asyncio.get_running_loop().time()
            proc.send_signal(signal.SIGUSR2)
            played = run = False
            async def loop():
                nonlocal played, run
                while not (played and run):
                    ev = await client.read_event()
                    assert ev is not None, "connection closed"
                    if Played.is_type(ev.type): played = True
                    if RunPipeline.is_type(ev.type): run = True
            try: await asyncio.wait_for(loop(), 2)
            except asyncio.TimeoutError: pass
            assert played, "-D: the button did not cut the reply"
            assert run, "-D: no new run after the button cut the reply"
            print(f"ok   -D: the button cut the reply and a new run began after {asyncio.get_running_loop().time() - t0:.2f}s")


async def closed():
    """-D, and the client has ended the request before the reply (transcript), as Home Assistant does: the microphone is
    closed, so the client cannot hear the wake word mid-reply.  It cuts the reply as without -D: played, a new run"""
    with echo("-P", "wyoming", "-D") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            await asyncio.sleep(0.2)
            proc.send_signal(signal.SIGUSR1)                    # the wake word
            while not RunPipeline.is_type((await asyncio.wait_for(client.read_event(), 5)).type): pass
            await client.write_event(Transcript(text="what time is it").event())
            await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
            for _ in range(40):                                  # 4 s of reply, sent at once
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1\0" * (RATE // 10)).event())
            await client.write_event(AudioStop().event())
            await mic_chunks_during(client, 0.5)                 # in flight from before transcript reached it
            during, played, runs = await mic_chunks_during(client, 0.5)
            assert (during, played, runs) == (0, False, 0), f"transcript did not close the microphone ({during}, {played}, {runs})"
            proc.send_signal(signal.SIGUSR1)
            after, played, runs = await mic_chunks_during(client, 1.5)
            assert played, "-D: the wake word did not cut a reply whose request was over"
            assert runs == 1 and after > 0, f"-D: no new run after that cut ({runs} runs, {after} chunks)"
            print("ok   -D: the wake word during a reply cuts it when the microphone is closed, and a new run begins")


async def watch(client, seconds):
    """The events but the microphone's within seconds, in order, and how many microphone chunks came in the last 0.5 s"""
    loop, got, mic = asyncio.get_running_loop(), [], []
    t0 = loop.time()
    async def read():
        while True:
            ev = await client.read_event()
            assert ev is not None, "connection closed"
            if AudioChunk.is_type(ev.type): mic.append(loop.time() - t0)
            else: got.append(ev.type)
    try: await asyncio.wait_for(read(), seconds)
    except asyncio.TimeoutError: pass
    return got, sum(t > seconds - 0.5 for t in mic)


async def send(client, ms, stop):
    """A reply of ms, sent at once, with its audio-stop or without"""
    await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
    for _ in range(ms // 100):
        await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1\0" * (RATE // 10)).event())
    if stop: await client.write_event(AudioStop().event())


async def ahead(ended):
    """-D: the button while one reply plays, ended already, and the next is sent, ended too or not: both are cut, each is
    told played, and the button's run goes on"""
    with echo("-P", "wyoming", "-D") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            await asyncio.sleep(0.2)
            proc.send_signal(signal.SIGUSR1)
            while not RunPipeline.is_type((await asyncio.wait_for(client.read_event(), 5)).type): pass
            await send(client, 1500, True)
            await send(client, 1500, ended)
            await watch(client, 0.4)
            before = os.path.getsize(play)
            proc.send_signal(signal.SIGUSR2)
            got, mic = await watch(client, 2.5)                  # longer than the second reply
            heard = (os.path.getsize(play) - before) // (RATE // 1000 * 2)
            ok = got == ["played", "played", "run-pipeline"] and mic and heard < 500
            print(f"{'ok  ' if ok else 'FAIL'} -D, the next reply sent ahead{', ended' if ended else ''}: the button, the client told {got}, {heard} ms heard after it, microphone chunks {mic}")
            assert ok, "-D: the button did not cut the reply sent ahead, or its run ended"


async def earlier():
    """-D -w remote: a reply that ended still plays when the next, begun without an audio-stop to come, gets the wake word
    and gives way to a third: the first one's end does not end the request the wake word began"""
    with echo("-P", "wyoming", "-D", "-w", "remote") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            await watch(client, 0.5)
            await client.write_event(Detection(name="alexa").event())
            await send(client, 1000, True)
            await send(client, 300, False)
            await client.write_event(Detection(name="alexa").event())
            await send(client, 300, False)
            got, mic = await watch(client, 2.5)
            ok = got == ["played"] and mic
            print(f"{'ok  ' if ok else 'FAIL'} -D -w remote, a wake word while an earlier reply still plays: the client told {got}")
            assert ok, "-D: an earlier reply's audio-stop ended the wake word's request"


async def restarted(press):
    """-D -w remote: Home Assistant's wake word in a reply that gets no audio-stop, only the next one's audio-start: that
    one's audio-stop ends the run (the next begins), played out or cut by the button"""
    with echo("-P", "wyoming", "-D", "-w", "remote") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            await watch(client, 0.5)
            await client.write_event(Detection(name="alexa").event())
            await send(client, 300, False)
            await watch(client, 0.5)
            await client.write_event(Detection(name="alexa").event())
            await send(client, 1000, True)
            await watch(client, 0.3)
            if press: proc.send_signal(signal.SIGUSR2)
            got, mic = await watch(client, 1.5)
            ok = got == ["played", "run-pipeline"] and mic
            print(f"{'ok  ' if ok else 'FAIL'} -D -w remote, a wake word in a reply without audio-stop, the next {'cut by the button' if press else 'played out'}: the client told {got}")
            assert ok, "-D: the next reply's audio-stop did not end the run"


def quiet_talker(path, loud_at):
    """40 s of someone quiet (-50 dBFS in syllables, over a -70 dBFS room), and at loud_at 0.3 s at -15 dBFS: a clap, a
    laugh, or on an Echo turned up its own reply before the echo canceller has settled"""
    rnd, out = random.Random(1), array.array("h")
    for i in range(40 * 16000):
        t = i / 16000
        a = 10 ** (-15 / 20) if loud_at <= t < loud_at + 0.3 else 10 ** (-47 / 20) * abs(math.sin(math.pi * 4 * t))
        out.append(int(32767 * (a * math.sin(2 * math.pi * 220 * t) + 10 ** (-70 / 20) * rnd.uniform(-1.7, 1.7))))
    with open(path, "wb") as f: out.tofile(f)


async def level(client, seconds):
    """dBFS of the microphone's audio within `seconds`"""
    pcm = array.array("h")
    async def loop():
        while True:
            ev = await client.read_event()
            assert ev is not None, "connection closed"
            if AudioChunk.is_type(ev.type): pcm.frombytes(AudioChunk.from_event(ev).audio)
    try: await asyncio.wait_for(loop(), seconds)
    except asyncio.TimeoutError: pass
    assert len(pcm) > 8000 * seconds, f"{len(pcm)} samples in {seconds} s"
    return 10 * math.log10(sum(v * v for v in pcm) / len(pcm) / 32768 ** 2)


async def gain():
    """-D, a client that keeps one stream open for the whole conversation (audio-stop ends the run): between the replies
    the microphone's gain is the talker's again, and something loud during a reply is forgotten with it"""
    with tempfile.TemporaryDirectory() as tmp:
        cap = os.path.join(tmp, "cap.raw"); quiet_talker(cap, 7.0)
        os.environ["HASSMIC_CAP"] = cap
        try:
            t0 = time.monotonic()
            with echo("-P", "wyoming", "-D") as (proc, play, log):
                async with AsyncTcpClient("127.0.0.1", PORT) as client:
                    await client.write_event(RunSatellite().event())
                    await asyncio.sleep(0.2)
                    proc.send_signal(signal.SIGUSR1)
                    while not RunPipeline.is_type((await asyncio.wait_for(client.read_event(), 5)).type): pass
                    await level(client, max(1.5, 2.5 - (time.monotonic() - t0)))      # the wake word's replay, the gain settling
                    before = await level(client, 1.5)
                    await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
                    while time.monotonic() - t0 < 10:                     # a reply over the loud moment, sent as it plays
                        await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\0\0" * (RATE // 10)).event())
                        await mic_chunks_during(client, 0.1)
                    await level(client, 1.0)                              # its last audio played, no audio-stop
                    after = await level(client, 2.0)
                    print(f"{'ok  ' if after > before - 3 else 'FAIL'} -D: the talker {before:.1f} dBFS before the reply, {after:.1f} after it")
                    assert after > before - 3, f"-D: after the reply the talker is {before - after:.0f} dB quieter, for the rest of the run"
        finally: del os.environ["HASSMIC_CAP"]


def reply_trace(path):
    """20 s: a talker (-43 dBFS in syllables, over a -70 dBFS room), quiet from 4.5 to 9 s but for what an echo canceller
    leaves of a reply from 5 to 8 s: syllables too, 14 dB under the talker, over the floor by enough to pass for speech"""
    rnd, out = random.Random(1), array.array("h")
    for i in range(20 * 16000):
        t = i / 16000
        db = -54 if 5 <= t < 8 else None if 4.5 <= t < 9 else -40
        a = 10 ** (db / 20) * abs(math.sin(math.pi * 4 * t)) if db else 0
        out.append(int(32767 * (a * math.sin(2 * math.pi * 220 * t) + 10 ** (-70 / 20) * rnd.uniform(-1.7, 1.7))))
    with open(path, "wb") as f: out.tofile(f)


async def trace(lag):
    """-D: the gain stands still over a reply, or the agent hears the trace of it as the talker and answers itself (#173).
    lag: ms the stream is behind the microphone (noise reduction catching up on an Echo): the reply's end then goes out
    after it was heard, and is held all the same"""
    with tempfile.TemporaryDirectory() as tmp:
        cap = os.path.join(tmp, "cap.raw"); reply_trace(cap)
        os.environ.update(HASSMIC_CAP=cap, HASSMIC_FAKE_TX_LAG=str(lag))
        try:
            t0 = time.monotonic()
            with echo("-P", "wyoming", "-D") as (proc, play, log):
                async with AsyncTcpClient("127.0.0.1", PORT) as client:
                    await client.write_event(RunSatellite().event())
                    await asyncio.sleep(0.2)
                    proc.send_signal(signal.SIGUSR1)
                    while not RunPipeline.is_type((await asyncio.wait_for(client.read_event(), 5)).type): pass
                    got = []                                              # (when it was captured, by t0; its audio)
                    async def listen():
                        while True:
                            ev = await client.read_event()
                            assert ev is not None, "connection closed"
                            if AudioChunk.is_type(ev.type):
                                got.append((time.monotonic() - t0 - lag / 1000, AudioChunk.from_event(ev).audio))
                    async def reply():                                    # 4.7 to 8.3 s, sent as it plays, no audio-stop
                        await asyncio.sleep(4.7 - (time.monotonic() - t0))
                        await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
                        while time.monotonic() - t0 < 8.3:
                            await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\0\0" * (RATE // 10)).event())
                            await asyncio.sleep(0.1)
                    task = asyncio.create_task(reply())
                    try: await asyncio.wait_for(listen(), 11.5 + lag / 1000 - (time.monotonic() - t0))
                    except asyncio.TimeoutError: pass
                    await task
        finally:
            for k in ("HASSMIC_CAP", "HASSMIC_FAKE_TX_LAG"): del os.environ[k]
    def db(a, b):
        pcm = array.array("h", b"".join(p for t, p in got if a <= t < b))
        assert len(pcm) > 8000 * (b - a), f"{len(pcm)} samples from {a} to {b} s"
        return 10 * math.log10(sum(v * v for v in pcm) / len(pcm) / 32768 ** 2)
    before, during, after = db(3, 4.2), max(db(5.5 + i / 2, 6 + i / 2) for i in range(4)), db(10.2, 11.4)
    ok = during < before - 11 and abs(after - before) < 3
    print(f"{'ok  ' if ok else 'FAIL'} -D, {lag} ms behind: the talker {before:.1f} dBFS, a reply's trace 14 dB under it "
          f"{during:.1f}, the talker after it {after:.1f}")
    assert during < before - 11, f"-D, {lag} ms behind: a reply's trace turned up to {before - during:.0f} dB under the talker"
    assert abs(after - before) < 3, f"-D, {lag} ms behind: the talker {after - before:+.0f} dB after the reply"


async def stopped(how, remote=False):
    """-D, a client that keeps one stream open for the whole conversation: "<wake word>, stop" (SIGHUP) or the action
    button (SIGUSR2) to a reply ends it, the client is told (played) without having to end it itself, and the next
    reply plays.  An audio-stop that was on its way ends nothing any more.  remote: the wake word is heard by the client,
    and heard once in the reply before too"""
    with echo("-P", "wyoming", "-D", *(["-w", "remote"] if remote else [])) as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            async def told(seconds, *types):
                """The types of `types` that came within seconds, in order; no longer than until all have"""
                got = []
                async def loop():
                    while len(got) < len(types):
                        ev = await client.read_event()
                        assert ev is not None, "connection closed"
                        if ev.type in types: got.append(ev.type)
                try: await asyncio.wait_for(loop(), seconds)
                except asyncio.TimeoutError: pass
                return got
            async def reply(chunks):
                for _ in range(chunks):
                    await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1\0" * (RATE // 10)).event())
                    await asyncio.sleep(0.1)

            await client.write_event(RunSatellite().event())
            await asyncio.sleep(0.2)
            if not remote: proc.send_signal(signal.SIGUSR1)
            assert await told(5, "run-pipeline"), "no run after the wake word"
            for _ in range(2 if remote else 0):                  # the request, then in the reply to it
                await client.write_event(Detection(name="alexa").event())
                await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
                await reply(3)
            if not remote: await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
            await reply(5)
            proc.send_signal(signal.SIGHUP if how == "stop" else signal.SIGUSR2)
            await reply(3)                                       # sent on until the client knows
            want = ["played"] if how == "stop" else ["played", "run-pipeline"]
            got = await told(1.5, *want)
            assert got == want, f"-D, {how}: the client was told {got}, not {want}"
            await client.write_event(AudioStop().event())        # the cut reply's, crossing the played
            await asyncio.sleep(0.3)
            if how == "stop":
                proc.send_signal(signal.SIGUSR1)
                assert await told(2, "run-pipeline"), "no run after the stop"
            before = os.path.getsize(play)
            await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
            await reply(10)
            await mic_chunks_during(client, 0.3)                 # what waits since the run began, its lead-in too
            mic, *_ = await mic_chunks_during(client, 0.5)
            await client.write_event(AudioStop().event())
            assert await told(2, "played"), "no played after the next reply"
            heard = (os.path.getsize(play) - before) // (RATE // 1000 * 2)
            print(f"{'ok  ' if heard == 1000 and mic else 'FAIL'} -D{' -w remote' if remote else ''}, {how}: the client told {got}, the next reply plays {heard} of 1000 ms, microphone chunks {mic}")
            assert heard == 1000, f"-D: after {how} the next reply played {heard} of 1000 ms"
            assert mic, f"-D: after {how} the late audio-stop ended the next run"


def esphome_ignored():
    """-D is Wyoming only: under ESPHome hassmic says so at start"""
    with echo("-P", "esphome", "-D") as (proc, play, log):
        assert logged(log, "-D: Wyoming only, ignored"), "-D under ESPHome: no word that it is ignored"
    print("ok   -D under ESPHome: ignored")


async def main():
    await one(duplex=False)
    await one(duplex=True)
    await button()
    await closed()
    await gain()
    await trace(0)
    await trace(2500)
    await stopped("stop")
    await stopped("button")
    await stopped("button", remote=True)
    await ahead(ended=False)
    await ahead(ended=True)
    await earlier()
    await restarted(press=False)
    await restarted(press=True)
    esphome_ignored()


if __name__ == "__main__":
    asyncio.run(main())
