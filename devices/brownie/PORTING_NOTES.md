# Porting notes: `brownie` (Echo Dot 4th gen, 2020)

Base: `laser` (Echo 4th gen, 2020), the same MediaTek MT8512, the same Fire OS `NS6575`/8349
build, the same kernel `4.9.77+` and the same ARM32 bionic userland. `cannoli` (Echo Dot 5,
NAND/UBI/squashfs) is the reference for storage and install class.

Everything below was read on one rooted research unit over adb on 2026-12-04; the commands and
their raw output are in `evidence/`, and the right-hand column names the file that shows each
difference. Since then `hassmic` has been built, flashed to that unit's `system_b` and run there:
"What the unit showed" is what was seen on it, "Still open" is what has not, and the values that
could not be justified from evidence are marked **PENDIENTE** rather than guessed.

## `device.conf`, value by value

| Key | `laser` | `brownie` | Evidence | Note |
|---|---|---|---|---|
| `MODEL_NAME` | `Echo 4th gen (2020)` | `Echo Dot 4th gen (2020)` | `devices/MODELS.md` | retail model B7W64E |
| `MODEL_NUMBER` | `L4S3RE` | `B7W64E` | `devices/MODELS.md` | the unit reports `ro.product.model=AEOBN`, an internal name |
| `PRODUCT` | `laser` | `brownie` | `props.txt` | `ro.product.device` |
| `FIRMWARE_ID` | `NS6575` | `NS6575` | `props.txt` | same build; fingerprint `brownie_mt8512_nand` |
| `FIRMWARE_FILE` | laser's `.bin` | `update-kindle-brownie_mt8512_nand-NS6575_user_8349_0013323246980.bin` | `extra_props.txt` + FTVDB | the record for build `0013323246980`, the incremental the unit reports (see "Firmware") |
| `FIRMWARE_SHA256` | laser's hash | `8e928cc7…d59f5` | — | hashed here from the downloaded file; md5 `799f78eebae48b3002cc92299861a88d` is FTVDB's, and it matched |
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
| `bt_mac` | `/proc/idme/bt_mac_addr` | same | `bt.txt` (the unit's MAC, redacted there) |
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
  `ring.c` therefore draws 12-pixel frames, and the live ring writes colour files of its own
  (`/system/etc/hassmic-led-table.json`, the reduced table): on the unit that is enough for the
  ring to follow Home Assistant's RGB `light` entity. Brightness is the PWM `pwmchip0/pwm6`
  (`led_hal.txt`, `ledhven.txt`), not a chip supply switch.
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
  (`extra_props.txt`), and the file is known now: see "Firmware" below. Its `system` is the
  squashfs this port's system partition holds, and the five `PROBE_FILES` md5s match the unit's.
- **Setup services/state.** `cmbd`, `otad`, `gadgetsd`, `adepd`, `time_update`,
  `oobed_on_press`, `oobed_on_no_nw` were not running at the sample; their init definitions
  exist, and `device.conf` keeps only the ones that need stopping if they do start (except
  `cmbd`, left out of `ALEXA_SERVICES`).
- **Prepare/rollback.** `prepare.sh` is cannoli's mechanism adapted to brownie's paths
  (`/data` = `ubi0_12`, squashfs `/system`), with a `brownie-initialized` marker. It has not
  run on the unit.

## Build (this checkout)

2026-12-04, no NDK yet — the first attempts and their exact errors are kept in the git history of
this file. What is there now:

- `toolchain/android-ndk-r21e`, `toolchain/arm-eabi-4.8` and `toolchain/linux-4.9.77` are in
  place, and `make DEVICE=brownie STUBS=1 all` builds:

  ```text
  build/brownie/hassmic            3235740 B
  build/brownie/hassmic_rcpi4m.ko   129656 B   vermagic=4.9.77+ SMP preempt mod_unload modversions ARMv7 p2v8
  ```

  The module's vermagic is the unit's own (`Linux version 4.9.77+ … #1 SMP PREEMPT`), which is
  what lets it load at all; `kconfig` turns `CC_STACKPROTECTOR_STRONG` off for it because
  arm-eabi-gcc 4.8 has no such option, and that is the only deviation.
- `firmware/brownie/rootfs/system/lib` is still absent, so the non-stub link
  (`make DEVICE=brownie`) cannot be tried here; `STUBS=1` is what was built and flashed.
- No `ninja`/`zig` needed: brownie has no Thread radio (`THREAD`/`KMOD_RADIO` unset), so
  `scripts/otbr-build.sh`/`gprcp-build.sh` are not on its path.

The image that went to the unit was assembled outside this repository (four UBI pieces, each
with its sha256 declared, `system_b` only); no `system.img` or partition is published or
reproducible from here, per `docs/07-publishing-policy.md`.

## Firmware

The pinned file is FTVDB's record for this build (uploaded 2026-10-27, md5
`799f78eebae48b3002cc92299861a88d`), downloaded from Amazon's CDN on 2026-12-05:
128681684 bytes, `update-kindle-brownie_mt8512_nand-NS6575_user_8349_0013323246980.bin`,
sha256 `8e928cc7f1897642e2031078fd2ddb02d32b4799f6eb88a58d539360dacd59f5`. An A/B OTA zip that
`unzip -l` calls "signed by SignApk", with `payload.bin` stored uncompressed inside:

