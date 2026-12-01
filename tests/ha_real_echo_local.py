#!/usr/bin/env python3
"""Echo Local (custom_components/echo_local) in a real Home Assistant against build/hassmic-host-checkers (an Echo Show
5's board on the PC; `make DEVICE=checkers build/hassmic-host` copied there, else the Dot's build/hassmic-host and no
Kiosk Satellite): the Echo added through the config flow and its action button (SIGUSR2), and what that one click
sets up by itself:

- the Echo in ESPHome (an entry of esphome for it, its device with hassmic's entities);
- Drop In by voice: the blueprint in blueprints/automation/hassmic/ and one automation of it, made once (an Echo
  added again finds it there);
- Kiosk Satellite: a stand-in of the app's remote API on 127.0.0.1:2324 that answers logins only once "root" set
  its password (a stand-in of main.sh kiosk_provision: state/kiosk-provision taken and handed over), then gets
  ha.url, ha.token (a token Home Assistant takes), voice.enabled off and loadStartUrl; the password never in the log;
- the panel's commands: the list, a browser key let in (it then reads the Echo's state signed), refused for a key that
  is no key;
- Drop In from a dashboard: the card's websocket (call.py) to the Echo's /api/call, a tone up that plays on its Voip
  stream, its microphone down, the hang-up; the Echo screen's own user refused;
- the settings page through Home Assistant (proxy.py), and Kiosk Satellite's admin in it through Home Assistant too
  (/api/echo_local/ks/<session>/: Home Assistant takes the Echo's ticket itself, no cookie reaches the browser, the
  page's HTML carries the app's login in a storage of its own; its API and websocket through; a ticket again once the
  Echo forgot the session); in headless Chrome the admin framed inside the sandboxed page, its login read there.

Same isolation and Home Assistant as tests/ha_real_dropin.py (build/ha-venv, unshare -rn)."""
import asyncio, base64, hashlib, importlib.util, json, os, shutil, signal, subprocess, sys, tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ha_real_dropin as hr
from ha_real_dropin import check

ROOT = hr.ROOT
SHOW = os.path.join(ROOT, "build", "hassmic-host-checkers")
WEB = 26200
COMMENT = "# a person's line: Echo Local appends its automation, never writes the file anew"


def api_module():
    """Echo Local's own client (api.py), as the browser key's stand-in: aiohttp and cryptography only"""
    spec = importlib.util.spec_from_file_location("el_api", os.path.join(ROOT, "custom_components", "echo_local", "api.py"))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m


# the admin's page, as the app's: its login read from localStorage under the path it was served under (and /ks/'s),
# its API asked relative to that path; what it found posted to its parent, over and over (the settings page that
# frames it is built at once, before the test listens)
KS_PAGE = ("<!doctype html><html><head><title>Kiosk Satellite Remote</title><script>(async () => {"
           "const r = { origin: self.origin }; try { const b = location.pathname.replace(/[^/]*$/, '');"
           " const t = localStorage.getItem('ks_token:/ks/'); r.token = t; r.keyed = localStorage.getItem('ks_token:' + b) === t;"
           " r.settings = await (await fetch(b + 'api/settings', { headers: { Authorization: 'Bearer ' + t } })).json();"
           " } catch (e) { r.error = String(e); }"
           " setInterval(() => parent.postMessage({ type: 'ks-test', r }, '*'), 300); })();</script></head>"
           "<body>Kiosk Satellite's admin</body></html>")


