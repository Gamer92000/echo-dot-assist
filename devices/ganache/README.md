# Echo Dot 4th gen with clock, 2020 (`ganache`)

Model B7W644, MediaTek MT8512, Fire OS 6.5.7.5 (`NS6575`/8349), `ro.product.device` = `ganache`
(`ro.product.model` `AEOGN`, `ro.product.name` `ganache_mt8512_nand`). **This port builds and has not run on a
ganache yet**: everything below is worked out from the 8349 firmware (`update-kindle-ganache_mt8512_nand-NS6575_user_8349_0013323246980.bin`,
sha256 `c8530e57…4683d`, `device.conf`), with brownie's runs behind it: ganache is the Echo Dot 4's platform with
the clock display added, and the audio libraries are byte for byte brownie's (`probe.md5`; only `PuffinApp` differs).
**gamer-firebreak has no ganache route yet** (`firebreak/devices/ganache.py` and its assets are to come), so there is
no install command on this page yet either; the layer this port's releases publish,
`hassmic-ganache-overlay.zip`, is what that route will bake in. The hardware is not locked away, though:
[TECHO5 Dot](https://github.com/HuskerMinion/techo5-dot) unlocks a B7W644 over the same test pads with its own
loaders and installs its own Linux (Alpine plus `echod`) — a different stack from this port's Fire OS one, and its
`access` loader is verified on three units (techo5-dot#112), but nothing of its chain is gamer-firebreak's.

- **Platform**: the [Echo Dot 4's](../brownie/README.md) throughout — the [Echo 4's](../laser/README.md) MT8512 with
  kernel 4.9.77+ and an MT7663 for Wi-Fi and Bluetooth, `libmixerAPI.so` and `libpryon.so` byte for byte brownie's —
  with the Echo Dot 5's NAND, UBI and boot chain.
- **Storage**: NAND. The bootloader sits in `brhgptlk_0..3`, raw MTD partitions; after them comes `ubi0`, whose UBI
  volumes are the A/B slots (`boot`, `uboot`, `system`), `tee1`/`tee2`, `idme_nand`, `persist`, `misc`, `cache` and
  `userdata`. The system is a SquashFS image as root; `/data` is UBIFS. No GPT, no eMMC; `scripts/otatool.py`'s remount
  path does not apply.
- **Audio**: as the Dot 4's, a TI TAS5805M or a Maxim MAX98396 amplifier by board (the MP device tree carries both
  nodes, disabled, U-Boot enabling by what it finds). The speaker gain setting works on either.
- **Light ring**: 12 RGB LEDs on one of three drivers (TI LP5036, ISSI IS31FL3246 or Awinic AW21036), whichever the
  board was built with; the port finds it, as stock does.
- **The clock**: a second LED chip beside the ring's — `lp5036@30`, `ti,lp5036-frame` on the MP tree (the tree's
  `ringled0`/`display0` aliases), or `is31fl3246@30` / `aw21036@34` by board. Stock's `displayd` writes whole frames
  to it (`/system/etc/led_display_config.json` gives each driver's frame and brightness paths) and it shows the time,
  alarms and marquee text. **hassmic does not drive it**: it stays stock's, and the live ring's colour files
  (`device.conf` `LED_FRAME`) do not match it. Open, to check on a unit: that `displayd` keeps running behind
  `lockdown.sh` and `alexa-off.sh` (it is in neither's service lists), and that stopping `sntpd`/`time_update` (which
  the lockdown does stop) leaves the clock with a time — Home Assistant's clock should carry it, as on every model.
- **Sensors**: a TSL2572 light sensor, as the Dot 4's (`tsl25723@39` on the DSP's I2C).
- **USB**: no connector; it comes out on test pads inside the case. TECHO5's ganache documentation wires them as GND
  on `TM92`, D− on `TM49`, D+ on `TM48`, and `TM91` beside them carries 12 V: tape over it, never connect +5 V. The
  boot loader answers on USB as `0e8d:2000` after power-on and for under a second; its fastboot is `1949:02d0` (the
  Dot 4's is `1949:02b0`).

## Read this first

- **Nothing here has run on a ganache.** No flash, no NAND backup, no measurement on the hardware: the volume curve
  and the music latency are brownie's, on a byte-identical audio path, until measured on a ganache unit (`board.c`,
  PLAN.md "Ganache port").
