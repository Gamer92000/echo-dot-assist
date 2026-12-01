"""The Echo's settings page through Home Assistant (as add-ons' ingress): the panel frames
/api/echo_local/ui/<session>/, which this hands on to http://<the entry's host>:<its port>/.  The Echo's page is plain
HTTP on the LAN: a Home Assistant opened over HTTPS (the app, a remote URL) could not frame it, nor reach the Echo at
all from outside.

    echo_local/ui_session {echo}       websocket, administrators: {path} of a new session for that Echo

A frame sends no bearer token, so the session is the only authorization of the view (requires_auth False): 32 random
bytes, bound to the entry and the administrator who asked, ended by 12 h without use, at most SESSIONS_PER_USER a
user, kept in memory only (a restart of Home Assistant ends them all).  At every request the user must still be an
active administrator and the entry loaded; else 404, as an unknown session.  Nothing of Home Assistant's own goes to
the Echo (only the headers the page's signed protocol uses), and the page's own login still applies: every API call is
signed with a browser key the Echo let in (the panel's let_in, web.c /api/clients/add).

The page runs sandboxed in an opaque origin of its own (panel.js's frame without allow-same-origin, and SANDBOX on the
HTML itself, should it be opened by its address): its HTML and script are the Echo's, unsigned over plain HTTP, and in
Home Assistant's origin they could read the administrator's login.  So its own requests come from origin "null" and
are answered with CORS: "*" without credentials (the session is in the path, nothing rides on cookies), its headers
allowed and the X-HM-* ones exposed, OPTIONS answered here."""
from __future__ import annotations

import logging
import secrets
import time

import aiohttp
import voluptuous as vol
from aiohttp import web
from yarl import URL

from homeassistant.components import websocket_api
from homeassistant.components.http import HomeAssistantView
from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_create_clientsession
from homeassistant.helpers.http import request_handler_factory

from .api import DEFAULT_PORT
from .const import DOMAIN

_LOGGER = logging.getLogger(__name__)

PREFIX = "/api/echo_local/ui/"
SESSIONS = "echo_local_ui_sessions"
CLIENT = "echo_local_ui_client"
IDLE_S = 12 * 3600
SESSIONS_PER_USER = 8
BODY_MAX = 2 << 20                      # the page's uploads go in pieces of 256 kB (web.c ART_CHUNK_MAX and the like)
# what the page's signed protocol sends and reads (web/app.js Echo.call, web.c): nothing else crosses either way
REQ_HEADERS = ("Content-Type", "X-HM-Pub", "X-HM-Ctr", "X-HM-Mac", "X-HM-Ticket")
RESP_HEADERS = ("Content-Type", "Content-Encoding", "Cache-Control")
SANDBOX = "allow-scripts allow-forms allow-popups allow-popups-to-escape-sandbox allow-downloads allow-modals"
CORS = {"Access-Control-Allow-Origin": "*", "Access-Control-Allow-Methods": "GET, HEAD, POST, OPTIONS",
        "Access-Control-Allow-Headers": ", ".join(REQ_HEADERS), "Access-Control-Max-Age": "600"}


def _sessions(hass: HomeAssistant) -> dict:
    return hass.data.setdefault(SESSIONS, {})


def new_session(hass: HomeAssistant, entry_id: str, user_id: str) -> str:
    now, s = time.monotonic(), _sessions(hass)
    for k in [k for k, v in s.items() if now - v["used"] > IDLE_S]:
        del s[k]
    mine = sorted((v["used"], k) for k, v in s.items() if v["user"] == user_id)
    for _, k in mine[: max(0, len(mine) - SESSIONS_PER_USER + 1)]:
        del s[k]                                       # the oldest go
    key = secrets.token_hex(32)
    s[key] = {"entry": entry_id, "user": user_id, "used": now}
    return key


@websocket_api.require_admin
@websocket_api.websocket_command({vol.Required("type"): "echo_local/ui_session", vol.Required("echo"): str})
@websocket_api.async_response
async def ws_ui_session(hass: HomeAssistant, connection, msg: dict) -> None:
    e = next((x for x in hass.config_entries.async_entries(DOMAIN) if x.unique_id == msg["echo"]), None)
    if e is None or not hasattr(e, "runtime_data"):
        connection.send_error(msg["id"], "not_found", "no such Echo (or not loaded)")
        return
    connection.send_result(msg["id"], {"path": f"{PREFIX}{new_session(hass, e.entry_id, connection.user.id)}/"})



class _OwnCors:
    """Routes added as HomeAssistantView.register adds them, but never handed to Home Assistant's CORS: where
    http's cors_allowed_origins has any origin (many installs; the cloud adds one), aiohttp_cors puts an OPTIONS
    handler of its own on every view's resource, which collides with this view's at setup (ValueError: "already has
    OPTIONS handler", the entry never loads) and would refuse the opaque frame's preflight anyway.  These views
    answer CORS themselves: `*` without credentials, the session being in the path"""
    def register(self, hass, app, router) -> None:
        for method in ("get", "post", "put", "patch", "delete", "head", "options"):
            if (handler := getattr(self, method, None)):
                router.add_route(method, self.url, request_handler_factory(hass, self, handler))


