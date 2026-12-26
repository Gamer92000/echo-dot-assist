# Echo Pop 1st gen, 2023 (`churro`)

Model AEOCO (also C2H4R9), MediaTek MT8519, Fire OS 6.5.7.5 (`NS6575`/8349), `ro.product.device` = `churro`
(`ro.product.model` `AEOCO`, `ro.build.fingerprint` `Amazon/churro/churro:6.0/NS6575/8349N:user/amz-p,release-keys`).
**This port runs on a churro**: on 2026-12-25 one unit (Fire OS 6.5.7.5, build 8349, slot A) was unlocked and
rooted with gamer-firebreak's `unlock --device churro --overlay hassmic-churro-overlay.zip`, and the port came up
from the layer, started at boot in `u:r:hassmic:s0` with SELinux Enforcing, passed its self test and captured
audio; it is connected to Home Assistant and voice works (2026-12-26). The pinned firmware is `update-kindle-churro-NS6575_user_8349_0013323246980.bin` (sha256
`46ea04f79755d3745f1d93863847d6f70ac5b96905e867a2d1362873e52a389e`, `device.conf`), unpacked under
`firmware/churro/` (git-ignored, never in the repository).

- **Platform**: cannoli's MT8519 (the AZ2), with the same NAND, UBI and SquashFS layout and the same boot chain
  (`brhgptlk_0..3`, `ubi0`, A/B slots). `INSTALL=cannoli-ubi`, `LAYER=1`; the stock kernel is 5.4.86
  (`5.4.86-ab0013323246848`), and its `Module.symvers` CRCs match cannoli's (the stock MT7663 Wi-Fi/BT modules'
  `__versions` agree), so `hassmic_rcpi4m.ko` and `kconfig` are cannoli's.
- **Storage**: NAND with UBI volumes (`boot`, `uboot`, `system`, `tee1`/`tee2`, `idme_nand`, `persist`, `misc`,
  `cache`, `userdata`); `/system` is SquashFS, `/data` UBIFS. No GPT, no eMMC.
