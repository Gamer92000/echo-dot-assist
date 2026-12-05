# Porting notes: `brownie` (Echo Dot 4th gen, 2020)

Base: `laser` (Echo 4th gen, 2020), the same MediaTek MT8512, the same Fire OS `NS6575`/8349
build, the same kernel `4.9.77+` and the same ARM32 bionic userland. `cannoli` (Echo Dot 5,
NAND/UBI/squashfs) is the reference for storage and install class.

Everything below was read on one rooted research unit over adb, **read-only**, on 2026-12-04.
The commands and their raw output are in `evidence/`; the right-hand column names the file that
shows each difference. Nothing has been run with `hassmic` on a brownie: this is a prepared
port, not a tested one. Values that could not be justified from evidence are marked
**PENDIENTE** rather than guessed.

## `device.conf`, value by value

| Key | `laser` | `brownie` | Evidence | Note |
|---|---|---|---|---|
| `MODEL_NAME` | `Echo 4th gen (2020)` | `Echo Dot 4th gen (2020)` | `devices/MODELS.md` | retail model B7W64E |
| `MODEL_NUMBER` | `L4S3RE` | `B7W64E` | `devices/MODELS.md` | the unit reports `ro.product.model=AEOBN`, an internal name |
| `PRODUCT` | `laser` | `brownie` | `props.txt` | `ro.product.device` |
| `FIRMWARE_ID` | `NS6575` | `NS6575` | `props.txt` | same build; fingerprint `brownie_mt8512_nand` |
| `FIRMWARE_FILE` | laser's `.bin` | *(empty)* | `extra_props.txt` | **PENDIENTE**: no brownie OTA file identified/published. Incremental is `0013323246980`, the same as laser's, but the file name is not evidenced and is not guessed |
| `FIRMWARE_SHA256` | laser's hash | *(empty)* | — | **PENDIENTE**, same reason |
| `DEFAULT_ARGS` | `""` | `""` | — | no model-specific arguments |
| `PROBE_FILES` | 5 files | same 5 names | `probe.md5`, `bins.txt`, `stock_sysroot_md5.txt` | names are the same; three of the five files differ (below) |
| `INSTALL` | `laser-emmc` | `cannoli-ubi` | `storage.txt`, `mtd.txt` | brownie is NAND + UBI + squashfs, not eMMC/ext4. `cannoli-ubi` is the only existing UBI/SquashFS class; it is a **placeholder**, not a tested brownie route |
| `SEPOLICY_TOOL` | `firmware/laser/magiskpolicy32` | `firmware/brownie/magiskpolicy32` | — | path only; the tool is fetched by `scripts/lib/setup.sh` |
| `ROLLBACK` | `/data/hassmic-system` | `/data/hassmic-system` | `mtd.txt`, `prepare.sh` | `/data` is `ubi0_12`; the overlay mechanism is unchanged |
| `DAEMON_USER` | `puffin` | `puffin` | `users.txt`, `users_dt.txt` | uid 5100 |
| `DAEMON_GROUPS` | laser's list incl. `openthread` | same **minus** `openthread` | `users.txt` (puffin's stock group line), `bt.txt` | `input` for the keys, `net_bt_stack` for `/dev/stpbt`; no radio, so no `openthread`/`fifteen_four` |
| `ALEXA_PROP` | `com.amazon.puffin.PUFFIN_START` | same | `services_defined.txt` | `/init.mt851x_amazon.rc:177` |
| `ALEXA_SERVICES` | `puffin puffinmrmd cmbd dacd smarthomed` | `puffin puffinmrmd dacd smarthomed` | `svcs.txt` | `cmbd` is defined but was **ABSENT** (not running) on the unit |
| `UPDATE_SERVICES` | `otad ace_otad` | same | `svcs.txt`, `services_defined.txt` | `otad` defined, not running at the sample; `ace_otad` running (uid 5008) |
| `UPDATE_UID` | `ace_otad` | same | `users_dt.txt` | uid 5008 exists |
| `UPDATE_ONDEMAND` | `update_engine` | same | `services_defined.txt` | `/system/etc/init/on_demand_update_engine.rc` |
| `CLOUD_SERVICES` | laser's list | same list | `svcs.txt`, `services_defined.txt` | all names are in the unit's init set; `gadgetsd`, `adepd`, `time_update` were not running at the sample and are only stopped if they start |
| `BT_SERVICE` | `btmanagerd` | `btmanagerd` | `svcs.txt` | running in stock |
| `BOOT_DONE_PROP` | `amazon.headless.BOOT_COMPLETED` | same | `extra_props.txt` | `/system/etc/init/stop_animation_noart.rc:12` uses it |
| `UX_SERVICE` | `uxeventd` | `uxeventd` | `svcs.txt` | running |
| `SETUP_SERVICES` | three `oobed_*` | same three | `services_defined.txt`, `svcs.txt` | all defined in `init.oobe.puffin.rc`; `oobed_on_press`/`oobed_on_no_nw` were not running at the sample |
| `WIFI_SERVICE` | `wifisvc` | `wifisvc` | `svcs.txt` | running |
| `WLAN` | `wlan0` | `wlan0` | `net.txt` | MAC `2c:71:ff:0a:83:61` |
| `WIFI_AWAKE` | `ENFORCE_POWER_MODE 0` | same | `misc2.txt` | the same `wlan_mt76x3_sdio` driver; `get_power_mode` answers "enforce power mode 0 / system power mode: 0" |
| `WPA_SOCKETS` | `/data/misc/wifi/sockets` | same | `ubifs_labels.txt` | label `u:object_r:wpa_socket:s0` present |
| `KMOD` | `hassmic_rcpi4m.ko` | same | `modules.txt` | same driver and kernel; `Module.symvers` is laser's (the 21 CRCs checked identical, `device.mk`) |
| `KMOD_ARGS` | `""` | `""` | — | 32-bit defaults |
| `LED_FRAME` | 24 colour files + **two** `ledhven` switches | `"/sys/class/leds/lp5036:ledmod_*/color"` only | `leds.txt`, `ledhven.txt` | 12 LEDs on one LP5036 (`0-0031`); no `0-0030`, no `ledhven` |
| `RADIO_RCP` / `RADIO_SERVICES` / `RADIO_USER` / `RADIO_GROUPS` | GP712 + `ot-rcp` + three services | **not set** | `bt.txt`, `misc1.txt`, `services_defined.txt` | no 802.15.4 radio on brownie |
| `FW_KEEP` | DHCP accept rule | same | platform | same stock firewall layout (`def_firewall`, `ahe_firewall` present) |

