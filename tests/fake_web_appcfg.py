#!/usr/bin/env python3
"""An app's own settings (appcfg.c, GET/POST /api/apps/cfg), end to end: build/hassmic-host-screen with a stand-in screen
UI (HASSMIC_SCREEN: this file run as --ui) that lists Echo-Wall with the managed configurations android.c's read_cfg
would read from its APK, and logs what hassmic hands back (the cfgv/cfgset lines android.c turns into Android's
restrictions for the app):

- the list as the page gets it: kinds, choices, a secret by its name; a bundle left out
- values of each kind kept and handed to the app; refused ones (another kind, a choice it has not, another app, a
  key it has not) change nothing; a secret only sealed, never shown again; unsigned requests refused
- kept over a restart of hassmic, handed to the app again by the new UI; "reset" hands an empty bundle
- kept with the app's signer: the same package signed by another developer finds none (the file deleted); a secret
  never taken from a plain request; a multi-select's default with its values apart"""
import json, os, signal, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tests"))

PKG = "io.github.nt_f.echowall"
SIG = os.environ.get("FAKE_UI_SIG", "ab" * 32)
UI_LINES = ["ready 960 480",
            f"app {PKG}\tEcho-Wall\t0",
            f"cfgsig {PKG}\t{SIG}",
            f"cfg {PKG}\tdashboard\t2\tDashboard after Home\tIts sections become pages\toverview",
            f"cfgc {PKG}\tdashboard\toverview\tOverview",
            f"cfgc {PKG}\tdashboard\tpool\tPool",
            f"cfg {PKG}\tclock2\t1\tSecond clock\t\tfalse",
            f"cfg {PKG}\tlock_minutes\t5\tLock screen after\t\t5",
            f"cfg {PKG}\tpages\t4\tPages\t\trooms\x1fcams",
            f"cfgc {PKG}\tpages\trooms\tRooms",
            f"cfgc {PKG}\tpages\tcams\tCameras",
            f"cfg {PKG}\timmich_key\t6\tImmich API key\t\t",
            f"cfg {PKG}\tlayout\t7\tA bundle\t\t",
            "app org.schabi.newpipe\tNewPipe\t0",
            "apps."]

if __name__ == "__main__" and sys.argv[1:] == ["--ui"]:
    print("\n".join(UI_LINES), flush=True)
    with open(os.environ["FAKE_UI_IN"], "a") as log:
        for l in sys.stdin.buffer:
            if l.startswith(b"cfg"): log.write(l.decode("utf-8", "replace")); log.flush()
    sys.exit(0)

from webclient import Browser, req, wait_port  # noqa: E402

WEB, API = 16998, 16999
fails = 0
def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: fails += 1