class FakeKiosk:
    """Kiosk Satellite's remote API as far as Echo Local uses it (docs: kiosksatellite.com/docs/remote-api/), and its
    admin's page and websocket as far as the frame goes"""
    def __init__(self):
        self.password = None
        self.values = {"ha.url": "", "ha.token": "", "ha.auto_login": False, "voice.enabled": True, "remote.enabled": False,
                       "browser.start_url": ""}
        self.tokens, self.commands, self.patches, self.cookies, self.ws_got = set(), [], [], [], []

    async def start(self):
        from aiohttp import web
        app = web.Application()
        app.router.add_get("/", self.page)
        app.router.add_get("/api/ws", self.ws)
        app.router.add_post("/api/login", self.login)
        app.router.add_get("/api/settings", self.get)
        app.router.add_patch("/api/settings", self.patch)
        app.router.add_post("/api/commands/{name}", self.command)
        self.runner = web.AppRunner(app); await self.runner.setup()
        await web.TCPSite(self.runner, "127.0.0.1", 2324).start()

    def authed(self, req):
        self.cookies.append(req.headers.get("Cookie"))
        return req.headers.get("Authorization", "")[7:] in self.tokens

    async def page(self, req):
        from aiohttp import web
        self.cookies.append(req.headers.get("Cookie"))
        # the app's own framing rules, a cookie of its own, and a CSP that would refuse every inline script
        return web.Response(text=KS_PAGE, content_type="text/html",
                            headers={"X-Frame-Options": "SAMEORIGIN", "Set-Cookie": "ks_app=1; Path=/",
                                     "Content-Security-Policy": "default-src 'self'; frame-ancestors 'self'"})

    async def ws(self, req):
        from aiohttp import web, WSMsgType
        if req.query.get("token") not in self.tokens: return web.Response(status=401)
        w = web.WebSocketResponse(); await w.prepare(req)
        await w.send_str(json.dumps({"type": "hello"}))
        async for msg in w:
            if msg.type == WSMsgType.TEXT: self.ws_got.append(msg.data); await w.send_str("echo " + msg.data)
        return w

    async def login(self, req):
        from aiohttp import web
        j = await req.json()
        if not self.password or j.get("password") != self.password:
            return web.json_response({"error": "invalid password"}, status=401)
        t = base64.b16encode(os.urandom(8)).decode(); self.tokens.add(t)
        return web.json_response({"token": t})

    async def get(self, req):
        from aiohttp import web
        if not self.authed(req): return web.json_response({"error": "auth"}, status=401)
        return web.json_response({"settings": [{"key": k, "value": "" if k == "ha.token" else v, "secret": k == "ha.token"}
                                               for k, v in self.values.items()], "subpageHints": {}})

    async def patch(self, req):
        from aiohttp import web
        if not self.authed(req): return web.json_response({"error": "auth"}, status=401)
        j = await req.json(); self.patches.append(j); self.values.update(j)
        return web.json_response({"ok": True})

    async def command(self, req):
        from aiohttp import web
        if not self.authed(req): return web.json_response({"error": "auth"}, status=401)
        if not self.values["browser.start_url"]:            # the app's wizard on the screen: as the real one answered
            return web.json_response({"error": "setup"}, status=400)
        self.commands.append(req.match_info["name"])
        return web.json_response({"ok": True})


async def fake_root(state, ks):
    """main.sh kiosk_provision's stand-in: the request taken, letters and digits only, the app's password set"""
    p = os.path.join(state, "kiosk-provision")
    while True:
        if os.path.exists(p):
            pw = "".join(c for c in open(p).read(64) if c.isalnum()); os.unlink(p)
            if len(pw) >= 16: ks.password = pw; ks.values["remote.enabled"] = True
        await asyncio.sleep(0.2)


def write_config(conf):
    os.makedirs(os.path.join(conf, ".storage"))
    shutil.copytree(os.path.join(ROOT, "custom_components", "echo_local"), os.path.join(conf, "custom_components", "echo_local"),
                    ignore=shutil.ignore_patterns("__pycache__"))
    open(os.path.join(conf, "configuration.yaml"), "w").write(
        "homeassistant:\n  name: Test\n  unit_system: metric\n  time_zone: UTC\n  latitude: 0\n  longitude: 0\n  elevation: 0\n"
        "  country: DE\n  internal_url: http://127.0.0.1:%d\napi:\nconfig:\nonboarding:\nconversation:\nfrontend:\n"
        "automation: !include automations.yaml\nlogger:\n  default: warning\n  logs:\n    custom_components.echo_local: debug\n"
        "    homeassistant.components.esphome: info\n" % hr.HA_PORT)
    open(os.path.join(conf, "automations.yaml"), "w").write(COMMENT + "\n[]\n")
    json.dump({"version": 2, "minor_version": 2, "key": "http", "data": {
        # (an origin: Home Assistant's CORS then takes every view, proxy.py _OwnCors)
        "stable": {"server_port": hr.HA_PORT, "server_host": ["127.0.0.1"], "cors_allowed_origins": ["https://cors.example"], "login_attempts_threshold": -1,
                   "ip_ban_enabled": False, "ssl_profile": "modern", "use_x_frame_options": True,
                   "created_at": "2026-10-11T00:00:00+00:00", "error": None, "error_message": None},
        "pending": None, "yaml_migration_done": True}}, open(os.path.join(conf, ".storage", "http"), "w"))


async def add_echo(c, e, port):
    """Settings > Devices & services > Add > Echo Local: the address, then the Echo's button, then Submit"""
    f = await c.post("/api/config/config_entries/flow", {"handler": "echo_local", "show_advanced_options": False})
    check(f.get("step_id") == "user", f"the flow asks for the address ({f.get('step_id')})")
    f = await c.post(f"/api/config/config_entries/flow/{f['flow_id']}", {"host": "127.0.0.1", "port": port})
    check(f.get("step_id") == "approve", f"then waits for the Echo's button ({f.get('step_id')}: {f.get('errors')})")
    e.proc.send_signal(signal.SIGUSR2)
    await hr.until(lambda: _has(e, "login approved"), 5)
    f = await c.post(f"/api/config/config_entries/flow/{f['flow_id']}", {})
    check(f.get("type") == "create_entry", f"the Echo added ({f.get('type')} {f.get('errors') or f.get('reason') or ''})")
    return f


