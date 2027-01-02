#!/usr/bin/env python3
"""-D (duplex) over Wyoming against build/hassmic-host: the microphone keeps streaming while a reply plays, and the run
ends at audio-stop as before.  Without -D the same reply stops the microphone, which is checked too.  The action
button still cuts a reply with -D (barge-in, a new run), and -D under ESPHome is ignored. With -Y, an allowed Wyoming
peer takes voice between turns while ESPHome keeps its management connection, and gives it back after pause or loss."""
import array, math, random, asyncio, contextlib, errno, fcntl, os, shutil, signal, socket, struct, subprocess, sys, tempfile, termios, threading, time
from http.server import ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from aioesphomeapi import APIClient, MediaPlayerCommand, MediaPlayerEntityState, MediaPlayerInfo, MediaPlayerState, VoiceAssistantEventType as Ev
from aioesphomeapi.model import Event as ButtonEvent, SwitchState
from aioesphomeapi.api_pb2 import DeviceInfoRequest, SubscribeVoiceAssistantRequest, VoiceAssistantAnnounceFinished, VoiceAssistantAnnounceRequest, VoiceAssistantRequest
from esphome_common import Handler, https_server, sync, tls_files, tone, until, wav_bytes
from fake_ha_end import capture
from webclient import Browser, wait_port
from wyoming.asr import Transcript
from wyoming.audio import AudioChunk, AudioStart, AudioStop
from wyoming.client import AsyncTcpClient
from wyoming.event import Event
from wyoming.pipeline import RunPipeline
from wyoming.satellite import PauseSatellite, RunSatellite
from wyoming.snd import Played
from wyoming.wake import Detection

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 16798
WYOMING_PORT = 16700
RATE = 24000


@contextlib.contextmanager
def echo(*args, wait_secondary=True, port=PORT, extra_env=None):
    """build/hassmic-host with args, in a folder of its own (state, playback, LEDs, stderr) removed afterwards"""
    tmp = tempfile.mkdtemp()
    state = os.path.join(tmp, "state"); os.mkdir(state)
    with open(os.path.join(state, "config"), "w") as f: f.write("even_volume=off\nstop_check=off\n")   # "stop" at once: SIGHUP says it into silence
    play, log = os.path.join(tmp, "play.raw"), os.path.join(tmp, "stderr.log")
    env = dict(os.environ, HASSMIC_PLAY=play, HASSMIC_FAKE_LED=os.path.join(tmp, "led"), HASSMIC_STATE=state)
    if extra_env: env.update(extra_env)
    with open(log, "w") as err:
        proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-p", str(port), "-n", "Test Dot", *args], env=env,
                                start_new_session=True, stderr=err)
    try:
        wait_port(port, secs=20)
        if "-Y" in args and wait_secondary:
            wait_port(WYOMING_PORT, secs=20)
        assert proc.poll() is None, f"hassmic did not start ({proc.returncode})"
        yield proc, play, log
    finally:
        try:
            proc.send_signal(signal.SIGTERM)
            try: proc.wait(timeout=5)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        finally: shutil.rmtree(tmp, ignore_errors=True)


def logged(log, text, secs=10, after=0):
    """Whether text reaches the log within secs: a reader process of hassmic's own writes it (clock.c), later"""
    end = time.monotonic() + secs
    while True:
        with open(log) as f:
            f.seek(after)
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


def wyoming_args(duplex, secondary):
    proto_args = ("-Y", "127.0.0.1") if secondary else ("-P", "wyoming")
    return (*proto_args, "-D") if duplex else proto_args


async def one(duplex, secondary=False):
    port = WYOMING_PORT if secondary else PORT
    with echo(*wyoming_args(duplex, secondary), "-n", 'Test "Dot"') as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", port) as client:
            await client.write_event(Event("describe"))
            info = (await receive(client, "info")).data["satellite"]
            assert info["name"] == 'Test "Dot"' and info["active_wake_words"] == ["Alexa"], info
            assert info["supports_trigger"] is (not secondary), info
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            proc.send_signal(signal.SIGUSR1)                    # the wake word
            while not RunPipeline.is_type((ev := await asyncio.wait_for(client.read_event(), 5)).type): pass
            assert ev.data["wake_word_name"] == "Alexa"
            before, *_ = await mic_chunks_during(client, 0.5)
            assert before > 0, "no microphone after the wake word"

            for rate, width, channels in ((0, 2, 1), (RATE, 1, 1), (RATE, 2, 3)):
                await client.write_event(AudioStart(rate=rate, width=width, channels=channels).event())
                assert (await receive(client, "error")).data["code"] == "invalid-audio"
            start = AudioStart(rate=RATE, width=2, channels=1).event()
            await client.write_event(start)
            await client.write_event(start)
            assert (await receive(client, "error")).data["code"] == "invalid-audio"
            await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1").event())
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

            if secondary and not duplex:
                proc.send_signal(signal.SIGUSR1)
                assert logged(log, "barge-in"), "turn-based -Y ignored the wake word in a reply"
            await client.write_event(AudioStop().event())
            _, played, runs = await mic_chunks_during(client, 2)
            assert played, "no played after audio-stop"
            assert os.path.getsize(play) % 2 == 0, "an unaligned PCM frame reached the speaker"
            if secondary and not duplex:
                assert runs == 1, "there was no new turn after the wake word cut the reply"
            else:
                after, *_ = await mic_chunks_during(client, 0.5)
                assert after == 0, "the microphone still streams after the run ended"
            print(f"ok   {'-Y' if secondary else 'Wyoming'} {'duplex' if duplex else 'turn-based'}: "
                  f"microphone chunks before {before}, while speaking {during}, new turns {runs}")


async def closed(secondary=False):
    """Home Assistant sends transcript before replying. A local wake must now cut even a duplex reply."""
    with echo(*wyoming_args(True, secondary)) as (proc, play, _):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            proc.send_signal(signal.SIGUSR1)
            await receive(client, "run-pipeline")
            await receive(client, "audio-chunk")
            await client.write_event(Transcript(text="what time is it").event())
            await send(client, 4000, stop=True)
            await client.write_event(Event("ping"))
            await receive(client, "pong")  # drain any audio sent before transcript arrived
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
            assert await mic_chunks_during(client, 0.3) == (0, False, 0), "transcript did not close the microphone"
            proc.send_signal(signal.SIGUSR1)
            async with asyncio.timeout(1.5):
                assert (await client.read_event()).type == "played"
                run = await client.read_event()
                assert run.type == "run-pipeline" and run.data["start_stage"] == "asr", run
                assert (await client.read_event()).type == "audio-chunk"
            mic, played, runs = await mic_chunks_during(client, 0.2)
            assert mic and not played and not runs, "expected exactly one cut and a live request"
            assert os.path.getsize(play) < 4 * RATE * 2, "reply played to completion"
    print(f"ok   {'-Y ' if secondary else ''}-D: local wake cuts the reply after transcript closes capture")


async def button(secondary=False, remote=False):
    """-D: the action button (SIGUSR2) during a reply cuts it, as without -D: played long before the reply's 4 s, a new run"""
    with echo(*wyoming_args(duplex=True, secondary=secondary), "-w", "remote" if remote else "local") as (proc, _, _):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            if not remote:
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                proc.send_signal(signal.SIGUSR1)
            assert (await receive(client, "run-pipeline")).data["start_stage"] == ("wake" if remote else "asr")
            await send(client, 4000, True)
            await asyncio.sleep(0.5)
            t0 = asyncio.get_running_loop().time()
            await button_cut(proc, client, remote=remote)
            opts = "-Y -D" if secondary else "-D"
            if remote: opts += " -w remote"
            print(f"ok   {opts}: the button cut the reply and a new turn began "
                  f"after {asyncio.get_running_loop().time() - t0:.2f}s")


async def button_cut(proc, client, clips=1, remote=False):
    proc.send_signal(signal.SIGUSR2)
    await expect_button_run(client, clips, remote)


async def expect_button_run(client, clips, remote):
    """Old microphone packets may be in flight. Once played arrives, all completions precede the new request."""
    async with asyncio.timeout(1.5):
        for i in range(clips):
            ev = await client.read_event()
            while i == 0 and ev.type == "audio-chunk": ev = await client.read_event()
            assert ev.type == "played", ev
        ev = await client.read_event()
        assert ev.type == "run-pipeline" and ev.data["start_stage"] == "asr", ev
        assert ev.data["end_stage"] == "tts" and ev.data["restart_on_end"] is False
        if remote: assert "wake_word_name" not in ev.data
        assert (await client.read_event()).type == "audio-chunk"


async def button_open_reply(secondary, remote):
    """Cut successive live streams, with and without a crossing stop, including after acoustic barge-in."""
    with echo(*wyoming_args(True, secondary), "-y", "remote" if remote else "local") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            if not remote:
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                proc.send_signal(signal.SIGUSR1)
            assert (await receive(client, "run-pipeline")).data["start_stage"] == ("wake" if remote else "asr")
            if remote: await client.write_event(Detection(name="alexa").event())
            await receive(client, "audio-chunk")
            for late_stop in (False, True):
                size = os.path.getsize(play) if os.path.exists(play) else 0
                offset = os.path.getsize(log)
                await send(client, 3000, False)
                assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > size)
                if late_stop:
                    if remote: await client.write_event(Detection(name="alexa").event())
                    else: proc.send_signal(signal.SIGUSR1)
                    assert await until(lambda: logged(log, "left to the client (-D)", 0, offset))
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="run-pipeline")
                mic, played, runs = await mic_chunks_during(client, 0.2)
                assert mic and not played and not runs, "ordinary playback or acoustic wake interrupted duplex"
                before = os.path.getsize(play)
                assert before > size
                await button_cut(proc, client, remote=remote)
                end = os.path.getsize(play)
                assert end - before < RATE, "more than half a second played after the button"
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\2\0" * 2400).event())
                if late_stop: await client.write_event(AudioStop().event())
                mic, played, runs = await mic_chunks_during(client, 0.2)
                assert mic and not played and not runs and os.path.getsize(play) == end
            await send(client, 200, True)
            await receive(client, "played", reject="run-pipeline")
            assert os.path.getsize(play) == end + RATE * 2 // 5
            if remote: assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
    print(f"ok   {'-Y ' if secondary else ''}-D -y {'remote' if remote else 'local'}: two live cuts, late stop and fresh playback")


async def button_open_inactive_reply(secondary, transcript):
    with echo(*wyoming_args(duplex=True, secondary=secondary)) as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            if transcript:
                proc.send_signal(signal.SIGUSR1)
                await receive(client, "run-pipeline")
                await receive(client, "audio-chunk")
                await client.write_event(Event("transcript", {"text": "what time is it"}))
                await client.write_event(Event("ping"))
                await receive(client, "pong")

            await reply(client)
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "first chunk did not play"
            proc.send_signal(signal.SIGUSR2)
            await receive(client, "played", reject="audio-chunk")
            assert (await receive(client, "run-pipeline")).data["start_stage"] == "asr"
            await client.write_event(AudioStop().event())  # late stop from the cut reply
            await receive(client, "audio-chunk")
    mode = "-Y -D" if secondary else "-D"
    reply_kind = "after transcript" if transcript else "in an announcement"
    print(f"ok   {mode}: the button {reply_kind} opens ASR after the cut")


async def remote_announcement_button(secondary):
    with tempfile.TemporaryDirectory() as tmp, echo(*wyoming_args(True, secondary), "-w", "remote",
            extra_env={"HASSMIC_FAKE_SOURCE": tmp + "/music"}) as (proc, play, log):
        music = Path(tmp) / "music"
        music.write_text("play\n")
        assert await until(lambda: logged(log, "fake source: plays", 0))
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
            await receive(client, "audio-chunk")
            await reply(client)
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "announcement did not play"
            await button_cut(proc, client, remote=True)
            assert music.read_text().strip() == "play", "a separate music source took the press"
            await client.write_event(AudioStop().event())
            assert logged(log, "barge-in"), "the button did not cut the announcement"
    print(f"ok   {'-Y -D' if secondary else '-D'}: the button cuts a remote-wake announcement and starts ASR")


async def stop_open_duplex_reply(secondary, session, remote=False):
    with echo(*wyoming_args(duplex=True, secondary=secondary), "-w", "remote" if remote else "local") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            if remote:
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
                await client.write_event(Detection(name="alexa").event())
            else:
                await client.write_event(Event("ping"))
                await receive(client, "pong")
            if session and not remote:
                proc.send_signal(signal.SIGUSR1)
                await receive(client, "run-pipeline")
                await receive(client, "audio-chunk")

            rate, seconds = 48000, 3
            old_pcm = b"\1\0" * (2 * rate * seconds)      # spooled stereo PCM
            await client.write_event(AudioStart(rate=rate, width=2, channels=2).event())
            await client.write_event(AudioChunk(rate=rate, width=2, channels=2, audio=old_pcm).event())
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "first chunk did not play"
            assert spool_files(proc), "the old audio was not spooled"
            if remote:
                await client.write_event(Detection(name="alexa").event())
                if session: await client.write_event(Event("voice-stopped"))
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="played")
            elif session:
                proc.send_signal(signal.SIGUSR1)
                wake = "wake word during the reply: left to the client"
                assert await until(lambda: logged(log, wake, secs=0)), "the wake word was not processed"
            proc.send_signal(signal.SIGHUP)
            assert await until(lambda: logged(log, "stop: reply cut", secs=0)), "the stop word was not processed"
            await receive(client, "played", reject="run-pipeline", timeout=1.5)
            if remote: assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
            before = os.path.getsize(play)
            assert before < len(old_pcm), "the stop word did not cut the old audio"

            new_pcm = b"\2\0" * (rate // 2)
            await client.write_event(AudioChunk(rate=rate, width=2, channels=2, audio=new_pcm).event())
            await client.write_event(AudioStop().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong", reject="played")
            assert os.path.getsize(play) == before, "the stopped clip played more audio"
    mode = "-Y -D" if secondary else "-D"
    if remote: mode += " after remote detection" + (" and voice-stopped" if session else "")
    print(f"ok   {mode}: stop ends the open {'reply' if session else 'announcement'} and discards late audio")


async def idle_remote_button(secondary):
    with echo(*wyoming_args(duplex=False, secondary=secondary), "-w", "remote") as (proc, _, _):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
            await receive(client, "audio-chunk")

            proc.send_signal(signal.SIGUSR2)
            run = (await receive(client, "run-pipeline")).data
            assert run["start_stage"] == "asr" and "wake_word_name" not in run, run
            await client.write_event(Event("error", {"code": "stt-no-text-recognized"}))
            assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
    print(f"ok   {'-Y' if secondary else 'Wyoming'}: remote wake resumes after the idle button's ASR turn")


async def esphome_idle_remote_button(secondary, cancel, old_error="wake-word-timeout"):
    args = ("-Y", "127.0.0.1") if secondary else ("-P", "esphome")
    with echo(*args, "-w", "remote") as (proc, _, log):
        stops = []
        async with esphome_voice(stops) as (ha, starts, audio):
            assert await asyncio.wait_for(starts.get(), 5) == 3
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            await sync(ha)
            proc.send_signal(signal.SIGUSR2)
            assert await until(lambda: stops == [True]), "the button did not abort the passive wake stream"
            await sync(ha)

            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": old_error})
            await sync(ha)
            assert starts.empty(), "a wake error alone released the queued button"
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await asyncio.wait_for(starts.get(), 2) == 1, "the button waited after the old wake run ended"
            await sync(ha)
            before = len(audio)
            assert await until(lambda: len(audio) > before), "the old run's terminal events closed capture"
            assert starts.empty(), "the old run's terminal events restarted wake detection"
            assert not logged(log, "listening -> idle", secs=0), "the old run ended the live button turn"
            assert not logged(log, "pipeline: another satellite answers", secs=0), "the old run reported a duplicate wake"
            if cancel:
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: stops == [True, True]), "the old run disarmed cancellation of the live button turn"
                assert starts.empty(), "passive wake restarted before the button run drained"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            else:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await asyncio.wait_for(starts.get(), 5) == 3
            await sync(ha)
            if cancel:
                assert stops == [True, True], "the old run disarmed cancellation of the live button turn"
    mode = "-Y" if secondary else "ESPHome"
    ended = "can be cancelled" if cancel else "completes"
    print(f"ok   {mode}: the button turn {ended} after the old wake stream's {old_error} and RUN_END")


async def serialized_esphome_button(old_refused, cancel=False, port=PORT):
    with echo("-P", "esphome", "-w", "remote", port=port) as (proc, _, log):
        old_response = asyncio.Event()
        stops = []
        first = True

        async def respond_start(_flags):
            nonlocal first
            if first:
                first = False
                await old_response.wait()
                if old_refused: return None
            return 0

        async with esphome_voice(stops, respond_start=respond_start, port=port) as (ha, starts, audio):
            try:
                assert await asyncio.wait_for(starts.get(), 5) == 3
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "idle -> listening", secs=0))
                await sync(ha)
                before = len(audio)
                if not old_refused:
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "wake-word-timeout"})
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    await sync(ha)
                await asyncio.sleep(0.1)
                assert starts.empty() and len(audio) == before, "the queued start or its audio went out before the old response"
                assert stops == [True]

                if cancel:
                    proc.send_signal(signal.SIGUSR2)
                    assert await until(lambda: logged(log, "listening -> idle", secs=0))
                    await sync(ha)
                    assert starts.empty() and stops == [True], "cancelling an unsent run sent an extra message"
                old_response.set()
                assert await asyncio.wait_for(starts.get(), 1) == (3 if cancel else 1)
                if not cancel:
                    # The normal 800 ms lead-in precedes the first live frame sent to this run.
                    assert await until(lambda: len(audio) >= before + 25600)
                    assert audio[before:before + 25600] == bytes(25600), "the queued start lost its lead-in"
                    before = len(audio)
                    await asyncio.sleep(5.5 if old_refused else 0.1)
                    assert len(audio) > before and starts.empty(), "the delayed RUN_START lost the live button turn"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    assert await asyncio.wait_for(starts.get(), 5) == 3, "the button turn did not finish normally"
                else:
                    assert stops == [True], "the cancelled button turn sent a stop"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "wake-provider-unavailable"})
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    await expect_remote_backoff(starts, audio, log)
            finally:
                old_response.set()
    outcome = "cancelled before send, next failure backs off" if cancel else f"delayed RUN_START after old {'refusal' if old_refused else 'acceptance'}"
    print(f"ok   ESPHome: serializes button starts ({outcome})")


async def expect_voice_reset(disconnected, log, reason, timeout=6):
    graceful = await asyncio.wait_for(disconnected.get(), timeout)
    message = f"voice assistant: {reason}, closing voice link"
    if not graceful: message += " with pending voice frames"
    assert await until(lambda: logged(log, message, secs=0), timeout=1)


@contextlib.contextmanager
def esphome_writer_echo(shim, port, wake, encrypted):
    import base64

    with tempfile.TemporaryDirectory() as state:
        hold = Path(state) / "hold_write"
        key = base64.b64encode(os.urandom(32)).decode() if encrypted else None
        if key: (Path(state) / "api_key").write_text(key + "\n")
        env = {"HASSMIC_STATE": state, "LD_PRELOAD": shim, "HASSMIC_TEST_ESPHOME_WRITE": str(hold)}
        with echo("-w", wake, "-W", "0", "-a", "0", port=port, extra_env=env) as (proc, _, log):
            try:
                yield proc, log, hold, key
            finally:
                hold.unlink(missing_ok=True)


async def hold_esphome_writer(ha, hold, log):
    hold.touch()
    ha._get_connection().send_message(DeviceInfoRequest())
    assert await until(lambda: logged(log, "test: held ESPHome write", secs=0))


async def esphome_writer_backlog(shim, port, case, *, encrypted=False):
    with esphome_writer_echo(shim, port, "remote", encrypted) as (proc, log, hold, key):
        ha = APIClient("127.0.0.1", port, None, noise_psk=key)
        starts, stops = asyncio.Queue(), asyncio.Queue()
        disconnected, acknowledge = asyncio.Event(), asyncio.Event()

        async def bye(_expected): disconnected.set()
        async def start(_conversation, flags, _settings, _phrase, _wake=None):
            starts.put_nowait(flags)
            if case == "start": await acknowledge.wait()
            return 0
        async def stop(abort): stops.put_nowait(abort)
        async def mic(_pcm, *_): pass

        await ha.connect(login=True, on_stop=bye)
        try:
            if case == "abort":
                ha.subscribe_voice_assistant(handle_start=start, handle_stop=stop, handle_audio=mic)
                assert await asyncio.wait_for(starts.get(), 3) == 3
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            await sync(ha)
            await hold_esphome_writer(ha, hold, log)
            if case == "start":
                ha.subscribe_voice_assistant(handle_start=start, handle_stop=stop, handle_audio=mic)
                assert await until(lambda: logged(log, "voice assistant: subscribed", secs=0))
            else:
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "idle -> listening", secs=0))
            # The prior frame occupies most of the old deadline. HA then responds after it would have expired.
            await asyncio.sleep(4.1)
            hold.unlink()
            if case == "start": assert await asyncio.wait_for(starts.get(), 2) == 3
            else: assert await asyncio.wait_for(stops.get(), 2)
            await asyncio.sleep(1.5)
            if case == "start": acknowledge.set()
            else:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 2) == 1
            await sync(ha)
            assert not disconnected.is_set(), "the response deadline included time in the writer queue"
        finally:
            acknowledge.set()
            hold.unlink(missing_ok=True)
            await ha.disconnect()

    framing = "encrypted" if encrypted else "plaintext"
    print(f"ok   ESPHome writer: {case} under {framing} backpressure")


async def esphome_writer_resubscribe(shim, port, case, *, encrypted=False):
    with esphome_writer_echo(shim, port, "local", encrypted) as (proc, log, hold, key):
        disconnected = asyncio.Queue()
        async with contextlib.AsyncExitStack() as stack:
            ha, starts, audio = await stack.enter_async_context(
                esphome_voice(port=port, disconnected=disconnected, noise_psk=key))
            if case.startswith("completed"):
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                await sync(ha)
                assert await until(lambda: len(audio) > 25600)
            if case != "completed clean": await hold_esphome_writer(ha, hold, log)
            if case.startswith("completed"):
                if case == "completed": await asyncio.sleep(0.2)  # Keep several capture blocks behind the held write.
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await until(lambda: logged(log, "thinking -> idle", secs=0))
                if case == "completed clean": await sync(ha)
            else:
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "idle -> listening", secs=0))

            old_audio = len(audio)
            conn = ha._get_connection()
            conn.send_message(SubscribeVoiceAssistantRequest(subscribe=False))
            assert await until(lambda: logged(log, "voice assistant: unsubscribed", secs=0))
            if case == "completed clean":
                conn.send_message(SubscribeVoiceAssistantRequest(subscribe=True))
                await sync(ha)
                assert disconnected.empty() and starts.empty() and len(audio) == old_audio
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
            else:
                try:
                    # Resume the writer without sending a replacement subscription.
                    assert await until(lambda: logged(log, "unsubscribed, closing voice link with pending voice frames", secs=0))
                finally:
                    hold.unlink()
                await expect_voice_reset(disconnected, log, "unsubscribed")
                assert starts.empty() and len(audio) == old_audio, "the old link delivered voice after unsubscribe"
                if case == "competing":
                    _, peer_starts, peer_audio = await stack.enter_async_context(esphome_voice(port=port, noise_psk=key))
                    proc.send_signal(signal.SIGUSR2)
                    assert await asyncio.wait_for(peer_starts.get(), 3) == 1
                    assert await until(lambda: len(peer_audio) > 25600), "retiring the old link held voice"

    framing = "encrypted" if encrypted else "plaintext"
    print(f"ok   ESPHome writer: {framing} resubscription after {case}")


async def esphome_management_backlog_after_voice(shim, port):
    from aioesphomeapi.api_pb2 import HelloRequest, VoiceAssistantEventResponse
    from google.protobuf.internal.encoder import _VarintBytes

    def frame(kind, msg=None):
        body = msg.SerializeToString() if msg is not None else b""
        return b"\0" + _VarintBytes(len(body)) + _VarintBytes(kind) + body

    async def varint(reader):
        n = 0
        for offset in range(0, 35, 7):
            octet = (await reader.readexactly(1))[0]
            n |= (octet & 127) << offset
            if octet < 128: return n
        raise ValueError("invalid ESPHome varint")

    async def receive_frame(reader, expected, *, forbidden=None):
        async with asyncio.timeout(5):
            while True:
                assert await reader.readexactly(1) == b"\0"
                length, kind = await varint(reader), await varint(reader)
                await reader.readexactly(length)
                assert kind not in (5, forbidden)
                if kind == expected: return

    env = {"LD_PRELOAD": shim, "HASSMIC_TEST_ESPHOME_SMALL_BUFFER": "1"}
    with echo("-w", "local", "-W", "0", "-a", "0", port=port, extra_env=env) as (proc, _, log):
        with socket.socket() as sock:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            sock.setblocking(False)
            await asyncio.get_running_loop().sock_connect(sock, ("127.0.0.1", port))
            reader, writer = await asyncio.open_connection(sock=sock)
            try:
                writer.write(frame(1, HelloRequest(api_version_major=1, api_version_minor=13)))
                await receive_frame(reader, 2)
                subscribe = frame(89, SubscribeVoiceAssistantRequest(subscribe=True, flags=4))
                writer.write(subscribe)
                assert await until(lambda: logged(log, "voice assistant: subscribed", secs=0))
                proc.send_signal(signal.SIGUSR2)
                await receive_frame(reader, 90)
                writer.write(frame(91) + frame(92, VoiceAssistantEventResponse(event_type=Ev.VOICE_ASSISTANT_RUN_START)))
                await receive_frame(reader, 106)
                writer.write(frame(92, VoiceAssistantEventResponse(event_type=Ev.VOICE_ASSISTANT_STT_VAD_END)) +
                             frame(92, VoiceAssistantEventResponse(event_type=Ev.VOICE_ASSISTANT_RUN_END)) + frame(7))
                await receive_frame(reader, 8)

                after = os.path.getsize(log)
                writer.transport.pause_reading()
                writer.write(frame(11) * 48)  # ListEntitiesRequest: fill TCP with management frames only.
                assert await until(lambda: logged(log, "test: ESPHome send buffer filled", secs=0, after=after))
                writer.write(frame(89) + subscribe + frame(7))
                assert await until(lambda: logged(log, "voice assistant: unsubscribed", secs=0))
                writer.transport.resume_reading()
                await receive_frame(reader, 8, forbidden=106)
                proc.send_signal(signal.SIGUSR2)
                await receive_frame(reader, 90)
            finally:
                writer.close()

    print("ok   ESPHome writer: management backpressure preserves a completed turn's connection")


async def esphome_writer_backlog_cases():
    with tempfile.TemporaryDirectory() as tmp:
        shim = os.path.join(tmp, "esphome_writer_hold.so")
        subprocess.run(["cc", "-shared", "-fPIC", os.path.join(ROOT, "tests", "esphome_writer_hold.c"),
                        "-o", shim, "-ldl"], check=True)
        await asyncio.gather(esphome_writer_backlog(shim, PORT + 65, "start"),
                             esphome_writer_backlog(shim, PORT + 66, "abort", encrypted=True),
                             esphome_writer_resubscribe(shim, PORT + 67, "uncancelled"),
                             esphome_writer_resubscribe(shim, PORT + 68, "uncancelled", encrypted=True),
                             esphome_writer_resubscribe(shim, PORT + 69, "competing", encrypted=True),
                             esphome_writer_resubscribe(shim, PORT + 70, "completed"),
                             esphome_writer_resubscribe(shim, PORT + 71, "completed clean", encrypted=True),
                             esphome_management_backlog_after_voice(shim, PORT + 72))


async def esphome_missing_start_ack(remote, port):
    args = ("-w", "remote") if remote else ()
    with echo("-P", "esphome", "-W", "0", *args, port=port) as (proc, _, log):
        disconnected = asyncio.Queue()
        old_response = asyncio.Event()

        async def respond_start(_flags):
            await old_response.wait()
            return None

        async with esphome_voice(respond_start=respond_start, port=port, disconnected=disconnected) as (_, starts, audio):
            try:
                if not remote: proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == (3 if remote else 1)
                assert await until(lambda: len(audio) > 25600)
                if not remote:
                    proc.send_signal(signal.SIGUSR2)
                    assert await until(lambda: logged(log, "listening -> idle", secs=0))
                    proc.send_signal(signal.SIGUSR2)
                await expect_voice_reset(disconnected, log, "start acknowledgement timed out")
                before = len(audio)
                async with esphome_voice(port=port) as (ha, new_starts, new_audio):
                    if remote: assert await asyncio.wait_for(new_starts.get(), 3) == 3
                    proc.send_signal(signal.SIGUSR2)
                    if remote:
                        assert await until(lambda: logged(log, "idle -> listening", secs=0))
                        ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    assert await asyncio.wait_for(new_starts.get(), 3) == 1
                    old_response.set()
                    await sync(ha)
                    assert await until(lambda: len(new_audio) > 25600)
                    assert len(audio) == before and new_starts.empty(), "the old link still affected capture"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    if remote: assert await asyncio.wait_for(new_starts.get(), 2) == 3
            finally:
                old_response.set()
    mode = "idle remote wake" if remote else "an earlier button turn"
    print(f"ok   ESPHome: a missing acknowledgement on {mode} closes the link and reconnect restores capture")


async def esphome_cancel_drain_timeout(secondary, port):
    args = ("-Y", "127.0.0.1") if secondary else ("-P", "esphome")
    with echo(*args, "-w", "remote", "-W", "0", port=port) as (proc, _, log):
        disconnected = asyncio.Queue()
        stops = []
        async with esphome_voice(stops, port=port, disconnected=disconnected) as (ha, starts, audio):
            assert await asyncio.wait_for(starts.get(), 3) == 3
            await sync(ha)
            if secondary:
                async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                    await client.write_event(RunSatellite().event())
                    await receive(client, "run-pipeline")
                    await asyncio.sleep(5.2)
                    assert disconnected.empty(), "Wyoming takeover disconnected ESPHome management"
                    await sync(ha)
                    assert (await mic_chunks_during(client, 0.2))[0], "the overdue drain stopped Wyoming capture"
                    await client.write_event(PauseSatellite().event())
                    await expect_voice_reset(disconnected, log, "cancelled run did not end", timeout=1)
                    async with esphome_voice(port=port) as (_, resumed, _):
                        assert await asyncio.wait_for(resumed.get(), 3) == 3
            else:
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: stops == [True])
                await sync(ha)
                before = len(audio)
                await expect_voice_reset(disconnected, log, "cancelled run did not end")
                assert len(audio) == before, "button audio escaped the drain"
            assert starts.empty() and stops == [True], "the cancelled wake run was replaced on the old link"
    mode = "Wyoming hands back voice" if secondary else "the button waits"
    print(f"ok   ESPHome: a cancelled wake run that sends no RUN_END closes the link while {mode}")


async def esphome_failed_run_drain(missing_end, port=PORT):
    with echo("-P", "esphome", "-W", "0", port=port) as (proc, _, log):
        disconnected = asyncio.Queue()
        async with esphome_voice(port=port, disconnected=disconnected) as (ha, starts, audio):
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-provider-unavailable"})
            assert await until(lambda: logged(log, "listening -> idle", secs=0))
            await sync(ha)
            before, after = len(audio), os.path.getsize(log)
            proc.send_signal(signal.SIGUSR2)
            assert await until(lambda: logged(log, "idle -> listening", secs=0, after=after))
            await sync(ha)
            assert starts.empty() and len(audio) == before, "the replacement escaped the failed run's drain"
            if missing_end:
                await expect_voice_reset(disconnected, log, "failed run did not end")
                assert starts.empty() and len(audio) == before
                async with esphome_voice(port=port) as (fresh, new_starts, new_audio):
                    proc.send_signal(signal.SIGUSR2)
                    assert await asyncio.wait_for(new_starts.get(), 2) == 1
                    assert await until(lambda: len(new_audio) > 25600)
                    await finish_button(fresh, new_starts, log)
            else:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 2) == 1, "the old RUN_END did not release the queued turn"
                assert await until(lambda: len(audio) > before + 25600)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert await until(lambda: logged(log, "listening -> idle", secs=0, after=after), timeout=1)
                before = len(audio)
                await asyncio.sleep(0.15)
                assert len(audio) == before and starts.empty(), "terminal-only completion left the mic streaming"
    outcome = "a missing RUN_END resets the link" if missing_end else "the replacement honors its terminal-only RUN_END"
    print(f"ok   ESPHome: after a failed run, {outcome}")