def main():
    tmp = tempfile.mkdtemp(prefix="hm-appcfg-")
    state, uin = os.path.join(tmp, "state"), os.path.join(tmp, "ui.in")
    os.makedirs(state)
    runner = os.path.join(tmp, "ui")
    with open(runner, "w") as f: f.write(f"#!/bin/sh\nexec {sys.executable} {os.path.abspath(__file__)} --ui\n")
    os.chmod(runner, 0o755)
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(tmp, "play.raw"),
               HASSMIC_MDNS_FILE=os.path.join(tmp, "none"), HASSMIC_ARB_ADDR="127.255.255.255", HASSMIC_MODELS=os.path.join(tmp, "models"),
               HASSMIC_SCREEN=runner, FAKE_UI_IN=uin, HASSMIC_LOGIN_MS="20000:100")
    log = os.path.join(tmp, "log")
    def start():
        return subprocess.Popen([f"{ROOT}/build/hassmic-host-screen", "-P", "esphome", "-p", str(API), "-n", "Echo Cfg", "-L", "-z", "0", "-o", "0",
                                 "-a", "0", "-i", "0", "-W", str(WEB)], env=env, stdout=subprocess.DEVNULL, stderr=open(log, "a"))
    def ui_in():
        try: return open(uin).read()
        except FileNotFoundError: return ""
    def until(f, secs=10):
        end = time.time() + secs
        while time.time() < end:
            if f(): return True
            time.sleep(0.1)
        return False
    proc = start()
    try:
        wait_port(API, WEB)
        b = Browser(WEB)
        check(b.login_with_button(proc), "logged in with the action button")
        check(req(WEB, "GET", "/api/apps/cfg")[0] == 401 and req(WEB, "POST", "/api/apps/cfg", f"{PKG}\nclock2=true".encode())[0] == 401, "unsigned: refused")
        def get(): return json.loads(b.call("GET", "/api/apps/cfg")[2])
        check(until(lambda: any(a["pkg"] == PKG for a in get()["apps"])), "the UI's list came")
        d = get(); app = next(a for a in d["apps"] if a["pkg"] == PKG)
        keys = {e["key"]: e for e in app["entries"]}
        check(list(keys) == ["dashboard", "clock2", "lock_minutes", "pages", "immich_key"], f"its five, the bundle left out ({list(keys)})")
        check(keys["dashboard"]["kind"] == "choice" and keys["dashboard"]["choices"] == [["overview", "Overview"], ["pool", "Pool"]], "a choice with its labels")
        check(keys["immich_key"]["secret"] and keys["immich_key"]["set"] is False and "default" not in keys["immich_key"], "the API key taken as a secret")
        check(keys["pages"]["default"] == "rooms\x1fcams", f"a multi-select's default, its values apart ({keys['pages']['default']!r})")
        check(not any(a["pkg"] == "org.schabi.newpipe" for a in d["apps"]), "an app that declares nothing: not listed")

        st, _, _ = b.call("POST", "/api/apps/cfg", f"{PKG}\nclock2=true\nlock_minutes=12\ndashboard=pool\npages=rooms\x1fcams".encode())
        check(st == 200, "values of four kinds saved")
        check(until(lambda: f"cfgset {PKG}" in ui_in()), "handed to the app")
        got = ui_in()
        check(f"cfgv {PKG}\tclock2\t1\ttrue" in got and f"cfgv {PKG}\tlock_minutes\t5\t12" in got and f"cfgv {PKG}\tpages\t4\trooms\x1fcams" in got,
              "each with its kind, as android.c puts it in the bundle")
        for bad, what in ((f"{PKG}\nclock2=yes", "a bool that is not one"), (f"{PKG}\ndashboard=garage", "a choice it has not"),
                          (f"{PKG}\nlock_minutes=1e3", "a number that is not one"), (f"{PKG}\nlayout=1", "a bundle"),
                          (f"{PKG}\nnot_there=1", "a key it has not"), ("org.schabi.newpipe\nx=1", "an app without settings"),
                          (f"{PKG}\nimmich_key=plain", "a secret in plain text")):
            st, _, body = b.call("POST", "/api/apps/cfg", bad.encode())
            check(st == 400 and json.loads(body).get("error"), f"refused: {what} ({json.loads(body).get('error')})")
        v = {e["key"]: e.get("value") for e in next(a for a in get()["apps"] if a["pkg"] == PKG)["entries"]}
        check(v["clock2"] == "true" and v["dashboard"] == "pool" and v["lock_minutes"] == "12", "nothing of the refused ones kept")

        st, _, body = b.call("POST", "/api/apps/cfg", lambda ctr: f"{PKG}\nsecret immich_key {b.seal(ctr, b'a' + bytes([9]) + b'b').hex()}".encode())
        check(st == 400, f"refused: a control character, sealed ({json.loads(body).get('error')})")
        st, _, body = b.call("POST", "/api/apps/cfg", lambda ctr: f"{PKG}\nsecret immich_key {b.seal(ctr, b'a' + bytes([10]) + b'clock2=false').hex()}".encode())
        check(st == 400, "refused: a sealed value is one line, never a second setting")
        secret = b"s3cr3t-Immich-key"
        st, _, _ = b.call("POST", "/api/apps/cfg", lambda ctr: f"{PKG}\nsecret immich_key {b.seal(ctr, secret).hex()}".encode())
        check(st == 200, "a secret sent sealed")
        check(until(lambda: f"\timmich_key\t6\t{secret.decode()}" in ui_in()), "handed to the app as it was typed")
        body = b.call("GET", "/api/apps/cfg")[2]
        check(b"s3cr3t" not in body and json.loads(body)["apps"][0]["entries"][4]["set"] is True, "never shown again: \"set\" only")
        mode = os.stat(os.path.join(state, "appcfg", PKG)).st_mode & 0o777
        check(mode == 0o600, f"kept in state/appcfg, 0600 ({oct(mode)})")

        proc.send_signal(signal.SIGTERM); proc.wait(10)
        open(uin, "w").close()
        proc = start(); wait_port(API, WEB)
        check(until(lambda: f"cfgset {PKG}" in ui_in(), 15) and f"\tclock2\t1\ttrue" in ui_in(), "after a restart: kept, handed to the app again")
        open(uin, "w").close()
        st, _, _ = b.call("POST", "/api/apps/cfg", f"{PKG}\nreset".encode())
        check(st == 200 and until(lambda: f"cfgset {PKG}" in ui_in()) and "cfgv" not in ui_in(), "reset: an empty bundle, the app's own defaults")
        st, _, _ = b.call("POST", "/api/apps/cfg", f"{PKG}\nclock2=true".encode())
        check(st == 200 and open(os.path.join(state, "appcfg", PKG)).readline() == f"sig {SIG}\n", "kept with its signer")
        proc.send_signal(signal.SIGTERM); proc.wait(10)
        open(uin, "w").close()
        env["FAKE_UI_SIG"] = "cd" * 32
        proc = start(); wait_port(API, WEB)
        check(until(lambda: any(a["pkg"] == PKG for a in get()["apps"]), 15), "listed again, signed by another developer")
        v = [e.get("value") for e in next(a for a in get()["apps"] if a["pkg"] == PKG)["entries"]]
        check(v == [None] * len(v) and not os.path.exists(os.path.join(state, "appcfg", PKG)) and "cfgv" not in ui_in(),
              "another signer: none of the values, the file deleted, nothing handed to it")
    finally:
        proc.terminate()
        try: proc.wait(5)
        except subprocess.TimeoutExpired: proc.kill()
    print("appcfg: all ok" if not fails else f"appcfg: {fails} failed")
    if fails: print(open(log).read()[-3000:])
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
