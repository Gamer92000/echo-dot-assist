# Echo Show 15 2nd gen 2024 (`cypress`)

**Experimental port; manual install only (no guided setup yet).** Rooted and running on one Echo Show 15 2nd gen
(2026-12-30): `hassmic` adopted in Home Assistant and Kiosk Satellite showing a Home Assistant dashboard.
Model label **CP38RE** (`ro.product.model=AEOCY`, `ro.product.device=cypress`), Fire OS 7.0 / Android 9 (SDK 28),
32-bit ARM userland, Amlogic, kernel `5.4.125-ab15`, system as root, not A/B, dm-verity on `/system` and `/vendor`.

## Firmware

Pinned: `update-kindle-cypress-PS75751_user_7860_0037146768516.bin` (PS75751.7860N, build 0037146768516,
1,282,050,807 bytes), sha256
`ba8e34e54ec3d58cbb0fb162057982a94d6ed8b4fba591e80583ebde6c52aced`, kept in `firmware/cypress/`.
`probe.md5` covers `libpryon.so`, `libasp.so` (vendor), `libaspclient.so`, `libaudioflinger.so`,
`audio.primary.cypress.so`, `audio.primary.amlogic.so` and `libwakewordserver_jni.so`; all matched the running
7860 device.

## Root and SELinux (separate root repository)

Root is not from TWRP or a patched boot image; it comes from a U-Boot fastboot heap bug that writes the raw ext4
`/product` partition (which has no dm-verity). The root payload and flashing tools live in the companion repository
**`echo-show-15-cypress-root`** (`https://github.com/merzleckeier/echo-show-15-cypress-root`):

- `/product/etc/init/zlock.rc` loads `ghost_grant.ko` at `on fs`, keeps USB adb working, and starts
  `/product/etc/init/root_service.sh`.
- `ghost_grant.ko` (source `module/ghost_grant.c` there) finds `sel_netif_sid` with `kallsyms_lookup_name`, derives
  `selinux_state` (`+0x14f4044` on this image), clears `enforcing` at `+1` and calls
  `selinux_status_update_setenforce(..., 0)` so the kernel and the SELinux status page are permissive.
- `root_service.sh` waits for boot, installs the payload's `adbkey.pub` if present, closes Wi-Fi adb (USB stays) and
  executes `/data/local/tmp/ghost/rootcmd.sh` as uid 0 in the shell domain on every request (output in
  `root.log`).  adb shell itself is uid 2000.
- `/system` and `/vendor` are untouched (dm-verity).

Because init, servicemanager and property_service start before the module and cache their libselinux enforcing
state, a patched monolith policy is loaded at `early-boot` by `hassmic_policy` in `hassmic.rc`.  It is the stock
`/odm/etc/selinux/precompiled_sepolicy` with `sepolicy.rules` applied by Magisk v30.7 `magiskpolicy` (`shell` may set
all property types and find all service manager / hwservice manager services).  For PS75751.7860N the result is
588576 bytes, md5 `dfb6cba04319780b039eb143e1af3ac2` (stock policy md5 `c7f2f631a7929d9cfb2ca6216def8a27`).
The generated policy is **not** in this repository (it is derived from Amazon firmware); see Install below.

## Files here

| File | Used by | What |
|---|---|---|
| `device.mk` | `Makefile` | armv7 API 24, OpenSL ES audio backend (`audio_android.c`), Pryon wake word, light band (`ring_band.c`), screen UI (`screen.c`), stock libs `libpryon.so libopus.so libz.so` |
| `board.c` | `hassmic` | gpio-keys volume and camera shutter, `gpio-privacy` latch (state 1 = muted) and button, TCS3400 light sensor, card 0 tweeter/woofer amps (no single speaker-gain control), sounds from the stock APKs, `call_mic=1`, Bluetooth raw HCI not exposed (`bt_dev=NULL`) |
| `device.conf` | PC scripts and the Echo | identity pins, `INSTALL=product`, `ANDROID=1`, `DAEMON_USER=system`, `WIFICTL_USER=system`, disabled Amazon/Alexa/setup/OTA packages, `BT_SERVICE=vendor.bluetooth-1-0`, `WPA_SOCKETS=/data/vendor/wifi/wpa/sockets` |
| `hassmic.rc` | product init | `hassmic_policy` (early-boot policy load), `hassmic_fw` and `hassmic` (`/data/local/hassmic/boot.sh`) |
| `sepolicy.rules` | policy generation | rules added to the stock precompiled policy for the shell domain |
| `probe.md5`, `stubs/` | `scripts/probe.sh`, `make STUBS=1` | checksums of stock files and stub symbol lists (builds byte-identical to the firmware build) |
| `README.md` | people | this page |

`INSTALL=product` is not implemented by `scripts/install-system.sh` yet; everything below is done by hand over
adb and the root service.  No guided setup (`setup.sh`) and no uninstall script exist yet.

## Build