## `board.c`, field by field (differences only)

| Field | `laser` | `brownie` | Evidence |
|---|---|---|---|
| `model` / `product` / `default_name` | Echo 4 | Echo Dot 4 | `props.txt`, `MODELS.md` |
| `codename` | `laser` | `brownie` | `props.txt` |
| `keypad` | `name:gpio-keys` | same | `input_caps.txt` (event3: KEY 0x72/0x73/0x8a) |
| `privacy_input` / `state` / `latch` | same names/path | same | `input_caps.txt`, `misc1.txt` |
| privacy toggle duration | 2 ms | **50 ms** (`enable-gpio-toggle-duration = 0x32`) | `extra_props.txt`, `users_dt.txt` |
| `bt_dev` | `/dev/stpbt` 240,0 | `/dev/stpbt` **241,0** | `bt.txt`, `misc1.txt` |
| `bt_mac` | `/proc/idme/bt_mac_addr` | same | `bt.txt` (`2C71FF6F093B`) |
| `wake_manifest`, `earcon_dir` | same paths | same | `fs.txt` (70 earcon files) |
| `thermal_type` | `mtktscpu` | same | `thermal.txt` (zone9) |
| `light_sensor` | TSL2572 `2-0039/iio:device1/calibrated_lux` | same | `thermal.txt` (reads 367) |
| `volume_steps` | 30 | 30 | `fs.txt` |
| LEDs | 24, two LP5036, `ledhven` both chips | **12**, one LP5036 `0-0031`, **no `ledhven`** | `leds.txt`, `led_hal.txt`, `ledhven.txt` |
| `ring_led_power` | two `ledhven` paths | **NULL** | `ledhven.txt` (`find … -name 'ledhven*'` empty) |
| `volume_curve` | `board_vol_laser` (measured) | `board_vol_dot2` (**stand-in**) | — (not measured on brownie) |
| `call_mic` | 1 (firmware only) | 1 (AFE.cfg "Voice" path present) | `asound.txt` |
| `sco_route` (playback) | `O00 I00`, `O01 I01` | `O00 I07`, `O01 I08` | `mixer3.txt` |
| `sco_route` (capture) | `O02 I02`, `O03 I03` | `O13 I00`, `O14 I01`, `O11 I10` | `mixer3.txt` |
| `sco_play` / `sco_cap` | `DL6 Playback` / `UL5 Capture` | same | `audio.txt` |
| `radio_rcp` | `/system/bin/ot-rcp` | **NULL** | `bt.txt`, `misc1.txt` |
| `music_latency_ms` | 90 (measured) | 0 (**70 ms default stands in**) | — (not measured on brownie) |

