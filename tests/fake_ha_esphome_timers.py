#!/usr/bin/env python3
"""Home Assistant's side of the ESPHome native API against build/hassmic-host (tests/esphome_common.py), part two:
timers ringing and what stops them, a new run after an error, the timer that runs next, encryption provisioned by Home Assistant (key, mDNS,
refusals, clearing), the Sendspin pairing token over the keyed link only, the time and zone over the keyed link, noise reduction, LED brightness, the light sensor and the
Echo Show's screen brightness (HASSMIC_FAKE_BACKLIGHT: a model with one)."""
import asyncio, base64, os, re, signal, subprocess, tempfile, time
from datetime import datetime
from aioesphomeapi import NumberInfo, NumberState, SelectInfo, SelectState, SwitchInfo, SwitchState, TextSensorInfo, TextSensorState, BinarySensorInfo, BinarySensorState, SensorInfo, SensorState
from aioesphomeapi import APIClient, MediaPlayerCommand, VoiceAssistantEventType as Ev, VoiceAssistantTimerEventType as Tm, ZERO_NOISE_PSK
from aioesphomeapi.core import InvalidEncryptionKeyAPIError, RequiresEncryptionAPIError
from aioesphomeapi.model import SendspinPairingTokenStatus
from esphome_common import ROOT, check, until, sync, peak, speech, home_assistant, run
from tzdata_file import build as build_tzdata

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17101, 17102, 17103, 17104, 17105


