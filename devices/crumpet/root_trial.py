#!/usr/bin/env python3
"""Crumpet C78MP8 root experiment: capture, prepare and staged NAND trial.

No Amazon image, device identity or private NAND data is included here. The
default modes only read the device or work on local files. A write requires an
explicit stage and serial-bound confirmation; it never reboots the Echo.
"""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import uuid


HERE = Path(__file__).resolve().parent
DELTA = HERE / "tee1-root-delta.json"
OFFICIAL_2022_SHA = "990cfcfa861c96e4bec53da32347b14b9cf44847f84f188c226cea820532083d"
STOCK_2023_CODE_SHA = "4e8a844d65e1e0b48512e93011ff4e1bfe78cf72d17ed66daff5cd70ab9da189"
OFFICIAL_2022_CODE_SHA = "03441d8ccf2827ccd0b2f2ee467c86646e7dd2d0380eefc244bcd2d17aef95e5"
LK_SHA = "01d64ae0cb6ce8fac6a7b32b6a9ea2ece65d100d2c269c82ea8797b72c4af1b6"
STOCK_TEE_SHA = "921b1b69e401ae8e2552084437ab314bb847e3330e1f1fbff853d34d8cdd44bd"
BOOT_B_SHA = "6a4af41b92550d671d6f152e4c863fe63ba9a3f27d6fe3c69f75216ff501dfd4"
ROOT_TEE_SHA = "c1ae80bd7741a1f4ae7cc2d98972d88aaac19224dc3a105a3a882fd3365221fb"
BLOCK = 0x40000
PL_CODE_START, PL_CODE_END = 0x8000, 0x2D000
PARTS = {0: ("brhgptpl_0", BLOCK), 2: ("lk_a", 0x180000),
         3: ("lk_b", 0x180000), 4: ("brhgptpl_1", BLOCK),
         7: ("brhgptpl_2", BLOCK), 10: ("brhgptpl_3", BLOCK),
         12: ("tee1", 0x500000), 14: ("tee2", 0x500000),
         15: ("boot_b", 0xF40000)}
MTD_LINE = re.compile(r'^mtd(\d+): ([0-9a-fA-F]+) ([0-9a-fA-F]+) "([^"]+)"$', re.M)
SERIAL = re.compile(r"[A-Za-z0-9._:-]+\Z")


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def now() -> str:
    return datetime.now(timezone.utc).isoformat()


def private_file(path: Path, data: bytes) -> None:
    with path.open("xb") as stream:
        stream.write(data)
    path.chmod(0o600)


def read_exact(path: Path, size: int, expected_sha: str | None = None) -> bytes:
    data = path.read_bytes()
    if len(data) != size or (expected_sha and sha(data) != expected_sha):
        raise ValueError(f"Unexpected size or SHA-256: {path}")
    return data


def adb(serial: str, *args: str, timeout: int = 120) -> bytes:
    result = subprocess.run(["adb", "-s", serial, *args], capture_output=True, timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"adb {args[:2]} failed: {result.stderr[:200]!r}")
    return result.stdout


def shell(serial: str, command: str, timeout: int = 20) -> str:
    return adb(serial, "shell", command, timeout=timeout).decode(errors="replace").strip().strip("\x00")


def live_identity(serial: str) -> dict[str, str]:
    result = {key: shell(serial, f"getprop {key}") for key in (
        "ro.product.device", "ro.build.version.name", "ro.boot.slot_suffix",
        "ro.boot.pl_build_desc", "ro.boot.unlocked_kernel", "sys.boot_completed")}
    result["id"] = shell(serial, "id")
    required = {"ro.product.device": "crumpet",
                "ro.build.version.name": "Fire OS 6575.1 (NS65751/8888)",
                "ro.boot.slot_suffix": "_b", "ro.boot.unlocked_kernel": "true",
                "sys.boot_completed": "1"}
    if any(result.get(key) != value for key, value in required.items()):
        raise RuntimeError(f"Unexpected device/firmware/slot/boot state: {result}")
    if "20220323_062523" not in result["ro.boot.pl_build_desc"] or "uid=0(root)" not in result["id"]:
        raise RuntimeError("Official 2022 RAM boot with ADB root is required")
    return result