async def _has(e, t): return t in e.text()


async def run(tmp):
    import aiohttp
    conf = os.path.join(tmp, "ha")
    write_config(conf)
    show = os.path.exists(SHOW)
    if not show: print("note: no build/hassmic-host-checkers: the Dot's build, Kiosk Satellite not checked")
    e = hr.Echo(tmp, "Echo Show 5 a1b2c3", "02:00:00:a1:b2:c3", 26190,
                f"{int.from_bytes(os.urandom(8), 'little') | 1:016x} " + base64.b64encode(os.urandom(32)).decode(),
                SHOW if show else os.path.join(ROOT, "build", "hassmic-host"))
    os.unlink(os.path.join(e.state, "api_key"))         # no key: ESPHome's flow connects without one
    kmark = os.path.join(tmp, "kiosk-app"); open(kmark, "w").close()
    os.environ["HASSMIC_KIOSK_APP"] = kmark               # (hr.Echo's env is os.environ's)
    kuid = os.path.join(tmp, "ks-uid"); open(kuid, "w").write(f"{os.getuid()}\n")
    os.environ["HASSMIC_KS_UID"] = kuid                   # what listens on 2324 is "the app's" uid: this test's own
    ks = FakeKiosk(); await ks.start()
    root = asyncio.ensure_future(fake_root(e.state, ks))
    halog = open(os.path.join(tmp, "ha.log"), "w")
    hass = subprocess.Popen([hr.HA_PY, "-m", "homeassistant", "-c", conf, "--skip-pip"], stdout=halog, stderr=subprocess.STDOUT, cwd=conf)   # (not the repository: its custom_components/ would hide the config\'s own)
    e.start()
    try:
        async with aiohttp.ClientSession() as session:
            for _ in range(240):
                try:
                    async with session.get(f"{hr.HA}/api/onboarding") as r:
                        if r.status == 200: break
                except aiohttp.ClientError: pass
                if hass.poll() is not None: raise RuntimeError("Home Assistant ended")
                await asyncio.sleep(0.5)
            tok = await hr.onboard(session)
            c = hr.Client(session, tok); await c.ws_open()
            check(await hr.until(lambda: _has(e, "esphome on"), 10), "the Echo up")
            await add_echo(c, e, e.port + 10)

            # ESPHome, by itself
            async def esph():
                return any(x["domain"] == "esphome" for x in await c.get("/api/config/config_entries/entry"))
            check(await hr.until(esph, 30), "an ESPHome entry made for the Echo")
            async def dev():
                return any(d.get("manufacturer") == "hassmic" for d in await c.ws(type="config/device_registry/list"))
            check(await hr.until(dev, 30), "  and its device, hassmic's")

            # Drop In by voice
            bp = os.path.join(conf, "blueprints", "automation", "hassmic", "drop_in.yaml")
            check(await hr.until(lambda: _exists(bp), 20), "the Drop In blueprint installed")
            check(open(bp).read() == open(os.path.join(ROOT, "blueprints", "automation", "drop_in.yaml")).read(),
                  "  the repository's, word for word (custom_components/echo_local/blueprints is a copy of it)")
            async def auto(): return await c.state("automation.echo_drop_in_by_voice") == "on"
            check(await hr.until(auto, 20), "  and an automation of it, on")
            check(COMMENT in open(os.path.join(conf, "automations.yaml")).read(), "  automations.yaml's own comment still there")

            # Kiosk Satellite
            if show:
                async def ks_done(): return bool(ks.values["browser.start_url"])
                check(await hr.until(ks_done, 40), f"Kiosk Satellite set up (patches {[sorted(p) for p in ks.patches]})")
                check(ks.values["browser.start_url"] == f"{hr.HA}/lovelace", f"  its start page, which ends its wizard ({ks.values['browser.start_url']})")
                check(ks.values["ha.url"] == hr.HA, f"  Home Assistant's address ({ks.values['ha.url']})")
                check(ks.values["voice.enabled"] is False and ks.values["ha.auto_login"] is True, "  its voice assistant off, auto login on")
                async with session.get(f"{hr.HA}/api/", headers={"Authorization": f"Bearer {ks.values['ha.token']}"}) as r:
                    check(r.status == 200, f"  its token one Home Assistant takes ({r.status})")
                users = await c.ws(type="config/auth/list")
                check(any(u["name"] == "Echo Show 5 a1b2c3 kiosk" and not u.get("is_owner") and "system-admin" not in u.get("group_ids", []) for u in users),
                      "  a user of the Echo's own, no administrator")
                check(ks.password and ks.password not in e.text() and ks.password not in open(os.path.join(tmp, "ha.log")).read(),
                      "  the app's password in neither log")

            # the panel
            r = await c.ws(type="echo_local/list")
            el = r["echos"][0] if r["echos"] else {}
            check(el.get("page") == f"http://127.0.0.1:{e.port + 10}/" and el.get("esphome"), f"the panel's list: {el}")
            if show: check((el.get("kiosk_satellite") or {}).get("ok") is True, f"  Kiosk Satellite done there ({el.get('kiosk_satellite')})")
            m = api_module()
            b = m.Echo(session, "127.0.0.1", e.port + 10)
            await b.get_hello()
            try: await b.state(); fresh = "let in"
            except m.EchoAuthError: fresh = "not"
            check(fresh == "not", "a new browser key is not let in by itself")
            await c.ws(type="echo_local/let_in", echo=el["echo"], pub=b.pub.hex())
            st = await b.state()
            check(st.get("device", {}).get("node") == el["echo"], "the panel let it in: it reads the Echo's state")
            check("let in by an approved client (Home Assistant panel (Test))" in e.text(), "  the Echo's log says who")
            try: await c.ws(type="echo_local/let_in", echo=el["echo"], pub="zz" * 32); bad = "taken"
            except RuntimeError: bad = "refused"
            check(bad == "refused", "  a key that is no key refused")
            try: await c.ws(type="echo_local/let_in", echo=el["echo"], pub=b.pub.hex()); again = "taken"
            except RuntimeError: again = "refused"
            check(again == "refused", "  a key let in already is not let in (relabelled) again")
            try: await b.kiosk_provision("A" * 20); prov = "taken"
            except m.EchoError as x: prov = str(x)
            check("button" in prov, f"  a framed browser cannot ask root for Kiosk Satellite's admin ({prov})")
            # eight framed keys at a time: the ninth pushes out the oldest of them, never Echo Local's own
            more = [m.Echo(session, "127.0.0.1", e.port + 10) for _ in range(8)]
            for x in more:
                await x.get_hello(); await c.ws(type="echo_local/let_in", echo=el["echo"], pub=x.pub.hex())
            try: await b.state(); first = "in"
            except m.EchoAuthError: first = "out"
            st = await more[-1].state()
            check(first == "out" and st.get("device", {}).get("node") == el["echo"], f"  the ninth framed key pushes out the first ({first})")
            r = await c.ws(type="echo_local/list")
            check(r["echos"] and r["echos"][0].get("loaded"), "  and Echo Local is still let in")
            try: await m.Echo(session, "127.0.0.1", e.port + 10, pin="00" * 32).get_hello(); pin = "taken"
            except m.EchoKeyError: pin = "refused"
            check(pin == "refused", "Echo Local's client refuses an Echo whose key is not the pinned one")

            # the settings page through Home Assistant (proxy.py): a session of the admin's, the page and a signed call
            await proxy_check(c, session, el["echo"], more[-1], m, ks.values["ha.token"] if show else None)
            if show: await ks_proxy_check(c, session, el["echo"], ks, more[-1], e)
            await browser_check(session, el["echo"], e, tmp, ks if show else None)

            # Drop In from a dashboard: the card's websocket (call.py) through to the Echo (web.c /api/call)
            async with session.get(f"{hr.HA}/echo_local/echo-local-call-card.js") as r:
                check(r.status == 200 and "echo-local-call-card" in await r.text(), "the call card served, no login needed (only code)")
            await call_check(c, session, el["echo"], e)
            if show:
                # an Echo's own screen's user (ks.py) gets no call
                async with session.get(f"{hr.HA}/api/echo_local/call/{el['echo']}",
                                       headers={"Authorization": f"Bearer {ks.values['ha.token']}"}) as r:
                    check(r.status == 403, f"  the Echo screen's own user is refused ({r.status})")

            # the same Echo set up again: nothing doubled
            await c.ws(type="echo_local/setup", echo=el["echo"])
            items = open(os.path.join(conf, "automations.yaml")).read()
            check(items.count("hassmic/drop_in.yaml") == 1, "set up again: still one Drop In automation")
            check(sum(1 for x in await c.get("/api/config/config_entries/entry") if x["domain"] == "esphome") == 1, "  and one ESPHome entry")
    finally:
        root.cancel()
        e.stop(); hass.send_signal(signal.SIGTERM)
        try: hass.wait(30)
        except subprocess.TimeoutExpired: hass.kill()
        await ks.runner.cleanup()
        if check.failed:
            print("---- Home Assistant's log (tail)"); print(open(os.path.join(tmp, "ha.log"), errors="replace").read()[-6000:])
            print("---- the Echo's log (tail)"); print(e.text()[-4000:])