- **Audio**: 2 mics through a TI TLV320ADC5120 (`tlv320adc5120@4e`), TI TAS5805m mono amp (`tas5805m@2d` on i2c 0,
  the sound node's `tas5805m_1_dac`), with a Maxim MAX98396 (`max98396@38`) also in the trees as an alternate. No
  jack. Stock's HAL also checks a TAS2764 at `3-003e`, not in the shipped trees. Speaker gain uses the TAS5805m's
  `Master TAS5805m Playback Volume A` (0..158, stock 110, limit 118; MAX98396 `Speaker Volume A` as the alternate).
- **Light ring**: 5 RGB LEDs (`ledmod_0..4`) on an LP5018 or AW21018 (`lp5018@28` / `aw21018@20` on i2c 0). Stock's
  LED stack is the ACS one (`led-resources/acs_animation_list.txt`, 138 animations; the `*.animation_bin` files are
  5 pixels, 15 bytes a frame), so `LEDSHIM := 1` and the ACS path drives it. No display, no clock.
- **Sensors**: a TSL2540 light sensor (`4-0039`): stock's `libacehal_ambientLightSensor.so` names
  `/sys/bus/i2c/devices/4-0039/` and `tsl2540`, and `ueventd.mt8519.rc` declares `i2c-4/4-0039/iio:device*`, though
  none of the shipped FDTs has the node (i2c4 is disabled there). Kept in `board.c` from the HAL/ueventd evidence.
- **Mute**: `gpio-privacy` with the 1000 ms `enable-gpio-toggle-duration` (athena's), so the mute button's press is
  reported early (`privacy_button`, `privacy_settle_ms = 2000`). `gpio-keys` has only volume up/down; no action
  button (`action_combo = 1`).
- **Bluetooth**: MT7663 behind `btmtksdio` (`/dev/stpbt`), `btmanagerd` service, MAC from `/proc/idme/bt_mac_addr`
  (`btmac.sh`).
- **USB**: no connector. The boot loader answers as `0e8d:2000` on power-on for about a second (BL2 serial
  download), and its RAM fastboot is `1949:0690`. The pads are on the small power/debug board behind the rubber
  ring: GND on the marking holes, D+ (green) and D− (white); never connect +5 V.

## Read this first

- **The route writes slot A and uses a repacked Dot 5 TWRP in slot B.** On 2026-12-25 gamer-firebreak's
  `unlock --device churro --overlay hassmic-churro-overlay.zip` backed up slot A, slot B and misc, wrote a rooted
  `system_a` with the layer, stock `boot_a` and rooted `uboot_a`, then rebooted into slot A. TWRP is the Dot 5's,
  repacked with churro's USB init and fitted under U-Boot's boot read limit (`BOOT_READ=0xC1C000`); the loaders
  `access`, `select-a`, `recovery-b` and `root-a` are churro's own, built from its stock U-Boot, and start in RAM.
  The stock U-Boot's `bootimage_size` is `0xc1c000`, so the repacked TWRP had to fit under that read limit.
  The older-boot-chain symptom of [techo5-dot#141](https://github.com/HuskerMinion/techo5-dot/issues/141) is why
  TECHO5's installer stops before writing; firebreak's `access` loader answers its RAM fastboot (`product: churro`,
  `version: 0.4`, `version-bootloader: U-Boot 2019.04-tfffffff`, `secure: yes`, `fastboot_locked: yes`,
  `current-slot: _a`, `oem is_ubi: yes`) and its route does not rely on TECHO5's installer.
- **The older the Echo's firmware, the likelier an unlock works.** Never let the Echo update: do not set it up with
  the Alexa app, and keep it off Wi-Fi until any install is done (an update would also move it off build 8349, which
  everything here is pinned against).
- **Never connect +5 V to the test pads.** The Echo keeps running on its own power adapter; the USB wires carry
  data and ground only.

## What the port runs

Read from the firmware and seen on one unit:

- Stock kernel (5.4.86), Amazon's mixer, Pryon wake word engine (`/system/local/models/keyword/en-US/ALEXA/pryon.manifest`)
  and DSP firmware. `INSTALL=cannoli-ubi`: `/system` gets the Dot 5's writable OverlayFS on `/data`, mounted early
  in boot by [`prepare.sh`](prepare.sh), with the same rollback.
- The buttons (`gpio-keys`), the mute switch (`gpio-privacy`), Bluetooth (`/dev/stpbt`, `btmanagerd`), phone calls
  over Bluetooth (the Dot 5's PCM path, `DL6`/`UL5`, from the kernel's routing table), Amazon's call microphone
  (micHfp; `AFE.cfg` has the "Voice" path).
- The light ring live through the LED shim (`LEDSHIM := 1`), ACS animations, 5 pixels.
- Wi-Fi motion: `hassmic_rcpi4m.ko` built against cannoli's kernel config and CRCs.
- Home Assistant connected and voice working (2026-12-26).
- Not checked one by one on a unit: the buttons, mute, ring, light sensor, Wi-Fi motion,
  calls and Bluetooth audio; the volume curve and music latency (cannoli's stand in); the speaker gain's ceiling;
  `stock` and the other five builds (6562, 8149, 8338, 8344, 8888).

## What was checked from the firmware

- The firmware: the OTA's sha256, its images unpacked (the FIT's kernel and all FDT variants, the IKCONFIG, the
  SquashFS rootfs), the identity (`NS6575`, `AEOCO`, `churro`, SDK 25, Android 7.1.2), the stock services of
  `device.conf` against churro's own init files, and the `probe.md5` files (`libmixerAPI.so`, `libpryon.so`,
  `libasp.so`, `bin/mixer`, `bin/PuffinApp`).
- The kernel's CRCs: churro's stock modules' `__versions` against cannoli's `Module.symvers` (0 mismatches);
  churro's IKCONFIG differs from cannoli's only in the adjustments cannoli already made for GCC 4.8/OpenSSL.
- The SELinux policy: this model's [`sepolicy.rules`](sepolicy.rules) compiled into churro's stock policy with
  `SEPOLICY_TOOL=firmware/churro/magiskpolicy32`; every type it names exists in churro's policy.
- The build: `make DEVICE=churro STUBS=1` and `make unit-ringlive`.

## Reference: the churro route

TECHO5 (HuskerMinion/techo5-dot, `docs/install-churro.md`) is the reference for the BL2 window (`0e8d:2000`,
CDC ACM serial, handshake `a0`→`5f`, then `0a`/`50`/`05` echo-xor) and its RAM `access` loader, built from stock
`uboot.img` + `brhgptlk_0.img` + the echo64 EL3 stub (marker `U-Boot 2019.04-tfffffff`). Factory-2023 units accept
it; units updated by Fire OS have the newer boot chain and stop before writing (`techo5-dot#141`). gamer-firebreak's
churro route (`firebreak/devices/churro.py`) builds on that window with its own loaders, the repacked Dot 5 TWRP in
slot B and the layer in `system_a`. The pinned
firmware is `update-kindle-churro-NS6575_user_8349_0013323246980.bin`; unpacked, it sits under `firmware/churro/`
(git-ignored, never in the repository): `devices/README.md` and the Dot 5's page say how.