Requires Android NDK r21e (`toolchain/android-ndk-r21e`) and the firmware unpacked under `firmware/cypress/rootfs`
(`make DEVICE=cypress`; see the repository's `DEVELOPMENT.md`; if the checkout path contains a space, use the
generic build-path workaround from `scripts/lib/build.sh` / a checkout path without spaces).  The build links
against the stock libraries; `make DEVICE=cypress STUBS=1` builds the same binaries from `stubs/` byte-identically.

If the firmware's `rootfs` has only `system/` (as unpacked by `scripts/setup.sh`), that is enough for the build.

## Install (manual, experienced users)

Tested on one PS75751.7860N unit with the root hook from `echo-show-15-cypress-root` in place.  Keep a copy of the
stock `product.img`; `/system`/`/vendor` are not touched.

1. **Root the Echo** with the companion repository and confirm the root channel:
   ```sh
   adb shell 'cat /data/local/tmp/ghost/root.log | tail -n 5'
   # push any script to /data/local/tmp/ghost/rootcmd.sh (chmod 755) and read root.log; `getenforce` says Permissive
   ```
2. **Build the binaries** on the PC (from the repository root):
   ```sh
   make DEVICE=cypress
   ```
   `build/cypress/` gets `hassmic`, `runas`, `plugrun`, `otatool`, `libhmui.so`, `pryon_test`, `aed_test`,
   `slplay`, `whisper_test` (as built).
3. **Generate the patched policy** from the stock one:
   - Stock policy: `/odm/etc/selinux/precompiled_sepolicy` on the Echo, or extract it from the firmware's
     `odm.img` (`debugfs -R 'dump /etc/selinux/precompiled_sepolicy stock_policy' firmware/cypress/images/odm.img`).
   - `magiskpolicy32` is Magisk v30.7's 32-bit ARM `libmagiskpolicy.so` (sha256
     `e5fafc1fa9486950ce9ba476f5723754d260014515ced72b4560238e6c560f3a`), available on the PC as
     `firmware/cypress/magiskpolicy32` or fetched by `scripts/lib/setup.sh`.
   - On the Echo (as the shell user; run in `/data/local/tmp`):
     ```sh
     adb push firmware/cypress/magiskpolicy32 /data/local/tmp/mp32
     adb push stock_policy /data/local/tmp/stock.pol
     adb push devices/cypress/sepolicy.rules /data/local/tmp/cypress.rules
     adb shell 'cd /data/local/tmp && chmod 755 mp32 && ./mp32 --load stock.pol --apply cypress.rules --save sepolicy.hassmic'
     # must be 588576 bytes; md5 dfb6cba04319780b039eb143e1af3ac2 for the pinned stock policy
     ```
4. **Stage the runtime** in a folder on the PC (this becomes `/data/local/hassmic`):
   ```sh
   STAGE=/tmp/cypress-stage; rm -rf "$STAGE"; mkdir -p "$STAGE/wakealign"
   cp build/cypress/hassmic build/cypress/runas build/cypress/plugrun build/cypress/otatool \
      build/cypress/libhmui.so build/cypress/pryon_test build/cypress/aed_test build/cypress/slplay \
      build/cypress/whisper_test "$STAGE/"
   cp scripts/system/main.sh scripts/system/boot.sh scripts/system/sysinstall.sh \
      scripts/device/*.sh scripts/device/*.dex scripts/device/hassmic-home.apk \
      devices/cypress/device.conf devices/cypress/hassmic.rc "$STAGE/"
   cp wakealign/*.wa wakealign/*.was "$STAGE/wakealign/"
   cp secrets/update.pub keys/release.pub "$STAGE/"     # update.pub: from setup, or `python3 scripts/otatool.py keygen secrets/update.key secrets/update.pub`
   python3 scripts/notice.py cypress "$(. keys/release.conf; echo "$UPDATE_REPO")" > "$STAGE/NOTICE"
   cp /data/local/tmp/sepolicy.hassmic "$STAGE/sepolicy.hassmic"   # from step 3 (adb pull it first)
   ```
   (`scripts/system/boot.sh` derives its own folder from `$0`, so the same file works from `/data/local/hassmic`.)
