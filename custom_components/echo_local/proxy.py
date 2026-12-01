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
allowed and the X-HM-* ones exposed, OPTIONS answered here.

Kiosk Satellite's own admin, which the page frames (web/app.js buildKiosk), comes the same way: /api/echo_local/ks/
<session>/ks/ (the same sessions, the same checks) hands on to the Echo's admin port (web.c ks_conn, 28939: the port the
ticket's answer names).  The browser never holds a ticket or the session's cookie: Home Assistant asks the Echo for a
ticket with the entry's own client (POST /api/kiosk/admin-ticket, signed), takes it itself on the admin's port, and
keeps the session's cookie (hmks, HttpOnly there) and the app's token, one per entry, in memory; a 403 from the
admin's port (hassmic restarted, the session idle 12 h) takes a new ticket once.  No cookie crosses either way: the
browser's are not handed on, the Echo's Set-Cookie never comes back.  The admin's page keeps its login in localStorage
("ks_token:<the path it was served under>", the app's static/core.js), which an opaque origin has none of: its HTML gets
a script first in its <head> that puts a storage in memory in localStorage's and sessionStorage's place, holding the
app's token under that path's key and /ks/'s.  The app's own Content-Security-Policy is not handed on (it would refuse
that script); ours sandboxes the page as the settings page's.  Its websocket is proxied too (the app's live state)."""
from __future__ import annotations

import asyncio
import json
import logging
import re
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

from .api import DEFAULT_PORT, EchoAuthError, EchoError
from .const import DOMAIN

_LOGGER = logging.getLogger(__name__)

PREFIX = "/api/echo_local/ui/"
KS_PREFIX = "/api/echo_local/ks/"
SESSIONS = "echo_local_ui_sessions"
CLIENT = "echo_local_ui_client"
KS_CLIENT = "echo_local_ks_client"
KS_STATE = "echo_local_ks"
IDLE_S = 12 * 3600
SESSIONS_PER_USER = 8
BODY_MAX = 2 << 20                      # the page's uploads go in pieces of 256 kB (web.c ART_CHUNK_MAX and the like)
# what the page's signed protocol sends and reads (web/app.js Echo.call, web.c): nothing else crosses either way
REQ_HEADERS = ("Content-Type", "X-HM-Pub", "X-HM-Ctr", "X-HM-Mac", "X-HM-Ticket")
RESP_HEADERS = ("Content-Type", "Content-Encoding", "Cache-Control")
SANDBOX = "allow-scripts allow-forms allow-popups allow-popups-to-escape-sandbox allow-downloads allow-modals"
CORS = {"Access-Control-Allow-Origin": "*", "Access-Control-Allow-Methods": "GET, HEAD, POST, OPTIONS",
        "Access-Control-Allow-Headers": ", ".join(REQ_HEADERS), "Access-Control-Max-Age": "600"}


# Kiosk Satellite's admin (KsView): what its page and API send and read, the app's own login (its token) included
KS_REQ_HEADERS = ("Content-Type", "Authorization", "Accept", "If-None-Match", "If-Modified-Since")
KS_RESP_HEADERS = ("Content-Type", "Cache-Control", "ETag", "Last-Modified", "Content-Disposition")
KS_CORS = {"Access-Control-Allow-Origin": "*", "Access-Control-Allow-Methods": "GET, HEAD, POST, PUT, PATCH, DELETE, OPTIONS",
           "Access-Control-Allow-Headers": ", ".join(KS_REQ_HEADERS), "Access-Control-Max-Age": "600"}
KS_HTML_MAX = 4 << 20
KS_NO_SESSION = b"Open Kiosk Satellite from the Echo"     # web.c ks_conn's 403 without a session
# web.c ks_conn's answer to a ticket: the session's cookie, and the token in a script (letters, digits, -_.~+/=)
KS_COOKIE = re.compile(r"^hmks=([0-9a-f]{32})(;|$)")
KS_TOKEN = re.compile(r"localStorage\.setItem\('ks_token:/ks/','([A-Za-z0-9\-_.~+/=]{1,199})'\)")
# in place of the storages an opaque origin has none of: in memory, for this load, the app's token in it
KS_SHIM = ("<script>(function(){function S(o){var m=new Map(Object.entries(o));return{getItem:function(k){k=String(k);"
           "return m.has(k)?m.get(k):null},setItem:function(k,v){m.set(String(k),String(v))},removeItem:function(k){"
           "m.delete(String(k))},clear:function(){m.clear()},key:function(i){var a=Array.from(m.keys());return i<a.length?"
           "a[i]:null},get length(){return m.size}}}try{Object.defineProperty(window,'localStorage',{value:S(%s),"
           "configurable:true});Object.defineProperty(window,'sessionStorage',{value:S({}),configurable:true})}"
           "catch(e){}})();</script>")


class KsUnavailable(Exception):
    """no session on the Echo's admin port: the words for the page (web.c admin-ticket's: "no password", "refused"...)"""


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

async def _session_entry(hass: HomeAssistant, session: str):
    """the entry of a live session whose user is still an active administrator, else None (the session dropped)"""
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


class UiView(_OwnCors, HomeAssistantView):
    url = PREFIX + "{session}/{path:.*}"
    name = "api:echo_local:ui"
    requires_auth = False                  # a frame carries no bearer token: the session is the authorization

    async def _entry(self, hass: HomeAssistant, session: str):
        return await _session_entry(hass, session)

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


def _ks_client(hass: HomeAssistant) -> aiohttp.ClientSession:
    # its own session: no cookie jar (the admin's cookie is kept per entry here, never shared or sent elsewhere), and
    # bodies unpacked (an HTML page is rewritten on the way)
    c = hass.data.get(KS_CLIENT)
    if c is None:
        c = hass.data[KS_CLIENT] = async_create_clientsession(hass, auto_cleanup=True, cookie_jar=aiohttp.DummyCookieJar())
    return c


async def _ks_login(hass: HomeAssistant, entry, stale: dict | None = None) -> dict:
    """the entry's session on the Echo's admin port: {"base", "cookie", "token"}, made once (a lock per entry) and made
    anew only in place of `stale`, the one a 403 came back for"""
    states = hass.data.setdefault(KS_STATE, {})
    st = states.setdefault(entry.entry_id, {"lock": asyncio.Lock(), "s": None})
    async with st["lock"]:
        if st["s"] is not None and st["s"] is not stale and st["s"]["host"] == entry.data["host"]:
            return st["s"]                                  # (an Echo that moved: a session at its new address)
        st["s"] = None
        echo = entry.runtime_data.echo
        try:
            t = json.loads(await echo.call("POST", "/api/kiosk/admin-ticket", b""))
            ticket, port = str(t["ticket"]), int(t["port"])
        except EchoAuthError as e:
            raise KsUnavailable("not logged in") from e
        except EchoError as e:
            raise KsUnavailable(str(e)) from e
        except (ValueError, KeyError, TypeError) as e:
            raise KsUnavailable("an answer without a ticket") from e
        if not re.fullmatch(r"[0-9a-f]{32}", ticket) or not 0 < port < 65536:
            raise KsUnavailable("an answer without a ticket")
        base = str(URL.build(scheme="http", host=entry.data["host"], port=port))
        try:
            async with _ks_client(hass).get(f"{base}/ks/?ticket={ticket}", allow_redirects=False,
                                            timeout=aiohttp.ClientTimeout(total=15)) as r:
                page = await r.text(errors="replace") if r.status == 200 else ""
                cookies = r.headers.getall("Set-Cookie", [])
        except (aiohttp.ClientError, TimeoutError) as e:
            raise KsUnavailable("the admin's port does not answer") from e
        sid = next((m.group(1) for m in (KS_COOKIE.match(c.strip()) for c in cookies) if m), None)
        tok = KS_TOKEN.search(page)
        if not sid or not tok:
            raise KsUnavailable("the admin's port took no ticket")
        st["s"] = {"host": entry.data["host"], "base": base, "cookie": f"hmks={sid}", "token": tok.group(1)}
        return st["s"]


def _ks_inject(html: bytes, token: str, served: str) -> bytes:
    seed = json.dumps({"ks_token:/ks/": token, f"ks_token:{served}": token}).replace("<", "\\u003c")
    shim = (KS_SHIM % seed).encode()
    m = re.search(rb"<head(\s[^>]*)?>", html, re.I) or re.search(rb"<html(\s[^>]*)?>", html, re.I) or re.search(rb"<!doctype[^>]*>", html, re.I)
    at = m.end() if m else 0
    return html[:at] + shim + html[at:]


class KsView(_OwnCors, HomeAssistantView):
    """Kiosk Satellite's admin, framed by the settings page under the proxy (the module's head says how)"""
    url = KS_PREFIX + "{session}/{path:.*}"
    name = "api:echo_local:ks"
    requires_auth = False                  # a frame carries no bearer token: the session is the authorization

    @staticmethod
    def _headers(extra: dict | None = None) -> dict:
        # Sandboxed as the settings page, whoever frames or opens it.  No frame-ancestors and no X-Frame-Options: its
        # parent is the settings page in its sandboxed frame, an opaque origin, and Chrome refuses every source of
        # frame-ancestors ('self', the origin by name, *) and X-Frame-Options SAMEORIGIN for a frame whose parent is
        # one (measured, Chrome 14x).  So every answer goes out prepared here (StreamResponse): Home Assistant's
        # headers middleware adds X-Frame-Options to the ones it gets unprepared.  Who may frame it is who holds the
        # session's path, which opens it outright as well.
        return {**KS_CORS, "Content-Security-Policy": f"sandbox {SANDBOX}", "X-Content-Type-Options": "nosniff",
                "Referrer-Policy": "same-origin", "Cache-Control": "no-store", **(extra or {})}

    async def _handle(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        hass: HomeAssistant = request.app["hass"]
        entry = await _session_entry(hass, session)
        if entry is None:
            raise web.HTTPNotFound()
        if path == "status":
            # the page's question before it frames the admin: logged in, or the words of why not (its password form)
            try:
                await _ks_login(hass, entry)
                body = {"ok": True}
            except KsUnavailable as e:
                body = {"ok": False, "error": str(e)}
            return web.json_response(body, headers=self._headers())
        if path != "ks" and not path.startswith("ks/"):
            raise web.HTTPNotFound()
        raw = request.raw_path
        rest = raw[len(KS_PREFIX) + len(session):]                  # "/ks/...", the query with it
        body = None
        if request.method not in ("GET", "HEAD", "OPTIONS"):
            if (request.content_length or 0) > BODY_MAX:
                raise web.HTTPRequestEntityTooLarge(max_size=BODY_MAX, actual_size=request.content_length)
            buf = bytearray()
            async for chunk in request.content.iter_chunked(65536):
                buf += chunk
                if len(buf) > BODY_MAX:
                    raise web.HTTPRequestEntityTooLarge(max_size=BODY_MAX, actual_size=len(buf))
            body = bytes(buf)
        ws = request.headers.get("Upgrade", "").lower() == "websocket"
        stale = None
        for _ in range(2):
            try:
                ks = await _ks_login(hass, entry, stale)
            except KsUnavailable as e:
                return web.Response(status=502, text=f"Kiosk Satellite's admin: {e}\n", headers=self._headers())
            if ws:
                out = await self._ws(request, ks, rest)
                if out is not None:
                    return out
                stale = ks
                continue
            headers = {k: request.headers[k] for k in KS_REQ_HEADERS if k in request.headers}
            headers["Cookie"] = ks["cookie"]
            try:
                up = await _ks_client(hass).request(request.method, URL(ks["base"] + rest, encoded=True), data=body,
                                                    headers=headers, allow_redirects=False,
                                                    timeout=aiohttp.ClientTimeout(total=None, connect=10, sock_read=60))
            except (aiohttp.ClientError, TimeoutError) as e:
                _LOGGER.debug("%s: Kiosk Satellite's admin: %s", entry.title, e)
                raise web.HTTPBadGateway(text=f"{entry.title}: Kiosk Satellite's admin does not answer") from e
            if up.status == 403 and stale is None:
                # web.c's own 403 (no such session: hassmic restarted, or 12 h idle) takes a ticket again; the app's
                # own 403 goes on to the page
                data = await up.content.read(4096)
                up.release()
                if data.startswith(KS_NO_SESSION):
                    stale = ks
                    continue
                return web.Response(status=403, body=data,
                                    headers=self._headers({k: up.headers[k] for k in KS_RESP_HEADERS if k in up.headers}))
            return await self._answer(request, up, ks, session, entry)
        return web.Response(status=502, text="Kiosk Satellite's admin: no session\n", headers=self._headers())

    async def _answer(self, request: web.Request, up, ks: dict, session: str, entry) -> web.StreamResponse:
        try:
            extra = {k: up.headers[k] for k in KS_RESP_HEADERS if k in up.headers}
            loc = up.headers.get("Location")
            if loc and loc.startswith("/") and not loc.startswith("//"):
                extra["Location"] = f"{KS_PREFIX}{session}{loc}"   # the Echo's /ks/... under this session's path
            hdr = self._headers(extra)                              # (the app's own Cache-Control in place of no-store)
            if up.headers.get("Content-Type", "").startswith("text/html") and request.method != "HEAD":
                data = await up.content.read(KS_HTML_MAX + 1)
                if len(data) > KS_HTML_MAX:
                    raise web.HTTPBadGateway(text="Kiosk Satellite's admin: a page too large")
                served = f"{KS_PREFIX}{session}/ks/"
                hdr["Cache-Control"] = "no-store"                   # (the app's token is in it)
                data = _ks_inject(data, ks["token"], served)
                out = web.StreamResponse(status=up.status, headers=hdr)
                out.content_length = len(data)
                await out.prepare(request)
                await out.write(data)
                await out.write_eof()
                return out
            out = web.StreamResponse(status=up.status, headers=hdr)
            await out.prepare(request)
            if request.method != "HEAD":
                async for chunk in up.content.iter_chunked(65536):
                    await out.write(chunk)
            await out.write_eof()
            return out
        except (aiohttp.ClientError, TimeoutError, ConnectionError) as e:
            _LOGGER.debug("%s: Kiosk Satellite's admin, cut: %s", entry.title, e)
            raise web.HTTPBadGateway() from e
        finally:
            up.release()

    async def _ws(self, request: web.Request, ks: dict, rest: str):
        """the app's websocket, both ways; None where the Echo refused the session (a ticket again)"""
        hass: HomeAssistant = request.app["hass"]
        protos = [p.strip() for p in request.headers.get("Sec-WebSocket-Protocol", "").split(",") if p.strip()]
        try:
            up = await _ks_client(hass).ws_connect(URL(ks["base"] + rest, encoded=True), headers={"Cookie": ks["cookie"]},
                                                   protocols=protos, autoping=True)
        except aiohttp.WSServerHandshakeError as e:
            if e.status == 403:
                return None
            raise web.HTTPBadGateway(text="Kiosk Satellite's admin refused the websocket") from e
        except (aiohttp.ClientError, TimeoutError) as e:
            raise web.HTTPBadGateway(text="Kiosk Satellite's admin does not answer") from e
        down = web.WebSocketResponse(protocols=[up.protocol] if up.protocol else ())
        await down.prepare(request)

        async def pump(src, dst):
            async for m in src:
                if m.type == aiohttp.WSMsgType.TEXT:
                    await dst.send_str(m.data)
                elif m.type == aiohttp.WSMsgType.BINARY:
                    await dst.send_bytes(m.data)
                else:
                    break
        tasks = [asyncio.ensure_future(pump(up, down)), asyncio.ensure_future(pump(down, up))]
        try:
            await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        finally:
            for t in tasks:
                t.cancel()
            await up.close()
            await down.close()
        return down

    async def get(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._handle(request, session, path)

    async def head(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._handle(request, session, path)

    async def post(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._handle(request, session, path)

    async def put(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._handle(request, session, path)

    async def patch(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._handle(request, session, path)

    async def delete(self, request: web.Request, session: str, path: str) -> web.StreamResponse:
        return await self._handle(request, session, path)

    async def options(self, request: web.Request, session: str, path: str) -> web.Response:
        """the admin's preflight (its Authorization header and JSON bodies): answered here, nothing forwarded"""
        if await _session_entry(request.app["hass"], session) is None:
            raise web.HTTPNotFound()
        return web.Response(status=204, headers={**KS_CORS, "X-Content-Type-Options": "nosniff"})


async def async_setup(hass: HomeAssistant) -> None:
    websocket_api.async_register_command(hass, ws_ui_session)
    hass.http.register_view(UiView())
    hass.http.register_view(KsView())