async def esphome_idle_request_timeout(cancelled, port):
    with echo("-P", "esphome", port=port) as (proc, _, log):
        disconnected, stops, release = asyncio.Queue(), [], asyncio.Event()

        async def respond_start(_flags):
            if not cancelled: await release.wait()
            return 0

        async with esphome_voice(stops, respond_start=respond_start, port=port, disconnected=disconnected) as (ha, starts, _):
            try:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                await sync(ha)
                if cancelled:
                    proc.send_signal(signal.SIGUSR2)
                    assert await until(lambda: stops == [True])
                else:
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await until(lambda: logged(log, "listening -> idle", secs=0))
                reason = "cancelled run did not end" if cancelled else "start acknowledgement timed out"
                await expect_voice_reset(disconnected, log, reason)
                assert starts.empty(), "the test sent a replacement before the idle link closed"
                async with esphome_voice(port=port) as (fresh, new_starts, audio):
                    proc.send_signal(signal.SIGUSR2)
                    assert await asyncio.wait_for(new_starts.get(), 2) == 1, "the first press after reconnect was lost"
                    assert await until(lambda: len(audio) > 25600)
                    await finish_button(fresh, new_starts, log)
            finally:
                release.set()
    print(f"ok   ESPHome: the idle link recovers from a missing {'run end' if cancelled else 'start ack'} before the next button press")


async def esphome_delayed_start_ack(remote, port):
    args = ("-w", "remote") if remote else ()
    with echo("-P", "esphome", *args, port=port) as (proc, _, log):
        delayed = asyncio.Event()
        disconnected = asyncio.Queue()

        async def respond_start(_flags):
            await delayed.wait()
            return 0

        async with esphome_voice(respond_start=respond_start, port=port, disconnected=disconnected) as (ha, starts, audio):
            try:
                if not remote: proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == (3 if remote else 1)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                if not remote:
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "working before acknowledgement"})
                    assert await until(lambda: logged(log, "working before acknowledgement", secs=0))
                await asyncio.sleep(5.3)
                assert disconnected.empty(), "a working pipeline lost its ESPHome connection before the ack arrived"
                await sync(ha)
                if remote: assert len(audio) > 160000, "working passive wake stopped capturing"
                delayed.set()
                await asyncio.sleep(0)
                await sync(ha)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                if not remote:
                    assert await until(lambda: logged(log, "thinking -> idle", secs=0))
                    proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 2) == (3 if remote else 1), "the late ack blocked the next run"
            finally:
                delayed.set()
    print(f"ok   ESPHome: {'passive wake' if remote else 'transcription'} survives a delayed start acknowledgement")


async def esphome_cancels_before_replacement(method="button"):
    with echo("-P", "esphome") as (proc, _, log):
        stops = []
        async with esphome_voice(stops) as (ha, starts, audio):
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            await sync(ha)
            after = os.path.getsize(log)
            if method == "wake":
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the earlier request"})
                await sync(ha)
                proc.send_signal(signal.SIGUSR1)
            else:
                if method == "mute":
                    entities, _ = await ha.list_entities_services()
                    mute = next(e for e in entities if e.object_id == "mute")
                    ha.switch_command(mute.key, True)
                else:
                    proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "listening -> idle", secs=0, after=after))
                after = os.path.getsize(log)
                if method == "mute":
                    ha.switch_command(mute.key, False)
                    await sync(ha)
                proc.send_signal(signal.SIGUSR2)
            assert await until(lambda: logged(log, "idle -> listening", secs=0, after=after))
            await sync(ha)
            before = len(audio)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-provider-unavailable"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "cancelled transcript"})
            await sync(ha)
            assert starts.empty() and len(audio) == before and stops.count(True) == 1
            assert not logged(log, "cancelled transcript", secs=0)
            assert not logged(log, "listening -> idle", secs=0, after=after)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await asyncio.wait_for(starts.get(), 2) == 1
            assert await until(lambda: len(audio) > before + 25600)
            await finish_button(ha, starts, log)
    print(f"ok   ESPHome: after cancellation by {method}, a replacement waits through old events until RUN_END")


async def esphome_buffered_start_audio():
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "mic.raw")
        samples = tone(16000, 0.1)
        with open(path, "wb") as f:
            f.write(samples)
        with echo("-P", "esphome", "-w", "remote", extra_env={"HASSMIC_CAP": path}) as (proc, _, log):
            old_response = asyncio.Event()
            first = True

            async def respond_start(_flags):
                nonlocal first
                if first:
                    first = False
                    await old_response.wait()
                return 0

            async with esphome_voice(respond_start=respond_start) as (ha, starts, audio):
                try:
                    assert await asyncio.wait_for(starts.get(), 3) == 3
                    proc.send_signal(signal.SIGUSR2)
                    assert await until(lambda: logged(log, "idle -> listening", secs=0))
                    await sync(ha)
                    before = len(audio)
                    await asyncio.sleep(0.65)
                    with open(path, "wb") as f:
                        f.write(bytes(len(samples)))    # subsequent live capture is silent
                    await asyncio.sleep(0.95)
                    assert starts.empty() and len(audio) == before
                    old_response.set()
                    await asyncio.sleep(0)
                    await sync(ha)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "stale wake transcript"})
                    await sync(ha)
                    assert starts.empty() and len(audio) == before, "a late wake event released the queued button"
                    assert not logged(log, "stale wake transcript", secs=0), "the cancelled pipeline's transcript was applied"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    assert await asyncio.wait_for(starts.get(), 1) == 1
                    assert await until(lambda: len(audio) >= before + 25600 + 32000)
                    assert audio[before:before + 25600] == bytes(25600), "the buffer lost its lead-in"
                    assert any(audio[before + 25600:before + 57600]), "the queued speech never reached ESPHome"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    assert await asyncio.wait_for(starts.get(), 2) == 3, "a button turn with only RUN_START and RUN_END did not finish"
                finally:
                    old_response.set()
    print("ok   ESPHome: late wake events are dropped, then a queued button sends its buffered speech and completes")


async def esphome_queued_end_after_drain(port, outcome="flush"):
    web = port + 20
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "mic.raw")
        capture(path)
        with open(path, "rb") as f:
            speech = f.read()
        with open(path, "wb") as f:
            f.write(bytes(1600))
        with echo("-P", "esphome", "-w", "remote", "-W", str(web), port=port, extra_env={"HASSMIC_CAP": path}) as (proc, _, log):
            wait_port(web)
            page = Browser(web)
            assert page.login_with_button(proc)
            assert page.set(end_of_request="normal")["applied"] == 1
            stops = []
            disconnected = asyncio.Queue()

            async with esphome_voice(stops, port=port, disconnected=disconnected) as (ha, starts, audio):
                assert await asyncio.wait_for(starts.get(), 3) == 3
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "idle -> listening", secs=0))
                with open(path, "wb") as f:
                    f.write(speech)
                assert await until(lambda: logged(log, "end of request: heard here", secs=0), timeout=4.5), \
                    "the Echo did not hear the utterance end before the start deadline"
                await sync(ha)
                assert starts.empty() and stops == [True], "the button stopped before it was sent"
                before = len(audio)
                if outcome == "timeout":
                    await expect_voice_reset(disconnected, log, "cancelled run did not end")
                    assert await until(lambda: logged(log, "queued request failed (cancelled run did not end)", secs=0), timeout=1)
                    led = os.path.join(os.path.dirname(log), "led")
                    assert await until(lambda: os.path.exists(led) and logged(led, "anim_start_error_short", secs=0))
                else:
                    if outcome == "mute": assert page.set(mute="on")["applied"] == 1
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    if outcome == "flush":
                        assert await asyncio.wait_for(starts.get(), 2) == 1, "the drained wake run did not release the locally ended turn"
                        assert await until(lambda: stops == [True, False], timeout=1), "the queued end-of-audio was lost"
                        assert audio[before:before + 25600] == bytes(25600) and any(audio[before + 25600:]), "the queued speech was lost"
                    else:
                        await sync(ha)
                        assert logged(log, "thinking -> idle", secs=0)
                if outcome != "flush":
                    assert starts.empty() and len(audio) == before and stops == [True], "discarded speech reached Home Assistant"
    print(f"ok   ESPHome: queued utterance and end marker handled correctly on {outcome}")


async def dual_refusal_while_yielded():
    with echo("-Y", "127.0.0.1") as (proc, _, log):
        respond = asyncio.Event()
        first = True

        async def respond_start(_flags):
            nonlocal first
            if first:
                first = False
                await respond.wait()
                return None
            return 0

        async with esphome_voice(respond_start=respond_start) as (ha, starts, _):
            try:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 5) == 1
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "listening -> idle", secs=0))

                async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                    await client.write_event(RunSatellite().event())
                    assert await until(lambda: logged(log, "voice: wyoming", secs=0))
                    respond.set()
                    assert await until(lambda: logged(log, "ignored stale start refusal", secs=0))
                assert await until(lambda: logged(log, "voice: esphome", secs=0))

                after = os.path.getsize(log)
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 5) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-provider-unavailable"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert await until(lambda: logged(log, "listening -> idle", secs=0, after=after), timeout=1), \
                    "the refused old start hid the new turn's error and kept it listening"
            finally:
                respond.set()
    print("ok   -Y: a refused start while Wyoming owns voice leaves the next ESPHome turn clear to fail")


async def dual_esphome_button_startup_error():
    with echo("-Y", "127.0.0.1", "-w", "remote") as (proc, _, log):
        async with esphome_voice() as (ha, starts, _), AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            assert await asyncio.wait_for(starts.get(), 3) == 3
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            await sync(ha)
            proc.send_signal(signal.SIGUSR2)
            assert await until(lambda: logged(log, "idle -> listening", secs=0))
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            await sync(ha)
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            assert not logged(log, "voice: wyoming", secs=0), "Wyoming took voice before the button turn failed"

            # The wake run drained. This error is from the replacement ASR turn.
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-provider-missing"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            await receive(client, "run-pipeline", timeout=1.5)
            assert logged(log, "voice: wyoming", secs=0), "the failed button turn kept voice"
    print("ok   -Y: an ASR startup error after draining the cancelled wake run releases voice")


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


async def ahead(ended, secondary=False):
    """The button cuts both queued clips, each reported played before the new ASR run."""
    port = PORT + 86 if secondary else PORT
    with echo(*wyoming_args(True, secondary), "-W", "0", "-y", "remote" if secondary else "local",
              port=port) as (proc, play, _):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else port) as client:
            await client.write_event(RunSatellite().event())
            if not secondary:
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                proc.send_signal(signal.SIGUSR1)
            await receive(client, "run-pipeline")
            await send(client, 1500, True)
            await send(client, 1500, ended)
            await client.write_event(Event("ping"))
            await receive(client, "pong", reject="played")
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
            before = os.path.getsize(play)
            await button_cut(proc, client, clips=2, remote=secondary)
            heard = (os.path.getsize(play) - before) // (RATE // 1000 * 2)
            if not ended: await client.write_event(AudioStop().event())
            got, mic = await watch(client, 1.6)       # longer than the second reply
            assert not got and mic and heard < 500, (got, mic, heard)
    print(f"ok   {'-Y ' if secondary else ''}-D: the button cuts two queued clips (last ended: {ended}), {heard} ms heard after it")


async def crossing_clip(secondary):
    """The next clip was in transit during a local cut. Keep the speaker blocked until both starts arrive."""
    port = PORT + 86 if secondary else PORT
    endpoint = WYOMING_PORT if secondary else port
    with echo(*wyoming_args(True, secondary), "-W", "0", "-y", "remote", port=port) as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", endpoint) as client:
            with held_speaker(play) as (speaker, full):
                await client.write_event(RunSatellite().event())
                await receive(client, "run-pipeline")
                await send(client, 2000, False)
                assert await until(full)
                await asyncio.sleep(0.15)                     # the following write is blocked
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "barge-in", 0))
                await client.write_event(AudioStop().event())
                await send(client, 200, False)
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="played")
                assert await until(lambda: speaker_drained(speaker))
                await expect_button_run(client, clips=2, remote=True)
        async with AsyncTcpClient("127.0.0.1", endpoint) as fresh:
            await fresh.write_event(RunSatellite().event())
            run = await receive(fresh, "run-pipeline", reject="played")
            assert run.data["start_stage"] == "wake"
            await receive(fresh, "audio-chunk", reject="played")
    print(f"ok   {'-Y ' if secondary else ''}-D: an audio-start crossing the button cut cannot strand ASR or the next client")


async def muted_button_cut(secondary):
    """Pause before the button, or mute while its cut drains. Acknowledge the clip without opening ASR."""
    with echo(*wyoming_args(True, secondary), "-y", "remote") as (proc, play, log), held_speaker(play) as (speaker, full):
        async with contextlib.AsyncExitStack() as stack:
            if secondary:
                ha, _, _ = await stack.enter_async_context(esphome_voice())
                entities, _ = await ha.list_entities_services()
                mute = next(e.key for e in entities if e.object_id == "mute")
            client = await stack.enter_async_context(AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT))
            await client.write_event(RunSatellite().event())
            await receive(client, "run-pipeline")
            await client.write_event(Detection(name="alexa").event())
            await send(client, 3000, False)
            assert await until(full)
            await asyncio.sleep(0.15)
            await client.write_event(Detection(name="alexa").event())
            assert await until(lambda: logged(log, "speaking -> listening", 0))
            if secondary:
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "barge-in", 0))
                ha.switch_command(mute, True)
                await sync(ha)
            else:
                await client.write_event(PauseSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong", reject="played")
            if not secondary: proc.send_signal(signal.SIGUSR2)
            assert await mic_chunks_during(client, 0.15) == (0, False, 0)
            assert await until(lambda: speaker_drained(speaker), 1)
            assert (await asyncio.wait_for(client.read_event(), 1)).type == "played"
            assert await mic_chunks_during(client, 0.2) == (0, False, 0)
    print(f"ok   {'-Y mute during a cut' if secondary else 'pause before a cut'}: one played, no new capture")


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


async def gain(port):
    """-D, a client that keeps one stream open for the whole conversation (audio-stop ends the run): between the replies
    the microphone's gain is the talker's again, and something loud during a reply is forgotten with it"""
    with tempfile.TemporaryDirectory() as tmp:
        cap = os.path.join(tmp, "cap.raw"); quiet_talker(cap, 7.0)
        t0 = time.monotonic()
        with echo("-P", "wyoming", "-D", "-W", "0", port=port, extra_env={"HASSMIC_CAP": cap}) as (proc, play, log):
            async with AsyncTcpClient("127.0.0.1", port) as client:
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


async def trace(lag, port):
    """-D: the gain stands still over a reply, or the agent hears the trace of it as the talker and answers itself (#173).
    lag: ms the stream is behind the microphone (noise reduction catching up on an Echo): the reply's end then goes out
    after it was heard, and is held all the same"""
    with tempfile.TemporaryDirectory() as tmp:
        cap = os.path.join(tmp, "cap.raw"); reply_trace(cap)
        t0 = time.monotonic()
        with echo("-P", "wyoming", "-D", "-W", "0", port=port, extra_env={"HASSMIC_CAP": cap, "HASSMIC_FAKE_TX_LAG": str(lag)}) as (proc, play, log):
            async with AsyncTcpClient("127.0.0.1", port) as client:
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
            if remote and how == "button after detection":
                at = os.path.getsize(log)
                await client.write_event(Detection(name="alexa").event())
                assert await until(lambda: logged(log, "speaking -> listening", secs=0, after=at))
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
        with socket.socket() as sock:
            sock.settimeout(1)
            assert sock.connect_ex(("127.0.0.1", WYOMING_PORT)), "the Wyoming listener needs -Y"
    print("ok   -D under ESPHome: ignored, no Wyoming listener")


def misconfigured_listener():
    def config(*args, check=True):
        return subprocess.run([f"{ROOT}/build/hassmic-host", "-n", "Test Dot", *args],
                              capture_output=True, text=True, check=check, timeout=5)

    for args, service in ((("-P", "wyoming"), "_wyoming"), (("-p", str(WYOMING_PORT)), "_esphomelib")):
        result = config(*args, "-Y", "0.0.0.0/0", "-S")
        assert service + "._tcp" in result.stdout, (args, result.stdout)
        assert "-Y: needs ESPHome" in result.stderr, (args, result.stderr)

    invalid = (
        "bad-ip", "", "0.0.0.0", "0.0.0.0/32", "0.0.0.0/255.255.255.255", "255.255.255.255", "255.255.255.255/32",
        "224.0.0.1", "224.0.0.0/4", "224.0.0.0/240.0.0.0", "239.0.0.0/8",
        "192.168.1.0/", "192.168.1.0/33", "192.168.1.0/-1", "192.168.1.0/+24",
        "192.168.1.0/08", "192.168.1.0/00", "192.168.1.0/024", "192.168.1.0/24x", "192.168.1.0/24/1",
        "192.168.1.0/24 ", "192.168.1.0/ 24", "/24", "::1", "192.168.0.0/255.0.255.0", "0.0.0.0/0.0.0.255",
        "192.168.1.40/24", "192.168.1.40/255.255.255.0", "192.168.1.40/0", "127.0.0.1/8",
    )
    for spec in invalid:
        result = config("-Y", spec, "-D", "-S")
        assert "_esphomelib._tcp" in result.stdout, (spec, result.stdout)
        assert "-Y: expected" in result.stderr and "ignored" in result.stderr, (spec, result.stderr)
        assert "-D: Wyoming only, ignored" in result.stderr, (spec, result.stderr)

    result = config("-Y", "127.0.0.1", "-Y", "bad-ip", "-D", "-S")
    assert "_esphomelib._tcp" in result.stdout and "-Y: expected" in result.stderr, result
    assert "-D: Wyoming only, ignored" in result.stderr, result.stderr

    valid = (
        "127.0.0.1", "127.0.0.1/32", "127.0.0.1/255.255.255.255", "127.0.0.0/31", "127.0.0.0/30",
        "127.0.0.0/255.255.255.252", "0.0.0.0/1", "0.0.0.0/0", "0.0.0.0/0.0.0.0",
        "0.0.0.1", "0.0.0.0/31", "0.0.0.0/30", "0.0.0.0/255.255.255.252", "0.0.0.0/24", "0.0.0.0/8",
        "224.0.0.0/3", "224.0.0.0/224.0.0.0", "240.1.2.3", "240.0.0.0/4", "255.255.255.254/31",
    )
    for spec in valid:
        result = config("-Y", spec, "-D", "-S")
        assert "_esphomelib._tcp" in result.stdout, (spec, result.stdout)
        assert "-Y:" not in result.stderr and "-D:" not in result.stderr, (spec, result.stderr)

    result = config("-Y", "bad-ip", "-Y", "0.0.0.0/0", "-D", "-S")
    assert "_esphomelib._tcp" in result.stdout and result.stderr.count("-Y: expected") == 1, result
    assert "-D:" not in result.stderr, result.stderr

    # The launcher appends -S after ARGS. A missing value must fail before the daemon starts.
    for args in (("-Y",), ("-Y", "-S"), ("-Y", "-D", "-S"), ("-Y", "--", "-S"), ("-DY", "-S"),
                 ("-Y", "127.0.0.1", "-Y", "-S")):
        result = config("-P", "esphome", *args, check=False)
        assert result.returncode == 2 and not result.stdout, result
        assert "-Y: expected" not in result.stderr, result
        assert "usage: hassmic" in result.stderr and "[-Y ip[/mask]]" in result.stderr, result

    for args in (("-Y", "bad-ip"), ("-Y-D",), ("-Y", "-")):
        result = config("-P", "esphome", *args, "-S")
        assert "_esphomelib._tcp" in result.stdout, result
        assert "-Y: expected" in result.stderr and "ignored" in result.stderr, result
    result = config("-W", "0", "-y", "remote", "-S")
    assert "_esphomelib._tcp" in result.stdout and "-y: Wyoming only, ignored" in result.stderr, result
    for args in (("-y",), ("-y", "-S"), ("-y", "lcoal", "-S")):
        result = config(*args, check=False)
        assert result.returncode == 2 and not result.stdout and "[-y local|remote]" in result.stderr, result
    print("ok   -Y requires an IPv4 allow spec and preserves primary mDNS")


async def receive(client, event_type, *, reject=None, timeout=5):
    async def read():
        while (ev := await client.read_event()) is not None:
            assert ev.type != reject, f"unexpected {ev.type} while waiting for {event_type}"
            if ev.type == event_type: return ev
        raise AssertionError(f"connection closed while waiting for {event_type}")
    return await asyncio.wait_for(read(), timeout)


@contextlib.asynccontextmanager
async def esphome_voice(stops=None, *, respond_start=None, port=PORT, disconnected=None, wake_word_audio=False, noise_psk=None):
    client = APIClient("127.0.0.1", port, None, noise_psk=noise_psk)
    async def on_stop(expected):
        disconnected.put_nowait(expected)
    await client.connect(login=True, on_stop=on_stop if disconnected is not None else None)
    starts = asyncio.Queue()
    audio = bytearray()

    async def start(_conversation, flags, _settings, _phrase, wake=None):
        starts.put_nowait((flags, wake) if wake_word_audio else flags)
        if respond_start is not None: return await respond_start(flags)
        return 0

    async def stop(abort):
        if stops is not None: stops.append(abort)
    async def mic(pcm, *_): audio.extend(pcm)

    try:
        client.subscribe_voice_assistant(handle_start=start, handle_stop=stop, handle_audio=mic,
                                         wake_word_audio=wake_word_audio)
        await sync(client)
        yield client, starts, audio
    finally:
        await client.disconnect()


async def reply(client):
    await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
    await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1\0" * (RATE // 5)).event())


async def wyoming_allow_range(spec, accepted, *, unrestricted=False):
    class BoundClient(AsyncTcpClient):
        def __init__(self, source):
            super().__init__("127.0.0.1", WYOMING_PORT)
            self.source = source

        async def connect(self):
            self._reader, self._writer = await asyncio.open_connection(self.host, self.port, local_addr=(self.source, 0))

    with echo("-Y", spec, "-D") as (proc, play, log):
        listening = "any IPv4 client (unauthenticated)" if unrestricted else "127.0.0.0/30"
        assert logged(log, f"Wyoming: listening on {WYOMING_PORT} for {listening}"), spec
        assert not logged(log, "-D: Wyoming only, ignored", secs=0), spec
        if not unrestricted:
            reader, writer = await asyncio.open_connection("127.0.0.1", WYOMING_PORT, local_addr=("127.0.0.5", 0))
            try:
                assert await asyncio.wait_for(reader.read(1), 2) == b"", spec
            finally:
                writer.close()
                await writer.wait_closed()
            assert logged(log, "rejected 127.0.0.5, outside the range set by -Y"), spec

        async with esphome_voice() as (ha, starts, audio):
            for source in accepted:
                async with BoundClient(source) as client:
                    await client.write_event(Event("ping"))
                    await receive(client, "pong")
                    if unrestricted:
                        await client.write_event(RunSatellite().event())
                        await client.write_event(Event("ping"))
                        await receive(client, "pong")
                        proc.send_signal(signal.SIGUSR2)
                        assert (await receive(client, "run-pipeline")).data["start_stage"] == "asr", spec
                        await receive(client, "audio-chunk")
                        pcm = b"\1\0" * RATE
                        await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
                        await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event())
                        assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), spec
                        await mic_chunks_during(client, 0.15)   # drain chunks sent before playback began
                        during, _, _ = await mic_chunks_during(client, 0.2)
                        assert during > 0 and not audio and starts.empty(), spec
                        await client.write_event(AudioStop().event())
                        await receive(client, "played")
                        assert os.path.getsize(play) == len(pcm), spec
                        assert (await ha.device_info()).name == "test-dot", spec
    print(f"ok   -Y {spec}: {'unrestricted duplex handover' if unrestricted else 'source range enforced'}")


async def consecutive_replies():
    with echo("-P", "wyoming") as (_, play, _):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            pcm = b"\1\0" * (RATE // 4)
            for _ in range(2):
                await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event())
                await client.write_event(AudioStop().event())

            for _ in range(2):
                await receive(client, "played", reject="error")
            assert os.path.getsize(play) == 2 * len(pcm), "the two clips did not play in full"
    print("ok   Wyoming: two consecutive clips play in full and each returns played")


def rss_kib(proc):
    with open(f"/proc/{proc.pid}/status") as status:
        return next(int(line.split()[1]) for line in status if line.startswith("VmRSS:"))


def spool_files(proc):
    folder = f"/proc/{proc.pid}/fd"
    paths = {}
    for fd in os.listdir(folder):
        with contextlib.suppress(FileNotFoundError):
            link = f"{folder}/{fd}"
            path = os.readlink(link)
            if "hassmic-tts-" in path: paths[link] = path
    return paths


