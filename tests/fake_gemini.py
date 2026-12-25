#!/usr/bin/env python3
"""End-to-end test of Gemini Live dual wake word routing against build/hassmic-host.

Uses only the Python standard library (minimal RFC 6455 server) so it runs without .venv.
"""
import base64
import hashlib
import json
import os
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request

WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def ws_recv_frame(conn):
    def readn(n):
        buf = b""
        while len(buf) < n:
            chunk = conn.recv(n - len(buf))
            if not chunk:
                return None
            buf += chunk
        return buf

    hdr = readn(2)
    if not hdr:
        return None, None
    op = hdr[0] & 0x0F
    masked = hdr[1] & 0x80
    length = hdr[1] & 0x7F
    if length == 126:
        ext = readn(2)
        if not ext:
            return None, None
        length = struct.unpack("!H", ext)[0]
    elif length == 127:
        ext = readn(8)
        if not ext:
            return None, None
        length = struct.unpack("!Q", ext)[0]
    mask = readn(4) if masked else b""
    payload = readn(length) if length else b""
    if payload is None:
        return None, None
    if masked:
        payload = bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
    return op, payload


def ws_send_text(conn, text):
    data = text.encode("utf-8")
    n = len(data)
    if n < 126:
        hdr = bytes([0x81, n])
    elif n < 65536:
        hdr = struct.pack("!BBH", 0x81, 126, n)
    else:
        hdr = struct.pack("!BBQ", 0x81, 127, n)
    conn.sendall(hdr + data)


class MockGeminiServer:
    def __init__(self):
        self.sock = socket.socket()
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(4)
        self.port = self.sock.getsockname()[1]
        self.headers = {}
        self.path = ""
        self.setup = None
        self.audio_bytes = 0
        self.connected = threading.Event()
        self.got_setup = threading.Event()
        self.got_audio = threading.Event()
        self.done = threading.Event()
        self.stop = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        self.sock.settimeout(0.5)
        while not self.stop.is_set():
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            try:
                self._handle(conn)
            finally:
                try:
                    conn.close()
                except OSError:
                    pass

    def _handle(self, conn):
        conn.settimeout(10)
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = conn.recv(1024)
            if not chunk:
                return
            buf += chunk
        head = buf.decode("latin1").split("\r\n\r\n", 1)[0].split("\r\n")
        self.path = head[0].split(" ")[1]
        self.headers = {}
        for line in head[1:]:
            if ":" in line:
                k, v = line.split(":", 1)
                self.headers[k.strip().lower()] = v.strip()
        key = self.headers["sec-websocket-key"]
        accept = base64.b64encode(hashlib.sha1((key + WS_GUID).encode()).digest()).decode()
        conn.sendall(
            f"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {accept}\r\n\r\n".encode()
        )
        self.connected.set()

        op, payload = ws_recv_frame(conn)
        assert op == 1, f"expected text setup frame, got op={op}"
        self.setup = json.loads(payload.decode("utf-8"))
        self.got_setup.set()
        ws_send_text(conn, json.dumps({"setupComplete": {}}))

        replied = False
        while not self.stop.is_set():
            op, payload = ws_recv_frame(conn)
            if op is None or op == 8:
                break
            if op == 9:
                continue
            if op != 1:
                continue
            msg = json.loads(payload.decode("utf-8"))
            ri = msg.get("realtimeInput", {})
            audio = ri.get("audio")
            if audio:
                assert audio.get("mimeType") == "audio/pcm;rate=16000", audio
                raw = base64.b64decode(audio["data"])
                self.audio_bytes += len(raw)
                if self.audio_bytes >= 3200 and not replied:
                    replied = True
                    self.got_audio.set()
                    ws_send_text(conn, json.dumps({
                        "serverContent": {
                            "inputTranscription": {"text": "hola gemini"},
                            "outputTranscription": {"text": "hola mundo"},
                            "modelTurn": {
                                "parts": [{
                                    "inlineData": {
                                        "mimeType": "audio/pcm;rate=24000",
                                        "data": base64.b64encode(b"\x00\x00" * 2400).decode(),
                                    }
                                }]
                            },
                            "turnComplete": True,
                        }
                    }))
                    self.done.set()

    def close(self):
        self.stop.set()
        try:
            self.sock.close()
        except OSError:
            pass


