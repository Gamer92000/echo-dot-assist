#!/usr/bin/env python3
"""The settings page's eight places (web.c conns) against build/hassmic-host: connections that send nothing, or a byte
now and then, do not keep a browser out, and end by themselves; the connections a browser opens ahead of need, a slow
phone and a slow upload are served."""
import json, os, signal, socket, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from webclient import wait_port, Browser, req

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB, WEB2, PLACES = 16962, 16964, 8         # a second Echo for what takes its time, meanwhile
GET = b"GET /api/hello HTTP/1.1\r\nHost: echo\r\n\r\n"
POST = b"POST /api/login HTTP/1.1\r\nHost: echo\r\nContent-Length: %d\r\n\r\n"


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: check.failed = True
check.failed = False


def start(port, d):
    env = dict(os.environ, HASSMIC_STATE=d, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw", HASSMIC_PLAY=os.path.join(d, "play.raw"),
               HASSMIC_MDNS_FILE=os.path.join(d, "none"), HASSMIC_ARB_ADDR="127.255.255.255")
    p = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", str(port - 1), "-n", "Echo Conns", "-L", "-z", "0", "-o", "0",
                          "-a", str(port + 1000), "-W", str(port)], env=env, stderr=open(os.path.join(d, "log"), "w"))
    wait_port(port); time.sleep(0.2)        # (wait_port's own connection gone again)
    return p


def dial(port, n=1):
    s = [socket.create_connection(("127.0.0.1", port), 5) for _ in range(n)]
    time.sleep(0.1); return s


def answer(s, secs=5):
    """the status of the answer that comes on S, 0: closed or nothing"""
    s.settimeout(secs)
    try: b = s.recv(64)
    except OSError: return 0
    return int(b.split()[1]) if b.startswith(b"HTTP/1.1 ") else 0


def get(port):
    try: return req(port, "GET", "/api/hello")[0]
    except OSError as e: return repr(e)


def close(ss):
    for s in ss: s.close()
    time.sleep(0.1)


def drip(port, head, first, out, key):
    """HEAD, then a byte a second: how long the Echo keeps the connection"""
    s = dial(port)[0]; t = time.monotonic(); s.sendall(head); s.settimeout(1)
    while time.monotonic() - t < 25:
        try:
            s.sendall(first)
            if not s.recv(1): break
        except TimeoutError: continue
        except OSError: break
    out[key] = time.monotonic() - t; s.close()


def main():
    d, d2 = tempfile.mkdtemp(), tempfile.mkdtemp(); a, b = start(WEB, d), start(WEB2, d2)
    try:
        kept = {}
        slow = [threading.Thread(target=drip, args=(WEB2, *x)) for x in ((b"GET / HTTP/1.1\r\nX: ", b"a", kept, "head"), (POST % 8000, b"a", kept, "body"))]
        for t in slow: t.start()

        silent = dial(WEB, PLACES); got = [get(WEB) for _ in range(3)]
        check(got == [200] * 3, f"{PLACES} silent connections: the page still answers: {got}")
        close(silent)

        ahead = dial(WEB, 6); time.sleep(2)
        for s in ahead[:4]: s.sendall(GET)
        got = [answer(s) for s in ahead[:4]] + [get(WEB) for _ in range(4)]
        check(got == [200] * 8, f"a browser's connections opened ahead, four used 2 s later, two never, and four new ones: {got}")
        close(ahead)

        # a phone at the edge of the Wi-Fi: its request comes in pieces while others open connections and say nothing
        silent = dial(WEB, PLACES - 1); phone = dial(WEB)[0]; body = b"0" * 6000; whole = POST % len(body) + body
        for i in range(0, len(whole), 500):
            phone.sendall(whole[i:i + 500]); time.sleep(0.2)
            if i % 1500 == 0: silent += dial(WEB)
        got = answer(phone); check(got == 400, f"a slow phone's request among them is read to its end: {got}")
        close(silent + [phone])

        br = Browser(WEB); check(br.login_with_button(a), "a browser logs in")
        s = dial(WEB)[0]; model = os.urandom(300000); silent = []; t = time.monotonic()
        head = {**br.headers("POST", "/api/mww/add/slow", model), "Content-Length": len(model)}
        raw = b"POST /api/mww/add/slow HTTP/1.1\r\n" + "".join(f"{k}: {v}\r\n" for k, v in head.items()).encode() + b"\r\n" + model
        for i in range(0, len(raw), 10000):
            try: s.sendall(raw[i:i + 10000])
            except OSError: break
            time.sleep(0.1); silent += dial(WEB) if len(silent) < 2 * PLACES else []
        got = answer(s, 10); check(got not in (0, 401, 413), f"a file on its way for {time.monotonic() - t:.0f} s goes on, {len(silent)} silent connections meanwhile: {got}")
        check(get(WEB) == 200, "...and the page answers")
        close(silent + [s])

        for t in slow: t.join()
        check(8 < kept["head"] < 13, f"a head that comes a byte a second: ended after {kept['head']:.1f} s")
        check(8 < kept["body"] < 16, f"...and a body: after {kept['body']:.1f} s")
    finally:
        for p in (a, b): p.terminate(); p.wait()
    if check.failed: print(open(os.path.join(d, "log")).read()[-3000:]); print("FAILED"); raise SystemExit(1)
    print("PASS")


main()