async def long_wyoming_reply():
    port = PORT + 80
    with echo("-P", "wyoming", "-W", "0", port=port) as (proc, play, _):
        async with AsyncTcpClient("127.0.0.1", port) as client:
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            before = rss_kib(proc)
            rate, seconds = 48000, 46             # 8,832,000 bytes exceeds the old 8 MiB limit
            pcm = b"\1\0" * (2 * rate // 10)    # 100 ms of stereo PCM
            chunk = AudioChunk(rate=rate, width=2, channels=2, audio=pcm).event()
            await client.write_event(AudioStart(rate=rate, width=2, channels=2).event())
            for _ in range(seconds * 10):
                await client.write_event(chunk)
            await client.write_event(AudioStop().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong", reject="error")
            growth = rss_kib(proc) - before
            assert growth < 2048, f"the burst grew RSS by {growth} KiB"
            spools = spool_files(proc)
            state = os.path.join(os.path.dirname(play), "state")
            assert len(spools) >= 2 and all(p.startswith(state + "/") and p.endswith(" (deleted)") for p in spools.values())
            assert not any(name.startswith("hassmic-tts-") for name in os.listdir(state)), "the spool left a file on disk"
            await receive(client, "played", reject="error", timeout=seconds + 5)
            assert os.path.getsize(play) == len(pcm) * seconds * 10, "the long clip did not play in full"
            assert not spool_files(proc), "the idle player kept a spool open"
    print(f"ok   Wyoming: a 46-second stereo clip plays in full with {growth} KiB RSS growth")


async def wyoming_spool_read_failure():
    with echo("-P", "wyoming") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            rate, channels = 48000, 2
            await client.write_event(AudioStart(rate=rate, width=2, channels=channels).event())
            for seconds in (1, 5):                       # the RAM block gives the test time to truncate the spool
                pcm = b"\1\0" * (rate * channels * seconds)
                await client.write_event(AudioChunk(rate=rate, width=2, channels=channels, audio=pcm).event())
            await client.write_event(AudioStop().event())
            await reply(client)
            await client.write_event(AudioStop().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong", reject="error")
            (spool,) = spool_files(proc)
            with open(spool, "r+b") as f:
                f.truncate(0)
            assert (await receive(client, "error", reject="played")).data["code"] == "audio-playback-failed"
            await receive(client, "played", reject="error")
            assert logged(log, "could not read queued audio", secs=0), "the spool read did not fail"
            assert os.path.getsize(play) == 2 * (rate * channels + RATE // 5), "the next queued clip did not play in full"
    print("ok   Wyoming: a failed spool read reports an error and the next queued clip plays in full")


async def wyoming_clip_limit():
    with echo("-P", "wyoming") as (proc, play, _):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            start = AudioStart(rate=RATE, width=2, channels=1).event()
            pcm = b"\1\0" * RATE
            await client.write_event(start)
            await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event())
            await client.write_event(AudioStop().event())
            for _ in range(31):
                await client.write_event(start)
                await client.write_event(AudioStop().event())
            await client.write_event(start)
            error = await receive(client, "error", reject="played", timeout=0.5)
            assert error.data["code"] == "audio-queue-full", error.data

            for _ in range(32):
                await receive(client, "played", reject="error")
            assert os.path.getsize(play) == len(pcm), "the extra clip displaced queued audio"
            assert not spool_files(proc), "a short reply used the spool"
            await reply(client)
            await client.write_event(AudioStop().event())
            await receive(client, "played", reject="error")
    print("ok   Wyoming: the clip limit preserves all 32 queued completions")


async def send_audio_burst(client):
    rate = 22050
    pcm = b"\1\0" * (rate // 10)
    chunk = AudioChunk(rate=rate, width=2, channels=1, audio=pcm).event()
    await client.write_event(AudioStart(rate=rate, width=2, channels=1).event())
    for _ in range(330):
        await client.write_event(chunk)
    return 330 * len(pcm)


async def ping_after_audio_burst():
    with echo("-P", "wyoming"):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            await send_audio_burst(client)
            started = time.monotonic()
            await client.write_event(Event("ping"))
            await receive(client, "pong", reject="error", timeout=0.5)
            elapsed = time.monotonic() - started
            assert elapsed < 0.5, f"queued audio delayed pong by {elapsed:.2f}s"
    print(f"ok   Wyoming: ping behind 33 seconds of queued audio returned in {elapsed:.3f}s")


async def handback_after_audio_burst(disconnect):
    with echo("-Y", "127.0.0.1") as (proc, play, log):
        async with esphome_voice() as (_, starts, _):
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                total = await send_audio_burst(client)
                started = time.monotonic()
                if disconnect:
                    await asyncio.wait_for(client.disconnect(), 0.9)
                else:
                    await client.write_event(PauseSatellite().event())
                assert await until(lambda: logged(log, "voice: esphome", secs=0), timeout=0.9), \
                    "queued audio delayed voice handback"
                elapsed = time.monotonic() - started
                assert elapsed < 0.9, f"queued audio delayed voice handback by {elapsed:.2f}s"
                written = os.path.getsize(play) if os.path.exists(play) else 0
                assert written < total, "the discarded clip played in full"
                proc.send_signal(signal.SIGUSR1)
                assert await asyncio.wait_for(starts.get(), 5) == 1, "ESPHome did not get the next wake word"
    action = "disconnect" if disconnect else "pause"
    print(f"ok   -Y: {action} behind 33 seconds of queued audio returned voice in {elapsed:.2f}s")


async def dual_queued_remote_wake():
    with echo("-Y", "127.0.0.1", "-D", "-w", "remote") as (_, play, log):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            await client.write_event(RunSatellite().event())
            await receive(client, "run-pipeline")
            await receive(client, "audio-chunk")
            pcm = b"\1\0" * (RATE // 2)
            start = AudioStart(rate=RATE, width=2, channels=1).event()
            chunk = AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event()
            await client.write_event(start)
            await client.write_event(chunk)
            await client.write_event(AudioStop().event())
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "first reply did not play"

            await client.write_event(Detection(name="alexa").event())
            await client.write_event(start)
            await client.write_event(chunk)
            await client.write_event(AudioStop().event())
            for _ in range(2):
                await receive(client, "played", reject="run-pipeline")
            assert os.path.getsize(play) == 2 * len(pcm), "the two clips did not play in full"
            assert logged(log, "state: speaking -> listening"), "the detection missed the first clip"
            assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
            await receive(client, "audio-chunk")
            assert logged(log, "state: speaking -> idle"), "the second clip kept the pipeline open"
    print("ok   -Y -D: a detection in the first clip leaves the second clip free to end the turn")


async def active_reply_past_timeout(secondary, port):
    with echo(*wyoming_args(True, secondary), "-y", "remote", "-W", "0", port=port) as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else port) as client:
            await client.write_event(RunSatellite().event())
            await receive(client, "run-pipeline")
            await receive(client, "audio-chunk")
            await client.write_event(Detection(name="alexa").event())
            await reply(client)
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "first chunk did not play"
            await client.write_event(Detection(name="alexa").event())
            assert await until(lambda: logged(log, "speaking -> listening", secs=0)), "remote wake missed the reply"

            pcm = b"\1\0" * (RATE // 5)
            chunk = AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event()

            async def monitor():
                count = 0
                while (ev := await client.read_event()) is not None:
                    if ev.type == "pong": return count
                    assert ev.type == "audio-chunk", ev
                    count += 1
                raise AssertionError("duplex client disconnected during playback")

            capture = asyncio.create_task(monitor())
            try:
                for _ in range(165):                         # keep the same reply open for another 33 seconds
                    await client.write_event(chunk)
                    await asyncio.sleep(0.2)
                assert not logged(log, "pipeline timeout", secs=0), "the watchdog cut the active reply"
                for _ in range(11): await client.write_event(chunk)
                assert await until(lambda: os.path.getsize(play) >= len(pcm) * 167)
                await client.write_event(Event("ping"))
                assert await asyncio.wait_for(capture, 2) > 165, "lost duplex audio during playback"
            finally:
                if not capture.done():
                    capture.cancel()
                    with contextlib.suppress(asyncio.CancelledError): await capture
            await button_cut(proc, client, remote=True)
            assert os.path.getsize(play) < len(pcm) * 177, "the button failed to cut the remaining music"
            await client.write_event(AudioStop().event())
            await receive(client, "audio-chunk", reject="played")
    print(f"ok   {'-Y ' if secondary else ''}-D: live music passes 30 seconds, then the button ends it without audio-stop")


async def closed_reply_past_timeout():
    port = PORT + 4
    with echo("-P", "wyoming", "-D", "-w", "remote", "-W", "0", port=port) as (_, play, log):
        async with AsyncTcpClient("127.0.0.1", port) as client:
            await client.write_event(RunSatellite().event())
            await receive(client, "run-pipeline")
            await receive(client, "audio-chunk")
            await client.write_event(Detection(name="alexa").event())
            total = await send_audio_burst(client)
            await client.write_event(AudioStop().event())
            await client.write_event(Detection(name="alexa").event())
            assert await until(lambda: logged(log, "speaking -> listening", secs=0)), "remote wake missed the closed reply"
            await receive(client, "played", reject="error", timeout=40)
            assert not logged(log, "pipeline timeout", secs=0), "the watchdog cut the closed reply"
            assert os.path.getsize(play) == total, "the closed reply lost audio past the timeout"
    print("ok   -D: remote wake keeps a closed reply playing past 30 seconds")


async def paused_playback(secondary):
    with echo(*wyoming_args(duplex=False, secondary=secondary), "-w", "remote") as (_, play, _):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            await receive(client, "run-pipeline")
            await receive(client, "audio-chunk")
            await client.write_event(PauseSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")

            await reply(client)
            if not secondary:
                assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "announcement did not play"
                await client.write_event(PauseSatellite().event())   # already paused when the announcement began
            await client.write_event(AudioStop().event())
            if secondary:
                assert await mic_chunks_during(client, 0.3) == (0, False, 0), "the paused -Y stream stayed active"
                assert not os.path.exists(play), "the paused -Y stream reached the speaker"
            else:
                await receive(client, "played", reject="error")
                assert os.path.getsize(play) == 2 * (RATE // 5), "the paused speaker did not play the full clip"
    print(f"ok   {'-Y ignores audio' if secondary else 'Wyoming plays announcements'} while paused")


async def pause_standalone_reply(duplex):
    with echo(*wyoming_args(duplex, secondary=False), "-w", "remote" if duplex else "local") as (_, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            if duplex:
                await receive(client, "run-pipeline")
                await receive(client, "audio-chunk")

            rate = 16000
            pcm = b"\1\0" * (rate // 2)
            chunk = AudioChunk(rate=rate, width=2, channels=1, audio=pcm).event()
            await client.write_event(AudioStart(rate=rate, width=2, channels=1).event())
            await client.write_event(chunk)
            if duplex:
                await client.write_event(Detection(name="alexa").event())
                assert await until(lambda: logged(log, "state: speaking -> listening", secs=0)), "detection did not take effect"
                await receive(client, "audio-chunk")
            else:
                await client.write_event(AudioStop().event())
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "reply did not play"

            await client.write_event(PauseSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong", reject="played")
            if duplex:
                assert await mic_chunks_during(client, 0.2) == (0, False, 0), "capture continued while paused"
                await client.write_event(chunk)
                await client.write_event(AudioStop().event())

            await receive(client, "played", reject="error")
            assert os.path.getsize(play) == len(pcm) * (2 if duplex else 1), "pause truncated the reply"
            if duplex: assert logged(log, "state: listening -> speaking"), "pause did not restore the playback state"
            assert logged(log, "state: speaking -> idle"), "the completed reply kept the speaker state"
            assert await mic_chunks_during(client, 0.2) == (0, False, 0), "capture resumed after the reply while paused"
    when = "during duplex streaming" if duplex else "after audio-stop"
    print(f"ok   Wyoming: pause {when} stops capture and lets playback finish")


async def wyoming_resume_across_clips(secondary, port):
    with echo(*wyoming_args(duplex=True, secondary=secondary), "-W", "0", port=port) as (proc, play, log):
        async with contextlib.AsyncExitStack() as stack:
            if secondary:
                ha, _, _ = await stack.enter_async_context(esphome_voice(port=port))
                entities, _ = await ha.list_entities_services()
                mute = next(e for e in entities if e.object_id == "mute")
            client = await stack.enter_async_context(AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else port))
            played = 0

            async def read_until(kind, reject=()):
                nonlocal played
                async with asyncio.timeout(5):
                    while True:
                        event = await client.read_event()
                        assert event is not None and event.type not in reject
                        played += event.type == "played"
                        if event.type == kind: return

            async def ping(reject=()):
                await client.write_event(Event("ping"))
                await read_until("pong", reject)

            async def set_paused(paused):
                if secondary:
                    ha.switch_command(mute.key, paused)
                    await sync(ha)
                else:
                    await client.write_event((PauseSatellite() if paused else RunSatellite()).event())
                await ping()

            await client.write_event(RunSatellite().event())
            await ping()
            proc.send_signal(signal.SIGUSR2)
            await receive(client, "run-pipeline")
            await receive(client, "audio-chunk")

            start = AudioStart(rate=RATE, width=2, channels=1).event()
            pcm = b"\1\0" * RATE
            chunk = AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event()
            stop = AudioStop().event()
            await client.write_event(start)
            await client.write_event(chunk)
            await client.write_event(stop)
            await ping(reject=("played",))
            await set_paused(True)                     # the first clip is closed and still playing
            assert played == 0
            assert await mic_chunks_during(client, 0.12) == (0, False, 0)
            await client.write_event(start)
            await client.write_event(chunk)
            await client.write_event(stop)
            await read_until("played", reject=("audio-chunk",))   # first Q_STOP sees a closed clip queued behind it

            await client.write_event(start)
            await client.write_event(chunk)
            await set_paused(False)
            proc.send_signal(signal.SIGUSR1)  # a wake resumes the session, a button would end the reply
            async with asyncio.timeout(1):
                await read_until("audio-chunk", reject=("run-pipeline", "error"))
            await client.write_event(chunk)
            await client.write_event(stop)
            while played < 3:
                await read_until("played", reject=("run-pipeline", "error"))
            assert not logged(log, "barge-in", secs=0), "capture resume cut the open clip"
            assert os.path.getsize(play) == 4 * len(pcm), "pause or resume truncated a clip"
    mode = "-Y -D soft mute" if secondary else "standalone -D pause"
    print(f"ok   Wyoming: {mode} preserves capture resume across queued clips")


async def resume_duplex_reply(soft_mute):
    web = PORT + 2
    with echo("-P", "wyoming", "-D", "-w", "remote", "-W", str(web)) as (proc, play, _):
        if soft_mute:
            wait_port(web)
            page = Browser(web)
            assert page.login_with_button(proc), "could not open the settings page"
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            await receive(client, "run-pipeline")
            await receive(client, "audio-chunk")
            await reply(client)
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "reply did not play"

            if soft_mute: assert page.set(mute="on")["applied"] == 1
            else: await client.write_event(PauseSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            assert await mic_chunks_during(client, 0.2) == (0, False, 0), "capture remained active while muted"

            if soft_mute: assert page.set(mute="off")["applied"] == 1
            else: await client.write_event(RunSatellite().event())
            run = await asyncio.wait_for(receive(client, "run-pipeline", reject="played"), 1)
            assert run.data["start_stage"] == "wake", run.data
            await asyncio.wait_for(receive(client, "audio-chunk", reject="played"), 1)
            await client.write_event(AudioStop().event())
            await receive(client, "played", reject="error")
            assert os.path.getsize(play) == 2 * (RATE // 5), "the reply was cut short on resume"
    action = "soft unmute" if soft_mute else "run-satellite"
    print(f"ok   Wyoming: {action} resumes duplex capture before audio-stop")


async def mute_after_remote_detection(unmute):
    with echo("-Y", "127.0.0.1", "-D", "-w", "remote") as (_, play, log):
        async with esphome_voice() as (ha, _, _), AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            entities, _ = await ha.list_entities_services()
            mute = next(e for e in entities if e.object_id == "mute")
            await client.write_event(RunSatellite().event())
            await receive(client, "run-pipeline")
            await receive(client, "audio-chunk")
            await client.write_event(Detection(name="alexa").event())
            await reply(client)
            await client.write_event(Detection(name="alexa").event())
            assert await until(lambda: logged(log, "speaking -> listening", secs=0)), "remote wake missed the reply"

            ha.switch_command(mute.key, True)
            await sync(ha)
            await mic_chunks_during(client, 0.2)             # consume audio already in flight
            assert not (await mic_chunks_during(client, 0.2))[0], "capture continued while muted"
            assert logged(log, "listening -> speaking", secs=0), "mute did not restore the playback state"

            pcm = b"\1\0" * (RATE // 2)
            await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event())
            if unmute:
                ha.switch_command(mute.key, False)
                await sync(ha)
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
            await client.write_event(AudioStop().event())
            await receive(client, "played", reject="error")
            assert os.path.getsize(play) == 2 * (RATE // 5) + len(pcm), "muting truncated the reply"
            assert logged(log, "speaking -> idle"), "the completed reply kept the speaker state"
    ending = "unmuting" if unmute else "staying muted"
    print(f"ok   -Y -D: mute after remote detection preserves the reply through audio-stop ({ending})")


async def reply_error(remote, secondary=False):
    with echo(*wyoming_args(duplex=True, secondary=secondary), "-w", "remote" if remote else "local") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT if secondary else PORT) as client:
            await client.write_event(RunSatellite().event())
            if not remote:
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                proc.send_signal(signal.SIGUSR1)
            await receive(client, "run-pipeline")
            await reply(client)
            if not remote:
                # Exercise a cut after audio-stop, while the speaker still holds audio.
                pcm = b"\1\0" * (2 * RATE)
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event())
                await client.write_event(AudioStop().event())
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
            if not remote:
                # Cut a reply with the button, then cancel its follow-up. A later reply still owns its own errors.
                proc.send_signal(signal.SIGUSR2)
                assert logged(log, "barge-in")
                await receive(client, "played")
                await receive(client, "run-pipeline")
                proc.send_signal(signal.SIGHUP)
                assert logged(log, "stop: pipeline dropped")
                before = os.path.getsize(play)
                await reply(client)
                assert await until(lambda: os.path.getsize(play) > before)
            await client.write_event(Detection(name="alexa").event())
            if not remote:
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                assert not logged(log, "state: speaking -> listening", secs=0), "local detection interrupted playback"
            after = os.path.getsize(log)
            await client.write_event(Event("error", {"code": "talk-session-failed"}))

            if not remote:
                assert logged(log, "state: speaking -> idle", after=after)
                proc.send_signal(signal.SIGUSR2)
            await receive(client, "run-pipeline")
            before = os.path.getsize(play)
            await reply(client)
            assert await until(lambda: os.path.getsize(play) > before), "the failed reply kept the speaker"
            assert not (await mic_chunks_during(client, 0.1))[1], "the failed reply reported successful playback"
            await client.write_event(AudioStop().event())
            await receive(client, "played")
    print(f"ok   Wyoming reply recovers from an error without audio-stop ({'remote detection' if remote else 'speaking'})")


async def pause_reply():
    with echo("-Y", "127.0.0.1", "-D", "-w", "remote") as (_, play, _):
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            await client.write_event(RunSatellite().event())
            await receive(client, "run-pipeline")
            await reply(client)
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)

            before = os.path.getsize(play)
            await client.write_event(PauseSatellite().event())
            await client.write_event(RunSatellite().event())
            await reply(client)                          # send before the discarded reply finishes on the speaker
            await client.write_event(AudioStop().event())
            await receive(client, "run-pipeline", reject="played")
            await receive(client, "played", reject="error")
            assert os.path.getsize(play) > before, "the paused reply kept the speaker"
    print("ok   -Y: immediate run-satellite waits for paused playback to close")


async def pause_queued_audio(consecutive):
    with echo("-Y", "127.0.0.1") as (proc, play, log):
        async with esphome_voice() as (_, starts, _):
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                rate = 16000
                pcm = b"\1\0" * (rate * (3 if consecutive else 12))
                start = AudioStart(rate=rate, width=2, channels=1).event()
                chunk = AudioChunk(rate=rate, width=2, channels=1, audio=pcm).event()

                started = time.monotonic()
                for _ in range(2 if consecutive else 1):
                    await client.write_event(start)
                    await client.write_event(chunk)
                    if consecutive: await client.write_event(AudioStop().event())
                await client.write_event(PauseSatellite().event())
                await client.write_event(Event("ping"))
                assert await until(lambda: logged(log, "voice: esphome", secs=0), timeout=0.9), \
                    "queued audio delayed voice handback"
                elapsed = time.monotonic() - started
                assert elapsed < 0.9, f"queued audio delayed voice handback by {elapsed:.2f}s"
                await receive(client, "pong", reject="played")
                assert not (await mic_chunks_during(client, 0.1))[1], "discarded audio returned played"
                written = os.path.getsize(play) if os.path.exists(play) else 0
                assert written < len(pcm), "a discarded clip played in full"
                proc.send_signal(signal.SIGUSR1)
                assert await asyncio.wait_for(starts.get(), 5) == 1, "ESPHome did not get the next wake word"
    audio = "two queued three-second clips" if consecutive else "one 384 KB chunk"
    print(f"ok   -Y: pause with {audio} returned voice in {elapsed:.2f}s")


async def listener_retry():
    with socket.socket() as occupied:
        occupied.bind(("127.0.0.1", WYOMING_PORT))
        occupied.listen()
        with echo("-Y", "127.0.0.1", wait_secondary=False) as (_, _, log):
            async with esphome_voice() as (ha, _, _):
                assert (await ha.device_info()).name == "test-dot"
                assert logged(log, "cannot listen yet, trying every second")
                occupied.close()
                wait_port(WYOMING_PORT, secs=5)
                async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                    await client.write_event(Event("ping"))
                    await receive(client, "pong")
    print("ok   -Y: primary service starts while 16700 is busy and Wyoming retries")


@contextlib.contextmanager
def media_server(handler=Handler):
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
        thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05})
        thread.start()
        try:
            yield f"http://127.0.0.1:{server.server_port}"
        finally:
            server.shutdown()
            thread.join()


@contextlib.contextmanager
def gated_reply_headers(pem=None, closed=None, status=200):
    requested, release, delivered = threading.Event(), threading.Event(), threading.Event()

    class GatedReply(Handler):
        def do_GET(self):
            if self.path != "/gated.wav": return super().do_GET()
            body = wav_bytes(48000, 1) if status == 200 else b""
            self.send_response(status)
            self.send_header("Content-Length", str(len(body)))
            self.flush_headers()
            requested.set()
            try:
                if closed is not None:
                    self.connection.settimeout(0.1)
                    while not release.is_set():
                        try:
                            if not self.connection.recv(1):
                                closed.set()
                                return
                        except TimeoutError:
                            continue
                        except OSError:
                            closed.set()
                            return
                # Keep the header read alive through the pipeline watchdog without releasing the body.
                while not release.wait(0.25): self.wfile.write(b"X-Wait: 1\r\n")
                self.wfile.write(b"\r\n" + body)
            except OSError:
                pass
            finally:
                delivered.set()

    with contextlib.ExitStack() as stack:
        if pem:
            server = stack.enter_context(https_server(0, pem, handler=GatedReply))
            stack.callback(server.shutdown)
            base = f"https://127.0.0.1:{server.server_port}"
        else:
            base = stack.enter_context(media_server(GatedReply))
        try:
            yield base, requested, release, delivered
        finally:
            release.set()


async def esphome_reply_from_retired_subscriber(mode, port):
    with echo("-P", "esphome", port=port) as (proc, play, log), gated_reply_headers() as gate:
        base, requested, release, delivered = gate
        disconnected = asyncio.Queue()
        ack = asyncio.Event()

        async def respond_start(_flags):
            if mode == "ack timeout": await ack.wait()
            return 0

        async with esphome_voice(respond_start=respond_start, port=port, disconnected=disconnected) as (ha, starts, _):
            try:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/gated.wav"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the earlier request"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                assert await until(requested.is_set), "the old subscriber's reply never reached HTTP"
                if mode == "disconnect":
                    await ha.disconnect()
                elif mode == "unsubscribe":
                    ha._get_connection().send_message(SubscribeVoiceAssistantRequest(subscribe=False))
                    await sync(ha)
                else:
                    await asyncio.sleep(5.3)
                    await sync(ha)
                    proc.send_signal(signal.SIGUSR2)
                    assert await until(lambda: logged(log, "thinking -> idle", secs=0))
                    proc.send_signal(signal.SIGUSR2)
                    await expect_voice_reset(disconnected, log, "start acknowledgement timed out", timeout=2)

                async with esphome_voice(port=port) as (fresh, new_starts, audio):
                    proc.send_signal(signal.SIGUSR2)
                    assert await asyncio.wait_for(new_starts.get(), 3) == 1
                    assert await until(lambda: len(audio) > 25600)
                    after = os.path.getsize(log)
                    release.set()
                    assert await until(delivered.is_set)
                    await asyncio.sleep(0.2)
                    before = len(audio)
                    assert await until(lambda: len(audio) > before), "the retired subscriber's reply stopped the new microphone"
                    assert not os.path.exists(play) and not logged(log, "-> speaking", secs=0, after=after)
                    await finish_button(fresh, new_starts, log)
            finally:
                ack.set()
    print(f"ok   ESPHome: a delayed reply from the old subscriber cannot play after {mode}")


async def esphome_reply_fetch_timeout(port):
    with echo("-P", "esphome", port=port) as (proc, play, log), gated_reply_headers() as gate:
        base, requested, release, delivered = gate
        async with esphome_voice(port=port) as (ha, starts, _):
            finished = asyncio.Queue()
            remove = ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            try:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/gated.wav"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "a stalled reply"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                assert await until(requested.is_set)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert not (await asyncio.wait_for(finished.get(), 34)).success, "the abandoned fetch did not report failure"
                assert logged(log, "pipeline timeout", secs=0) and not release.is_set()
                assert not os.path.exists(play)
                result = await ha.send_voice_assistant_announcement_await_response(base + "/reply.wav", 5)
                assert result.success and os.path.getsize(play) == 48000, "the timed-out reply kept the speaker occupied"
                assert (await asyncio.wait_for(finished.get(), 1)).success
                release.set()
                assert await until(delivered.is_set)
                await sync(ha)
                assert finished.empty() and starts.empty(), "the older reply finished twice or opened the microphone"
            finally:
                remove()
    print("ok   ESPHome: the watchdog finishes a stalled Assist reply after RUN_END and frees announcements")


async def esphome_unsubscribe_preserves_announcement():
    with echo("-P", "esphome") as (proc, play, log), gated_reply_headers() as gate:
        base, requested, release, _ = gate
        async with esphome_voice() as (ha, starts, _):
            other = APIClient("127.0.0.1", PORT, None)
            await other.connect(login=True)
            try:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/old.wav"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the earlier request"})
                await sync(ha)
                async with asyncio.TaskGroup() as tasks:
                    result = tasks.create_task(other.send_voice_assistant_announcement_await_response(base + "/gated.wav", 5))
                    try:
                        assert await until(requested.is_set)
                        ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                        assert await until(lambda: logged(log, "media: busy, dropped " + base + "/old.wav", secs=0))
                        ha._get_connection().send_message(SubscribeVoiceAssistantRequest(subscribe=False))
                        await sync(ha)
                    finally:
                        release.set()
                assert result.result().success and os.path.getsize(play) == 96000
            finally:
                await other.disconnect()
    print("ok   ESPHome: voice unsubscribe preserves another client's standalone announcement")


async def esphome_announcement_follow_up_lifetime(disconnect):
    with echo("-P", "esphome") as (_, play, log), gated_reply_headers() as gate:
        base, requested, release, _ = gate
        async with contextlib.AsyncExitStack() as stack:
            ha, starts, audio = await stack.enter_async_context(esphome_voice())
            finished = asyncio.Queue()
            ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            ha._get_connection().send_message(VoiceAssistantAnnounceRequest(
                media_id=base + "/gated.wav", start_conversation=True))
            assert await until(requested.is_set), "the announcement did not reach the HTTP server"
            if disconnect:
                after = os.path.getsize(log)
                await ha.disconnect()
                assert await until(lambda: logged(log, "client disconnected", secs=0, after=after))
                ha, starts, audio = await stack.enter_async_context(esphome_voice())
            else:
                entities, _ = await ha.list_entities_services()
                mute = next(e for e in entities if e.object_id == "mute")
                ha.switch_command(mute.key, True)
                assert await until(lambda: logged(log, "soft mute: 1", secs=0))
                ha.switch_command(mute.key, False)
                assert await until(lambda: logged(log, "soft mute: 0", secs=0))
            release.set()
            assert await until(lambda: logged(log, "speaking -> idle", secs=0))
            assert os.path.getsize(play) == 96000, "the announcement did not finish playing"
            if not disconnect: assert (await asyncio.wait_for(finished.get(), 1)).success
            await sync(ha)
            await asyncio.sleep(0.15)
            assert starts.empty() and not audio, "the invalidated announcement opened the microphone"
    reason = "a subscriber replacement" if disconnect else "a mute cycle"
    print(f"ok   ESPHome: an announcement plays without opening follow-up after {reason} during its fetch")


async def esphome_speech_supersedes_unbegun_announcement():
    with echo("-P", "esphome") as (proc, play, log), gated_reply_headers() as gate:
        base, requested, release, delivered = gate
        stops = []
        async with esphome_voice(stops) as (ha, starts, audio):
            finished = asyncio.Queue()
            ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            ha._get_connection().send_message(VoiceAssistantAnnounceRequest(
                media_id=base + "/gated.wav", start_conversation=True))
            assert await until(requested.is_set), "the announcement did not reach the HTTP server"
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 2) == 1
            assert await until(lambda: len(audio) > 25600)
            assert not (await asyncio.wait_for(finished.get(), 1)).success, "the pending announcement was not retired"
            before = len(audio)
            release.set()
            assert await until(delivered.is_set)
            assert await until(lambda: len(audio) >= before + 6400), "the old announcement stopped the new microphone"
            assert not os.path.exists(play) and starts.empty() and not stops, "the old announcement reached the speaker or ended the turn"

            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the new request"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert (await asyncio.wait_for(finished.get(), 2)).success, "the new reply did not play"
            assert os.path.getsize(play) == 48000
            assert await until(lambda: logged(log, "speaking -> idle", secs=0))
            assert starts.empty(), "the replaced announcement opened a follow-up"
    print("ok   ESPHome: a speech turn replaces a pending announcement and plays its own reply")


async def esphome_button_during_announcement_headers(secure, port=PORT):
    with contextlib.ExitStack() as stack:
        ca = pem = None
        if secure: ca, pem, _ = tls_files(stack.enter_context(tempfile.TemporaryDirectory()))
        closed = threading.Event()
        base, requested, release, _ = stack.enter_context(gated_reply_headers(pem, closed))
        env = {"HASSMIC_CA_FILE": ca} if ca else None
        proc, play, log = stack.enter_context(echo("-P", "esphome", "-W", "0", port=port, extra_env=env))
        async with esphome_voice(port=port) as (ha, starts, audio):
            async with asyncio.TaskGroup() as tasks:
                announcement = tasks.create_task(ha.send_voice_assistant_announcement_await_response(
                    base + "/gated.wav", 5, preannounce_media_id=base + "/chime.wav"))
                try:
                    assert await until(lambda: requested.is_set() and os.path.exists(play) and os.path.getsize(play) > 0), \
                        "the chime did not start or the message did not reach the server"
                    async with asyncio.timeout(1):
                        proc.send_signal(signal.SIGUSR2)
                        assert await starts.get() == 1 and await until(lambda: len(audio) > 25600)
                        assert not (await announcement).success, "the cut announcement reported success"
                        assert await until(closed.is_set), "the connection stayed open after cancellation"
                    assert not release.is_set(), "the server released the message before the button turn started"
                    await finish_button(ha, starts, log)
                finally:
                    release.set()
    print(f"ok   ESPHome: a button cuts an announcement while {'HTTPS' if secure else 'HTTP'} message headers are held")


async def esphome_button_during_mdns(port=PORT):
    label = b"unanswered-announcement"
    url = f"http://{label.decode()}.local/message.wav"
    with echo("-P", "esphome", "-W", "0", port=port) as (proc, _, log), media_server() as base:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as mdns:
            mdns.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            mdns.bind(("", 5353))
            mdns.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                            socket.inet_aton("224.0.0.251") + socket.inet_aton("127.0.0.1"))
            mdns.setblocking(False)
            loop = asyncio.get_running_loop()
            async with esphome_voice(port=port) as (ha, starts, audio):
                async with asyncio.TaskGroup() as tasks:
                    announcement = tasks.create_task(ha.send_voice_assistant_announcement_await_response(
                        url, 5, preannounce_media_id=base + "/chime.wav"))
                    async with asyncio.timeout(2):
                        while label not in await loop.sock_recv(mdns, 4096): pass
                    assert logged(log, " -> speaking", secs=0), "the chime did not start before DNS"
                    async with asyncio.timeout(0.5):
                        proc.send_signal(signal.SIGUSR2)
                        assert await starts.get() == 1
                        assert await until(lambda: logged(log, "idle -> listening", secs=0))
                        assert not (await announcement).success
                    assert await until(lambda: len(audio) > 25600, timeout=1.5), "the button turn did not deliver live PCM"
                    await finish_button(ha, starts, log)
    print("ok   ESPHome: a button cuts an announcement while its .local lookup is unanswered")


async def esphome_failed_pending_reply():
    with echo("-P", "esphome") as (proc, play, log), gated_reply_headers() as gate:
        base, requested, release, delivered = gate
        async with esphome_voice() as (ha, starts, audio):
            finished = asyncio.Queue()
            ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/gated.wav"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the failed request"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
            assert await until(requested.is_set)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "tts-failed"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert not (await asyncio.wait_for(finished.get(), 1)).success
            assert await until(lambda: logged(log, "thinking -> idle", secs=0))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            release.set()
            assert await until(delivered.is_set)
            await asyncio.sleep(0.2)
            before = len(audio)
            assert await until(lambda: len(audio) > before), "the failed reply stopped the next request's microphone"
            assert not os.path.exists(play) and finished.empty(), "the failed reply played after its run ended"
            await finish_button(ha, starts, log)
    print("ok   ESPHome: an error retires a pending reply before the same subscriber starts another request")


@contextlib.contextmanager
def downloaded_reply():
    downloaded = threading.Event()
    wav = wav_bytes(48000, 2)

    class DownloadedReply(Handler):
        def do_GET(self):
            if self.path != "/downloaded.wav": return super().do_GET()
            self.send_response(200)
            self.send_header("Content-Length", str(len(wav)))
            self.end_headers()
            self.wfile.write(wav)
            self.connection.settimeout(4)
            if not self.rfile.read(1): downloaded.set()

    with media_server(DownloadedReply) as base:
        yield base, downloaded


@contextlib.contextmanager
def held_speaker(play):
    os.mkfifo(play)
    fd = os.open(play, os.O_RDONLY | os.O_NONBLOCK)
    try:
        capacity = fcntl.fcntl(fd, fcntl.F_SETPIPE_SZ, 4096)
        yield fd, lambda: int.from_bytes(fcntl.ioctl(fd, termios.FIONREAD, bytes(4)), sys.byteorder) == capacity
    finally:
        os.close(fd)


def speaker_drained(fd):
    try: return not os.read(fd, 4096)
    except BlockingIOError: return False


def drain_speaker(fd, played):
    try:
        while chunk := os.read(fd, 4096): played.extend(chunk)
    except BlockingIOError:
        pass


async def esphome_barge_in_drains_playing_turn(button, port):
    with echo("-P", "esphome", "-W", "0", port=port) as (proc, play, log), \
            downloaded_reply() as (base, downloaded), held_speaker(play) as (speaker, full):
        stops = []
        async with esphome_voice(stops, port=port) as (ha, starts, audio):
            finished = asyncio.Queue()
            connection = ha._get_connection()
            connection.add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 2) == 1
            reply_url = base + ("/stale.wav" if button else "/downloaded.wav")
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": reply_url})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the first request"})
            if button:
                connection.send_message(VoiceAssistantAnnounceRequest(media_id=base + "/downloaded.wav"))
            else:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
            assert await until(lambda: downloaded.is_set() and full())
            proc.send_signal(signal.SIGUSR2 if button else signal.SIGUSR1)
            assert await until(lambda: stops == [True], timeout=2), "barge-in did not abort the open Assist turn"

            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
            await sync(ha)
            assert starts.empty() and finished.empty()
            before = len(audio)
            played = bytearray()

            def replacement_queued():
                drain_speaker(speaker, played)
                return logged(log, "speaking -> idle", secs=0) and not finished.empty()

            assert await until(replacement_queued, timeout=2), "a late follow-up swallowed the barge-in"
            assert not finished.get_nowait().success
            assert len(played) < 192000, "barge-in did not cut the old playback"
            await sync(ha)
            assert starts.empty() and len(audio) == before, "the replacement escaped the aborted run's drain"
            assert not logged(log, "media: announce " + base + "/stale.wav", secs=0)

            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await asyncio.wait_for(starts.get(), 2) == 1
            assert await until(lambda: len(audio) > before + 25600)
            await finish_button(ha, starts, log)
            assert finished.empty() and stops.count(True) == 1
    print(f"ok   ESPHome: {'button' if button else 'local wake'} barge-in during playback drains the old Assist turn and ignores its late follow-up")


async def esphome_wake_during_reply_flush(outcome):
    with echo("-P", "esphome", "-w", "remote") as (_, play, log), downloaded_reply() as (base, downloaded):
        stops = []
        async with esphome_voice(stops) as (ha, starts, audio):
            finished = asyncio.Queue()
            ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            assert await asyncio.wait_for(starts.get(), 3) == 3
            old_url, new_url = base + "/downloaded.wav", base + "/reply.wav"
            with held_speaker(play) as (speaker, full):
                if outcome == "announcement follow-up":
                    ha._get_connection().send_message(VoiceAssistantAnnounceRequest(media_id=old_url, start_conversation=True))
                    assert await until(full), "the announcement did not open the speaker"
                else:
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": old_url})
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 3) == 3, "no remote wake run opened beside playback"
                assert await until(lambda: downloaded.is_set() and full()), "the old audio did not fill the held speaker"

                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": new_url})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the new request"})
                if outcome == "reply":
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
                if outcome != "wake":
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert logged(log, "speaking -> listening", secs=0), "remote wake did not cut the old playback"
                assert finished.empty(), "a reply finished while the old speaker was held"
                assert starts.empty(), "a new run started before the old stop marker"

                played = bytearray()

                def played_replies():
                    drain_speaker(speaker, played)
                    return finished.qsize() == (2 if outcome == "reply" else 1)

                assert await until(played_replies, timeout=3), "the replies did not finish"
                assert not finished.get_nowait().success, "the cut playback reported success"
                if outcome == "reply":
                    assert finished.get_nowait().success, "the new reply did not play"
                    assert played.endswith(wav_bytes(48000, 0.5)[44:]), "the new reply lost audio"
                    assert await asyncio.wait_for(starts.get(), 1) == 3, "no wake listener beside the new reply"
                    assert await until(lambda: stops == [True]), "the follow-up did not cancel its passive listener"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                expected_flags = 3 if outcome == "wake" else 1
                flags = await asyncio.wait_for(starts.get(), 2)
                assert flags == expected_flags, f"the cut resumed with flags {flags}, expected {expected_flags}"
                assert finished.empty()
                before = len(audio)
                assert await until(lambda: len(audio) > before), "the new run did not capture audio"
    print(f"ok   ESPHome: a remote wake during held playback preserves the new turn's {outcome}")


async def esphome_announcement_requester_leaves(assist=False, port=PORT):
    with echo("-P", "esphome", "-W", "0", port=port) as (proc, play, log), downloaded_reply() as (base, downloaded):
        async with esphome_voice(port=port) as (ha, starts, audio):
            if assist:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 2) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "a question"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                await sync(ha)
            requester = APIClient("127.0.0.1", port, None)
            with held_speaker(play) as (speaker, full):
                await requester.connect(login=True)
                try:
                    requester._get_connection().send_message(VoiceAssistantAnnounceRequest(
                        media_id=base + "/downloaded.wav", start_conversation=True))
                    assert await until(lambda: downloaded.is_set() and full()), "the announcement did not download and fill the speaker"
                    await sync(requester)
                finally:
                    await requester.disconnect()
                assert await until(lambda: logged(log, "client disconnected (1 left)", secs=0))
                if assist:
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    await sync(ha)
                played = bytearray()

                def ended():
                    drain_speaker(speaker, played)
                    return logged(log, "speaking -> idle", secs=0)

                assert await until(ended, timeout=4), "the announcement did not finish"
                assert played == wav_bytes(48000, 2)[44:], "disconnect cut the standalone announcement"
                await sync(ha)
                if assist:
                    assert await asyncio.wait_for(starts.get(), 1) == 1, "the requester leaving cancelled Assist's follow-up"
                else:
                    assert starts.empty() and not audio, "the requester left but its announcement opened the subscriber's microphone"
    print(f"ok   ESPHome: requester disconnect {'preserves the Assist follow-up' if assist else 'withdraws the announcement follow-up'}")