class UiView(_OwnCors, HomeAssistantView):
    url = PREFIX + "{session}/{path:.*}"
    name = "api:echo_local:ui"
    requires_auth = False                  # a frame carries no bearer token: the session is the authorization

    async def _entry(self, hass: HomeAssistant, session: str):
        v = _sessions(hass).get(session)
        if not v or time.monotonic() - v["used"] > IDLE_S:
            _sessions(hass).pop(session, None)
            return None
        user = await hass.auth.async_get_user(v["user"])
        entry = hass.config_entries.async_get_entry(v["entry"])
        if not user or not user.is_active or not user.is_admin or not entry or not hasattr(entry, "runtime_data"):
            _sessions(hass).pop(session, None)
            return None
        v["used"] = time.monotonic()
        return entry

    async def _forward(self, request: web.Request, session: str) -> web.StreamResponse:
        hass: HomeAssistant = request.app["hass"]
        entry = await self._entry(hass, session)
        if entry is None:
            raise web.HTTPNotFound()
        # the path and query byte for byte as the page sent them: its signature is over the Echo's own path (an encoded
        # file name in it, /api/artifact/read/...): decoded and quoted again it would no longer verify
        raw = request.raw_path
        rest = raw[len(PREFIX) + len(session):] or "/"
        base = URL.build(scheme="http", host=entry.data["host"], port=int(entry.data.get("port", DEFAULT_PORT)))
        target = URL(str(base).rstrip("/") + rest, encoded=True)
        body = None
        if request.method == "POST":
            if (request.content_length or 0) > BODY_MAX:
                raise web.HTTPRequestEntityTooLarge(max_size=BODY_MAX, actual_size=request.content_length)
            buf = bytearray()
            async for chunk in request.content.iter_chunked(65536):
                buf += chunk
                if len(buf) > BODY_MAX:
                    raise web.HTTPRequestEntityTooLarge(max_size=BODY_MAX, actual_size=len(buf))
            body = bytes(buf)
        headers = {k: request.headers[k] for k in REQ_HEADERS if k in request.headers}
        client = hass.data.get(CLIENT)
        if client is None:
            # gzip'd assets (web.c's Content-Encoding: gzip) handed on as they are, not unpacked on the way
            client = hass.data[CLIENT] = async_create_clientsession(hass, auto_cleanup=True, auto_decompress=False)
        try:
            up = await client.request(request.method, target, data=body, headers=headers, allow_redirects=False,
                                      timeout=aiohttp.ClientTimeout(total=None, connect=10, sock_read=60))
        except (aiohttp.ClientError, TimeoutError) as e:
            _LOGGER.debug("%s: the settings page: %s", entry.title, e)
            raise web.HTTPBadGateway(text=f"{entry.title} does not answer") from e
        try:
            out = web.StreamResponse(status=up.status)
            for k in RESP_HEADERS:
                if k in up.headers:
                    out.headers[k] = up.headers[k]
            hm = [k for k in up.headers if k.lower().startswith("x-hm-")]
            for k in hm:
                out.headers[k] = up.headers[k]
            out.headers.update(CORS)
            if hm:
                out.headers["Access-Control-Expose-Headers"] = ", ".join(hm)
            # framed by Home Assistant's own pages only, the page sandboxed whoever frames or opens it; the session's
            # path never in a Referer to another site
            html = out.headers.get("Content-Type", "").startswith("text/html")
            out.headers["Content-Security-Policy"] = "frame-ancestors 'self'" + (f"; sandbox {SANDBOX}" if html else "")
            out.headers["X-Content-Type-Options"] = "nosniff"
            out.headers["Referrer-Policy"] = "same-origin"
            if up.content_length is not None:
                out.content_length = up.content_length
            await out.prepare(request)
            if request.method != "HEAD":
                async for chunk in up.content.iter_chunked(65536):
                    await out.write(chunk)
            await out.write_eof()
            return out
        except (aiohttp.ClientError, TimeoutError, ConnectionError) as e:
            _LOGGER.debug("%s: the settings page, cut: %s", entry.title, e)
            return out
        finally:
            up.release()

    async def get(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._forward(request, session)

    async def head(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._forward(request, session)

    async def post(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._forward(request, session)

    async def options(self, request: web.Request, session: str, path: str) -> web.Response:
        """the page's preflight (its X-HM-* headers make every signed call one): answered here, nothing forwarded"""
        if await self._entry(request.app["hass"], session) is None:
            raise web.HTTPNotFound()
        return web.Response(status=204, headers={**CORS, "X-Content-Type-Options": "nosniff"})


async def async_setup(hass: HomeAssistant) -> None:
    websocket_api.async_register_command(hass, ws_ui_session)
    hass.http.register_view(UiView())
