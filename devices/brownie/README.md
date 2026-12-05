# Echo Dot 4th gen, 2020 (`brownie`)

Model B7W64E (the unit itself reports `ro.product.model` = `AEOBN`), MediaTek MT8512, Fire OS
6.5.7.5 (`NS6575`/8349, 2026-10-27), Android 7.1.2, ARM32 bionic, `ro.product.device` =
`brownie`. The fingerprint is
`Amazon/brownie_mt8512_nand/brownie:6.0/NS6575/8349N:user/amz-p,release-keys`
(`evidence/props.txt`).

**Status (2026-12-05): the port runs, on one unit.** Rooted by hand through Firebreak's preloader
window, that unit boots `hassmic` from `system_b` as a satellite: Pryon's wake word, the
microphones, the speaker, the ring through stock's `ledcontroller` (the reduced table of
`/system/etc/hassmic-led-table.json`, see `../../patches/`), and the ring as an RGB `light` in
Home Assistant, with SELinux enforcing. The signed OTA push path was exercised on it too:
`boot.sh` prefers the update under `/data/local/hassmic/ota/`, and `ota/tries` goes from 1 to 0
once the daemon stays up a minute. One unit is a first data point, not a release: there is no
guided setup and the rollback has not been tried. Everything else in this directory was read on
the unit over adb, read-only; [`PORTING_NOTES.md`](PORTING_NOTES.md) maps which file shows what,
and `evidence/` holds the raw captures.

## What is in this directory

| File | What it is |
|---|---|
| `device.conf` | identity, stock services, daemon user/groups and install class for the PC and on-device scripts |
| `device.mk` | build settings: ARM32 bionic API 24, mixer + Pryon, stock libraries, Wi-Fi motion module |
| `board.c` | the daemon's hardware constants: inputs, Bluetooth, wake word, sensors, LEDs, calls |
| `hassmic.rc` | init services and the trigger that starts the satellite |
| `sepolicy.rules` | the policy rules the system image is patched with |
| `prepare.sh` | the boot-time overlay and rollback, as laser's and cannoli's |
| `kconfig`, `Module.symvers`, `probe.md5`, `stubs/` | kernel config, module CRCs, stock-file checksums, link stand-ins |
| `evidence/` | the read-only adb captures every value above comes from |

## Install

**No guided setup: the install is manual, and it writes `system_b` alone.** It is the same way
in as the Echo 4 (`laser`) — [Firebreak](https://github.com/bboe/firebreak)'s preloader window,
with U-Boot's FIT check falling to CVE-2026-46728 — on a unit already opened for USB, and it was
done on one Echo Dot 4 by hand:

- **Image**: built offline with this port's files and the patched policy baked into the unit's
  own system partition (squashfs in the UBI volume `system_b`, read off the Echo as root). No
  brownie OTA bundle has been published, so `FIRMWARE_FILE`/`FIRMWARE_SHA256` are empty.
- **Cut into pieces**: `system_b` is one squashfs in UBI, not eMMC, so it is cut into pieces no
  larger than the partition allows (31457280 bytes). Each piece declares the whole image's size,
  which is what UBI's map needs here — reading them as sparse `RAW`/`FILL` will not do — and
  every piece is checked against its sha256 before it is written; the first mismatch stops the
  install.
- **The window**: the unit is caught in the preloader, the pieces go to `system_b`, and the Echo
  boots from slot B. Slot A, `uboot_a`/`uboot_b`, `tee1`/`tee2`, `misc`, `persist` and
  `userdata` are not written: the stock slot stays as the fallback.
- **The way back to slot A** was shown by HuskerMinion in
  [bboe/firebreak#211](https://github.com/bboe/firebreak/issues/211): the preloader window and
  `misc_image("a")`. Not tried here.
- **Serial console**: the same thread documents UART **J6**, three pads (GND, a 60 Hz pulse, TX)
  at **921600 8N1, 1.8 V, TX only**, which shows the preloader and U-Boot. **The TM91 pads are
  12 V**; a board died there.

Do not adapt laser's eMMC steps: brownie has no eMMC, no `system_a` ext4 image and no
`firebreak unlock --device laser` equivalent.

## Build

With the Android NDK r21e in `toolchain/android-ndk-r21e` and the stock libraries unpacked
into `firmware/brownie/rootfs/system/lib`:

```sh
make DEVICE=brownie          # ARM binaries into build/brownie/
make DEVICE=brownie STUBS=1  # the same, without firmware: stand-ins from stubs/*.syms
```

In this checkout neither is present, so the device build stops at the compiler; the exact
failure is recorded in `PORTING_NOTES.md` ("Build attempt"). The PC build does work:

```sh
make host DEVICE=brownie     # build/hassmic-host with brownie's board.c
```