async def esphome_retired_downloaded_reply():
    with echo("-P", "esphome") as (proc, play, log), downloaded_reply() as (base, downloaded):
        async with esphome_voice() as (ha, starts, _):
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/downloaded.wav"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the old request"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await until(lambda: downloaded.is_set() and os.path.exists(play) and os.path.getsize(play) >= 16384)
        async with esphome_voice() as (fresh, starts, _):
            states = []
            fresh.subscribe_states(states.append)
            assert await until(lambda: any(isinstance(s, MediaPlayerEntityState) and s.state == MediaPlayerState.IDLE
                                           for s in states), timeout=1), "the fully decoded reply kept the speaker busy"
            before = os.path.getsize(play)
            assert before < 96000, "the retired subscriber's decoded reply continued on the speaker"
            finished = asyncio.Queue()
            fresh._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav"})
            fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the fresh request"})
            fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
            fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert (await asyncio.wait_for(finished.get(), 3)).success
            assert os.path.getsize(play) == before + 48000
            assert not logged(log, "media: busy, dropped " + base + "/reply.wav", secs=0)
    print("ok   ESPHome: disconnect flushes a fully downloaded reply and frees the speaker for the next answer")


async def esphome_reply_waits_for_retired_playback():
    with echo("-P", "esphome") as (proc, play, log), downloaded_reply() as (base, downloaded):
        os.mkfifo(play)
        speaker = os.open(play, os.O_RDONLY | os.O_NONBLOCK)
        try:
            capacity = fcntl.fcntl(speaker, fcntl.F_SETPIPE_SZ, 4096)
            async with esphome_voice() as (ha, starts, _):
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/downloaded.wav"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await until(lambda: downloaded.is_set() and
                                   int.from_bytes(fcntl.ioctl(speaker, termios.FIONREAD, bytes(4)), sys.byteorder) == capacity)
            assert await until(lambda: logged(log, "speaking -> idle", secs=0))

            async with esphome_voice() as (fresh, starts, _):
                finished = asyncio.Queue()
                fresh._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                url = base + "/reply.wav"
                fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": url})
                fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "the fresh request"})
                fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(fresh)
                assert finished.empty(), "the fresh reply was rejected while the old audio was draining"
                assert not logged(log, "media: announce " + url, secs=0), "the fresh reply started before the old flush cleared"

                played = bytearray()

                def drain_speaker():
                    try:
                        while chunk := os.read(speaker, 4096): played.extend(chunk)
                    except BlockingIOError:
                        pass
                    return not finished.empty()

                assert await until(drain_speaker, timeout=3), "the fresh reply never finished"
                assert finished.get_nowait().success
                assert played.endswith(wav_bytes(48000, 0.5)[44:]), "the fresh reply lost audio"
                assert len(played) < 96000, "the old reply continued playing after disconnect"
        finally:
            os.close(speaker)
    print("ok   ESPHome: a new subscriber's reply plays in full after the old playback flush clears")


async def dual_late_wake_at_announcement(port):
    with echo("-Y", "127.0.0.1", "-w", "remote", "-W", "0", port=port) as (_, play, log), \
            media_server() as base, held_speaker(play) as (speaker, full):
        stops = []
        async with esphome_voice(stops, port=port) as (ha, starts, audio), \
                AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            assert await asyncio.wait_for(starts.get(), 2) == 3
            assert await until(lambda: len(audio) > 0)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            async with asyncio.TaskGroup() as tasks:
                active = tasks.create_task(ha.send_voice_assistant_announcement_await_response(base + "/notice.wav", 4))
                assert await until(full), "the announcement did not reach the speaker"
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="run-pipeline")
                await sync(ha)
                before = len(audio)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
                await sync(ha)
                assert not logged(log, "speaking -> listening", secs=0), "STT_START reopened listening without capture"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
                await sync(ha)
                assert stops == [True], "the delayed wake did not abort the orphaned run"
                assert not logged(log, "speaking -> listening", secs=0), "the late wake opened a turn with no microphone"
                assert len(audio) == before and not logged(log, "voice: wyoming", secs=0)

                pcm = bytearray()

                def handed_over():
                    drain_speaker(speaker, pcm)
                    return logged(log, "voice: wyoming", secs=0)

                assert await until(handed_over, timeout=2), "the late wake kept Wyoming waiting"
                assert (await active).success and len(pcm) == 48000
            assert (await receive(client, "run-pipeline", timeout=1)).data["start_stage"] == "wake"
            assert starts.empty()
    print("ok   -Y: late ESPHome wake and STT events during an announcement leave capture closed and release Wyoming")


async def esphome_wake_during_wav_header(secondary, port):
    sent, closed = threading.Event(), threading.Event()
    header = wav_bytes(22050, 0)
    assert len(header) == 44 and struct.unpack_from("<I", header, 4)[0] == 36
    prefix = header + (b"\x01" if secondary else b"")  # in dual mode even the first byte of a sample has arrived

    class HeldWav(Handler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Length", str(len(header) + 22050))
            self.end_headers()
            try:
                self.wfile.write(prefix)
                self.wfile.flush()
                sent.set()
                self.connection.settimeout(4)
                if not self.rfile.read(1): closed.set()
            except OSError:
                pass

    args = ("-Y", "127.0.0.1") if secondary else ("-P", "esphome")
    with echo(*args, "-w", "remote", "-W", "0", port=port) as (_, play, log), media_server(HeldWav) as base:
        stops = []
        async with contextlib.AsyncExitStack() as stack:
            ha, starts, audio = await stack.enter_async_context(esphome_voice(stops, port=port))
            client = await stack.enter_async_context(AsyncTcpClient("127.0.0.1", WYOMING_PORT)) if secondary else None
            assert await asyncio.wait_for(starts.get(), 2) == 3
            assert await until(lambda: len(audio) > 0)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            async with asyncio.TaskGroup() as tasks:
                announcement = tasks.create_task(ha.send_voice_assistant_announcement_await_response(base + "/held.wav", 3))
                assert await until(sent.is_set)
                before = len(audio)
                assert await until(lambda: len(audio) >= before + 3200 or logged(log, "idle -> speaking", secs=0), timeout=1)
                if client:
                    await client.write_event(RunSatellite().event())
                    await client.write_event(Event("ping"))
                    await receive(client, "pong", reject="run-pipeline")
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
                await sync(ha)
                assert logged(log, "idle -> listening", secs=0), "the WAV header blocked the wake word"
                assert not logged(log, "-> speaking", secs=0) and not os.path.exists(play)
                assert not (await announcement).success
                assert await until(closed.is_set, timeout=1), "the superseded WAV connection stayed open"
                before = len(audio)
                assert await until(lambda: len(audio) > before), "the Assist turn did not stream"
                assert starts.empty() and not stops and not logged(log, "voice: wyoming", secs=0)

            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "a new request"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            if client:
                assert (await receive(client, "run-pipeline", timeout=1)).data["start_stage"] == "wake"
            else:
                assert await asyncio.wait_for(starts.get(), 2) == 3
    detail = "-Y and a partial PCM frame" if secondary else "standalone ESPHome and a header alone"
    print(f"ok   ESPHome: remote wake supersedes a WAV waiting for PCM with {detail}")


async def dual_esphome_media():
    with echo("-Y", "127.0.0.1", "-D", "-y", "local") as (proc, play, log), media_server() as base:
        async with esphome_voice() as (ha, starts, _):
            entities, _ = await ha.list_entities_services()
            media = next(e for e in entities if isinstance(e, MediaPlayerInfo))
            announcement = asyncio.create_task(ha.send_voice_assistant_announcement_await_response(
                base + "/slow.wav?s=3", 15, "question", start_conversation=True))
            assert await until(
                lambda: logged(log, "media: announce " + base + "/slow.wav?s=3", secs=0)
            ), "the announcement was not reserved"

            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                assert not logged(log, "voice: wyoming", secs=0), "Wyoming took over a pending announcement"
                for resume in (False, True):
                    if resume:
                        await client.write_event(PauseSatellite().event())
                        await reply(client)  # paused clients remain inert
                        await client.write_event(AudioStop().event())
                        await client.write_event(Event("ping"))
                        assert (await asyncio.wait_for(client.read_event(), 1)).type == "pong"
                        await client.write_event(RunSatellite().event())
                    await reply(client)
                    assert (await receive(client, "error", reject="played", timeout=1)).data["code"] == "audio-queue-full"
                spools = set()
                while not announcement.done():
                    spools.update(spool_files(proc).values())
                    await asyncio.sleep(0.02)
                assert (await announcement).success, "the announcement was interrupted"
                assert not spools, "ESPHome used the playback spool"
                assert os.path.getsize(play) == 3 * 48000 * 2, "the announcement did not play in full"
                assert await asyncio.wait_for(starts.get(), 5) == 1, "the announcement lost its follow-up"

                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 5) == 1, "Wyoming took over a queued continue_conversation"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert logged(log, "voice: wyoming"), "Wyoming did not take voice after the last follow-up"
                # Delayed audio from the rejected clip must not play after handover.
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1\0" * 100).event())
                await client.write_event(AudioStop().event())
                await client.write_event(Event("ping"))
                assert (await asyncio.wait_for(client.read_event(), 1)).type == "pong"
                await reply(client)
                await client.write_event(AudioStop().event())
                await receive(client, "played", reject="error")
                assert os.path.getsize(play) == 3 * 48000 * 2 + 2 * (RATE // 5)

                announce = ha.send_voice_assistant_announcement_await_response
                before = os.path.getsize(play)
                assert not (await announce(base + "/question.wav", 2, start_conversation=True)).success
                assert (await announce(base + "/notice.wav", 2)).success
                assert os.path.getsize(play) == before + 48000
                states = []
                ha.subscribe_states(lambda state: states.append(state.state) if isinstance(state, MediaPlayerEntityState) else None)
                ha.media_player_command(media.key, media_url=base + "/music.wav")
                assert await until(lambda: MediaPlayerState.PLAYING in states and states[-1] == MediaPlayerState.IDLE)
                assert os.path.getsize(play) == before + 96000
                assert starts.empty()
                await client.write_event(Event("ping"))
                assert (await asyncio.wait_for(client.read_event(), 2)).type == "pong", "unexpected Wyoming playback or capture"

                proc.send_signal(signal.SIGUSR2)
                await expect_button_run(client, 0, False)
                before = os.path.getsize(play)
                result = await announce(base + "/blocked.wav", 2)
                assert not result.success, "ESPHome interrupted Wyoming capture"
                await client.write_event(Event("transcript", {"text": "test"}))
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                assert not (await announce(base + "/thinking.wav", 2)).success
                await reply(client)
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                ha.media_player_command(media.key, media_url=base + "/blocked-player.wav")
                await sync(ha)
                assert await until(lambda: logged(log, "media: busy, dropped " + base + "/blocked-player.wav", secs=0))
                await client.write_event(AudioStop().event())
                await receive(client, "played", reject="error")
                before += 2 * (RATE // 5)
                assert os.path.getsize(play) == before

                await client.write_event(PauseSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                result = await ha.send_voice_assistant_announcement_await_response(base + "/resumed.wav", 5, "resumed")
                assert result.success and os.path.getsize(play) > before, "announcements did not return after pause"
    print("ok   -Y: handover waits for Assist, then ESPHome can play announcements and media between Wyoming turns")


async def idle_wyoming_media_interruptions(port=PORT):
    with tempfile.TemporaryDirectory() as tmp, gated_reply_headers() as gate, echo(
            "-Y", "127.0.0.1", "-D", "-w", "remote", "-y", "local", "-W", "0", port=port,
            extra_env={"HASSMIC_FAKE_SOURCE": tmp + "/music"}) as (proc, play, log):
        base, requested, release, _ = gate
        music = Path(tmp) / "music"
        music.write_text("play\n")
        assert await until(lambda: logged(log, "fake source: plays", 0))
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            async with esphome_voice(port=port) as (ha, starts, audio):
                announce = ha.send_voice_assistant_announcement_await_response
                pending = asyncio.create_task(announce(base + "/gated.wav", 4))
                assert await until(requested.is_set)
                proc.send_signal(signal.SIGUSR1)
                assert (await receive(client, "run-pipeline")).data["wake_word_name"] == "Alexa"
                await receive(client, "audio-chunk")
                assert not (await pending).success
                release.set()
                await reply(client)
                await client.write_event(AudioStop().event())
                await receive(client, "played", reject="error")
                assert os.path.getsize(play) == 2 * (RATE // 5)

                # A cut belongs to ESPHome. A crossing Wyoming clip cannot share its queue or get a stray played.
                playing = asyncio.create_task(announce(base + "/cut.wav?s=3", 5))
                assert await until(lambda: os.path.getsize(play) > 2 * (RATE // 5))
                await reply(client)
                await receive(client, "error", reject="played")
                await client.write_event(AudioStop().event())
                proc.send_signal(signal.SIGUSR2)
                assert not (await playing).success
                await expect_button_run(client, 0, False)
                assert starts.empty() and not audio
                assert music.read_text().strip() == "play", "background music took the press"
                await reply(client)
                await client.write_event(AudioStop().event())
                await receive(client, "played", reject="error")

                mute = next(e.key for e in (await ha.list_entities_services())[0] if e.object_id == "mute")
                ha.switch_command(mute, True)
                await sync(ha)
                before = os.path.getsize(play)
                playing = asyncio.create_task(announce(base + "/muted.wav?s=3", 5))
                assert await until(lambda: os.path.getsize(play) > before)
                proc.send_signal(signal.SIGUSR2)
                assert not (await asyncio.wait_for(playing, 1)).success
                await client.write_event(Event("ping"))
                assert (await asyncio.wait_for(client.read_event(), 1)).type == "pong", "muted press started capture"
                ha.switch_command(mute, False)
                await sync(ha)

                before = os.path.getsize(play)
                playing = asyncio.create_task(announce(base + "/finish.wav", 3, preannounce_media_id=base + "/chime.wav"))
                assert await until(lambda: os.path.getsize(play) > before)
                await client.write_event(PauseSatellite().event())
                assert (await playing).success and os.path.getsize(play) == before + 96000
                assert await asyncio.wait_for(starts.get(), 2) == 3, "ESPHome remote wake did not resume"
                assert await until(lambda: len(audio) > 0)
    print("ok   -Y: local Wyoming interrupts ESPHome downloads and playback, pause restores Assist after playback")


async def esphome_announcement_routing():
    with echo("-Y", "127.0.0.1", "-D", "-y", "remote") as (_, play, log), media_server() as base:
        async with esphome_voice() as (ha, _, _), AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            dashboard = APIClient("127.0.0.1", PORT, None)
            await dashboard.connect(login=True)
            ha_finishes = []
            remove_callback = ha._get_connection().add_message_callback(ha_finishes.append, (VoiceAssistantAnnounceFinished,))
            try:
                await client.write_event(RunSatellite().event())
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
                result = await dashboard.send_voice_assistant_announcement_await_response(base + "/blocked.wav", 2)
                assert not result.success, "the dashboard interrupted remote wake capture"
                mute = next(e.key for e in (await ha.list_entities_services())[0] if e.object_id == "mute")
                ha.switch_command(mute, True)
                await sync(ha)
                result = await dashboard.send_voice_assistant_announcement_await_response(base + "/muted.wav", 2)
                assert not result.success, "a long announcement could block remote wake on unmute"
                ha.switch_command(mute, False)
                await sync(ha)
                assert (await receive(client, "run-pipeline", timeout=1)).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
                assert not ha_finishes, "the Wyoming rejection went to the voice subscriber"

                await client.write_event(PauseSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                async with asyncio.TaskGroup() as tasks:
                    active = tasks.create_task(ha.send_voice_assistant_announcement_await_response(base + "/active.wav?s=3", 6))
                    assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
                    result = await dashboard.send_voice_assistant_announcement_await_response(base + "/busy.wav", 2)
                    assert not result.success, "the dashboard interrupted the active announcement"
                    await sync(ha)
                    assert not ha_finishes and not active.done(), "the busy rejection completed the active announcement"
                assert active.result().success and os.path.getsize(play) == 3 * 48000 * 2

                before = os.path.getsize(play)
                for bad in ("x" * 9000, "x\0tail"):
                    refused = await dashboard.send_voice_assistant_announcement_await_response(base + "/" + bad, 3)
                    assert not refused.success
                result = await dashboard.send_voice_assistant_announcement_await_response(base + "/idle.wav", 3)
                assert result.success and os.path.getsize(play) - before == 48000
                await sync(ha)
                assert [reply.success for reply in ha_finishes] == [True], "the dashboard completion went to the voice subscriber"
            finally:
                remove_callback()
                await dashboard.disconnect()
    print("ok   ESPHome: busy, invalid and successful announcements go to their own requesters")


@contextlib.contextmanager
def pcm_fault_env(*, interrupt_read=False):
    with tempfile.TemporaryDirectory() as tmp:
        shim = os.path.join(tmp, "pcm_queue_fault.so")
        subprocess.run(["cc", "-shared", "-fPIC", os.path.join(ROOT, "tests", "pcm_queue_fault.c"),
                        "-o", shim, "-ldl"], check=True)
        env = {"LD_PRELOAD": shim}
        if interrupt_read: env["HASSMIC_TEST_PCM_EINTR"] = "1"
        yield env


async def esphome_announcement_feed_failures():
    with pcm_fault_env() as env:
        for extension in ("wav", "mp3"):
            with echo("-P", "esphome", extra_env=env) as (_, play, log), media_server() as base:
                async with esphome_voice() as (ha, starts, _):
                    result = await ha.send_voice_assistant_announcement_await_response(
                        base + "/failure." + extension, 5, start_conversation=True)
                    await sync(ha)
                    assert await until(lambda: logged(log, "test: failed PCM spool write", secs=0)), \
                        "the test did not fail the PCM queue write"
                    assert not result.success and starts.empty(), "failed PCM was reported as played or opened a follow-up"
                    assert not os.path.exists(play) or not os.path.getsize(play), "the failed announcement wrote PCM"

                    result = await ha.send_voice_assistant_announcement_await_response(base + "/retry.wav", 5)
                    assert result.success and os.path.getsize(play) == 48000, "the next announcement did not play"
            print(f"ok   ESPHome: a failed {extension.upper()} queue write prevents announcement success and follow-up")


async def esphome_announcement_playback_failure():
    with echo("-P", "esphome") as (_, play, log), media_server() as base:
        os.mkdir(play)                                   # the file-backed speaker cannot open a directory for writing
        async with esphome_voice() as (ha, starts, _):
            result = await ha.send_voice_assistant_announcement_await_response(
                base + "/failure.wav", 5, start_conversation=True)
            await sync(ha)
            assert logged(log, "play: open 48000 Hz x1 failed", secs=0)
            assert not result.success and starts.empty(), "speaker failure was reported as played or opened a follow-up"
            os.rmdir(play)
            result = await ha.send_voice_assistant_announcement_await_response(base + "/retry.wav", 5)
            assert result.success and os.path.getsize(play) == 48000, "the next announcement did not play"
    print("ok   ESPHome: a speaker-open failure prevents announcement success and follow-up")


async def esphome_wav_announcements():
    release = threading.Event()
    wav = wav_bytes(48000, 3)
    prefix_len = 44 + 9600                               # header and 100 ms of the declared 3 seconds

    class AnnouncementHandler(Handler):
        def do_GET(self):
            if self.path == "/empty.wav":
                body = wav_bytes(48000, 0)
            elif self.path in ("/stream-zero.wav", "/stream-sentinel.wav"):
                size = bytes(4) if self.path == "/stream-zero.wav" else b"\xff" * 4
                body = wav[:4] + size + wav[8:40] + size + wav[44:prefix_len]
            elif self.path.startswith("/stream.wav"):
                end = 44 + 47999 if "odd" in self.path else prefix_len
                body = wav[:40] + b"\xff" * 4 + wav[44:end]
            elif self.path in ("/truncated.wav", "/staged.wav"):
                body = wav[:prefix_len]
            else:
                return super().do_GET()
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            if "length" in self.path: self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body)
                if self.path == "/staged.wav" and release.wait(timeout=5):
                    self.wfile.write(wav[prefix_len:])
            except OSError:
                pass                                     # playback may close the fetch after stop

    with echo("-P", "esphome") as (proc, play, log), media_server(AnnouncementHandler) as base:
        async with esphome_voice() as (ha, starts, _):
            entities, _ = await ha.list_entities_services()
            media = next(e for e in entities if isinstance(e, MediaPlayerInfo))
            result = await ha.send_voice_assistant_announcement_await_response(
                base + "/spoken.wav", 5, preannounce_media_id=base + "/empty.wav")
            assert result.success and os.path.getsize(play) == 48000, "an empty chime skipped the spoken message"
            print("ok   ESPHome: an empty optional WAV chime leaves the spoken message intact")

            result = await ha.send_voice_assistant_announcement_await_response(
                base + "/truncated.wav", 5, start_conversation=True)
            await sync(ha)
            assert not result.success and starts.empty(), "a truncated WAV succeeded or opened its follow-up"
            print("ok   ESPHome: an incomplete fixed-length WAV fails without opening the microphone")

            for path in ("/stream.wav", "/stream-zero.wav", "/stream-sentinel.wav"):
                before = os.path.getsize(play)
                result = await ha.send_voice_assistant_announcement_await_response(base + path, 5)
                assert result.success and os.path.getsize(play) - before == 9600, "a streaming length marker truncated the WAV"
            print("ok   ESPHome: WAV placeholders, including zero RIFF and data sizes, stream through EOF")

            for length in (False, True):
                url = base + "/stream.wav?odd" + ("&length" if length else "")
                result = await ha.send_voice_assistant_announcement_await_response(url, 5, start_conversation=True)
                await sync(ha)
                assert not result.success and starts.empty(), "a partial WAV sample succeeded or opened its follow-up"
                print(f"ok   ESPHome: an incomplete streaming WAV sample fails {'with' if length else 'without'} Content-Length")

            for action in ("media stop", "the stop word", "the button"):
                before = os.path.getsize(play)
                async with asyncio.TaskGroup() as tasks:
                    stopped = tasks.create_task(ha.send_voice_assistant_announcement_await_response(
                        base + "/staged.wav", 6, start_conversation=True))
                    try:
                        assert await until(lambda: os.path.getsize(play) > before), "the staged announcement did not play"
                        if action == "media stop":
                            ha.media_player_command(media.key, command=MediaPlayerCommand.STOP)
                        else:
                            proc.send_signal(signal.SIGHUP if action == "the stop word" else signal.SIGUSR2)
                        # The server is still holding the remainder of the WAV when completion arrives.
                        result = await asyncio.wait_for(stopped, 1.5)
                    finally:
                        release.set()
                release.clear()
                assert not result.success, "interrupted playback reported success"
                if action == "the button":
                    assert await asyncio.wait_for(starts.get(), 1) == 1, "the cut did not start the button turn"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert starts.empty(), "interrupted playback opened its follow-up"
                print(f"ok   ESPHome: {action} ends playback promptly while the server is holding the stream")


async def esphome_mp3_read_failure():
    with open(os.path.join(ROOT, "testdata", "sine440_24k.mp3"), "rb") as f:
        mp3 = f.read()

    class ResetMp3(Handler):
        def do_GET(self):
            if self.path != "/reset.mp3": return super().do_GET()
            self.send_response(200)
            self.send_header("Content-Type", "audio/mpeg")
            self.end_headers()
            self.wfile.write(mp3[:len(mp3) // 2])
            self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            self.connection.close()                     # send RST before the server can send an EOF

    with echo("-P", "esphome") as (_, play, _), media_server(ResetMp3) as base:
        async with esphome_voice() as (ha, starts, _):
            result = await ha.send_voice_assistant_announcement_await_response(base + "/reset.mp3", 5, start_conversation=True)
            await sync(ha)
            assert not result.success and starts.empty(), "a reset MP3 fetch reported success or opened a follow-up"
            before = os.path.getsize(play) if os.path.exists(play) else 0
            result = await ha.send_voice_assistant_announcement_await_response(base + "/retry.wav", 5)
            assert result.success and os.path.getsize(play) - before == 48000, "the failed MP3 kept the speaker busy"
    print("ok   ESPHome: an MP3 connection reset fails without opening the microphone")


async def esphome_media_interrupted_reads():
    with pcm_fault_env(interrupt_read=True) as env:
        for extension, size in (("wav", 48000), ("mp3", 51840)):
            with echo("-P", "esphome", extra_env=env) as (_, play, log), media_server() as base:
                async with esphome_voice() as (ha, _, _):
                    result = await ha.send_voice_assistant_announcement_await_response(base + "/interrupted." + extension, 5)
                    assert await until(lambda: logged(log, "test: interrupted decoder read", secs=0)), "no read was interrupted"
                    assert result.success and os.path.getsize(play) == size, "the decoder lost audio after EINTR"
            print(f"ok   ESPHome: {extension.upper()} playback retries an interrupted read")


async def esphome_truncated_media():
    with open(os.path.join(ROOT, "testdata", "sine440_24k.mp3"), "rb") as f:
        mp3 = f.read()
    short_mp3 = mp3[:len(mp3) // 2]
    wav = wav_bytes(48000, 0.5)

    class TruncatedMedia(Handler):
        def do_GET(self):
            self.send_response(200)
            if self.path == "/unfinished-chunks.mp3":
                self.send_header("Transfer-Encoding", "chunked")
                self.end_headers()
                self.wfile.write(f"{len(short_mp3):x}\r\n".encode() + short_mp3 + b"\r\n")
                return                                 # no terminating chunk
            if self.path == "/conflicting.mp3":
                self.send_header("Content-Length", str(len(mp3) + 1))
            if self.path == "/stream.wav":
                body = wav[:40] + b"\xff" * 4 + wav[44:9644]
                self.send_header("Content-Length", str(len(wav)))
            else:
                body = short_mp3 if self.path == "/truncated.mp3" else mp3
                self.send_header("content-length", str(len(mp3)))
            self.end_headers()
            try: self.wfile.write(body)
            except OSError: pass                        # the decoder may reject the headers

    with contextlib.ExitStack() as stack:
        ca, pem, _ = tls_files(stack.enter_context(tempfile.TemporaryDirectory()))
        http = stack.enter_context(media_server(TruncatedMedia))
        secure = stack.enter_context(https_server(0, pem, handler=TruncatedMedia))
        stack.callback(secure.shutdown)
        https = f"https://127.0.0.1:{secure.server_port}"
        _, play, _ = stack.enter_context(echo("-P", "esphome", extra_env={"HASSMIC_CA_FILE": ca}))
        async with esphome_voice() as (ha, starts, _):
            for base, paths in ((http, ("/truncated.mp3", "/conflicting.mp3", "/stream.wav")),
                                (https, ("/truncated.mp3", "/unfinished-chunks.mp3"))):
                for path in paths:
                    result = await ha.send_voice_assistant_announcement_await_response(base + path, 5, start_conversation=True)
                    await sync(ha)
                    assert not result.success and starts.empty(), f"{base + path} reported success or opened a follow-up"
                before = os.path.getsize(play) if os.path.exists(play) else 0
                result = await ha.send_voice_assistant_announcement_await_response(base + "/full.mp3", 5)
                assert result.success and os.path.getsize(play) - before == 51840, "the intact MP3 did not play in full"
                print(f"ok   ESPHome: {base.split(':', 1)[0].upper()} rejects truncated media and still plays an intact MP3")


async def esphome_media_http_completion(port):
    wav = wav_bytes(48000, 0.125)
    closed, release = threading.Event(), threading.Event()

    class Media(Handler):
        def do_GET(self):
            if self.path == "/partial.wav":
                self.send_response(206)
                self.send_header("Content-Range", f"bytes 0-{len(wav) - 1}/{len(wav) * 2}")
                self.end_headers()
                try: self.wfile.write(wav)
                except OSError: pass
                return
            body = wav if self.path == "/trailer.wav" else b"fLaC" + bytes(8)
            self.send_response(200)
            self.send_header("Content-Length", str(len(body) + 10))
            self.end_headers()
            try:
                self.wfile.write(body)
                self.connection.settimeout(0.1)
                while not release.is_set():
                    try:
                        if not self.connection.recv(1):
                            closed.set()
                            return
                    except TimeoutError:
                        continue
            except OSError:
                closed.set()

    with contextlib.ExitStack() as stack:
        ca, pem, _ = tls_files(stack.enter_context(tempfile.TemporaryDirectory()))
        http = stack.enter_context(media_server(Media))
        secure = stack.enter_context(https_server(0, pem, handler=Media))
        stack.callback(secure.shutdown)
        _, play, _ = stack.enter_context(echo("-P", "esphome", "-W", "0", port=port, extra_env={"HASSMIC_CA_FILE": ca}))
        try:
            async with esphome_voice(port=port) as (ha, starts, _):
                for base in (http, f"https://127.0.0.1:{secure.server_port}"):
                    before = os.path.getsize(play) if os.path.exists(play) else 0
                    result = await ha.send_voice_assistant_announcement_await_response(base + "/partial.wav", 2, start_conversation=True)
                    await sync(ha)
                    assert not result.success and starts.empty(), "HTTP 206 accepted as a complete prompt"
                    assert (os.path.getsize(play) if os.path.exists(play) else 0) == before
                    print(f"ok   ESPHome: HTTP 206 over {base.split(':', 1)[0].upper()} plays nothing and opens no follow-up")
                    for path, success, size in (("/trailer.wav", True, len(wav) - 44), ("/unsupported.flac", False, 0)):
                        closed.clear()
                        result = await ha.send_voice_assistant_announcement_await_response(base + path, 2)
                        assert result.success == success
                        assert await until(closed.is_set, timeout=1), f"{path} left a connection open"
                        assert not release.is_set()
                        before += size
                        assert os.path.getsize(play) == before
                    print(f"ok   ESPHome: early decoder completion closes held {base.split(':', 1)[0].upper()} responses")
        finally:
            release.set()


async def esphome_wyoming_streaming_wav(port):
    header = wav_bytes(22050, 0)
    assert len(header) == 44 and struct.unpack_from("<I", header, 4)[0] == 36
    pcm = tone(22050, 0.5)
    assert len(pcm) == 22050
    info = b"INFOINAM" + struct.pack("<I", 4) + b"wav\0"
    trailer = b"LIST" + struct.pack("<I", len(info)) + info
    with_trailer = header[:4] + struct.pack("<I", 36 + len(trailer)) + header[8:] + trailer
    closed = threading.Event()
    fixtures = {
        "reply": header + pcm,
        "empty": header,
        "metadata": with_trailer,
        "odd": header + pcm[:-1],
        "short": header + pcm[:-2],
    }

    class StreamingWav(Handler):
        def do_GET(self):
            kind, wire = self.path[1:].removesuffix(".wav").split("-")
            body = fixtures[kind]
            chunked = wire == "chunked"
            self.send_response(200)
            if chunked: self.send_header("Transfer-Encoding", "chunked")
            else: self.send_header("Content-Length", str(len(body) + (2 if kind == "short" else 0)))
            self.end_headers()
            try:
                # With trailing metadata the server deliberately holds the advertised remainder open.
                for part in (body[:44], body[44:] if kind != "metadata" else b""):
                    if part: self.wfile.write(f"{len(part):x}\r\n".encode() + part + b"\r\n" if chunked else part)
                if kind == "metadata":
                    self.connection.settimeout(3)
                    if not self.rfile.read(1): closed.set()
                elif chunked and kind != "short":
                    self.wfile.write(b"0\r\n\r\n")
            except OSError:
                pass

    with echo("-P", "esphome", "-W", "0", port=port) as (proc, play, log), media_server(StreamingWav) as base:
        async with esphome_voice(port=port) as (ha, starts, _):
            for kind in ("empty", "metadata", "odd", "short"):
                for wire in ("length", "chunked"):
                    closed.clear()
                    result = await ha.send_voice_assistant_announcement_await_response(
                        f"{base}/{kind}-{wire}.wav", 3, start_conversation=True)
                    await sync(ha)
                    assert not result.success and starts.empty(), f"{kind} {wire} WAV succeeded or opened follow-up"
                    if kind in ("empty", "metadata"):
                        assert not os.path.exists(play) and not logged(log, "-> speaking", secs=0)
                    if kind == "metadata":
                        assert await until(closed.is_set, timeout=1), f"the held {wire} connection stayed open"
            print("ok   ESPHome: sized empty WAVs reject trailing metadata and close held transfers, and invalid streams fail")

            finished = asyncio.Queue()
            ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            for wire in ("length", "chunked"):
                before = os.path.getsize(play) if os.path.exists(play) else 0
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 2) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": f"{base}/reply-{wire}.wav"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "a follow-up question"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert (await asyncio.wait_for(finished.get(), 2)).success
                assert os.path.getsize(play) - before == len(pcm)
                assert await asyncio.wait_for(starts.get(), 2) == 1, "the streamed reply lost its follow-up"
                await finish_button(ha, starts, log)
            print("ok   ESPHome: Home Assistant's empty WAV header streams with either HTTP framing and opens follow-up")


async def esphome_streaming_mp3_frames(port=PORT):
    with open(os.path.join(ROOT, "testdata", "sine440_24k.mp3"), "rb") as f:
        mp3 = f.read()
    # LAME 64 kbps mono with CRC protection, 24 kHz. Info at byte 13 of the first frame.
    with open(os.path.join(ROOT, "testdata", "sine440_crc_24k.mp3"), "rb") as f:
        crc_mp3 = f.read()
    assert crc_mp3[1] & 1 == 0 and crc_mp3[13:17] == b"Info"
    # Reuse the silent Info frame and the original audio, with headers that count the metadata frame.
    frames, mpeg_bytes = struct.unpack_from(">II", mp3, 44 + 21)
    assert mpeg_bytes == len(mp3) - 44 == 192 + frames * 96
    xing = bytearray(mp3)
    xing[44 + 13:44 + 17] = b"Xing"
    struct.pack_into(">I", xing, 44 + 21, frames + 1)
    vbri_tag = struct.pack(">4sHHHIIHHHHH", b"VBRI", 1, 0, 100, mpeg_bytes, frames + 1, 1, 1, 2, frames + 1, mpeg_bytes)
    vbri_frame = (mp3[44:48] + bytes(32) + vbri_tag).ljust(192, b"\0")
    vbri = mp3[:44] + vbri_frame + mp3[44 + 192:]
    release = threading.Event()
    item = struct.pack("<II", 5, 0) + b"Title\0Echo!"
    ape_size = len(item) + 32
    ape_footer = b"APETAGEX" + struct.pack("<IIII8x", 2000, ape_size, 1, 0)
    ape_header = b"APETAGEX" + struct.pack("<IIII8x", 2000, ape_size, 1, 0xa0000000)
    ape_with_header = ape_header + item + b"APETAGEX" + struct.pack("<IIII8x", 2000, ape_size, 1, 0x80000000)
    id3_body = b"TIT2\0\0\0\x05\0\0\x03Echo"
    id3_fields = b"\x04\x00\x10\x00\x00\x00" + bytes([len(id3_body)])
    id3_appended = b"ID3" + id3_fields + id3_body + b"3DI" + id3_fields
    id3v1 = b"TAG" + bytes(125)
    large_item = struct.pack("<II", 40000, 0) + b"Lyrics\0" + b"x" * 40000
    large_ape_size = len(large_item) + 32
    large_ape_footer = b"APETAGEX" + struct.pack("<IIII8x", 2000, large_ape_size, 1, 0)
    large_ape_header = b"APETAGEX" + struct.pack("<IIII8x", 2000, large_ape_size, 1, 0xa0000000)
    large_headered_ape = large_ape_header + large_item + b"APETAGEX" + struct.pack("<IIII8x", 2000, large_ape_size, 1, 0x80000000)

    def synchsafe(size): return bytes((size >> shift) & 127 for shift in (21, 14, 7, 0))

    lyrics = b"\x03eng\0" + b"x" * 40000
    large_id3_body = b"USLT" + synchsafe(len(lyrics)) + b"\0\0" + lyrics
    large_id3_fields = b"\x04\x00\x10" + synchsafe(len(large_id3_body))
    large_id3 = b"ID3" + large_id3_fields + large_id3_body + b"3DI" + large_id3_fields
    short = bytearray(mp3[44:44 + 192 + 3 * 96])
    short[17:21] = bytes(4)              # Info flags: the four-frame clip advertises no original-file counts
    one_frame = short[192:192 + 96]

    def lyrics3v2(text):
        body = b"LYRICSBEGININD0000210LYR" + f"{len(text):05d}".encode() + text
        return body + f"{len(body):06d}".encode() + b"LYRICS200"

    lyrics = lyrics3v2(b"Test lyrics\r\n")
    large_lyrics = lyrics3v2(b"Test lyrics\r\n" * 3077)   # 40,001 bytes in the LYR field
    lyrics_v1 = b"LYRICSBEGINTest lyrics\r\nLYRICSEND"
    lyrics_fixtures = {
        "/lyrics-v2.mp3": (mp3 + lyrics + id3v1, 51840),
        "/large-lyrics-v2.mp3": (mp3 + large_lyrics + id3v1, 51840),
        "/short-large-lyrics-v2.mp3": (short + large_lyrics + id3v1, 4 * 1152),
        "/single-frame-large-lyrics-v2.mp3": (one_frame + large_lyrics + id3v1, 1152),
        "/lyrics-v1.mp3": (mp3 + lyrics_v1 + id3v1, 51840),
    }
    info_only = bytearray(mp3[44:44 + 192])
    struct.pack_into(">II", info_only, 21, 0, len(info_only))
    vbri_only = bytearray(vbri_frame)
    struct.pack_into(">II", vbri_only, 46, len(vbri_only), 1)
    metadata_only = {
        "/info-only.mp3": mp3[:44] + info_only,
        "/xing-only.mp3": info_only[:13] + b"Xing" + info_only[17:],
        "/vbri-only.mp3": vbri_only,
        "/info-no-flags.mp3": short[:192] + id3v1,
    }
    valid = {
        "/id3v1.mp3": (mp3 + id3v1, 51840),
        "/ape-footer.mp3": (mp3 + item + ape_footer, 51840),
        "/ape-id3v1.mp3": (mp3 + ape_with_header + id3v1, 51840),
        "/id3v24.mp3": (mp3 + id3_appended, 51840),
        "/ape-id3v24.mp3": (mp3 + item + ape_footer + id3_appended, 51840),
        "/large-ape-footer.mp3": (mp3 + large_item + large_ape_footer + id3_appended + id3v1, 51840),
        "/large-ape-header.mp3": (mp3 + large_headered_ape, 51840),
        "/large-id3v24.mp3": (mp3 + large_id3, 51840),
        "/short-tagged.mp3": (short + id3v1, 4 * 1152),
        "/short-large-ape-footer.mp3": (short + large_item + large_ape_footer, 4 * 1152),
        "/short-large-ape-header.mp3": (short + large_headered_ape, 4 * 1152),
        "/short-large-id3v24.mp3": (short + large_id3, 4 * 1152),
        "/crc.mp3": (crc_mp3, 24 * 1152),
        "/vbri.mp3": (vbri, 51840),
        "/xing-counts-header.mp3": (xing, 51840),
        "/single-audio-frame.mp3": (one_frame, 1152),
    }
    truncated = {
        "/partial-frame.mp3": mp3[:-20],
        "/partial-header.mp3": mp3[:-94],
        "/partial-id3.mp3": mp3[:24],
        "/partial-ape.mp3": mp3 + item[3:] + ape_footer,
        "/partial-id3v24.mp3": mp3 + id3_appended[:-4],
        "/missing-frames.mp3": mp3[:44 + 192 + 22 * 96],  # ID3v2, the Info frame and 22 of 44 audio frames
        "/crc-missing-frames.mp3": crc_mp3[:12 * 192],
        "/info-missing-last-frame.mp3": mp3[:-96],
        "/crc-missing-last-frame.mp3": crc_mp3[:-192],
        "/vbri-missing-last-frame.mp3": vbri[:-96],
        "/large-partial-ape-footer.mp3": mp3 + large_item[:-16] + large_ape_footer,
        "/large-partial-ape-header.mp3": mp3 + large_headered_ape[:-15],
        "/large-partial-id3v24.mp3": mp3 + large_id3[:-4],
        "/short-partial-ape.mp3": short + large_item[:-16] + large_ape_footer,
        "/short-partial-id3.mp3": short + large_id3[:-4],
        "/short-garbage.mp3": short + bytes(40000),
        "/lyrics-v2-short.mp3": mp3 + lyrics[:-1] + id3v1,
        "/lyrics-v2-wrong-size.mp3": mp3 + lyrics[:-15] + b"000011LYRICS200" + id3v1,
        "/lyrics-v2-invalid-size.mp3": mp3 + lyrics[:-15] + b"00001XLYRICS200" + id3v1,
        "/lyrics-v2-no-begin.mp3": mp3 + lyrics[11:] + id3v1,
        "/large-lyrics-v2-no-begin.mp3": mp3 + b"BROKENBEGIN" + large_lyrics[11:] + id3v1,
        "/lyrics-v1-short.mp3": mp3 + lyrics_v1[:-1] + id3v1,
        "/short-frame-before-lyrics.mp3": short[:-7] + lyrics + id3v1,
    }
    bodies = {path: body for path, (body, _) in (valid | lyrics_fixtures).items()} | truncated | metadata_only

    class Mp3(Handler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Type", "audio/mpeg")
            self.end_headers()
            try:
                if self.path == "/held.mp3":
                    self.wfile.write(mp3[:600])
                    self.wfile.flush()
                    if release.wait(timeout=5): self.wfile.write(mp3[600:])
                else:
                    self.wfile.write(bodies[self.path])
            except OSError:
                pass

    with echo("-P", "esphome", "-W", "0", port=port) as (_, play, log), media_server(Mp3) as base:
        async with esphome_voice(port=port) as (ha, starts, _):
            for path in metadata_only:
                result = await ha.send_voice_assistant_announcement_await_response(base + path, 3, start_conversation=True)
                await sync(ha)
                assert not result.success and starts.empty(), f"{path} succeeded or opened follow-up"
                assert not os.path.exists(play) and not logged(log, "-> speaking", secs=0), f"{path} started playback"
            print("ok   ESPHome: metadata-only Info, Xing and VBRI frames play no PCM and open no follow-up")

            for path in truncated:
                result = await ha.send_voice_assistant_announcement_await_response(base + path, 3, start_conversation=True)
                await sync(ha)
                assert not result.success and starts.empty(), f"{path} succeeded or opened follow-up"
            print("ok   ESPHome: missing MP3 frames and truncated frames or tags fail without follow-up")

            for path, (_, size) in valid.items():
                before = os.path.getsize(play) if os.path.exists(play) else 0
                result = await ha.send_voice_assistant_announcement_await_response(base + path, 3)
                played = os.path.getsize(play) - before if os.path.exists(play) else 0
                assert result.success and played == size, f"{path}: played {played} of {size} bytes, success={result.success}"
            print("ok   ESPHome: complete VBRI, Xing, CRC-protected and tagged MP3s preserve all audio")

            for path, (_, size) in lyrics_fixtures.items():
                before = os.path.getsize(play)
                result = await ha.send_voice_assistant_announcement_await_response(base + path, 3, start_conversation=True)
                assert result.success and os.path.getsize(play) - before == size, f"{path} lost audio or reported failure"
                assert await asyncio.wait_for(starts.get(), 2) == 1, f"{path} lost its follow-up"
                await finish_button(ha, starts, log)
            print("ok   ESPHome: MP3s with Lyrics3v1 and Lyrics3v2 trailers play in full, including short clips and large tags")

            before = os.path.getsize(play)
            async with asyncio.TaskGroup() as tasks:
                streaming = tasks.create_task(ha.send_voice_assistant_announcement_await_response(base + "/held.mp3", 5))
                try:
                    assert await until(lambda: os.path.getsize(play) > before, timeout=1.5), "MP3 playback waited for EOF"
                finally:
                    release.set()
            assert streaming.result().success and os.path.getsize(play) == before + 51840
            print("ok   ESPHome: streaming MP3 starts on complete frames before the server releases the rest")


async def esphome_voice_sender_scope():
    with echo("-P", "esphome") as (proc, play, log), media_server() as base:
        async with esphome_voice() as (ha, starts, audio):
            dashboard = APIClient("127.0.0.1", PORT, None)
            await dashboard.connect(login=True)
            try:
                proc.send_signal(signal.SIGUSR1)
                assert await asyncio.wait_for(starts.get(), 5) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                await sync(ha)
                dashboard.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
                await sync(dashboard)
                before = len(audio)
                assert await until(lambda: len(audio) > before), "the dashboard stopped microphone capture"

                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": base + "/reply.wav?s=3"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await until(lambda: logged(log, " -> speaking", secs=0)), "the subscribed client could not start a reply"
                pcm = b"\1\0" * 2048
                ha.send_voice_assistant_audio(pcm)
                dashboard.send_voice_assistant_audio(pcm * 2)
                await sync(ha)
                await sync(dashboard)
                assert await until(lambda: logged(log, "speaking -> idle", secs=0)), "the reply did not complete"
                assert os.path.getsize(play) == 3 * 48000 * 2 + len(pcm), "only the subscribed client's PCM should play"
            finally:
                await dashboard.disconnect()
    print("ok   ESPHome: only the voice subscriber can send pipeline events or audio")


async def dual_streamed_follow_up():
    with echo("-Y", "127.0.0.1") as (proc, play, log), media_server() as base:
        async with esphome_voice() as (ha, starts, audio):
            proc.send_signal(signal.SIGUSR1)
            assert await asyncio.wait_for(starts.get(), 5) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/stream.wav"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
            assert await until(lambda: logged(log, " -> speaking", secs=0)), "streamed reply did not begin"

            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                assert await until(lambda: logged(log, "state: speaking -> ", secs=0)), "streamed reply did not finish"
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                assert not logged(log, "voice: wyoming", secs=0), "Wyoming took voice before the streamed turn ended"
                assert os.path.getsize(play) == 48000, "the streamed reply did not play in full"

                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": base + "/stream.wav"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                before = len(audio)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 5) == 1, "the streamed turn lost its follow-up"
                assert await until(lambda: len(audio) > before), "the follow-up did not open the microphone"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert logged(log, "voice: wyoming"), "Wyoming did not take voice after the follow-up"
                assert os.path.getsize(play) == 48000, "TTS_END replayed the streamed reply"
    print("ok   -Y: a streamed reply keeps ESPHome voice through RUN_END and its follow-up")


async def failed_assist_reply(feed_failure):
    with (pcm_fault_env() if feed_failure else contextlib.nullcontext()) as env, \
            echo("-Y", "127.0.0.1", extra_env=env) as (proc, play, log), media_server() as base:
        if not feed_failure: os.mkdir(play)              # fail to open the file-backed speaker
        async with esphome_voice() as (ha, starts, _), AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            proc.send_signal(signal.SIGUSR1)
            assert await asyncio.wait_for(starts.get(), 5) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav"})
            await sync(ha)
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            assert not logged(log, "voice: wyoming", secs=0), "Wyoming did not defer for the Assist turn"

            follow_up = {"continue_conversation": "1"}
            if feed_failure:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, follow_up)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                assert await until(lambda: logged(log, "test: failed PCM spool write", secs=0))
                assert await until(lambda: logged(log, "speaking -> thinking", secs=0)), "a failed stream disarmed the turn's watchdog"
            else:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
                assert await until(lambda: logged(log, "speaking -> thinking", secs=0)), "playback did not complete before INTENT_END"
                assert logged(log, "play: open 48000 Hz x1 failed", secs=0)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, follow_up)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            await sync(ha)

            assert await until(lambda: logged(log, "voice: wyoming", secs=0) or not starts.empty(), timeout=1)
            assert starts.empty(), "failed Assist playback started a follow-up"
            assert logged(log, "voice: wyoming", secs=0), "failed Assist playback kept voice"
            assert not os.path.isfile(play) or not os.path.getsize(play), "the failed reply wrote PCM"
            proc.send_signal(signal.SIGUSR1)
            await receive(client, "run-pipeline")
    order = "a queue failure after INTENT_END" if feed_failure else "a speaker-open failure before INTENT_END"
    print(f"ok   -Y: {order} gives voice to Wyoming without an Assist follow-up")


async def early_stopped_assist_reply():
    requested, release = threading.Event(), threading.Event()

    class HeldHeaders(Handler):
        def do_GET(self):
            requested.set()
            if release.wait(timeout=5): super().do_GET()

    with echo("-P", "esphome") as (proc, play, _), media_server(HeldHeaders) as base:
        async with esphome_voice() as (ha, starts, _):
            entities, _ = await ha.list_entities_services()
            media = next(e for e in entities if isinstance(e, MediaPlayerInfo))
            follow_up = {"continue_conversation": "1"}
            try:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 5) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, follow_up)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                assert await until(requested.is_set), "Assist did not fetch its reply"
                ha.media_player_command(media.key, command=MediaPlayerCommand.STOP)
                await sync(ha)
                assert starts.empty(), "stopping the pending fetch opened an Assist follow-up"

                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, follow_up)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert starts.empty(), "a late INTENT_END opened an Assist follow-up after the stop"
                assert not os.path.exists(play), "the stopped fetch wrote to the speaker"
            finally:
                release.set()
    print("ok   ESPHome: stopping an Assist reply before its HTTP headers drops the follow-up")


async def busy_assist_reply():
    with echo("-P", "esphome") as (proc, play, log), media_server() as base:
        async with esphome_voice() as (ha, starts, _):
            dashboard = APIClient("127.0.0.1", PORT, None)
            await dashboard.connect(login=True)
            try:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 5) == 1
                url = base + "/reply.wav"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": url})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "question"})
                await sync(ha)

                async with asyncio.TaskGroup() as tasks:
                    active = tasks.create_task(dashboard.send_voice_assistant_announcement_await_response(base + "/active.wav?s=3", 5))
                    assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "the announcement did not play"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    assert await until(lambda: logged(log, "media: busy, dropped " + url, secs=0)), "Assist's reply was not rejected as busy"
                assert active.result().success and os.path.getsize(play) == 3 * 48000 * 2
                await sync(ha)
                assert starts.empty(), "the dropped reply opened a follow-up when the announcement ended"
            finally:
                await dashboard.disconnect()
    print("ok   ESPHome: a busy speaker drops the Assist reply and its follow-up")


async def esphome_independent_follow_ups(event, port):
    with echo("-P", "esphome", "-W", "0", port=port) as (proc, play, log), downloaded_reply() as (base, downloaded):
        async with esphome_voice(port=port) as (ha, starts, _):
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 2) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "a question"})
            await sync(ha)
            requester = APIClient("127.0.0.1", port, None)
            await requester.connect(login=True)
            try:
                with held_speaker(play) as (speaker, full):
                    async with asyncio.TaskGroup() as tasks:
                        active = tasks.create_task(requester.send_voice_assistant_announcement_await_response(
                            base + "/downloaded.wav", 6, start_conversation=True))
                        assert await until(lambda: downloaded.is_set() and full())
                        ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                        if event == "busy reply":
                            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                            assert await until(lambda: logged(log, "media: busy, dropped " + base + "/reply.wav", secs=0))
                        elif event == "Assist error":
                            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "tts-failed"})
                            assert await until(lambda: logged(log, "pipeline error", secs=0))
                        else:
                            entities, _ = await ha.list_entities_services()
                            media = next(e for e in entities if isinstance(e, MediaPlayerInfo))
                            ha.media_player_command(media.key, command=MediaPlayerCommand.STOP)
                        ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                        await sync(ha)
                        assert starts.empty(), "there was a follow-up before playback stopped"
                        played = bytearray()

                        def ended():
                            drain_speaker(speaker, played)
                            return active.done()

                        assert await until(ended, timeout=4)
                        assert active.result().success == (event != "media stop")
                        if event != "media stop": assert played == wav_bytes(48000, 2)[44:]
                        assert await asyncio.wait_for(starts.get(), 1) == 1, f"{event} cancelled the other follow-up"
            finally:
                await requester.disconnect()
    print(f"ok   ESPHome: {event} preserves the other follow-up")