- **There is no install route in this project's tooling yet.** The layer is published with the releases
  (`hassmic-ganache-overlay.zip`, packed by `scripts/overlay.py` from this port's bundle), but `firebreak unlock
  --device ganache` does not exist until gamer-firebreak gains the device: its `brownie` route is the model (the
  platform, the boot chain and the partition sizes are brownie's, and TECHO5's verified `access` loader shows the
  preloader window is the same), with the tables derived from ganache's own payload and marked untested until a unit
  says otherwise.
- **`TM91`, one of the test pads, carries 12 V** (TECHO5's documentation). Tape over it before soldering anything.
- **Never connect +5 V to the test pads.** The Echo keeps running on its own power adapter; the USB wires carry data
  and ground only.
- **The older the Echo's firmware, the likelier an unlock works.** Never let the Echo update: do not set it up with
  the Alexa app, and keep it off Wi-Fi until any install is done (an update would also move it off build 8349, which
  everything here is pinned against).

## What you need

Besides the [general requirements](../../README.md#requirements) of the project:

- A screwdriver for the case, a spudger, a fine-tip soldering iron, flux, thin wire (26–30 AWG), and a USB cable to
  sacrifice or a USB breakout board: only its data and ground wires are used
- `adb`/`fastboot` (platform-tools), `uv`, and Python 3.12+; a Linux host, or Windows with gamer-firebreak run
  natively. TECHO5's ganache pages (`docs/install-ganache.md`, `tools/install-ganache.py`) are the reference for the
  wiring and the USB rules (`73-ganache.rules`) meanwhile.

## What the port runs

Read from the firmware, as brownie's was before a Dot 4 confirmed it (the two device trees carry the same nodes):

- Stock kernel (4.9.77+), Amazon's mixer, Pryon wake word engine and DSP firmware. `INSTALL=cannoli-ubi`:
  `/system` gets the Dot 5's writable OverlayFS on `/data`, mounted early in boot by [`prepare.sh`](prepare.sh)
  (ganache's own IKCONFIG has `OVERLAY_FS` and `UBIFS`, `kconfig`), and the same rollback: after two boots in a row
  in which nothing on the network reached the Echo it steps back one version, and each version it steps away from is
  never installed again ([the Dot 5's page](../cannoli/README.md#how-the-port-runs) has it in full).
- The buttons (`gpio-keys`), the mute switch (`gpio-privacy`), Bluetooth (`/dev/stpbt`, the MT7663 as on the Dot 4),
  the light sensor (TSL2572, the Echo 4's lines), phone calls over Bluetooth (the Dot 5's PCM path, `DL6`/`UL5`, from
  the kernel's routing table), Amazon's call microphone (micHfp).
- Wi-Fi motion: the Dot 4's module (`hassmic_rcpi4m.ko`, `HM_KALLSYMS`), built against ganache's own kernel config
  and CRCs (`kconfig`, `Module.symvers`, read out of its boot image; the module imports the same `nicRxFillRFB` and
  `nicRxGetRcpiValueFromRxv` as laser's and brownie's drivers).
- The light ring live: each LED's colour file of whichever of the three drivers is there, at stock's brightness for
  that driver (`led_mute_ring_config.json` has a table per driver).
- The clock: stock's, beside the port (above).
- Open, on a unit: voice (the wake word, echo cancellation in a room, a reply); the buttons and the mute switch in
  use; the live ring; the clock behind the lockdown; Wi-Fi motion; push updates, adb over Wi-Fi and the rollback;
  phone calls and Bluetooth audio; the volume curve and the music latency (brownie's stand in); the speaker gain's
  ceiling; guided setup.

## What has been checked, without a ganache

- The firmware: the OTA's sha256, its images unpacked (the FIT's kernel, its MP and DVT device trees, the IKCONFIG,
  the SquashFS rootfs), the identity (`NS6575`, `AEOGN`, `ganache_mt8512_nand`, SDK 25, Android 7.1.2), the stock
  services of `device.conf` against ganache's own init files, and the `probe.md5` files (`libmixerAPI.so`,
  `libpryon.so`, `libasp.so`, `bin/mixer` byte for byte brownie's; `bin/PuffinApp` `31306ca9…`, ganache's own).
- The kernel's CRCs: `tools/kcrc.py` over ganache's own `vmlinux`, its exports checked against ganache's stock
  modules (`Module.symvers`).
- The SELinux policy: this model's [`sepolicy.rules`](sepolicy.rules) and hassmic's own compiled into ganache's
  stock policy by `tools/sepolicy-check.sh ganache` — every type there, and the plugins' domain exactly what the
  install wants.
- The build: `make DEVICE=ganache STUBS=1` and the firmware build, the layer packed by `scripts/overlay.py`
  (`tests/overlay_test.py` holds its invariants for a ganache bundle).

## Reference: what a route will have to settle

From the firmware and from TECHO5's ganache work, for gamer-firebreak's `ganache` device (the brownie route is the
model):

- The platform, the boot chain and the partition sizes are brownie's (`ganache-partitions.csv` in gamer-firebreak
  already carries the twelve partitions' hashes per build, 6562 to 8888); the `boot` volume is `0xC1C000`, `uboot`
  `0xF8000`, `system` `0x7728000`, `misc` `0x3E000`, as brownie's.
- TECHO5's verified loaders for ganache: an `access` loader resealed over the stock U-Boot payload (sha256
  `a9737d…8347`, image 970,752 bytes) run from the preloader window, and a `techo5b` loader written to `uboot_b`
  that forces the recovery configuration at every boot. The brownie-style route keeps `uboot_b` stock and loads a
  `recovery-b` loader in RAM instead; which of the two a route takes is to be decided there, the brownie model
  keeping the Echo's own bootloader untouched.
- To read out of ganache's own images before writing any table: the U-Boot FIT's RSA key (`brhgptlk_0`'s signature
  node), the `-recovery` configuration's name in `boot.img`'s FIT, `ramdisk_rc`, `fstab`, and the `access` loader's
  `partition-size` output for the boot limit. No TWRP ganache exists; whether brownie's TWRP assets fit ganache's
  `boot.img` is to be checked on a unit.

The pinned firmware is `update-kindle-ganache_mt8512_nand-NS6575_user_8349_0013323246980.bin`; unpacked, it sits
under `firmware/ganache/` (git-ignored, never in the repository): `devices/README.md` and the Dot 5's page say how.
