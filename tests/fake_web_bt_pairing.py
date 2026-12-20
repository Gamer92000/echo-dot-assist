#!/usr/bin/env python3
"""Signed web pairing commands with Wyoming, without a Home Assistant connection.

The host daemon talks H4 to a simulated controller; observe its real Write
Scan Enable commands rather than only testing the HTTP response.
"""
import gzip
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import threading
import time
import tty

from webclient import Browser, req, wait_port

ROOT = Path(__file__).resolve().parents[1]
PORT, WEB = 17651, 17652
PAIR = "/api/bluetooth/pairing"


class Controller:
    """Minimal controller; commands succeed, no peers or audio."""
    def __init__(self):
        self.master, self.slave = os.openpty()
        tty.setraw(self.master)
        tty.setraw(self.slave)
        self.path = os.ttyname(self.slave)
        self.mode = None
        threading.Thread(target=self.reader, daemon=True).start()

    def reader(self):
        buf = b""
        while True:
            try:
                buf += os.read(self.master, 4096)
            except OSError:
                return
            while len(buf) >= 4:
                assert buf[0] == 1, f"unexpected H4 type {buf[0]}"
                size = buf[3]
                if len(buf) < 4 + size:
                    break
                op = int.from_bytes(buf[1:3], "little")
                data, buf = buf[4:4 + size], buf[4 + size:]
                reply = bytes(64)
                if op == 0x2002:
                    reply = struct.pack("<HB", 251, 8)
                elif op == 0x0c1a:
                    self.mode = data[0]  # 3 discoverable+connectable, 0 off
                params = struct.pack("<BHB", 1, op, 0) + reply
                os.write(self.master, bytes([4, 0x0e, len(params)]) + params)


def until(fn, timeout=8):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if fn():
            return
        time.sleep(0.1)
    raise AssertionError("timed out")


def main():
    ctrl = Controller()
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        state = root / "state"
        state.mkdir()
        (state / "adopted").write_text("1\n")
        env = dict(os.environ, HASSMIC_STATE=str(state), HASSMIC_BT_DEV=ctrl.path,
                   HASSMIC_CAP=str(ROOT / "testdata/alexa_espeak.raw"),
                   HASSMIC_PLAY=str(root / "play.raw"), HASSMIC_MDNS_FILE=str(root / "none"),
                   HASSMIC_MODELS=str(root / "models"))
        args = [str(ROOT / "build/hassmic-host"), "-P", "wyoming", "-w", "remote",
                "-p", str(PORT), "-W", str(WEB), "-z", "0", "-o", "0", "-a", "0",
                "-i", "0", "-L", "-E", "-n", "Echo Pairing Test"]
        for radio in (True, False):
            with open(root / "log", "w+") as log:
                proc = subprocess.Popen(args + ([] if radio else ["-B"]), env=env, stderr=log)
                try:
                    wait_port(PORT, WEB)
                    b = Browser(WEB)
                    assert req(WEB, "POST", PAIR, b"on")[0] == 401
                    assert b.call("POST", PAIR, b"on")[0] == 401
                    assert b.login_with_button(proc)
                    assert b.state()["bluetooth_pairing"] is False
                    st, headers, js = req(WEB, "GET", "/app.js")
                    assert st == 200 and b"Start pairing" in gzip.decompress(js)
                    assert b.call("POST", PAIR, b"on\n")[0] == 400
                    if not radio:
                        assert b.call("POST", PAIR, b"on")[0] == 409
                        print("ok   unavailable radio: start refused")
                        continue
                    until(lambda: ctrl.mode == 0)
                    assert b.call("POST", PAIR, b"on")[0] == 200
                    start_ctr = b.ctr
                    until(lambda: ctrl.mode == 3 and b.state()["bluetooth_pairing"] is True)
                    print("ok   Wyoming, signed start: discoverable")
                    assert b.call("POST", PAIR, b"off")[0] == 200
                    until(lambda: ctrl.mode == 0 and b.state()["bluetooth_pairing"] is False)
                    assert b.call("POST", PAIR, b"on", ctr=start_ctr)[0] == 401
                    assert ctrl.mode == 0
                    print("ok   signed stop; replay, unsigned and unapproved requests refused")
                    assert b.call("POST", PAIR, b"on")[0] == 200
                    until(lambda: ctrl.mode == 3)
                    assert b.set(bluetooth_audio="off")["applied"] == 1
                    until(lambda: ctrl.mode == 0 and b.state()["bluetooth_pairing"] is False)
                    assert b.call("POST", PAIR, b"on")[0] == 409
                    assert b.set(bluetooth_audio="on")["applied"] == 1
                    print("ok   disabling Bluetooth audio stops pairing and prevents new starts")
                    assert b.call("POST", PAIR, b"on")[0] == 200
                    until(lambda: ctrl.mode == 3)
                    assert b.call("POST", PAIR, b"off")[0] == 200
                    until(lambda: ctrl.mode == 0)
                except BaseException:
                    log.flush()
                    log.seek(0)
                    print(log.read()[-10000:])
                    raise
                finally:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()
                    # Remove the browser approval so the next run tests the same login path.
                    for name in ("web_clients", "web_wait"):
                        (state / name).unlink(missing_ok=True)


if __name__ == "__main__":
    main()