async def esphome_play_media_during_thinking():
    with echo("-P", "esphome") as (proc, play, log), media_server() as base:
        async with esphome_voice() as (ha, starts, _):
            entities, _ = await ha.list_entities_services()
            media = next(e for e in entities if isinstance(e, MediaPlayerInfo))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 2) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "working on the request"})
            await sync(ha)
            ha.media_player_command(media.key, media_url=base + "/music.wav")
            assert await until(lambda: logged(log, "thinking -> speaking", secs=0), timeout=1), "open Assist turn silenced play_media"
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await until(lambda: logged(log, "speaking -> idle", secs=0), timeout=2)
            assert os.path.getsize(play) == 48000
    print("ok   ESPHome: play_media plays in full while an older Assist turn is thinking")


async def esphome_announcement_keeps_thinking(secondary, port):
    args = ("-Y", "127.0.0.1", "-w", "remote") if secondary else ("-P", "esphome")
    with echo(*args, "-W", "0", port=port) as (proc, play, log), media_server() as base:
        async with contextlib.AsyncExitStack() as stack:
            ha, starts, audio = await stack.enter_async_context(esphome_voice(port=port))
            if not secondary: proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 2) == (3 if secondary else 1)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav"})
            if secondary: ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "still thinking"})
            client = None
            if secondary:
                client = await stack.enter_async_context(AsyncTcpClient("127.0.0.1", WYOMING_PORT))
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
            else:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            await sync(ha)
            before = len(audio)
            result = await ha.send_voice_assistant_announcement_await_response(base + "/notice.wav", 3)
            assert result.success and os.path.getsize(play) == 48000
            await sync(ha)
            assert starts.empty() and len(audio) == before, "the announcement opened a new microphone stream"
            assert not logged(log, "voice: wyoming", secs=0), "Wyoming took voice before Assist answered"

            finished = asyncio.Queue()
            ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
            assert (await asyncio.wait_for(finished.get(), 2)).success, "the later Assist reply did not play"
            assert os.path.getsize(play) == 96000
            await sync(ha)
            assert starts.empty() and len(audio) == before, "the turn opened capture before RUN_END"
            assert not logged(log, "voice: wyoming", secs=0), "Wyoming took voice before RUN_END"
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            if client:
                await receive(client, "run-pipeline", timeout=2)
                assert logged(log, "voice: wyoming", secs=0)
            else:
                assert await asyncio.wait_for(starts.get(), 2) == 1, "the deferred follow-up did not open"
    outcome = "Wyoming handover" if secondary else "the follow-up microphone"
    print(f"ok   ESPHome: an independent announcement preserves Assist's reply and defers {outcome}")


async def esphome_late_announcement_404(secondary, port):
    args = ("-Y", "127.0.0.1") if secondary else ("-P", "esphome")
    with echo(*args, "-W", "0", port=port) as (proc, play, log), gated_reply_headers(status=404) as gate:
        base, requested, release, _ = gate
        async with contextlib.AsyncExitStack() as stack:
            ha, starts, _ = await stack.enter_async_context(esphome_voice(port=port))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 2) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "finished request"})
            if secondary:
                client = await stack.enter_async_context(AsyncTcpClient("127.0.0.1", WYOMING_PORT))
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
            else:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            await sync(ha)
            async with asyncio.TaskGroup() as tasks:
                active = tasks.create_task(ha.send_voice_assistant_announcement_await_response(base + "/gated.wav", 4))
                assert await until(requested.is_set)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert not logged(log, "thinking -> idle", secs=0) and starts.empty()
                release.set()
                assert not (await active).success and not os.path.exists(play)
            if secondary:
                assert await until(lambda: logged(log, "voice: wyoming", secs=0), timeout=1)
            else:
                assert await asyncio.wait_for(starts.get(), 1) == 1
    print(f"ok   ESPHome: a late announcement 404 immediately releases {'a waiting Wyoming peer' if secondary else 'the Assist follow-up'}")


async def esphome_deferred_announcement_follow_up(failure, port):
    with echo("-P", "esphome", "-W", "0", port=port) as (proc, play, log), media_server() as base:
        async with esphome_voice(port=port) as (ha, starts, audio):
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 2) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/missing.wav"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "a question"})
            await sync(ha)
            before = len(audio)
            result = await ha.send_voice_assistant_announcement_await_response(base + "/notice.wav", 3, start_conversation=True)
            assert result.success and os.path.getsize(play) == 48000
            assert await until(lambda: logged(log, "speaking -> thinking", secs=0))
            await sync(ha)
            assert starts.empty() and len(audio) == before, "the announcement follow-up was not deferred"

            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            if failure == "HTTP 404":
                finished = asyncio.Queue()
                ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                assert not (await asyncio.wait_for(finished.get(), 2)).success
            else:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": failure})
            await sync(ha)
            assert starts.empty(), "the follow-up started before the failed run ended"
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await asyncio.wait_for(starts.get(), 2) == 1, "the Assist failure lost the announcement follow-up"
            assert await until(lambda: len(audio) > before + 25600)
            await finish_button(ha, starts, log)
    print(f"ok   ESPHome: a completed announcement keeps its deferred follow-up after Assist's {failure}")


