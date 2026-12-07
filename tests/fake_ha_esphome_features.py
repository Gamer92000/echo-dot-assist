#!/usr/bin/env python3
"""Home Assistant's side of the ESPHome native API against build/hassmic-host (tests/esphome_common.py), part three:
features switched on the settings page, each closing the link so Home Assistant lists entities again: sound
detection (windows of 3 s here, HASSMIC_FAKE_SOUND_WINDOW: the model's are 10 s), Wi-Fi motion, ultrasound motion
(HASSMIC_FAKE_ULTRASOUND: a file standing in for Amazon's USPD sensor, "1" motion, "0" none), Wi-Fi signal
(HASSMIC_PROC_WIRELESS: a /proc/net/wireless; HASSMIC_WIFIRSSI_MS: read every 0.2 s, small moves told every 5 s), ambient
temperature (HASSMIC_FAKE_AMBTEMP: a file standing in for Amazon's atsd, a temperature, "down" or "gone"; HASSMIC_AMBTEMP_TIMES:
polled every 0.2 s), the audio jack (HASSMIC_FAKE_JACK: a file standing in for the jack's input device, "1" a plug, "0"
none, anything else the device gone)."""
import asyncio, os, random, tempfile
from aioesphomeapi import NumberInfo, NumberState, EventInfo, BinarySensorInfo, BinarySensorState, SelectInfo, SelectState
from aioesphomeapi import SensorInfo, SensorState, EntityCategory
from aioesphomeapi import APIClient
from aioesphomeapi.model import Event
from esphome_common import check, until, sync, home_assistant, run

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17111, 17112, 17113, 17114, 17115
USPD = os.path.join(tempfile.mkdtemp(), "uspd")
WIRELESS = os.path.join(tempfile.mkdtemp(), "wireless")
ATSD = os.path.join(tempfile.mkdtemp(), "atsd")
JACK = os.path.join(tempfile.mkdtemp(), "jack")


def wireless(level):                                 # /proc/net/wireless as a MediaTek driver words it (199. = -57 dBm)
    with open(WIRELESS + ".new", "w") as f:
        f.write("Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
                " face | tus | link level noise |  nwid  crypt   frag   retry   misc | beacon | 22\n"
                f" wlan0: 0000    0.  {level}.    0.       0      0      0      0      0        0\n")
    os.replace(WIRELESS + ".new", WIRELESS)


def atsd(v):                                         # what the stand-in atsd answers: whole or not at all
    with open(ATSD + ".new", "w") as f: f.write(v)
    os.replace(ATSD + ".new", ATSD)


def jack(v):                                         # the stand-in jack's switch: whole or not at all
    with open(JACK + ".new", "w") as f: f.write(v)
    os.replace(JACK + ".new", JACK)


def uspd(v):                                         # what the stand-in sensor reports: whole or not at all
    with open(USPD + ".new", "w") as f: f.write(v)
    os.replace(USPD + ".new", USPD)