def live_layout(serial: str) -> None:
    lines = shell(serial, "cat /proc/mtd")
    found = {int(index): (int(size, 16), int(erase, 16), name)
             for index, size, erase, name in MTD_LINE.findall(lines)}
    for index, (name, size) in PARTS.items():
        if found.get(index) != (size, BLOCK, name):
            raise RuntimeError(f"mtd{index} layout differs from the tested Crumpet")
    for index, size in ((0, BLOCK), (12, 0x500000)):
        geometry = shell(serial, f"cat /sys/class/mtd/mtd{index}/size "
                          f"/sys/class/mtd/mtd{index}/erasesize "
                          f"/sys/class/mtd/mtd{index}/writesize "
                          f"/sys/class/mtd/mtd{index}/flags")
        if geometry.split() != [str(size), str(BLOCK), "4096", "0x400"]:
            raise RuntimeError(f"mtd{index} NAND geometry differs")


def live_read(serial: str, index: int) -> bytes:
    expected_size = PARTS[index][1]
    data = adb(serial, "exec-out", "cat", f"/dev/mtd/mtd{index}ro")
    if len(data) != expected_size:
        raise RuntimeError(f"mtd{index} read returned {len(data)} bytes, expected {expected_size}")
    return data


def capture(serial: str, workdir: Path) -> dict:
    if workdir.exists():
        raise FileExistsError(f"Refusing existing capture directory: {workdir}")
    identity = live_identity(serial)
    live_layout(serial)
    workdir.mkdir(mode=0o700, parents=True)
    report: dict = {"kind": "crumpet-private-capture", "created_utc": now(),
                    "serial": serial, "identity": identity, "partitions": {},
                    "device_writes": False}
    try:
        for index, (name, _) in PARTS.items():
            data = live_read(serial, index)
            private_file(workdir / f"mtd{index}-{name}-stock.bin", data)
            report["partitions"][name] = {"mtd": index, "bytes": len(data), "sha256": sha(data)}
    finally:
        private_file(workdir / "capture.json", (json.dumps(report, indent=2) + "\n").encode())
    return report