async def successful_final_tts(port, *, intent_first):
    # The streaming URL returns 404 until the final render. Hold the first response to exercise
    # continue_conversation on either side of that failure, independently of the HTTP thread.
    release = threading.Event()

    class Render(Handler):
        def do_GET(self):
            if release.wait(timeout=5): super().do_GET()

    with echo("-P", "esphome", "-W", "0", port=port) as (proc, play, _), media_server(Render) as base:
        async with esphome_voice(port=port) as (ha, starts, _):
            finished = asyncio.Queue()
            ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            url = {"url": base + f"/missing.wav?once&retry={port}"}
            send = ha.send_voice_assistant_event
            send(Ev.VOICE_ASSISTANT_RUN_START, url)
            send(Ev.VOICE_ASSISTANT_STT_END, {"text": "ask me"})
            send(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
            if intent_first:
                send(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                await sync(ha)
            release.set()
            assert not (await asyncio.wait_for(finished.get(), 3)).success
            if not intent_first:
                send(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            assert starts.empty()
            send(Ev.VOICE_ASSISTANT_TTS_END, url)
            send(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert (await asyncio.wait_for(finished.get(), 3)).success
            assert await asyncio.wait_for(starts.get(), 3) == 1
            assert os.path.getsize(play) == 48000 and starts.empty()
    print(f"ok   ESPHome: a successful final TTS fetch keeps the follow-up (intent first: {intent_first})")


async def early_tts_order(port, case):
    """Control the early HTTP result independently of TTS_END, RUN_END and the player's STOP."""
    requested, release = threading.Event(), threading.Event()
    calls, finished = [], []

    class Render(Handler):
        def do_GET(self):
            calls.append(self.path)
            if self.path == "/early.wav":
                requested.set()
                if not release.wait(5): return
                if case != "early success":
                    self.send_response(404)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
            super().do_GET()

    with echo("-W", "0", port=port) as (proc, play, log), media_server(Render) as base:
        async with esphome_voice(port=port) as (ha, starts, _):
            ha._get_connection().add_message_callback(lambda m: finished.append(m.success), (VoiceAssistantAnnounceFinished,))
            stop = case.startswith("stop")
            if stop:
                player = next(e for e in (await ha.list_entities_services())[0] if isinstance(e, MediaPlayerInfo))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            send = ha.send_voice_assistant_event
            send(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/early.wav"})
            send(Ev.VOICE_ASSISTANT_STT_END, {"text": "ask me"})
            send(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
            assert await until(requested.is_set)
            if stop:
                release.set()
                assert await until(lambda: finished == [False])
                if case == "stop before intent":
                    ha.media_player_command(player.key, command=MediaPlayerCommand.STOP)
                    await sync(ha)
            send(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            if case == "stop after intent":
                ha.media_player_command(player.key, command=MediaPlayerCommand.STOP)
                await sync(ha)
            send(Ev.VOICE_ASSISTANT_TTS_END, {"url": base + "/final.wav"})
            if case == "404 before run end":
                await sync(ha)
                release.set()
                assert await until(lambda: finished and not finished[0])
            send(Ev.VOICE_ASSISTANT_RUN_END, None)
            await sync(ha)
            release.set()
            if stop:
                assert await until(lambda: logged(log, "thinking -> idle", secs=0))
                await sync(ha)
                assert finished == [False] and starts.empty() and not os.path.exists(play)
                assert calls == ["/early.wav"]
                # STOP belongs to that turn. A new request can still play the same final URL.
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                send(Ev.VOICE_ASSISTANT_RUN_START, None)
                send(Ev.VOICE_ASSISTANT_TTS_END, {"url": base + "/final.wav"})
                send(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await until(lambda: finished == [False, True])
            else:
                assert await asyncio.wait_for(starts.get(), 3) == 1
            await sync(ha)
            early = case == "early success"
            assert calls == (["/early.wav"] if early else ["/early.wav", "/final.wav"]), calls
            assert finished == ([True] if early else [False, True]), finished
            assert starts.empty() and os.path.getsize(play) == 48000
    print(f"ok   ESPHome: early TTS and final URL ({case})")


async def remote_wake_during_tts_retry(port, action):
    """The passive run can outlive a broken stream while its replacement waits for HTTP."""
    truncate, closed = threading.Event(), threading.Event()
    stops, finished = [], []

    class Truncated(Handler):
        def do_GET(self):
            wav = wav_bytes(48000, 1)
            self.send_response(200)
            self.send_header("Content-Length", str(len(wav)))
            self.end_headers()
            self.wfile.write(wav[:24044])
            truncate.wait(5)

    with echo("-w", "remote", "-W", "0", port=port) as (proc, play, _), media_server(Truncated) as early, \
            gated_reply_headers(closed=closed) as (base, requested, release, _):
        async with esphome_voice(stops, port=port) as (ha, starts, audio):
            ha._get_connection().add_message_callback(lambda m: finished.append(m.success), (VoiceAssistantAnnounceFinished,))
            assert await asyncio.wait_for(starts.get(), 3) == 3
            send = ha.send_voice_assistant_event
            send(Ev.VOICE_ASSISTANT_RUN_START, {"url": early + "/early.wav"})
            send(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
            send(Ev.VOICE_ASSISTANT_STT_END, {"text": "first question"})
            send(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
            send(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            send(Ev.VOICE_ASSISTANT_TTS_END, {"url": base + "/gated.wav"})
            send(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await asyncio.wait_for(starts.get(), 3) == 3
            send(Ev.VOICE_ASSISTANT_RUN_START, None)
            await sync(ha)
            truncate.set()
            assert await until(requested.is_set)
            before = os.path.getsize(play)
            if action in ("button", "mute", "muted button"):
                if action == "button":
                    proc.send_signal(signal.SIGUSR2)
                else:
                    mute = next(e.key for e in (await ha.list_entities_services())[0] if e.object_id == "mute")
                    ha.switch_command(mute, True)
                assert await until(lambda: stops == [True])
            elif action == "listener error":
                send(Ev.VOICE_ASSISTANT_ERROR, {"code": "wake-word-timeout"})
            else:
                send(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                send(Ev.VOICE_ASSISTANT_STT_END, {"text": "second question"})
                if action == "answer":
                    send(Ev.VOICE_ASSISTANT_TTS_END, {"url": base + "/new.wav"})
                    assert await until(lambda: finished == [False, False, True])
            send(Ev.VOICE_ASSISTANT_RUN_END, None)
            await sync(ha)
            if action == "muted button":
                proc.send_signal(signal.SIGUSR2)
                assert await until(closed.is_set)
                assert await until(lambda: finished == [False, False])
                assert os.path.getsize(play) == before
            elif action in ("mute", "listener error"):
                audio.clear()
                release.set()
                assert await until(lambda: finished == [False, True])
                assert os.path.getsize(play) == before + 96000
                if action == "mute":
                    assert not audio
                else:
                    assert await asyncio.wait_for(starts.get(), 3) == 3
                    assert await until(lambda: stops == [True])
                    send(Ev.VOICE_ASSISTANT_RUN_END, None)
                    assert await asyncio.wait_for(starts.get(), 3) == 1
            else:
                assert await until(closed.is_set), "previous reply's final fetch remained live"
                assert await asyncio.wait_for(starts.get(), 3) == 3, "previous follow-up reopened ASR"
                assert finished == [False, False] + ([True] if action == "answer" else [])
                assert os.path.getsize(play) == before + (48000 if action == "answer" else 0)
            assert starts.empty()
    print(f"ok   ESPHome: remote wake listener during a pending final reply ({action})")


async def rejected_assist_url(port):
    with echo("-W", "0", port=port) as (proc, play, log):
        async with esphome_voice(port=port) as (ha, starts, audio):
            for bad in ("x" * 9000, "x\0tail"):
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                url = {"url": "http://127.0.0.1/" + bad}
                send = ha.send_voice_assistant_event
                send(Ev.VOICE_ASSISTANT_RUN_START, url)
                send(Ev.VOICE_ASSISTANT_STT_END, {"text": "ask me"})
                send(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                send(Ev.VOICE_ASSISTANT_TTS_END, url)
                send(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                audio.clear()
                await asyncio.sleep(.2)
                assert starts.empty() and not audio and not os.path.exists(play)
    print("ok   ESPHome: a refused reply address never opens a silent follow-up")


async def retry_during_playback_flush(port, interrupt=None, *, final_first=False):
    release, fetched = threading.Event(), threading.Event()

    class Truncated(Handler):
        def do_GET(self):
            if self.path == "/final.wav":
                fetched.set()
                return super().do_GET()
            wav = wav_bytes(48000, 1)
            self.send_response(200)
            self.send_header("Content-Length", str(len(wav)))
            self.end_headers()
            self.wfile.write(wav[:24044])
            release.wait(timeout=5)

    with echo("-W", "0", port=port) as (proc, play, log), media_server(Truncated) as base, held_speaker(play) as (fd, full):
        async with esphome_voice(port=port) as (ha, starts, _):
            finished = []
            ha._get_connection().add_message_callback(lambda m: finished.append(m.success), (VoiceAssistantAnnounceFinished,))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            send = ha.send_voice_assistant_event
            send(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/stream.wav"})
            send(Ev.VOICE_ASSISTANT_STT_END, {"text": "ask me"})
            send(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
            assert await until(full)
            if not final_first:
                release.set()
                assert await until(lambda: logged(log, "waiting for TTS_END", secs=0))
            if interrupt == "early stop":
                proc.send_signal(signal.SIGHUP)
                assert await until(lambda: logged(log, "stop: reply cut", secs=0))
            send(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            send(Ev.VOICE_ASSISTANT_TTS_END, {"url": base + "/final.wav"})
            send(Ev.VOICE_ASSISTANT_RUN_END, None)
            await sync(ha)
            assert not finished and starts.empty()
            if final_first:
                release.set()
                assert await until(lambda: logged(log, "retrying the final reply", secs=0))
            if interrupt in ("late stop", "button"):
                proc.send_signal(signal.SIGUSR2 if interrupt == "button" else signal.SIGHUP)
                assert await until(lambda: finished == [False])  # the queued attempt is cancelled before playback drains
            played = bytearray()

            def drained():
                drain_speaker(fd, played)
                return finished == ([False] if interrupt == "early stop" else [False, not interrupt])

            assert await until(drained)
            if interrupt:
                assert not fetched.is_set() and 0 < len(played) <= 24000
            else:
                assert fetched.is_set() and 48000 < len(played) < 72000
            if not interrupt or interrupt == "button":
                assert await asyncio.wait_for(starts.get(), 3) == 1
            else:
                assert await until(lambda: logged(log, "speaking -> idle", secs=0))
                await sync(ha)
            assert starts.empty()
    print(f"ok   ESPHome: retry during a failed stream's flush ({interrupt or 'play and follow up'}, final first: {final_first})")


async def remote_failed_early_tts(end_before_failure=False):
    requested, release = threading.Event(), threading.Event()

    class FailedFetch(Handler):
        def do_GET(self):
            requested.set()
            if release.wait(timeout=5): super().do_GET()

    with echo("-P", "esphome", "-w", "remote") as (_, play, log), media_server(FailedFetch) as base:
        async with esphome_voice() as (ha, starts, _):
            assert await asyncio.wait_for(starts.get(), 3) == 3
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/missing.wav"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
            try:
                assert await until(requested.is_set)
                assert logged(log, "listening -> thinking", secs=0), "streamed TTS left the stopped mic in LISTENING"
                if end_before_failure:
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    await sync(ha)
                    assert starts.empty(), "passive wake restarted before the reply fetch ended"
                release.set()
                assert await until(lambda: logged(log, "404", secs=0))
                if not end_before_failure:
                    await sync(ha)
                    assert starts.empty(), "passive wake restarted before the failed turn ended"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            finally:
                release.set()
            assert await asyncio.wait_for(starts.get(), 3) == 3, "the failed reply started a silent follow-up"
            assert not os.path.exists(play), "the failed fetch wrote PCM"
    order = "after" if end_before_failure else "before"
    print(f"ok   ESPHome: a remote-wake HTTP 404 {order} RUN_END resumes passive wake without a follow-up")


async def remote_cut_reply_follow_up():
    with echo("-P", "esphome", "-w", "remote") as (_, play, log), media_server() as base:
        async with esphome_voice() as (ha, starts, _):
            finished = asyncio.Queue()
            remove_callback = ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            try:
                assert await asyncio.wait_for(starts.get(), 3) == 3
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav?s=3"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 3) == 3, "no remote wake run opened beside playback"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                assert await until(lambda: logged(log, "speaking -> listening", secs=0))
                assert not (await asyncio.wait_for(finished.get(), 2)).success, "the original reply was not cut"

                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 3) == 1, "the old reply's cut suppressed the new turn's follow-up"
            finally:
                remove_callback()
    print("ok   ESPHome: cutting a reply for remote wake preserves the new turn's follow-up")


async def esphome_thinking_timeout(secondary, port=PORT, failed_reply=False, failed_announcement=False, deferred_announcement=False):
    args = ("-Y", "127.0.0.1") if secondary else ("-P", "esphome")
    with echo(*args, "-W", "0", port=port) as (proc, _, log), media_server() as base:
        disconnected = asyncio.Queue()
        stops = []
        async with contextlib.AsyncExitStack() as stack:
            ha, starts, audio = await stack.enter_async_context(esphome_voice(stops, port=port, disconnected=disconnected))
            proc.send_signal(signal.SIGUSR1)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            url = {"url": base + "/missing.wav"} if failed_reply else None
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, url)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "slow request"})
            if not failed_announcement:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            await sync(ha)

            client = None
            if secondary:
                client = await stack.enter_async_context(AsyncTcpClient("127.0.0.1", WYOMING_PORT))
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                assert not logged(log, "voice: wyoming", secs=0), "Wyoming took voice before the timeout"
            if failed_reply:
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
                assert await until(lambda: logged(log, "404", secs=0)), "the early TTS fetch did not fail"
            if failed_announcement:
                after = os.path.getsize(log)
                result = await ha.send_voice_assistant_announcement_await_response(base + "/missing.wav", 3)
                assert not result.success
                assert not logged(log, "thinking -> idle", secs=0, after=after), "failed announcement dropped the watchdog"
                assert not logged(log, "voice: wyoming", secs=0), "the announcement failure ended the older turn"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                await sync(ha)
                print("ok   -Y: a failed announcement keeps the open Assist turn in THINKING")
            if deferred_announcement:
                before = len(audio)
                result = await ha.send_voice_assistant_announcement_await_response(base + "/notice.wav", 3, start_conversation=True)
                await sync(ha)
                assert result.success and logged(log, "speaking -> thinking", secs=0)
                assert starts.empty() and len(audio) == before, "the announcement opened capture before the timeout"

            after = os.path.getsize(log)
            assert await until(lambda: logged(log, "pipeline timeout", secs=0), timeout=34)
            assert await until(lambda: logged(log, "thinking -> idle", secs=0), timeout=1)
            await sync(ha)
            assert stops == [True] and starts.empty(), "the timed-out turn was not cancelled exactly once"
            if client:
                assert logged(log, "voice: wyoming", secs=0), "the timed-out follow-up kept voice"
                proc.send_signal(signal.SIGUSR2)
                await receive(client, "run-pipeline")
                await receive(client, "audio-chunk")
                await asyncio.sleep(5.2)
                assert disconnected.empty(), "the overdue cancellation disconnected ESPHome management"
                await sync(ha)
                assert (await mic_chunks_during(client, 0.2))[0], "the drain stopped Wyoming capture"
                await client.write_event(PauseSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                await expect_voice_reset(disconnected, log, "cancelled run did not end", timeout=1)
                async with esphome_voice(port=port) as (fresh, new_starts, new_audio):
                    proc.send_signal(signal.SIGUSR2)
                    assert await asyncio.wait_for(new_starts.get(), 3) == 1
                    assert await until(lambda: len(new_audio) > 25600), "the new turn lost capture after reconnect"
                    await finish_button(fresh, new_starts, log)
            else:
                before = len(audio)
                if not deferred_announcement:
                    after = os.path.getsize(log)
                    proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "idle -> listening", secs=0, after=after))
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized"})
                await sync(ha)
                await asyncio.sleep(0.15)
                assert starts.empty() and len(audio) == before, "the old error released the queued button"
                assert not logged(log, "listening -> idle", secs=0, after=after), "the old error ended the queued turn"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 2) == 1, "the old RUN_END did not release the queued button"
                assert await until(lambda: len(audio) >= before + 25600 + 3200), "the queued capture lost audio"
                assert audio[before:before + 25600] == bytes(25600), "the queued capture lost its lead-in"
                assert disconnected.empty()
                await finish_button(ha, starts, log)
    if deferred_announcement:
        outcome = "the announcement's deferred follow-up starts after the timed-out Assist run drains"
    elif secondary:
        outcome = "management stays available until Wyoming hands back voice"
    else:
        outcome = "the late RUN_END releases the queued button"
    print(f"ok   ESPHome timeout: {outcome}")


async def finish_button(ha, starts, log):
    after = os.path.getsize(log)
    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    assert await until(lambda: logged(log, "listening -> idle", secs=0, after=after))
    assert starts.empty(), "the timed-out turn opened a follow-up"


async def esphome_terminal_before_start_ack(refused):
    with echo("-P", "esphome") as (proc, _, log):
        release = asyncio.Event()
        first = True

        async def respond_start(_flags):
            nonlocal first
            if first:
                first = False
                await release.wait()
                if refused: return None
            return 0

        async with esphome_voice(respond_start=respond_start) as (ha, starts, _):
            try:
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-provider-unavailable"})
                assert await until(lambda: logged(log, "listening -> idle", secs=0))
                after = os.path.getsize(log)
                proc.send_signal(signal.SIGUSR2)
                assert await until(lambda: logged(log, "idle -> listening", secs=0, after=after))
                assert starts.empty()
                if not refused:
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    await sync(ha)
                release.set()
                assert await asyncio.wait_for(starts.get(), 2) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await until(lambda: logged(log, "listening -> idle", secs=0, after=after), timeout=1), \
                    "the earlier error marker swallowed the replacement's RUN_END"
            finally:
                release.set()
    terminal = "a refused acknowledgement" if refused else "a drained RUN_END"
    print(f"ok   ESPHome: {terminal} clears the earlier run's error marker")


async def esphome_active_unsubscribe(outcome="active"):
    with echo("-P", "esphome") as (proc, _, log):
        disconnected = asyncio.Queue()
        async with esphome_voice(disconnected=disconnected) as (ha, starts, audio):
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            await sync(ha)
            assert await until(lambda: len(audio) > 25600)
            if outcome == "cancelled":
                proc.send_signal(signal.SIGUSR2)
            elif outcome == "failed":
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-provider-unavailable"})
            if outcome != "active": assert await until(lambda: logged(log, "listening -> idle", secs=0))
            ha._get_connection().send_message(SubscribeVoiceAssistantRequest(subscribe=False))
            await sync(ha)
            assert disconnected.empty(), "the voice unsubscribe closed ESPHome management"
            ha._get_connection().send_message(SubscribeVoiceAssistantRequest(subscribe=True))
            await expect_voice_reset(disconnected, log, "cannot reuse connection after unfinished request", timeout=1)
            async with esphome_voice() as (fresh, new_starts, new_audio):
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(new_starts.get(), 3) == 1
                assert await until(lambda: len(new_audio) > 25600)
                await finish_button(fresh, new_starts, log)
    print(f"ok   ESPHome: an unfinished {outcome} run allows management and rejects voice reuse")


async def esphome_failed_follow_up(secondary):
    args = ("-Y", "127.0.0.1") if secondary else ("-P", "esphome")
    with echo(*args) as (proc, _, log):
        async with contextlib.AsyncExitStack() as stack:
            ha, starts, _ = await stack.enter_async_context(esphome_voice())
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "question"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
            await sync(ha)

            if secondary:
                client = await stack.enter_async_context(AsyncTcpClient("127.0.0.1", WYOMING_PORT))
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                assert not logged(log, "voice: wyoming", secs=0)

            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "tts-failed"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            await sync(ha)
            if secondary:
                assert await until(lambda: logged(log, "voice: wyoming", secs=0), timeout=1)
            else:
                assert await until(lambda: logged(log, "thinking -> idle", secs=0), timeout=1)
            assert starts.empty(), "a failed question opened a silent follow-up"
    print(f"ok   {'-Y' if secondary else 'ESPHome'}: a failed Assist question drops its follow-up")


async def esphome_failed_streamed_follow_up():
    class SilentReply(Handler):
        def do_GET(self):
            wav = wav_bytes(48000, 0.5)
            self.send_response(200)
            self.send_header("Content-Length", str(len(wav)))
            self.end_headers()
            self.wfile.write(wav[:44] + bytes(len(wav) - 44))

    with echo("-P", "esphome") as (proc, play, log), media_server(SilentReply) as base:
        async with esphome_voice() as (ha, starts, audio):
            finished = asyncio.Queue()
            ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/silent.wav"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "question"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
            follow_up = {"continue_conversation": "1"}
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, follow_up)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "tts-failed"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, follow_up)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            await sync(ha)
            before = len(audio)
            assert await until(lambda: logged(log, "speaking -> idle", secs=0), timeout=2)
            assert starts.empty() and len(audio) == before, "a failed streamed reply armed another request"
            assert not (await asyncio.wait_for(finished.get(), 2)).success, "the failed streamed reply reported success"
    print("ok   ESPHome: a failed streamed reply reports failure and drops its follow-up")


async def esphome_error_then_reconnect():
    with echo("-P", "esphome", "-W", "0") as (proc, _, log):
        async with esphome_voice() as (ha, starts, _):
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-provider-unavailable"})
            await sync(ha)
            assert await until(lambda: logged(log, "listening -> idle", secs=0))

        async with esphome_voice() as (ha, starts, audio):
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            assert await until(lambda: len(audio) > 25600), "the new subscriber did not receive live audio"
            after = os.path.getsize(log)
            # A subscriber can end a run without sending RUN_START or other progress events.
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            await sync(ha)
            assert await until(lambda: logged(log, "listening -> idle", secs=0, after=after), timeout=1), \
                "the previous subscriber's error swallowed the new subscriber's RUN_END"
            before = len(audio)
            await asyncio.sleep(0.2)
            assert len(audio) == before, "capture continued after the new subscriber ended the turn"
    print("ok   ESPHome: a new subscriber's first RUN_END ends capture after the last subscriber failed")


async def dual_mute_during_startup():
    with echo("-Y", "127.0.0.1") as (proc, _, log):
        async with esphome_voice() as (ha, starts, _):
            entities, _ = await ha.list_entities_services()
            mute = next(e for e in entities if e.object_id == "mute")
            proc.send_signal(signal.SIGUSR2)
            assert await asyncio.wait_for(starts.get(), 5) == 1
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                assert not logged(log, "voice: wyoming", secs=0), "Wyoming took voice before mute"
                ha.switch_command(mute.key, True)
                await sync(ha)
                assert await until(lambda: logged(log, "voice: wyoming", secs=0), timeout=1), \
                    "the muted ESPHome startup kept voice"
                ha.switch_command(mute.key, False)
                await sync(ha)
                proc.send_signal(signal.SIGUSR2)
                await receive(client, "run-pipeline")
                assert starts.empty(), "ESPHome got the button after Wyoming took voice"
    print("ok   -Y: mute during ESPHome startup releases voice without RUN_END")


async def dual():
    with echo("-Y", "127.0.0.1", "-D") as (proc, play, log):
        reader, writer = await asyncio.open_connection("127.0.0.1", WYOMING_PORT, local_addr=("127.0.0.2", 0))
        try:
            assert await asyncio.wait_for(reader.read(1), 2) == b"", "a different source address reached Wyoming"
        finally:
            writer.close()
            await writer.wait_closed()
        assert logged(log, "rejected 127.0.0.2"), "the rejected peer was not logged"

        async with esphome_voice() as (ha, starts, ha_audio):
            entities, _ = await ha.list_entities_services()
            mute = next(e for e in entities if e.object_id == "mute")
            proc.send_signal(signal.SIGUSR1)
            assert await asyncio.wait_for(starts.get(), 5) == 1, "ESPHome should handle voice before Wyoming is ready"
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                before = len(ha_audio)
                assert await until(lambda: len(ha_audio) > before), "Wyoming took over a live ESPHome turn"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert logged(log, "voice: wyoming"), "Wyoming did not take voice after the ESPHome turn"

                proc.send_signal(signal.SIGUSR1)
                await receive(client, "run-pipeline")
                await receive(client, "audio-chunk")
                await reply(client)
                assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0), "reply did not play"
                before = len(ha_audio)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
                assert (await ha.device_info()).name == "test-dot", "ESPHome management went away during Wyoming playback"
                await mic_chunks_during(client, 0.2)
                during, _, _ = await mic_chunks_during(client, 0.3)
                assert during > 0 and len(ha_audio) == before, "the mic must reach Wyoming alone during the reply"

                async def mute_cycle():
                    ha.switch_command(mute.key, True)
                    await sync(ha)
                    await mic_chunks_during(client, 0.2)      # consume audio already in flight
                    assert not (await mic_chunks_during(client, 0.2))[0], "ESPHome mute did not stop Wyoming capture"
                    ha.switch_command(mute.key, False)
                    await sync(ha)

                pcm = b"\1\0" * (RATE // 5)
                await mute_cycle()
                await mute_cycle()                        # even after repeated mute, a local wake resumes the session
                proc.send_signal(signal.SIGUSR1)
                await receive(client, "audio-chunk", reject="run-pipeline", timeout=1)
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=pcm).event())
                assert await until(lambda: os.path.getsize(play) > len(pcm))
                await mute_cycle()
                await button_cut(proc, client)            # after unmute the button still ends the open reply
                await client.write_event(AudioStop().event())
                before = os.path.getsize(play)
                assert before == 2 * len(pcm), "a local wake after mute cut the reply"
                closed_pcm = b"\1\0" * (RATE * 2)
                await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=closed_pcm).event())
                await client.write_event(AudioStop().event())
                assert await until(lambda: os.path.getsize(play) > before), "the closed reply did not play"
                await mute_cycle()
                proc.send_signal(signal.SIGUSR1)
                await receive(client, "played", timeout=1)
                assert logged(log, "barge-in"), "the closed reply swallowed the wake word"
                assert os.path.getsize(play) - before < len(closed_pcm), "the wake word let the closed reply finish"
                await receive(client, "run-pipeline")
                await client.write_event(Event("error", {"code": "stt-no-text-recognized"}))
                await client.write_event(Event("ping"))
                await receive(client, "pong")

                # Leave while the next reply is open, with no audio-stop from the client.
                proc.send_signal(signal.SIGUSR2)
                await receive(client, "run-pipeline")
                before = os.path.getsize(play)
                await reply(client)
                assert await until(lambda: os.path.getsize(play) > before)

            assert logged(log, "voice: esphome"), "closing during playback did not give voice back"
            proc.send_signal(signal.SIGUSR1)
            assert await asyncio.wait_for(starts.get(), 5) == 1, "ESPHome did not get the next wake word"
            before = len(ha_audio)
            assert await until(lambda: len(ha_audio) > before)
            assert proc.poll() is None
    print("ok   -Y: peer address, deferred handover, duplex capture resume, closed reply barge-in, disconnect")


async def duplex_button_observers(port):
    """Two independent ESPHome state subscribers, one joining during playback. Neither owns voice."""
    import base64

    with tempfile.TemporaryDirectory() as state:
        key = base64.b64encode(os.urandom(32)).decode()
        (Path(state) / "api_key").write_text(key + "\n")
        with echo("-Y", "127.0.0.1", "-D", "-y", "remote", "-W", "0", port=port,
                  extra_env={"HASSMIC_STATE": state}) as (proc, play, log):
            async with contextlib.AsyncExitStack() as stack:
                ha, starts, audio = await stack.enter_async_context(esphome_voice(port=port, noise_psk=key))
                entities, _ = await ha.list_entities_services()
                mute = next(e.key for e in entities if e.object_id == "mute")
                button = next(e.key for e in entities if e.object_id == "button")
                observers = []

                async def observe():
                    dashboard = APIClient("127.0.0.1", port, None, noise_psk=key)
                    await dashboard.connect(login=True)
                    stack.push_async_callback(dashboard.disconnect)
                    states = []
                    dashboard.subscribe_states(states.append)
                    await sync(dashboard)
                    observers.append(states)

                def muted(value):
                    return all([s.state for s in states if isinstance(s, SwitchState) and s.key == mute][-1:] == [value]
                               for states in observers)

                def presses(count):
                    return all([s.event_type for s in states if isinstance(s, ButtonEvent) and s.key == button]
                               == ["action"] * count for states in observers)

                await observe()
                for attempt in (1, 2):
                    async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                        await client.write_event(RunSatellite().event())
                        assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                        await receive(client, "audio-chunk")
                        await client.write_event(Detection(name="alexa").event())
                        before = os.path.getsize(play) if os.path.exists(play) else 0
                        total = await send_audio_burst(client)
                        await client.write_event(Event("ping"))
                        await receive(client, "pong", reject="error")
                        assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > before)
                        if attempt == 1: await observe()
                        assert await until(lambda: muted(False))
                        ha.switch_command(mute, True)
                        assert await until(lambda: muted(True))
                        await client.write_event(Event("ping"))
                        await receive(client, "pong", reject="played")
                        assert await mic_chunks_during(client, 0.2) == (0, False, 0)
                        if attempt == 1:
                            ha.switch_command(mute, False)
                            assert await until(lambda: muted(False))
                            assert (await receive(client, "run-pipeline", reject="played")).data["start_stage"] == "wake"
                            await receive(client, "audio-chunk", reject="played")
                            await button_cut(proc, client, remote=True)
                        else:
                            proc.send_signal(signal.SIGUSR2)
                            assert (await asyncio.wait_for(client.read_event(), 1.5)).type == "played"
                            assert await mic_chunks_during(client, 0.2) == (0, False, 0), "muted button opened a mic"
                        assert await until(lambda: presses(attempt))
                        assert os.path.getsize(play) - before < total // 2, "long reply did not stop promptly"
                        assert starts.empty() and not audio
                        mark = os.path.getsize(log)
                        if attempt == 1: await client.write_event(PauseSatellite().event())
                    assert await until(lambda: logged(log, "voice: esphome", 0, mark))
                ha.switch_command(mute, False)
                assert await until(lambda: muted(False))
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 2) == 1
                assert await until(lambda: presses(3) and audio), "ESPHome fallback lost the button or speech"
    print("ok   -Y -D -y remote: state-only clients see buttons and mute across playback, reconnect and handback")


async def dual_remote_wake():
    with echo("-Y", "127.0.0.1", "-w", "remote") as (proc, _, log):
        async with esphome_voice() as (ha, starts, ha_audio):
            assert await asyncio.wait_for(starts.get(), 5) == 3, "ESPHome remote wake stream should start"
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "wake-word-timeout"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                await client.write_event(PauseSatellite().event())
                assert await asyncio.wait_for(starts.get(), 5) == 3
                before = len(ha_audio)
                assert await until(lambda: len(ha_audio) > before), "the old ESPHome error stopped the resumed wake stream"
                assert starts.empty(), "the old ESPHome error restarted the resumed wake stream"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                await sync(ha)
                await client.write_event(RunSatellite().event())
                await receive(client, "run-pipeline")
                await ha.disconnect()
                await mic_chunks_during(client, 0.2)
                assert (await mic_chunks_during(client, 0.3))[0] > 0, "losing the ESPHome link stopped Wyoming"
                async with esphome_voice() as (reconnected, resumed, _):
                    assert resumed.empty(), "ESPHome stole voice on reconnect"
                    await client.write_event(PauseSatellite().event())
                    assert await asyncio.wait_for(resumed.get(), 5) == 3, "pause should restore ESPHome remote wake"
                    assert logged(log, "voice: esphome")
                    await client.write_event(Event("ping"))
                    await receive(client, "pong")             # the paused link is still usable
                    assert (await reconnected.device_info()).name == "test-dot"

                    # The button cancels the ESPHome turn and hands voice to the waiting peer. The Wyoming run's
                    # first error belongs to it, even if ESPHome still owes an error for its cancelled turn.
                    reconnected.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    reconnected.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                    await sync(reconnected)
                    await client.write_event(RunSatellite().event())
                    await client.write_event(Event("ping"))
                    await receive(client, "pong")
                    assert (await mic_chunks_during(client, 0.1))[2] == 0, "Wyoming took over a live ESPHome turn"
                    proc.send_signal(signal.SIGUSR2)
                    await receive(client, "run-pipeline")
                    await client.write_event(Event("error", {"code": "stt-no-text-recognized"}))
                    await receive(client, "run-pipeline")
    print("ok   -Y with remote wake: ESPHome reconnect leaves Wyoming running, pause gives the stream back")


async def dual_independent_wake():
    with echo("-Y", "127.0.0.1", "-y", "remote", "-D") as (proc, play, log):
        async with esphome_voice() as (ha, starts, audio):
            mute = next(e for e in (await ha.list_entities_services())[0] if e.object_id == "mute")
            assert starts.empty(), "Wyoming's override started a passive ESPHome stream"
            proc.send_signal(signal.SIGUSR1)
            assert await asyncio.wait_for(starts.get(), 5) == 1, "ESPHome should use on-device wake"
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            await sync(ha)

            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(Event("describe"))
                info = (await receive(client, "info")).data["satellite"]
                assert not info["active_wake_words"], "Wyoming advertised ESPHome's locally detected word"
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="run-pipeline")
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
                before = len(audio)
                after = os.path.getsize(log)
                proc.send_signal(signal.SIGUSR1)
                assert (await mic_chunks_during(client, 0.2))[2] == 0
                assert not logged(log, "idle -> listening", secs=0, after=after), "local wake opened a remote turn"
                await client.write_event(Detection(name="test").event())
                assert logged(log, "idle -> listening", after=after), "Wyoming detection did not open a turn"
                await reply(client)
                assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
                await mic_chunks_during(client, 0.2)
                assert (await mic_chunks_during(client, 0.2))[0] > 0, "duplex capture stopped during playback"

                ha.switch_command(mute.key, True)
                await sync(ha)
                await mic_chunks_during(client, 0.15)
                assert (await mic_chunks_during(client, 0.15))[0] == 0, "ESPHome mute did not stop Wyoming capture"
                ha.switch_command(mute.key, False)
                await sync(ha)
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
                await client.write_event(AudioStop().event())
                await receive(client, "played")
                assert os.path.getsize(play) == 2 * (RATE // 5)
                assert starts.empty() and len(audio) == before, "Wyoming capture reached ESPHome"
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                proc.send_signal(signal.SIGUSR2)
                stage = (await receive(client, "run-pipeline")).data
                assert stage["start_stage"] == "asr" and "wake_word_name" not in stage, stage
                await receive(client, "audio-chunk")

                after = os.path.getsize(log)
                await client.write_event(PauseSatellite().event())
                assert logged(log, "voice: esphome", after=after)
                await asyncio.sleep(0.2)    # allow the simulated wake word's 128 ms detector lag after handover
                assert starts.empty(), "pause started a passive ESPHome stream"
                proc.send_signal(signal.SIGUSR1)
                assert await asyncio.wait_for(starts.get(), 5) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                await client.write_event(RunSatellite().event())
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
                after = os.path.getsize(log)
            assert logged(log, "voice: esphome", after=after), "disconnect did not restore ESPHome"
            await asyncio.sleep(0.2)
            assert starts.empty(), "disconnect started a passive ESPHome stream"
            proc.send_signal(signal.SIGUSR1)
            assert await asyncio.wait_for(starts.get(), 5) == 1
    print("ok   -y remote: Wyoming starts duplex capture and ESPHome retains local wake across handover")


async def dual_independent_local_wake():
    with echo("-Y", "127.0.0.1", "-w", "remote", "-y", "local") as (proc, _, log):
        stops = []
        async with esphome_voice(stops) as (ha, starts, _):
            assert await asyncio.wait_for(starts.get(), 5) == 3
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            await sync(ha)
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(Event("describe"))
                assert (await receive(client, "info")).data["satellite"]["active_wake_words"] == ["Alexa"]
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="run-pipeline")
                assert await until(lambda: stops == [True])
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await sync(ha)
                assert logged(log, "voice: wyoming")
                assert await mic_chunks_during(client, 0.2) == (0, False, 0), "Wyoming started without local wake"
                await client.write_event(Detection(name="client wake").event())
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="run-pipeline")
                assert not logged(log, "idle -> listening", secs=0), "a remote detection opened a local Wyoming turn"
                proc.send_signal(signal.SIGUSR1)
                stage = (await receive(client, "run-pipeline")).data
                assert stage["start_stage"] == "asr" and stage["wake_word_name"] == "Alexa", stage
                await receive(client, "audio-chunk")
                await client.write_event(PauseSatellite().event())
                assert await asyncio.wait_for(starts.get(), 5) == 3, "ESPHome did not resume remote wake"
    print("ok   -y local: Wyoming uses the local model and ESPHome resumes its own remote wake stream")


async def dual_replay_boundary(wake_word_audio=False):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "capture.raw")
        # A repeating signal establishes audio unique to the Wyoming owner.
        with open(path, "wb") as f:
            f.write(struct.pack("<hh", 3200, -3200) * 400)
        with echo("-Y", "127.0.0.1", "-y", "remote", "-W", str(PORT + 10), "-a", "0",
                  extra_env={"HASSMIC_CAP": path}) as (proc, _, log):
            wait_port(PORT + 10)
            browser = Browser(PORT + 10)
            assert browser.login_with_button(proc)
            if not wake_word_audio:
                assert browser.set(wake_word_in_request="on")["applied"] == 1
            async with esphome_voice(wake_word_audio=wake_word_audio) as (ha, starts, audio), \
                    AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                await receive(client, "run-pipeline")
                observed = False
                for _ in range(24):
                    observed |= any((await receive(client, "audio-chunk")).payload)
                assert observed, "the owner before the handoff did not receive the signal"
                with open(path, "r+b", buffering=0) as f:
                    f.write(bytes(1600))
                for _ in range(24):
                    if not any((await receive(client, "audio-chunk")).payload):
                        break
                else:
                    raise AssertionError("the mic never went silent before the handoff")
                await client.write_event(PauseSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                await asyncio.sleep(0.23)   # the simulated wake ends after the handoff but begins before it
                proc.send_signal(signal.SIGUSR1)
                start = await asyncio.wait_for(starts.get(), 3)
                if wake_word_audio:
                    flags, wake = start
                    assert flags == 1 and wake and wake.wake_word_id == "alexa", start
                    assert wake.audio_bytes > 0 and wake.audio_bytes % 320 == 0, wake
                    lead = wake.audio_bytes
                else:
                    assert start == 1
                    lead = 25600
                assert await until(lambda: len(audio) > lead)
                assert not any(audio), "the local wake replay included the previous owner's signal"
                if wake_word_audio:
                    after = os.path.getsize(log)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_REJECTED, None)
                    await sync(ha)
                    assert await until(lambda: logged(log, "listening -> idle", secs=0, after=after))
                    after = os.path.getsize(log)
                    audio.clear()
                    proc.send_signal(signal.SIGUSR1)
                    assert await until(lambda: logged(log, "Home Assistant told the first", secs=0, after=after))
                    await sync(ha)
                    assert starts.empty() and not audio, "a replacement bypassed the rejected wake's terminal event"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    flags, wake = await asyncio.wait_for(starts.get(), 3)
                    assert flags == 1 and wake and wake.wake_word_id == "alexa" and wake.audio_bytes > 0
                    assert await until(lambda: len(audio) > wake.audio_bytes + 25600)
                    await finish_button(ha, starts, log)
                    await client.write_event(RunSatellite().event())
                    assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                    await receive(client, "audio-chunk")
    if wake_word_audio:
        print("ok   -Y: WAKE_WORD_AUDIO respects the capture boundary, drains rejection and restores Wyoming")
    else:
        print("ok   -Y: local wake replay with pre-roll starts at the new owner's capture boundary")


async def dual_local_cancel_handoff():
    with echo("-Y", "127.0.0.1", "-y", "remote", "-a", "0") as (proc, _, log):
        async with esphome_voice() as (ha, starts, _), AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            proc.send_signal(signal.SIGUSR1)
            assert await asyncio.wait_for(starts.get(), 3) == 1
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "test"})
            await sync(ha)
            assert await until(lambda: logged(log, "listening -> thinking", secs=0))
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong", reject="run-pipeline")
            proc.send_signal(signal.SIGUSR1)
            assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
            chunks, _, runs = await mic_chunks_during(client, 0.3)
            assert chunks > 0 and runs == 0, "the previous owner's wake opened a second pipeline on Wyoming"
    print("ok   -Y: local wake that cancels an Assist turn does not start a second Wyoming pipeline on handoff")


