# Echo Dot 4th gen, 2020 (`brownie`)

Model B7W64E (the Kids Edition is the same hardware), MediaTek MT8512, Fire OS 6.5.7.5 (`NS6575`/8349),
`ro.product.device` = `brownie`. **This port runs on four Echo Dot 4s**, three of them put there by the guided setup. On the first, the command of gamer-firebreak ([Gamer92000's unofficial fork](https://github.com/Gamer92000/gamer-firebreak) of [firebreak](https://github.com/bboe/firebreak)) rooted it from stock
with this port's layer in one run, and it was set up from a phone and taken on by Home Assistant and Music
Assistant. The basic functions have been tried on a Dot 4 and work, voice among them. [What a Dot 4 showed](#what-a-dot-4-showed) is on this page. Everything else was
worked out from the 8349 firmware: it builds, its stand-in builds are byte-identical to the firmware ones, and Wi-Fi
motion's module links against the kernel's own CRCs.

It is installed the way the [Echo Dot 5](../cannoli/README.md) is: you solder three wires and run gamer-firebreak,
which builds nothing and downloads the few pieces it needs, and you hand it this port's **layer**, a file of
about 7 MB from this repository's releases. What it installs is **rooted stock Fire OS with TWRP and this port on
it**: gamer-firebreak makes the rooted system image on your computer from Amazon's stock one and bakes the layer in.
Without `--overlay` the Dot is plain rooted stock. Why the Dot 5's route fits the Dot 4 is at the end of this
page: [the boot chain](#reference-the-boot-chain).

- **Platform**: the [Echo 4's](../laser/README.md) (MT8512, kernel 4.9.77+, an MT7663 for Wi-Fi and Bluetooth,
  the same `libmixerAPI.so` and `libpryon.so`, byte for byte), with the Echo Dot 5's storage.
- **Storage**: NAND. The bootloader sits in `brhgptlk_0..3`, raw MTD partitions; after them comes `ubi0`, whose UBI
  volumes are the A/B slots (`boot`, `uboot`, `system`), `tee1`/`tee2`, `idme_nand`, `persist`, `misc`, `cache` and
  `userdata`. The system is a SquashFS image as root; `/data` is UBIFS. No GPT, no eMMC; `scripts/otatool.py`'s remount
  path does not apply.
- **Audio**: a TI TAS5805M or a Maxim MAX98396 amplifier, by board revision: only the MP board's device tree names the
  MAX98396. The Echo Dot 4 read here has the TAS5805M, as the board in the wiring diagram does. The speaker gain setting
  works on either. A 3.5 mm line out.
- **Light ring**: 12 RGB LEDs on one of three drivers (TI LP5036, ISSI IS31FL3246 or Awinic AW21036), whichever
  the board was built with; the port finds it, as stock does. The Echo Dot 4 read here has the LP5036.
- **Sensors**: a TSL2572 light sensor. For temperature, the Echo Dot 4 read here has three Murata NCP03WF104
  thermistors, with the device tree's three TMP108 nodes disabled.
- **USB**: no connector. Like the Dot 5's, it comes out on test pads inside the case (GND on `TM92`, D− on `TM49`,
  D+ on `TM48`), and one of the pads beside them carries 12 V: wired up in
  [the first step](#1-open-the-dot-and-wire-usb) below.

## Read this first

- **This port and gamer-firebreak's whole route have run on four Echo Dot 4s**: on the first by hand, `stock` and then
  `unlock` with the layer from that stock Dot, in one run; on three by the guided setup
  ([what has and what has not][firebreak-guide]). Keep the wires on and expect to run a command again; read
  [gamer-firebreak's own guide][firebreak-guide] for the Dot 4 before you start, and where it and this page disagree,
  believe gamer-firebreak.
- **`TM91`, one of the six USB pads, carries 12 V.** Tape over it before soldering anything else
  ([step 1](#1-open-the-dot-and-wire-usb)).
- **The older the Echo's firmware, the likelier the unlock works.** Every unlock uses a hole in Amazon's
  software, and updates close such holes. Never let the Echo update: do not set it up with the Alexa app, and
  keep it off Wi-Fi until the install is done (an update would also move it off build 8349, which everything
  here is pinned against).
- **Never connect +5 V to the test pads.** The Dot keeps running on its own power adapter; the USB wires carry
  data and ground only.
- **Do not use TWRP's generic wipe, format or ZIP-install menus** on this Dot's NAND: only the commands this
  route uses.
- **Keep the wires soldered.** They are the only way back if both system slots are ever broken
  ([why](#reference-the-boot-chain)). gamer-firebreak also keeps a backup of slot A, slot B and the boot metadata
  on the PC, under `~/.local/share/firebreak-backups/` on Linux.
- A Dot on a build older than 8349 needs **no one-way step**: every Brownie build read so far ships the same U-Boot and
  TEE, so gamer-firebreak asks for none, and the install brings the Dot to 8349. **On a build older than 6562 it stops
  first**, and wants stock 8349 put on the Dot ([details](#a-dot-on-firmware-older-than-8349)).

## The guided setup

`scripts/setup.sh brownie`, on Linux, goes through this page with you: it installs gamer-firebreak and its USB rules,
takes the newest release's layer or builds one from your checkout, shows the wiring, tries the wires without writing
anything (`unlock --check`), runs gamer-firebreak (which asks its own questions, as [below](#3-unlock-and-install)),
then puts the Dot on your Wi-Fi, typed on the PC or given from your phone, and takes your settings. It can be stopped
and run again at any point, and `--dry-run` shows the steps without doing any.

Three Echo Dot 4s have been installed with it, the third (2026-12-30) in its present form, on the steps it shares with the
[Echo Dot 5](../cannoli/README.md#the-guided-setup) and the Echo 4: the release's layer fetched, and the Wi-Fi handed over
from a `secrets/wifi.conf` that was there already. That Dot came on a build gamer-firebreak does not know and needed
[`stock`](#a-dot-on-firmware-older-than-8349) by hand before the unlock went through. The setup now reads slot A when an
unlock stops and gives that command itself; this has only been tried with stand-ins. Nor have a layer of your own and
typing the Wi-Fi run on a real Dot 4 in their present form. On
Windows, gamer-firebreak is run by hand; the setup can then be run for the settings.

## What you need

Besides the [general requirements](../../README.md#requirements) of the project:

- A screwdriver for the case (the Dot 4 is held by screws under its base's rubber foot; a T8 Torx on the
  Dot 5), a spudger, a fine-tip soldering iron, flux, thin wire (26–30 AWG), and a USB cable to sacrifice or a
  USB breakout board: only its data and ground wires are used
- `adb`/`fastboot` (platform-tools), `uv`, and Python 3.12+; a Linux host, or Windows with gamer-firebreak run natively
  ([gamer-firebreak's guide][firebreak-guide])

### gamer-firebreak

gamer-firebreak runs from its checkout: the official `firebreak` on PyPI has no brownie yet, whatever its "outdated" notice
says. Set it up once:

```sh
git clone https://github.com/Gamer92000/gamer-firebreak
cd gamer-firebreak
uv sync
sudo install -m 644 contrib/73-brownie.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
sudo usermod -aG plugdev,dialout "$USER"
```

Log out and back in if your account was added to either group. The udev rules let your account reach the Echo's
boot loader in the second after power-on, the loader gamer-firebreak starts in the Echo's RAM, and the Dot's adb, in TWRP
and in rooted Fire OS.

### The layer

This port's **layer** is the file `hassmic-brownie-overlay.zip`, in every release of this repository beside
`hassmic-brownie.bundle`. It is this port as gamer-firebreak installs it: everything an update of this port would put
on the Dot, in the form gamer-firebreak bakes into the system image while it makes it. Take it from the newest
release, beta or not:

```sh
curl -fsS "https://api.github.com/repos/Gamer92000/echo-dot-assist/releases?per_page=1" |
python3 -c 'import json, sys; a = [a for a in json.load(sys.stdin)[0]["assets"] if a["name"] == "hassmic-brownie-overlay.zip"]
sys.exit("the newest release carries no layer yet: see the releases page") if not a else print(a[0]["browser_download_url"])' |
xargs curl -LO
```

GitHub lists the newest release first, betas included; by hand, it is the top one on the
[releases page][releases]. Note where you put it: [step 3 of the install](#3-unlock-and-install) takes its path.
Leave the file as it is: gamer-firebreak reads it the moment the command starts, and stops before the Echo is touched
if it is missing or is not a layer.

## Install

### 1. Open the Dot and wire USB

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../docs/img/brownie-pads-dark.svg">
  <img src="../../docs/img/brownie-pads-light.svg" alt="Wiring diagram, the board as printed: between the two screws, six round gold pads in two columns of three, the amplifier chip AR1 below and to their left, the large pads TM8 and TM33 above it. The labels TM92, TM49, TM48 are printed right of the right column, TM91 and TM80 above the left one, TM13 below it. GND on TM92, the top pad of the right column (the only pad of that column without a dark ring around it); D− on TM49 below it; D+ on TM48, the bottom pad. The three pads are coloured as the USB wires they take; the +5 V wire stays unconnected.">
</picture>

**Unplug the Dot's power cable first, and leave it out while you solder.**

Peel the rubber foot off the base (a spudger helps start it) and undo the screws under it to reach the board.
The Dot 4's USB comes out on test pads, as the Dot 5's does: **ground, D− and D+**. Hold the board as the diagram
draws it, its printing upright: between the two screws, up and right of the amplifier chip (`AR1`, 28 pins), there
are six round gold pads in two columns of three. The names `TM92`, `TM49`, `TM48` are printed in a stack to the
right of the right column; `TM91`, `TM80` above the left column, `TM13` below it. The pads you want are the right
column: its top pad, `TM92`, has no dark ring around it, the other two have. **Leave the left column alone: `TM91`,
one of its three pads, carries 12 V. Tape over it before you solder anything.** Solder three wires:

| Pad | Where | USB wire |
|---|---|---|
| GND | `TM92`, the top pad of the right column, or a metal shield (below) | black (or shield) |
| D− | `TM49`, the middle pad of the right column | white |
| D+ | `TM48`, the bottom pad of the right column | green |

These are the pads an Echo Dot 4 answered on: gamer-firebreak's own listener caught its boot loader through them, and
that Echo was rooted that way.

Soldering to the GND pad can be hard. Ground does not have to be the pad: tape the cable's ground wire onto a metal
shield over the chips instead.

Leave the cable's +5 V (red) wire unconnected and insulated. Insulate the joints, route the wires out under the foot,
put the screws back in, stick the foot loosely back on, and plug the USB end into the PC.

### 2. Connect the Dot

Plug the USB cable into the PC. The Dot's own power cable can stay out: the first power cycle in the next step
starts with unplugging it anyway. If another device is on adb (a phone counts), unplug it for the install, or set
`ANDROID_SERIAL` to the Dot's.

### 3. Unlock and install

The Dot keeps two system slots: A runs Fire OS, B holds the recovery this install puts there. In the gamer-firebreak
checkout, with the path of the layer from [The layer](#the-layer):

```sh
cd gamer-firebreak
uv run firebreak unlock --device brownie --overlay ~/Downloads/hassmic-brownie-overlay.zip
```

What you do, and what it does, in order. It is the Dot 5's sequence, and it has run on a Dot 4 as written here; where
gamer-firebreak's words differ from these, believe them:

1. **"Type yes to continue"**: gamer-firebreak has checked the layer and Amazon's pinned 8349 update, and asks before
   the first write. Answer `yes`.
2. **The first power cycle.** At *Disconnect the Echo's power, wait 5 s, then press Enter*: unplug the Dot's power
   cable, wait 5 s, press Enter, and at *connect the Echo's power now* plug it back in. The boot loader answers
   on USB for under a second after power-on, so it only works in that order; if it says *did not answer*, cut the
   power and connect it again. gamer-firebreak then starts its `access` loader in the Dot's RAM.
3. **The second power cycle**, the same way: it starts the loader that keeps slot A the slot to boot, and through
   that loader it writes TWRP to slot B.
4. **The third power cycle**, the same way: it starts the loader that selects slot B and has the Dot start its own
   recovery, and the Dot restarts into TWRP. The Dot has no screen: **its light ring fills, one LED at a time, in
   TWRP's orange** once TWRP is up.
5. **The backup and the image.** It backs up slot A, slot B and the boot metadata to the PC, patches the SELinux
   policy in the recovery's memory, and builds the rooted system image **on the computer**: Amazon's stock image
   with gamer-firebreak's edits and this port's files and policy rules from the layer baked in. The Dot's own kernel
   reads every file it changed back before anything is written.
6. **The writes.** The image, the stock boot image and the rooted boot loader go to slot A, each read back and
   compared.
7. **The fourth power cycle**, the same way: it selects slot A, and the Dot reboots into the new system. gamer-firebreak
   waits for its adb; a first boot after a new image is slow. When adb answers it checks the Dot and says it is
   rooted.

The Dot then runs this port on rooted stock Fire OS with TWRP in slot B. No button is pressed at any point:
gamer-firebreak catches the boot loader in the second after power-on. A run that stops is resumed by running the same
command again; it carries on from wherever the Dot is, and from TWRP it makes the image again and writes slot A
again. A Dot on another build gamer-firebreak knows, 6562 or newer, is brought to 8349 by these writes; an older one
needs `stock` first ([below](#a-dot-on-firmware-older-than-8349)).

## How the layer works

As on the [Echo Dot 5](../cannoli/README.md#how-the-layer-works): `/system` is a read-only SquashFS image and
`scripts/install-system.sh`, the installer of the eMMC models, refuses this device (`INSTALL=cannoli-ubi`), so the
port goes into the image while it is made. The layer is the port's own update bundle (every file of it under
`/system/hassmic`, plus `update.pub`, `VERSION`, and `hassmic.rc` as `/init.hassmic.rc`) and the SELinux chain:
this model's [`sepolicy.rules`](sepolicy.rules) and hassmic's own, with the mirror script's rules after each.
`scripts/overlay.py` packs it; it takes the model from the bundle's `device.conf` (`PRODUCT=brownie`, `LAYER=1`)
and the Fire OS build the layer names from its `FIRMWARE_FILE`, 8349, as [on the Dot 5](../cannoli/README.md#how-the-layer-works).
The Dot 4's `system` volume has room for it: [the sizes](#the-image-does-not-fit-its-volume).

**The update key.** The released layer carries the project's release key's public half, the key
`hassmic-brownie.bundle` is signed with: updates from a channel work on every Dot, and a pushed bundle has to be
signed with the release key. A bundle of your own, signed with your `secrets/update.key`, gives a layer with your
`secrets/update.pub` in it:

```sh
cd ../echo-dot-assist
[ -f secrets/update.pub ] || python3 scripts/otatool.py keygen secrets/update.key secrets/update.pub
DEVICE=brownie STUBS=1 make all
DEVICE=brownie scripts/bundle.sh secrets/update.key "$(DEVICE=brownie make -s version)"
scripts/overlay.py pack build/brownie/hassmic.bundle hassmic-brownie-mine.zip
```

**What a layer may do.** gamer-firebreak bakes what the manifest names into the image and runs a mirror script on the
computer it runs on. Take a layer from a release you trust, as you take the bundle.

## After the install

The Echo boots into this port on rooted stock Fire OS: Amazon's system apart from root adb over USB, no updates,
and `/system/hassmic` holding the port. Put the Dot on your Wi-Fi
[from your phone](../../docs/wiki/Setting-up-from-a-phone.md) (the guided setup has done that by now), then add it in
Home Assistant.

**Keep `~/.android/adbkey`.** The rooted Dot takes adb over USB from the PC that rooted it and no other
([gamer-firebreak's guide][firebreak-guide]).

**Volume Up, held from before the power goes on, enters the recovery in slot B.** The rooted boot loader
gamer-firebreak writes to the Dot carries a button hook, and it has started TWRP on an Echo Dot 4 that way. TWRP has no
screen and says it is up on the light ring, which fills in TWRP's orange; Fire OS takes the ring back at its next
start. A restart out of that TWRP, with the button up, boots rooted Fire OS again. The Echo's USB loader over the
pads is the other way in, as it was for the install.

[Updates](../../README.md#updating) arrive over Wi-Fi: pick a channel on the settings page and Home Assistant
offers what that channel has, signed with the release key. A pushed update has to verify against `update.pub`
([above](#how-the-layer-works)):

```sh
DEVICE=brownie STUBS=1 scripts/ota-push.sh <echo-ip>
```

The DEVICE matters; the default is another model. On a commit GitHub has built, nothing compiles; on your own
unpublished commits, or with the NDK in `toolchain/`, it builds locally: `STUBS=1` spares that build the unpacked
firmware.

## Going back to stock

```sh
cd ../gamer-firebreak
uv run firebreak stock --device brownie
```

This puts the stock 8349 system, boot image and bootloader back on both slots from the OTA, with readback
verification, and selects slot A; afterwards the Dot is Amazon's own, and the only way back in is the boot
loader's USB loader over the wires. The Dot's data is not touched, so this port's files under `/data` stay with
nothing to start them. It ran on one Echo Dot 4, which had this port on it, and that Dot came up in stock Fire OS.

## Troubleshooting

### A Dot on firmware older than 8349

**On 6562, 8149, 8338 or 8344** nothing more is asked of it: all of them ship the same bootloader, U-Boot and TEE, so
the route has no upgrade step, and the install's writes bring the Dot to 8349 as an Amazon update would. The Echo
Dot 4 that gamer-firebreak's route ran on came on 8149; its TEE volumes, left as they were, were not read.

**On anything older** the unlock stops once TWRP is up: *Slot A holds a Fire OS build firebreak does not know*. Nothing
was written to slot A. gamer-firebreak knows a build by its boot image, and its list starts at 6562. Leave the Dot in
TWRP, put stock 8349 on both slots, then run the unlock again:

```sh
cd ../gamer-firebreak
uv run firebreak stock --device brownie
```

The Dot then starts Amazon's software: unplug it if it knows a Wi-Fi, before it can update. `stock` takes TWRP away, so
the unlock starts from the beginning, power cycles and all.

An Echo Dot 4 on 6425 (NS6572, slot B on 6436) went this way on 2026-12-30. Its U-Boot and TEE, read before `stock`, were
byte for byte 8349's, so nothing about it was one-way. What a Dot on a still older build carries, nobody has read;
`stock` compares the U-Boot's anti-rollback version itself before it writes.

### The layer is refused

gamer-firebreak stops before it touches the Echo, naming the file: *not a ZIP archive* (the download did not finish or
is not the layer), *no overlay.json*, or *the layer is not one gamer-firebreak can read*, which a layer is that *names
no Fire OS build*: one packed before its manifest named the build it was made for, so take a newer release's. Download
it again from [the releases][releases]. A layer of another model (`hassmic-cannoli-overlay.zip`) carries the Dot 5's files and
rules: take the one named `brownie`. A layer that is read but does not fit the image, *the image already has …*
for a file of the stock image it would replace, is one made for another image or another gamer-firebreak: use the layer
of the release you took the rest from.

### The image does not fit its volume

The stock `system_a` volume holds 124,944,384 bytes, and the stock image all of it. gamer-firebreak's rooted image
without a port is 114,307,072 bytes. With this port's files baked in it is 118,775,808 bytes, measured on the PC
with no Dot involved and before the port's few policy rules are added: 6,168,576 bytes to spare. Should a later
port outgrow it, gamer-firebreak stops with *Repacked system image exceeds its UBI volume* before anything is written,
and no layer is to be had for that port until it is smaller.

### The Dot is rooted already

`unlock` says the Dot is rooted and writes nothing, with a layer or without. To put this port on a Dot that was
rooted without it, start its TWRP with Volume Up and run the same command from there: from TWRP it carries on with
the backup, the image with the layer in it and the writes to slot A, and then asks for the power cycle that selects
slot A. That is how the port first went onto an Echo Dot 4. If the command ends with *No preloader appeared*, the Dot
was not power-cycled while it listened; by then slot A was written and verified, and running it again from TWRP
writes slot A again and goes on.

### The Dot is not in TWRP where it was expected

Run the command again: it starts the recovery itself when the Echo is not in TWRP. What it asks of the Dot for
that is good for one boot, so a Dot that misses TWRP is in its own system again at its next restart. A TWRP that
gamer-firebreak entered over the pads leaves slot B the slot to boot, so a restart out of it brings up slot B's stock
system, not rooted Fire OS: run the command again, which ends by selecting slot A. A restart out of the TWRP that
Volume Up started brings up rooted Fire OS.

## How the port runs

Read from the firmware. [What a Dot 4 showed](#what-a-dot-4-showed) lists what one Echo gave for the parts and
the paths named here, and what the port did at its first boot and its setup there. The basic functions have been
tried since and work; what is still open is the last point:

- Stock kernel (4.9.77+), Amazon's mixer, Pryon wake word engine and DSP firmware. `INSTALL=cannoli-ubi`:
  `/system` gets the Dot 5's writable OverlayFS on `/data`, mounted early in boot by [`prepare.sh`](prepare.sh)
  (the kernel has `OVERLAY_FS`), and the same rollback: after two boots in a row in which nothing on the network
  reached the Echo it steps back one version, and each version it steps away from is never installed again
  ([the Dot 5's page](../cannoli/README.md#how-the-port-runs) has it in full).
- The buttons (`gpio-keys`), the mute switch (`gpio-privacy`), Bluetooth (`/dev/stpbt`, the MT7663 as on the Dot 5
  and the Echo 4), the light sensor (TSL2572, the Echo 4's lines), phone calls over Bluetooth (the Dot 5's PCM path,
  `DL6`/`UL5`, from the kernel's routing table), Amazon's call microphone (micHfp).
- Wi-Fi motion: the Echo 4's module (`hassmic_rcpi4m.ko`, `HM_KALLSYMS`), built against this kernel's config and
  CRCs (`kconfig`, `Module.symvers`, read out of the boot image).
- The light ring live: each LED's colour file of whichever of the three drivers is there, at stock's brightness
  for that driver (`led_mute_ring_config.json` has a table per driver).
- Open: the wake word from across a room and over loud music; the live ring by eye; Wi-Fi motion; push updates, adb over Wi-Fi and the rollback; phone calls and Bluetooth audio;
  the volume curve on a MAX98396 board (`board_vol_brownie` was measured on a TAS5805M unit), the speaker gain's
  ceiling; the guided setup's present form.

## What a Dot 4 showed

One Echo Dot 4, on Fire OS 8149 as it came. Its boot loader was reached through the pads of step 1, gamer-firebreak's
route rooted it, `stock` put it back, and the whole command rooted it again from stock with the layer. This is what
it read, in that recovery, in the rooted Fire OS it booted into, and over adb since:

| Read off the Echo | What it says |
|---|---|
| The board | DVT/PVT: its device tree is `Amazon Brownie DVT/PVT`, `amzn,brownie-mt8512-nand-dvt` and `-pvt`, which gamer-firebreak's recovery boots; `brownie-mt8512-nand-mp` is another board's tree |
| Fire OS | `NS6575/8349N`, `ro.product.model` `AEOBN`, on the Echo that came on 8149, with the OTA's `4.9.77+` kernel; adb as root, no key, SELinux enforcing |
| The amplifier | a TAS5805M at `2c`; the mixer's `Master TAS5805m Playback Volume A` reads 110, stock's value; no MAX98396 node in its tree |
| The light ring | an LP5036 at `31`: `lp5036:ledmod_0` to `lp5036:ledmod_11`, each with `red`, `green`, `blue`, `brightness`, `trigger` and `color` |
| The light sensor | `tsl2572`, `iio:device1`, with `calibrated_lux`; `iio:device0` is the SoC's ADC |
| Temperature | three `murata,ncp03wf104` thermistors (`hwmon1` to `hwmon3`), and the three `ti,tmp108` nodes of the tree disabled; the SoC's own zone is `mtktscpu` |
| The buttons | `gpio-keys`: volume up, volume down and the action button (`KEY_HELP`); `gpio-privacy-state` and `gpio-privacy-button` for the mute switch |
| Wi-Fi and Bluetooth | `wlan_mt76x3_sdio` and `btmtksdio` loaded; `/dev/stpbt`; `/system/bin/btmanagerd` |
| Storage | `/proc/mtd`: `brhgptlk_0..3`, 256 KiB each, with `reserve_0..2` between them, then `ubi0` of `0x1fac0000`, in erase blocks of `0x40000`. Thirteen UBI volumes: `system` `0x7728000` each, `boot` `0xc1c000`, `uboot` `0xf8000` |
| USB | the boot loader `0e8d:2000` after power-on, and not for long; the loader gamer-firebreak starts in the RAM `1949:02b0`; TWRP `18d1:d001`; rooted Fire OS `1949:02b8` |
| What the port names | every path of [`board.c`](board.c) is there: the mute switch's state, `/dev/stpbt`, `/proc/idme/bt_mac_addr`, the wake word's manifest, the light sensor, the twelve `color` files, `/system/etc/led_mute_ring_config.json`, 70 earcon files, and the `DL6` and `UL5` PCM devices |
| The port, put on by the command | from TWRP, `firebreak unlock --device brownie --overlay`: the image with the layer's files in it is 118,788,096 bytes; `system_a`, `boot_a` and `uboot_a` written, each read back; slot A selected through the USB loader |
| The port's first boot | an OverlayFS on `/system` over `/data/hassmic-system`, with the ring's set in it, 2424 files; `hassmic` running in its own domain, `u:r:hassmic:s0`, SELinux enforcing, the plugins' launcher beside it and the firewall service up; Alexa's client stopped; the mixer up; `ledcontroller` up with the port's animations loaded; the settings page answering on 28931 as "Echo Dot 4 (brownie)" |
| Back to stock | `firebreak stock --device brownie`: Amazon's 8349 back on both slots; the Echo came up in stock Fire OS |
| The whole route, from stock | from that stock Echo, on 8349 now, `firebreak unlock --device brownie --overlay` in one run: TWRP to slot B through the boot loader's window, the backup, the image with the layer, slot A written and selected, rooted Fire OS with the port running; the recovery from a build on that computer, in gamer-firebreak's cache |
| Set up | from a phone over Bluetooth (Improv): the Dot joined Wi-Fi, Home Assistant took it on and set its encryption key, its clock and time zone came from Home Assistant, Music Assistant paired with it over Sendspin, and it joined the other Echos' arbitration network, each key confirmed by Home Assistant; `calibrated_lux` read 216 |

What has run on that Echo, and what has not:

- **gamer-firebreak's whole route and `stock`, through its commands.** `stock` brought the Echo back to Amazon's 8349, and
  `unlock --overlay` from that stock Echo rooted it again with the port on it, in one run. The recovery came from
  gamer-firebreak's cache, a build on that computer, not from its download, which was not published then. Then the port was
  set up from a phone, taken on by Home Assistant and paired with Music Assistant.
- **gamer-firebreak's command, with this port's layer, from TWRP.** Started with Volume Up held, the Echo in TWRP, the
  command found the backup the earlier run had made and validated it; the policy tool patched the policy in
  recovery with gamer-firebreak's rules and then the layer's own four steps, dropping none; the image with the layer was
  built on the computer; slot A was written and each volume read back; slot A was selected through the USB loader;
  and the Echo came up in rooted Fire OS with the port starting. A first run wrote slot A the same way and stopped
  at the power cycle: it listened for three minutes, and the Echo was not power-cycled.
- **gamer-firebreak's route, a stage at a time, through gamer-firebreak's own functions.** Its boot loader took gamer-firebreak's
  loaders over the pads; TWRP started from slot B and answered adb as root with no key; the backup ran; the policy
  tool and the UBI helper ran in that TWRP; the rooted image was built on the computer, and the Echo's kernel read
  every changed file of it back; slot A was written and read back; and the Echo booted rooted Fire OS.
- **The button hook of the rooted boot loader.** With Volume Up held from before power-on the Echo started TWRP,
  whose ring filled in TWRP's orange; with the button up, rooted Fire OS; and out of that TWRP, rooted Fire OS again.
- **Not on that Echo at the time:** the recovery's download; this port heard to speak, and its buttons, live ring,
  Wi-Fi motion, updates and rollback in use. The basic functions have been tried since; what is still open is under
  [How the port runs](#how-the-port-runs).

## Reference: the boot chain

The Dot 4 has the Dot 5's boot chain, as the firmware shows and as an Echo answered: `brhgptlk_0..3` (BL2, with LK
and a key store), `uboot_a`/`uboot_b` with **U-Boot 2019.04** as a FIT verified by BL2, and a signed FIT kernel
(`boot_a`/`boot_b`) with a device tree for each board revision, fourteen in all. The Echo Dot 4 read here boots the
DVT/PVT one; `brownie-mt8512-nand-mp`, the tree this port was read from, is another board's, with nodes for the
other LED drivers and the MAX98396. U-Boot's `fit_config_check_sig()` reads the `hashed-nodes` hint from the FIT
being verified (CVE-2026-46728), so the route that roots the Dot 5 applies: Amazon's stock signature verifies over a
patched U-Boot, and the Echo's bootloader started gamer-firebreak's resealed loaders. gamer-firebreak starts each of its loaders
in the Echo's RAM and writes the rooted one to `uboot_a` alone: nothing of the route goes to `uboot_b`. Both boot
volumes are 12,697,600 bytes, so the Dot 4's recovery leaves out nano, bash, Python and MTP, which the Dot 5's
carries: an adb shell in it has `sh` and toybox. The boot loader's USB loader needs no working system, so even a
Dot with both slots broken answers on the pads again: keep the wires on.

[gamer-firebreak]'s [guide for the Dot 4][firebreak-guide] tells the same story at full length;
[twrp_device_amazon_brownie] builds the recovery gamer-firebreak downloads. The pinned firmware is
`update-kindle-brownie_mt8512_nand-NS6575_user_8349_0013323246980.bin` (sha256 `8e928cc7…dacd59f5`,
`device.conf`); unpacked, it sits under `firmware/brownie/` (git-ignored, never in the repository):
`devices/README.md` and the Dot 5's page say how.

[gamer-firebreak]: https://github.com/Gamer92000/gamer-firebreak
[firebreak-guide]: https://github.com/Gamer92000/gamer-firebreak/blob/main/docs/brownie.md
[releases]: https://github.com/Gamer92000/echo-dot-assist/releases
[twrp_device_amazon_brownie]: https://github.com/Gamer92000/twrp_device_amazon_brownie
