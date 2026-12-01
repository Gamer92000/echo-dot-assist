#!/usr/bin/env python3
"""The apps made for the Echo Show's screen, fetched by the Echo itself (apkget.c, GET/POST /api/apps/get), end to end:
build/hassmic-host against a stand-in GitHub on 127.0.0.1 (HASSMIC_APKGET_API, HASSMIC_APKGET_DL: the release's
listing and its asset), a stand-in APK whose signing block carries a certificate of the test's (HASSMIC_APKGET_PIN:
its SHA-256 in place of the app's pin), then root's scripts/device/apps.sh with fake_web_apps.py's stand-in pm:

- the two apps listed; Echo-Wall fetched, its signer the pinned one, installed through the Apps card's installer
- refused before anything reaches root: another signer, a file other than the one GitHub lists (SHA-256), an asset
  outside the repository's releases, a release with no APK for the Echo; an unknown id; unsigned requests"""
import asyncio, hashlib, json, os, struct, subprocess, sys, tempfile, threading, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tests"))
from webclient import Browser, req, wait_port
import fake_web_apps as fa

WEB, GH = 16996, 17996
CERT = b"the test's certificate"
fails = 0
def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: fails += 1


def lp(b): return struct.pack("<I", len(b)) + b


def apk(package, cert):
    """a stand-in APK: its first line names the package (the stand-in pm reads it), then a v2 signing block whose one
    signer has CERT, an empty central directory and its end record"""
    data = lp(b"") + lp(lp(cert)) + lp(b"")                # digests, certificates, attributes
    signer = lp(data) + lp(b"sig") + lp(b"key")
    value = lp(lp(signer))
    pairs = struct.pack("<QI", len(value) + 4, 0x7109871a) + value
    size = len(pairs) + 24
    head = f"PK pkg {package}\n".encode()
    body = head + struct.pack("<Q", size) + pairs + struct.pack("<Q", size) + b"APK Sig Block 42"
    cd = len(body)
    return body + b"PK\x05\x06" + b"\0" * 8 + struct.pack("<II", 0, cd) + b"\0\0"


class FakeGitHub:
    def __init__(self):
        self.asset, self.digest, self.url, self.name = b"", "", "", "Echo-Wall.apk"

    def set(self, data, digest=None, url=None, name="Echo-Wall.apk"):
        self.asset, self.name = data, name
        self.digest = digest or "sha256:" + hashlib.sha256(data).hexdigest()
        self.url = url or f"http://127.0.0.1:{GH}/Nt-f/Echo-Wall/releases/download/v9.9/{name}"

    async def run(self):
        from aiohttp import web
        async def latest(r):
            return web.json_response({"tag_name": "v9.9", "assets": [{"name": self.name, "digest": self.digest, "browser_download_url": self.url}]})
        async def dl(r):
            return web.Response(body=self.asset, content_type="application/vnd.android.package-archive")
        app = web.Application()
        app.router.add_get("/repos/Nt-f/Echo-Wall/releases/latest", latest)
        app.router.add_get("/Nt-f/Echo-Wall/releases/download/v9.9/{name}", dl)
        app.router.add_get("/elsewhere/{name}", dl)
        runner = web.AppRunner(app); await runner.setup()
        await web.TCPSite(runner, "127.0.0.1", GH).start()
        await asyncio.Event().wait()