5. **Install over the root channel** (as root, after `adb push "$STAGE" /data/local/tmp/cypress-stage`):
   ```sh
   #!/system/bin/sh
   set -e
   mount -o remount,rw /product
   rm -rf /data/local/hassmic.new
   cp -a /data/local/tmp/cypress-stage /data/local/hassmic.new
   # keep existing state (Home Assistant adoption etc.) when reinstalling
   [ -d /data/local/hassmic/state ] && mv /data/local/hassmic/state /data/local/hassmic.new/state
   rm -rf /data/local/hassmic
   mv /data/local/hassmic.new /data/local/hassmic
   chown -R root:root /data/local/hassmic
   find /data/local/hassmic -type f -name '*.sh' -exec chmod 755 {} +
   chmod 755 /data/local/hassmic/hassmic /data/local/hassmic/runas /data/local/hassmic/plugrun \
             /data/local/hassmic/otatool /data/local/hassmic/pryon_test /data/local/hassmic/aed_test \
             /data/local/hassmic/slplay /data/local/hassmic/whisper_test
   chmod 644 /data/local/hassmic/*.dex /data/local/hassmic/libhmui.so /data/local/hassmic/*.apk \
             /data/local/hassmic/NOTICE /data/local/hassmic/device.conf /data/local/hassmic/hassmic.rc
   mkdir -p /data/local/hassmic/state
   chown system:system /data/local/hassmic/state; chmod 700 /data/local/hassmic/state
   cp /data/local/hassmic/hassmic.rc /product/etc/init/hassmic.rc
   cp /data/local/hassmic/sepolicy.hassmic /product/etc/init/sepolicy.hassmic
   chown 0:0 /product/etc/init/hassmic.rc /product/etc/init/sepolicy.hassmic
   chmod 644 /product/etc/init/hassmic.rc /product/etc/init/sepolicy.hassmic
   chcon u:object_r:system_file:s0 /product/etc/init/hassmic.rc /product/etc/init/sepolicy.hassmic
   printf 'ARGS=""\n' > /data/local/hassmic/hassmic.conf
   sync
   ```
   Run that script by pushing it to `/data/local/tmp/ghost/rootcmd.sh` (`chmod 755`) and check
   `/data/local/tmp/ghost/root.log` for `rc=0`.  Then install the home screen and Kiosk Satellite:
   ```sh
   adb install -r -g scripts/device/hassmic-home.apk
   adb shell cmd package set-home-activity --user 0 org.hassmic.home/android.app.Activity
   scripts/kiosk-install.sh        # Kiosk Satellite + Simple Keyboard; configure at http://<echo-ip>:2324
   ```
   On the first boot after install `hassmic_fw` runs `lockdown.sh` (firewall, closes Wi-Fi adb again) and `hassmic`
   starts `main.sh`; Home Assistant adoption and the self test run as on the other models.  Disable Amazon's native
   Settings app too (`pm disable-user --user 0 com.amazon.settings.windfall`) so cancelling its login prompt cannot
   turn the saved Wi-Fi network off.
6. **Reboot** with `adb reboot` (patched policy loads at `early-boot`; `hassmic_policy` must find
   `/product/etc/init/sepolicy.hassmic`).

## What works on the device (2026-12-30)

- Kernel `5.4.125-ab15`, `/product` remountable rw from root; SELinux permissive; OTA packages disabled.
- `hassmic` starts in the shell domain at boot, OpenSL ES capture opens (VOICE_RECOGNITION, 16 kHz mono),
  Pryon model loads (`alexa`, active), screen UI starts (1920x1054 area between 16 px grip and 10 px band).
- `alexa-off.sh` disables 57 Amazon/Alexa/UI packages, including setup wizard and Amazon launcher; 57 packages
  confirmed disabled (`pm list packages -d`).  Amazon WebView (`com.amazon.webview.chromium`) stays enabled.
- Kiosk Satellite installed, configured with the user's Home Assistant and resumed on the screen: the HA dashboard
  is displayed; hassmic is adopted in Home Assistant (`state/adopted`, encryption key set, clock/time zone from HA);
  hassmic self test passes.  Ports 26053/28931/28928/28929 are open.
- USB adb is back and stable (`adbd` runs USB-only, `service.adb.tcp.port=0`, `sys.usb.config=adb`); the root
  payload's `zlock.rc` restores the known-good adb bring-up and `main.sh`/`root_service.sh` close the Wi-Fi adb port.
- Wi-Fi: Android's framework owns the networks; `wifictl.dex` as `WIFICTL_USER=system` (`wifictl.dex`, `wifi.sh`)
  works.  The native Amazon Settings app (`com.amazon.settings.windfall`) disconnected the saved network when its
  login prompt was cancelled; it is disabled in `device.conf` (`ALEXA_PACKAGES`).

## Open / not yet verified

- **Voice round-trip** (wake word → Assist → TTS) was not yet tested on the Echo; hassmic is adopted, its self
  test, wake engine load and OpenSL ES capture passed.  Microphone privacy latch: `/sys/devices/platform/gpio-privacy/state`
  reports 1 when muted; press the mic mute button to unmute before testing.
- **Bluetooth**: `btmtk_sdio_79x1.ko` exposes `hci0` through the kernel BT stack and only `/dev/stpbtfwlog`, not a
  raw HCI character device; `board.bt_dev` is `NULL` and `BT_SERVICE=vendor.bluetooth-1-0` is stopped.  No BT proxy/
  pairing yet.
- **Speaker gain**: card 0 has separate `Tweeter Master Volume` and `Woofer Master Volume` controls (both 110 at
  boot), no combined control; left unset to avoid unbalancing the amplifiers.
- **Tuning values not measured**: `volume_curve` uses `board_vol_dot2`; `cold_lead_ms` 350 ms default;
  `sl_perf_none` / `music_ts_trusted` / `music_latency_ms` unset; `call_mic=1` inherited from the same ASP/OpenSL
  HAL family as athena (not exercised on a call).
- **Earcons**: wake/privacy/volume/Bluetooth sounds map to stock APK entries; comms and alarm APK resource names are
  shrunk in this build and not mapped yet.
- **Installer**: no `setup.sh`, no `scripts/install-system.sh` support for `INSTALL=product`, no guided install or
  uninstall; push/online updates and factory promotion are untested on the product layout.