## Other differences that matter

- **Stock libraries/binary checksums.** `libmixerAPI.so` (`3a3025d3…`) and `libpryon.so`
  (`1d3315ea…`) are identical to laser's and cannoli's. `libasp.so` (`2326d1eb…` vs laser's
  `0aa66a9b…`), `bin/mixer` (`9809dc9a…` vs `4f9e6c33…`) and `bin/PuffinApp` (`824dc998…` vs
  `d53b4578…`) **differ** (`probe.md5`, `bins.txt`, `stock_sysroot_md5.txt`). The mixer is a
  different build, so `sepolicy.rules` gives the ashmem ring a dedicated `hassmic_audio_tmpfs`
  label instead of relying on generic tmpfs.
- **LED topology.** 12 single-chip LEDs instead of 24 on two chips; no `ledhven`; stock's
  animations are 12 pixels a frame (`fs.txt`: 206 LED resource files, 30 volume steps).
  `ring.c` therefore draws 12-pixel frames, and the live ring can only write colour files.
  Brightness is the PWM `pwmchip0/pwm6` (`led_hal.txt`, `ledhven.txt`), not a chip supply
  switch.
- **LED init evidence conflict.** `led_hal.txt` contains a capture of a ledcontroller init
  file that chowns `is31fl3246:ledmod_*` and `aw21036:ledmod_*` nodes; the file actually
  imported at boot, `/init.ledcontroller.rc` (`ledhven.txt`), chowns the present
  `lp5036:ledmod_0..11` nodes (72 `lp5036` lines), and `grep` finds no `is31fl3246`/`aw21036`
  in any imported rc. The `led_hal.txt` capture is treated as a stock artifact for other board
  revisions, but this should be re-checked before relying on LED permissions (**PENDIENTE**).
- **No Thread/Zigbee.** No `/dev/gp`, no `/system/bin/ot-rcp`, no `otservice`,
  `connthreadsvc` or `zigbeeservice`; `device.mk` has no `THREAD`/`KMOD_RADIO`. The settings
  page's radio features have nothing to drive (`radio_rcp = NULL`).
- **Storage/install.** UBI NAND, A/B `system_a`/`system_b`, squashfs system-as-root; `/system`
  is read-only and gets the overlay on `/data` from `prepare.sh`. No eMMC, no GPT, no ext4
  system image: laser's `laser-emmc` route does not apply.
- **Firmware identity.** Same `NS6575`/8349 build and incremental `0013323246980`
  (`extra_props.txt`), but no
  published brownie OTA file is known, so the firmware pin is incomplete.
- **Setup services/state.** `cmbd`, `otad`, `gadgetsd`, `adepd`, `time_update`,
  `oobed_on_press`, `oobed_on_no_nw` were not running at the sample; their init definitions
  exist, and `device.conf` keeps only the ones that need stopping if they do start (except
  `cmbd`, left out of `ALEXA_SERVICES`).
