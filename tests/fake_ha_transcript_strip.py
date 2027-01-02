#!/usr/bin/env python3
"""Issue #467: transcript_strip, a regular expression removed from speech-to-text's transcript before the Echo compares
"stop", "hang up" and "answer".  A speaker-recognition proxy appends "[Recognized speaker: ...]" to what was said; with
the pattern set, "Stop [Recognized speaker: ...]" stops a ringing timer, without it the sentence is a request.  Also:
the setting is on the page, validated, saved, exported and imported like any other."""
import asyncio, json, signal, subprocess
from aioesphomeapi import VoiceAssistantEventType as Ev, VoiceAssistantTimerEventType as Tm, BinarySensorState
from esphome_common import check, until, sync, run, home_assistant, port_open
from webclient import Browser

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17201, 17202, 17203, 17204, 17205


async def main(e):
    proc, env, play, page, conf = e.proc, e.env, e.play, e.page, e.conf
    ha = await home_assistant(e)
    va, cli, by, started = ha.va, ha.cli, ha.by, ha.va.started
    ring = by.get("timer_ringing")

    # the setting on the page: type text, empty at first
    st = page.state()
    row = next((x for x in st["settings"] if x["name"] == "transcript_strip"), None)
    check(row is not None and row["type"] == "text" and row["text"] == "", f"transcript_strip is a text setting, empty: {row}")

    # an invalid pattern is refused, and nothing is saved
    r = page.set(transcript_strip="[unclosed")
    check(r.get("applied") == 0 and "transcript_strip" in r.get("errors", "") and conf().get("transcript_strip") in (None, ""),
          f"an invalid pattern is refused: {r}, {conf().get('transcript_strip')!r}")

    # issue #467's own example, with the space before the note removed too
    pat = r"[[:space:]]*\[(Recognized|Speaker not recognized).*"
    r = page.set(transcript_strip=pat)
    check(r.get("applied") == 1 and not r.get("errors") and conf().get("transcript_strip") == pat,
          f"the pattern is saved: {r}, {conf().get('transcript_strip')}")
    row = next(x for x in page.state()["settings"] if x["name"] == "transcript_strip")
    check(row["text"] == pat, "the page shows it back")

    # without a ringing timer and with no "stop" in the stripped text, the request goes on: nothing cancelled
    async def ring_timer():
        cli.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t1", "tea", 60, 0, False)
        await until(lambda: ha.last(ring.key, BinarySensorState) is True)
    async def transcript(text):
        started.clear(); va.stopped.clear()
        proc.send_signal(signal.SIGUSR1); await asyncio.wait_for(started.wait(), 5)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": text})
    await ring_timer()
    await transcript("Stop [Recognized speaker: Johannes (role: Admin), confidence 81.5%.]")
    await until(lambda: va.stopped)
    check(va.stopped == [True] and ha.last(ring.key, BinarySensorState) is False,
          f"with the pattern set, \"Stop [Recognized speaker: ...]\" stops the ring and cancels the run: {va.stopped}")
    # another question with a note goes on to Home Assistant
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    await ring_timer()
    await transcript("What time is it [Recognized speaker: Johannes.]")
    await sync(cli); await asyncio.sleep(0.3)
    check(not va.stopped and ha.last(ring.key, BinarySensorState) is True,
          f"a question with a note leaves the ring ringing: stops {va.stopped}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    # and with the pattern cleared, the same sentence does not stop the ring
    page.set(transcript_strip="")
    await transcript("Stop [Recognized speaker: Johannes.]")
    await sync(cli); await asyncio.sleep(0.3)
    check(not va.stopped and ha.last(ring.key, BinarySensorState) is True,
          f"cleared, the sentence does not stop the ring: stops {va.stopped}")
    cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None); await sync(cli)
    proc.send_signal(signal.SIGUSR2); await until(lambda: ha.last(ring.key, BinarySensorState) is False)

    # export and import carry it
    page.set(transcript_strip=pat)
    st_, _, text = page.call("GET", "/api/export"); text = text.decode()
    check(f"transcript_strip={pat}\n" in text, f"export carries the pattern: {text!r}")
    page.set(transcript_strip="")
    st_, _, body = page.call("POST", "/api/set", text.encode())
    r = json.loads(body)
    check(r["applied"] > 0 and conf().get("transcript_strip") == pat, f"import brings it back: {r}, {conf().get('transcript_strip')}")
    # the setting outlives a restart
    args = proc.args
    proc.terminate(); proc.wait()
    e.proc = proc = subprocess.Popen(args, env=env, stderr=subprocess.DEVNULL)
    await until(lambda: port_open(PORT), 5)
    page = Browser(WEB)
    check(page.login_with_button(proc), "settings page after the restart")
    row = next(x for x in page.state()["settings"] if x["name"] == "transcript_strip")
    check(row["text"] == pat, f"after a restart the pattern is still there: {row}")


if __name__ == "__main__":
    run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT))