async def main(e):
    proc, state, env, play, mdns, page, conf = e.proc, e.state, e.env, e.play, e.mdns, e.page, e.conf
    echo_log = e.log                    # (an "except ... as e" below unbinds e)
    ha = await home_assistant(e)
    va = ha.va; started, stopped, mic = va.started, va.stopped, va.mic
    handle_start, handle_stop, handle_audio, handle_finished = va.handle_start, va.handle_stop, va.handle_audio, va.handle_finished
    cli, entities, by, states, last, mp = ha.cli, ha.entities, ha.by, ha.states, ha.last, ha.mp
    lauto, lbright = by.get("led_auto_brightness"), by.get("led_brightness")

    # Timers: "Timer ringing" + "Ringing timers" (names) for automations; several at once; a cancel is for another one
    ring, names = by.get("timer_ringing"), by.get("ringing_timers")
    check(isinstance(ring, BinarySensorInfo) and isinstance(names, TextSensorInfo) and int(names.entity_category) == 2
          and last(ring.key, BinarySensorState) is False and last(names.key, TextSensorState) == "",
          "timer entities listed (names: diagnostic), not ringing")
    ringing = lambda: (last(ring.key, BinarySensorState), last(names.key, TextSensorState))
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t1", "tea", 60, 0, False)
    await until(lambda: ringing() == (True, "tea"))
    n = len(states)
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t2", "", 300, 0, False)
    await until(lambda: ringing() == (True, "tea, 5 min"))
    check(ringing() == (True, "tea, 5 min") and not any(isinstance(s, BinarySensorState) and s.key == ring.key and not s.state for s in states[n:]),
          f"a second timer joins the ring, named by its length: {ringing()}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_CANCELLED, "t3", "eggs", 360, 200, False)
    await sync(cli); await asyncio.sleep(0.3)
    check(ringing() == (True, "tea, 5 min"), f"cancelling a timer that still runs leaves the ring alone: {ringing()}")
    # Only an explicit stop ends a ring.  The wake word alone puts it in the background: a pipeline as usual
    started.clear(); stopped.clear(); proc.send_signal(signal.SIGUSR1)       # "wake word"
    await asyncio.wait_for(started.wait(), 5); await asyncio.sleep(0.3)
    check(ringing() == (True, "tea, 5 min"), f"the wake word alone does not stop a ring, it listens: {ringing()}")
    proc.send_signal(signal.SIGHUP)                                            # its "stop": the ring and that pipeline end
    await until(lambda: ringing() == (False, "") and stopped)
    check(ringing() == (False, "") and stopped == [True], f'"<wake word>, stop" stops every timer at once and cancels its pipeline: {ringing()}, stops {stopped}')
    # cancelled, not ended: what Home Assistant still sends of that run (its start, STT_START) leaves the Echo idle, so the
    # next wake word starts a run (ended, the late STT_START put it back to listening with the mic closed)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None); await sync(cli)
    started.clear(); proc.send_signal(signal.SIGUSR1)
    check(await until(started.is_set, 3), "after the dropped run, Home Assistant's late STT_START opens nothing: the next wake word starts a run")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)      # as Home Assistant: after a cancelled run
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)

    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t6", "eggs", 360, 0, False)
    await until(lambda: ringing() == (True, "eggs"))
    started.clear(); proc.send_signal(signal.SIGUSR2)                          # the action button: stops it, no pipeline
    await until(lambda: ringing() == (False, "")); await asyncio.sleep(0.5)
    check(not started.is_set() and ringing() == (False, ""), f"the button only stops a ring: {ringing()}")

    # an engine without the "stop" keyword (microWakeWord): the transcript "Stop." stops it and cancels the run
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t7", "tea", 60, 0, False)
    await until(lambda: ringing() == (True, "tea"))
    started.clear(); stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "what time is it"})
    await sync(cli); await asyncio.sleep(0.3)
    check(ringing() == (True, "tea") and not stopped, f"another question during a ring leaves it ringing: {ringing()}, stops {stopped}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    started.clear(); stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "Stop."})
    await until(lambda: ringing() == (False, "") and stopped)
    check(ringing() == (False, "") and stopped == [True], f'transcript "Stop." stops the ring and cancels the run: {ringing()}, stops {stopped}')
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)     # the next run counts again
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    # the same with the wake word in the transcript ("Wake word in the request"): "Alexa, stop." is "stop"
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t8", "eggs", 60, 0, False)
    await until(lambda: ringing() == (True, "eggs"))
    started.clear(); stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "Alexa, stop."})
    await until(lambda: ringing() == (False, "") and stopped)
    check(ringing() == (False, "") and stopped == [True], f'transcript "Alexa, stop." stops the ring as "Stop." does: {ringing()}, stops {stopped}')
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)

    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t4", "pasta", 600, 0, False)
    await until(lambda: ringing() == (True, "pasta"))
    cli.media_player_command(mp[0].key, command=MediaPlayerCommand.STOP)
    await until(lambda: ringing() == (False, ""))
    check(ringing() == (False, ""), f"the media player's stop stops a ring from Home Assistant: {ringing()}")

    # "Stop ringing" (issue #21): the ring only, not what the media player plays
    stop_btn = by.get("stop_ringing")
    check(stop_btn is not None and not int(stop_btn.entity_category), "Stop ringing button listed, on dashboards (no entity category)")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t8", "pizza", 900, 0, False)
    await until(lambda: ringing() == (True, "pizza"))
    cli.button_command(stop_btn.key)
    await until(lambda: ringing() == (False, ""))
    check(ringing() == (False, ""), f'"Stop ringing" stops a ring from Home Assistant: {ringing()}')

    # timer_stop_any (issue #21): "Stopp den Timer", or anything else said during a ring, stops it and cancels the run
    page.set(timer_stop_any="on")
    check(conf().get("timer_stop_any") == "on", f"any request stops a ring: saved {conf().get('timer_stop_any')}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t9", "tea", 60, 0, False)
    await until(lambda: ringing() == (True, "tea"))
    started.clear(); stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "Stopp den Timer"})
    await until(lambda: ringing() == (False, "") and stopped)
    check(ringing() == (False, "") and stopped == [True], f'with timer_stop_any "Stopp den Timer" stops the ring and cancels the run: {ringing()}, stops {stopped}')
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)     # without a ring: to Home Assistant
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    stopped.clear()
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "what time is it"})
    await sync(cli); await asyncio.sleep(0.3)
    check(not stopped, f"with timer_stop_any and no ring, a request goes on as usual: stops {stopped}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    # the wake word sent too ("Wake word in the request") and nothing after it: "Alexa." is nothing said, not a request
    # that stops the ring; the run ends quietly
    page.set(wake_word_in_request="on")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t10", "rice", 60, 0, False)
    await until(lambda: ringing() == (True, "rice"))
    started.clear(); stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "Alexa."})
    await until(lambda: stopped)
    await asyncio.sleep(0.3)
    check(stopped == [True] and ringing() == (True, "rice"), f'"Alexa." alone with the wake word sent too: run cancelled quietly, the ring goes on: {ringing()}, stops {stopped}')
    proc.send_signal(signal.SIGUSR2); await until(lambda: ringing() == (False, ""))     # the button stops it
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)     # the next run counts again
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    page.set(wake_word_in_request="off")
    page.set(timer_stop_any="off")

    page.set(timer_ring=1)
    check(conf().get("timer_ring") == "1", f"ring time saved: {conf().get('timer_ring')}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t5", "", 90, 0, False)
    await until(lambda: ringing() == (True, "90 s"))
    t0 = time.monotonic(); await until(lambda: ringing() == (False, ""), 5)
    check(ringing() == (False, "") and time.monotonic() - t0 < 3, f"rings out after the ring time: {time.monotonic() - t0:.1f} s")

    # A timer that ends while the Echo answers waits with its sound: the ring's time begins when it is heard, not before
    rings = lambda log=None: sum(int(p) > 6000 for p in re.findall(r"earcon: 5760 samples @ 48000 Hz, peak (\d+)", echo_log() if log is None else log))    # (the wake sound's stand-in: 6000)
    async def answer(s):
        """a reply of S seconds, begun"""
        started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "tell me a story"})
        n = os.path.getsize(play)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": f"http://127.0.0.1:{e.HTTP_PORT}/long.wav?s={s}"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        await until(lambda: os.path.getsize(play) > n)
    finish = lambda id, name: cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, id, name, 60, 0, False)
    idle = lambda: echo_log().count("speaking -> idle")
    n, i = rings(), idle(); await answer(3); finish("u1", "tea")
    await until(lambda: idle() > i, 8)
    # by the log's order: the ring begins within 20 ms of the answer's end, before or after the wait above looks again
    early = rings(echo_log().rpartition("speaking -> idle")[0]) - n
    check(early == 0 and ringing() == (True, "tea"), f"a timer that ends in an answer longer than its ring time makes no sound in it, and counts as ringing: {early}, {ringing()}")
    t0 = time.monotonic(); await until(lambda: rings() > n, 2)
    check(rings() > n, "it rings once the answer is over")
    await until(lambda: ringing() == (False, ""), 5)
    check(rings() > n and ringing() == (False, "") and 0.8 < time.monotonic() - t0 < 3, f"for its ring time: {time.monotonic() - t0:.1f} s")

    i = idle(); await answer(3); finish("u2", "tea"); await until(lambda: ringing()[0])
    n = rings(); cli.button_command(by["stop_ringing"].key); await until(lambda: idle() > i, 8); await asyncio.sleep(0.5)
    check(rings() == n and ringing() == (False, ""), f"one stopped during the answer stays stopped: {rings() - n}, {ringing()}")

    # Home Assistant's media is no answer: a radio plays for hours, and the ring sounds over it at once
    n, i, size = rings(), idle(), os.path.getsize(play)
    cli.media_player_command(mp[0].key, media_url=f"http://127.0.0.1:{e.HTTP_PORT}/long.wav?s=6")
    await until(lambda: os.path.getsize(play) > size); finish("m1", "tea"); await until(lambda: rings() > n, 2)
    check(rings() > n and idle() == i, f"a timer that ends while media plays rings over it: {rings() - n}")
    await until(lambda: ringing() == (False, ""), 4)
    check(ringing() == (False, "") and idle() == i, f"and rings out before the media is over: {ringing()}")
    await until(lambda: idle() > i, 8)

    page.set(timer_ring=2); n = rings(); finish("u3", "tea"); await until(lambda: rings() > n)
    i = idle(); await answer(3); await until(lambda: ringing() == (False, ""), 3.5)
    check(ringing() == (False, "") and idle() == i, f"a ring heard before the answer gets no more time by it: {ringing()}")
    n = rings(); await until(lambda: idle() > i, 8); await asyncio.sleep(0.5)
    check(rings() == n, "and does not come back after it")

    n = rings(); finish("u4", "tea"); await until(lambda: rings() > n)
    i = idle(); await answer(3); finish("u5", "eggs"); await until(lambda: idle() > i, 8); n = rings()
    await until(lambda: rings() > n, 2)
    check(rings() > n and ringing() == (True, "tea, eggs"), f"a second timer that ends in the answer rings after it, with the first: {ringing()}")
    await until(lambda: ringing() == (False, ""), 5); check(ringing() == (False, ""), "and they ring out")

    page.set(timer_ring=0); i = idle(); await answer(3); finish("u6", "tea"); await until(lambda: idle() > i, 8); n = rings()
    await until(lambda: rings() >= n + 6, 5)
    check(rings() >= n + 6 and ringing() == (True, "tea"), "ring time 0: it rings after the answer until it is stopped")
    cli.button_command(by["stop_ringing"].key); await until(lambda: ringing() == (False, ""))
    check(ringing() == (False, ""), "and the stop ends it")
    page.set(timer_ring=60)

    # cleared first: still set from the run before, the wait returned at once and the error reached an idle Echo (CI)
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized", "message": "nothing heard"})
    await sync(cli)
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    check(True, "new pipeline after an error")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)

    # Running timers, for a display elsewhere (an Assist timer is no entity): "Next timer" is when the one that ends
    # first ends, beside its name and the length it was set for; unknown while none runs, paused ones left out
    nxt, nname, nlen = by.get("next_timer"), by.get("next_timer_name"), by.get("next_timer_length")
    check(isinstance(nxt, TextSensorInfo) and nxt.device_class == "timestamp" and isinstance(nname, TextSensorInfo)
          and isinstance(nlen, SensorInfo) and nlen.device_class == "duration" and nlen.unit_of_measurement == "s"
          and not int(nxt.entity_category) and not int(nname.entity_category) and not int(nlen.entity_category),
          "next timer entities listed, on dashboards: a timestamp, a name, a length in seconds")
    latest = lambda k, t: ([x for x in states if isinstance(x, t) and x.key == k] or [None])[-1]
    def upcoming():                     # (seconds until it ends, name, length), or None while unknown
        e, n, l = latest(nxt.key, TextSensorState), latest(nname.key, TextSensorState), latest(nlen.key, SensorState)
        if e is None or n is None or l is None: return "not sent"
        if e.missing_state or n.missing_state or l.missing_state: return None if e.missing_state == n.missing_state == l.missing_state else "mixed"
        return round(datetime.fromisoformat(e.state).timestamp() - time.time()), n.state, l.state
    near = lambda left, name, total: (lambda u: isinstance(u, tuple) and abs(u[0] - left) <= 2 and u[1:] == (name, total))(upcoming())
    check(upcoming() is None, f"no timer: the next one unknown: {upcoming()}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t20", "pasta", 600, 600, True)
    await until(lambda: near(600, "pasta", 600))
    check(near(600, "pasta", 600), f"a timer started: it ends in 10 min, named, its length: {upcoming()}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t21", "", 120, 120, True)
    await until(lambda: near(120, "", 120))
    check(near(120, "", 120), f"a shorter one started beside it is next, without a name: {upcoming()}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_UPDATED, "t21", "", 120, 100, False)
    await until(lambda: near(600, "pasta", 600))
    check(near(600, "pasta", 600), f"paused, it is left out: the other is next: {upcoming()}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_UPDATED, "t21", "", 120, 100, True)
    await until(lambda: near(100, "", 120))
    check(near(100, "", 120), f"resumed, it ends with what was left when it paused: {upcoming()}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_UPDATED, "t20", "pasta", 600, 60, True)
    await until(lambda: near(60, "pasta", 600))
    check(near(60, "pasta", 600), f"time taken off the other makes it next, its length as it was set: {upcoming()}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_CANCELLED, "t20", "pasta", 600, 50, True)
    await until(lambda: near(100, "", 120))
    check(near(100, "", 120) and ringing() == (False, ""), f"cancelled: the other is next, nothing rings: {upcoming()}, {ringing()}")
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t21", "", 120, 0, False)
    await until(lambda: upcoming() is None and ringing() == (True, "2 min"))
    check(upcoming() is None and ringing() == (True, "2 min"), f"finished: it rings, none runs: {upcoming()}, {ringing()}")
    proc.send_signal(signal.SIGUSR2); await until(lambda: ringing() == (False, ""))     # the button stops it
    # one Home Assistant never finishes (it restarted and forgot it) goes 10 s after its end
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t22", "lost", 60, 1, True)
    await until(lambda: near(1, "lost", 60))
    check(near(1, "lost", 60), f"a timer about to end is next: {upcoming()}")
    t0 = time.monotonic(); await until(lambda: upcoming() is None, 17)
    check(upcoming() is None and 9 < time.monotonic() - t0 < 15 and ringing() == (False, ""),
          f"never finished: forgotten 10 s after its end, without a ring: {upcoming()} after {time.monotonic() - t0:.1f} s")
    # a full table (8) makes room with a paused one, never with the one that ends first, though it is the oldest
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t30", "soon", 300, 300, True)
    for i in range(7): cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, f"t3{i + 1}", f"p{i}", 900, 900, False)
    cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_STARTED, "t38", "later", 600, 600, True)
    await sync(cli)
    check(near(300, "soon", 300), f"a ninth timer: a paused one makes room, the next stays: {upcoming()}")
    for i in range(9): cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_CANCELLED, f"t3{i}", "", 0, 0, False)
    await until(lambda: upcoming() is None)
    check(upcoming() is None, f"all cancelled: none runs: {upcoming()}")

    # Encryption, in the order Home Assistant runs it: plaintext connection, DeviceInfo says "supported, provisionable",
    # key sent over a zero-PSK Noise connection, then only that key gets in.
    info = await cli.device_info()
    check(info.api_encryption_supported and info.api_encryption_provisionable, "device info: encryption supported and provisionable")
    check("api_encryption_supported=Noise_NNpsk0" in open(mdns).read() and "api_encryption=" not in open(mdns).read(), "mDNS without a key: api_encryption_supported only")
    key = base64.b64encode(os.urandom(32))
    check(page.state().get("ha_key") == {"keyed": 0, "refused": False}, f"page: no key, nothing refused: {page.state().get('ha_key')}")
    # Home Assistant before 2026.8 sends the key over its plaintext link (issue #310): refused, and the page says so,
    # but only for a link of Home Assistant's (subscribed to states), not for anyone who connects and asks
    other = APIClient("127.0.0.1", PORT, None); await asyncio.wait_for(other.connect(login=True), 5)
    check(await asyncio.wait_for(other.noise_encryption_set_key(key), 5) is False and page.state()["ha_key"]["refused"] is False,
          "a plaintext key from a link that never subscribed: refused, not Home Assistant's")
    await other.disconnect()
    check(await asyncio.wait_for(cli.noise_encryption_set_key(key), 5) is False, "key refused over plaintext")
    check(page.state()["ha_key"] == {"keyed": 0, "refused": True}, f"page: Home Assistant's plaintext key refused: {page.state()['ha_key']}")
    await until(lambda: "Home Assistant before 2026.8" in echo_log(), 3)
    check(echo_log().count("Home Assistant before 2026.8 sends the key that way") == 2, "log: names Home Assistant before 2026.8, once for each of the two links")
    try:
        bad = APIClient("127.0.0.1", PORT, None, noise_psk=base64.b64encode(os.urandom(32)).decode()); await asyncio.wait_for(bad.connect(), 5); ok = False
    except InvalidEncryptionKeyAPIError as e: ok = e.received_name == "echo-dot"
    check(ok, "a random key before provisioning: invalid key, server hello names the device")
    prov = APIClient("127.0.0.1", PORT, None, noise_psk=ZERO_NOISE_PSK)
    await asyncio.wait_for(prov.connect(), 5)
    st = await asyncio.wait_for(prov.sendspin_pairing_token(), 5)
    check(st.status == SendspinPairingTokenStatus.ENCRYPTION_REQUIRED and st.token == "", f"Sendspin token over the zero PSK, before a key: {st.status!r}")
    check(await asyncio.wait_for(prov.noise_encryption_set_key(key), 5) is True, "key accepted over the zero-PSK connection")
    await prov.disconnect()
    check(open(os.path.join(state, "api_key")).read().strip() == key.decode() and oct(os.stat(os.path.join(state, "api_key")).st_mode & 0o777) == "0o600",
          "key stored in state/api_key, mode 600")
    check("api_encryption=Noise_NNpsk0" in open(mdns).read(), "mDNS service file rewritten: api_encryption")
    check(page.state()["ha_key"] == {"keyed": 1, "refused": False}, f"page: keyed, the warning gone: {page.state()['ha_key']}")
    try: await asyncio.wait_for(cli.device_info(), 3); ok = False
    except Exception: ok = True
    check(ok, "the plaintext connection from before is closed on its next request")
    for psk, err, what in ((None, RequiresEncryptionAPIError, "plaintext"), (ZERO_NOISE_PSK, InvalidEncryptionKeyAPIError, "zero PSK")):
        try: c = APIClient("127.0.0.1", PORT, None, noise_psk=psk); await asyncio.wait_for(c.connect(), 5); ok = False
        except err: ok = True
        check(ok, f"with a key: {what} connection refused ({err.__name__})")

    open(os.path.join(state, "country"), "w").write("NL\n")           # the Wi-Fi's (apcountry.c's HASSMIC_FAKE_COUNTRY)
    enc = APIClient("127.0.0.1", PORT, None, noise_psk=key.decode(), timezone="Europe/Berlin")
    await asyncio.wait_for(enc.connect(login=True), 5)
    info = await enc.device_info()
    check(info.name == "echo-dot" and info.api_encryption_supported and not info.api_encryption_provisionable, "encrypted: device info, no longer provisionable")
    ent3, _ = await enc.list_entities_services()
    check(len(ent3) == len(entities), "encrypted: entities listed")
    # the Sendspin token, which Home Assistant hands Music Assistant to pair with: over the keyed link only
    st = await asyncio.wait_for(enc.sendspin_pairing_token(), 5)
    want = subprocess.run([f"{ROOT}/build/hassmic-host", "-T"], env=env, capture_output=True, text=True).stdout.strip()
    check(st.status == SendspinPairingTokenStatus.OK and st.token == want and want.startswith("SP:0"), "encrypted: Sendspin token handed out, the one of `hassmic -T`")
    # the time: asked of Home Assistant over the keyed link only (aioesphomeapi answers it), handed to root
    clock = os.path.join(state, "clock")
    check(not os.path.exists(clock), "no time taken from the plaintext connection before the key")
    # Home Assistant's home location, as HA answers a device's subscription to zone.home's attributes: Cologne; one packet with the states' subscription,
    # as Home Assistant's manager sends it (the time is asked on that, zone.home's answer comes after it)
    home = {"latitude": "50.9375", "longitude": "6.9603"}; subs = []
    def on_sub(entity, attribute):
        subs.append((entity, attribute))
        if entity == "zone.home" and attribute in home: enc.send_home_assistant_state(entity, attribute, home[attribute])
    est = []
    enc.subscribe_home_assistant_states_and_services(on_state=est.append, on_service_call=lambda c: None, on_state_sub=on_sub, on_state_request=lambda e, a: None)
    for _ in range(30):
        if os.path.exists(clock): break
        await asyncio.sleep(0.1)
    tok = next(x for x in ent3 if x.object_id == "sendspin_pairing_token")
    await sync(enc)
    got = [x.state for x in est if isinstance(x, TextSensorState) and x.key == tok.key]
    check(got == [want], f"encrypted: the \"Sendspin pairing token\" sensor's state is the token, to this subscriber ({len(got)} states)")
    try: t, at = open(clock).read().split(); t = int(t)
    except (OSError, ValueError): t, at = 0, ""
    boot = time.clock_gettime(time.CLOCK_BOOTTIME)
    check(abs(t - time.time()) <= 2 and re.fullmatch(r"\d+\.\d\d", at) and 0 <= boot - float(at) < 5,
          f"keyed link: Home Assistant's time in state/clock for root, with the boot clock as /proc/uptime words it: {t} {at}")
    # and its zone, sent as its rule: the zone of that rule in the country of Home Assistant's home (Cologne: DE; the
    # Wi-Fi's NL is 50 km away, not near: the location wins) of a bionic tzdata built from Python's, for root, and in
    # state/zone as known, for the language; the page says it (tz_ref.py and geo_ref.py check the names and places)
    await until(lambda: len(subs) >= 2, 3)
    check(sorted(a for e_, a in subs if e_ == "zone.home") == ["latitude", "longitude"], f"keyed link: zone.home's latitude and longitude subscribed: {subs}")
    def read(f):
        try: return open(os.path.join(state, f)).read()
        except OSError: return ""
    await until(lambda: read("zone") == "Europe/Berlin home DE DE NL\n" and read("timezone"), 3)     # clock.c's zone thread writes both
    check(read("timezone") == "Europe/Berlin\n" and read("zone") == "Europe/Berlin home DE DE NL\n",
          f"keyed link: Home Assistant's rule as the zone of its home's country, in state/timezone for root and state/zone: {read('timezone')!r} {read('zone')!r}")
    z = page.state()["zone"]
    check(z == {"zone": "Europe/Berlin", "how": "home", "country": "DE", "home": "DE", "wifi": "NL", "language": "de"}, f"the page: what Automatic stands on: {z}")
    # (the line comes after state/zone, through the log's reader process: waited for, never read in the same breath)
    await until(lambda: "of the country of Home Assistant's home location, DE" in echo_log(), 5)
    # (what each line says, its stamp left off: "boot+146.960" holds "6.96", and failed CI on a run that was fine)
    said = re.sub(r"(?m)^(boot\+[0-9.]+|\d{4}-\d\d-\d\d [0-9:.]+Z) ", "", echo_log())
    check("of the country of Home Assistant's home location, DE" in said and not any(c in said for c in ("50.93", "6.96")),
          "the log names the country, never the home's coordinates")
    # the first zone written was already the home's (the zone waited for zone.home's answer after the time's): one line
    check(echo_log().count("time zone: Europe/") == 1 and "Amsterdam" not in echo_log(), f"one zone worked out at the start, not first without the home: {re.findall(r'time zone: Europe/.*', echo_log())}")
    # moved to Herzogenrath, on the Dutch border: the Wi-Fi's NL is near, and decides
    def move(lat, lon):
        home.update(latitude=lat, longitude=lon)
        for a in ("latitude", "longitude"): enc.send_home_assistant_state("zone.home", a, home[a])
    move("50.8706", "6.0947")
    await until(lambda: read("zone") == "Europe/Amsterdam wifi NL DE NL\n", 3)
    check(read("zone") == "Europe/Amsterdam wifi NL DE NL\n", f"on a border, the Wi-Fi's country there decides: {read('zone')!r}")
    # no location (0, 0: Home Assistant's when none was set) and no country: the zone known before stays known, though
    # it is the one a guess gives for that rule
    open(os.path.join(state, "country"), "w").write("")
    move("0.0", "0.0"); await asyncio.sleep(1)
    check(read("zone").startswith("Europe/Amsterdam wifi NL "), f"no location, no country: the zone known before stays: {read('zone')!r}")
    # the location back, no Wi-Fi country: the home's
    move("50.9375", "6.9603")
    await until(lambda: read("zone") == "Europe/Berlin home DE DE -\n", 3)
    check(read("zone") == "Europe/Berlin home DE DE -\n", f"the location back: its country's zone: {read('zone')!r}")
    # a Home Assistant that sends the zone as numbers alone (GetTimeResponse field 3, ParsedTimezone; ESPHome 2026.9
    # deprecated field 2, the text): London's rule, without its names GMT/BST also Lisbon's and the Canaries'; the
    # home's DE has no zone of it, the Wi-Fi's GB does.  aioesphomeapi sends both, so the message is made here and sent
    # on the keyed link as an answer of its own (hassmic asks again only on a subscription or 6 h on: none crosses it)
    from aioesphomeapi.api_pb2 import GetTimeResponse, ParsedTimezone, DSTRule
    from aioesphomeapi.posix_tz import parse_posix_tz
    open(os.path.join(state, "country"), "w").write("GB\n")
    pz = parse_posix_tz("GMT0BST,M3.5.0/1,M10.5.0")
    rule = lambda r: DSTRule(time_seconds=r.time_seconds, day=r.day, type=int(r.type), month=r.month, week=r.week, day_of_week=r.day_of_week)
    msg = GetTimeResponse(epoch_seconds=int(time.time()), parsed_timezone=ParsedTimezone(std_offset_seconds=pz.std_offset_seconds,
                          dst_offset_seconds=pz.dst_offset_seconds, dst_start=rule(pz.dst_start), dst_end=rule(pz.dst_end)))
    enc._connection.send_messages((msg,))
    # both files: hassmic writes state/zone, then state/timezone (clock.c), and the second came late under load (CI)
    await until(lambda: read("zone").startswith("Europe/London ") and read("timezone") == "Europe/London\n", 5)
    check(read("timezone") == "Europe/London\n" and read("zone") == "Europe/London wifi GB DE GB\n",
          f"field 3 alone: its numbers matched, the Wi-Fi's GB tells London from Lisbon: {read('timezone')!r} {read('zone')!r}")
    await until(lambda: "time zone: Home Assistant's, Europe/London (<+00>0<+01>-1,M3.5.0/1,M10.5.0)" in echo_log(), 5)
    check("time zone: Home Assistant's, Europe/London (<+00>0<+01>-1,M3.5.0/1,M10.5.0)" in echo_log(), "the log gives the rule as made of the numbers")
    open(os.path.join(state, "country"), "w").write("")
    started.clear(); mic.clear()
    enc.subscribe_voice_assistant(handle_start=handle_start, handle_stop=handle_stop, handle_audio=handle_audio, handle_announcement_finished=handle_finished)
    await sync(enc); proc.send_signal(signal.SIGUSR1)
    await asyncio.wait_for(started.wait(), 5); await until(lambda: len(mic) > 16000)
    check(len(mic) > 16000, f"encrypted: mic audio streamed: {len(mic)} bytes")
    enc.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(enc)
    page.set(noise_reduction="medium", wake_word_in_request="on")
    check(conf().get("noise_reduction") == "medium", f"noise reduction set to medium and persisted: {conf()}")
    log_at = len(echo_log())
    started.clear(); mic.clear(); proc.send_signal(signal.SIGUSR1)
    await asyncio.wait_for(started.wait(), 5); await speech(mic); pk = peak(mic)
    check(len(mic) > 16000 and len(mic) % 320 == 0 and 8000 < pk <= 29100,
          f"with noise reduction: mic audio streamed in whole 10 ms frames at speech level: {len(mic)} bytes, peak {pk}")
    # RNNoise at a Dot 2's cost (HASSMIC_FAKE_DENOISE_US): its warm-up (1 s) and the replay of the wake word in the
    # request (0.7 s) took ~0.3 s in one block of the capture thread, and the mixer dropped audio after the word
    # (issue #261); spread over the blocks behind it, none is held long (the line from 100 ms: CI's load gets 50)
    await until(lambda: "the ring's audio caught up" in echo_log()[log_at:], 5)
    held = [int(x) for x in re.findall(r"capture: a block took (\d+) ms", echo_log()[log_at:])]
    check("the ring's audio caught up" in echo_log()[log_at:] and max(held, default=0) < 150,
          f"with noise reduction: warm-up and replay spread over the capture's blocks, none held long: {held}")
    enc.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(enc)
    page.set(noise_reduction="off", wake_word_in_request="off")
    before = os.path.getsize(play)
    res = await enc.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/a.wav", 15, "x")
    check(res.success and os.path.getsize(play) - before == 48000, "encrypted: announcement played")
    # adb over Wi-Fi (issue #130): no entity, and Home Assistant's key alone does not open it: the settings page does,
    # with a press of the action button (fake_web.py).  Closing is taken from anyone with the key.
    adb_req = os.path.join(state, "adb-request")
    enc.switch_command(22, True); await sync(enc); await asyncio.sleep(0.3)         # KEY_ADB_WIFI, as proto_esphome.c
    check(not os.path.exists(adb_req), "keyed link: opening adb over Wi-Fi refused, nothing asked of root")
    enc.switch_command(22, False); await sync(enc)
    check(open(adb_req).read() == "0\n" if os.path.exists(adb_req) else False, "keyed link: closing adb over Wi-Fi asked of root")
    os.unlink(adb_req)

    check(await asyncio.wait_for(enc.noise_encryption_set_key(b""), 5) is True and not os.path.exists(os.path.join(state, "api_key")),
          "empty key from the keyed connection clears it (Home Assistant deleting the device)")
    check("api_encryption_supported=" in open(mdns).read(), "mDNS back to api_encryption_supported")
    await enc.disconnect()
    c = APIClient("127.0.0.1", PORT, None); await asyncio.wait_for(c.connect(login=True), 5)
    check((await c.device_info()).api_encryption_provisionable, "plaintext accepted again, provisionable again")
    st3 = []; c.subscribe_states(st3.append)
    last3 = lambda k, t: ([x.state for x in st3 if isinstance(x, t) and x.key == k] or [None])[-1]
    c.number_command(lbright.key, 30)
    await until(lambda: last3(lbright.key, NumberState) == 30 and last3(lauto.key, SwitchState) is False
                and conf().get("led_brightness") == "30")
    check(last3(lbright.key, NumberState) == 30 and last3(lauto.key, SwitchState) is False, "a fixed LED level switches auto brightness off")
    check(conf().get("led_auto_brightness") == "off" and conf().get("led_brightness") == "30", f"LED brightness kept in the settings file: {conf()}")
    c.switch_command(lauto.key, True)
    await until(lambda: last3(lauto.key, SwitchState) is True and conf().get("led_auto_brightness") == "on")
    check(last3(lauto.key, SwitchState) is True and conf().get("led_auto_brightness") == "on", "auto brightness switched on again")
    # A feature switched on the page closes the link; Home Assistant comes back and lists entities again
    async def relist(old):
        try: await old.disconnect()
        except Exception: pass
        n = APIClient("127.0.0.1", PORT, None); await asyncio.wait_for(n.connect(login=True), 5)
        es, _ = await n.list_entities_services(); sts = []; n.subscribe_states(sts.append); await sync(n)
        return n, {x.object_id: x for x in es}, sts
    # the light sensor: switched on, the illuminance entity, sent on a real change, not on flicker
    page.set(light_sensor="on")
    c, cby, st3 = await relist(c)
    lux = cby.get("illuminance")
    check(isinstance(lux, SensorInfo) and lux.device_class == "illuminance" and lux.unit_of_measurement == "lx" and int(lux.state_class) == 1
          and conf().get("light_sensor") == "on", "light sensor switched on on the page: illuminance listed, kept in the settings file")
    await until(lambda: last3(lux.key, SensorState) is not None)
    def lux_to(v):
        with open(env["HASSMIC_LUX"], "w") as f: f.write(f"{v}\n")
    # flicker of 12 % (a 24-27 lx room sent every swing, forum 2026-12-23) and a lone 0 for a second: neither goes out
    # (luxfilt.h: the median of 5 s, then 20 %, at least 2 lx); the sensor is read once a second
    for v in (75, 67, 75, 67): lux_to(v); await asyncio.sleep(1.1)
    lux_to(0); await asyncio.sleep(1.1); lux_to(67); await asyncio.sleep(2.2)
    lux_to(150)
    await until(lambda: last3(lux.key, SensorState) == 150)
    sent = [x.state for x in st3 if isinstance(x, SensorState) and x.key == lux.key]
    check(sent == [67, 150], f"illuminance from the sensor file, sent on a real change, not on flicker or a lone 0: {sent}")

    # The Echo Show's backlight (issue #126): stock's "Adaptive brightness", the level without it, the curve's adjustment
    # with it.  Into state/config, which root's main.sh backlight sets as Android's settings (tests/unit/backlight_test.py)
    sa, sl, sj = (cby.get(k) for k in ("adaptive_brightness", "screen_brightness", "adaptive_brightness_adjustment"))
    check(isinstance(sa, SwitchInfo) and isinstance(sl, NumberInfo) and (sl.min_value, sl.max_value) == (1, 100) and sl.unit_of_measurement == "%"
          and isinstance(sj, NumberInfo) and (sj.min_value, sj.max_value) == (-100, 100), "screen brightness entities listed")
    await until(lambda: last3(sl.key, NumberState) is not None and last3(sj.key, NumberState) is not None)
    check((last3(sa.key, SwitchState), last3(sl.key, NumberState), last3(sj.key, NumberState)) == (False, 47, 0),
          "manual at 47 % by default (setting 120, what the Shows ran at)")
    c.switch_command(sa.key, True); c.number_command(sj.key, 35); c.number_command(sl.key, 150)
    await until(lambda: conf().get("screen_brightness_auto") == "on" and conf().get("screen_brightness_adjust") == "35"
                and conf().get("screen_brightness") == "100")
    check((conf().get("screen_brightness_auto"), conf().get("screen_brightness_adjust"), conf().get("screen_brightness")) == ("on", "35", "100"),
          f"Home Assistant's commands in the settings file for root, the level clamped: {conf()}")
    await until(lambda: last3(sl.key, NumberState) == 100)
    check((last3(sa.key, SwitchState), last3(sl.key, NumberState), last3(sj.key, NumberState)) == (True, 100, 35), "and shown back")
    c.number_command(sl.key, 0)
    await until(lambda: conf().get("screen_brightness") == "1")
    check(conf().get("screen_brightness") == "1", "a level of 0 from Home Assistant is 1 %: never a black screen")
    page.set(screen_brightness_auto="off")
    await until(lambda: last3(sa.key, SwitchState) is False)
    check(last3(sa.key, SwitchState) is False and conf().get("screen_brightness_auto") == "off", "switched off on the page: Home Assistant follows")
    ps = {x["name"]: x for x in page.state()["settings"]}
    check(all(k in ps for k in ("screen_brightness_auto", "screen_brightness", "screen_brightness_adjust")), "on the settings page")

    # Android accessibility settings on the Echo Shows (board.backlight): font size, color correction, color inversion,
    # high contrast text.  Saved in state/config and state/accessibility-request touched for root's main.sh a11y_tick.
    afs, acc, aci, ahc = (cby.get(k) for k in ("android_font_scale", "android_color_correction", "android_color_inversion", "android_high_contrast_text"))
    check(isinstance(afs, SelectInfo) and list(afs.options) == ["Small", "Default", "Large", "Largest"]
          and isinstance(acc, SelectInfo) and list(acc.options) == ["Off", "Grayscale", "Protanomaly (red-green)", "Deuteranomaly (red-green)", "Tritanomaly (blue-yellow)"]
          and isinstance(aci, SwitchInfo) and isinstance(ahc, SwitchInfo), "accessibility entities listed")
    await until(lambda: last3(afs.key, SelectState) is not None and last3(acc.key, SelectState) is not None
                and last3(aci.key, SwitchState) is not None and last3(ahc.key, SwitchState) is not None)
    check((last3(afs.key, SelectState), last3(acc.key, SelectState), last3(aci.key, SwitchState), last3(ahc.key, SwitchState))
          == ("Default", "Off", False, False), "accessibility defaults reported to Home Assistant")
    req = os.path.join(state, "accessibility-request")
    if os.path.exists(req): os.remove(req)
    c.select_command(afs.key, "Large"); c.select_command(acc.key, "Protanomaly (red-green)")
    c.switch_command(aci.key, True); c.switch_command(ahc.key, True)
    await until(lambda: conf().get("android_font_scale") == "large" and conf().get("android_color_correction") == "protanomaly"
                and conf().get("android_color_inversion") == "on" and conf().get("android_high_contrast_text") == "on")
    check(os.path.exists(req), "accessibility-request touched for root")
    await until(lambda: last3(afs.key, SelectState) == "Large" and last3(acc.key, SelectState) == "Protanomaly (red-green)"
                and last3(aci.key, SwitchState) is True and last3(ahc.key, SwitchState) is True)
    check((last3(afs.key, SelectState), last3(acc.key, SelectState), last3(aci.key, SwitchState), last3(ahc.key, SwitchState))
          == ("Large", "Protanomaly (red-green)", True, True), "accessibility changes reflected back to Home Assistant")
    c.select_command(afs.key, "Huge")
    await sync(c)
    check(conf().get("android_font_scale") == "large" and last3(afs.key, SelectState) == "Large", "unknown font size option ignored")
    os.remove(req)
    page.set(android_font_scale="small", android_color_correction="grayscale", android_color_inversion="off", android_high_contrast_text="off")
    await until(lambda: last3(afs.key, SelectState) == "Small" and last3(acc.key, SelectState) == "Grayscale"
                and last3(aci.key, SwitchState) is False and last3(ahc.key, SwitchState) is False)
    check(os.path.exists(req) and conf().get("android_font_scale") == "small" and conf().get("android_color_correction") == "grayscale"
          and conf().get("android_color_inversion") == "off" and conf().get("android_high_contrast_text") == "off",
          "accessibility changes on the page: saved, request touched, Home Assistant follows")
    ps = {x["name"]: x for x in page.state()["settings"]}
    check(all(k in ps for k in ("android_font_scale", "android_color_correction", "android_color_inversion", "android_high_contrast_text")),
          "accessibility settings on the settings page")

TZDATA = tempfile.mktemp(suffix=".tzdata"); build_tzdata(TZDATA)          # bionic's, from Python's tzdata
try: run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT), {"HASSMIC_FAKE_BACKLIGHT": "1", "HASSMIC_TZDATA": TZDATA, "HASSMIC_FAKE_DENOISE_US": "1800"}, log=True)
finally: os.unlink(TZDATA)
