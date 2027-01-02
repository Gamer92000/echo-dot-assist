#!/usr/bin/env python3
"""Build the pinned volatile 2022 Crumpet root image; optionally upload to SRAM.

Default: offline hash checks only. --run uses Kamakiri2 and the generic stage-1
transport to RAM-write/jump the image at 0x200800. It has no NAND command path.
Only one Toshiba/NS65751 unit has been tested with this exact RAM image.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import logging
from pathlib import Path
import struct
import sys
import time


HERE = Path(__file__).resolve().parent
OFFICIAL_SHA = "990cfcfa861c96e4bec53da32347b14b9cf44847f84f188c226cea820532083d"
RAM_SHA = "d06e2b2cb4139205ba207bf7a56a69499b2335e222ab409d9ef1763bbc2c6dd1"
STAGE1_SHA = "0cec003fb8b594ed374270debc0aefb198d03d66d0f4ef3db5d5f1e706098296"
ADDRESS = 0x200800
MAGIC = 0xF00DD00D


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def build(official_path: Path) -> bytes:
    official = official_path.read_bytes()
    if len(official) != 0x2D000 or sha(official) != OFFICIAL_SHA:
        raise ValueError("Official 2022 Crumpet preloader size/SHA-256 differs")
    gfh_length = int.from_bytes(official[0x8000 + 0x20:0x8000 + 0x24], "little")
    load_address = int.from_bytes(official[0x8000 + 0x1C:0x8000 + 0x20], "little")
    if (gfh_length, load_address) != (149792, 0x200D00):
        raise ValueError("Unexpected official 2022 GFH layout")
    base = bytearray(0x800) + bytearray(official[0x8000 + 0x300:0x8000 + gfh_length])
    delta = json.loads((HERE / "ram-root-delta.json").read_text())
    if (delta["format"] != "crumpet-ram-root-delta-v1" or
            len(base) != delta["base_size"] or
            sha(base) != delta["base_sha256"] or
            delta["result_sha256"] != RAM_SHA):
        raise ValueError("RAM delta or official source does not match the pinned image")
    end = 0
    for item in delta["changes"]:
        offset = item["offset"]
        data = bytes.fromhex(item["data_hex"])
        if offset < end or not data or offset + len(data) > len(base):
            raise ValueError("Overlapping or out-of-range RAM delta")
        base[offset:offset + len(data)] = data
        end = offset + len(data)
    image = bytes(base)
    if sha(image) != RAM_SHA:
        raise ValueError("Volatile RAM image SHA-256 differs")
    return image


def upload_and_jump(port, image: bytes) -> None:
    padded = image + bytes(-len(image) % 512)

    def word(value: int) -> None:
        if not port.usbwrite(struct.pack(">I", value)):
            raise RuntimeError("USB RAM command transfer failed")

    for value in (MAGIC, 0x4000, ADDRESS, len(padded)):
        word(value)
    for offset, byte in enumerate(padded, 1):
        if not port.usbwrite(bytes((byte,))):
            raise RuntimeError(f"RAM transfer failed at offset {offset:#x}; no jump sent")
        if offset % 16384 == 0:
            print(f"RAM upload: {offset}/{len(padded)} bytes", flush=True)
    ack = port.usbread(4, maxtimeout=0)
    if ack != struct.pack(">I", 0xD0D0D0D0):
        raise RuntimeError(f"RAM transfer was not acknowledged: {bytes(ack).hex()}")
    print("RAM transfer acknowledged; jumping to the RAM image.", flush=True)
    for value in (MAGIC, 0x4001, ADDRESS):
        word(value)


def run(image: bytes, mtk_path: Path, private_dir: Path, wait_seconds: int) -> None:
    stage1 = mtk_path / "mtkclient/payloads/generic_stage1_payload.bin"
    if sha(stage1.read_bytes()) != STAGE1_SHA:
        raise ValueError("mtkclient generic stage-1 payload differs")
    if private_dir.exists() and not private_dir.is_dir():
        raise ValueError("--private-dir must be a directory")
    private_dir.mkdir(parents=True, exist_ok=True, mode=0o700)
    private_dir.chmod(0o700)
    sys.path.insert(0, str(mtk_path))
    from mtkclient.config.mtk_config import MtkConfig
    from mtkclient.Library.mtk_class import Mtk
    from mtkclient.Library.pltools import PLTools
    import usb.core

    config = MtkConfig(loglevel=logging.INFO)
    config.vid, config.pid = 0x0E8D, 0x0003
    config.ptype = "kamakiri2"
    config.hwparam_path = str(private_dir)
    config.readsocid = False
    mtk = Mtk(config=config, loglevel=logging.INFO)
    config.set_peek(mtk.daloader.peek)
    try:
        print("Waiting for BROM 0e8d:0003. Power on while holding Action.", flush=True)
        if not mtk.preloader.init():
            raise RuntimeError("BROM handshake failed")
        identity = (config.hwcode, config.hw_sub_code, config.hwver, config.swver)
        if not config.is_brom or identity != (0x8167, 0x8A00, 0xCB00, 1):
            raise RuntimeError(f"Unexpected BROM identity {identity!r}; upload refused")
        tools = PLTools(mtk, logging.INFO)
        print(f"SRAM transport backend: {type(tools.exploit).__name__}", flush=True)
        if not tools.runpayload(filename=str(stage1), dontack=True):
            raise RuntimeError("Generic SRAM transport upload failed")
        mtk.port.cdc.device.default_timeout = 3000
        print("Waiting for stage-1 ACK (a1a2a3a4; USB read timeout 3 seconds)...", flush=True)
        ack = mtk.port.usbread(4, maxtimeout=0)
        print(f"Stage-1 ACK: {bytes(ack).hex() or '<empty>'}", flush=True)
        if ack != struct.pack(">I", 0xA1A2A3A4):
            raise RuntimeError("Generic SRAM transport did not acknowledge; no RAM upload")
        upload_and_jump(mtk.port, image)
    finally:
        try:
            mtk.port.close(reset=False)
        except Exception:
            pass
    deadline = time.monotonic() + wait_seconds
    print(f"Watching for preloader USB 0e8d:2000 for {wait_seconds} seconds...", flush=True)
    while time.monotonic() < deadline:
        if usb.core.find(idVendor=0x0E8D, idProduct=0x2000) is not None:
            print("PRELOADER_USB_DETECTED: 0e8d:2000", flush=True)
            print("USB enumeration only; check Fire OS and ADB root separately.", flush=True)
            return
        time.sleep(0.25)
    raise RuntimeError("No preloader USB seen after RAM jump; capture UART before retrying")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--official-preloader", type=Path, required=True)
    parser.add_argument("--mtkclient-dir", type=Path, help="Checkout with pinned generic_stage1_payload.bin")
    parser.add_argument("--private-dir", type=Path, help="Private mtkclient hardware parameter directory")
    parser.add_argument("--run", action="store_true", help="Upload to volatile SRAM after offline verification")
    parser.add_argument("--usb-wait", type=int, default=60)
    args = parser.parse_args()
    if not 1 <= args.usb_wait <= 60:
        parser.error("--usb-wait must be 1..60 seconds")
    image = build(args.official_preloader)
    print(f"Offline RAM image OK: {len(image)} bytes at {ADDRESS:#x}; SHA-256 {sha(image)}", flush=True)
    if not args.run:
        print("Offline checks only. No device I/O; this image is not flashable.", flush=True)
        return 0
    if args.mtkclient_dir is None or args.private_dir is None:
        parser.error("--run requires --mtkclient-dir and --private-dir")
    run(image, args.mtkclient_dir, args.private_dir, args.usb_wait)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError) as error:
        print(f"ERROR: {type(error).__name__}: {error}", file=sys.stderr)
        raise SystemExit(1)
