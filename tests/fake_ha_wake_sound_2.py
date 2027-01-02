#!/usr/bin/env python3
"""Home Assistant's side of the ESPHome native API against build/hassmic-host (tests/esphome_common.py): the wake
sound of the second wake word (issue #503).  Two wake words listen ("Wake word" and "Wake word 2"); "Wake sound" is the
first one's tone, "Wake sound 2" a select of Same as Wake sound / Off / On / Automatic for the second.  A silent capture
so that Automatic takes the pause and plays.  The PC's wake word comes from the slot HASSMIC_FAKE_WAKE_SLOT names: 0 for
the first word, 1 for the second.  Checks the select in Home Assistant, its saved value, and which wake word plays a
tone with each setting."""
import asyncio, os, struct, tempfile
from aioesphomeapi import SelectInfo, SelectState, VoiceAssistantEventType as Ev
from esphome_common import check, until, sync, home_assistant, run

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17271, 17272, 17273, 17274, 17275


def silent(path):
    with open(path, "wb") as f:
        f.write(struct.pack("<%dh" % (16000 * 4), *([0] * (16000 * 4))))


async def one(e, ha, slot, wait_auto=False):
    """a wake word in SLOT: the earcon count when its run started (after the 1 s pause when wait_auto)"""
    open(e.slotfile, "w").write(f"{slot}\n")
    log = e.log(); n_ear = log.count("earcon: "); n_dec = log.count("wake sound: nothing said within")
    ha.va.started.clear(); ha.va.mic.clear(); ha.va.stopped.clear()
    e.wake()
    await asyncio.wait_for(ha.va.started.wait(), 5)
    if wait_auto:
        await until(lambda: e.log().count("wake sound: nothing said within") > n_dec, 3)
        await sleep_until_earcon(e, n_ear)
    else:
        await asyncio.sleep(0.5)
    n = e.log().count("earcon: ") - n_ear
    ha.cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
    ha.cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_VAD_END, None)
    ha.cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
    await sync(ha.cli)
    return n


async def sleep_until_earcon(e, n_ear):
    await until(lambda: e.log().count("earcon: ") > n_ear, 2)


async def main(e):
    e.slotfile = e.env["HASSMIC_FAKE_WAKE_SLOT"]
    ha = await home_assistant(e)
    c, by = ha.cli, ha.by
    ws2 = by.get("wake_sound_2")
    check(isinstance(ws2, SelectInfo) and list(ws2.options) == ["Same as Wake sound", "Off", "On", "Automatic"]
          and int(ws2.entity_category) == 1, f"Wake sound 2 is a select in Home Assistant: {type(ws2).__name__} {getattr(ws2, 'options', None)}")
    await until(lambda: ha.last(ws2.key, SelectState) is not None)
    check(ha.last(ws2.key, SelectState) == "Same as Wake sound" and e.pv("wake_sound_2") == 0,
          f"a new Echo follows Wake sound: {ha.last(ws2.key, SelectState)} / {e.pv('wake_sound_2')}")
    c.select_command(ws2.key, "Off"); await until(lambda: ha.last(ws2.key, SelectState) == "Off")
    check(e.conf().get("wake_sound_2") == "off" and e.pv("wake_sound_2") == 1, f"Off from Home Assistant, kept: {e.conf().get('wake_sound_2')}")
    c.select_command(ws2.key, "Same as Wake sound"); await until(lambda: ha.last(ws2.key, SelectState) == "Same as Wake sound")
    check(e.conf().get("wake_sound_2") == "same", "back to Same as Wake sound, saved")

    # two wake words listen: the first ("Alexa") and the second ("Echo")
    await c.set_voice_assistant_configuration(["alexa", "echo-de"]); await sync(c)
    check(await until(lambda: "wake word: second \"Echo\"" in e.log(), 5), "the second wake word listens")

    e.page.set(wake_sound="on", wake_sound_2="off")
    await until(lambda: ha.last(by["wake_sound"].key, SelectState) == "On" and ha.last(ws2.key, SelectState) == "Off")
    check(await one(e, ha, 0) == 1, "first wake word: its tone, with the second's off")
    check(await one(e, ha, 1) == 0, "second wake word: silent, the first's On not used")

    e.page.set(wake_sound="off", wake_sound_2="on"); await until(lambda: ha.last(ws2.key, SelectState) == "On")
    check(await one(e, ha, 0) == 0, "first wake word: silent, its own Off")
    check(await one(e, ha, 1) == 1, "second wake word: its tone, with the first's off")

    e.page.set(wake_sound="on", wake_sound_2="same"); await until(lambda: ha.last(ws2.key, SelectState) == "Same as Wake sound")
    check(await one(e, ha, 1) == 1, "Same as Wake sound follows the first's On")

    e.page.set(wake_sound="auto", wake_sound_2="off"); await until(lambda: ha.last(ws2.key, SelectState) == "Off")
    n0 = e.log().count("wake sound: nothing said within")
    check(await one(e, ha, 0, wait_auto=True) == 1 and e.log().count("wake sound: nothing said within") > n0,
          "first wake word on Automatic: its tone in the pause")
    n0 = e.log().count("wake sound: nothing said within")
    check(await one(e, ha, 1, wait_auto=True) == 0 and e.log().count("wake sound: nothing said within") == n0,
          "second wake word Off: no wait, no tone")

    e.page.set(wake_sound="off", wake_sound_2="auto"); await until(lambda: e.pv("wake_sound_2") == 3)
    n0 = e.log().count("wake sound: nothing said within")
    check(await one(e, ha, 1, wait_auto=True) == 1 and e.log().count("wake sound: nothing said within") > n0,
          "second wake word on Automatic: its tone in the pause")


if __name__ == "__main__":
    cap = tempfile.mktemp(suffix=".raw"); slot = tempfile.mktemp(suffix=".slot"); silent(cap)
    try: run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT), {"HASSMIC_CAP": cap, "HASSMIC_FAKE_WAKE_SLOT": slot}, log=True)
    finally:
        for f in (cap, slot):
            if os.path.exists(f): os.unlink(f)