- **Prepare/rollback.** `prepare.sh` is cannoli's mechanism adapted to brownie's paths
  (`/data` = `ubi0_12`, squashfs `/system`), with a `brownie-initialized` marker. It has not
  run on the unit.

## Build attempt (2026-12-04, this checkout)

Commands run from `/home/zarq00/hassmic-brownie`:

1. `make DEVICE=brownie STUBS=1` — failed, no cross toolchain:

   ```text
   make: /home/zarq00/hassmic-brownie/toolchain/android-ndk-r21e/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi24-clang: No such file or directory
   make: *** [Makefile:409: build/brownie/mbedtls/aes.o] Error 127
   ```

   Exit 2. `toolchain/` is empty: the Android NDK r21e is not installed.

2. `DEVICE=brownie scripts/port-bundle.sh` — failed for the same reason:

   ```text
   new update signing key: secrets/update.key (keep it, back it up)
   no release build of this commit on GitHub, and no Android NDK to build with: devices/brownie/README.md
   make: /home/zarq00/hassmic-brownie/toolchain/android-ndk-r21e/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi24-clang: No such file or directory
   make: *** [Makefile:409: build/brownie/mbedtls/aes.o] Error 127
   ```

   Exit 2. The key pair the script generated (`secrets/update.key`, `secrets/update.pub`) was
   removed afterwards; it did not exist before this attempt.

3. `make build/hassmic-host DEVICE=brownie` — **succeeded** (exit 0): `board.c` compiles and
   links into `build/hassmic-host`. `make host DEVICE=brownie` builds the host binaries but
   then still requests the ARM object above and exits 2.

What is missing to build the device bundle:

- `toolchain/android-ndk-r21e` (the Makefile's default `NDK`), or a `PREBUILT=1` release of a
  commit that already contains brownie (none exists);
- `firmware/brownie/rootfs/system/lib` for a non-stub link (not needed with `STUBS=1`, but the
  NDK is still required);
- no `ninja`/`zig` here, but brownie needs neither: it has no Thread radio (`THREAD`/`KMOD_RADIO`
  unset), so `scripts/otbr-build.sh`/`gprcp-build.sh` are not on its path. `docker` is present
  but not used by this build.

Build command that will work once the NDK is in place: `make DEVICE=brownie` (or
`make DEVICE=brownie STUBS=1` without firmware), then `DEVICE=brownie scripts/port-bundle.sh`.

## Pending (nothing below may be treated as working)

1. **Firmware file and checksum** for brownie (`FIRMWARE_FILE`, `FIRMWARE_SHA256`): no record
   found. Needed for any offline builder and for `probe.sh` documentation.
2. **Cross build**: install NDK r21e at `toolchain/android-ndk-r21e` (and unpack the stock
   system when the firmware is available), then build the stub and firmware links.
3. **Install route**: no brownie OS builder, no unlock/root procedure. `INSTALL=cannoli-ubi` is
   the closest existing class only. `firebreak` has no brownie device; the research unit was
   rooted beforehand (`su`, `/init.firebreak.rc`), and that route is not documented here.
4. **First on-device run**: mixer/Pryon, capture/playback, wake word, buttons, mute latch,
   Bluetooth, calls, settings page, overlay/rollback — all untested.
5. **Light ring live**: with no `ledhven` and the brightness PWM held at duty 0 by
   ledcontroller, it is unknown whether colour writes are visible; `board.c` leaves
   `ring_led_power = NULL`. Test with `scripts/led-probe.sh` on a unit.
6. **LED permissions**: resolve the `led_hal.txt` vs `/init.ledcontroller.rc` discrepancy
   (`is31fl3246`/`aw21036` vs `lp5036`); confirm the colour files are ledcontroller's at boot.
7. **Volume curve**: `board_vol_dot2` stands in; the Dot 4's driver/enclosure differs from the
   Dot 2's and from laser's. Measure it (`volcurve.c`, `board_vol_brownie`) before shipping.
8. **Sendspin latency**: 0 → the 70 ms default stands in; measure on the unit.
9. **Speaker gain**: unset, as laser's: no `tinymix` on the unit and `/system/bin/mixer` aborts
   without arguments, so the TAS5805M controls were not listed.
10. **SCO/phone calls**: routes copied from `mixer_paths.xml` (`O00 I07`/`O01 I08`,
    `O13 I00`/`O14 I01`/`O11 I10`), channels assumed as laser's (play 1, capture 2). Not run;
    the MT7663 PCM link is the same family but unproven on this board.
11. **Privacy latch timing**: 50 ms toggle duration is in the device tree; whether a press
    needs an early notice from `gpio-privacy-button` is unmeasured (`privacy_button` left
    NULL).
12. **`prepare.sh`/rollback**: the overlay on squashfs and the two-boot rollback have not run
    on brownie.
13. **SELinux**: `sepolicy.rules` was written against the unit's `/sepolicy` (503414 bytes,
    every type checked in `sepolicy_types.txt`), but `tools/sepolicy-check.sh` has not been run
    against a brownie policy/firmware pair.
