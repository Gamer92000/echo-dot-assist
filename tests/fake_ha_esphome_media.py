#!/usr/bin/env python3
"""A play_media that arrives while a request is open waits for it instead of cutting the request's audio, and a
pipeline timeout tells Home Assistant the run is over (issue #519): a resume automation calling play_media right after
the previous answer ended, while the next wake word's request was listening."""
import asyncio, os, signal
from aioesphomeapi import MediaPlayerEntityState, VoiceAssistantEventType as Ev
from esphome_common import check, until, sync, home_assistant, run

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17141, 17142, 17143, 17144, 17145


async def main(e):
    proc, play = e.proc, e.play
    ha = await home_assistant(e)
    cli, mp, va = ha.cli, ha.mp[0], ha.va
    mpstate = lambda: [int(s.state) for s in ha.states if isinstance(s, MediaPlayerEntityState)][-1]
    url = f"http://127.0.0.1:{HTTP_PORT}/long.wav?s=3"

    # play_media 40 ms after the wake word, while the request listens: the request goes on, no audio of the media over
    # it, and the media plays once the request (reply included) is over
    before = os.path.getsize(play); va.started.clear(); proc.send_signal(signal.SIGUSR1)
    await asyncio.wait_for(va.started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    await sync(cli); va.chunks.clear()
    cli.media_player_command(mp.key, media_url=url); await sync(cli); await asyncio.sleep(0.6)
    check(va.chunks.count(1600) >= 3 and os.path.getsize(play) == before and mpstate() != 2,
          f"play_media while listening: the request keeps streaming, nothing played over it ({va.chunks.count(1600)} live blocks, {os.path.getsize(play) - before} bytes)")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "turn on the light"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": f"http://127.0.0.1:{HTTP_PORT}/reply.wav"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await until(lambda: os.path.getsize(play) - before >= 48000, 5)
    check(os.path.getsize(play) - before == 48000 and "-> speaking" in e.log(),
          f"the request's reply played alone ({os.path.getsize(play) - before} bytes)")
    await until(lambda: os.path.getsize(play) - before >= 48000 + 288000, 10)
    got = os.path.getsize(play) - before
    check(48000 + 288000 <= got <= 48000 + 288000 + 24000 and mpstate() == 1,
          f"the media waited for the request and then played whole: {got} bytes, player idle: {mpstate() == 1}")

    # A request whose VAD end came (no audio streaming) and that Home Assistant never finishes: pipeline timeout ends
    # it at Home Assistant too (the abort reaches its run), and the next wake word works
    stopped = va.stopped; stopped.clear(); va.started.clear(); proc.send_signal(signal.SIGUSR1)
    await asyncio.wait_for(va.started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "turn on everything"})
    await until(lambda: "pipeline timeout" in e.log(), 8)
    check("pipeline timeout" in e.log() and stopped == [True],
          f"pipeline timeout: Home Assistant told the run is aborted (stops {stopped})")
    await until(lambda: "thinking -> idle" in e.log(), 2)
    va.started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(va.started.wait(), 5)
    check(True, "the next wake word starts a run after the timeout")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "end of test pipeline"})
    await sync(cli)


run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT), {"HASSMIC_PIPELINE_TIMEOUT": "4"}, log=True)
