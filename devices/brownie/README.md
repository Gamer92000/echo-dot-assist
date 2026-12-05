# Echo Dot 4th gen, 2020 (`brownie`)

Model B7W64E (the unit itself reports `ro.product.model` = `AEOBN`), MediaTek MT8512, Fire OS
6.5.7.5 (`NS6575`/8349, 2026-10-27), Android 7.1.2, ARM32 bionic, `ro.product.device` =
`brownie`. The fingerprint is
`Amazon/brownie_mt8512_nand/brownie:6.0/NS6575/8349N:user/amz-p,release-keys`
(`evidence/props.txt`).

**Status (2026-12-04): the port is prepared, not installed and not run.** Every value in this
directory was read on one rooted research unit over adb, read-only; there is no evidence that
`hassmic` has ever started on a brownie. Which files show what is mapped in
[`PORTING_NOTES.md`](PORTING_NOTES.md), and the raw commands and their output are in
[`evidence/`](evidence/). **Do not flash anything on the strength of this page.**

- **Storage**: NAND with UBI volumes, no eMMC and no GPT (`evidence/storage.txt`,
  `evidence/mtd.txt`): `uboot_a`/`uboot_b`, `boot_a`/`boot_b`, `system_a`/`system_b`,
  `tee1`/`tee2`, `misc`, `persist`, `cache`, `userdata`, plus the naming volumes
  `brhgptlk_0..3`/`reserve_0..3`. `/system` is squashfs, read-only, on `system_b`
  (`ubi0_10`); `/data` is `ubi0_12`, `/cache` `ubi0_11`, `/persist` `ubi0_5`.
- **Software**: the same Fire OS build as the Echo 4 (`laser`) and the Echo Dot 5
  (`cannoli`). The Alexa client is `puffin` (`/system/bin/PuffinApp`), Bluetooth is
  `/dev/stpbt` with `btmanagerd`, Wi-Fi is `wlan_mt76x3_sdio` (MT7663).
  `libmixerAPI.so` and `libpryon.so` are byte-identical to laser's and cannoli's;
  `libasp.so`, `bin/mixer` and `bin/PuffinApp` are *not* laser's (`probe.md5`,
  `evidence/bins.txt`).
- **Audio**: card 0 `mtsndcard` (`DLM`, `DL2`, `DL3`, `DL6` playback; `UL1`…`UL10`,
  `HOSTLESS_VA`, `HOSTLESS_PLAYBACK`) and card 1 `sndvoicedspcard` (the voice DSP). The
  amplifier is a TI TAS5805M on i2c `0-002c`; the microphones go through a TI
  TLV320ADC5140 on i2c `2-004c` (`evidence/audio.txt`).
- **LEDs**: 12, on one TI LP5036 at i2c `0-0031`, `lp5036:ledmod_0..11`. There is no second
  chip (`0-0030` is absent) and no `ledhven` supply switch (`evidence/leds.txt`,
  `evidence/ledhven.txt`). ledcontroller draws text animations of 12 pixels
  (`/system/etc/led-resources`, 206 files, 30 `volume_step` animations,
  `evidence/fs.txt`); brightness is a PWM (`/sys/class/pwm/pwmchip0/pwm6`), which stock's
  ledcontroller owns.
- **Sensors**: a TSL2572 light sensor on i2c `2-0039` (IIO `iio:device1`,
  `calibrated_lux`) and the SoC temperature zone `mtktscpu` (`evidence/thermal.txt`).
- **Inputs**: `gpio-keys` (volume down, volume up, action button; event3) and the
  `gpio-privacy` driver (latch state on `gpio-privacy-state`, button on
  `gpio-privacy-button`; `evidence/input_caps.txt`). The device tree's
  `enable-gpio-toggle-duration` is 50 ms here, not laser's 2 ms.
- **No Thread or Zigbee radio**: no `/dev/gp`, no `/system/bin/ot-rcp`, and no
  `otservice`/`connthreadsvc`/`zigbeeservice` (`evidence/bt.txt`,
  `evidence/services_defined.txt`). `board.c` has `radio_rcp = NULL`; there is no
  `THREAD := 1` and no `KMOD_RADIO`.
- **Wi-Fi motion**: the same `wlan_mt76x3_sdio` driver as laser's, on the same kernel
  (`4.9.77+`, module versions; `evidence/modules.txt`), so the module is built the same way
  (`device.mk`).
- **Firmware image**: no brownie OTA file has been identified or published yet. The unit's
  `ro.build.version.incremental` is `0013323246980` (the same build as laser's and
  cannoli's), but `FIRMWARE_FILE`/`FIRMWARE_SHA256` are deliberately empty — see
  `PORTING_NOTES.md`.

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

**There is no install route for brownie yet.** The intended one is the class this port is
written for: like cannoli, brownie's system is a squashfs image in the UBI volume
`system_b`, so a firmware image has to be built offline with the port's files and the patched
policy baked in, then written with a working root/unlock route. Neither exists here:

- no brownie OS builder (cannoli's `cannoli-ubi` class is what `device.conf` names, because
  it is the only existing UBI/SquashFS class — it is a placeholder, not a tested route);
- no documented unlock or root route for brownie; Firebreak has no brownie device, and the
  research unit was already rooted when the evidence was taken (`su` domain,
  `/init.firebreak.rc` present);
- no brownie firmware record to build from (see above).

Do not adapt laser's eMMC steps: brownie has no eMMC, no `system_a` ext4 image and no
`firebreak unlock --device laser` equivalent. See `PORTING_NOTES.md` for what must be worked
out first.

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
