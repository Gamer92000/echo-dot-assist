#!/usr/bin/env python3
"""Web settings, persistence and actual Wyoming reply PCM through the host backend."""
import gzip
import json
import math
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile

from webclient import Browser, req, wait_port

ROOT = Path(__file__).resolve().parents[1]
PORT, WEB = 17653, 17654
RATE = 24000
FREQS = (100, 1000, 6000)
PCM = struct.pack("<%dh" % RATE, *(round(3500 * sum(math.sin(2 * math.pi * f * i / RATE) for f in FREQS)) for i in range(RATE)))


def event(sock, kind, data=None, payload=b""):
    data = json.dumps(data).encode() if data is not None else b""
    h = {"type": kind, "version": "1.5.4"}
    if data:
        h["data_length"] = len(data)
    if payload:
        h["payload_length"] = len(payload)
    sock.sendall(json.dumps(h).encode() + b"\n" + data + payload)


def reply(path):
    offset = path.stat().st_size if path.exists() else 0
    with socket.create_connection(("127.0.0.1", PORT), timeout=10) as sock:
        fmt = {"rate": RATE, "width": 2, "channels": 1}
        event(sock, "audio-start", fmt)
        for i in range(0, len(PCM), 1024):
            event(sock, "audio-chunk", fmt, PCM[i:i + 1024])
        event(sock, "audio-stop")
        f = sock.makefile("rb")
        while True:
            h = json.loads(f.readline())
            f.read(h.get("data_length", 0) + h.get("payload_length", 0))
            if h["type"] == "played":
                break
    data = path.read_bytes()[offset:]
    assert len(data) == len(PCM), (len(data), len(PCM))
    return data


def power(pcm, hz):
    samples = struct.unpack("<%dh" % RATE, pcm)
    re = sum(samples[i] * math.cos(2 * math.pi * hz * i / RATE) for i in range(RATE // 2, RATE))
    im = sum(samples[i] * math.sin(2 * math.pi * hz * i / RATE) for i in range(RATE // 2, RATE))
    return re * re + im * im


def check_state(b, db):
    settings = {s["name"]: s["value"] for s in b.state()["settings"]}
    assert [settings["speech_equalizer_" + k] for k in ("bass", "mid", "treble")] == db


def main():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        state = root / "state"
        state.mkdir()
        (state / "adopted").write_text("1\n")
        play = root / "play.raw"
        env = dict(os.environ, HASSMIC_STATE=str(state), HASSMIC_PLAY=str(play),
                   HASSMIC_CAP=str(ROOT / "testdata/alexa_espeak.raw"),
                   HASSMIC_MDNS_FILE=str(root / "none"), HASSMIC_MODELS=str(root / "models"))
        args = [str(ROOT / "build/hassmic-host"), "-P", "wyoming", "-w", "remote",
                "-p", str(PORT), "-W", str(WEB), "-z", "0", "-o", "0", "-a", "0",
                "-i", "0", "-L", "-E", "-B", "-n", "Speech EQ test"]
        key = None
        for restart in (False, True):
            with open(root / "log", "w+") as log:
                proc = subprocess.Popen(args, env=env, stderr=log)
                try:
                    wait_port(PORT, WEB)
                    b = Browser(WEB, sk=key)
                    if restart:
                        check_state(b, [-6, 0, 6])
                        again = reply(play)
                        assert again == filtered
                        print("ok   saved speech EQ restored after daemon restart")
                        assert b.set(speech_equalizer_bass=0, speech_equalizer_mid=0, speech_equalizer_treble=0)["applied"] == 3
                        assert reply(play) == flat
                        print("ok   Flat restores exact original reply PCM")
                        continue
                    assert b.login_with_button(proc)
                    key = b.sk
                    check_state(b, [0, 0, 0])
                    st, _, js = req(WEB, "GET", "/app.js")
                    assert st == 200 and b"Speech equalizer" in gzip.decompress(js)
                    # No change until authorised; native mixer values are independent.
                    native = {s["name"]: s["value"] for s in b.state()["settings"] if s["name"].startswith("equalizer_")}
                    flat = reply(play)
                    assert b.set(speech_equalizer_bass=-6, speech_equalizer_treble=6)["applied"] == 2
                    check_state(b, [-6, 0, 6])
                    assert {s["name"]: s["value"] for s in b.state()["settings"] if s["name"].startswith("equalizer_")} == native
                    assert b.set(speech_equalizer_mid=7)["applied"] == 0
                    check_state(b, [-6, 0, 6])
                    filtered = reply(play)
                    delta = [10 * math.log10(power(filtered, f) / power(flat, f)) for f in FREQS]
                    assert delta[2] - delta[0] > 9, delta
                    print("ok   signed web controls shape actual Wyoming reply:", [round(d, 1) for d in delta], "dB")
                except BaseException:
                    log.flush()
                    log.seek(0)
                    print(log.read()[-8000:])
                    raise
                finally:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()


if __name__ == "__main__":
    main()