def main():
    gh = FakeGitHub()
    threading.Thread(target=lambda: asyncio.run(gh.run()), daemon=True).start()
    tmp = tempfile.mkdtemp(prefix="hm-apkget-")
    state, adir, fake = (os.path.join(tmp, d) for d in ("state", "apps", "bin"))
    for d in (state, fake): os.makedirs(d)
    px = os.path.join(tmp, "packages.xml")
    with open(px, "w") as f:
        f.write(fa.xml([dict(n="org.schabi.newpipe", c="/data/app/org.schabi.newpipe-1", f=0, ut="a1", v=1015, u=10005)]))
    with open(os.path.join(fake, "pm"), "w") as f: f.write(fa.PM)
    os.chmod(os.path.join(fake, "pm"), 0o755)
    renv = dict(os.environ, PATH=f"{fake}:{os.environ['PATH']}", APPS_STATE=state, APPS_DIR=adir, PACKAGES_XML=px, READ_AS="env")
    def root():
        o = subprocess.run(["sh", f"{ROOT}/scripts/device/apps.sh", "take"], env=renv, capture_output=True, text=True, timeout=60)
        return o.stdout + o.stderr
    log = os.path.join(tmp, "log")
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_PACKAGES_XML=px, HASSMIC_APPS_RESULT=os.path.join(adir, "result"),
               HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(tmp, "play.raw"),
               HASSMIC_MDNS_FILE=os.path.join(tmp, "none"), HASSMIC_ARB_ADDR="127.255.255.255",
               HASSMIC_MODELS=os.path.join(tmp, "models"), HASSMIC_LOG=log,
               HASSMIC_APKGET_API=f"http://127.0.0.1:{GH}", HASSMIC_APKGET_DL=f"http://127.0.0.1:{GH}",
               HASSMIC_APKGET_PIN=hashlib.sha256(CERT).hexdigest())
    proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", "16995", "-n", "Echo Get", "-L", "-z", "0", "-o", "0",
                             "-a", "16997", "-W", str(WEB)], env=env, stderr=open(log, "w"))
    def get():
        st, _, body = b.call("GET", "/api/apps/get"); return json.loads(body)
    def until_done(secs=20):
        end = time.time() + secs
        while time.time() < end:
            g = get()["get"]
            if g["state"] in ("installing", "failed", "done", "idle"): return g
            time.sleep(0.2)
        return get()["get"]
    try:
        wait_port(16995, WEB)
        b = Browser(WEB)
        check(b.login_with_button(proc), "logged in with the action button")
        check(req(WEB, "GET", "/api/apps/get")[0] == 401 and req(WEB, "POST", "/api/apps/get", b"echo-wall")[0] == 401, "unsigned: refused")
        d = get()
        check([a["id"] for a in d["apps"]] == ["echo-wall", "kiosk-satellite"] and d["apps"][0]["package"] == "io.github.nt_f.echowall"
              and d["get"]["state"] == "idle", f"the two apps listed, nothing under way ({[a['id'] for a in d['apps']]})")
        st, _, _ = b.call("POST", "/api/apps/get", b"no-such-app")
        check(st == 409, "an unknown app: refused")

        # another signer: refused before root hears of it
        gh.set(apk("io.github.nt_f.echowall", b"someone else's certificate"))
        b.call("POST", "/api/apps/get", b"echo-wall"); g = until_done()
        check(g["state"] == "failed" and "not the certificate pinned" in g["error"] and not os.path.exists(os.path.join(state, "apps-request")),
              f"another signer: refused, nothing for root ({g['error']})")
        # not the file GitHub lists
        gh.set(apk("io.github.nt_f.echowall", CERT), digest="sha256:" + "0" * 64)
        b.call("POST", "/api/apps/get", b"echo-wall"); g = until_done()
        check(g["state"] == "failed" and "SHA-256" in g["error"], f"another file than GitHub lists: refused ({g['error']})")
        # an asset outside the repository's releases
        gh.set(apk("io.github.nt_f.echowall", CERT), url=f"http://127.0.0.1:{GH}/elsewhere/Echo-Wall.apk")
        b.call("POST", "/api/apps/get", b"echo-wall"); g = until_done()
        check(g["state"] == "failed" and "address" in g["error"], f"an asset elsewhere: refused ({g['error']})")
        # no APK for the Echo in the release
        gh.set(apk("io.github.nt_f.echowall", CERT), name="Echo-Wall-x86.apk")
        b.call("POST", "/api/apps/get", b"echo-wall"); g = until_done()
        check(g["state"] == "failed" and "no APK" in g["error"], f"no APK for the Echo: refused ({g['error']})")

        # the real thing: fetched, checked, handed to root, installed
        gh.set(apk("io.github.nt_f.echowall", CERT))
        st, _, _ = b.call("POST", "/api/apps/get", b"echo-wall")
        check(st == 200, "Echo-Wall asked for")
        g = until_done()
        check(g["state"] == "installing" and g["version"] == "v9.9", f"fetched, its signer the pinned one, handed to the installer ({g})")
        check("handed to the installer" in open(log).read() and os.path.exists(os.path.join(state, "apps-request")), "root asked to install it")
        out = root()
        check("install: ok io.github.nt_f.echowall" in out, f"root installed it ({out.strip()})")
        st, _, body = b.call("GET", "/api/apps"); d = json.loads(body)
        check("io.github.nt_f.echowall" in [a["package"] for a in d["apps"]] and d["install"]["state"] == "ok", "in the Apps card's list")
    finally:
        proc.terminate()
        try: proc.wait(5)
        except subprocess.TimeoutExpired: proc.kill()
    print("apkget: all ok" if not fails else f"apkget: {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
