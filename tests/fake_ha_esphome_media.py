#!/usr/bin/env python3
"""Home Assistant's side of the ESPHome native API against build/hassmic-host (tests/esphome_common.py), part six: media,
announcements and replies fetched as a request begins (issues #510, #519).  None takes the microphone of a request with
Home Assistant left listening: media waits and plays after it, a "stop" is for it too, an announcement ends the request
and says so.  HASSMIC_PIPELINE_TIMEOUT: the Echo gives a run up after 4 s, not 30."""
import asyncio, os, signal
from aioesphomeapi import MediaPlayerCommand, VoiceAssistantEventType as Ev
from esphome_common import check, until, sync, settled, home_assistant, run, fetches

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17141, 17142, 17143, 17144, 17145
A_WAV = 48000                                               # bytes of /a.wav: 0.5 s


async def main(e):
    ha = await home_assistant(e); cli, va, key = ha.cli, ha.va, ha.mp[0].key
    started, stopped, mic, play = va.started, va.stopped, va.mic, e.play
    http = f"http://127.0.0.1:{HTTP_PORT}"
    size = lambda: os.path.getsize(play)
    ev = lambda t, d=None: cli.send_voice_assistant_event(t, d)
    media = lambda path: cli.media_player_command(key, media_url=http + path)
    asked = lambda path: until(lambda: fetches[path])
    waits = lambda: e.log().count("media: waits for the request to end")
    async def listen():                                     # a request that streams, as Home Assistant reports it
        started.clear(); stopped.clear(); mic.clear()
        e.wake(); await asyncio.wait_for(started.wait(), 5)
        ev(Ev.VOICE_ASSISTANT_RUN_START); ev(Ev.VOICE_ASSISTANT_STT_START)
        await until(lambda: len(mic) > 32000)
    async def streams():                                    # the request is open and its audio flows
        n = len(mic); await asyncio.sleep(0.5); return not stopped and len(mic) > n
    async def over():                                       # Home Assistant heard nothing more and ends the run
        ev(Ev.VOICE_ASSISTANT_STT_VAD_END); ev(Ev.VOICE_ASSISTANT_RUN_END); await sync(cli)
    async def quiet(): await settled(play); await asyncio.sleep(0.3)

    # issue #519's order: play_media just before the wake word, its fetch answered (1.5 s here) once the Echo listens.  Its
    # audio closed the microphone, and Home Assistant listened on for good
    before, n = size(), waits()
    media("/slow.wav?fetched"); await asked("/slow.wav?fetched"); await listen()
    await until(lambda: waits() > n)
    check(await streams() and size() == before, f"media fetched before the wake word: the request goes on, the media waits (stops {stopped}, {size() - before} bytes played)")
    await over(); await until(lambda: size() - before == A_WAV, 6)
    check(size() - before == A_WAV, f"... and plays after it: {size() - before} bytes")
    await quiet()

    # the same with an address that fails, and with the media player's stop meanwhile: nothing to do with the request
    for what, path in (("a failed fetch", "/slow/missing.wav?listening"), ("the media player's stop", "/slow.wav?stopped")):
        before = size(); media(path); await asked(path); await listen()
        if "stop" in what: cli.media_player_command(key, command=MediaPlayerCommand.STOP)
        await asyncio.sleep(1.5)
        check(await streams() and size() == before, f"{what} of media sent before the wake word: the request goes on (stops {stopped})")
        await over(); await quiet()

    # an announcement ends the request, told once, also where its fetch began before the wake word; what Home Assistant
    # still reports of that run does not end the announcement's state
    for what, path in (("sent before", "/slow.wav?announced"), ("sent during", "/a.wav?s=3"), ("as tts.speak sends it, during", "/a.wav?s=3")):
        before = size()
        say = lambda: asyncio.ensure_future(cli.send_voice_assistant_announcement_await_response(http + path, 15, "x"))
        if what == "sent before": ann = say(); await asked(path); await listen()
        elif "tts.speak" not in what: await listen(); ann = say()
        else: await listen(); ann = None; cli.media_player_command(key, media_url=http + path, announcement=True)
        await until(lambda: size() > before); log = len(e.log())
        ev(Ev.VOICE_ASSISTANT_STT_START); ev(Ev.VOICE_ASSISTANT_RUN_END); await sync(cli)
        ok = (await ann).success if ann else await until(lambda: size() - before == 6 * A_WAV)
        await sync(cli)
        check(ok and stopped == [True] and e.log()[log:].count("state:") <= 1,
              f"an announcement {what} the request: played, the run aborted at Home Assistant (stops {stopped}), its leftovers ignored")
        await quiet()

    # it leaves music that waits alone
    before = size(); await listen(); media("/a.wav"); await sync(cli)
    res = await cli.send_voice_assistant_announcement_await_response(http + "/a.wav", 15, "x")
    await until(lambda: size() - before == 2 * A_WAV)
    check(res.success and size() - before == 2 * A_WAV, f"an announcement while music waits: both play ({size() - before} bytes)")
    await quiet()

    # "<wake word>, stop" is for media that waits (an alarm replays its chime as the wake word cuts it) or is still
    # fetched: by the keyword (SIGHUP) as by the transcript.  Nothing cut comes first: a cut counts for 10 s
    for what in ("transcript, fetched", "transcript, waits", "keyword, fetched", "keyword, waits, cut", "transcript, waits, cut"):
        before = size(); path = f"/slow.wav?{what.replace(' ', '')}"; log = len(e.log())
        if "cut" in what: media("/a.wav?s=6"); await until(lambda: size() > before)
        if "fetched" in what: media(path); await asked(path)
        await listen(); await settled(play); before = size()
        if "waits" in what: media("/a.wav"); await sync(cli)
        if "keyword" in what: e.proc.send_signal(signal.SIGHUP); await asyncio.sleep(0.2)
        if "keyword" not in what or "cut" not in what: ev(Ev.VOICE_ASSISTANT_STT_END, {"text": "Stop."})
        await until(lambda: stopped)
        await asyncio.sleep(2 if "fetched" in what else 0.8)
        check(stopped == [True] and size() == before and "stop: the media that waited is not played" in e.log()[log:],
              f'"stop" ({what}): the run cancelled, the media not played (stops {stopped}, {size() - before} bytes)')
        ev(Ev.VOICE_ASSISTANT_RUN_END); await sync(cli)

    # newest wins: an older one still fetched as newer media comes to wait plays neither before nor after it
    before = size(); media("/slow.wav?s=3&older"); await asked("/slow.wav?s=3&older"); await listen()
    media("/a.wav"); await sync(cli); await over()
    await until(lambda: size() - before >= A_WAV); await asyncio.sleep(2); await settled(play)
    check(size() - before == A_WAV, f"newer media while an older one is fetched: the newer alone plays ({size() - before} bytes)")

    # a streamed reply whose first fetch failed is fetched again at TTS_END: media that waits lets it go first
    before = size(); n = len(va.finished); path = "/missing.wav?once"; await listen(); media("/a.wav?s=3"); await sync(cli)
    ev(Ev.VOICE_ASSISTANT_RUN_START, {"url": http + path})
    ev(Ev.VOICE_ASSISTANT_STT_END, {"text": "hello"}); ev(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
    await until(lambda: len(va.finished) > n); await asyncio.sleep(0.6); held = size() == before
    ev(Ev.VOICE_ASSISTANT_TTS_END, {"url": http + path}); ev(Ev.VOICE_ASSISTANT_RUN_END)
    await until(lambda: va.finished[n:] == [False, True])
    await until(lambda: size() - before == 7 * A_WAV, 8)
    check(held and va.finished[n:] == [False, True] and size() - before == 7 * A_WAV,
          f"a reply fetched again while media waits: the reply, then the media ({va.finished[n:]}, {size() - before} bytes)")
    await quiet()

    # a reply still fetched when its run failed: the next request's microphone is not its
    before = size(); path = "/slow.wav?leftover"; await listen()
    ev(Ev.VOICE_ASSISTANT_STT_END, {"text": "hello"}); ev(Ev.VOICE_ASSISTANT_TTS_END, {"url": http + path}); await asked(path)
    ev(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "failed"}); await sync(cli)
    await listen(); await asyncio.sleep(1.2)
    check(await streams() and size() == before, f"a failed run's reply comes during the next request: not played, the request goes on (stops {stopped}, {size() - before} bytes)")
    await over(); await quiet()

    # "pipeline timeout" ends Home Assistant's run too (issue #519), also with the microphone closed: an STT_START out of
    # place puts the Echo there
    await listen(); stopped.clear()
    await until(lambda: stopped, 7)
    check(stopped and stopped[-1] and "pipeline timeout" in e.log(), f"a timeout while the microphone streams: Home Assistant told (stops {stopped})")
    ev(Ev.VOICE_ASSISTANT_RUN_END); await sync(cli)
    stopped.clear(); n = e.log().count("pipeline timeout"); ev(Ev.VOICE_ASSISTANT_STT_START)
    await until(lambda: e.log().count("pipeline timeout") > n, 7); await sync(cli)
    check(stopped == [True], f"a timeout while listening with the microphone closed: Home Assistant told (stops {stopped})")
    await listen(); check(await streams(), "the next wake word starts a request after it")
    # thinking, Home Assistant has the request: not aborted, a reply later than the timeout is still spoken
    stopped.clear(); before = size(); n = e.log().count("pipeline timeout")
    ev(Ev.VOICE_ASSISTANT_STT_END, {"text": "hello"}); await until(lambda: e.log().count("pipeline timeout") > n, 7)
    ev(Ev.VOICE_ASSISTANT_TTS_END, {"url": http + "/a.wav"}); ev(Ev.VOICE_ASSISTANT_RUN_END)
    await until(lambda: size() - before == A_WAV)
    check(not stopped and size() - before == A_WAV, f"a timeout while Home Assistant thinks: its reply still plays (stops {stopped}, {size() - before} bytes)")


run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT), {"HASSMIC_PIPELINE_TIMEOUT": "4"}, log=True)
