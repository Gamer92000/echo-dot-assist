#!/usr/bin/env python3
"""Plays Home Assistant's side of the ESPHome native API against build/hassmic-host (tests/esphome_common.py): device
info, the capabilities (API 1.15: Sendspin's client id for Music Assistant's pairing), entities and settings, the voice assistant (mic stream, wake words, replies, a second client, barge-in, "stop",
streaming TTS), announcements over HTTP and HTTPS, do not disturb, volume, a media stop before the audio, mute.  The
rest of the API in fake_ha_esphome_{timers,features,buttons,address,media}.py."""
import asyncio, os, signal, struct, subprocess, time
from aioesphomeapi import SwitchInfo, NumberInfo, NumberState, SwitchState, SelectInfo, SelectState, TextSensorInfo, TextSensorState, SensorInfo
from aioesphomeapi import APIClient, MediaPlayerInfo, MediaPlayerEntityState, MediaPlayerCommand, VoiceAssistantEventType as Ev, BinarySensorInfo, BinarySensorState
from aioesphomeapi import APIVersion
from aioesphomeapi.model import SendspinFeature, SendspinPairingTokenStatus
from aiosendspin.noise.pairing_token import decode_psk_token
from esphome_common import ROOT, LEAD_IN, check, until, sync, peak, speech, settled, run, https_server, tls_files, stall_go, fetches, tone

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 16953, 16954, 16955, 16966, 16967
TLS12_PORT, LOCAL_PORT = 16968, 16969


