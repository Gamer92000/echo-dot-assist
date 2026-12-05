#!/usr/bin/env python3
"""Fail-closed patch for the exact MDZ-25-DA mibt_ble shipped binary."""
import hashlib
import struct
import sys
from pathlib import Path

src, dst = map(Path, sys.argv[1:3])
data = bytearray(src.read_bytes())
if hashlib.sha256(data).hexdigest() != "0f05a6bfaa7199d75ddc3d59a3bc5fa1e74ece911bfee75255b40e76ea1fddf0":
    raise SystemExit("Unexpected mibt_ble build; refusing to patch")
if data[:6] != b"\x7fELF\x02\x01":
    raise SystemExit("Expected little-endian ELF64")
phoff = struct.unpack_from("<Q", data, 32)[0]
entsize, count = struct.unpack_from("<HH", data, 54)
flag = 0x4b76e0
for i in range(count):
    off = phoff + i * entsize
    p_type, p_flags, p_off, va, pa, filesz, memsz, align = struct.unpack_from("<IIQQQQQQ", data, off)
    if p_type == 1 and va == 0x45b000 and memsz == 0x5c6e0 and p_flags == 6:
        struct.pack_into("<Q", data, off + 40, memsz + 4)
        break
else:
    raise SystemExit("Expected writable segment not found")
pc = 0x4093c4
offset = pc - 0x400000
if struct.unpack_from("<I", data, offset)[0] != 0x52800022:
    raise SystemExit("Expected SSP acceptance instruction not found")
delta = flag - pc
if delta % 4 or not -(1 << 20) <= delta < (1 << 20):
    raise SystemExit("Policy flag outside LDR literal range")
# LDR W2, flag: default zero (deny), changed only by the local guard.
struct.pack_into("<I", data, offset, 0x18000002 | ((delta // 4 & 0x7ffff) << 5))
dst.write_bytes(data)
