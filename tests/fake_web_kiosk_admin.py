#!/usr/bin/env python3
"""Kiosk Satellite's own admin through the settings page (web.c ks_proxy, /api/kiosk/password, /api/kiosk/admin-token),
end to end: build/hassmic-host-checkers (an Echo Show 5's board on the PC: `make DEVICE=checkers build/hassmic-host`
copied there) with a stand-in of the app's admin on HASSMIC_KS_PORT (its login, a page that says X-Frame-Options
SAMEORIGIN, its settings behind the bearer token, its websocket), a browser written from the protocol (webclient.py):

- no password kept: admin-token says so; a password sealed in is kept (0600, never in the log) and the Echo logs in
  with it, the token the app's own; a password the app refuses: "refused"
- /ks/ is the app's page, without X-Frame-Options (framed in Echo Local's panel the browser would refuse it), the
  request line without "/ks", one answer a connection; /ks redirects to /ks/
- the app's API through /ks/api/... with its own token, refused without; its websocket through, both ways
- without the app installed (no kiosk-app mark): 404, admin-token 409"""
import asyncio, base64, hashlib, json, os, socket, subprocess, sys, tempfile, threading, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tests"))
from webclient import Browser, req, wait_port

BIN = os.path.join(ROOT, "build", "hassmic-host-checkers")
WEB, KS = 16995, 17324
PASSWORD = "Fridge7Lamp9Kettle"
fails = 0
def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: fails += 1


class FakeAdmin:
    """the app's remote admin, as far as the frame and its API go"""
    def __init__(self):
        self.tokens, self.paths, self.ws_got = set(), [], []

    async def run(self):
        from aiohttp import web, WSMsgType
        async def page(r):
            self.paths.append(r.path_qs)
            return web.Response(text="<!doctype html><title>Kiosk Satellite Remote</title>", content_type="text/html",
                                headers={"X-Frame-Options": "SAMEORIGIN", "Connection": "keep-alive"})
        async def login(r):
            j = await r.json()
            if j.get("password") != PASSWORD: return web.json_response({"error": "invalid password"}, status=401)
            t = base64.b16encode(os.urandom(12)).decode(); self.tokens.add(t)
            return web.json_response({"token": t})
        async def settings(r):
            if r.headers.get("Authorization", "")[7:] not in self.tokens: return web.json_response({"error": "auth"}, status=401)
            return web.json_response({"settings": [{"key": "ha.url", "value": "http://ha:8123"}]})
        async def ws(r):
            if r.query.get("token") not in self.tokens: return web.Response(status=401)
            w = web.WebSocketResponse(); await w.prepare(r)
            await w.send_str(json.dumps({"type": "hello"}))
            async for m in w:
                if m.type == WSMsgType.TEXT: self.ws_got.append(m.data); await w.send_str("echo " + m.data)
            return w
        app = web.Application()
        app.router.add_get("/", page); app.router.add_get("/app.js", page)
        app.router.add_post("/api/login", login); app.router.add_get("/api/settings", settings); app.router.add_get("/api/ws", ws)
        runner = web.AppRunner(app); await runner.setup()
        await web.TCPSite(runner, "127.0.0.1", KS).start()
        await asyncio.Event().wait()