14. **Alexa service set**: `cmbd` was absent at the sample; confirm on a booted, registered
    unit whether it ever runs (then add it to `ALEXA_SERVICES`).
15. **`FIRMWARE_FILE` naming**: Amazon's file names are not derivable from the build id; do not
    copy laser's pattern (`laser_mt8512`) or cannoli's (no suffix) without a record.

## Risks

- **Flashing is one-way.** NAND/UBI A/B with no documented recovery and no brownie loader
  route: a wrong `system_b` or `boot_b` can leave the unit unbootable. Nothing here authorizes
  a flash.
- **The mixer is a different build.** The reverse-engineered `libmixerAPI.so` is identical, but
  the daemon's internals (ashmem ring, routes) may differ from laser's; the extra SELinux label
  only covers the known ring. Audio failures would show at the first run, not at build time.
- **LED differences.** 12 pixels, no supply switch, PWM brightness: a ring written live may be
  invisible or dim until the PWM interaction is understood. Stock's animations are 12-pixel,
  so the format itself is not in doubt.
- **Volume curve.** Using the Dot 2 curve on a different driver/enclosure can be far too loud
  or too quiet; treat the first boot at low volume.
- **No radio.** Thread/Zigbee settings must degrade to "no radio" cleanly; `radio_rcp = NULL`
  is the only guard, and it has not run on this model.
- **Root provenance.** The unit's root was obtained before this port and is not reproduced by
  anything in this repository; a second unit goes through Firebreak's preloader window by hand
  (MODELS.md lists brownie as manual install only), and that has not been done twice here.
- **Firmware drift.** The port is pinned to `NS6575`/8349; an Amazon update would move the
  device off it, and `probe.md5` is brownie's own, so laser's checksums cannot stand in.

## Evidence index (the files this page leans on)

`props.txt` identity/build; `extra_props.txt` build incremental, boot-completed property and
privacy toggle value; `bins.txt` and `stock_sysroot_md5.txt` stock md5s; `fs.txt` models,
earcons, LED resources; `storage.txt`, `storage_df.txt`, `mtd.txt`, `ubifs_labels.txt`
NAND/UBI/squashfs; `audio.txt`, `asound.txt`, `mixer_paths_head.txt`, `mixer2.txt`,
`mixer3.txt`, `afe_md5.txt` audio; `leds.txt`, `ledhal.txt`, `ledhven.txt`, `ledctl.txt`,
`ledres.txt`, `ledrc_libs.txt`, `led_hal.txt` LEDs; `input_caps.txt`, `misc1.txt`, `misc2.txt`
inputs/BT/Wi-Fi; `thermal.txt` sensors; `users.txt`, `users_dt.txt` users/groups/device tree;
`svcs.txt`, `services_defined.txt`, `init.txt` services and init imports; `sepol.txt`,
`sepolicy_types.txt` policy; `kconfig_key.txt`, `kconfig_ubifs.txt`, `modules.txt` kernel;
`net.txt` network/adb; `bt.txt` Bluetooth/no radio.
