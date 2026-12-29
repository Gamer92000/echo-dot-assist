#!/usr/bin/env python3
"""Fixtures for tests/unit/sounds_test.c: DIR/ui_wakesound.wav (16 kHz mono, 160 samples of 1000) and ZIP, an APK as
far as sounds.c cares: res/raw/stored.wav (48 kHz stereo, 480 frames of 300/-100) stored, the same deflated."""
import os, struct, sys, zipfile


def wav(rate, ch, frames):
    data = b"".join(struct.pack("<" + "h" * len(f), *f) for f in frames)
    fmt = struct.pack("<HHIIHH", 1, ch, rate, rate * ch * 2, ch * 2, 16)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"LIST" + struct.pack("<I", 3) + b"abc\0" + \
        b"data" + struct.pack("<I", len(data)) + data                 # an odd chunk before the data: padded, skipped
    return b"RIFF" + struct.pack("<I", len(body)) + body


def pool(*texts):
    offsets, data = b"", b""
    for text in texts:
        offsets += struct.pack("<I", len(data))
        data += bytes([len(text), len(text)]) + text + b"\0"
    data += bytes(-len(data) % 4)
    start = 28 + len(offsets)
    return struct.pack("<HH6I", 1, 28, start + len(data), len(texts), 0, 256, start, 0) + offsets + data


def resources():
    # Minimal table: one package, one raw entry, simple string value.
    values = pool(b"res/X7.mp3", b"res/de.mp3")
    types, keys = pool(b"raw"), pool(b"system_alerts_melodic_02")
    entry = struct.pack("<HHIHBBI", 8, 0, 0, 8, 0, 3, 0)
    def variant(language, value):
        config = struct.pack("<I4x2s54x", 64, language)
        header = struct.pack("<HHIB3xII", 0x201, 84, 104, 1, 1, 88)
        return header + config + bytes(4) + entry[:-4] + struct.pack("<I", value)
    # A locale-specific value comes first. Its missing file must not hide the default.
    chunk = variant(b"de", 1) + variant(b"", 0)
    package = struct.pack("<HHII256x4I", 0x200, 284, 284 + len(types + keys + chunk), 127,
                          284, 1, 284 + len(types), 1) + types + keys + chunk
    return struct.pack("<HHII", 2, 12, 12 + len(values + package), 1) + values + package


d, z = sys.argv[1], sys.argv[2]
os.makedirs(d, exist_ok=True)
open(os.path.join(d, "ui_wakesound.wav"), "wb").write(wav(16000, 1, [(1000,)] * 160))
stereo = wav(48000, 2, [(300, -100)] * 480)
with zipfile.ZipFile(z, "w") as f:
    f.writestr("resources.arsc", resources())
    # Silent 128 kb/s, 48 kHz MPEG-1 Layer III frames, no Amazon assets.
    f.writestr("res/X7.mp3", (bytes.fromhex("fffb94c0") + bytes(380)) * 8)
    f.writestr(zipfile.ZipInfo("AndroidManifest.xml"), b"\0" * 64)
    f.writestr("res/raw/stored.wav", stereo, compress_type=zipfile.ZIP_STORED)
    f.writestr("res/raw/deflated.wav", stereo, compress_type=zipfile.ZIP_DEFLATED)