async def _exists(p): return os.path.exists(p)


class Cdp:
    """Chrome's DevTools protocol, flat sessions: the panel's page and the sandboxed frame (its own process in Chrome)"""
    async def open(self, session, port):
        import urllib.request
        tabs = json.loads(urllib.request.urlopen(f"http://127.0.0.1:{port}/json").read())
        self.ws = await session.ws_connect([t for t in tabs if t["type"] == "page"][0]["webSocketDebuggerUrl"], max_msg_size=0)
        self.n, self.wait, self.attached = 0, {}, []
        asyncio.ensure_future(self._read())
        return self

    async def _read(self):
        async for m in self.ws:
            r = json.loads(m.data)
            if "id" in r and r["id"] in self.wait: self.wait.pop(r["id"]).set_result(r)
            elif r.get("method") == "Target.attachedToTarget":
                self.attached.append(r["params"])
                await self.call("Runtime.runIfWaitingForDebugger", sid=r["params"]["sessionId"], wait=False)

    async def call(self, method, sid=None, wait=True, **params):
        self.n += 1; i = self.n
        f = asyncio.get_event_loop().create_future(); self.wait[i] = f
        await self.ws.send_json({"id": i, "method": method, "params": params, **({"sessionId": sid} if sid else {})})
        if not wait: return None
        r = await asyncio.wait_for(f, 20)
        if "error" in r: raise RuntimeError(f"{method}: {r['error']}")
        return r["result"]

    async def js(self, expr, sid=None, ctx=None):
        r = await self.call("Runtime.evaluate", sid=sid, expression=expr, awaitPromise=True, returnByValue=True,
                            **({"contextId": ctx} if ctx else {}))
        return None if "exceptionDetails" in r else r["result"].get("value")


