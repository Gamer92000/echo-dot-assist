#!/usr/bin/env python3
"""-D (duplex) over Wyoming against build/hassmic-host: the microphone keeps streaming while a reply plays, and the run
ends at audio-stop as before.  Without -D the same reply stops the microphone, which is checked too.  The action
button still cuts a reply with -D (barge-in, a new run), and -D under ESPHome is ignored. With -Y, an allowed Wyoming
peer takes voice between turns while ESPHome keeps its management connection, and gives it back after pause or loss."""
import asyncio, contextlib, os, shutil, signal, socket, subprocess, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from aioesphomeapi import APIClient, VoiceAssistantEventType as Ev
from esphome_common import sync, until
from webclient import wait_port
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
def echo(*args):
    """build/hassmic-host with args, in a folder of its own (state, playback, LEDs, stderr) removed afterwards"""
    tmp = tempfile.mkdtemp()
    state = os.path.join(tmp, "state"); os.mkdir(state)
    with open(os.path.join(state, "config"), "w") as f: f.write("even_volume=off\n")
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
    with echo("-P", "wyoming", "-n", 'Test "Dot"', *(["-D"] if duplex else [])) as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(Event("describe"))
            info = (await receive(client, "info")).data["satellite"]
            assert info["name"] == 'Test "Dot"' and info["active_wake_words"] == ["Alexa"], info
            await client.write_event(RunSatellite().event())
            await asyncio.sleep(0.2)
            proc.send_signal(signal.SIGUSR1)                    # the wake word
            while not RunPipeline.is_type((ev := await asyncio.wait_for(client.read_event(), 5)).type): pass
            assert ev.data["wake_word_name"] == "Alexa"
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


def esphome_ignored():
    """-D is Wyoming only: under ESPHome hassmic says so at start"""
    with echo("-P", "esphome", "-D") as (proc, play, log):
        assert logged(log, "-D: Wyoming only, ignored"), "-D under ESPHome: no word that it is ignored"
        with socket.socket() as sock:
            sock.settimeout(1)
            assert sock.connect_ex(("127.0.0.1", WYOMING_PORT)), "the Wyoming listener needs -Y"
    print("ok   -D under ESPHome: ignored, no Wyoming listener")


async def receive(client, event_type):
    async def read():
        while (ev := await client.read_event()) is not None:
            if ev.type == event_type: return ev
        raise AssertionError(f"connection closed while waiting for {event_type}")
    return await asyncio.wait_for(read(), 5)


@contextlib.asynccontextmanager
async def esphome_voice():
    client = APIClient("127.0.0.1", PORT, None)
    await client.connect(login=True)
    starts = asyncio.Queue()
    audio = bytearray()

    async def start(_conversation, flags, _settings, _phrase):
        starts.put_nowait(flags)
        return 0

    async def stop(_abort): pass
    async def mic(pcm, *_): audio.extend(pcm)

    try:
        client.subscribe_voice_assistant(handle_start=start, handle_stop=stop, handle_audio=mic)
        await sync(client)
        yield client, starts, audio
    finally:
        await client.disconnect()


async def reply(client):
    await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
    await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=b"\1\0" * (RATE // 5)).event())


async def reply_error(remote):
    with echo("-P", "wyoming", "-D", "-w", "remote" if remote else "local") as (proc, play, log):
        async with AsyncTcpClient("127.0.0.1", PORT) as client:
            await client.write_event(RunSatellite().event())
            if not remote:
                await client.write_event(Event("ping"))
                await receive(client, "pong")
                proc.send_signal(signal.SIGUSR1)
            await receive(client, "run-pipeline")
            await reply(client)
            assert await until(lambda: os.path.exists(play) and os.path.getsize(play) > 0)
            if remote:
                await client.write_event(Detection(name="alexa").event())
            await client.write_event(Event("error", {"code": "talk-session-failed"}))

            if not remote:
                assert logged(log, "state: speaking -> idle")
                proc.send_signal(signal.SIGUSR2)
            await receive(client, "run-pipeline")
            before = os.path.getsize(play)
            await reply(client)
            assert await until(lambda: os.path.getsize(play) > before), "the failed reply kept the speaker"
            assert not (await mic_chunks_during(client, 0.1))[1], "the failed reply reported successful playback"
            await client.write_event(AudioStop().event())
            await receive(client, "played")
    print(f"ok   Wyoming reply recovers from an error without audio-stop ({'remote detection' if remote else 'speaking'})")


async def dual():
    with echo("-Y", "127.0.0.1", "-D") as (proc, play, log):
        reader, writer = await asyncio.open_connection("127.0.0.1", WYOMING_PORT, local_addr=("127.0.0.2", 0))
        try:
            assert await asyncio.wait_for(reader.read(1), 2) == b"", "a different source address reached Wyoming"
        finally:
            writer.close()
            await writer.wait_closed()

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

                ha.switch_command(mute.key, True)
                await sync(ha)
                await mic_chunks_during(client, 0.2)          # consume audio already in flight
                assert (await mic_chunks_during(client, 0.3))[0] == 0, "ESPHome mute did not stop Wyoming capture"
                ha.switch_command(mute.key, False)
                await sync(ha)
                await client.write_event(AudioStop().event())
                await receive(client, "played")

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
    print("ok   -Y: peer address, deferred handover, duplex, ESPHome management and mute, disconnect during playback")


async def dual_remote_wake():
    with echo("-Y", "127.0.0.1", "-w", "remote") as (proc, _, log):
        async with esphome_voice() as (ha, starts, ha_audio):
            assert await asyncio.wait_for(starts.get(), 5) == 3, "ESPHome remote wake stream should start"
            async with AsyncTcpClient("127.0.0.1", WYOMING_PORT) as client:
                await client.write_event(RunSatellite().event())
                assert (await receive(client, "run-pipeline")).data["start_stage"] == "wake"
                await receive(client, "audio-chunk")
                await client.write_event(PauseSatellite().event())
                assert await asyncio.wait_for(starts.get(), 5) == 3
                ha.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "wake-word-timeout"})
                await sync(ha)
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


async def main():
    await one(duplex=False)
    await one(duplex=True)
    await button()
    esphome_ignored()
    await reply_error(remote=False)
    await reply_error(remote=True)
    await dual()
    await dual_remote_wake()


if __name__ == "__main__":
    asyncio.run(main())