async def verified_wake_at_start(port, *, deadline):
    with tempfile.TemporaryDirectory() as state:
        cap = os.path.join(state, "capture.raw")
        slow = os.path.join(state, "slow-aligner")
        with open(cap, "wb") as f:
            f.write(tone(16000, 1))
        with open(slow, "w") as f:
            f.write("2500")
        env = {"HASSMIC_CAP": cap, "HASSMIC_FAKE_KEYWORD": "1", "HASSMIC_FAKE_ALIGN_SLOW": slow,
               "HASSMIC_WAKEALIGN": os.path.join(ROOT, "wakealign")}
        with echo("-P", "esphome", "-W", "0", "-a", "0", port=port, extra_env=env) as (proc, play, log):
            disconnected = asyncio.Queue()
            async with esphome_voice(port=port, wake_word_audio=True, disconnected=disconnected) as (ha, starts, audio):
                if deadline:
                    proc.send_signal(signal.SIGUSR2)
                    assert await asyncio.wait_for(starts.get(), 3) == (1, None)
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    await sync(ha)
                    await until(lambda: logged(log, "idle -> listening", secs=0))
                    proc.send_signal(signal.SIGUSR2)
                    assert await until(lambda: logged(log, "listening -> idle", secs=0))
                    await asyncio.sleep(4.5)
                    after = os.path.getsize(log)
                    proc.send_signal(signal.SIGUSR1)
                    await expect_voice_reset(disconnected, log, "cancelled run did not end", timeout=3)
                    assert logged(log, "idle -> listening", secs=0, after=after) and starts.empty()
                    assert logged(log, "queued request failed", secs=0, after=after)
                    led = os.path.join(os.path.dirname(log), "led")
                    assert await until(lambda: logged(led, "anim_start_error_short", secs=0))
                else:
                    with gated_reply_headers() as (base, requested, release, _):
                        finished = asyncio.Queue()
                        conn = ha._get_connection()
                        conn.add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
                        conn.send_message(VoiceAssistantAnnounceRequest(media_id=base + "/gated.wav", start_conversation=True))
                        assert await until(requested.is_set)
                        await asyncio.sleep(1.2)
                        proc.send_signal(signal.SIGUSR1)
                        assert await until(lambda: logged(log, "idle -> listening", secs=0))
                        proc.send_signal(signal.SIGUSR2)
                        assert await until(lambda: logged(log, "listening -> idle", secs=0))
                        release.set()
                        assert not (await asyncio.wait_for(finished.get(), 3)).success
                        await sync(ha)
                        assert starts.qsize() == 1 and not os.path.exists(play)
    result = "an old deadline reports a queued verified wake lost" if deadline else "cancelling an immediate verified start cannot revive earlier media"
    print(f"ok   ESPHome: {result}")


async def verified_wake_queued_denoise(port):
    with tempfile.TemporaryDirectory() as state:
        cap = os.path.join(state, "capture.raw")
        with open(cap, "wb") as f:
            f.write(tone(16000, 1))
        with open(os.path.join(state, "config"), "w") as f:
            f.write("noise_reduction=medium\nwake_sound=off\n")
        env = {"HASSMIC_STATE": state, "HASSMIC_CAP": cap, "HASSMIC_FAKE_DENOISE_US": "1800"}
        with echo("-P", "esphome", "-W", "0", "-a", "0", port=port, extra_env=env) as (proc, _, log):
            async with esphome_voice(port=port, wake_word_audio=True) as (ha, starts, audio):
                await asyncio.sleep(2)
                proc.send_signal(signal.SIGUSR1)
                flags, wake = await asyncio.wait_for(starts.get(), 3)
                assert flags == 1 and wake.audio_bytes > 0
                assert await until(lambda: len(audio) > wake.audio_bytes + 25600)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_REJECTED, None)
                await sync(ha)
                assert await until(lambda: logged(log, "listening -> idle", secs=0))
                audio.clear()
                after = os.path.getsize(log)
                proc.send_signal(signal.SIGUSR1)
                # Release the old run while the new replay's denoiser is warming, before its first PCM block.
                async with asyncio.timeout(3):
                    while not logged(log, "Home Assistant told the first", secs=0, after=after):
                        await asyncio.sleep(0.003)
                assert starts.empty() and not audio
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                flags, wake = await asyncio.wait_for(starts.get(), 3)
                assert flags == 1 and wake and wake.audio_bytes > 0
                word_bytes = wake.audio_bytes
                assert await until(lambda: len(audio) >= word_bytes + 25600 + 3200)
                assert any(audio[:word_bytes]), "the queued start put silence ahead of the wake word"
                assert any(audio[word_bytes:word_bytes + 3200]), "a lead-in split the word and command"
    print("ok   ESPHome: a queued verified wake sends continuous audio, even while denoising warms up")


def write_vendor_keyword(path, code):
    with open(path + ".tmp", "w") as f:
        f.write(code)
    os.replace(path + ".tmp", path)


async def vendor_keyword(path, log, code):
    after = os.path.getsize(log)
    write_vendor_keyword(path, code)
    assert await until(lambda: logged(log, f"test: vendor callback {code}", secs=0, after=after))


async def open_fifo_writer(path):
    async with asyncio.timeout(3):
        while True:
            try:
                return os.fdopen(os.open(path, os.O_WRONLY | os.O_NONBLOCK), "wb")
            except OSError as e:
                if e.errno != errno.ENXIO:
                    raise
                await asyncio.sleep(0.01)


async def verified_barge_in_with_repeated_wake(port):
    with tempfile.TemporaryDirectory() as state:
        cap, keyword = (os.path.join(state, name) for name in ("mic", "keyword"))
        with open(cap, "wb") as f:
            f.write(tone(16000, 1))
        env = {"HASSMIC_CAP": cap, "HASSMIC_FAKE_WAKE_CALLBACK": keyword}
        with echo("-P", "esphome", "-W", "0", "-a", "0", port=port, extra_env=env) as (proc, play, log), \
                downloaded_reply() as (base, downloaded), held_speaker(play) as (speaker, full):
            stops = []
            async with esphome_voice(stops, port=port, wake_word_audio=True) as (ha, starts, audio):
                proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 2) == (1, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/downloaded.wav"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "first request"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
                assert await until(lambda: downloaded.is_set() and full())
                await vendor_keyword(keyword, log, "a")
                assert await until(lambda: stops == [True])
                await vendor_keyword(keyword, log, "a")
                assert starts.empty() and full()
                audio.clear()
                played = bytearray()

                def drained():
                    drain_speaker(speaker, played)
                    return logged(log, "speaking -> idle", secs=0)

                assert await until(drained)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                flags, wake = await asyncio.wait_for(starts.get(), 3)
                assert flags == 1 and wake and wake.wake_word_id == "alexa" and wake.audio_bytes > 0
                assert await until(lambda: len(audio) > wake.audio_bytes + 25600)
                assert any(audio[:wake.audio_bytes]) and any(audio[wake.audio_bytes:wake.audio_bytes + 3200])
                await finish_button(ha, starts, log)
    print("ok   ESPHome: a repeated detection during playback drain retains the verified barge-in wake")


async def verified_arbitration_with_repeated_wake():
    from arbecho import Echo, HA, start

    net = 2, os.urandom(32)
    first = Echo("Verified Echo", 16980, 300, net=net)
    peer = Echo("Paired Echo", 17000, 400, net=net)
    keyword = os.path.join(first.state, "keyword")
    first.env["HASSMIC_FAKE_WAKE_CALLBACK"] = keyword
    first.env["HASSMIC_FAKE_AFE"] = "150:10000:100"
    first.env["HASSMIC_ARB_RIVALS"] = "0"  # Wait for the peer after the two rounds where it stays silent.
    with open(os.path.join(first.state, "config"), "w") as f:
        f.write("arbitration_window_auto=off\narbitration_window=1000\nstop_ends_listening=on\nstop_check=off\n")
    try:
        await start((first, peer), HA([first, peer]), login=False)
        assert await until(lambda: first.st("arbitration_peers") == peer.st("arbitration_peers") == 1)
        await first.cli.set_voice_assistant_configuration(["alexa", "echo-de"])
        assert await until(lambda: logged(first.log, 'second "Echo"', secs=0))
        requests = asyncio.Queue()
        conn = first.cli._get_connection()
        conn.add_message_callback(lambda req: requests.put_nowait(req) if req.start else None, (VoiceAssistantRequest,))
        # API compatibility: the native request subscribes to voice audio plus WAKE_WORD_AUDIO.
        conn.send_message(SubscribeVoiceAssistantRequest(subscribe=True, flags=12))
        await sync(first.cli)

        after = os.path.getsize(first.log)
        await vendor_keyword(keyword, first.log, "b")   # Alexa in slot 0, then Echo in slot 1 in the same capture block
        assert await until(lambda: logged(first.log, "test: vendor callback e", secs=0, after=after))
        assert await until(lambda: logged(first.log, "arbitration: heard it, score", secs=0, after=after))
        assert logged(first.log, "test: front end reading score (100-115)", secs=0, after=after)
        await vendor_keyword(keyword, first.log, "s")   # STOP from Alexa's detector
        assert await until(lambda: logged(first.log, "stop: came during the round, nothing started", secs=0, after=after))
        assert requests.empty() and not first.starts and not peer.starts
        print("ok   ESPHome: a second detector cannot replace the accepted wake's clock marks or disqualify its STOP")

        # Keep the peer silent until after the reload scenario so no recent claim can settle its round early.
        after = os.path.getsize(first.log)
        await vendor_keyword(keyword, first.log, "a")
        assert await until(lambda: logged(first.log, "test: front end reading score", secs=0, after=after))
        await first.cli.set_voice_assistant_configuration(["echo-de"])
        assert await until(lambda: logged(first.log, 'wake word: now "Echo"', secs=0, after=after))
        await vendor_keyword(keyword, first.log, "e")  # The new Echo detector occupies Alexa's old slot.
        await vendor_keyword(keyword, first.log, "s")
        assert not logged(first.log, "this Echo answers", secs=0, after=after), "STOP arrived after the round"
        req = await asyncio.wait_for(requests.get(), 3)
        assert req.wake_word_id == "alexa" and req.wake_word_audio_bytes > 0, req
        assert not first.stops and not peer.starts
        print("ok   ESPHome: reusing a detector slot does not let the new detector's STOP cancel the accepted wake")

        after = os.path.getsize(first.log)
        first.end_pipeline()
        assert await until(lambda: logged(first.log, "listening -> idle", secs=0, after=after))
        await first.cli.set_voice_assistant_configuration(["alexa"])
        await first.cli.set_voice_assistant_configuration(["alexa", "echo-de"])
        assert await until(lambda: logged(first.log, 'second "Echo"', secs=0, after=after))

        # A competing claim still loses to the accepted detector's score.
        after = os.path.getsize(first.log)
        peer_after = os.path.getsize(peer.log)
        await vendor_keyword(keyword, first.log, "b")
        assert await until(lambda: logged(first.log, "arbitration: heard it, score", secs=0, after=after))
        await vendor_keyword(keyword, first.log, "a")
        assert requests.empty()
        peer.wake()
        req = await asyncio.wait_for(requests.get(), 3)
        assert req.wake_word_id == "alexa" and req.wake_word_audio_bytes > 0, req
        assert await until(lambda: logged(peer.log, "another Echo answers", secs=0, after=peer_after))
        assert await until(lambda: len(first.starts) == 2)
        assert not peer.starts
    finally:
        for e in (first, peer):
            if hasattr(e, "cli"):
                await e.cli.disconnect()
            if hasattr(e, "proc"):
                e.proc.terminate()
                e.proc.wait(timeout=5)
            shutil.rmtree(e.state)
    print("ok   ESPHome: a repeated detection during arbitration retains the winner's verified wake")


async def verified_wake_during_model_change(port):
    with tempfile.TemporaryDirectory() as state:
        models = Path(state)
        alexa, echo_id = "alexa-de-DE", "echo-de"
        for model in (alexa, echo_id):
            (models / model).mkdir()
            (models / model / "pryon.manifest").touch()
        words = models / alexa / "words.shrunk.txt"
        os.mkfifo(words)
        keyword = str(models / "keyword")
        env = {"HASSMIC_MODELS": state, "HASSMIC_FAKE_WAKE_CALLBACK": keyword}
        with echo("-P", "esphome", "-W", "0", "-a", "0", port=port, extra_env=env) as (_, _, log):
            async with esphome_voice(port=port, wake_word_audio=True) as (ha, starts, _):
                await asyncio.sleep(0.25)
                await ha.set_voice_assistant_configuration([alexa])
                # The reader is opening the Alexa model. Hold that load while Home Assistant selects Echo.
                with await open_fifo_writer(words) as gate:
                    await ha.set_voice_assistant_configuration([echo_id])
                    await sync(ha)
                    write_vendor_keyword(keyword, "a")
                    gate.write(b"ALEXA 1\n")
                flags, wake = await asyncio.wait_for(starts.get(), 3)
                assert flags == 1 and wake and wake.wake_word_id == alexa and wake.audio_bytes > 0, wake
                await finish_button(ha, starts, log)
    print("ok   ESPHome: wake verification names the model that opened while another selection was pending")


def copy_mww_models(state, *words):
    import pymicro_wakeword

    models = Path(pymicro_wakeword.__file__).parent / "models"
    for word in words:
        model = state / "mww" / word
        model.mkdir(parents=True)
        shutil.copyfile(models / f"{word}.json", model / "manifest.json")
        shutil.copyfile(models / f"{word}.tflite", model / "model.tflite")


async def failed_mww_load_with_selection(port, replace_selection):
    with tempfile.TemporaryDirectory() as state:
        files = Path(state)
        copy_mww_models(files, "alexa", "hey_jarvis", "okay_nabu")
        config, selected = files / "config", files / "mww_word"
        config.write_text("wake_engine=microwakeword\n")
        selected.write_text("alexa\n")
        bad_model = files / "mww" / "hey_jarvis" / "model.tflite"
        with echo("-P", "esphome", "-W", "0", "-a", "0", port=port, extra_env={"HASSMIC_STATE": state}) as (_, _, log):
            async with esphome_voice(port=port) as (ha, _, _):
                assert (await ha.get_voice_assistant_configuration(3)).active_wake_words == ["alexa"]
                bad_model.unlink()
                os.mkfifo(bad_model)
                await ha.set_voice_assistant_configuration(["hey_jarvis"])
                with await open_fifo_writer(bad_model) as gate:
                    if replace_selection:
                        await ha.set_voice_assistant_configuration(["okay_nabu"])
                        await sync(ha)
                        assert selected.read_text().strip() == "okay_nabu"
                    # The older load fails both reads, and Hey Jarvis remains installed when the list is rescanned.
                    bad = bad_model.with_suffix(".bad")
                    bad.write_bytes(b"invalid model")
                    bad.replace(bad_model)
                    gate.write(b"invalid model")
                if replace_selection:
                    assert await until(lambda: logged(log, 'wake word: now "Okay Nabu"', secs=0))
                    assert "wake_engine=microwakeword" in config.read_text()
                else:
                    assert await until(lambda: "wake_engine=amazon" in config.read_text())
            async with esphome_voice(port=port) as (fresh, _, _):
                current = await fresh.get_voice_assistant_configuration(3)
                assert current.active_wake_words == (["okay_nabu"] if replace_selection else ["alexa"]), current
    result = "keeps a newer valid selection" if replace_selection else "falls back when still selected"
    print(f"ok   ESPHome: a failed microWakeWord load {result}")


async def mixed_wake_recovers_from_failed_mww(port):
    import json

    with tempfile.TemporaryDirectory() as state:
        files = Path(state)
        config, keyword = files / "config", str(files / "keyword")
        copy_mww_models(files, "okay_nabu", "hey_jarvis")
        config.write_text("wake_engine=microwakeword\n")
        (files / "mww_word").write_text("okay_nabu\n")
        env = {"HASSMIC_STATE": state, "HASSMIC_FAKE_WAKE_CALLBACK": keyword}
        with echo("-Y", "127.0.0.1", "-w", "remote", "-y", "local", "-a", "0", "-W", str(port + 1),
                  port=port, extra_env=env) as (proc, _, log):
            wait_port(port + 1)
            browser = Browser(port + 1)
            assert browser.login_with_button(proc)
            stops = []
            async with esphome_voice(stops, port=port) as (ha, starts, audio):
                assert await asyncio.wait_for(starts.get(), 3) == 3
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                await sync(ha)
                async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as wy:
                    await wy.write_event(Event("describe"))
                    assert (await receive(wy, "info")).data["satellite"]["active_wake_words"] == ["Okay Nabu"]

                    (files / "mww" / "hey_jarvis" / "model.tflite").write_bytes(b"invalid model")
                    after = os.path.getsize(log)
                    assert browser.call("POST", "/api/mww/use/hey_jarvis")[0] == 200
                    assert await until(lambda: logged(log, 'wake word: now "Alexa"', secs=0, after=after))
                    assert json.loads(browser.call("GET", "/api/mww")[2])["engine"] == "amazon"
                    assert "wake_engine=microwakeword" in config.read_text() and not (files / "restart").exists()
                    before = len(audio)
                    await sync(ha)
                    assert await until(lambda: len(audio) > before)
                    assert starts.empty() and not stops, "the detector fallback disturbed ESPHome's remote wake stream"

                    await wy.write_event(Event("describe"))
                    assert (await receive(wy, "info")).data["satellite"]["active_wake_words"] == ["Alexa"]
                    await wy.write_event(RunSatellite().event())
                    assert await until(lambda: stops == [True])
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    await sync(ha)
                    assert await until(lambda: logged(log, "voice: wyoming", secs=0))
                    write_vendor_keyword(keyword, "x")
                    assert await until(lambda: not os.path.exists(keyword))  # complete the capture block in flight at handover
                    await vendor_keyword(keyword, log, "a")
                    stage = (await receive(wy, "run-pipeline")).data
                    assert stage["start_stage"] == "asr" and stage["wake_word_name"] == "Alexa", stage
                    await receive(wy, "audio-chunk")
                    await wy.write_event(PauseSatellite().event())
                    assert await asyncio.wait_for(starts.get(), 3) == 3
    print("ok   -y local: a failed Wyoming model falls back to Alexa while ESPHome keeps remote wake")


async def transcript_keeps_accepted_wake(port, spoken):
    with tempfile.TemporaryDirectory() as state:
        files = Path(state)
        (files / "echo-de").mkdir()
        (files / "echo-de" / "pryon.manifest").touch()
        (files / "config").write_text("wake_word_in_request=on\n")
        keyword = str(files / "keyword")
        env = {"HASSMIC_MODELS": state, "HASSMIC_STATE": state, "HASSMIC_FAKE_WAKE_CALLBACK": keyword}
        with echo("-P", "esphome", "-W", "0", "-a", "0", port=port, extra_env=env) as (_, _, log):
            stops = []
            async with esphome_voice(stops, port=port) as (ha, starts, audio):
                await vendor_keyword(keyword, log, "a")
                assert await asyncio.wait_for(starts.get(), 2) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                await ha.set_voice_assistant_configuration(["echo-de"])
                assert await until(lambda: logged(log, 'wake word: now "Echo"', secs=0) and len(audio) > 36000)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": spoken})
                await sync(ha)
                if spoken == "Alexa":
                    assert await until(lambda: stops == [True] and logged(log, "wake word alone", secs=0))
                else:
                    assert await until(lambda: logged(log, "listening -> thinking", secs=0))
                    assert not stops
    print(f"ok   ESPHome: the Alexa turn interprets {spoken!r} using its original wake word after selection changes")


async def automatic_chime_suppresses_its_full_echo(port, seconds, denoise=False):
    with tempfile.TemporaryDirectory() as state:
        sounds = os.path.join(state, "sounds")
        os.mkdir(sounds)
        with open(os.path.join(sounds, "wake.wav"), "wb") as f:
            f.write(wav_bytes(48000, seconds))
        with open(os.path.join(state, "config"), "w") as f:
            f.write("wake_sound=auto\neven_volume=off\n")
            if denoise: f.write("noise_reduction=medium\n")
        env = {"HASSMIC_STATE": state, "HASSMIC_FAKE_ECHO": "90:-20"}
        with echo("-P", "esphome", "-W", "0", "-a", "0", port=port, extra_env=env) as (proc, _, log):
            async with esphome_voice(port=port, wake_word_audio=True) as (ha, starts, audio):
                await asyncio.sleep(0.25)  # let the silent capture ring fill before the simulated wake
                proc.send_signal(signal.SIGUSR1)
                flags, wake = await asyncio.wait_for(starts.get(), 3)
                assert flags == 1 and wake and wake.audio_bytes > 0
                assert await until(lambda: logged(log, f"earcon: {int(48000 * seconds)} samples @ 48000 Hz", secs=0))
                # Read live mic samples throughout the simulated echo and its reflections.
                until_bytes = len(audio) + int((seconds + 0.35) * 32000)
                assert await until(lambda: len(audio) >= until_bytes, timeout=seconds + 2)
                assert not any(audio[wake.audio_bytes:]), "automatic wake chime leaked into the microphone"
                await finish_button(ha, starts, log)
    print(f"ok   ESPHome: the automatic wake chime's echo stays out of capture for {seconds:g} s of playback (denoise={denoise})")


async def verified_wake_after_handoff(port):
    with tempfile.TemporaryDirectory() as state:
        path = os.path.join(state, "mic")
        keyword = os.path.join(state, "keyword")
        os.mkfifo(path)
        with open(os.path.join(state, "config"), "w") as f:
            f.write("speech_language=de\nwake_sound=off\n")
        with open(os.path.join(ROOT, "testdata", "alexa_omnivoice.raw"), "rb") as f:
            word = f.read()
        word += bytes(-len(word) % 1600)
        silent = bytes(1600)
        with os.fdopen(os.open(path, os.O_RDWR | os.O_NONBLOCK), "wb", buffering=0) as mic:
            env = {"HASSMIC_STATE": state, "HASSMIC_CAP": path, "HASSMIC_FAKE_WAKE_CALLBACK": keyword,
                   "HASSMIC_WAKEALIGN": os.path.join(ROOT, "wakealign")}
            with echo("-Y", "127.0.0.1", "-y", "remote", "-W", "0", "-a", "0", port=port,
                      extra_env=env) as (_, _, log):
                async def block(pcm):
                    mic.write(pcm)
                    await asyncio.sleep(0.065)

                try:
                    async with esphome_voice(port=port, wake_word_audio=True) as (ha, starts, audio), \
                            AsyncTcpClient("127.0.0.1", WYOMING_PORT) as wy:
                        await wy.write_event(RunSatellite().event())
                        await receive(wy, "run-pipeline")
                        for _ in range(32):
                            await block(silent)
                        for i in range(0, len(word), 1600):
                            await block(word[i:i + 1600])
                        for _ in range(5):
                            await block(silent)
                        await wy.write_event(PauseSatellite().event())
                        await wy.write_event(Event("ping"))
                        await receive(wy, "pong")
                        await block(silent)
                        write_vendor_keyword(keyword, "a")
                        for _ in range(30):
                            await block(silent)
                            if not starts.empty() and audio: break
                        flags, wake = await asyncio.wait_for(starts.get(), 2)
                        assert flags == 1 and wake and wake.wake_word_id == "alexa" and wake.audio_bytes > 0
                        assert await until(lambda: len(audio) >= wake.audio_bytes)
                        assert not any(audio), "a verified wake replayed pre-handoff speech"
                finally:
                    mic.close()
    print("ok   -Y: verification uses only owned audio even when the previous owner heard the word")


async def duplex_identify_after_auto_wake(port):
    with tempfile.TemporaryDirectory() as state:
        cap = os.path.join(state, "capture.raw")
        with open(cap, "wb") as f:
            f.write(bytes(1600 * 200))
        with open(os.path.join(state, "config"), "w") as f:
            f.write("wake_sound=auto\neven_volume=off\n")
        with echo("-Y", "127.0.0.1", "-D", "-a", "0", "-W", "0", port=port,
                  extra_env={"HASSMIC_STATE": state, "HASSMIC_CAP": cap}) as (proc, _, log):
            async with esphome_voice(port=port) as (ha, _, _), AsyncTcpClient("127.0.0.1", WYOMING_PORT) as wy:
                identify = next(e.key for e in (await ha.list_entities_services())[0] if e.object_id == "identify")
                await wy.write_event(RunSatellite().event())
                await wy.write_event(Event("ping"))
                await receive(wy, "pong")
                await asyncio.sleep(0.6)
                proc.send_signal(signal.SIGUSR1)
                await receive(wy, "run-pipeline")
                assert await until(lambda: logged(log, "nothing said within", secs=0) and logged(log, "earcon:", secs=0))
                await asyncio.sleep(0.45)  # past the automatic chime's echo tail
                await wy.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
                await wy.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=bytes(RATE * 2)).event())
                with open(cap, "r+b", buffering=0) as f:
                    f.write(tone(16000, 0.05) * 200)
                async with asyncio.timeout(3):
                    while not any((await receive(wy, "audio-chunk")).payload):
                        pass
                after = os.path.getsize(log)
                ha.button_command(identify)
                await sync(ha)
                chunks = [(await receive(wy, "audio-chunk")).payload for _ in range(14)]
                assert logged(log, "earcon:", secs=0, after=after), "Identify did not play"
                assert all(any(chunk) for chunk in chunks), "Identify silenced the duplex microphone after the automatic chime"
                await wy.write_event(AudioStop().event())
                await receive(wy, "played")
    print("ok   -Y -D: the automatic wake chime ends its suppression before a later Identify sound")


async def unmute_during_capture_read(port):
    with tempfile.TemporaryDirectory() as state:
        path = os.path.join(state, "mic")
        os.mkfifo(path)
        with open(os.path.join(state, "config"), "w") as f:
            f.write("mute=on\n")
        with os.fdopen(os.open(path, os.O_RDWR | os.O_NONBLOCK), "wb", buffering=0) as mic:
            with echo("-w", "remote", port=port, extra_env={"HASSMIC_STATE": state, "HASSMIC_CAP": path}):
                try:
                    async with esphome_voice(port=port) as (ha, starts, audio):
                        mute = next(e for e in (await ha.list_entities_services())[0] if e.object_id == "mute")
                        assert starts.empty()
                        tone_half = struct.pack("<hh", 3200, -3200) * 200
                        mic.write(tone_half)
                        # The host's read waits for a full 1600-byte block. Wait for it to have taken the first half.
                        assert await until(lambda: fcntl.ioctl(mic, termios.FIONREAD, bytes(4)) == bytes(4))
                        ha.switch_command(mute.key, False)
                        await sync(ha)
                        assert await asyncio.wait_for(starts.get(), 3) == 3
                        mic.write(bytes(2400))
                        assert await until(lambda: len(audio) >= 1600)
                        assert not any(audio), "the read that straddled unmute sent muted PCM"
                        mic.write(tone_half * 2)
                        assert await until(lambda: any(audio)), "fresh unmuted PCM did not reach ESPHome"
                finally:
                    mic.close()  # release any blocked capture read before echo() stops the process
    print("ok   ESPHome: a capture read started during mute cannot send its samples after unmute")


async def standalone_wyoming_sessions():
    with tempfile.TemporaryDirectory() as tmp:
        capture_path = os.path.join(tmp, "capture.raw")
        keyword = os.path.join(tmp, "keyword")
        samples = struct.pack("<hh", 3200, -3200) * 400
        with open(capture_path, "wb") as f:
            f.write(samples)

        with echo("-P", "wyoming", "-y", "local", "-W", str(PORT + 10), "-a", "0",
                  extra_env={"HASSMIC_CAP": capture_path, "HASSMIC_FAKE_WAKE_CALLBACK": keyword}) as (proc, _, log):
            wait_port(PORT + 10)
            browser = Browser(PORT + 10)
            assert browser.login_with_button(proc)
            assert browser.set(wake_word_in_request="on")["applied"] == 1

            async def ready(client):
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="run-pipeline")

            async def old_capture(client):
                with open(capture_path, "r+b", buffering=0) as f:
                    f.write(samples)
                write_vendor_keyword(keyword, "x")
                assert await until(lambda: not os.path.exists(keyword))  # complete the first capture block
                await vendor_keyword(keyword, log, "a")
                await receive(client, "run-pipeline")
                # A shortened pause can split the replay into 10 ms chunks. Allow the 800 ms lead-in
                # and half a second of capture, regardless of how the stream was packetized.
                received = 0
                while received < 25600 + 16000:
                    pcm = (await receive(client, "audio-chunk")).payload
                    if any(pcm): break
                    received += len(pcm)
                else:
                    raise AssertionError("the first session did not receive the signal")
                with open(capture_path, "r+b", buffering=0) as f:
                    f.write(bytes(len(samples)))
                silent = 0
                for _ in range(100):
                    pcm = (await receive(client, "audio-chunk")).payload
                    silent = 0 if any(pcm) else silent + len(pcm)
                    if silent >= 3200:  # 100 ms of silence before the ownership boundary
                        return
                raise AssertionError("the first session did not go silent")

            async def clean_capture(client):
                proc.send_signal(signal.SIGUSR1)
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "asr"
                audio = bytearray()
                while len(audio) < 28000:
                    audio.extend((await receive(client, "audio-chunk")).payload)
                assert not any(audio), "an earlier session's samples were replayed"
                await reply(client)
                after = os.path.getsize(log)
                await vendor_keyword(keyword, log, "s")
                assert not logged(log, "stop: reply cut", secs=0, after=after)
                await client.write_event(AudioStop().event())
                await receive(client, "played")

            async with AsyncTcpClient("127.0.0.1", PORT) as client:
                await ready(client)
                await old_capture(client)
            async with AsyncTcpClient("127.0.0.1", PORT) as client:
                await ready(client)
                await clean_capture(client)
                await old_capture(client)
                await reply(client)
                await client.write_event(PauseSatellite().event())
                await client.write_event(AudioStop().event())
                await receive(client, "played")
                await ready(client)
                await clean_capture(client)

                await vendor_keyword(keyword, log, "a")
                await receive(client, "run-pipeline")
                await ready(client)  # repeating RunSatellite retains the same active session and keyword pair
                await reply(client)
                after = os.path.getsize(log)
                await vendor_keyword(keyword, log, "s")
                assert logged(log, "stop: reply cut", secs=0, after=after)
                await client.write_event(AudioStop().event())
                await receive(client, "played")
    print("ok   Wyoming: reconnect and pause fence replay and vendor STOP, repeated RunSatellite retains the session")


async def dual_vendor_stop():
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "keyword")
        capture_path = os.path.join(tmp, "capture.raw")
        silent = bytes(1600)
        with open(capture_path, "wb") as f:
            f.write(silent)
        with echo("-Y", "127.0.0.1", "-w", "remote", "-y", "local", "-a", "0", "-W", str(PORT + 10),
                  extra_env={"HASSMIC_FAKE_WAKE_CALLBACK": path, "HASSMIC_CAP": capture_path}) as (proc, play, log):
            wait_port(PORT + 10)
            browser = Browser(PORT + 10)
            assert browser.login_with_button(proc)
            assert browser.set(wake_word_in_request="on")["applied"] == 1
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await vendor_keyword(path, log, "a")  # heard by the vendor engine while ESPHome uses remote wake
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                await reply(client)
                assert await until(lambda: logged(log, "idle -> speaking", secs=0))
                await vendor_keyword(path, log, "s")
                assert not logged(log, "stop: reply cut", secs=0)
                await client.write_event(AudioStop().event())
                await receive(client, "played")
                assert os.path.getsize(play) == RATE * 2 // 5

                assert browser.set(mute="on")["applied"] == 1
                with open(capture_path, "r+b", buffering=0) as f:
                    f.write(struct.pack("<hh", 3200, -3200) * 400)
                await vendor_keyword(path, log, "a")
                assert await mic_chunks_during(client, 0.31) == (0, False, 0)
                with open(capture_path, "r+b", buffering=0) as f:
                    f.write(silent)
                await asyncio.sleep(0.18)  # put the tone entirely before unmute, inside the wake replay window
                assert browser.set(mute="off")["applied"] == 1
                await asyncio.sleep(0.17)  # a local wake just after unmute
                await vendor_keyword(path, log, "d")   # a late callback whose wake ended before unmute
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="run-pipeline")
                proc.send_signal(signal.SIGUSR1)
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "asr"
                audio = bytearray()
                while len(audio) < 36000:
                    audio.extend((await receive(client, "audio-chunk")).payload)
                assert not any(audio), "wake replay included PCM from the muted interval"
                await reply(client)
                after = os.path.getsize(log)
                await vendor_keyword(path, log, "s")
                assert not logged(log, "stop: reply cut", secs=0, after=after), "a muted wake qualified STOP after unmute"
                await client.write_event(AudioStop().event())
                await receive(client, "played")

                await vendor_keyword(path, log, "a")  # a wake accepted for this owner does qualify its STOP
                await receive(client, "run-pipeline")
                await reply(client)
                assert await until(lambda: logged(log, "listening -> speaking", secs=0))
                await vendor_keyword(path, log, "s")
                assert logged(log, "stop: reply cut", secs=0)
                await client.write_event(AudioStop().event())
                await receive(client, "played")
    print("ok   -Y: wake replay and vendor STOP exclude muted history and respect the current owner")