async def main(e):
    proc, state, env, play, page, conf, pv = e.proc, e.state, e.env, e.play, e.page, e.conf, e.pv
    cli = APIClient("127.0.0.1", PORT, None)
    await cli.connect(login=True)
    info = await cli.device_info()
    check(info.name == "echo-dot" and info.friendly_name == "Echo Dot", f"device info: {info.name!r} / {info.friendly_name!r}")
    # VOICE_ASSISTANT, API_AUDIO, TIMERS, ANNOUNCE, START_CONVERSATION, WAKE_WORD_AUDIO (no SPEAKER: replies are fetched)
    check(info.voice_assistant_feature_flags == 189, f"voice assistant feature flags = {info.voice_assistant_feature_flags}")
    check(info.webserver_port == WEB, f"device info: settings page port {info.webserver_port} (Home Assistant's \"Visit\" link)")
    entities, _ = await cli.list_entities_services()
    mp = [e for e in entities if isinstance(e, MediaPlayerInfo)]
    check(len(mp) == 1 and len(mp[0].supported_formats) == 2 and mp[0].supported_formats[1].sample_rate == 48000,
          f"media player entity with formats: {[(f.format, f.sample_rate, int(f.purpose)) for f in mp[0].supported_formats] if mp else None}")
    # API 1.19 (esphome_api.h): the media player's features are its own from 1.11 on, the ones 1.10 implied; the
    # capabilities from 1.15, the Sendspin pairing token's request 1.19
    check(cli.api_version == APIVersion(1, 19), f"API version {cli.api_version}")
    old = MediaPlayerInfo().feature_flags_compat(APIVersion(1, 10))
    check(mp[0].feature_flags_compat(cli.api_version) == old, f"media player features as before 1.11: {mp[0].feature_flags_compat(cli.api_version)} = {old}")
    caps = await cli.device_capabilities_compat(info)
    tokval = subprocess.run([f"{ROOT}/build/hassmic-host", "-T"], env=env, capture_output=True, text=True).stdout.strip()
    cid = decode_psk_token(tokval).client_id
    check(caps.voice_assistant.feature_flags == info.voice_assistant_feature_flags
          and caps.bluetooth_proxy.feature_flags == info.bluetooth_proxy_feature_flags,
          f"capabilities: the voice assistant's and the proxy's flags as in device info ({caps.voice_assistant.feature_flags}, {caps.bluetooth_proxy.feature_flags})")
    check(caps.sendspin.feature_flags == SendspinFeature.PAIRING_TOKEN and caps.sendspin.client_id == cid and len(cid) == 43,
          f"capabilities: Sendspin with PAIRING_TOKEN and the client id of the token: {caps.sendspin.client_id[:8]}…")
    st = await asyncio.wait_for(cli.sendspin_pairing_token(), 5)
    check(st.status == SendspinPairingTokenStatus.ENCRYPTION_REQUIRED and st.token == "",
          f"Sendspin token over plaintext: {st.status!r}, no token (fake_ha_esphome_timers.py: over the keyed link)")
    states = []
    cli.subscribe_states(states.append)
    by = {e.object_id: e for e in entities}
    check("noise_suppression_level" not in by and "auto_gain" not in by and "mic_volume_multiplier" not in by
          and "mic_level" not in by and "noise_reduction" not in by
          and isinstance(by.get("mute"), SwitchInfo) and isinstance(by.get("wake_sound"), SelectInfo), "settings entities listed: the lean set")
    ps = {x["name"]: x for x in page.state()["settings"]}
    check((ps["mic_level"]["min"], ps["mic_level"]["max"]) == (-35, -15) and ps["noise_reduction"]["choices"] == ["off", "low", "medium", "high"],
          "mic level and noise reduction on the settings page")
    tok = by.get("sendspin_pairing_token")
    check(isinstance(tok, TextSensorInfo) and tok.disabled_by_default and int(tok.entity_category) == 2, "Sendspin pairing token entity: diagnostic, disabled by default")
    check("soc_temperature" not in by and "cpu_usage" not in by and page.state()["diag"]["cpu"] is not None,
          "diagnostics on the settings page, not in Home Assistant")
    check(pv("mic_level") == -26, f"mic level at its default after a settings file from before it: {pv('mic_level')}")
    eqs = [by.get(k) for k in ("equalizer_bass", "equalizer_mid", "equalizer_treble")]
    await until(lambda: any(isinstance(x, NumberState) and x.key == eqs[0].key for x in states))
    check(all(isinstance(e, NumberInfo) and e.min_value == -6 and e.max_value == 6 and e.step == 1 and e.unit_of_measurement == "dB" for e in eqs)
          and any(isinstance(x, NumberState) and x.key == eqs[0].key and x.state == 0 for x in states), "equalizer entities listed, flat on PC")
    cli.number_command(eqs[0].key, 4); cli.number_command(eqs[2].key, -9)
    await until(lambda: any(isinstance(x, NumberState) and x.key == eqs[0].key and x.state == 4 for x in states)
                and any(isinstance(x, NumberState) and x.key == eqs[2].key and x.state == -6 for x in states))
    check(any(isinstance(x, NumberState) and x.key == eqs[0].key and x.state == 4 for x in states)
          and any(isinstance(x, NumberState) and x.key == eqs[2].key and x.state == -6 for x in states), "equalizer commands reflected, clamped to -6..+6")
    check(pv("noise_reduction") == 0, "noise reduction off by default")
    lux, lauto, lbright = by.get("illuminance"), by.get("led_auto_brightness"), by.get("led_brightness")
    check(lux is None and pv("light_sensor") == 0
          and isinstance(lauto, SwitchInfo) and isinstance(lbright, NumberInfo) and (lbright.min_value, lbright.max_value) == (0, 100),
          "LED brightness entities listed, the light sensor off by default (no illuminance)")
    check(not any(k in by for k in ("adaptive_brightness", "screen_brightness", "adaptive_brightness_adjustment"))
          and "screen_brightness" not in {x["name"] for x in page.state()["settings"]}, "no screen brightness on a model without a screen")
    last = lambda k, t: ([x.state for x in states if isinstance(x, t) and x.key == k] or [None])[-1]
    await until(lambda: last(lbright.key, NumberState) is not None)
    check(last(lauto.key, SwitchState) is True and last(lbright.key, NumberState) == 80,
          f"auto brightness on as in stock: auto {last(lauto.key, SwitchState)}, level {last(lbright.key, NumberState)}")
    page.set(mic_level=-20)
    cli.select_command(by["wake_sound"].key, "Off")
    await until(lambda: last(by["wake_sound"].key, SelectState) == "Off" and pv("mic_level") == -20)
    check(pv("mic_level") == -20 and any(isinstance(x, SelectState) and x.key == by["wake_sound"].key and x.state == "Off" for x in states),
          "setting commands reflected in state (page and Home Assistant)")
    cli.select_command(by["wake_sound"].key, "On"); await until(lambda: last(by["wake_sound"].key, SelectState) == "On")
    got = [x.state for x in states if isinstance(x, TextSensorState) and x.key == tok.key]
    check(got == [], f"no token state over plaintext (fake_ha_esphome_timers.py: over the keyed link): {len(got)} states")
    wu = by.get("web_ui_address")
    check("ip_address" not in by and isinstance(wu, TextSensorInfo) and not wu.disabled_by_default and int(wu.entity_category) == 2
          and [x.state for x in states if isinstance(x, TextSensorState) and x.key == wu.key] == [f"http://127.0.0.1:{WEB}"],
          "Web UI address entity: diagnostic, enabled, the settings page at the address Home Assistant connected to")
    apeers = by.get("arbitration_peers")
    check("arbitration_id" not in by and "join_arbitration_network" not in by and pv("arbitration") == 1 and isinstance(apeers, SensorInfo),
          "arbitration on by default (the page), peers sensor, no ID entity, no join switch")
    svcs = (await cli.list_entities_services())[1]
    check(sorted((v.name, [(x.name, int(x.type)) for x in v.args]) for v in svcs) == [("arbitration_key", [("network", 3), ("key", 3)]), ("drop_in", [("target", 3)])],
          "actions \"arbitration_key\" (network, key: strings) for other Echos to hand over their network, \"drop_in\" (target: string)")
    check(conf().get("noise_reduction") == "off" and conf().get("mic_level") == "-20", f"settings persisted: {conf()}")
    cfg = await cli.get_voice_assistant_configuration(5)
    avail = sorted((w.id, w.wake_word, list(w.trained_languages)) for w in cfg.available_wake_words)
    check(avail == [("alexa", "Alexa", ["en"]), ("alexa-en-US", "Alexa (en-US)", ["en"]), ("computer-de-DE", "Computer (de-DE)", ["de"]),
                    ("computer-en-US", "Computer (en-US)", ["en"]), ("echo-de", "Echo", ["de"])]
          and list(cfg.active_wake_words) == ["alexa"] and cfg.max_active_wake_words == 2,
          f"wake words: all installed ones offered, a name two share with its region (HA's select keys on names), Alexa active, two may listen: {avail}")

    started = asyncio.Event(); mic = bytearray(); chunks = []; stopped = []
    async def handle_start(conv_id, flags, settings, phrase):
        handle_start.args = (flags, phrase); handle_start.audio = (settings.noise_suppression_level, settings.auto_gain, round(settings.volume_multiplier, 2)); started.set(); return 0           # 0 = audio over the API connection
    async def handle_stop(abort): stopped.append(abort)
    async def handle_audio(data, *_): mic.extend(data); chunks.append(len(data))
    finished = []
    async def handle_finished(msg): finished.append(msg.success)
    unsub_va = cli.subscribe_voice_assistant(handle_start=handle_start, handle_stop=handle_stop, handle_audio=handle_audio,
                                             handle_announcement_finished=handle_finished)
    await sync(cli)

    proc.send_signal(signal.SIGUSR1)                                           # "wake word"
    await asyncio.wait_for(started.wait(), 5)
    check(handle_start.args == (1, "Alexa"), f"pipeline request: flags, phrase = {handle_start.args}")
    check(handle_start.audio == (0, 0, 1.0), f"neutral audio settings in the request (the gain is applied on the Echo): {handle_start.audio}")
    await speech(mic); pk = peak(mic)
    check(len(mic) > 16000, f"mic audio streamed: {len(mic)} bytes")
    # 800 ms of silence first, for Home Assistant's VAD and STT (issue #80), at once: ahead of the ring's replay
    check(len(mic) > LEAD_IN and not any(mic[:LEAD_IN]), f"the request opens with {LEAD_IN} bytes of silence")
    # the PC's wake word ended 128 ms before it was heard (as Pryon's do): that much from the ring, then the live 50 ms blocks
    # (the first live one waited for: speech() can return on the lead-in and half the replay, CI)
    await until(lambda: 1600 in chunks)
    ahead = sum(chunks[:chunks.index(1600)]) - LEAD_IN if 1600 in chunks else None
    check(ahead == 4096, f"what was said between the wake word's end and its detection sent ahead of the live stream: {ahead} bytes")
    check(8000 < pk <= 29100, f"mic audio brought up to speech level, peaks limited below full scale: peak {pk}")

    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
    await sync(cli); n = len(mic); await asyncio.sleep(0.4)
    check(len(mic) == n, "mic stream stops after STT_VAD_END")
    wh = by.get("last_request_whispered")
    whs = [x for x in states if isinstance(x, BinarySensorState) and wh and x.key == wh.key]
    check(isinstance(wh, BinarySensorInfo) and whs and whs[0].missing_state and whs[-1].state is True and not whs[-1].missing_state,
          f"\"Last request whispered\": unknown until a request, on at its VAD end, before the transcript: {[(x.state, x.missing_state) for x in whs]}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "turn on the light"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"conversation_id": "x", "continue_conversation": "0"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_START, {"text": "Done"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": f"http://127.0.0.1:{HTTP_PORT}/reply.wav"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await until(lambda: os.path.getsize(play) == 48000 and finished == [True])
    check(os.path.getsize(play) == 48000 and finished == [True], f"reply fetched from the TTS_END url and reported: {os.path.getsize(play)} bytes, finished={finished}")

    # the wake word sent too (setting "Wake word in the request", off by default): the ring from 100 ms ahead of the
    # word on (the PC's is 0.6 s long and ends 128 ms back), not from its end
    check(pv("wake_word_in_request") == 0, "wake word in the request: off by default")
    page.set(wake_word_in_request="on")
    started.clear(); chunks.clear(); proc.send_signal(signal.SIGUSR1)
    await asyncio.wait_for(started.wait(), 5)
    await until(lambda: 1600 in chunks)
    ahead = sum(chunks[:chunks.index(1600)]) - LEAD_IN if 1600 in chunks else None
    check(ahead == 24000, f"the wake word sent ahead of the live stream too: {ahead} bytes (700 ms, and the block in hand)")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(cli)
    page.set(wake_word_in_request="off")

    # Home Assistant asks for the wake word's audio (subscription flag WAKE_WORD_AUDIO, Home Assistant 2026.12 with its
    # Voice Support app's wake word check): the run opens on the word, from 100 ms ahead of it, its id and length up to
    # the detection in the start (wake_word_id, wake_word_audio_bytes), at once (issue #393: the app picks a satellite
    # ~0.5 s after the first one's start), and the stream goes on whole, no lead-in: the app says where the word ends
    unsub_va(); await sync(cli)
    ww = []
    async def start_ww(conv_id, flags, settings, phrase, wake_word_audio):
        ww.append((phrase, wake_word_audio)); started.set(); return 0
    unsub_va = cli.subscribe_voice_assistant(handle_start=start_ww, handle_stop=handle_stop, handle_audio=handle_audio,
                                             handle_announcement_finished=handle_finished, wake_word_audio=True)
    await sync(cli)
    started.clear(); chunks.clear(); mic.clear(); proc.send_signal(signal.SIGUSR1)
    await asyncio.wait_for(started.wait(), 5)
    await until(lambda: 1600 in chunks)
    phrase, wa = ww[-1] if ww else (None, None)
    n = wa.audio_bytes if wa else 0
    # 572 ms from 100 ms ahead of the word to its end, made whole 10 ms (Home Assistant skips whole chunks) by 8 ms more
    # audio ahead of it: 580 ms
    check(phrase == "Alexa" and wa is not None and wa.wake_word_id == "alexa" and n == 580 * 32,
          f"asked for: the wake word's id and length in the start, whole 10 ms: {phrase}, {wa}")
    check(len(mic) > n and any(mic[:n]), f"the word first ({n} bytes, not silence)")
    # no lead-in anywhere: the replay alone ahead of the first live block (with it, 25600 bytes more)
    ahead = sum(chunks[:chunks.index(1600)]) if 1600 in chunks else None
    check(ahead == 24000 + 8 * 32, f"the setting's replay and the 8 ms put ahead of it, no lead-in: {ahead} bytes ahead of the live stream")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)     # Home Assistant took the word
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(cli)
    # its check refused the word: the run ends (its event and the error ring: fake_ha_esphome_buttons.py)
    started.clear(); stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_REJECTED, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await until(lambda: stopped); await sync(cli)
    check(stopped, f"a refused wake word ends the run: stops {stopped}")
    unsub_va(); await sync(cli)
    unsub_va = cli.subscribe_voice_assistant(handle_start=handle_start, handle_stop=handle_stop, handle_audio=handle_audio,
                                             handle_announcement_finished=handle_finished)
    await sync(cli)

    # another wake word, picked in Home Assistant: kept, and named in the pipeline request (HA's duplicate check keys on it)
    await cli.set_voice_assistant_configuration(["echo-de"]); await sync(cli)
    cfg = await cli.get_voice_assistant_configuration(5)
    saved = open(os.path.join(state, "wake_word")).read().strip()
    check(list(cfg.active_wake_words) == ["echo-de"] and saved == "echo-de", f"wake word switched from Home Assistant and kept: {list(cfg.active_wake_words)}, {saved}")
    started.clear(); proc.send_signal(signal.SIGUSR1)
    await asyncio.wait_for(started.wait(), 5)
    check(handle_start.args == (1, "Echo"), f"pipeline request names the new wake word: {handle_start.args}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)

    # a second wake word ("Wake word 2"): HA sends the ids in the order its selects were set; the first stays first
    await cli.set_voice_assistant_configuration(["computer-en-US", "echo-de"]); await sync(cli)
    cfg = await cli.get_voice_assistant_configuration(5)
    saved = open(os.path.join(state, "wake_word")).read().split()
    check(list(cfg.active_wake_words) == ["echo-de", "computer-en-US"] and saved == ["echo-de", "computer-en-US"],
          f"two wake words from Home Assistant, the first kept first, both saved: {list(cfg.active_wake_words)}, {saved}")
    started.clear(); proc.send_signal(signal.SIGUSR1)                          # the PC's stand-in is the first one's
    await asyncio.wait_for(started.wait(), 5)
    check(handle_start.args == (1, "Echo"), f"the first one's run names it: {handle_start.args}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    await cli.set_voice_assistant_configuration([]); await sync(cli)           # "No wake word" in both selects
    await cli.set_voice_assistant_configuration(["nope", "computer-en-US", "computer-en-US"]); await sync(cli)
    cfg = await cli.get_voice_assistant_configuration(5)
    check(list(cfg.active_wake_words) == ["computer-en-US"] and open(os.path.join(state, "wake_word")).read().split() == ["computer-en-US"],
          f"none picked: kept; unknown ids and doubles dropped, one left: {list(cfg.active_wake_words)}")
    await cli.set_voice_assistant_configuration(["alexa", "echo-de", "computer-de-DE"]); await sync(cli)
    cfg = await cli.get_voice_assistant_configuration(5)
    check(list(cfg.active_wake_words) == ["alexa", "echo-de"], f"at most two: {list(cfg.active_wake_words)}")
    await cli.set_voice_assistant_configuration(["alexa"]); await sync(cli)

    # A second client beside "Home Assistant": gets answers, sees and causes state changes, cannot take the voice assistant.
    cli2 = APIClient("127.0.0.1", PORT, None)
    await asyncio.wait_for(cli2.connect(login=True), 5)
    info2 = await asyncio.wait_for(cli2.device_info(), 5)
    ent2, _ = await cli2.list_entities_services()
    check(info2.name == "echo-dot" and len(ent2) == len(entities), "second client is served while the first stays connected")
    states2 = []; cli2.subscribe_states(states2.append)
    started2 = asyncio.Event()
    async def start2(*a): started2.set(); return 0
    async def stop2(*a): pass
    cli2.subscribe_voice_assistant(handle_start=start2, handle_stop=stop2)
    await sync(cli2); n1 = len(states)
    cli2.select_command(by["wake_sound"].key, "Off")
    ws = lambda sts: any(isinstance(x, SelectState) and x.key == by["wake_sound"].key and x.state == "Off" for x in sts)
    await until(lambda: ws(states[n1:]) and ws(states2))
    check(ws(states[n1:]) and ws(states2), "a change made by one client reaches both")
    cli2.select_command(by["wake_sound"].key, "On"); await until(lambda: last(by["wake_sound"].key, SelectState) == "On")
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    check(not started2.is_set(), "the voice assistant stays with the first subscriber")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "end of test pipeline"})
    await cli2.disconnect(); await asyncio.sleep(0.5)
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    check(True, "first client unaffected when the second one leaves")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "end of test pipeline"})
    await sync(cli)

    # A reply that asks a follow-up question (continue_conversation) must still be interruptible by the wake word:
    # the reply is cut and the new pipeline starts at once.
    before = os.path.getsize(play); finished.clear(); started.clear()
    proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "which light"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"conversation_id": "x", "continue_conversation": "1"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": f"http://127.0.0.1:{HTTP_PORT}/long.wav?s=3"})
    check(await until(lambda: os.path.getsize(play) > before), "reply playing before the wake word")
    started.clear(); stopped.clear()
    t0 = asyncio.get_running_loop().time(); proc.send_signal(signal.SIGUSR1)       # "Alexa" while it talks
    await asyncio.wait_for(started.wait(), 5); dt = asyncio.get_running_loop().time() - t0
    played = (os.path.getsize(play) - before) / 96000
    check(dt < 1.0 and played < 2.0, f"wake word interrupts a continue-conversation reply: new pipeline after {dt:.2f} s, {played:.2f} s of 3 s played")

    # The reply's RUN_END can arrive between the next request and its RUN_START (#493). STT_START alone can light
    # the ring again even with the microphone closed, so wait for live blocks after the lead-in and replay.
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    await sync(cli); chunks.clear()
    await until(lambda: stopped or chunks.count(1600) >= 3)
    check(not stopped and chunks.count(1600) >= 3, f"still listening after the old RUN_END: stops {stopped}, live blocks {chunks.count(1600)}")
    stopped.clear(); cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(cli)
    check(stopped == [False, True], f"the new run's own RUN_END stops the microphone: {stopped}")

    # What Home Assistant still says of the reply's run before its RUN_END is not the new run's either: a question back
    # (it would open the microphone once more after the request), text to speech that failed
    async def cut_reply():              # a reply cut by the wake word, its RUN_END still to come
        started.clear(); e.wake(); await asyncio.wait_for(started.wait(), 5); n = os.path.getsize(play)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "which light"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": f"http://127.0.0.1:{HTTP_PORT}/long.wav?s=3"})
        check(await until(lambda: os.path.getsize(play) > n), "reply playing before the wake word")
        started.clear(); stopped.clear(); e.wake(); await asyncio.wait_for(started.wait(), 5); started.clear()
    await cut_reply()
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"conversation_id": "x", "continue_conversation": "1"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "tts-failed", "message": "the old run's"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
    await sync(cli); chunks.clear()
    await until(lambda: stopped or chunks.count(1600) >= 3)
    check(not stopped and chunks.count(1600) >= 3, f"still listening after the old run's error: stops {stopped}, live blocks {chunks.count(1600)}")
    stopped.clear(); cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli); await asyncio.sleep(0.3)
    check(stopped == [False, True] and not started.is_set(), f"the old run's question opens nothing after the new one: stops {stopped}, started {started.is_set()}")

    # After the old RUN_END an error is the new run's, also without a RUN_START (refused)
    await cut_reply()
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    check(not stopped, f"the old RUN_END alone ends nothing: stops {stopped}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "refused"}); await sync(cli)
    check(stopped == [False, True], f"the new run refused: stops {stopped}")

    # A reply cancelled while it is fetched: its RUN_END is dropped with the rest, and is not waited for in the next run
    started.clear(); e.wake(); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": f"http://127.0.0.1:{HTTP_PORT}/slow.wav"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "which light"})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"}); await sync(cli)
    started.clear(); e.wake(); await asyncio.wait_for(started.wait(), 5); stopped.clear()      # thinking: cancelled, a new run
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    check(not stopped, f"the cancelled run's RUN_END ends nothing: stops {stopped}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "refused"}); await sync(cli)
    check(stopped == [False, True], f"the run after a cancelled reply refused: stops {stopped}")
    started.clear()

    # "Stop" (SIGHUP here), the second keyword of the wake word model: ends what makes noise, never starts a pipeline.
    started.clear(); proc.send_signal(signal.SIGHUP); await asyncio.sleep(0.6)
    check(not started.is_set(), '"stop" out of silence starts nothing')

    async def reply_3s():               # a 3 s reply that would listen again afterwards
        proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "which light"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"conversation_id": "x", "continue_conversation": "1"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": f"http://127.0.0.1:{HTTP_PORT}/long.wav?s=3"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        n = os.path.getsize(play); await until(lambda: os.path.getsize(play) > n); started.clear()

    # This time the reply's RUN_END came before the interruption. The next one counts even without RUN_START.
    await reply_3s(); stopped.clear()
    e.wake(); await asyncio.wait_for(started.wait(), 5)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    check(stopped == [False, True], f"no old RUN_END outstanding: stops {stopped}")

    before = os.path.getsize(play); started.clear(); await reply_3s()
    proc.send_signal(signal.SIGHUP); await settled(play)
    played = (os.path.getsize(play) - before) / 96000
    check(not started.is_set() and played < 2.0, f'"stop" cuts a reply and nothing listens afterwards: {played:.2f} s of 3 s played')

    before = os.path.getsize(play); started.clear(); await reply_3s()
    proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)    # "<wake word>, stop": wake word cuts and listens,
    stopped.clear(); started.clear(); proc.send_signal(signal.SIGHUP)                           # "stop" drops that pipeline
    await until(lambda: stopped); await settled(play)
    played = (os.path.getsize(play) - before) / 96000
    check(stopped == [True] and not started.is_set() and played < 2.0, f'"<wake word>, stop" during a reply: pipeline cancelled, {played:.2f} s of 3 s played (stops {stopped}, restarted {started.is_set()})')
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized", "message": "dropped"})
    await sync(cli)
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    check(True, "wake word works again after a dropped pipeline")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "end of test pipeline"})
    await sync(cli)

    # Streaming TTS: the URL comes at RUN_START, the fetch at INTENT_PROGRESS
    http, https = f"http://127.0.0.1:{HTTP_PORT}", f"https://127.0.0.1:{HTTPS_PORT}"

    def player_states(n): return [int(s.state) for s in states[n:] if isinstance(s, MediaPlayerEntityState)]

    async def idle(n):
        check(await until(lambda: player_states(n)[-2:] == [2, 1], 10), "media player went from playing to idle")

    async def stream(url, busy=False):
        before = os.path.getsize(play); finished.clear(); started.clear(); fetches.clear()
        proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5); started.clear()
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": url})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "tell me a story"})
        n = len(states)
        if busy:
            cli.media_player_command(mp[0].key, media_url=http + "/long.wav?s=3")
            await until(lambda: os.path.getsize(play) > before)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_PROGRESS, {"tts_start_streaming": "1"})
        return before, n

    def tts_end(url):
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_TTS_END, {"url": url})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)

    url = http + "/stream.wav"
    before, _ = await stream(url)
    await until(lambda: os.path.getsize(play) > before, 3)
    early = os.path.getsize(play) - before
    tts_end(url)
    await until(lambda: os.path.getsize(play) - before >= 48000 and finished)
    check(early > 0 and os.path.getsize(play) - before == 48000 and finished == [True],
          f"streaming reply starts at INTENT_PROGRESS and plays once: early={early}, total={os.path.getsize(play) - before}, finished={finished}")

    # The same URL again in a new run, a stop, a follow-up.
    # A second fetch would report PLAYING as TTS_END is handled, before sync returns
    for how in ("finish", "stop", "HTTPS follow-up"):
        follow = how == "HTTPS follow-up"
        path = "/long.wav?s=3" if how == "stop" else "/stream.wav"
        url = (https if follow else http) + path
        before, _ = await stream(url)
        if how == "stop":
            await until(lambda: os.path.getsize(play) > before)
            cli.media_player_command(mp[0].key, command=MediaPlayerCommand.STOP)
        if follow:
            cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_INTENT_END, {"conversation_id": "x", "continue_conversation": "1"})
            await asyncio.wait_for(started.wait(), 5)
        check(await until(lambda: finished == [True]), f"stream finished before TTS_END ({how})")
        got = os.path.getsize(play) - before; n = len(states)
        stopped.clear(); tts_end(url); await sync(cli)
        if follow: check(not stopped, f"the old RUN_END leaves the follow-up listening: stops {stopped}")
        played = 0 < got < 288000 if how == "stop" else got == 48000
        check(played and 2 not in player_states(n) and fetches[path] == 1 and finished == [True] and os.path.getsize(play) - before == got,
              f"late TTS_END ({how}): {got} bytes, fetches={fetches[path]}, finished={finished}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "end of the follow-up"})
    await sync(cli)

    # The rest held back past the read limit (5 s here).  Over HTTPS the decoder can be seconds behind the transfer
    for server, path, size, stop in ((http, "/stall.wav", 48000, False), (https, "/stall.wav?s=6", 576000, False),
                                     (http, "/stall.wav", 48000, True)):
        stall_go.clear()
        before, _ = await stream(server + path)
        if stop:
            await until(lambda: os.path.getsize(play) > before)
            cli.media_player_command(mp[0].key, command=MediaPlayerCommand.STOP)
        check(await until(lambda: finished == [True], 20), "stalled stream finished before TTS_END")
        got = os.path.getsize(play) - before; n = len(states); stall_go.set()
        tts_end(server + path); await sync(cli)
        if not stop: await until(lambda: len(finished) == 2, 20)
        total = os.path.getsize(play) - before
        if stop:
            check(0 < got <= size - 24000 and 2 not in player_states(n) and fetches[path] == 1 and total == got and finished == [True],
                  f"TTS_END after a stop during the wait: {got} bytes, then {total}, fetches={fetches[path]}, finished={finished}")
        else:
            check(got == size - 24000 and fetches[path] == 2 and total == got + size and finished == [True, True],
                  f"stream cut by the read limit ({server}) fetched again whole at TTS_END: {got} bytes, then {total}, "
                  f"fetches={fetches[path]}, finished={finished}")

    # The same in FLAC (12 of its 24 frames, then nothing): the read limit ends the stream there too, once (dr_flac asks
    # again after a short read).  late: the rest comes right after the limit, and must not play before the retry.  The
    # header alone, then nothing: playback has begun with it, or the reply is not fetched again and never heard
    for path, late in (("/stall.flac", False), ("/stall.flac", True), ("/headstall.flac", False)):
        def limits(): return e.log().count("media: nothing came for")
        stall_go.clear(); n = limits()
        before, _ = await stream(http + path)
        if late:
            check(await until(lambda: limits() > n, 10), "stalled FLAC stream ran into the read limit")
            stall_go.set()
        check(await until(lambda: finished == [True], 20), "stalled FLAC stream finished before TTS_END")
        got = os.path.getsize(play) - before; stall_go.set()
        tts_end(http + path); await sync(cli)
        await until(lambda: len(finished) == 2, 20)
        total = os.path.getsize(play) - before
        check((got == 0 if "head" in path else 0 < got <= 12 * 8192) and fetches[path] == 2 and total == got + 192000 and finished == [True, True] and limits() == n + 1,
              f"{path}: FLAC stream cut by the read limit (the rest {'late' if late else 'never'}) fetched again whole at TTS_END: {got} bytes, "
              f"then {total}, fetches={fetches[path]}, limits={limits() - n}, finished={finished}")

    # A fetch that ends before any audio, and nothing else played since: TTS_END fetches the reply again.  It was taken
    # for one still being fetched, and never heard: an MP3 (begun at its first frame) stalled ahead of it, a 404
    for path, sizes in (("/headstall.mp3", (44000, 52000)), ("/missing.wav?once&alone", (48000, 48000))):
        stall_go.clear()
        before, _ = await stream(http + path)
        check(await until(lambda: finished == [False], 10), f"{path}: reported as not played")
        got = os.path.getsize(play) - before; stall_go.set()
        tts_end(http + path); await until(lambda: len(finished) == 2, 5)
        total = os.path.getsize(play) - before
        check(got == 0 and sizes[0] <= total <= sizes[1] and fetches[path] == 2 and finished == [False, True],
              f"{path}: failed before its audio, fetched again at TTS_END: {got} bytes, then {total}, fetches={fetches[path]}, finished={finished}")

    # "<wake word>, stop" while such a reply's audio is awaited, in the first fetch and in the one at TTS_END (the failed one
    # had left the Echo idle: the wake word opened a run beside it, and the old reply played into that): cancelled
    for path, n in (("/headstall.mp3", 1), ("/missing.mp3?once&headstall", 2)):
        stall_go.clear()
        before, _ = await stream(http + path)
        if n == 2:
            check(await until(lambda: finished == [False], 5), "first fetch failed")
            tts_end(http + path)
        check(await until(lambda: fetches[path] == n, 5), f"MP3 reply being fetched ({n})"); await sync(cli)
        stopped.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
        proc.send_signal(signal.SIGHUP); await until(lambda: len(stopped) == 2, 5)
        stall_go.set()
        if n == 1: tts_end(http + path)
        await sync(cli); await asyncio.sleep(0.5); await settled(play)
        check(os.path.getsize(play) == before and fetches[path] == n and len(stopped) == 2,
              f'"<wake word>, stop" while an MP3 reply is awaited (fetch {n}): {os.path.getsize(play) - before} bytes played, stops {stopped}')
        started.clear(); finished.clear()

    # Busy, a failed fetch before playback, or a WAV with just its headers.  For the first two, other media's
    # played() clears tts_expected.  For the empty WAV the reply's own played() does
    for how, path, media in (("busy", "/stream.wav", 288000), ("404", "/missing.wav?once", 48000), ("empty", "/empty.wav?once", 0)):
        before, n = await stream(http + path, busy=how == "busy")
        await idle(n)
        if how == "404":
            n = len(states)
            cli.media_player_command(mp[0].key, media_url=http + "/a.wav")
            await idle(n)
        got = os.path.getsize(play) - before
        count = 1 if how == "busy" else 2
        check(await until(lambda: finished == [how == "empty"]), f"first attempt reported before TTS_END ({how})")
        tts_end(http + path)
        await until(lambda: len(finished) == 2)
        reply = os.path.getsize(play) - before - got
        check(got == media and fetches[path] == count and reply == 48000 and finished == [how == "empty", True],
              f"retry at TTS_END ({how}): {got} bytes of media, then {reply} of the reply, fetches={fetches[path]}, finished={finished}")

    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/a.wav", 15, "hello",
                                                                     f"http://127.0.0.1:{HTTP_PORT}/chime.wav")
    check(res.success, "announcement finished with success")
    check(os.path.getsize(play) - before == 2 * 48000, f"chime + announcement played: {os.path.getsize(play) - before} bytes")
    check(any(isinstance(s, MediaPlayerEntityState) and int(s.state) == 2 for s in states), "media player reported PLAYING")

    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/tts.mp3", 15, "mp3")
    got = os.path.getsize(play) - before
    check(res.success and 44000 <= got <= 52000, f"MP3 announcement decoded and played: {got} bytes (1 s at 24 kHz = 48000)")

    # FLAC, as Voice Alarms (hass_alarm) streams an alarm: uncompressed frames paced in real time, the length unknown
    before = os.path.getsize(play); t0 = time.monotonic()
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/alarm.flac", 15, "flac")
    got = os.path.getsize(play) - before
    with open(play, "rb") as f: f.seek(before); played = f.read()
    # the tone as sent, scaled by the volume (the played file is after the Echo's gain): a least-squares fit, past a
    # possible fade-in, leaves less than 1 % of its energy
    p = struct.unpack(f"<{len(played) // 2}h", played)[2000:]; t = struct.unpack(f"<{len(played) // 2}h", tone(48000, 2.0)[:len(played)])[2000:]
    g = sum(a * b for a, b in zip(p, t)) / max(1, sum(b * b for b in t)); rest = sum((a - g * b) ** 2 for a, b in zip(p, t)); energy = sum(a * a for a in p)
    check(res.success and got == 2 * 96000 and g > 0 and rest < 0.01 * energy and time.monotonic() - t0 >= 1.5,
          f"FLAC announcement streamed in real time decoded and played as sent: {got} bytes in {time.monotonic() - t0:.1f} s, gain {g:.2f}, rest {rest / max(energy, 1):.4f}")
    # FLAC with an ID3 tag in front (skipped, not taken for MP3) and a 180 kB SEEKTABLE (passed over as padding: dr_flac
    # would keep room for every point, and cannot seek on a socket anyway); a STREAMINFO of six channels refused at once
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/tagged.flac", 15, "flac")
    got = os.path.getsize(play) - before
    check(res.success and got == 2 * 96000, f"FLAC with an ID3 tag and a large seektable played: {got} bytes")
    check(await until(lambda: "media: FLAC's seek table (180000 bytes) passed over" in e.log(), 2), "its seek table passed over as padding")
    t0 = time.monotonic()
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/ch6.flac", 15, "flac")
    check(not res.success and time.monotonic() - t0 < 1.5 and "media: FLAC of 6 channels: not played" in e.log(), f"FLAC of six channels refused at its header ({time.monotonic() - t0:.1f} s)")
    # a FLAC that ends inside a metadata block: dr_flac opens it all the same, and it counted as played
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/cut.flac", 15, "flac")
    check(not res.success and os.path.getsize(play) == before and "media: the FLAC ended in its header" in e.log(),
          f"FLAC cut inside its seek table reported as not played: success={res.success}")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/tagged.mp3", 15, "x")
    got = os.path.getsize(play) - before
    check(res.success and 44000 <= got <= 52000, f"MP3 with a 40 kB ID3 tag in front played: {got} bytes")
    res = await cli.send_voice_assistant_announcement_await_response("http://127.0.0.1:1/none.wav", 15, "x")
    check(not res.success, "unreachable announcement URL reports failure")

    # Home Assistant serving HTTPS itself (issue #30): its URLs are https://, played through http.c on hassmic's own TLS
    # (https.c, tls.c); HTTPS_PORT offers TLS 1.3 alone, as Home Assistant's "Modern" SSL profile does (issue #236)
    check(pv("https_verify") == 1, f"HTTPS certificates are checked by default: {pv('https_verify')}")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"https://127.0.0.1:{HTTPS_PORT}/a.wav", 15, "tls")
    check(res.success and os.path.getsize(play) - before == 48000, f"HTTPS announcement over TLS 1.3 alone with a valid certificate played: {os.path.getsize(play) - before} bytes")
    tls12 = https_server(TLS12_PORT, e.srv_pem, "1.2")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"https://127.0.0.1:{TLS12_PORT}/a.wav", 15, "tls 1.2")
    check(res.success and os.path.getsize(play) - before == 48000, f"... and over TLS 1.2 alone (the Intermediate profile): {os.path.getsize(play) - before} bytes")
    tls12.shutdown()
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"https://127.0.0.1:{HTTPS_PORT}/tts.mp3", 15, "tls mp3")
    got = os.path.getsize(play) - before
    check(res.success and 44000 <= got <= 52000, f"HTTPS MP3 announcement played: {got} bytes")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"https://127.0.0.1:{HTTPS_PORT}/moved", 15, "redirect")
    check(res.success and os.path.getsize(play) - before == 48000, "HTTPS redirect followed")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"https://127.0.0.1:{SELF_PORT}/a.wav", 15, "self-signed")
    check(not res.success and os.path.getsize(play) == before, "self-signed certificate refused while checks are on")
    check('"Check HTTPS certificates" off accepts it; a CA of your own' in e.log(), "... and the log names both ways out")
    # a CA of the owner's for one address (issue #490, media_ca.c)
    os.mkdir(os.path.join(state, "own")); own_ca, own_srv, _ = tls_files(os.path.join(state, "own"))
    local, local_url = https_server(LOCAL_PORT, own_srv), f"https://127.0.0.1:{LOCAL_PORT}/a.wav"
    async def plays(url):
        before = os.path.getsize(play); res = await cli.send_voice_assistant_announcement_await_response(url, 15, "own CA")
        return res.success and os.path.getsize(play) - before == 48000
    def media_ca(pem): return page.call("POST", "/api/media-ca", f"127.0.0.1\n{LOCAL_PORT}\n".encode() + open(pem, "rb").read())[0] == 200
    check(not await plays(local_url), "a server the owner's CA signed: refused without that CA")
    check(media_ca(own_ca) and await plays(local_url) and await plays(f"https://127.0.0.1:{HTTPS_PORT}/a.wav"), "... played with it, and other servers as before")
    page.set(https_verify="off")
    check(media_ca(os.path.join(state, "ca.pem")) and not await plays(local_url) and "this address is always checked" in e.log(),
          "another CA for that address: refused also with checks off, and the log does not say that off would accept it")
    page.set(https_verify="on")
    check(page.call("POST", "/api/media-ca", b"remove")[0] == 200, "the CA removed"); local.shutdown()
    before = os.path.getsize(play)
    page.set(https_verify="off")
    check(conf().get("https_verify") == "off", f"certificate checks off, persisted: {conf().get('https_verify')}")
    res = await cli.send_voice_assistant_announcement_await_response(f"https://127.0.0.1:{SELF_PORT}/a.wav", 15, "self-signed")
    check(res.success and os.path.getsize(play) - before == 48000, "self-signed certificate taken with checks off")
    page.set(https_verify="on")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response("https://127.0.0.1:1/none.wav", 15, "x")
    check(not res.success and os.path.getsize(play) == before, "unreachable HTTPS URL reports failure")

    # Long addresses (issue #375): a signed or stream URL of 1100 to 1600 bytes was cut at 1023 and the cut one fetched.
    # Whole up to HTTP_URL_MAX - 1 (8191) bytes, over plain HTTP and HTTPS; a longer one (or one with a NUL) is fetched
    # not at all: an announcement finished as not played, the media player idle, a chime left out, a reply none
    URL_MAX = 8191
    def padded(base, n, tag):                       # an address of exactly n bytes, its path unique by tag
        head = f"{base}/a.wav?{tag}="
        return head + "x" * (n - len(head))
    for base, n in ((http, 1500), (https, 3000), (http, URL_MAX), (https, URL_MAX)):
        url = padded(base, n, f"long{n}{base[:5]}"); path = url[len(base):]
        before = os.path.getsize(play)
        res = await cli.send_voice_assistant_announcement_await_response(url, 15, "long")
        check(res.success and os.path.getsize(play) - before == 48000 and fetches[path] == 1,
              f"an announcement's address of {n} bytes over {base.split(':')[0]}: fetched whole and played: {os.path.getsize(play) - before} bytes, fetched {fetches[path]}x")
    before = os.path.getsize(play); n = len(states)
    url = padded(http, 1600, "mp"); cli.media_player_command(mp[0].key, media_url=url)
    await idle(n)
    check(os.path.getsize(play) - before == 48000 and fetches[url[len(http):]] == 1, "play_media with an address of 1600 bytes played whole")
    for base in (http, https):
        url = padded(base, URL_MAX + 1, f"over{base[:5]}"); path = url[len(base):]
        before = os.path.getsize(play)
        res = await cli.send_voice_assistant_announcement_await_response(url, 15, "too long")
        check(not res.success and os.path.getsize(play) == before and not fetches[path],
              f"an announcement's address of {URL_MAX + 1} bytes over {base.split(':')[0]}: not played, not fetched (success {res.success})")
    before = os.path.getsize(play); n = len(states)
    url = padded(http, 9000, "mpover"); cli.media_player_command(mp[0].key, media_url=url)
    await until(lambda: player_states(n)[-1:] == [1], 5)
    await asyncio.sleep(0.5)
    check(player_states(n) == [1] and os.path.getsize(play) == before and not fetches[url[len(http):]],
          f"play_media with an address of 9000 bytes: idle at once, not fetched: states {player_states(n)}")
    check("media: play_media: an address of 9000 bytes, longer than the 8191 this Echo takes: not fetched" in e.log()
          and "media: announcement: an address of 8192 bytes, longer than the 8191 this Echo takes: not fetched" in e.log(),
          "the log says why, with the length only")
    chime = padded(http, 9000, "chime")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(http + "/a.wav", 15, "no chime", chime)
    check(res.success and os.path.getsize(play) - before == 48000 and not fetches[chime[len(http):]],
          f"a chime's address too long: left out, the message played: {os.path.getsize(play) - before} bytes")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(http + "/a.wav\0/b.wav", 15, "nul")
    check(not res.success and os.path.getsize(play) == before and "media: announcement: an address with a NUL byte in it" in e.log(),
          "an address with a NUL byte in it: not played")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(http + "/a.wav?longhead", 15, "long header")
    check(res.success and os.path.getsize(play) - before == 48000,
          f"a header line of 1023 bytes over plain HTTP: the head read to its end, the body played: {os.path.getsize(play) - before} bytes")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(http + "/a.wav?x y", 15, "space")
    check(not res.success and os.path.getsize(play) == before and not any(k.startswith("/a.wav?x") for k in fetches),
          "an address with a space in it over plain HTTP: refused, nothing sent (the request line would end there)")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}?q=1", 15, "no slash")
    check(res.success and os.path.getsize(play) - before == 48000 and fetches["/?q=1"] == 1,
          f"an address with a query and no path asks for /?q=1: {dict((k, v) for k, v in fetches.items() if k.startswith('/?'))}")
    # a reply's address too long (RUN_START's and TTS_END's url): no reply fetched, the run ends as one without
    reply = padded(http, 9000, "reply")
    finished.clear(); started.clear()
    proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5); started.clear()
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, {"url": reply})
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "hello"})
    tts_end(reply)
    await sync(cli); await asyncio.sleep(0.5)
    check(not fetches[reply[len(http):]] and "media: reply: an address of 9000 bytes" in e.log(), "a reply's address too long: not fetched, said")
    proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    check(True, "the next wake word starts a run after it")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "end of test pipeline"})
    await sync(cli)

    # play_media while the Echo listens waits for the request to end instead of ending it (issues #510, #519): an alarm
    # chime replayed the moment the wake word cut the last one, or a resume automation's ~40 ms after the wake word,
    # killed the request.  The request stays open and its audio streams; the media plays once the run is over
    before = os.path.getsize(play); started.clear(); stopped.clear(); mic.clear()
    proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    await until(lambda: len(mic) > 16000)
    cli.media_player_command(mp[0].key, media_url=http + "/a.wav"); await sync(cli)
    await asyncio.sleep(0.6)
    check(not stopped and os.path.getsize(play) == before and len(mic) > 16000,
          f"play_media while listening: the request goes on, the media waits (stops {stopped}, {os.path.getsize(play) - before} bytes played, {len(mic)} bytes streamed)")
    check("media: waits for the request to end" in e.log(), "the log says the media waits")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await until(lambda: os.path.getsize(play) - before == 48000, 5)
    check(os.path.getsize(play) - before == 48000, f"the request over, the media plays: {os.path.getsize(play) - before} bytes")
    # the media player's stop while it still waits: dropped, and the request still open keeps listening
    before = os.path.getsize(play); started.clear(); stopped.clear(); mic.clear()
    proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
    await until(lambda: len(mic) > 16000)
    cli.media_player_command(mp[0].key, media_url=http + "/a.wav")
    cli.media_player_command(mp[0].key, command=MediaPlayerCommand.STOP); await sync(cli)
    await asyncio.sleep(0.4)
    check(not stopped and os.path.getsize(play) == before, f"a waiting media stopped: nothing played, the request goes on (stops {stopped}, {os.path.getsize(play) - before} bytes)")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "x", "message": "end of test pipeline"})
    await sync(cli)

    dnd = by.get("do_not_disturb")
    check(isinstance(dnd, SwitchInfo), "do not disturb switch listed")
    cli.switch_command(dnd.key, True); await until(lambda: last(dnd.key, SwitchState) is True and conf().get("do_not_disturb") == "on")
    check(any(isinstance(s, SwitchState) and s.key == dnd.key and s.state for s in states)
          and conf().get("do_not_disturb") == "on", f"do not disturb on and persisted: {conf()}")
    check(conf().get("bluetooth_announcement_language", "en") == "en", f"Bluetooth announcement language persisted as its code: {conf()}")
    before = os.path.getsize(play)
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/a.wav", 15, "x")
    check(not res.success and os.path.getsize(play) == before, "do not disturb drops announcements")
    cli.switch_command(dnd.key, False); await until(lambda: last(dnd.key, SwitchState) is False)
    res = await cli.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/a.wav", 15, "x")
    check(res.success and os.path.getsize(play) - before == 48000, "announcements play again once it is off")

    cli.media_player_command(mp[0].key, volume=0.3)
    await until(lambda: any(isinstance(s, MediaPlayerEntityState) and abs(s.volume - 0.3) < 0.01 for s in states))
    check(any(isinstance(s, MediaPlayerEntityState) and abs(s.volume - 0.3) < 0.01 for s in states), "volume command reflected in state")

    # The media player's stop before any audio came: media_stop right after tts.speak or play_media, while Home
    # Assistant still renders the TTS, which then fails or comes as MP3.  At the stop, not once Home Assistant answers
    # (1.5 s here), the player is idle and an announcement finished as not played; media sent right after it plays, and
    # the stopped one plays nothing when its answer comes.  The stop used to stay pending: every reply, announcement and
    # media after it was dropped until hassmic restarted; and the stopped fetch kept the player busy until its answer
    loop = asyncio.get_running_loop()
    mpstate = lambda: [int(s.state) for s in states if isinstance(s, MediaPlayerEntityState)][-1]
    for what in ("slow/missing.wav", "slow.mp3", "announcement slow.mp3"):
        start = os.path.getsize(play); url = f"http://127.0.0.1:{HTTP_PORT}/{what.split()[-1]}"; ann = None
        if what.startswith("announcement"):
            ann = asyncio.ensure_future(cli.send_voice_assistant_announcement_await_response(url, 15, "x"))
            await until(lambda: mpstate() == 2)
        else:
            cli.media_player_command(mp[0].key, media_url=url); await sync(cli)
        await asyncio.sleep(0.3); t0 = loop.time()
        cli.media_player_command(mp[0].key, command=MediaPlayerCommand.STOP)
        await until(lambda: mpstate() == 1 and (ann is None or ann.done()), 1.0)
        took = loop.time() - t0
        told = None if ann is None else ann.result().success if ann.done() else "nothing yet"     # want: False
        cli.media_player_command(mp[0].key, media_url=f"http://127.0.0.1:{HTTP_PORT}/a.wav")
        await until(lambda: os.path.getsize(play) - start >= 48000)
        await asyncio.sleep(1.5)                                            # the stopped one's answer has come
        got = os.path.getsize(play) - start
        check(took < 0.8 and told in (None, False) and got == 48000 and mpstate() == 1,
              f"media stop while {what} is still on its way: idle after {took:.2f} s"
              f"{'' if ann is None else f', announcement finished with success {told}'}, "
              f"what came next played: {got} bytes of 48000, idle again: {mpstate() == 1}")

    cli.switch_command(by["mute"].key, True); await until(lambda: last(by["mute"].key, SwitchState) is True)
    started.clear(); proc.send_signal(signal.SIGUSR1); await asyncio.sleep(0.6)
    check(not started.is_set(), "mute switch blocks triggers")
    cli.switch_command(by["mute"].key, False); await until(lambda: last(by["mute"].key, SwitchState) is False)

    # Debug access: on the settings page only, with a press of its own (tests/fake_web.py)
    check("debug_access_adb" not in by, "no debug access switch in Home Assistant")

run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT), {"HASSMIC_MEDIA_WAIT": "5"}, log=True)   # the read limit: 5 s, not 15 (the hold-ups above)
