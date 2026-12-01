"""The sidebar panel's commands (frontend/panel.js): the Echos, what Echo Local set up on each, and each Echo's own
settings page framed (web.c's, port 28931).  Administrators only: the settings page changes everything on the Echo.

    echo_local/list                      the Echos added (title, node, the page's address, what setup.py and ks.py did)
                                         and those found but not added yet (zeroconf flows waiting under Devices)
    echo_local/let_in   {echo, pub}      the framed page's browser key let in by Echo Local (web.c /api/clients/add),
                                         so that no browser waits for the Echo's button to open its page here
    echo_local/setup    {echo}           ESPHome, Drop In and Kiosk Satellite set up again now

The framed page is plain HTTP: a Home Assistant opened over HTTPS has the browser refuse it (mixed content), and the
panel then offers the page in a tab of its own."""
from __future__ import annotations

import voluptuous as vol

from homeassistant.components import websocket_api
from homeassistant.core import HomeAssistant, callback

from . import ks, setup as one_click
from .api import EchoError
from .const import DOMAIN


def _entries(hass: HomeAssistant):
    return hass.config_entries.async_entries(DOMAIN)


def _entry(hass: HomeAssistant, echo: str):
    return next((e for e in _entries(hass) if e.unique_id == echo), None)


async def async_setup(hass: HomeAssistant) -> None:
    for c in (ws_list, ws_let_in, ws_setup):
        websocket_api.async_register_command(hass, c)


@websocket_api.require_admin
@websocket_api.websocket_command({vol.Required("type"): "echo_local/list"})
@callback
def ws_list(hass: HomeAssistant, connection, msg: dict) -> None:
    echos = []
    for e in _entries(hass):
        host, port = e.data.get("host", ""), e.data.get("port", 28931)
        echos.append({"echo": e.unique_id or "", "title": e.title, "entry_id": e.entry_id, "host": host,
                      "page": f"http://{host}:{port}/", "loaded": hasattr(e, "runtime_data"),
                      "setup": hass.data.get(f"{DOMAIN}_setup", {}).get(e.entry_id, {}),
                      "kiosk_satellite": ks.status(hass, e),
                      "esphome": bool(one_click.esphome_entry(hass, host, e.data.get("mac", "")))})
    found = [{"flow_id": f["flow_id"], "name": (f.get("context", {}).get("title_placeholders") or {}).get("name", ""),
              "step": f.get("step_id")}
             for f in hass.config_entries.flow.async_progress_by_handler(DOMAIN) if f.get("context", {}).get("source") == "zeroconf"]
    connection.send_result(msg["id"], {"echos": echos, "found": found})


@websocket_api.require_admin
@websocket_api.websocket_command({vol.Required("type"): "echo_local/let_in", vol.Required("echo"): str,
                                  vol.Required("pub"): vol.All(str, vol.Match(r"^[0-9a-f]{64}$"))})
@websocket_api.async_response
async def ws_let_in(hass: HomeAssistant, connection, msg: dict) -> None:
    e = _entry(hass, msg["echo"])
    if e is None or not hasattr(e, "runtime_data"):
        connection.send_error(msg["id"], "not_found", "no such Echo (or not loaded)")
        return
    user = connection.user.name if connection.user else "someone"
    try:
        await e.runtime_data.echo.let_in(msg["pub"], f"Home Assistant panel ({user})")
    except EchoError as err:
        connection.send_error(msg["id"], "echo", str(err))
        return
    connection.send_result(msg["id"], {"login": "approved"})


@websocket_api.require_admin
@websocket_api.websocket_command({vol.Required("type"): "echo_local/setup", vol.Required("echo"): str})
@websocket_api.async_response
async def ws_setup(hass: HomeAssistant, connection, msg: dict) -> None:
    e = _entry(hass, msg["echo"])
    if e is None or not hasattr(e, "runtime_data"):
        connection.send_error(msg["id"], "not_found", "no such Echo (or not loaded)")
        return
    echo = e.runtime_data.echo
    # again on purpose: the marks that keep a start from redoing them are cleared
    hass.config_entries.async_update_entry(e, data={k: v for k, v in e.data.items()
                                                    if k not in (one_click.DATA_ESPHOME, one_click.DATA_DROPIN, ks.DATA_SENT)})
    out = await one_click.run(hass, e, echo.host, e.data.get("mac", ""), int(echo.hello.get("api") or 0))
    try:
        await ks.setup(hass, e, echo, await echo.state())
    except EchoError as err:
        out["kiosk_satellite"] = str(err)
    connection.send_result(msg["id"], {**out, "kiosk_satellite": ks.status(hass, e)})