async def dual_wake_arbitration(local_wyoming):
    import arbecho as arb

    net = 2, os.urandom(32)
    modes = ("remote", "local") if local_wyoming else ("local", "remote")
    first = arb.Echo("Echo Kitchen", 16961, 300, net=net, args=("-Y", "127.0.0.1", "-w", modes[0], "-y", modes[1]))
    peer = arb.Echo("Echo Room", 16962, 500, net=net)
    first.end_aborted_run = True
    if local_wyoming:
        keyword = os.path.join(first.state, "keyword")
        first.env["HASSMIC_FAKE_WAKE_CALLBACK"] = keyword
    else:
        first.env.update(HASSMIC_FAKE_AFE="1500:1000000:9999", HASSMIC_FAKE_LISTEN="1")
        with open(os.path.join(first.state, "config"), "w") as f:
            f.write("arbitration_window_auto=off\narbitration_window=150\n")
    try:
        await arb.start((first, peer), arb.HA([first, peer]), login=False)
        wait_port(WYOMING_PORT)
        assert await until(lambda: first.st("arbitration_peers") == 1)
        async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            if local_wyoming:
                assert await until(lambda: peer.st("arbitration_peers") == 0)
                with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as beacons:
                    beacons.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    beacons.bind(("", arb.ARB))
                    beacons.setblocking(False)
                    await client.write_event(RunSatellite().event())
                    await client.write_event(Event("ping"))
                    await receive(client, "pong", reject="run-pipeline")
                    header = b"HMA1\x01" + first.pub()
                    participating = False
                    with contextlib.suppress(BlockingIOError):
                        while not participating:
                            packet = beacons.recv(512)
                            if packet.startswith(header):
                                node_and_flags = packet[len(header) + 8:-16]  # after network ID, before the MAC
                                flags = node_and_flags[1 + node_and_flags[0] + 8:]  # after node and counter
                                participating = not flags or not flags[0] & 1
                    assert participating, "local participation was not announced before acknowledging the handoff"
                # Inject the first eligible vendor wake without waiting for the peer's beacon update.
                write_vendor_keyword(keyword, "x")
                assert await until(lambda: not os.path.exists(keyword))
                write_vendor_keyword(keyword, "a")
                peer.wake()
                _, _, runs = await mic_chunks_during(client, 0.75)
                assert runs + len(peer.starts) == 1
                assert "arbitration: heard it, score" in first.text()
                assert "no other Echo to ask" not in peer.text()
            else:
                assert await until(lambda: peer.st("arbitration_peers") == 1)
                mute = first.by["mute"]

                async def request_during_score():
                    after = len(first.text())
                    first.wake()  # only this Echo heard it
                    assert await until(lambda: "test: front end reading score" in first.text()[after:])
                    await client.write_event(RunSatellite().event())
                    await client.write_event(Event("ping"))
                    await receive(client, "pong", reject="run-pipeline")
                    return after

                async def pause():
                    after = len(first.text())
                    await client.write_event(PauseSatellite().event())
                    await client.write_event(Event("ping"))
                    await receive(client, "pong")
                    assert await until(lambda: "voice: esphome" in first.text()[after:])

                async def check_late_score():
                    assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                    await receive(client, "audio-chunk")
                    detection = len(first.text())
                    await client.write_event(Detection(name="remote wake").event())
                    assert await until(lambda: "front end: listening 1" in first.text()[detection:])
                    active = len(first.text())
                    assert await until(lambda: "wake: front end: voice energy" in first.text()[active:])
                    assert (await mic_chunks_during(client, 0.15))[0] > 0
                    assert "front end: stream stopped" not in first.text()[active:], "a late score stopped the new request's front end"
                    await client.write_event(Event("transcript", {"text": "test"}))
                    assert await until(lambda: "front end: stream stopped" in first.text()[active:])

                after = await request_during_score()
                assert await until(lambda: len(first.starts) == 1)
                assert "no score from the front end within" in first.text()[after:]
                assert not peer.starts
                first.end_pipeline()
                await check_late_score()
                await pause()

                after = await request_during_score()
                first.cli.switch_command(mute.key, True)
                await sync(first.cli)
                assert await until(lambda: "voice: wyoming" in first.text()[after:])
                assert await mic_chunks_during(client, 0.12) == (0, False, 0)
                first.cli.switch_command(mute.key, False)
                await sync(first.cli)
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                assert await until(lambda: "front end: stream stopped" in first.text()[after:])
                assert len(first.starts) == 1 and "arbitration: heard it, score" not in first.text()[after:]
                await pause()

                after = await request_during_score()
                await first.cli.disconnect()
                await check_late_score()
                assert len(first.starts) == 1 and "arbitration: heard it, score" not in first.text()[after:]
    except Exception:
        for e in (first, peer):
            print(f"--- {e.name}\n{e.text()}")
        raise
    finally:
        for e in (first, peer):
            if hasattr(e, "cli"):
                await e.cli.disconnect()
            if hasattr(e, "proc"):
                e.proc.terminate()
                e.proc.wait(5)
            shutil.rmtree(e.state, ignore_errors=True)
    print(f"ok   -Y: {'the first local Wyoming wake competes with paired Echos' if local_wyoming else 'handoff preserves accepted wakes and keeps late score cleanup out of active requests'}")


async def standalone_wake_override(local):
    args = ("-w", "remote", "-y", "local") if local else ("-w", "local", "-y", "remote")
    with echo("-P", "wyoming", *args) as (proc, _, _):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            if local:
                await client.write_event(Event("ping"))
                await receive(client, "pong", reject="run-pipeline")
                proc.send_signal(signal.SIGUSR1)
            stage = (await receive(client, "run-pipeline")).data
            assert stage["start_stage"] == ("asr" if local else "wake"), stage
            await receive(client, "audio-chunk")
    print(f"ok   -P wyoming: -y {'local' if local else 'remote'} overrides -w")


async def dual_lost_follow_up():
    with echo("-Y", "127.0.0.1") as (proc, _, log):
        dashboard = APIClient("127.0.0.1", PORT, None)
        await dashboard.connect(login=True)
        try:
            async with esphome_voice() as (ha, starts, _):
                proc.send_signal(signal.SIGUSR1)
                assert await asyncio.wait_for(starts.get(), 5) == 1
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"continue_conversation": "1"})
                await sync(ha)
                async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                    await client.write_event(RunSatellite().event())
                    await client.write_event(Event("ping"))
                    await receive(client, "pong")
                    assert not logged(log, "voice: wyoming", secs=0)

                    await ha.disconnect()
                    assert logged(log, "voice: wyoming"), "the lost ESPHome follow-up kept voice"
                    assert (await dashboard.device_info()).name == "test-dot"
                    proc.send_signal(signal.SIGUSR1)
                    await receive(client, "run-pipeline")
        finally:
            await dashboard.disconnect()
    print("ok   -Y: losing the voice subscription drops its follow-up while other ESPHome clients stay connected")


async def expect_remote_backoff(starts, audio, log):
    assert await until(
        lambda: logged(log, "pipeline: the run failed before any wake word, the next in 1000 ms", secs=0),
        timeout=0.5,
    ), "the resumed run's error did not trigger backoff"
    after_failure = len(audio)
    await asyncio.sleep(0.25)
    assert len(audio) == after_failure, "capture continued into the failed resumed run"
    assert starts.empty(), "the retry skipped backoff"
    assert await asyncio.wait_for(starts.get(), 5) == 3, "the failed run did not retry"


async def expect_remote_wake_retry(ha, starts, audio, log):
    before = len(audio)
    assert await until(lambda: len(audio) > before), "the resumed run did not start streaming"
    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "wake-provider-unavailable"})
    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(ha)
    await expect_remote_backoff(starts, audio, log)


async def dual_serialized_refusal(old_refused):
    with echo("-Y", "127.0.0.1", "-w", "remote") as (_, _, log):
        old_response, new_response = asyncio.Event(), asyncio.Event()
        runs = 0

        async def respond_start(_flags):
            nonlocal runs
            runs += 1
            if runs == 1:
                await old_response.wait()
                if old_refused: return None
            elif runs == 2:
                await new_response.wait()
                return None
            return 0

        async with esphome_voice(respond_start=respond_start) as (ha, starts, audio):
            try:
                assert await asyncio.wait_for(starts.get(), 5) == 3
                async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                    await client.write_event(RunSatellite().event())
                    await receive(client, "run-pipeline")
                    await client.write_event(PauseSatellite().event())
                    await client.write_event(Event("ping"))
                    await receive(client, "pong")
                    assert logged(log, "voice: esphome")
                    await sync(ha)
                    before = len(audio)
                    await asyncio.sleep(0.1)
                    assert starts.empty() and len(audio) == before, "handback sent a start or audio while awaiting the old response"

                    old_response.set()
                    if not old_refused:
                        await asyncio.sleep(0)
                        await sync(ha)
                        ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                        await sync(ha)
                        assert starts.empty() and len(audio) == before, "the old RUN_START released the replacement"
                        ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                    assert await asyncio.wait_for(starts.get(), 1) == 3
                    assert await until(lambda: len(audio) > before), "the replacement wake run did not start streaming"
                    ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                    await sync(ha)
                    new_response.set()
                    await expect_remote_backoff(starts, audio, log)
                    before = len(audio)
                    assert await until(lambda: len(audio) > before), "the retry did not resume capture"
            finally:
                old_response.set()
                new_response.set()
    print(f"ok   -Y: ESPHome immediately backs off on the serialized wake refusal after old {'refusal' if old_refused else 'acceptance'}")


async def dual_completed_wake_turn():
    with echo("-Y", "127.0.0.1", "-w", "remote") as (_, _, log):
        async with esphome_voice() as (ha, starts, audio):
            assert await asyncio.wait_for(starts.get(), 5) == 3
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
            await sync(ha)
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                assert not logged(log, "voice: wyoming", secs=0), "Wyoming took over a live ESPHome turn"
                before = len(audio)
                assert await until(lambda: len(audio) > before), "ESPHome stopped capture before RUN_END"

                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                await receive(client, "run-pipeline")
                await client.write_event(PauseSatellite().event())
                assert await asyncio.wait_for(starts.get(), 5) == 3
                await expect_remote_wake_retry(ha, starts, audio, log)
    print("ok   -Y: RUN_END hands over without cancelling a completed ESPHome turn")


async def esphome_refused_wake_during_reply():
    with echo("-P", "esphome", "-w", "remote") as (_, play, log), media_server() as base:
        refuse = False

        async def respond_start(_flags):
            return None if refuse else 0

        async with esphome_voice(respond_start=respond_start) as (ha, starts, audio):
            assert await asyncio.wait_for(starts.get(), 3) == 3
            refuse = True
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav?s=3"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            for _ in range(3):
                assert await asyncio.wait_for(starts.get(), 1) == 3
            assert await until(lambda: logged(log, "3 runs failed during the reply", secs=0), timeout=1)
            await sync(ha)
            before = len(audio)
            await asyncio.sleep(0.25)
            assert len(audio) == before and starts.empty(), "the refused wake runs kept the microphone open"
            assert os.path.getsize(play) < 288000, "playback ended before the refusal check"
            refuse = False
            assert await asyncio.wait_for(starts.get(), 4) == 3
            assert os.path.getsize(play) == 288000, "the failed wake starts interrupted playback"
    print("ok   ESPHome: three passive wake refusals stop capture while the spoken reply plays to completion")


async def esphome_wake_errors_before_handoff():
    with echo("-Y", "127.0.0.1", "-w", "remote") as (_, _, log), media_server() as base:
        stops = []
        async with esphome_voice(stops) as (ha, starts, _), AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
            assert await asyncio.wait_for(starts.get(), 3) == 3
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/reply.wav?s=3"})
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
            ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
            assert await asyncio.wait_for(starts.get(), 3) == 3
            await client.write_event(RunSatellite().event())
            await client.write_event(Event("ping"))
            await receive(client, "pong")
            assert not logged(log, "voice: wyoming", secs=0), "Wyoming took voice before playback ended"
            for attempt in range(3):
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "wake-stream-failed"})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                if attempt < 2: assert await asyncio.wait_for(starts.get(), 1) == 3
            assert await until(lambda: logged(log, "3 runs failed during the reply", secs=0), timeout=1)
            await receive(client, "run-pipeline")
            await sync(ha)
            assert not stops, "handover cancelled a run that had already ended"
            await client.write_event(PauseSatellite().event())
            assert await asyncio.wait_for(starts.get(), 2) == 3, "a stale drain blocked handback"
    print("ok   -Y: three wake errors during playback leave no active ESPHome run to cancel at handover")


@contextlib.contextmanager
def staged_spoken_reply():
    wav = wav_bytes(48000, 2)
    prefix_len = 44 + 48000
    release = threading.Event()

    class StagedReply(Handler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Length", str(len(wav)))
            self.end_headers()
            try:
                self.wfile.write(wav[:prefix_len])
                if release.wait(timeout=5): self.wfile.write(wav[prefix_len:])
            except OSError:
                pass

    with media_server(StagedReply) as base:
        try:
            yield base + "/spoken.wav", release, len(wav) - 44
        finally:
            release.set()


async def esphome_overdue_link_during_reply(mode, port):
    wav = wav_bytes(48000, 6.5)

    class LongReply(Handler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Length", str(len(wav)))
            self.end_headers()
            try: self.wfile.write(wav)
            except OSError: pass

    remote = mode != "start acknowledgement"
    args = ("-w", "remote") if remote else ()
    with echo("-P", "esphome", "-W", "0", *args, port=port) as (proc, play, log), media_server(LongReply) as base:
        disconnected, response, finished = asyncio.Queue(), asyncio.Event(), asyncio.Queue()
        stops = []

        async def respond_start(_flags):
            if not remote: await response.wait()
            return 0

        async with esphome_voice(stops, respond_start=respond_start, port=port, disconnected=disconnected) as (ha, starts, _):
            try:
                ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
                if not remote: proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == (3 if remote else 1)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": base + "/long.wav"})
                if remote: ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                if remote:
                    assert await asyncio.wait_for(starts.get(), 3) == 3, "no wake listener started beside playback"
                    entities, _ = await ha.list_entities_services()
                    mute = next(e for e in entities if e.object_id == "mute")
                    ha.switch_command(mute.key, True)
                    assert await until(lambda: stops == [True]), "mute did not cancel the wake listener"
                await asyncio.sleep(5.25)
                assert disconnected.empty() and finished.empty(), "the overdue voice link interrupted the reply"
                if mode == "queued passive wake": ha.switch_command(mute.key, False)
                await sync(ha)
                assert (await asyncio.wait_for(finished.get(), 4)).success, "the long reply did not finish"
                assert os.path.getsize(play) == len(wav) - 44, "the overdue voice link truncated playback"
                reason = "cancelled run did not end" if remote else "start acknowledgement timed out"
                await expect_voice_reset(disconnected, log, reason, timeout=2)
                assert starts.empty(), "the overdue link accepted a replacement before reconnecting"
            finally:
                response.set()
    print(f"ok   ESPHome: overdue {mode} retires the voice link after the long reply plays in full")


async def esphome_mute_during_spoken_reply():
    with echo("-P", "esphome", "-w", "remote") as (_, play, _), staged_spoken_reply() as (url, release, size):
        stops = []
        async with esphome_voice(stops) as (ha, starts, audio):
            entities, _ = await ha.list_entities_services()
            mute = next(e for e in entities if e.object_id == "mute")
            finished = asyncio.Queue()
            remove = ha._get_connection().add_message_callback(finished.put_nowait, (VoiceAssistantAnnounceFinished,))
            try:
                assert await asyncio.wait_for(starts.get(), 3) == 3
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": url})
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await asyncio.wait_for(starts.get(), 3) == 3, "the wake listener did not start alongside the reply"
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
                before = len(audio)
                assert await until(lambda: len(audio) > before), "the wake listener did not receive microphone audio"

                ha.switch_command(mute.key, True)
                assert await until(lambda: stops == [True]), "mute did not cancel the wake listener"
                await sync(ha)
                before = len(audio)
                await asyncio.sleep(0.2)
                assert len(audio) == before and starts.empty(), "mute did not stop microphone capture"
                assert finished.empty(), "muting ended the reply before its server finished sending it"
                release.set()
                assert (await asyncio.wait_for(finished.get(), 4)).success, "muting failed the reply"
                assert os.path.getsize(play) == size, "muting truncated the spoken reply"
                assert len(audio) == before and starts.empty(), "playback completion reopened the muted microphone"
            finally:
                remove()
    print("ok   ESPHome: muting the wake listener preserves the full streamed reply and its success result")


async def esphome_retired_reply_stop(remote, secondary=False):
    args = ("-w", "remote") if remote else ()
    proto_args = ("-Y", "127.0.0.1", "-D") if secondary else ("-P", "esphome")
    with echo(*proto_args, *args) as (proc, play, log), staged_spoken_reply() as (url, _, _):
        os.mkfifo(play)
        speaker = os.open(play, os.O_RDONLY | os.O_NONBLOCK)
        try:
            capacity = fcntl.fcntl(speaker, fcntl.F_SETPIPE_SZ, 4096)
            async with esphome_voice() as (ha, starts, _):
                if not remote: proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == (3 if remote else 1)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": url})
                if remote: ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, None)
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
                assert await until(lambda: int.from_bytes(fcntl.ioctl(speaker, termios.FIONREAD, bytes(4)), sys.byteorder) == capacity)
            assert await until(lambda: logged(log, "speaking -> idle", secs=0))

            async with contextlib.AsyncExitStack() as stack:
                fresh, starts, audio = await stack.enter_async_context(esphome_voice())
                states = []
                fresh.subscribe_states(states.append)
                def media_state(state):
                    return any(isinstance(s, MediaPlayerEntityState) and s.state == state for s in states)
                assert await until(lambda: media_state(MediaPlayerState.PLAYING)), "speaker did not hold the retired reply"
                if not remote: proc.send_signal(signal.SIGUSR2)
                assert await asyncio.wait_for(starts.get(), 3) == (3 if remote else 1)
                fresh.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                await sync(fresh)
                after = os.path.getsize(log)
                states.clear()
                client = None
                if secondary:
                    client = await stack.enter_async_context(AsyncTcpClient("127.0.0.1", WYOMING_PORT))
                    await client.write_event(RunSatellite().event())
                    await client.write_event(Event("ping"))
                    await receive(client, "pong")
                    assert not logged(log, "voice: wyoming", secs=0), "Wyoming took voice before the old reply drained"

                def playback_ended():
                    try:
                        while os.read(speaker, 4096): pass
                    except BlockingIOError:
                        pass
                    return media_state(MediaPlayerState.IDLE)

                assert await until(playback_ended), "the retired reply did not complete its stop marker"
                await sync(fresh)
                before = len(audio)
                if client:
                    assert (await receive(client, "run-pipeline", timeout=1)).data["start_stage"] == "wake"
                    await receive(client, "audio-chunk")
                    assert len(audio) == before and starts.empty(), "the ESPHome wake listener stayed active after handoff"
                else:
                    assert await until(lambda: len(audio) > before), "the retired reply stopped the new microphone"
                    assert starts.empty(), "the retired reply restarted the new passive wake stream"
                    assert not logged(log, "listening -> ", secs=0, after=after), "the retired reply changed the new request's state"
        finally:
            os.close(speaker)
    if secondary: print("ok   -Y: the old subscriber's playback stop releases the new passive listener to Wyoming")
    else: print(f"ok   ESPHome: an old subscriber's playback stop leaves the new {'wake listener' if remote else 'button turn'} capturing")


async def main():
    async def duplex_cases(secondary):
        await one(duplex=False, secondary=secondary)
        await one(duplex=True, secondary=secondary)
        await closed(secondary)
        for remote in (False, True):
            await button(secondary, remote)
            await button_open_reply(secondary, remote)
        await button_open_inactive_reply(secondary, transcript=False)
        await button_open_inactive_reply(secondary, transcript=True)
        await remote_announcement_button(secondary)
        await stop_open_duplex_reply(secondary, session=True)
        await stop_open_duplex_reply(secondary, session=False)
        await stop_open_duplex_reply(secondary, session=False, remote=True)
        await stop_open_duplex_reply(secondary, session=True, remote=True)
        await muted_button_cut(secondary)
        await idle_remote_button(secondary)

    await duplex_cases(True)
    for secondary in (False, True):
        await esphome_idle_remote_button(secondary, cancel=False)
        await esphome_idle_remote_button(secondary, cancel=True)
        await esphome_idle_remote_button(secondary, cancel=True, old_error="duplicate_wake_up_detected")
        await esphome_idle_remote_button(secondary, cancel=False, old_error="no_wake_word")
    await serialized_esphome_button(old_refused=False)
    await serialized_esphome_button(old_refused=False, cancel=True)
    await asyncio.gather(esphome_missing_start_ack(remote=False, port=PORT),
                         esphome_missing_start_ack(remote=True, port=PORT + 4),
                         esphome_cancel_drain_timeout(secondary=False, port=PORT + 5),
                         esphome_queued_end_after_drain(port=PORT + 6),
                         esphome_cancel_drain_timeout(secondary=True, port=PORT + 7),
                         serialized_esphome_button(old_refused=True, port=PORT + 8),
                         esphome_queued_end_after_drain(port=PORT + 9, outcome="mute"),
                         esphome_queued_end_after_drain(port=PORT + 10, outcome="timeout"),
                         esphome_delayed_start_ack(remote=False, port=PORT + 11),
                         esphome_delayed_start_ack(remote=True, port=PORT + 12),
                         esphome_reply_from_retired_subscriber("disconnect", port=PORT + 13),
                         esphome_reply_from_retired_subscriber("unsubscribe", port=PORT + 14),
                         esphome_reply_from_retired_subscriber("ack timeout", port=PORT + 15),
                         esphome_idle_request_timeout(cancelled=True, port=PORT + 16),
                         esphome_idle_request_timeout(cancelled=False, port=PORT + 17),
                         esphome_overdue_link_during_reply("start acknowledgement", port=PORT + 18),
                         esphome_overdue_link_during_reply("cancelled wake listener", port=PORT + 19),
                         esphome_overdue_link_during_reply("queued passive wake", port=PORT + 20),
                         esphome_failed_run_drain(missing_end=True, port=PORT + 21),
                         esphome_failed_run_drain(missing_end=False, port=PORT + 22),
                         verified_wake_at_start(port=PORT + 50, deadline=False),
                         verified_wake_at_start(port=PORT + 51, deadline=True),
                         verified_wake_queued_denoise(port=PORT + 52),
                         verified_barge_in_with_repeated_wake(port=PORT + 55),
                         verified_arbitration_with_repeated_wake(),
                         automatic_chime_suppresses_its_full_echo(port=PORT + 56, seconds=0.65),
                         automatic_chime_suppresses_its_full_echo(port=PORT + 57, seconds=2),
                         automatic_chime_suppresses_its_full_echo(port=PORT + 101, seconds=0.65, denoise=True),
                         verified_wake_during_model_change(port=PORT + 58),
                         transcript_keeps_accepted_wake(port=PORT + 59, spoken="Alexa"),
                         transcript_keeps_accepted_wake(port=PORT + 60, spoken="Echo"),
                         failed_mww_load_with_selection(port=PORT + 61, replace_selection=True),
                         failed_mww_load_with_selection(port=PORT + 62, replace_selection=False),
                         esphome_writer_backlog_cases())
    await esphome_buffered_start_audio()
    for method in ("button", "wake", "mute"):
        await esphome_cancels_before_replacement(method)
    await dual_refusal_while_yielded()
    await dual_esphome_button_startup_error()
    esphome_ignored()
    misconfigured_listener()
    await wyoming_allow_range("127.0.0.0/30", ("127.0.0.1", "127.0.0.2"))
    await wyoming_allow_range("127.0.0.0/255.255.255.252", ("127.0.0.2",))
    for spec in ("0.0.0.0/0", "0.0.0.0/0.0.0.0"):
        await wyoming_allow_range(spec, ("127.0.0.5",), unrestricted=True)
    await consecutive_replies()
    async def standalone_cuts():
        await duplex_cases(False)
        await stopped("stop")
        await stopped("button")
        await stopped("button", remote=True)
        await stopped("button after detection", remote=True)
        await ahead(ended=False)
        await ahead(ended=True)
        await crossing_clip(False)
        await earlier()
        await restarted(press=False)
        await restarted(press=True)

    async def secondary_wake_cases():    # Only one secondary listener can use the fixed Wyoming port at a time.
        await esphome_thinking_timeout(secondary=True, port=PORT + 4, failed_reply=True)
        await verified_wake_after_handoff(port=PORT + 53)
        await duplex_identify_after_auto_wake(port=PORT + 54)
        await mixed_wake_recovers_from_failed_mww(port=PORT + 64)
        await duplex_button_observers(PORT + 85)
        await ahead(False, secondary=True)
        await ahead(True, secondary=True)
        await crossing_clip(True)

    await asyncio.gather(long_wyoming_reply(), secondary_wake_cases(), standalone_cuts(),
                         esphome_barge_in_drains_playing_turn(button=True, port=PORT + 36),
                         esphome_barge_in_drains_playing_turn(button=False, port=PORT + 37),
                         rejected_assist_url(PORT + 78),
                         retry_during_playback_flush(PORT + 79),
                         retry_during_playback_flush(PORT + 89, final_first=True),
                         early_tts_order(PORT + 90, "404 before run end"),
                         early_tts_order(PORT + 91, "404 after run end"),
                         early_tts_order(PORT + 92, "early success"),
                         early_tts_order(PORT + 93, "stop before intent"),
                         early_tts_order(PORT + 94, "stop after intent"),
                         remote_wake_during_tts_retry(PORT + 95, "answer"),
                         remote_wake_during_tts_retry(PORT + 96, "silent"),
                         remote_wake_during_tts_retry(PORT + 97, "button"),
                         remote_wake_during_tts_retry(PORT + 98, "mute"),
                         remote_wake_during_tts_retry(PORT + 99, "muted button"),
                         remote_wake_during_tts_retry(PORT + 100, "listener error"),
                         retry_during_playback_flush(PORT + 81, "early stop"),
                         retry_during_playback_flush(PORT + 82, "late stop"),
                         retry_during_playback_flush(PORT + 83, "button"),
                         successful_final_tts(PORT + 76, intent_first=True),
                         successful_final_tts(PORT + 77, intent_first=False),
                         esphome_deferred_announcement_follow_up("HTTP 404", port=PORT + 38),
                         esphome_deferred_announcement_follow_up("intent-failed", port=PORT + 39),
                         esphome_deferred_announcement_follow_up("stt-no-text-recognized", port=PORT + 40),
                         esphome_deferred_announcement_follow_up("duplicate_wake_up_detected", port=PORT + 41))
    await wyoming_spool_read_failure()
    await wyoming_clip_limit()
    await ping_after_audio_burst()
    await handback_after_audio_burst(disconnect=False)
    await handback_after_audio_burst(disconnect=True)
    await dual_queued_remote_wake()
    await asyncio.gather(active_reply_past_timeout(True, PORT), active_reply_past_timeout(False, PORT + 87),
                         closed_reply_past_timeout(),
                         esphome_streaming_mp3_frames(port=PORT + 23),
                         esphome_wake_during_wav_header(secondary=False, port=PORT + 48),
                         esphome_wyoming_streaming_wav(port=PORT + 45),
                         esphome_button_during_announcement_headers(secure=False, port=PORT + 24),
                         esphome_button_during_announcement_headers(secure=True, port=PORT + 25),
                         esphome_button_during_mdns(port=PORT + 26),
                         esphome_media_http_completion(port=PORT + 29),
                         esphome_announcement_requester_leaves(assist=True, port=PORT + 30),
                         esphome_independent_follow_ups("busy reply", port=PORT + 31),
                         esphome_independent_follow_ups("Assist error", port=PORT + 32),
                         esphome_independent_follow_ups("media stop", port=PORT + 33))
    await paused_playback(secondary=False)
    await paused_playback(secondary=True)
    await pause_standalone_reply(duplex=False)
    await pause_standalone_reply(duplex=True)
    await resume_duplex_reply(soft_mute=False)
    await resume_duplex_reply(soft_mute=True)
    await mute_after_remote_detection(unmute=False)
    await mute_after_remote_detection(unmute=True)
    await reply_error(remote=False)
    await reply_error(remote=True, secondary=True)
    await pause_reply()
    await pause_queued_audio(consecutive=False)
    await pause_queued_audio(consecutive=True)
    await listener_retry()
    await dual_esphome_media()
    await esphome_announcement_routing()
    await asyncio.gather(idle_wyoming_media_interruptions(port=PORT + 88),
                         esphome_unsubscribe_preserves_announcement())
    await esphome_announcement_follow_up_lifetime(disconnect=True)
    await esphome_announcement_follow_up_lifetime(disconnect=False)
    await esphome_speech_supersedes_unbegun_announcement()
    await esphome_announcement_requester_leaves()
    await esphome_announcement_feed_failures()
    await esphome_announcement_playback_failure()
    await asyncio.gather(esphome_wav_announcements(),
                         wyoming_resume_across_clips(secondary=True, port=PORT + 42),
                         wyoming_resume_across_clips(secondary=False, port=PORT + 43))
    await esphome_mp3_read_failure()
    await esphome_media_interrupted_reads()
    await esphome_truncated_media()
    await esphome_voice_sender_scope()
    await dual_streamed_follow_up()
    await failed_assist_reply(feed_failure=True)
    await failed_assist_reply(feed_failure=False)
    await remote_failed_early_tts()
    await remote_failed_early_tts(end_before_failure=True)
    await remote_cut_reply_follow_up()
    for outcome in ("reply", "wake", "announcement follow-up"):
        await esphome_wake_during_reply_flush(outcome)
    await early_stopped_assist_reply()
    await busy_assist_reply()
    await esphome_play_media_during_thinking()
    await asyncio.gather(esphome_announcement_keeps_thinking(secondary=True, port=PORT + 27),
                         esphome_announcement_keeps_thinking(secondary=False, port=PORT + 28))
    await esphome_late_announcement_404(secondary=True, port=PORT + 34)
    await dual_late_wake_at_announcement(port=PORT + 46)
    await asyncio.gather(esphome_wake_during_wav_header(secondary=True, port=PORT + 47),
                         esphome_late_announcement_404(secondary=False, port=PORT + 35))
    await asyncio.gather(esphome_thinking_timeout(secondary=False, port=PORT + 4),
                         esphome_thinking_timeout(secondary=True, failed_announcement=True),
                         esphome_reply_fetch_timeout(port=PORT + 5),
                         unmute_during_capture_read(port=PORT + 49),
                         esphome_thinking_timeout(secondary=False, port=PORT + 44, deferred_announcement=True),
                         gain(PORT + 73), trace(0, PORT + 74), trace(2500, PORT + 75))
    await esphome_failed_follow_up(secondary=False)
    await esphome_failed_follow_up(secondary=True)
    await esphome_failed_streamed_follow_up()
    await esphome_terminal_before_start_ack(refused=False)
    await esphome_terminal_before_start_ack(refused=True)
    for outcome in ("active", "cancelled", "failed"):
        await esphome_active_unsubscribe(outcome)
    await esphome_error_then_reconnect()
    await dual_mute_during_startup()
    await dual()
    await dual_remote_wake()
    await dual_independent_wake()
    await dual_independent_local_wake()
    await dual_replay_boundary()
    await dual_replay_boundary(wake_word_audio=True)
    await standalone_wyoming_sessions()
    await dual_local_cancel_handoff()
    await dual_vendor_stop()
    for local_wyoming in (False, True):
        await dual_wake_arbitration(local_wyoming)
    for local in (False, True):
        await standalone_wake_override(local)
    await dual_lost_follow_up()
    await dual_completed_wake_turn()
    await dual_serialized_refusal(old_refused=False)
    await dual_serialized_refusal(old_refused=True)
    await esphome_refused_wake_during_reply()
    await esphome_wake_errors_before_handoff()
    await esphome_mute_during_spoken_reply()
    await esphome_retired_reply_stop(remote=False)
    await esphome_retired_reply_stop(remote=True)
    await esphome_retired_reply_stop(remote=True, secondary=True)
    await esphome_failed_pending_reply()
    await esphome_retired_downloaded_reply()
    await esphome_reply_waits_for_retired_playback()


if __name__ == "__main__":
    asyncio.run(main())