def wait_web(url, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        try:
            with urllib.request.urlopen(url, timeout=1) as r:
                return r.status, r.read().decode("utf-8")
        except urllib.error.HTTPError as e:
            return e.code, e.read().decode("utf-8")
        except Exception:
            time.sleep(0.1)
    raise RuntimeError(f"timeout waiting for {url}")


def run_case(binary, slot_env, expect_gemini):
    secret = "test-secret-key-123"
    srv = MockGeminiServer()
    try:
        with tempfile.TemporaryDirectory() as tmp:
            state = os.path.join(tmp, "state")
            os.makedirs(state)
            raw_in = os.path.join(tmp, "mic.raw")
            raw_out = os.path.join(tmp, "out.raw")
            with open(raw_in, "wb") as f:
                f.write(b"\x10\x00" * 16000 * 8)

            cfg_path = os.path.join(state, "gemini")
            with open(cfg_path, "w") as f:
                f.write(
                    f"enabled=1\nslot=1\nmodel=gemini-live-1\nvoice=Puck\n"
                    f"prompt=Responde breve en espanol.\nkey={secret}\n"
                )
            os.chmod(cfg_path, 0o600)

            api_port = free_port()
            web_port = free_port()
            env = os.environ.copy()
            env["HASSMIC_STATE"] = state
            env["HASSMIC_CAP"] = raw_in
            env["HASSMIC_PLAY"] = raw_out
            env["HASSMIC_GEMINI_URL"] = f"ws://127.0.0.1:{srv.port}/ws/bidi"
            env["HASSMIC_FAKE_WAKE_SLOT"] = str(slot_env)

            proc = subprocess.Popen(
                [binary, "-p", str(api_port), "-W", str(web_port), "-z", "0", "-a", "0", "-o", "0", "-i", "/dev/null"],
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            try:
                code, body = wait_web(f"http://127.0.0.1:{web_port}/api/state")
                assert code == 401, f"expected 401 on unauth /api/state, got {code}: {body}"
                assert secret not in body, "API key leaked in /api/state!"

                # Trigger wake word on slot_env while Home Assistant is NOT connected
                os.kill(proc.pid, signal.SIGUSR1)

                if expect_gemini:
                    assert srv.connected.wait(5), "hassmic did not connect to Gemini WebSocket"
                    assert srv.got_setup.wait(5), "hassmic did not send setup frame"
                    assert srv.headers.get("x-goog-api-key") == secret, f"bad header: {srv.headers}"
                    assert secret not in srv.path, "API key leaked in WebSocket URL!"

                    setup = srv.setup["setup"]
                    assert setup["model"] == "models/gemini-live-1", setup
                    assert setup["generationConfig"]["responseModalities"] == ["AUDIO"], setup
                    assert setup["generationConfig"]["speechConfig"]["voiceConfig"]["prebuiltVoiceConfig"]["voiceName"] == "Puck", setup
                    assert setup["systemInstruction"]["parts"][0]["text"] == "Responde breve en espanol.", setup

                    assert srv.got_audio.wait(5), "no 16 kHz PCM audio received from hassmic"
                    assert srv.done.wait(5), "did not finish mock Gemini reply"
                    time.sleep(0.5)
                    assert os.path.isfile(raw_out) and os.path.getsize(raw_out) > 0, "no Gemini PCM written to HASSMIC_PLAY"
                else:
                    assert not srv.connected.wait(1.0), "slot 0 must NOT trigger Gemini!"
            finally:
                proc.terminate()
                try:
                    out, err = proc.communicate(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    out, err = proc.communicate()
                assert secret not in out and secret not in err, "API key leaked in logs!"
    finally:
        srv.close()


def main():
    binary = os.path.abspath("build/hassmic-host")
    if not os.path.isfile(binary):
        sys.exit(f"missing {binary}; run make build/hassmic-host")

    run_case(binary, 1, True)
    run_case(binary, 0, False)
    print("PASS: fake_gemini.py")


if __name__ == "__main__":
    main()