async def main(e):
    page, conf, pv, rx_stat = e.page, e.conf, e.pv, e.rx_stat
    ha = await home_assistant(e)
    c, by, st3 = ha.cli, ha.by, ha.states
    last3 = lambda k, t: ([x.state for x in st3 if isinstance(x, t) and x.key == k] or [None])[-1]
    # A feature switched on the page closes the link; Home Assistant comes back and lists entities again
    async def relist(old):
        try: await old.disconnect()
        except Exception: pass
        n = APIClient("127.0.0.1", PORT, None); await asyncio.wait_for(n.connect(login=True), 5)
        es, _ = await n.list_entities_services(); sts = []; n.subscribe_states(sts.append); await sync(n)
        return n, {x.object_id: x for x in es}, sts
    # sound detection: off by default, no entity; on, one event entity reporting what the detector hears
    # (sound_none.c's dog, once per window of the capture: 3 s here), kept in the settings file
    check("sound" not in by and "sound_detection" not in by and pv("sound_detection") == 0, "sound detection off by default: no entity in Home Assistant")
    page.set(sound_detection="on")
    c, cby, st3 = await relist(c)
    ev = cby.get("sound")
    check(isinstance(ev, EventInfo)
          and list(ev.event_types) == ["smoke_or_co_alarm", "glass_break", "dog_bark", "baby_cry", "snoring", "cough", "water", "beeping_appliance"]
          and conf().get("sound_detection") == "on", f"sound detection switched on on the page: the event entity, kept in the settings file: {conf()}")
    for _ in range(16):
        if [x for x in st3 if isinstance(x, Event)]: break
        await asyncio.sleep(0.5)
    evs = [(x.key, x.event_type) for x in st3 if isinstance(x, Event)]
    check(evs[:1] == [(ev.key, "dog_bark")], f"the detector's dogBark arrives as event dog_bark within a window: {evs}")
    # a window in which the Echo played something itself is dropped: here an announcement
    n0 = len(evs)
    async def no_pipeline(*a): return 0
    async def nothing(*a): pass
    unsub = c.subscribe_voice_assistant(handle_start=no_pipeline, handle_stop=nothing, handle_audio=nothing,
                                handle_announcement_finished=nothing)      # announcements answer the assistant's client
    await sync(c)
    res = await c.send_voice_assistant_announcement_await_response(f"http://127.0.0.1:{HTTP_PORT}/a.wav", 15, "x")
    await asyncio.sleep(2)                                                 # windows that end within 3 s of it
    evs = [(x.key, x.event_type) for x in st3 if isinstance(x, Event)]
    check(res.success and len(evs) == n0, f"no sound event for the window with the announcement in it: {evs[n0:]}")
    for _ in range(20):
        if len([x for x in st3 if isinstance(x, Event)]) > n0: break
        await asyncio.sleep(0.5)
    check(len([x for x in st3 if isinstance(x, Event)]) > n0, "sound events again once the Echo has been quiet for a window")
    unsub()
    page.set(sound_detection="off")
    c, cby, st3 = await relist(c)
    check("sound" not in cby and conf().get("sound_detection") == "off", "sound detection switched off again: the entity gone")
    # Wi-Fi motion (experimental): off by default, the sensor unknown while off; on, a still level is no motion, a
    # wobbling one is, and it clears after the hold (3 s in the PC build, 30 s on the Echo)
    check("wifi_motion" not in cby and "wifi_motion_detection" not in cby and pv("wifi_motion") == 0 and pv("wifi_motion_sensitivity") == 5,
          "Wi-Fi motion off by default (sensitivity 5): no entity in Home Assistant")
    note = os.path.join(e.state, "wifi-motion-on")     # root's word to try the module again after a crash (main.sh kmod)
    check(not os.path.exists(note), "no note of a person's switch before one (a start never writes it)")
    page.set(wifi_motion="on")
    c, cby, st3 = await relist(c)
    check(os.path.isfile(note), "switched on by a person: state/wifi-motion-on written for root")
    wbs, wsn = cby.get("wifi_motion"), cby.get("wifi_motion_sensitivity")
    check(isinstance(wbs, BinarySensorInfo) and wbs.device_class == "motion" and "experimental" in wbs.name
          and isinstance(wsn, NumberInfo) and (wsn.min_value, wsn.max_value) == (1, 10) and int(wsn.entity_category) == 1,
          "Wi-Fi motion on: its entities listed, named experimental")
    wstate = lambda: ([x for x in st3 if isinstance(x, BinarySensorState) and x.key == wbs.key] or [None])[-1]
    await until(lambda: wstate() and not wstate().missing_state)
    check(wstate() and not wstate().missing_state and wstate().state is False
          and conf().get("wifi_motion") == "on" and conf().get("wifi_motion_sensitivity") == "5",
          f"switched on: a steady level is no motion, kept in the settings file: {conf()}")
    for _ in range(60):                                 # someone walking through the path: 6 s
        rx_stat(random.randint(106, 118)); await asyncio.sleep(0.1)
        if wstate().state: break
    check(wstate().state is True, "a wobbling level is motion")
    rx_stat(112)
    await until(lambda: wstate().state is False, 10)
    check(wstate().state is False, "motion clears after the hold")
    # the kernel module's readings carry a frame counter; stuck (Android reloaded the Wi-Fi driver under the hook), the
    # sensor goes unknown after a while (3 s in the PC build, 60 s on the Echo) and comes back with the frames
    frames = 100
    def module(rcpi, step, hooked=1):
        nonlocal frames; frames += step
        path = e.env["HASSMIC_FAKE_WIFI"]       # whole or not at all: a counter read half written would count as a frame
        with open(path + ".new", "w") as f: f.write(f"RCPI RX0 = {rcpi}\nAGE = 12\nFRAMES = {frames}\nKIND = 5\nHOOKED = {hooked}\n")
        os.replace(path + ".new", path)
    for _ in range(12): module(112, 1); await asyncio.sleep(0.1)
    check(wstate().state is False and not wstate().missing_state, "the module's readings, counted up: still")
    module(112, 0, 0)
    stuck = "wifi motion: no frame from the access point for 3 s (the Wi-Fi driver is unloaded or was not hooked again"
    await until(lambda: wstate().missing_state and stuck in e.log(), 8)
    check(wstate().missing_state and stuck in e.log(), "the counter stuck, the driver not hooked: unknown, and the log says why")
    for _ in range(12): module(112, 1); await asyncio.sleep(0.1)
    await until(lambda: not wstate().missing_state and "wifi motion: frames again" in e.log(), 5)
    check(not wstate().missing_state and wstate().state is False and "wifi motion: frames again" in e.log(), "frames again: a reading again, still")
    # stuck with the driver hooked: no frames for another reason (Wi-Fi down), worded so
    module(112, 0, 1)
    down = "wifi motion: no frame from the access point for 3 s (Wi-Fi down?)"
    await until(lambda: wstate().missing_state and down in e.log(), 8)
    check(wstate().missing_state and down in e.log(), "the counter stuck, the driver hooked: unknown, Wi-Fi down?")
    for _ in range(12): module(112, 1); await asyncio.sleep(0.1)
    await until(lambda: not wstate().missing_state and e.log().count("wifi motion: frames again") == 2, 5)
    check(not wstate().missing_state and e.log().count("wifi motion: frames again") == 2, "frames again after that too")
    # no frame yet, and the driver not hooked: the "no readings" line says so instead of "not loaded yet?"
    path = e.env["HASSMIC_FAKE_WIFI"]
    with open(path + ".new", "w") as f: f.write("ERROR = no frame yet\nHOOKED = 0\n")
    os.replace(path + ".new", path)
    unhooked = "wifi motion: no readings for 5 s (the Wi-Fi driver is unloaded or was not hooked"
    await until(lambda: unhooked in e.log(), 9)
    check(unhooked in e.log(), "no frame yet, not hooked: the log says so")
    rx_stat(112)
    c.number_command(wsn.key, 8)
    await until(lambda: last3(wsn.key, NumberState) == 8 and conf().get("wifi_motion_sensitivity") == "8")
    check(last3(wsn.key, NumberState) == 8 and conf().get("wifi_motion_sensitivity") == "8", "sensitivity set and kept")
    page.set(wifi_motion="off")
    c, cby, st3 = await relist(c)
    check("wifi_motion" not in cby and conf().get("wifi_motion") == "off", "switched off again: the entities gone")
    # Ultrasound motion (the Echo 4, Echo Dot 4 and 5; here the stand-in): off by default; on, the sensor follows what
    # the front end reports, unknown while the microphones are off (whatever comes meanwhile), clear-or-what-comes after
    check("ultrasound_motion" not in cby and pv("ultrasound_motion") == 0, "ultrasound motion offered, off by default: no entity in Home Assistant")
    uspd("0")
    page.set(ultrasound_motion="on")
    c, cby, st3 = await relist(c)
    ubs, urg, usn = cby.get("ultrasound_motion"), cby.get("ultrasound_motion_range"), cby.get("ultrasound_motion_sensitivity")
    check(isinstance(ubs, BinarySensorInfo) and ubs.device_class == "motion"
          and isinstance(urg, SelectInfo) and list(urg.options) == ["Low", "Medium", "High"] and isinstance(usn, SelectInfo)
          and conf().get("ultrasound_motion") == "on", f"ultrasound motion on: the sensor and both choices listed, kept: {conf()}")
    ustate = lambda: ([x for x in st3 if isinstance(x, BinarySensorState) and x.key == ubs.key] or [None])[-1]
    await until(lambda: ustate() and not ustate().missing_state and ustate().state is False)
    check(ustate() and not ustate().missing_state and ustate().state is False, "nothing moving: clear")
    uspd("1"); await until(lambda: ustate().state is True)
    check(ustate().state is True, "motion reported: on")
    c.switch_command(cby["mute"].key, True)
    await until(lambda: ustate().missing_state)
    check(ustate().missing_state, "muted: unknown")
    uspd("0"); await asyncio.sleep(0.5); uspd("1"); await asyncio.sleep(0.5)
    check(ustate().missing_state, "muted: what the front end reports meanwhile is not passed on")
    c.switch_command(cby["mute"].key, False)
    await until(lambda: not ustate().missing_state, 15)    # under CI's load the mute's way through the core can take seconds
    check(not ustate().missing_state and ustate().state is False,
          f"unmuted: clear until the next report (the motion before the mute is not taken): missing {ustate().missing_state}, state {ustate().state}")
    uspd("0"); await asyncio.sleep(0.3); uspd("1"); await until(lambda: ustate().state is True)
    check(ustate().state is True, "unmuted: the next report counts")
    c.select_command(urg.key, "Low")
    await until(lambda: last3(urg.key, SelectState) == "Low" and conf().get("ultrasound_motion_range") == "low")
    check(last3(urg.key, SelectState) == "Low" and conf().get("ultrasound_motion_range") == "low", "range set from Home Assistant and kept")
    page.set(ultrasound_motion="off")
    c, cby, st3 = await relist(c)
    check("ultrasound_motion" not in cby and conf().get("ultrasound_motion") == "off", "switched off again: the entities gone")
    # Wi-Fi signal: off by default; on, a diagnostic dBm sensor: the mean of the last six readings, told as soon as it
    # moved 3 dB, a smaller move only once the report interval passed (5 s here, a minute on the Echo); no reading
    # (level 0) twice in a row unknown at once; off again, the entity gone
    check("wifi_signal" not in cby and pv("wifi_signal") == 0 and conf().get("wifi_signal") == "off",
          "Wi-Fi signal offered, off by default: no entity in Home Assistant")
    page.set(wifi_signal="on")
    c, cby, st3 = await relist(c)
    sig = cby.get("wifi_signal")
    check(isinstance(sig, SensorInfo) and sig.device_class == "signal_strength" and sig.unit_of_measurement == "dBm"
          and sig.entity_category == EntityCategory.DIAGNOSTIC and conf().get("wifi_signal") == "on",
          f"Wi-Fi signal switched on: a diagnostic signal strength sensor in dBm, kept in the settings file: {sig}")
    sstate = lambda: ([x for x in st3 if isinstance(x, SensorState) and x.key == sig.key] or [None])[-1]
    await until(lambda: sstate() and not sstate().missing_state and sstate().state == -57)
    check(sstate() and not sstate().missing_state and sstate().state == -57, f"the driver's 199. read as -57 dBm: {sstate()}")
    count = lambda: len([x for x in st3 if isinstance(x, SensorState) and x.key == sig.key])
    wireless(190); await until(lambda: sstate().state <= -64, 4)
    check(sstate().state <= -64, f"9 dB less: most of it told within six readings, not after the report interval: {sstate()}")
    await until(lambda: sstate().state == -66, 8)
    check(sstate().state == -66, f"the last dB or two once the interval passed: {sstate()}")
    n0 = count()
    wireless(189); await asyncio.sleep(1.5)
    check(count() == n0 and sstate().state == -66, f"1 dB less right after: not told before the report interval: {sstate()}")
    await until(lambda: sstate().state == -67, 8)
    check(sstate().state == -67, f"told once the interval passed: {sstate()}")
    wireless(0); await until(lambda: sstate().missing_state, 2.5)
    check(sstate().missing_state, "no reading (level 0, not associated): unknown, not 0 dBm")
    wireless(199); await until(lambda: not sstate().missing_state and sstate().state == -57, 2.5)
    check(not sstate().missing_state and sstate().state == -57, "a reading again: told at once")
    page.set(wifi_signal="off")
    c, cby, st3 = await relist(c)
    check("wifi_signal" not in cby and conf().get("wifi_signal") == "off", "switched off: the entity gone, kept in the settings file")
    wireless(190)                                    # another level meanwhile: nothing of before is told again
    page.set(wifi_signal="on")
    c, cby, st3 = await relist(c)
    sig = cby.get("wifi_signal")
    await until(lambda: sig and sstate() and not sstate().missing_state and sstate().state == -66)
    check(sig and sstate() and not sstate().missing_state and sstate().state == -66
          and not [x for x in st3 if isinstance(x, SensorState) and x.key == sig.key and not x.missing_state and x.state != -66],
          f"on again: listed, the reading at once, not the mean of before: {[x for x in st3 if isinstance(x, SensorState) and x.key == sig.key]}")
    # Ambient temperature (the Echo 4 and Dot 5's atsd; here the stand-in): off by default; on, a temperature sensor in
    # °C, the reading at registration at once, changes of a tenth or more; atsd gone: unknown after two polls, back by
    # itself; off, the entity gone
    check("ambient_temperature" not in cby and pv("ambient_temperature") == 0 and conf().get("ambient_temperature") in (None, "off"),
          "ambient temperature offered, off by default: no entity in Home Assistant")
    atsd("21.5")
    page.set(ambient_temperature="on")
    c, cby, st3 = await relist(c)
    amb = cby.get("ambient_temperature")
    check(isinstance(amb, SensorInfo) and amb.device_class == "temperature" and amb.unit_of_measurement == "°C"
          and amb.accuracy_decimals == 1 and conf().get("ambient_temperature") == "on",
          f"ambient temperature switched on: a temperature sensor in °C, kept in the settings file: {amb}")
    astate = lambda: ([x for x in st3 if isinstance(x, SensorState) and x.key == amb.key] or [None])[-1]
    await until(lambda: astate() and not astate().missing_state and abs(astate().state - 21.5) < 0.01)
    check(astate() and not astate().missing_state and abs(astate().state - 21.5) < 0.01, f"atsd's reading: {astate()}")
    atsd("23.4"); await until(lambda: abs(astate().state - 23.4) < 0.01, 3)
    check(abs(astate().state - 23.4) < 0.01, f"a change told: {astate()}")
    atsd("down"); await until(lambda: astate().missing_state, 4)
    check(astate().missing_state, "atsd gone: unknown")
    atsd("20.1"); await until(lambda: not astate().missing_state and abs(astate().state - 20.1) < 0.01, 4)
    check(not astate().missing_state and abs(astate().state - 20.1) < 0.01 and "registering again" in e.log(),
          f"atsd back: registered again by itself, the reading told: {astate()}")
    atsd("gone"); await until(lambda: astate().missing_state, 4)    # stopped as on the Echo 4: calls fail, registration kept
    check(astate().missing_state, "atsd stopped: unknown")
    atsd("22.0"); await until(lambda: not astate().missing_state and abs(astate().state - 22.0) < 0.01, 4)
    check(not astate().missing_state and abs(astate().state - 22.0) < 0.01 and "atsd is back, registering again" in e.log(),
          f"a new atsd: registered anew (its callbacks), the reading told: {astate()}")
    page.set(ambient_temperature="off")
    c, cby, st3 = await relist(c)
    check("ambient_temperature" not in cby and conf().get("ambient_temperature") == "off", "switched off: the entity gone, kept in the settings file")
    # The audio jack (the Echo 4's ACCDET; here the stand-in): off by default; on, a binary sensor of device class plug,
    # a plug in and out told, the device gone: unknown, back by itself; off, the entity gone
    check("audio_jack" not in cby and pv("audio_jack") == 0 and conf().get("audio_jack") in (None, "off"),
          "audio jack offered, off by default: no entity in Home Assistant")
    jack("1")
    page.set(audio_jack="on")
    c, cby, st3 = await relist(c)
    jbs = cby.get("audio_jack")
    check(isinstance(jbs, BinarySensorInfo) and jbs.device_class == "plug" and jbs.name == "Audio jack"
          and conf().get("audio_jack") == "on", f"audio jack switched on: a plug sensor, kept in the settings file: {jbs}")
    jstate = lambda: ([x for x in st3 if isinstance(x, BinarySensorState) and x.key == jbs.key] or [None])[-1]
    await until(lambda: jstate() and not jstate().missing_state and jstate().state)
    check(jstate() and not jstate().missing_state and jstate().state, f"a plug in: on, {jstate()}")
    jack("0"); await until(lambda: not jstate().missing_state and not jstate().state, 3)
    check(not jstate().missing_state and not jstate().state and "audio jack: no plug" in e.log(), f"the plug out: off, {jstate()}")
    jack("gone"); await until(lambda: jstate().missing_state, 3)
    check(jstate().missing_state, f"the device gone: unknown, {jstate()}")
    jack("1"); await until(lambda: not jstate().missing_state and jstate().state, 3)
    check(not jstate().missing_state and jstate().state, f"the device back: on again by itself, {jstate()}")
    page.set(audio_jack="off")
    c, cby, st3 = await relist(c)
    check("audio_jack" not in cby and conf().get("audio_jack") == "off", "switched off: the entity gone, kept in the settings file")

wireless(199)
atsd("21.5")
jack("0")
run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT), {"HASSMIC_FAKE_SOUND_WINDOW": "3000", "HASSMIC_FAKE_ULTRASOUND": USPD,
                                                     "HASSMIC_PROC_WIRELESS": WIRELESS, "HASSMIC_WIFIRSSI_MS": "200:5000",
                                                     "HASSMIC_FAKE_AMBTEMP": ATSD, "HASSMIC_AMBTEMP_TIMES": "200:200",
                                                     "HASSMIC_FAKE_JACK": JACK}, log=True)
