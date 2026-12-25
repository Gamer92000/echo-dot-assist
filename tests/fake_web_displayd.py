#!/usr/bin/env python3
"""DisplayD settings and text routes through the signed web page and ESPHome API."""
import json, os, subprocess, tempfile
from aioesphomeapi import NumberInfo, SwitchInfo, TextInfo, TextState
from esphome_common import ROOT, check, home_assistant, run, until
from webclient import req

PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT = 17201, 17202, 17203, 17204, 17205
TRACE = tempfile.mktemp()


def trace():
    try: return open(TRACE).read().splitlines()
    except OSError: return []


async def main(e):
    ha = await home_assistant(e)
    c, by = ha.cli, ha.by
    expected = {"matrix_display", "matrix_display_adaptive_brightness", "matrix_display_brightness", "display_text_timeout", "matrix_display_24_hour_clock"}
    check(expected <= set(by) and isinstance(by.get("matrix_display"), SwitchInfo)
          and isinstance(by.get("matrix_display_adaptive_brightness"), SwitchInfo)
          and isinstance(by.get("matrix_display_brightness"), NumberInfo)
          and isinstance(by.get("display_text_timeout"), NumberInfo)
          and isinstance(by.get("matrix_display_24_hour_clock"), SwitchInfo)
          and isinstance(by.get("matrix_display_text"), TextInfo)
          and by["matrix_display_text"].max_length == 255,
          f"DisplayD switches and number entities listed: {sorted(expected & set(by))}")
    services = (await c.list_entities_services())[1]
    svc = next((s for s in services if s.name == "matrix_display_text"), None)
    check(svc is not None and [a.name for a in svc.args] == ["text"], f"the text action lists one text argument: {svc}")

    b = e.page
    for name, value, call in (("display_on", "off", "power 0"),
                              ("display_adaptive_brightness", "off", "adaptive 0"),
                              ("display_brightness", 72, "brightness 72 cause 1"),
                              ("display_adaptive_brightness", "on", "adaptive 1"),
                              ("display_brightness", 73, "brightness 73 cause 2"),
                              ("display_text_timeout", 17, None),
                              ("display_clock_24h", "on", "time_format 1")):
        result = b.set(**{name: value})
        check(result.get("applied") == 1 and e.conf().get(name) == str(value), f"{name} persisted through the signed page")
        if call: check(call in trace(), f"{name} reached the DisplayD adapter: {trace()}")

    e.proc.terminate()
    e.proc.wait(timeout=5)
    open(TRACE, "w").close()
    e.proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", str(e.PORT), "-n", "Echo Dot", "-L", "-W", str(e.WEB), "-b", os.path.join(e.state, "keypad")], env=e.env)
    expected_restore = ("brightness 73 cause 2", "adaptive 1", "time_format 1", "power 0")
    await until(lambda: all(call in trace() for call in expected_restore))
    check(all(call in trace() for call in expected_restore),
          f"saved display brightness, adaptive mode and power are restored after restart: {trace()}")
    ha = await home_assistant(e)
    c = ha.cli
    services = (await c.list_entities_services())[1]
    svc = next((s for s in services if s.name == "matrix_display_text"), None)

    text = "Thanks ☁️"
    st, _, body = b.call("POST", "/api/display/text", json.dumps({"text": text}).encode())
    result = json.loads(body)
    check(st == 200 and result == {"queued": True, "timeout": 17} and "render 17 5468616e6b7320e29881" in trace(),
          f"the signed web action sends Unicode symbols without emoji presentation selectors: {result}, {trace()}")
    body = json.dumps({"text": "x" * 256}).encode()
    st, _, _ = req(WEB, "POST", "/api/display/text", body, b.headers("POST", "/api/display/text", body))
    check(st == 400, "text over the 255-byte limit is refused")
    body = b'{"text":"before\\u0000after"}'
    st, _, _ = req(WEB, "POST", "/api/display/text", body, b.headers("POST", "/api/display/text", body))
    check(st == 400, "embedded NUL text is refused")

    if svc:
        await c.execute_service(svc, {"text": "Café ☁️"})
        await until(lambda: "render 17 436166c3a920e29881" in trace())
        check("render 17 436166c3a920e29881" in trace(), "ESPHome uses the configured timeout and normalizes emoji presentation selectors")
    text_entity = by["matrix_display_text"]
    c.text_command(text_entity.key, "Native ☁️")
    await until(lambda: "render 17 4e617469766520e29881" in trace()
                and any(isinstance(x, TextState) and x.key == text_entity.key and x.state == "Native ☁️" for x in ha.states))
    check("render 17 4e617469766520e29881" in trace()
          and any(isinstance(x, TextState) and x.key == text_entity.key and x.state == "Native ☁️" for x in ha.states),
          "Home Assistant text entity renders Unicode and reports the last submitted text")


run(main, (PORT, HTTP_PORT, WEB, HTTPS_PORT, SELF_PORT), {"HASSMIC_FAKE_DISPLAYD": "1", "HASSMIC_FAKE_DISPLAYD_LOG": TRACE}, log=True)
