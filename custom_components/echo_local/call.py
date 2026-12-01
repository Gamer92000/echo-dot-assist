"""Drop In on an Echo from a Home Assistant dashboard: a websocket for the call card
(frontend/echo-local-call-card.js), relayed to the Echo's call channel (api.py Echo.drop_in, web.c /api/call).

    GET /api/echo_local/call/<the Echo's node>      websocket; opened with a signed path (auth/sign_path), so only a
                                                     logged-in user of Home Assistant gets here: an administrator, or
                                                     any person where the Echo's option OPT_CALL_ANYONE says so; never
                                                     the users Echo Local makes for the Echos' screens (ks.py) nor
                                                     system users

To the card:   text {"state": "ringing" | "connected" | "idle"} and {"error": "<the Echo's refusal>"}
               binary b"A" + 640 bytes (20 ms of 16 kHz s16le: the Echo's microphone, through the call's gate and gain)
               binary b"V" + type u8 + pts u64 LE (us) + H.264 Annex B (camera.h's records: 1 config, 2 key, 3 frame)
From it:       binary b"A" + 640 bytes (its microphone, or silence: sent all along, the call's keepalive)
               binary b"V" + type u8 + pts u64 LE (us) + H.264 Annex B (its camera, WebCodecs; key frames with SPS/PPS)
                      for the Echo Show's screen (the camera entity's shows_video): passed on as it comes
               text {"hangup": true}

Video and sound go through as they were made, both ways; nothing is kept here."""
from __future__ import annotations

import asyncio
import json
import logging
import struct

from aiohttp import WSMsgType, web

from homeassistant.components.http import HomeAssistantView
from homeassistant.core import HomeAssistant

from .api import EchoAuthError, EchoError
from .const import DOMAIN
from .ks import DATA_USER

_LOGGER = logging.getLogger(__name__)
CALL_PATH = "/api/echo_local/call/{echo}"
# a call opens the Echo's microphone (and camera) into the room: an administrator's by default, as its settings page
OPT_CALL_ANYONE = "call_anyone"


class CallView(HomeAssistantView):
    url = CALL_PATH
    name = "api:echo_local:call"
    requires_auth = True

    async def get(self, request: web.Request, echo: str) -> web.StreamResponse:
        hass: HomeAssistant = request.app["hass"]
        user = request["hass_user"]
        entries = hass.config_entries.async_entries(DOMAIN)
        if user.id in {e.data.get(DATA_USER) for e in entries} or user.system_generated:
            raise web.HTTPForbidden()               # an Echo's own screen does not drop in on Echos
        entry = next((e for e in entries if e.unique_id == echo), None)
        if not entry or not getattr(entry, "runtime_data", None):
            raise web.HTTPNotFound()
        if not user.is_admin and not entry.options.get(OPT_CALL_ANYONE):
            raise web.HTTPForbidden()
        ws = web.WebSocketResponse(heartbeat=20, max_msg_size=1 << 20)
        await ws.prepare(request)
        try:
            call = await entry.runtime_data.echo.drop_in()
        except EchoAuthError:
            await ws.send_str(json.dumps({"error": "Home Assistant is not let in on this Echo any more"}))
            entry.async_start_reauth(hass)
            await ws.close(); return ws
        except EchoError as e:
            await ws.send_str(json.dumps({"error": str(e)}))
            await ws.close(); return ws
        _LOGGER.info("%s: Drop In from %s", entry.title, user.name)

        async def down() -> None:                   # the Echo -> the card
            while (r := await call.recv()) is not None:
                if r[0] == "S":
                    await ws.send_str(json.dumps({"state": r[1]}))
                    if r[1] == "idle":
                        return
                elif r[0] == "A":
                    await ws.send_bytes(b"A" + r[1])
                elif r[0] == "V":
                    t, pts, data = r[1]
                    await ws.send_bytes(b"V" + bytes([t]) + struct.pack("<Q", pts) + data)

        async def up() -> None:                     # the card -> the Echo
            async for m in ws:
                if m.type == WSMsgType.BINARY and m.data[:1] == b"A" and len(m.data) == 1 + 640:
                    await call.audio(m.data[1:])
                elif m.type == WSMsgType.BINARY and m.data[:1] == b"V" and len(m.data) > 10:
                    await call.video(m.data[1], struct.unpack_from("<Q", m.data, 2)[0], m.data[10:])
                elif m.type == WSMsgType.TEXT:
                    try:
                        if json.loads(m.data).get("hangup"):
                            return
                    except ValueError:
                        pass

        tasks = [asyncio.ensure_future(down()), asyncio.ensure_future(up())]
        try:
            await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        except (ConnectionError, EchoError) as e:
            _LOGGER.debug("%s: call: %s", entry.title, e)
        finally:
            for t in tasks:
                t.cancel()
            await call.hangup()
            if not ws.closed:
                try:
                    await ws.send_str(json.dumps({"state": "idle"}))
                except ConnectionError:
                    pass
                await ws.close()
            _LOGGER.info("%s: Drop In ended", entry.title)
        return ws


async def async_setup(hass: HomeAssistant) -> None:
    hass.http.register_view(CallView())
