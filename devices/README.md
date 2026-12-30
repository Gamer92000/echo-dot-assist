# Echo models

The daemon, the protocols, the boot logic and the firewall are the same on every Echo. What differs between models is
kept here, one directory per model, named after Amazon's codename (the first part of `ro.product.device`). The build and
every script pick the model's directory by `DEVICE`. The scripts that use adb ask the connected Echo which model it is
and refuse a mismatch. Every Echo on Fire OS or Vega OS, with or without a directory here: [`MODELS.md`](MODELS.md).

| Model | Codename | `ro.product.device` | Status |
|---|---|---|---|
| Echo Dot 3rd gen (2018), D9N29T | [`donut`](donut/README.md) | `donut_puffin` | supported, firmware 6574.1 (NS65741) only |
| Echo Dot 2nd gen (2016), RS03QR | [`biscuit`](biscuit/README.md) | `biscuit_puffin` (OTA metadata) | tested on a real Echo Dot 2; guided setup; some on-device values still marked "verify" |
| Echo 2nd gen (2017) | [`radar`](radar/README.md) | `radar_puffin` (OTA metadata) | in preparation: builds, Pryon verified under qemu against its own ALEXA model; unlock files staged; on-device values to check |
| Echo Dot 3rd gen refresh (2019–2020), C78MP8 | `crumpet` | `crumpet`? (OTA metadata; fastboot says `CRUMPET`) | not started: `kamakiri-donut` does not apply |
| Echo Dot 3rd gen with clock, 36EBT3 | `doebrite` | ? | not started; thought to be `crumpet` hardware plus the clock display |
| Echo Show 5 1st gen (2019), H23K37 | [`checkers`](checkers/README.md) | `checkers` | builds; worked out from the firmware (same 6574.1 as donut, full Android, no mixer: OpenSL ES backend); unlock public (amonet-checkers, TWRP); install (`INSTALL=boot`) and guided setup tried on one Echo Show; the ring as a band along the bottom of the screen (`ring_band.c`) |
| Echo Show 8 1st gen (2019), C7H6N3 | [`crown`](crown/README.md) | `crown` | builds; the same platform as checkers (MT8163, Fire OS 6.5.7.0 NS6570); unlock public (amonet-crown); installed (`INSTALL=boot`) and running on one Echo Show 8: voice, buttons, mute latch, the band, Bluetooth, Wi-Fi motion; Amazon downloads work (DHA version 2); guided setup tried on one Echo Show 8 |
| Echo Show 5 2nd gen (2021), C76N8S | [`cronos`](cronos/README.md) | `cronos` | builds; checkers' platform and Fire OS build (6574.1, NS65741/8149), with athena's mute button driver (gpio-privacy) and one of three speaker amplifiers by board revision (`speaker_gain_alt`); unlock public (amonet-cronos); install as checkers (`INSTALL=boot`) and the guided setup run on one Echo: voice, buttons, mute latch, the band, light sensor; the first has a MAX98396 |
| Echo Show 8 2nd gen (2021), A8H3N2 | [`athena`](athena/README.md) | `athena` | builds; Android 9, MT8183, kernel 4.4.146, Treble; unlock public (saiyaku-athena, serial); root as that zip leaves it (system and vendor patched in place), installed from the running OS (`INSTALL=running`, policy in `/vendor`) and running on one Echo Show 8 2nd gen: voice, buttons, mute latch, the band, Bluetooth, Wi-Fi switch, light sensor, speaker gain, Wi-Fi motion; Amazon downloads work (DHA version 2 through `fireosdhaservice`) |
| Echo Show 15 2nd gen (2024), CP38RE | [`cypress`](cypress/README.md) | `cypress` | builds (firmware and stub builds byte-identical); manual install only (`INSTALL=product`, no guided setup/installer yet): rooted through a U-Boot fastboot bug and the raw `/product` partition (root hook in the companion `echo-show-15-cypress-root` repository), SELinux permissive by `ghost_grant.ko` + patched stock policy; running `hassmic` (adopted in Home Assistant, self test, OpenSL ES capture, Pryon wake word, screen UI) and Kiosk Satellite on one Echo Show 15 2nd gen; voice round-trip not yet tried; Bluetooth and speaker gain open |
| Echo 4th gen (2020), L4S3RE | [`laser`](laser/README.md) | `laser` | works, with a guided setup: builds (firmware and stub builds byte-identical); installed on one unit on 2026-11-26 by the route gamer-firebreak had before, from an image with this port baked in, and running (mixer + Pryon, microphones, speaker, Bluetooth; its first boot takes 4.5 minutes while the ring's set installs through the overlay); set up from a phone (Improv), adopted by Home Assistant, the voice pipeline, every button, Amazon downloads (login and every model), push updates, the light ring live, the volume curve measured (`board_vol_laser`); Wi-Fi motion; Thread border router and Zigbee on its radio ([docs/re-thread.md](../docs/re-thread.md)); built from the firmware, not tried: phone calls; not done: the rollback. On 2026-12-17 that unit was rooted again by gamer-firebreak's route as it is now, with TWRP in slot B's boot image and the rooted image made on the PC, plain rooted stock in slot A, and then with this port's layer in it (`INSTALL=laser-emmc`, `LAYER=1`, `firebreak unlock --device laser --overlay`); the unit went on running the port's old copies from its data until they were moved aside, and after a restart the layer's copy ran: the ring's set in 6 s, hassmic up at 47 s, Home Assistant reached at 63 s, in its own domain under enforcing, the settings page answering; the guided setup (`scripts/setup.sh laser`) put it on two more Echo 4s on 2026-12-29, the second without help, and voice, sound and the buttons work from the layer |
| Echo Dot 4th gen (2020), B7W64E | [`brownie`](brownie/README.md) | `brownie` | builds (firmware and stub builds byte-identical, Wi-Fi motion's module against the kernel's CRCs); worked out from the firmware (NS6575/8349): the Echo 4's platform (MT8512, kernel 4.9.77+) with the Echo Dot 5's NAND, UBI and boot chain, installed as the Dot 5 (`INSTALL=cannoli-ubi`, gamer-firebreak and the layer); the light ring on one of three LED drivers; the port put on one Echo Dot 4 by `firebreak unlock --device brownie --overlay`, from TWRP first and then from stock in one run after `firebreak stock`, and running there: overlay on /system, hassmic in its own domain under enforcing, mixer and ring set up, settings page answering; set up from a phone, taken on by Home Assistant, paired with Music Assistant; guided setup, which put it on two more; the basic functions tried and working, voice included |
| Echo Input (2018), C1125P | [`cupcake`](cupcake/README.md) | `cupcake` | builds; worked out from the firmware (NS6575/8338), installed and running on one Echo Input: donut's platform (MT8516, A/B, kamakiri and TWRP, `INSTALL=twrp-ab`, donut's boot-root) with the Shows' software (`ANDROID=1`: OpenSL ES, WifiService, apps off the partition); one LED (`board.c` `ring_leds`), no speaker; guided setup marked untested |
| Echo Dot 5th gen with clock (2022), C4E8S3 | [`cheesecake`](cheesecake/README.md) | `cheesecake` | builds; cannoli's hardware, firmware and install (`INSTALL=cannoli-ubi`, gamer-firebreak and the layer) with the LED time display: 107 dots on three LED driver chips (one of three kinds; tried on the AW21036 only), mapped dot by dot and drawn by the daemon (`display.c`) -- the time, a running timer's countdown, a ringing timer's blink and the `clock_show` action, each a Home Assistant entity or action; running on a clock Dot: voice, Home Assistant, push updates, the settings page, adb over Wi-Fi; the volume curve still cannoli's placeholder; a guided setup, not yet run on a Dot |