def apply_delta(stock: bytes) -> bytes:
    patch = json.loads(DELTA.read_text())
    if (patch["format"] != "crumpet-tee1-delta-v1" or
            len(stock) != patch["base_size"] or
            sha(stock) != patch["base_sha256"] or
            patch["result_sha256"] != ROOT_TEE_SHA):
        raise ValueError("TEE delta does not match the pinned stock image")
    result = bytearray(stock)
    end = 0
    for item in patch["changes"]:
        offset = item["offset"]
        data = bytes.fromhex(item["data_hex"])
        if offset < end or not data or offset + len(data) > len(stock):
            raise ValueError("Overlapping or out-of-range TEE delta")
        if any((offset + i) // BLOCK not in (0, 4) for i in range(len(data))):
            raise ValueError("TEE delta touches an unexpected eraseblock")
        result[offset:offset + len(data)] = data
        end = offset + len(data)
    if sha(result) != ROOT_TEE_SHA:
        raise ValueError("TEE candidate SHA-256 differs")
    changed = [i for i in range(len(stock) // BLOCK)
               if stock[i * BLOCK:(i + 1) * BLOCK] != result[i * BLOCK:(i + 1) * BLOCK]]
    if changed != [0, 4]:
        raise ValueError(f"Unexpected changed TEE blocks: {changed}")
    return bytes(result)


def prepare(workdir: Path, official_path: Path) -> dict:
    stock: dict[int, bytes] = {}
    for index, (name, size) in PARTS.items():
        stock[index] = read_exact(workdir / f"mtd{index}-{name}-stock.bin", size)
    for index in (0, 4, 7, 10):
        if sha(stock[index][PL_CODE_START:PL_CODE_END]) != STOCK_2023_CODE_SHA:
            raise ValueError(f"brhgptpl copy {index} is not the tested 2023 code")
    for index, expected in ((2, LK_SHA), (3, LK_SHA), (12, STOCK_TEE_SHA),
                            (14, STOCK_TEE_SHA), (15, BOOT_B_SHA)):
        if sha(stock[index]) != expected:
            raise ValueError(f"{PARTS[index][0]} differs from tested firmware")
    official = read_exact(official_path, PL_CODE_END, OFFICIAL_2022_SHA)
    pl0 = stock[0][:PL_CODE_START] + official[PL_CODE_START:PL_CODE_END] + stock[0][PL_CODE_END:]
    tee1 = apply_delta(stock[12])
    private_file(workdir / "mtd0-preloader-2022-candidate.bin", pl0)
    private_file(workdir / "mtd12-tee1-root-candidate.bin", tee1)
    report = {"kind": "crumpet-root-candidate-preparation", "created_utc": now(),
              "reference_firmware": "Fire OS 6575.1 (NS65751/8888), slot _b",
              "original": {str(i): sha(data) for i, data in stock.items()},
              "preloader_candidate_sha256": sha(pl0),
              "tee1_candidate_sha256": sha(tee1),
              "changed_tee1_eraseblocks": [0, 4],
              "device_writes": False, "cold_boot_on_this_device_validated": False}
    private_file(workdir / "candidates.json", (json.dumps(report, indent=2) + "\n").encode())
    return report


def report_step(path: Path, report: dict, name: str, value: object) -> None:
    report.setdefault("steps", {})[name] = value
    path.write_text(json.dumps(report, indent=2) + "\n")
    path.chmod(0o600)


def staged_remote(serial: str, data: bytes, path: Path, label: str, tag: str) -> str:
    local = path / f"stage-{tag}-{label}.bin"
    private_file(local, data)
    remote = f"/data/local/tmp/crumpet-{tag}-{label}.bin"
    adb(serial, "push", str(local), remote)
    check = adb(serial, "exec-out", "cat", remote)
    if check != data:
        raise RuntimeError(f"Remote staging mismatch for {label}")
    return remote


def program(serial: str, index: int, block_number: int, remote: str) -> None:
    offset = block_number * BLOCK
    mtd = f"/dev/mtd/mtd{index}"
    shell(serial, f"/vendor/bin/flash_erase {mtd} {offset:#x} 1", timeout=60)
    shell(serial, f"/vendor/bin/nandwrite -N -s {offset:#x} {mtd} {remote}", timeout=60)


def write_stage(serial: str, workdir: Path, stage: str, confirmation: str) -> dict:
    if confirmation != f"{serial}:{stage}":
        raise ValueError(f"Pass --confirm {serial}:{stage} to select this device and stage")
    manifest = json.loads((workdir / "candidates.json").read_text())
    capture_report = json.loads((workdir / "capture.json").read_text())
    if manifest.get("kind") != "crumpet-root-candidate-preparation":
        raise ValueError("Candidate manifest missing or invalid")
    if capture_report.get("kind") != "crumpet-private-capture" or capture_report.get("serial") != serial:
        raise ValueError("Capture does not belong to the selected ADB serial")
    identity = live_identity(serial)
    live_layout(serial)
    stock_pl = read_exact(workdir / "mtd0-brhgptpl_0-stock.bin", BLOCK, manifest["original"]["0"])
    stock_tee = read_exact(workdir / "mtd12-tee1-stock.bin", 0x500000, manifest["original"]["12"])
    candidate_pl = read_exact(workdir / "mtd0-preloader-2022-candidate.bin", BLOCK,
                              manifest["preloader_candidate_sha256"])
    candidate_tee = read_exact(workdir / "mtd12-tee1-root-candidate.bin", 0x500000, ROOT_TEE_SHA)
    if (sha(stock_pl[PL_CODE_START:PL_CODE_END]) != STOCK_2023_CODE_SHA or
            sha(candidate_pl[PL_CODE_START:PL_CODE_END]) != OFFICIAL_2022_CODE_SHA or
            candidate_pl[:PL_CODE_START] != stock_pl[:PL_CODE_START] or
            candidate_pl[PL_CODE_END:] != stock_pl[PL_CODE_END:]):
        raise ValueError("Preloader candidate code or per-device regions differ")
    if candidate_tee != apply_delta(stock_tee):
        raise ValueError("TEE candidate no longer matches pinned delta")
    for pinned_index, pinned_sha in ((2, LK_SHA), (3, LK_SHA),
                                     (12, STOCK_TEE_SHA), (14, STOCK_TEE_SHA),
                                     (15, BOOT_B_SHA)):
        if manifest["original"][str(pinned_index)] != pinned_sha:
            raise ValueError(f"Pinned stock mtd{pinned_index} digest differs")
    for pl_index in (4, 7, 10):
        name, size = PARTS[pl_index]
        saved = read_exact(workdir / f"mtd{pl_index}-{name}-stock.bin", size,
                           manifest["original"][str(pl_index)])
        if sha(saved[PL_CODE_START:PL_CODE_END]) != STOCK_2023_CODE_SHA:
            raise ValueError(f"Other preloader copy {pl_index} is not stock 2023")
    if stage in ("install-preloader", "restore-preloader"):
        index, blocks = 0, [0]
        current = stock_pl if stage == "install-preloader" else candidate_pl
        wanted = candidate_pl if stage == "install-preloader" else stock_pl
        if live_read(serial, 12) != stock_tee:
            raise RuntimeError("TEE1 must be stock before changing preloader")
    else:
        index, blocks = 12, [4, 0]
        current = stock_tee if stage == "install-tee1" else candidate_tee
        wanted = candidate_tee if stage == "install-tee1" else stock_tee
        if live_read(serial, 0) != candidate_pl:
            raise RuntimeError("Prepared official 2022 preloader copy 0 is absent")
    if live_read(serial, index) != current:
        raise RuntimeError("Live partition differs from the prepared source; no write performed")
    # Recheck the other known partitions immediately before touching NAND.
    for untouched in (2, 3, 4, 7, 10, 14, 15):
        if sha(live_read(serial, untouched)) != manifest["original"][str(untouched)]:
            raise RuntimeError(f"mtd{untouched} differs from captured firmware")
    tag = uuid.uuid4().hex[:12]
    log = workdir / f"write-{stage}-{tag}.json"
    report = {"kind": "crumpet-staged-nand-trial", "created_utc": now(),
              "serial": serial, "stage": stage, "identity": identity,
              "mtd": index, "blocks": blocks, "before_sha256": sha(current),
              "wanted_sha256": sha(wanted), "nand_write_attempted": False,
              "write_readback_validated": False, "cold_boot_validated": False}
    report_step(log, report, "live_preflight", "passed")
    remote: dict[tuple[int, str], str] = {}
    for block_number in blocks:
        for label, image in (("rollback", current), ("wanted", wanted)):
            data = image[block_number * BLOCK:(block_number + 1) * BLOCK]
            remote[block_number, label] = staged_remote(serial, data, workdir,
                                                        f"{block_number}-{label}", tag)
    report_step(log, report, "remote_staging", "byte-for-byte-verified")
    if "uid=0(root)" not in shell(serial, "id"):
        raise RuntimeError("Root lost before NAND write")
    report["nand_write_attempted"] = True
    report_step(log, report, "write_started", now())
    try:
        expected = bytearray(current)
        for block_number in blocks:
            program(serial, index, block_number, remote[block_number, "wanted"])
            expected[block_number * BLOCK:(block_number + 1) * BLOCK] = wanted[
                block_number * BLOCK:(block_number + 1) * BLOCK]
            if live_read(serial, index) != expected:
                raise RuntimeError(f"Readback mismatch after block {block_number}")
            report_step(log, report, f"block_{block_number}", "readback-matched")
        for check in (1, 2):
            if live_read(serial, index) != wanted:
                raise RuntimeError(f"Final readback {check} differs")
        report["write_readback_validated"] = True
        report_step(log, report, "state", "installed-awaiting-cold-boot" if stage.startswith("install") else "restored")
    except Exception as error:
        report_step(log, report, "write_error", f"{type(error).__name__}: {error}")
        try:
            for block_number in blocks:
                program(serial, index, block_number, remote[block_number, "rollback"])
            restored = live_read(serial, index) == current
            report_step(log, report, "rollback", "verified" if restored else "failed")
            if not restored:
                raise RuntimeError("Rollback readback differs")
        except Exception as rollback_error:
            report_step(log, report, "rollback_error", f"{type(rollback_error).__name__}: {rollback_error}")
            raise RuntimeError(f"NAND write failed and rollback is unverified; keep power on. Log: {log}") from rollback_error
        raise RuntimeError(f"NAND write failed, original restored; log: {log}") from error
    return report


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="mode", required=True)
    capture_parser = modes.add_parser("capture", help="Read and save private MTD backups under temporary ADB root")
    capture_parser.add_argument("--serial", required=True)
    capture_parser.add_argument("--workdir", type=Path, required=True)
    prepare_parser = modes.add_parser("prepare", help="Build candidates offline from captured stock partitions")
    prepare_parser.add_argument("--workdir", type=Path, required=True)
    prepare_parser.add_argument("--official-preloader", type=Path, required=True)
    write_parser = modes.add_parser("write", help="One explicit NAND stage; requires temporary ADB root")
    write_parser.add_argument("--serial", required=True)
    write_parser.add_argument("--workdir", type=Path, required=True)
    write_parser.add_argument("--stage", required=True, choices=("install-preloader", "install-tee1",
                                                        "restore-tee1", "restore-preloader"))
    write_parser.add_argument("--confirm", required=True)
    args = parser.parse_args()
    os.umask(0o077)
    if hasattr(args, "serial") and not SERIAL.fullmatch(args.serial):
        parser.error("Invalid ADB serial")
    if args.mode == "capture":
        result = capture(args.serial, args.workdir)
    elif args.mode == "prepare":
        result = prepare(args.workdir, args.official_preloader)
    else:
        result = write_stage(args.serial, args.workdir, args.stage, args.confirm)
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as error:
        print(f"ERROR: {type(error).__name__}: {error}", file=sys.stderr)
        raise SystemExit(1)