async def ks_proxy_check(c, session, node, ks, let_in, e):
    """Kiosk Satellite's admin through Home Assistant (proxy.py KsView): the session's /ks/ path, Home Assistant
    holding the Echo's ticket and cookie, the page's login in its HTML"""
    import aiohttp, re
    path = (await c.ws(type="echo_local/ui_session", echo=node))["path"]
    px = path.replace("/api/echo_local/ui/", "/api/echo_local/ks/", 1)
    async with session.get(f"{hr.HA}{px}status") as r:
        st = await r.json() if r.status == 200 else {}
    check(r.status == 200 and st.get("ok") is True and r.headers.get("Access-Control-Allow-Origin") == "*",
          f"Kiosk Satellite's admin through Home Assistant: logged in by Home Assistant ({r.status} {st})")
    n0 = len(ks.cookies)
    async with session.get(f"{hr.HA}{px}ks/", headers={"Cookie": "hmks=" + "1" * 32 + "; theirs=2", "Origin": "null"}) as r:
        page = await r.text()
        hd = r.headers
    tok = (re.search(r'"ks_token:/ks/": "([^"]+)"', page) or [None, ""])[1]
    check(r.status == 200 and "Kiosk Satellite Remote" in page and tok in ks.tokens,
          f"  its page, the app's own login in it ({r.status}, {len(tok)} chars)")
    check(page.index("Object.defineProperty(window,'localStorage'") < page.index("<title>")
          and f'"ks_token:{px}ks/": "{tok}"' in page, "  a storage of its own first in <head>, the token under /ks/ and the path served")
    csp = hd.get("Content-Security-Policy", "")
    # (no frame-ancestors, no X-Frame-Options: its parent, the sandboxed settings page, is an opaque origin, which no
    # source of either lets frame anything; the browser check below frames it there)
    check(csp.startswith("sandbox allow-scripts") and "allow-same-origin" not in csp and "default-src" not in csp
          and "X-Frame-Options" not in hd and hd.get("X-Content-Type-Options") == "nosniff",
          f"  sandboxed as the settings page, the app's own framing rules and CSP not handed on ({csp})")
    check("Set-Cookie" not in hd and all(x is None for x in ks.cookies[n0:]),
          f"  no cookie either way: none to the browser, the browser's not to the app ({ks.cookies[n0:]})")
    async with session.get(f"{hr.HA}{px}ks/api/settings", headers={"Authorization": f"Bearer {tok}", "Origin": "null"}) as r:
        j = await r.json(content_type=None) if r.status == 200 else {}
    check(r.status == 200 and any(d.get("key") == "ha.url" for d in j.get("settings", [])) and r.headers.get("Access-Control-Allow-Origin") == "*",
          f"  the app's API through it with its token: the stand-in's answer ({r.status})")
    async with session.get(f"{hr.HA}{px}ks/api/settings") as r:
        check(r.status == 401, f"  and the app's own login holds without the token ({r.status})")
    async with session.options(f"{hr.HA}{px}ks/api/settings", headers={"Origin": "null", "Access-Control-Request-Method": "PATCH",
                                                                         "Access-Control-Request-Headers": "authorization, content-type"}) as r:
        check(r.status == 204 and "Authorization" in r.headers.get("Access-Control-Allow-Headers", "")
              and "PATCH" in r.headers.get("Access-Control-Allow-Methods", ""), f"  the admin's preflight answered ({r.status})")
    async with session.ws_connect(f"{hr.HA}{px}ks/api/ws?token={tok}") as w:
        first = await w.receive_json(timeout=5)
        await w.send_str("ping from the page")
        back = (await w.receive(timeout=5)).data
    check(first.get("type") == "hello" and back == "echo ping from the page" and ks.ws_got[-1:] == ["ping from the page"],
          "  its websocket through, both ways")
    for bad in (f"/api/echo_local/ks/{'0' * 64}/ks/", f"/api/echo_local/ks/{'0' * 64}/status"):
        async with session.get(f"{hr.HA}{bad}") as r:
            check(r.status == 404, f"  a session that is none: 404 ({bad[-11:]}: {r.status})")
    async with session.get(f"{hr.HA}{px}api/state") as r:
        check(r.status == 404, f"  nothing but the admin's /ks/ through it ({r.status})")
    # the Echo forgets Home Assistant's session (8 at most: eight more tickets taken push it out): a ticket again
    async with aiohttp.ClientSession(cookie_jar=aiohttp.DummyCookieJar()) as other:
        for _ in range(8):
            t = json.loads(await let_in.call("POST", "/api/kiosk/admin-ticket", b""))
            async with other.get(f"http://127.0.0.1:{t['port']}/ks/?ticket={t['ticket']}") as r:
                assert r.status == 200
    async with session.get(f"{hr.HA}{px}ks/api/settings", headers={"Authorization": f"Bearer {tok}"}) as r:
        check(r.status == 200, f"  a session the Echo forgot: Home Assistant takes a ticket again by itself ({r.status})")