```sh
python3 tools/payload_dump.py firmware/brownie/update-kindle-brownie_*.bin firmware/brownie/images
unsquashfs -d firmware/brownie/rootfs firmware/brownie/images/system.img
```

What came out: `system` (squashfs, zstd, 124944384 bytes — the system partition itself, and its
root is `/`: `sepolicy` and the `init*` scripts sit beside `system/`), `boot` (device tree blob,
11161600 bytes), `uboot`, `tee1`/`tee2`, `brhgptlk_0..3` and `reserve_0..2`, matching the UBI
volumes `evidence/mtd.txt` lists.

Two things it settles:

- **The unit is this build, unmodified.** `probe.sh` compares `PROBE_FILES` on the Echo with
  `probe.md5`, and the firmware's own `libmixerAPI.so`, `libpryon.so`, `libasp.so`, `bin/mixer`
  and `bin/PuffinApp` hash to exactly the five lines in that file. No hand-patched stock binary.
- **Whisper is not in the image.** `local/models/` holds `keyword/en-US/ALEXA` (the wake word,
  the `pryon.manifest` this port loads) and `AED`; there is no `pryon_whisper.manifest`
  anywhere in the firmware, so that model can only come from Amazon ("Download from Amazon",
  a registered account).

`tools/sepolicy-check.sh brownie` now runs against `firmware/brownie/rootfs/sepolicy` (470066 B;
the unit's 538576 B one is this plus the unlock's patch, as the script's header says) and
passes: the plugins' domain gets its 18 rules and nothing else, and only `su` enters it.

## What the unit showed (2026-12-05)

One brownie — serial `G091AA0810620CFJ`, IP `10.0.0.232`, Fire OS NS6575/8349 — rooted through
Firebreak's preloader window (CVE-2026-46728) and flashed `system_b` from a UBI image whose four
pieces were checked against pinned sha256 (image `173893a6…bd5c1`, written to `system_b` only).
It boots `hassmic` from `system_b` with SELinux enforcing and reports, in Home Assistant:

- the wake word (Pryon) and the microphones: the satellite answers voice commands;
- the speaker, and the light ring as an RGB `light` entity, driven through stock's
  `ledcontroller` and the reduced table `/system/etc/hassmic-led-table.json` (`ringlive.c`'s
  64 KiB is why it is reduced: the stock animations do not fit);
- the settings page on `:28931`, `media_player`, `select` for assistant/stop-words/wake word,
  and the `sensor` with the page's address;
- Bluetooth (`bluetooth: scanning (active)` and the passive scan in `boot.log`);
- Sendspin (`player role active (paired)`, one clock exchange at −5.1 ms round trip 23 ms);
- Wi-Fi motion: `hassmic_rcpi4m.ko` loaded by `boot.sh`'s loop (`kmod: hassmic_rcpi4m.ko
  loaded`), hook `nicRxProcessDataPacket+0x6c` in `wlan_mt76x3_sdio`, `/proc/hassmic_rcpi4m`
  readable with `HOOKED = 1`, and `binary_sensor.…_wi_fi_motion_experimental` in Home
  Assistant. Survives a reboot; `wifi_motion=on` in `state/config` is what makes main.sh load
  the module, and it exports `HASSMIC_WIFI_KMOD` before hassmic starts (without that export the
  daemon says "not available on this Wi-Fi driver" even with the module loaded — this cost us a
  reboot to notice, since a daemon started by hand from a shell does not have it).
- the signed OTA push path: `boot.sh` prefers `/data/local/hassmic/ota/`, `ota/tries` 1 → 0
  once the daemon stays up a minute;
- and Alexa is off the way `device.conf` says: `puffin`, `puffinmrmd`, `dacd`, `smarthomed`
  stopped, `cmbd` moot (its `service` block is commented out in `/init.mt851x_amazon.rc` and
  there is no `/system/bin/cmbd`), `assetmgrd` in `CLOUD_SERVICES` so `lockdown.sh` stops it
  too — the `start cmbd` in the `hassmic.alexa=1` trigger is a no-op on this model.

Two deviations from "the same as laser", both written down where they belong:

- **kconfig**: the unit's config enables `CC_STACKPROTECTOR_STRONG`, which the module toolchain
  (arm-eabi-gcc 4.8) cannot compile (`unrecognized command line option`). Off for the module;
  vermagic and the symbol CRCs do not change (the non-module build is unaffected).
- **factory copy**: *settled 2026-12-05*. `sysinstall factory` used to refuse with "The boot
  integration changed: flash a matching firmware image first": the flashed image's
  `/init.hassmic.rc` was the hand-patched one (adb over TCP 5555, `seed-conf.sh`) while the
  bundle's was the repository's. `bundle-v9` is the same image rebuilt with the repository's
  `hassmic.rc` (md5 `dd07bffd…`) and `prepare.sh`, flashed over `system_b`, and the promotion is
  accepted now: `sysinstall.sh factory /data/local/hassmic/ota/current` → `factory copy is
  2026.12.05.030908+411cf46`, also after a reboot. adb over TCP survives it because
  `lockdown.sh` reopens 5555 from `ADB_WIFI=1` in `/data/local/hassmic/hassmic.conf`.
  `devices/brownie/README.md` ("Updates") has the detail.

## Still open

1. **Guided setup**: there is no `devices/brownie/setup.sh`, so `scripts/setup.sh` cannot walk
   anybody through this model; installation is the README's manual route. `laser` and `cannoli`
   have none either — the three UBI/eMMC Dots are "works, by hand" in `devices/MODELS.md` — so
   this is the maintainer's call, not something brownie is missing alone.
2. **Rollback to slot A**: `misc_image("a")` + the preloader window is written down (after
   `bboe/firebreak#211`) but has not been run on this unit; `prepare.sh`'s overlay and the
   two-boot step-back have not run either.
3. **Volume curve**: `board_vol_dot2` still stands in. `volcurve.c`/`board_vol_brownie` want a
   second Echo with `mixcap` beside this one (`tools/vol-curve.py`); not done.
4. **Whisper**: no model on the unit (`no model, no whisper detection`). It comes from the
   settings page's "Download from Amazon", which needs the Echo registered to an Amazon account
   (code-pair login); not tried on brownie.
5. **Speaker gain** and **SCO/phone calls**: unmeasured, not run (the routes are copied from
   `mixer_paths.xml`; no `tinymix` on this build).
6. **Privacy latch timing** (50 ms toggle duration) and the **mute latch**: not measured.
7. **Plugins**: `PLUGINS=1` and `plugrun` are up with nothing installed; the key material we
   tried was unreadable, so that route is unproven on brownie.

## Risks

- **Flashing is one-way.** NAND/UBI A/B with no documented recovery: a wrong `system_b` or
  `boot_b` can leave the unit unbootable. What was done once — four UBI pieces with their
  sha256 pinned, written to `system_b` only, slot A untouched — worked, and the return to slot A
  is still untried, so a second unit is not a repeat of a proven procedure.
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
- **Firmware drift.** The port is pinned to `NS6575`/8349 by the file and sha256 in
  `device.conf`; an Amazon update moves the device off it, and `probe.md5` (brownie's own, from
  that firmware) will then say so instead of matching.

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