## What a model directory holds

| File | Used by | What |
|---|---|---|
| `device.mk` | `Makefile` | compiler target (NDK API level), audio and wake word backends, stock libraries to link against; optionally the Wi-Fi motion kernel module (`KMOD`) and its kernel (`KVER`, `KARCH`, `KCROSS`, `KCONFIG`: the kernel's own config (IKCONFIG of `boot.img`) in the model's directory, or `KFRAG`: a fragment where the kernel has none, `KCFLAGS`, `KMOD_INIT` (`tools/kmod-init.py`), `Module.symvers` beside it where the kernel has modversions (`tools/kcrc.py`); and what `make kernel-tools` downloads for it: `KSRC_URL`, `KSRC_SHA256`, `KCC_URL`, `KCC_DIGEST`, unless the Makefile's 3.18 defaults fit) |
| `board.c` | `hassmic` (linked in) | `struct board` from `src/hassmic/board.h`: identity towards Home Assistant, the codename (names the model's bundle in a release), input devices, mute latch, Bluetooth device node and address, stock wake word and earcon paths, thermal zone, light sensor, LED volume steps, the speaker's volume curve (`volume_curve`, required: below), the ALSA control a "Speaker gain" may raise, its stock value and steps per dB (or per `speaker_gain_db` dB where a step is not a whole dB) (`audio_device.xml` or `mixer_paths.xml` of the firmware, or the kernel's control tables where the firmware leaves it alone) |
| `device.conf` | PC scripts (`scripts/lib/device.sh`) and, shipped next to them, the scripts on the Echo | product and firmware id, firmware file and checksum, files to compare in `probe.sh`, install method, the daemon's user and groups, names of the stock services to stop; `KMOD`/`KMOD_ARGS` for `main.sh` to load the Wi-Fi motion module; Android models (`ANDROID=1`: Android's framework runs, so the scripts ship and use `wifictl.dex`; independent of `INSTALL`; `ringbar.dex` goes with `SCREEN_BAND`): `ALEXA_PACKAGES`/`SETUP_PACKAGES` (`pm disable`, `package/class` for one component) and `STOCK_APPS_OUT` (folders under `/system` that `sysinstall.sh` takes off the partition) |
| `stubs/*.syms` | `make STUBS=1` (CI) | per stock library in `LIBS`, the symbols our binaries need of it, written by `tools/mkstubs.sh` from the firmware: stand-ins to link against without it |
| `hassmic.rc` | `install-system.sh` → `/system/etc/init/` | init services, and the trigger that starts the satellite once the audio stack is up |
| `sepolicy.rules` | `install-system.sh` | allow rules added to the stock policy so init can start the scripts; hassmic's own domain (`scripts/system/sepolicy-hassmic.rules`, `sepolicy-mirror.sh`) is added after them on every model |
| `README.md` | people | what is known about the model, and its install instructions (requirements, downloads, unlock, root, install) |
| `setup.sh` | `scripts/setup.sh` | the same install steps for the guided setup: `STEPS` (id and title per line) and one `step_<id>` function each, built from the helpers in `scripts/lib/setup.sh` (the Echos gamer-firebreak roots, cannoli, cheesecake, brownie and laser, share their steps in `scripts/lib/firebreak.sh`); `ROOTED_SKIP`: the steps an Echo rooted already has behind it (`rooted_already` in the steps); the unlock tool never runs from it, nor is it unpacked or its steps retold (its author, R0rt1z2, asks that it is only run by hand as his XDA thread says): `step_unlock` takes an Echo on adb as unlocked (`twrp_or_unlocked`: TWRP, or Fire OS restarted into TWRP), else names the model's thread with `unlock_thread` (`XDA`), waits for Enter and checks again; boot-root, R0rt1z2's too, the same way: `step_root` waits in TWRP with `root_thread` and checks for root adb; on Windows (`WINDOWS`, Git Bash) `step_unlock` calls `unlock_elsewhere` instead, which names the model's `WIN_UNLOCK` (another way to unlock from Windows) if it sets one; a model that can be brought from stock to adb on Windows sets `UNLOCK_WINDOWS=1` and handles `WINDOWS` in its steps itself (none since firebreak left biscuit's, 2026-11-09) |

A model without `setup.sh` is listed by the guided setup as not supported yet; a model without `device.mk` does not
build.

What each model needs on the PC is also split by codename. These directories are git-ignored:

- `firmware/<codename>/`: everything downloaded or derived for the model: the stock firmware image, the unlock and
  root tools, the unpacked firmware, disassembly (`re/`). The build links against `firmware/<codename>/rootfs/system/lib`, and
  `tools/qrun.sh` runs binaries under qemu against it.
- `build/<codename>/`: the device binaries, bundles and patched policy.

The PC builds for the protocol tests (`build/hassmic-host`, `build/otatool-host`) stay in `build/`. A new model also
needs `probe.md5` (the checksums of its `PROBE_FILES` in the pinned firmware, see `scripts/probe.sh`). `hassmic-host`
carries the `board.c` identity of `DEVICE`.

```sh
make DEVICE=donut                 # the default
DEVICE=donut tools/qrun.sh build/donut/pryon_test testdata/alexa_espeak.raw
DEVICE=donut scripts/ota-push.sh  # no adb here: the model comes from DEVICE
```

The Echo checks it too. A push update whose `device.conf` names another product than the Echo's `ro.product.device` is
refused. That check is in `main.sh`, so an Echo applies it from its first update that ships this version of `main.sh`.

## Porting to another model

Rough order. Each step is safe to stop at.

1. **Unlock and root.** This is the hard part, and it is different for almost every model (bootrom exploit, TWRP or
   none, A/B slots or not, how the SELinux policy can be patched). Write down what worked in the new model's
   `README.md`, except the unlock's own steps: link its XDA thread for those, and have `step_unlock` use
   `unlock_thread` (the tools are R0rt1z2's, and he asks that they are only run by hand as his thread says). Pin the
   firmware version before the Echo ever reaches Amazon: an update can close the hole.
   Amazon's help pages list only version numbers now; FTVDB has a record page for most builds (not always the
   newest: radar's), with Amazon's download (`https://ftvdb.com/echo/firmware/com.amazon.<codename>.android.os/`).
   Link that record page, not the download itself, and put the size and sha256 in the README.
2. **Firmware on the PC.** Unpack it into `firmware/<codename>/rootfs` (`tools/payload_dump.py` handles A/B
   `payload.bin`). `tools/` has the disassembly helpers; `docs/re-platform.md` and `docs/re-pryon.md` show what to
   look for, as found on `donut`.
3. **Start the directory from `donut`**: `cp -r devices/donut devices/<codename>`. Then check every value against the
   new firmware and the running Echo, one at a time:
   - `device.conf`: `PRODUCT` and `FIRMWARE_ID` from `getprop ro.product.device` and `ro.build.display.id`. Stock
     service names from the init rc files (`/init.*.rc`, `/system/etc/init/`). The user and groups of the stock Alexa
     client (AIPC refuses uid 0).
   - `board.c`: `getevent -il` shows the keypad and the mute latch. Also look for the latch's state file (`find /sys -name "*privacy*"`:
     `/sys/devices/platform/gpio-privacy/state` on donut, `…keypad/amz_privacy/state` on radar; counting presses of a mute
     key is a last resort, it goes wrong when the latch moves while hassmic is not running),
     `/sys/class/thermal/thermal_zone*/type` and the Bluetooth device node and its owner. Check the wake word manifest
     and the earcons in the firmware. `light_sensor`: the lux files in `strings` of
     `/system/lib/libacehal_ambientLightSensor.so`, in its order, and `cat` the one that exists on the Echo.
     `volume_curve`: see [Volume curve](#volume-curve); until it is measured, `board_vol_dot2` with the comment the
     other models have.  `cold_lead_ms` (Android models): `tools/cold-lead.py` with a microphone on the PC beside the
     Echo measures what a sound loses when the output was closed; -1 where nothing, unset (350 ms) until measured.
     `sl_perf_none` (Android models): 1 only where OpenSL ES's default fast track fails on the model (athena: a 633 ms
     wait in every player's start); the path changes the music's timing, so measure `music_latency_ms` after it.
     `music_ts_trusted` (Android models): 1 once the model's AudioTrack timestamp is known to be good, or once
     `music_latency_ms` was measured with it; 0 (unset) refuses a timestamp that jumps or drifts for the rest of the
     stream (`src/hassmic/tsguard.h`), 1 only logs it.
     `music_latency_ms`: Sendspin's output latency, measured with the latency station (docs/sendspin-latency.md: a Pi, an
     I2S microphone, the page `tools/latency-station/webapp.py`); on a mixer model counted from the mixer's own count,
     which every mixer model's music follows: the page's suggestion (what the Echo counts + how late it played) is the
     value.  Unset: 70 ms stands in, and the model plays a fixed amount off until measured (an entry in `PLAN.md`).
     `call_mic`: 1 where the model has Amazon's call path, which every call then sends (no setting).  Mixer models:
     micHfp, measured as PLAN.md "Calls with Amazon's call microphone" has it (read beside micRaw while speech plays on a
     Voip stream, the echo well under micRaw's), or from the firmware where stock's own calls record it (radar);
     Android models: the HAL's "Voice" pipeline as stock's calls reach it (audio_android.c, docs/re-checkers.md
     "Calls": the assistant's on HOTWORD, a VOICE_COMMUNICATION recorder beside it) where getAspPipelineType maps 7 to
     it.  Unset, calls send micAsr.
   - `device.mk`: API level from `ro.build.version.sdk`. If the model has Amazon's `mixer` (`libmixerAPI.so`) and
     `libpryon.so`, the existing backends should work once `probe.sh`, `mixcap` and `pryon_test` agree. If not, write a
     new `audio_*.c` or `wake_*.c` behind `audio.h` / `wake.h` and name it here.
   - `hassmic.rc`: the property trigger that starts the stock Alexa client on this model.
   - `sepolicy.rules`: depends on how root was obtained.
   - `INSTALL` in `device.conf`: `twrp-ab` is `scripts/install-system.sh`; `boot` (policy in `boot.img`'s ramdisk, no
     A/B: checkers) is `scripts/install-boot.sh`, which install-system.sh hands over to; `running` (athena: rooted
     from the running OS by patching system and vendor in place, the policy in `/vendor/etc/selinux`, named by
     `SEPOLICY_FILE`) is install-system.sh's in-OS path alone, no TWRP. `product` (cypress: rooted through the raw
     `/product` partition, runtime in `/data/local/hassmic`, manually installed by its README; not implemented by
     `install-system.sh` yet). A model that installs another way gets its own method there, or its own script.
   - `ANDROID=1` in `device.conf` where Android's framework runs (Alexa as apps, WifiService): the Echo Shows, and
     cupcake, which installs as donut (`twrp-ab`) all the same.
4. **Try it without installing**: `scripts/probe.sh`, `scripts/deploy.sh`, `adb shell sh /data/local/hassmic/run.sh`.
   Both pick the model from the Echo on adb.
5. **Install**, and write the steps down twice: by hand in the model's `README.md` (Install section), and as
   `setup.sh` for the guided setup. Keep them in the same order; `devices/donut/` shows how. Commands go through
   `task` (spinner, output into the log), waits through `waitfor`/`wait_adb`; what only the user can do (soldering,
   button presses) is a short `todo` or `tell`, never a paragraph. A step first checks whether its result is there
   already. Mark a model not tried on a real Echo with `UNTESTED=1`. End with
   `install` (`install_satellite`); models come later from the settings page. Try it with `scripts/setup.sh <codename> --dry-run`.
6. `tools/mkstubs.sh <codename>` for the stub lists, and the codename in the build matrix of
   `.github/workflows/build.yml`: CI builds and publishes the model's bundle from then on.
7. **Measure the volume curve** and put it into `board.c` (below). A model is not finished while the Echo Dot 2's
   stands in for it.
8. Add the model to the table above, to `MODELS.md`, to the root `README.md` and to `CHANGELOG.md`.

### Volume curve

**Every model must have its own volume curve**, measured on that model: `volume_curve` in `board.c`, dB under volume
100 at volumes 0..100. Each Echo turns the volume up in its own way (Android's media curve on the Shows, the mixer plus
libasp's boost above 80 on the Dots), and hassmic depends on knowing how: even volume steps put the Echo's own volume on
the curve's points and take the rest off in its own audio, and separate volumes turn each kind down by it. A wrong
curve makes the steps uneven and the kinds disagree with each other.

The field is never NULL. Until the curve is measured, a model points it at `board_vol_dot2` (the Echo Dot 2's, in
`src/hassmic/volcurve.c`) under the comment `volume curve not measured on this model yet: the Echo Dot 2's stands
in`. `make unit-volcurve` checks every model's curve and prints a `todo` line for each one where the Dot 2's still
stands in. The stand-in is there so a model can be merged before anyone has measured it, not to leave it that way:
a new model comes with its own curve where it can, and otherwise with an entry in `PLAN.md` saying it is missing.

How to measure:

- Android Echos (the Shows; the Echo Input through a speaker on its line out): `tools/vol-curve.py`. It steps the music stream's index under a steady
  multi-tone and listens with a Dot's micRaw beside it. Checkers' curve in its `board.c` was made this way.
- Echos with Amazon's mixer (the Dots, the Echo 2): a -30 dBFS tone through `mixplay`, recorded in micRaw with
  `mixcap` at each volume, hassmic stopped (`docs/re-platform.md`, the Echo Dot 2's). libasp's own volume adds to the
  top end, so measure through the speaker, not the mixer alone. The Echo Dot 4's was measured this way too, with its
  own `micRaw` through `mixcap` (the stock wake sound on the Earcon stream): no second Echo needed where the Echo's
  microphones hear its speaker.

Put a point at 0 and at 100, each `at` above the last and never quieter than the one before (the unit test checks
this). A point every 5 or 10 is enough. Write down in the comment above it when, how and on what it was measured.

Shared code stays free of `#ifdef DEVICE_...`. When a model needs more than a different value, add a field to
`struct board`, a variable to `device.conf`, or a backend, and give `donut` its current behaviour there.