async def browser_check(session, node, e, tmp, ks=None):
    """the panel in headless Chrome as the administrator: the Echo's page in the sandboxed frame, through Home Assistant,
    let in by the panel's handshake (a key of its own: no storage in an opaque origin), the overview shown; and the page
    reaches nothing of Home Assistant's (its storage, the parent window)"""
    import time, urllib.request
    if not shutil.which("google-chrome"):
        print("note: no google-chrome: the panel's frame not checked in a browser"); return
    async with session.post(f"{hr.HA}/auth/login_flow", json={"client_id": f"{hr.HA}/", "handler": ["homeassistant", None],
                                                               "redirect_uri": f"{hr.HA}/"}) as r:
        flow = (await r.json())["flow_id"]
    async with session.post(f"{hr.HA}/auth/login_flow/{flow}", json={"client_id": f"{hr.HA}/", "username": "test", "password": "test-test-test"}) as r:
        code = (await r.json())["result"]
    async with session.post(f"{hr.HA}/auth/token", data={"grant_type": "authorization_code", "code": code, "client_id": f"{hr.HA}/"}) as r:
        t = await r.json()
    async with session.post(f"{hr.HA}/api/onboarding/integration", headers={"Authorization": f"Bearer {t['access_token']}"},
                            json={"client_id": f"{hr.HA}/", "redirect_uri": f"{hr.HA}/"}) as r: pass
    port = 9333
    chrome = subprocess.Popen(["google-chrome", "--headless=new", "--no-sandbox", f"--remote-debugging-port={port}",
                               f"--user-data-dir={tmp}/chrome", "--no-first-run", "about:blank"],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        for _ in range(100):
            try: urllib.request.urlopen(f"http://127.0.0.1:{port}/json", timeout=1); break
            except Exception: await asyncio.sleep(0.2)
        b = await Cdp().open(session, port)
        await b.call("Target.setAutoAttach", autoAttach=True, waitForDebuggerOnStart=False, flatten=True)
        await b.call("Page.enable")
        await b.call("Page.navigate", url=f"{hr.HA}/robots.txt")
        await asyncio.sleep(1)
        tokens = {"access_token": t["access_token"], "token_type": "Bearer", "expires_in": t["expires_in"], "refresh_token": t["refresh_token"],
                  "hassUrl": hr.HA, "clientId": f"{hr.HA}/", "expires": int(time.time() * 1000) + t["expires_in"] * 1000}
        await b.js(f"localStorage.setItem('hassTokens', {json.dumps(json.dumps(tokens))}); null")
        lets = e.text().count("let in by an approved client")
        await b.call("Page.navigate", url=f"{hr.HA}/echo-local")
        state, frame_sid = "", None
        for _ in range(150):                                # the frame: its own process (OOPIF), or in this one
            await asyncio.sleep(0.4)
            for a in [a for a in b.attached if a["targetInfo"].get("type") == "iframe"]:
                st = await b.js("(() => { if (!location.pathname.startsWith('/api/echo_local/ui/')) return ''; const a = document.getElementById('app');"
                                " return a && !a.classList.contains('hidden') && document.getElementById('login').classList.contains('hidden')"
                                " ? 'in:' + location.pathname : 'out'; })()", sid=a["sessionId"]) or ""
                if st: frame_sid, state = a["sessionId"], st
            if state.startswith("in"): break
        check(frame_sid is not None, "in a browser: the panel frames the Echo's page through Home Assistant")
        check(state.startswith("in:/api/echo_local/ui/"), f"  let in by the panel's handshake, the overview shown ({state})")
        check(e.text().count("let in by an approved client") > lets, "  the frame's own key, let in by Echo Local")
        if frame_sid:
            origin = await b.js("self.origin", sid=frame_sid)
            ha = await b.js("(() => { try { return String(window.parent.document.title); } catch (x) { return 'blocked'; } })()", sid=frame_sid)
            ls = await b.js("(() => { try { return String(localStorage.getItem('hassTokens')); } catch (x) { return 'blocked'; } })()", sid=frame_sid)
            check(origin == "null" and ha == "blocked" and ls == "blocked",
                  f"  sandboxed: an opaque origin, Home Assistant's window and storage out of reach ({origin}, {ha}, {ls})")
        if frame_sid and ks:
            # Kiosk Satellite's admin on its page, framed in the framed page through Home Assistant: the stand-in's page
            # reads its login from localStorage and asks the app's API with it, and says what it found
            got = await b.js("new Promise((res) => { addEventListener('message', (ev) => { if (ev.data && ev.data.type === 'ks-test')"
                             " res(JSON.stringify(Object.assign({ frame: (document.querySelector('iframe.ks-frame') || {}).src || '' }, ev.data.r))); });"
                             " location.hash = '#/' + (PAGES.some((p) => p.id === 'screen/kiosk') ? 'screen/kiosk' : 'kiosk');"
                             " setTimeout(() => res('{}'), 15000); })", sid=frame_sid)
            r = json.loads(got or "{}")
            check("/api/echo_local/ks/" in r.get("frame", "") and "ticket" not in r.get("frame", ""),
                  f"  Kiosk Satellite's admin framed through Home Assistant, no ticket in the browser ({r.get('frame', '')[:60]})")
            check(r.get("origin") == "null" and r.get("token") in ks.tokens and r.get("keyed") is True,
                  f"  in its own opaque origin, its login in the storage Home Assistant gave it ({r.get('origin')}, {r.get('error')})")
            check(any(d.get("key") == "ha.url" for d in (r.get("settings") or {}).get("settings", [])),
                  f"  and the app's API answers it ({str(r.get('settings'))[:80]})")
        await b.ws.close()
    finally:
        chrome.terminate()
        try: chrome.wait(10)
        except subprocess.TimeoutExpired: chrome.kill()


async def proxy_check(c, session, node, let_in, m, user_token):
    """the panel's frame: /api/echo_local/ui/<session>/ hands the Echo's page and its API on, signatures intact"""
    import aiohttp
    path = (await c.ws(type="echo_local/ui_session", echo=node))["path"]
    check(path.startswith("/api/echo_local/ui/") and len(path.split("/")[4]) == 64, f"a session for the frame ({path[:30]}...)")
    async with session.get(f"{hr.HA}{path}") as r:
        page = await r.text()
        check(r.status == 200 and '<script src="app.js">' in page, f"  the page through Home Assistant, no login needed in the frame ({r.status})")
        csp = r.headers.get("Content-Security-Policy", "")
        check(csp.startswith("frame-ancestors 'self'") and "sandbox allow-scripts" in csp and "allow-same-origin" not in csp
              and r.headers.get("X-Content-Type-Options") == "nosniff", f"  framed by Home Assistant's own pages only, sandboxed ({csp})")
    async with session.options(f"{hr.HA}{path}api/state", headers={"Origin": "null", "Access-Control-Request-Method": "GET",
                                                                   "Access-Control-Request-Headers": "x-hm-pub, x-hm-ctr, x-hm-mac"}) as r:
        allow = r.headers.get("Access-Control-Allow-Headers", "")
        check(r.status == 204 and r.headers.get("Access-Control-Allow-Origin") == "*" and all(x in allow for x in ("X-HM-Pub", "X-HM-Ctr", "X-HM-Mac")),
              f"  the sandboxed page's preflight answered there ({r.status}, {allow})")
    async with session.get(f"{hr.HA}{path}app.js", auto_decompress=False) as r:
        raw = await r.read()
        check(r.status == 200 and r.headers.get("Content-Encoding") == "gzip" and raw[:2] == b"\x1f\x8b", f"  its script, gzip'd as the Echo serves it ({r.status})")

    class Proxied(m.Echo):
        @property
        def base(self): return hr.HA + path.rstrip("/")
    p = Proxied(session, "127.0.0.1", 0, let_in.key)
    await p.get_hello()
    st = await p.state()                 # call(): the answer's X-HM-Mac checked against the Echo's key
    async with session.get(f"{hr.HA}{path}api/hello", headers={"Origin": "null"}) as r:
        check(r.headers.get("Access-Control-Allow-Origin") == "*" and r.headers.get("Access-Control-Allow-Credentials") is None,
              "  answers readable by the sandboxed page (CORS *, no credentials)")
    check(st.get("device", {}).get("node") == node, "  a signed call through it: the Echo's own signature on the answer")
    try: await p.call("GET", "/api/artifact/read/sound/a%20b%2Fc/0/16"); enc = "answered"
    except m.EchoAuthError: enc = "signature refused"
    except m.EchoError as x: enc = f"answered ({x})"
    check(enc.startswith("answered"), f"  a path with encoded characters signed as the page sent it ({enc})")
    async with session.get(f"{hr.HA}/api/echo_local/ui/{'0' * 64}/api/hello") as r:
        check(r.status == 404, f"  a session that is none: 404 ({r.status})")
    if user_token:
        u = hr.Client(session, user_token); await u.ws_open()
        try: await u.ws(type="echo_local/ui_session", echo=node); got = "a session"
        except RuntimeError: got = "refused"
        check(got == "refused", "  no session for a user who is not an administrator")


async def call_check(c, session, node, e):
    """the card's side of a call: signed path, states, 2 s of a 440 Hz tone up (it plays on the Echo's Voip stream),
    the Echo's frames down, a hang-up; the Echo's log counts both"""
    import math, struct, time
    import aiohttp
    p = (await c.ws(type="auth/sign_path", path=f"/api/echo_local/call/{node}", expires=30))["path"]
    voip = os.path.join(e.state, "voip.raw")
    before = os.path.getsize(voip) if os.path.exists(voip) else 0
    ws = await session.ws_connect(f"{hr.HA}{p}")
    states, down = [], 0
    async def recv_until(cond, secs):
        nonlocal down
        end = time.monotonic() + secs
        while time.monotonic() < end and not cond():
            try: m = await ws.receive(timeout=max(0.05, end - time.monotonic()))
            except asyncio.TimeoutError: break
            if m.type == aiohttp.WSMsgType.TEXT: states.append(json.loads(m.data))
            elif m.type == aiohttp.WSMsgType.BINARY and m.data[:1] == b"A" and len(m.data) == 641: down += 1
            elif m.type in (aiohttp.WSMsgType.CLOSED, aiohttp.WSMsgType.CLOSE): break
    await recv_until(lambda: {"state": "connected"} in states, 10)
    check({"state": "connected"} in states, f"Drop In from the card: connected ({states})")
    t0 = time.monotonic()
    for i in range(100):                                    # 2 s, paced as the card does
        f = b"".join(struct.pack("<h", int(8000 * math.sin(2 * math.pi * 440 * (i * 320 + k) / 16000))) for k in range(320))
        await ws.send_bytes(b"A" + f)
        await recv_until(lambda: False, max(0.0, t0 + (i + 1) * 0.02 - time.monotonic()))
    await recv_until(lambda: False, 0.5)
    check(down >= 50, f"  the Echo's microphone comes down ({down} frames in ~2.5 s)")
    await ws.send_str(json.dumps({"hangup": True}))
    await recv_until(lambda: {"state": "idle"} in states, 5)
    check({"state": "idle"} in states, "  hung up: idle")
    await ws.close()
    check(await hr.until(lambda: _has(e, "call from Home Assistant closed"), 5), "  the Echo closed its side")
    import re
    m = re.findall(r"call from Home Assistant closed: (\d+) frames in, (\d+) out", e.text())
    check(m and int(m[-1][0]) >= 90, f"  the Echo took the card's frames ({m[-1] if m else None})")
    raw = open(voip, "rb").read()[before:] if os.path.exists(voip) else b""
    pcm = struct.unpack(f"<{len(raw) // 2}h", raw[: len(raw) // 2 * 2]) if raw else ()
    loud = sum(1 for x in pcm if abs(x) > 2000)
    check(loud > 8000, f"  and played the tone on its Voip stream ({len(raw)} bytes, {loud} loud samples)")
    check("drop in: Home Assistant drops in" in e.text(), "  as a Drop In of Home Assistant's")


def main():
    if os.environ.get("HASSMIC_IN_NETNS") != "1":
        if not os.path.exists(hr.HA_PY):
            hr.skip(f"no Home Assistant at {hr.HA_PY} (.venv/bin/python tests/ha_real_dropin.py --setup makes one)")
        if not os.path.exists(os.path.join(ROOT, "build", "hassmic-host")): sys.exit("make host first")
        if subprocess.run(["unshare", "-rn", "true"], capture_output=True).returncode:
            hr.skip("unshare -rn is not allowed here")
        env = dict(os.environ, HASSMIC_IN_NETNS="1")
        sys.exit(subprocess.run(["unshare", "-rn", sys.executable, os.path.abspath(__file__), *sys.argv[1:]], env=env).returncode)
    hr.loopback_up()
    tmp = tempfile.mkdtemp(prefix="ha-echolocal-")
    try: asyncio.run(run(tmp))
    finally: shutil.rmtree(tmp, ignore_errors=True)
    print("FAILED" if check.failed else "all good")
    sys.exit(1 if check.failed else 0)


if __name__ == "__main__":
    main()
