# Echo Dot 5th gen with clock, 2022 (`cheesecake`)

**A note on where this model stands.** The port runs on one clock Dot (installed 2026-12-07): voice,
Home Assistant, the settings page, push updates and adb over Wi-Fi all work there, and the LED time
display is mapped dot by dot and drawn by the daemon (below). Two more owners report it running on
theirs. It installs as the Echo Dot 5 does, with gamer-firebreak and this port's layer
([Install](#install)). There is no guided setup.

## Install

This is the [Echo Dot 5's install](../cannoli/README.md#install) with this model's names. Read that page first,
[Read this first](../cannoli/README.md#read-this-first) included: the tools, the warnings and each step are there.
The USB pads are where the Dot 5 has them (GND the centre pad, D− straight below it, D+ left of D−). Pad 6, right
of the centre, carries 12 V: tape over it before you solder. gamer-firebreak's
[Cheesecake guide][firebreak-guide] says what it does to this Echo, and what has run on one so far.

1. Set up [gamer-firebreak](../cannoli/README.md#gamer-firebreak) as there, with `contrib/73-cheesecake.rules` in place of
   `contrib/73-cannoli.rules`.
2. Download this port's layer, `hassmic-cheesecake-overlay.zip`, from the newest release on the [releases page][releases]
   that has one. Take this one, not the Dot 5's: gamer-firebreak cannot tell them apart.
3. [Wire USB and connect the Dot](../cannoli/README.md#1-open-the-dot-and-wire-usb), then run this in the gamer-firebreak
   checkout and follow what it asks:

```sh
uv run firebreak unlock --device cheesecake --overlay ~/Downloads/hassmic-cheesecake-overlay.zip
```

The layer names Fire OS build 8888, from `FIRMWARE_FILE` in [`device.conf`](device.conf), so gamer-firebreak puts that build
on the Echo before it bakes the layer in. A released layer has not been installed on a clock Dot yet: the units
that run the port got it from bundles their owners built.

A layer of your own, signed with your `secrets/update.key`:

```sh
[ -f secrets/update.pub ] || python3 scripts/otatool.py keygen secrets/update.key secrets/update.pub
DEVICE=cheesecake STUBS=1 make all
DEVICE=cheesecake scripts/bundle.sh secrets/update.key "$(DEVICE=cheesecake make -s version)"
scripts/overlay.py pack build/cheesecake/hassmic.bundle hassmic-cheesecake-mine.zip
```

Later updates come over Wi-Fi: from the channel picked on the settings page, or pushed with
`DEVICE=cheesecake scripts/ota-push.sh <echo-ip>`. Back to Amazon's software: `uv run firebreak stock --device cheesecake`,
which has not run on this model yet.

[firebreak-guide]: https://github.com/Gamer92000/gamer-firebreak/blob/main/docs/cheesecake.md
[releases]: https://github.com/Gamer92000/echo-dot-assist/releases

## What this model is

Model C4E8S3 (`AEOCZ`), MediaTek MT8519, kernel 5.4.86, Fire OS 6575.1 (`NS65751`, build 8888,
`ro.product.device` = `cheesecake`). It is cannoli's hardware (the Echo Dot 5th gen without clock)
with a clock display. The stock firmware is `update-kindle-cheesecake-NS65751_user_8888_0013759592580.bin`
(135,480,096 bytes, sha256 in `device.conf`).

## What is cannoli's and what was checked

Everything in this directory is cannoli's file. What was changed is what the product requires
(`device.conf`: the product, the model number, the firmware id, file and checksum, the policy
tool's place; `board.c`: the model and the codename; `kconfig`, `probe.md5`, `prepare.sh` as
below). These were checked against this firmware:

- **Audio, wake word and mixer code**: `lib/libmixerAPI.so`, `lib/libpryon.so`, `lib/libasp.so` and
  `bin/mixer` are byte for byte cannoli's (`probe.md5`). `bin/PuffinApp` is this firmware's own
  build, so `probe.md5` differs there. The three backends of `device.mk` (`audio_mixer.c`,
  `wake_pryon.c`, the ring through `libhmled.so`) are cannoli's, and nothing in them is relinked or
  changed; each is linked here against this firmware's own libraries, as for any model.
- **SELinux**: every type and attribute that `sepolicy.rules` and `scripts/system/sepolicy-hassmic.rules`
  name is in this firmware's stock policy (read with libsepol). `su` is a stock type, as on cannoli.
  The rules are cannoli's word for word; the unit has booted and run under the patched policy since
  2026-12-07 (whether it enforces was not read).
- **Kernel**: this firmware's kernel configuration (IKCONFIG of `boot.img`) is cannoli's but for
  four options: the local version, the stack protector and the system keyring (see `kconfig`). The
  kernel's symbol CRCs read out of this firmware's `boot.img` with `tools/kcrc.py` (613 of them
  checked against the stock modules' own `__versions`) are cannoli's `Module.symvers` for every
  symbol Wi-Fi motion's module imports, so that file is cannoli's. The module is **not built**
  here (it needs the kernel sources and GCC 4.8 of `make kernel-tools`) and has **not loaded on
  this model**: `KMOD_INIT` and the driver offsets are cannoli's.
- **Services and paths**: every stock service that `device.conf` names is declared in this firmware's
  init files, the stock `puffin` service has the groups that `DAEMON_GROUPS` adds to, the Alexa start
  trigger is the same, and the wake word manifest (`/system/local/models/keyword/en-US/ALEXA/pryon.manifest`)
  and the earcon folder are where cannoli has them. The device trees in `boot.img` name `gpio-keys`,
  `gpio-privacy`, `max98396`, `tsl2540`, the three LED drivers and `ledmod_0..11`, as cannoli's do.

## Not measured: cannoli's values stand in

- **Volume curve**: `board_vol_dot2`, the Echo Dot 2's, as cannoli's placeholder.
- **Speaker gain, light sensor, thermal zone, call microphone, music latency**: cannoli's values.
- **The ring**: cannoli's binary animations. This firmware has 115 `.animation_bin` files in
  `/system/etc/led-resources` and 30 volume steps, as cannoli's does; the ring plays them on the unit
  (Home Assistant's light through `libhmled.so`), `ledcontroller`'s own use of them not watched.
- **The clock display**: driven (display.c, added 2026-12-07).  Three LED driver chips behind the LED class,
  AW21036 on the Dot it was mapped on (`frame_0` left, `frame_1` middle, `frame_2` right, as the clock stands upright), mapped dot by dot
  on a clock Dot and remeasured upright from the top left 2026-12-08 (the wiring was first read half a turn
  around, the font's half-turn symmetric 0, 1, 2, 5 and 8 hiding that an evening): the dots are one chain
  the three chips carry in turn, column by column, top to bottom within a column, left to right across; the
  top dot of the right block's first column is the middle chip's channel 35 (the chips hand the grid over
  mid-column at the seam), the two dots far right of the minutes are the right chip's channels 34/35, the
  left chip's channel 0 is wired to nothing, a write comes back 0.9 of itself, and writing brightness
  re-latches a chip (so the level is written when it changes, a frame when its 72 digits do).  Root's
  main.sh display_frame() gives the daemon the files (device.conf DISPLAY_LEDS, group 3991) and then stops stock's
  displayd, which draws its own clock over ours and blanks the display in a dark room; displayd_watch keeps
  it down, for the UX layer starts it again on its own.  Home Assistant reaches the
  display as the settings `clock_display` (a switch), `clock_brightness` (a number, %), `clock_face` (a select:
  the time, or the last thing shown), `clock_timers` (a switch: a running timer counts on the display, a ringing one
  blinks 0:00), `clock_auto_brightness` (a switch: the TSL2540's lux sets the level, 15% of the light in the dark to all
  of it at 300 lux; setting the brightness switches it off), `clock_12h` (a switch: the twelve-hour clock, the two dots far right of the minutes its PM and AM) and
  `clock_weather_replies` (a switch: what a spoken weather answer says about the temperature or the condition goes
  on the display while it speaks).  The `clock_show` action puts text on it -- a temperature ("21\u00b0C"), a weather icon's name (sun,
  cloud, partly, rain, storm, snow, fog), or both -- for `hold` seconds; with 0 it is kept for the clock face "temperature",
  which shows it in turns with the time.
- The clock Dot is built with one of three LED drivers: TI LP5036, ISSI IS31FL3246 or Awinic AW21036, as the Echo Dot
  4's ring.  The bootloader enables the one it finds; the LED class's name (`/sys/class/leds/aw21036:frame_0`) tells
  which.  The map above was measured on an AW21036 Dot; the other two are from the
  firmware (`led_display_config.json`, `libdisplay_hal.so`, the device trees, whose `frame-channel-map` is the same for
  all three) and **were not tried on an Echo yet**.  How bright a dot is comes from the table stock uses,
  `/system/etc/led_display_config.json`: per driver and colour of the cover (idme `alsparams` capcolor) 133 steps of the
  frame's value, the `brightness` file and a global one (`whitebalance`, `global_current`).  Stock lowers the top step
  while the Echo is hot (119, 110 of 132); hassmic does not.

`INSTALL=cannoli-ubi` and `LAYER=1` are cannoli's, since the storage and boot chain are cannoli's:
the image is rooted and built by firebreak with this port's layer (`scripts/overlay.py` finds this
directory by the product), and `scripts/install-system.sh` refuses the model as it does cannoli.
Firebreak's unlock and the layer took on the unit as they do on cannoli (2026-12-07: the rooted
system boots from slot A, slot B untouched).