def raw(path, extra=b""):
    """one request as a browser sends it (keep-alive), the whole answer as it came"""
    s = socket.create_connection(("127.0.0.1", WEB), 5)
    s.sendall(f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{WEB}\r\nConnection: keep-alive\r\n".encode() + extra + b"\r\n")
    s.settimeout(5); out = b""
    try:
        while True:
            k = s.recv(65536)
            if not k: break
            out += k
    except socket.timeout:
        out += b"<<still open>>"
    s.close()
    return out


def ws_through(token):
    """the app's websocket through /ks/: the handshake by hand, a text frame each way"""
    s = socket.create_connection(("127.0.0.1", WEB), 5); s.settimeout(5)
    key = base64.b64encode(os.urandom(16)).decode()
    s.sendall((f"GET /ks/api/ws?token={token} HTTP/1.1\r\nHost: 127.0.0.1:{WEB}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
    buf = b""
    while b"\r\n\r\n" not in buf: buf += s.recv(4096)
    head, _, rest = buf.partition(b"\r\n\r\n")
    def frame():
        nonlocal rest
        while len(rest) < 2: rest += s.recv(4096)
        n = rest[1] & 0x7f; o = 2
        if n == 126:
            while len(rest) < 4: rest += s.recv(4096)
            n = int.from_bytes(rest[2:4], "big"); o = 4
        while len(rest) < o + n: rest += s.recv(4096)
        d = rest[o:o + n]; rest = rest[o + n:]
        return d.decode()
    first = frame()
    msg = b"ping from the page"; mask = os.urandom(4)
    s.sendall(bytes([0x81, 0x80 | len(msg)]) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(msg)))
    back = frame()
    s.close()
    return head.decode(errors="replace"), first, back


def main():
    if not os.path.exists(BIN):
        print(f"skipped: no {BIN} (make DEVICE=checkers build/hassmic-host, copied there)"); return 0
    admin = FakeAdmin()
    threading.Thread(target=lambda: asyncio.run(admin.run()), daemon=True).start()
    tmp = tempfile.mkdtemp(prefix="ksadmin-")
    state = os.path.join(tmp, "state"); os.makedirs(state)
    mark = os.path.join(tmp, "kiosk-app"); open(mark, "w").close()
    log = os.path.join(tmp, "log")
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_KIOSK_APP=mark, HASSMIC_KS_PORT=str(KS),
               HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(tmp, "play.raw"),
               HASSMIC_MDNS_FILE=os.path.join(tmp, "none"), HASSMIC_ARB_ADDR="127.255.255.255",
               HASSMIC_MODELS=os.path.join(tmp, "models"), HASSMIC_LOG=log)
    proc = subprocess.Popen([BIN, "-P", "esphome", "-p", "16994", "-n", "Echo KS", "-L", "-z", "0", "-o", "0", "-W", str(WEB)],
                            env=env, stdout=subprocess.DEVNULL, stderr=open(log, "w"))
    try:
        wait_port(16994, WEB)
        b = Browser(WEB)
        check(b.login_with_button(proc), "logged in with the action button")
        st, _, d = b.call("POST", "/api/kiosk/admin-token", b"")
        check(st == 409 and json.loads(d)["error"] == "no password", f"no password kept: said so ({st} {d[:60]})")
        def sealed(pw, n=64):
            return lambda c: b.seal(c, pw.encode().ljust(n, b"\0")).hex().encode()
        st, _, d = b.call("POST", "/api/kiosk/password", sealed("short"))
        check(st == 400, f"a password too short refused ({st})")
        st, _, d = b.call("POST", "/api/kiosk/password", sealed("Wrong1Password"))
        check(st == 200, "a password kept")
        st, _, d = b.call("POST", "/api/kiosk/admin-token", b"")
        check(st == 409 and json.loads(d)["error"] == "refused", f"one the app refuses: \"refused\" ({st} {d[:60]})")
        st, _, d = b.call("POST", "/api/kiosk/password", sealed(PASSWORD))
        kept = os.path.join(state, "kiosk-admin")
        check(st == 200 and open(kept).read() == PASSWORD and (os.stat(kept).st_mode & 0o777) == 0o600, "the right one kept, 0600")
        st, _, d = b.call("POST", "/api/kiosk/admin-token", b"")
        tok = json.loads(d).get("token", "") if st == 200 else ""
        check(st == 200 and tok in admin.tokens, f"the Echo logs in with it: the app's own token ({st})")
        check(PASSWORD not in open(log).read() and tok not in open(log).read(), "neither the password nor the token in the log")
        st2, _, _ = req(WEB, "POST", "/api/kiosk/admin-token", b"", {})
        check(st2 == 401, f"unsigned: no token ({st2})")

        out = raw("/ks/")
        head = out.split(b"\r\n\r\n", 1)[0].decode(errors="replace")
        check(head.startswith("HTTP/1.1 200") and b"Kiosk Satellite Remote" in out, "/ks/ is the app's page")
        check("x-frame-options" not in head.lower(), "  without X-Frame-Options (framed in Echo Local's panel too)")
        check(admin.paths[-1] == "/", f"  asked of the app as / ({admin.paths[-1]})")
        check(b"<<still open>>" not in out, "  one answer a connection: closed after it")
        out = raw("/ks/app.js?v=3")
        check(admin.paths[-1] == "/app.js?v=3", f"  a script with its query ({admin.paths[-1]})")
        out = raw("/ks")
        check(out.startswith(b"HTTP/1.1 301") and b"Location: /ks/" in out, "/ks redirects to /ks/")
        out = raw("/ks/api/settings", f"Authorization: Bearer {tok}\r\n".encode())
        check(out.startswith(b"HTTP/1.1 200") and b"ha.url" in out, "the app's API with its token")
        out = raw("/ks/api/settings")
        check(b" 401 " in out.split(b"\r\n", 1)[0], "  and refused without it: the app's login holds")
        head, first, back = ws_through(tok)
        check(head.startswith("HTTP/1.1 101"), f"its websocket through ({head.splitlines()[0] if head else ''})")
        check(json.loads(first).get("type") == "hello" and back == "echo ping from the page" and admin.ws_got == ["ping from the page"],
              "  both ways")
        os.unlink(mark)
        out = raw("/ks/")
        check(b" 404 " in out.split(b"\r\n", 1)[0], "the app not installed: /ks/ 404")
        st, _, d = b.call("POST", "/api/kiosk/admin-token", b"")
        check(st == 409, "  and no token")
    finally:
        proc.terminate()
        try: proc.wait(5)
        except subprocess.TimeoutExpired: proc.kill()
    print("kiosk admin: all ok" if not fails else f"kiosk admin: {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
