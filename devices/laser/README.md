# Echo 4th gen, 2020 (`laser`)

Model L4S3RE, MediaTek MT8512, Fire OS 6.5.7.5 (`NS6575`/8349, 2026-10-27),
`ro.product.device` = `laser`, `ro.product.model` = `AEOLS`. Firmware: [the FTVDB
record][firmware], `update-kindle-laser_mt8512-NS6575_user_8349_0013323246980.bin`,
126850620 bytes, SHA-256 `a117deba…f88218f`.

It is installed the way the [Echo Dot 5](../cannoli/README.md) and the [Echo Dot 4](../brownie/README.md) are: you
solder three wires and run gamer-firebreak ([Gamer92000's unofficial fork](https://github.com/Gamer92000/gamer-firebreak) of [firebreak](https://github.com/bboe/firebreak)), which builds nothing and downloads the few pieces it needs, and you hand it
this port's **layer**, `hassmic-laser-overlay.zip` from this repository's releases. What it installs is **rooted stock
Fire OS with TWRP and this port on it**: gamer-firebreak makes the rooted system image on your computer from Amazon's
stock one and bakes the layer in. Without `--overlay` the Echo is plain rooted stock.

**Status (2026-12-29): the port works as a voice satellite on at least three Echo 4s, on two of them put there by the
[guided setup](#the-guided-setup).** The first was rooted and installed on 2026-11-26 by the laser route
gamer-firebreak had then, from a firmware image with this port baked in (laser-os-builder `--port`). On its first boot
the overlay came up, Alexa was switched off, the egress lockdown applied, the ring's animations installed, and hassmic
started, advertising for setup from a phone. Then, on that unit: setup from a phone (Improv over Bluetooth), adoption
by Home Assistant, requests through the voice pipeline, every button, and the settings page's "Download from Amazon"
(login and every model). Push updates work (`scripts/ota-push.sh` to the unit, taken, run, self test passed, promoted),
the live light ring is tested on the unit, and the volume curve is measured on it (`board_vol_laser`).
gamer-firebreak's route as this page describes it, with TWRP in slot B and the rooted image made on the computer, ran
on that unit on 2026-12-17: first with plain rooted stock in slot A, then with this layer in it, and after the Echo's
old copies of the port were moved aside and it was restarted, the port ran from the layer's own files, in its own
domain under enforcing, and reached Home Assistant 63 s after the restart. On 2026-12-29 the [guided
setup](#the-guided-setup) put the layer on two more Echo 4s, the second without help; voice, sound and the buttons work
from it. Still to do: phone calls (built from the firmware, not tried) and the rollback.

- **Storage**: eMMC with A/B slots: `boot_a`/`boot_b`, `uboot_a`/`uboot_b` (the slot's
  loader, loaded by the LK), `system_a`/`system_b` (ext4 system-as-root, 0x3e800000
  each), `misc` with the boot-control block, `tee1`/`tee2`, `lk`, and a `recovery`
  partition that stock leaves empty. The slot is chosen by the block in `misc`.
- **Software**: as cannoli's, the same Fire OS build. `libmixerAPI.so` and `libpryon.so`
  are byte-identical to cannoli's; the Alexa client is `puffin` (`/system/bin/PuffinApp`),
  the Bluetooth device `/dev/stpbt` with `btmanagerd`, the Wi-Fi driver
  `wlan_mt76x3_sdio`.
- **Audio**: ALSA card 0 (`mtsndcard`: `DLM`, `DL2`, `DL3`, `DL6` playback, `UL1`…`UL5`,
  `UL8`…`UL10` capture) and card 1 (`sndvoicedspcard`, the voice DSP). The amplifier is
  a TI TAS5805M with a digital volume per channel.
- **Sensors**: a TSL2572 light sensor (IIO, `calibrated_lux`), SoC temperature as
  `mtktscpu`.
- **LEDs**: 24, on two TI LP5036 (i2c 0-0030 and 0-0031, one `lp5036:ledmod_N` LED
  class device each); ledcontroller with text animations of 24 pixels
  (`/system/etc/led-resources`, 30 volume steps), as the Dots' 12. The light ring live
  writes each LED's colour file and the chips' supply switch, as the LED HAL does
  (tested on the unit, 2026-11-28: a colour from Home Assistant, the Echo's own pattern
  over it and back).
- **Wi-Fi motion**: cannoli's Wi-Fi driver, laser's own kernel with module versions;
  works on the first unit (2026-11-27).
- **Thread and Zigbee**: a Qorvo GP712 on `/dev/gp`, which stock drives through Amazon's OpenThread RCP
  (`/system/bin/ot-rcp`). Stock's Thread border router, Thread service and Zigbee hub are stopped; the settings
  page's Thread & Zigbee page runs our own border router or router there, our own Zigbee coordinator (for ZHA or
  Zigbee2MQTT) or router ([docs/zigbee.md](../../docs/zigbee.md)), or hands the radio to Zigbee2MQTT
  ([docs/re-thread.md](../../docs/re-thread.md), the guide's
  [Thread and Zigbee](https://github.com/Gamer92000/echo-dot-assist/wiki/Thread-and-Zigbee)). The radio program under them is ours by
  default (gprcp: OpenThread's RCP on Qorvo's library, transmit security and timing in software), Amazon's ot-rcp on
  request. On the first unit (2026-11-27): a border router of its own, leader with border routing, SRP and the
  border agent, Home Assistant's own client library (python-otbr-api 3.1.0) against it, and Zigbee2MQTT's zoh stack
  forming a network over the radio from a PC; NAT64, TREL and the backbone router; zigbeed as coordinator
  (zigpy-deconz over Wi-Fi formed a network) and as a router that joined a real ZHA network (an EmberZNet
  coordinator; its own link key confirmed); on gprcp, Home Assistant's OTBR integration on a real Home Assistant
  (added with the URL: it formed its network, the Echo leader within 6 s). And CSL with a sleepy nRF52840
  (2026-11-28, on a second Echo 4, behind the experimental setting). Not tried: a Thread or Matter device, a Zigbee
  device of a manufacturer on zigbeed, Home Assistant's OTBR add-on with the Echo as its radio.
- **Inputs**: `gpio-keys` (volume down, volume up, the action button) and the
  `gpio-privacy` driver for the mute latch and its button.
- **USB**: no connector. It comes out on three of the six large round test pads
  printed `TM1` to `TM6` (GND on `TM6`, D+ on `TM1`, D− on `TM2`): wired up in
  [the first step](#1-open-the-echo-and-wire-usb) below, the same wires gamer-firebreak's route needs.

## Read this first

- **This port's layer has gone onto at least three Echo 4s**: one by hand on 2026-12-17, two by the [guided
  setup](#the-guided-setup) on 2026-12-29, one of them only with help; gamer-firebreak's guide has more, by their
  owners' accounts. Keep the wires on and expect to run a command
  again. Read [gamer-firebreak's own guide][firebreak-guide] before the first flash, and
  where it and this page disagree, believe gamer-firebreak. It opens with how a wrong loader image bricks this Echo.
- **Build 8349 (NS6575) is the only one this port was developed and tested on, and the only one gamer-firebreak
  roots on a Laser.** Where slot A holds another build's boot image it stops, with nothing written to slot A, and
  [going back to stock](#going-back-to-stock) puts 8349 on both slots. The install never touches the TEE (`tee1`,
  `tee2`), the LK or the preloader. An Echo on its factory build refused gamer-firebreak's loader in the preloader
  window on 2026-12-05, with nothing written, and took it once updated to 8888: gamer-firebreak's guide has it.
  Whether an older TEE runs the 8349 system is not analysed, here or there.
- **Never let the Echo update.** An update moves it off 8349, which the rest of this page is
  pinned to: do not set it up with the Alexa app, and keep it off Wi-Fi until the install is
  done.
- **Keep the wires on.** The preloader's USB window is the way in when nothing else
  boots; `firebreak unlock --device laser --select-a` selects slot A again.
- **Only data and ground go on the USB pads.** The Echo runs on its own adapter.
- **Do not use TWRP's generic wipe, format or ZIP-install menus** on this Echo's eMMC: only the commands this
  route uses.

## The guided setup

`scripts/setup.sh laser`, on Linux, goes through this page with you: it installs gamer-firebreak and its USB rules,
takes the newest release's layer or builds one from your checkout, shows the wiring, tries the wires without writing
anything (`unlock --check`), runs gamer-firebreak (which asks its own questions, as [below](#3-unlock-and-install)),
then puts the Echo on your Wi-Fi, typed on the PC or given from your phone, and takes your settings. It can be stopped
and run again at any point, and `--dry-run` shows the steps without doing any.

**It has run on two Echo 4s, on 2026-12-29: the second went through without help**, on build 8349 already, the unlock step
in 11 minutes. The first needed help from outside the setup. That Echo came on build 6199 (NS6571)
and over wires that kept breaking off: gamer-firebreak refused its slot A until `stock` had put 8349 on it, and its backup
of slot A was made by hand, in pieces, after two tries in one go had broken off. The unlock then went through, the port's
self test passed and the Echo joined the Wi-Fi, as on the second. What the setup says and tests since then when an unlock
stops, below, has only been tried with stand-ins: on the second Echo nothing stopped. Nor have the question about USB
autosuspend, the Wi-Fi typed on the PC and a layer built from a checkout run on a real Echo 4 yet. Read [the section above](#read-this-first) before you start it. Where it stops:

- *The loader is refused* while the wires are tried: nothing was written. See the Echo on its factory build
  [above](#read-this-first).
- *Slot A holds another build's boot image*: nothing was written to slot A, and TWRP is in slot B.
  The setup reads that from the Echo and gives the command: [going back to stock](#going-back-to-stock) puts 8349 on
  both slots; then try the unlock step again.
- *The USB link does not hold*: short commands pass over poor wires, `unlock --check` too, and the gigabyte images break
  off. Once TWRP is up, on a second try or after a stop, the setup reads 256 MB back from the Echo's RAM and compares
  them. Another USB port of the PC, shorter wires, D+ and D− twisted and a soldered ground are what to change. A link
  that fails only now and then can pass this and still break off later. The setup also offers to turn off USB autosuspend
  on the PC until it restarts: say yes.
- *A backup broke off*: gamer-firebreak does not go on over half a backup. The setup moves it aside, to
  `~/.local/share/firebreak-backups/laser-<serial>.incomplete-<time>`, and the next try makes a new one. It can take up
  to 1 GB: delete it when you like.

On Windows, gamer-firebreak is run by hand; the setup can then be run for the settings.

## What you need

Besides the [general requirements](../../README.md#requirements) of the project:

- A T10 Torx screwdriver, a fine-tip soldering iron, flux, thin wire (26–30 AWG), and a
  USB cable to sacrifice or a USB breakout board: only its data and ground wires are used
- `adb`/`fastboot` (platform-tools), `uv`, and Python 3.12+; a Linux host, or Windows with gamer-firebreak run
  natively ([gamer-firebreak's guide][firebreak-guide]), with about 2.2 GB of free disk for gamer-firebreak's cache
  (Amazon's update, and the stock and rooted system images it takes and makes from it), 1 GB more for the backup it
  keeps of the Echo's slot A, and about 2.5 GB of memory free, since it builds the rooted system image, a gigabyte, in
  memory

Two checkouts as sibling folders: every `../<repo>` path below assumes exactly that. Each command block below starts
with the `cd` into the checkout it runs in; the paths in it count from there.

```sh
git clone https://github.com/Gamer92000/echo-dot-assist
git clone https://github.com/Gamer92000/gamer-firebreak
```

### gamer-firebreak

gamer-firebreak runs from its checkout: the official `firebreak` on PyPI has no laser yet, whatever its "outdated"
notice says. Set it up once:

```sh
cd gamer-firebreak
uv sync
sudo install -m 644 contrib/73-laser.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
sudo usermod -aG plugdev "$USER"
```

Log out and back in if your account was added to the group. The udev rules let your account reach the Echo's
preloader in the moment after power-on, the loader gamer-firebreak starts in the Echo's RAM, and the Echo's adb, in
TWRP and in rooted Fire OS.

### The layer

This port's **layer** is the file `hassmic-laser-overlay.zip`, in every release of this repository beside
`hassmic-laser.bundle` from the first built after 2026-12-17, when the Echo 4 became one of the models gamer-firebreak
roots by its layer: about 14 MB. It is this port as gamer-firebreak installs it: everything an update of this port
would put on the Echo, in the form gamer-firebreak bakes into the system image while it makes it. Take it from the
newest release, beta or not:

```sh
curl -fsS "https://api.github.com/repos/Gamer92000/echo-dot-assist/releases?per_page=1" |
python3 -c 'import json, sys; a = [a for a in json.load(sys.stdin)[0]["assets"] if a["name"] == "hassmic-laser-overlay.zip"]
sys.exit("this release carries no layer for the Echo 4 yet: see the releases page") if not a else print(a[0]["browser_download_url"])' |
xargs curl -LO
```

GitHub lists the newest release first, betas included; by hand, it is the top one on the
[releases page][releases]. Note where you put it: [step 3 of the install](#3-unlock-and-install) takes its path.
Leave the file as it is: gamer-firebreak reads it the moment the command starts, and stops before the Echo is touched
if it is missing or is not a layer. Until a release carries one, pack it from a bundle of your own
([below](#how-the-layer-works)).

## Install

### 1. Open the Echo and wire USB

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../docs/img/laser-pads-dark.svg">
  <img src="../../docs/img/laser-pads-light.svg" alt="Wiring diagram, the board turned so its printing reads upright: six large round gold test pads in two columns of three, TM1, TM6, TM5 on the left from top to bottom and TM2, TM3, TM4 on the right, a large hole and two oval slots to their left and above, a row of small square pads TM8 to TM28 to their right and below. GND on TM6, the middle pad of the left column; D+ on TM1 above it; D− on TM2, right of D+. The three pads are coloured as the USB wires they take; the +5 V wire stays unconnected.">
</picture>

Disconnect the Echo's power first. Peel the rubber foot off the base (it comes off by
hand; a spudger helps start it) and undo the four T10 Torx screws under it, then lift
the base off to reach the board. On the board, find the six large round gold pads in
two rows of three, each printed with its name: `TM5`, `TM6`, `TM1` in one row and `TM4`,
`TM3`, `TM2` in the other (the diagram turns the board so the printing reads upright:
the rows are its columns). Small square pads `TM8`…`TM11`, `TM24`, `TM25` sit beside
them, a large hole and two oval slots on the other side. Solder three wires:

| Pad | Where | USB wire |
|---|---|---|
| GND | `TM6`, the middle pad of the row `TM5`, `TM6`, `TM1`, or a metal shield (below) | black (or shield) |
| D+ | `TM1`, at the end of that row | green |
| D− | `TM2`, next to `TM1` in the other row | white |

Soldering to the GND pad can be hard. Ground does not have to be the pad: tape the
cable's ground wire onto a metal shield over the chips instead.

Leave the cable's +5 V (red) wire unconnected and insulated: the Echo runs on its own
adapter. Insulate the joints, route the wires out, and plug the USB end into the PC.
Leave them on after the install: the preloader's window is the way back when nothing
else boots. `TM10` and `TM11` are the LED chips' I2C, not a console: this board has no
UART.

### 2. Connect the Echo

Plug the USB cable into the PC and leave the Echo's power unplugged: the first power cycle in the next step starts
with powering the Echo on. If another device is on adb (a phone counts), unplug it for the install, or set
`ANDROID_SERIAL` to the Echo's.

### 3. Unlock and install

The Echo keeps two system slots: A runs Fire OS, and B's boot image holds the TWRP this install puts there. In the
gamer-firebreak checkout, with the path of the layer from [The layer](#the-layer):

```sh
cd gamer-firebreak
uv run firebreak unlock --device laser --overlay ~/Downloads/hassmic-laser-overlay.zip
```

What you do, and what it does, in order. It is the Dot 5's sequence, and it has run on several Echo 4s, with this
layer among them; where gamer-firebreak's words differ from these, believe them:

1. **"Type yes to continue"**: gamer-firebreak has checked the layer and Amazon's pinned 8349 update, and asks before
   the first write. Answer `yes`.
2. **The first power cycle.** At *Disconnect the Echo's power, wait 5 s, then press Enter*: the Echo is off already;
   wait 5 s, press Enter, and at *Listening now. Power the Echo on* plug it in. The preloader's USB window opens
   for a moment after power-on, and gamer-firebreak uploads its `access` loader through it. The loader's fastboot is
   then asked for the Echo's identity and its partition sizes.
3. **TWRP goes to slot B's boot image, and slot B is selected.** No power is cut for that.
4. **The second power cycle**, the same way: the Echo starts its own recovery. The Echo has no screen: **its light
   ring fills, one LED at a time, in TWRP's orange** once TWRP is up.
5. **A second "Type yes to continue"**: 8349 is asked about once more before slot A is written, since gamer-firebreak
   marks no build verified for a Laser yet. Answer `yes`.
6. **The backup and the image.** It backs up slot A's system, boot image and loader, and the boot metadata, to the
   PC; patches the SELinux policy in the recovery's memory; and builds the rooted system image **on the computer**:
   Amazon's stock ext4 image with gamer-firebreak's edits and this port's files and policy rules from the layer
   written into it. The Echo's own kernel reads every file it changed back before anything is written.
7. **The writes.** The image, the stock boot image and the rooted loader go to slot A, each read back and
   compared.
8. **The restart.** It selects slot A and restarts the Echo from TWRP, then waits up to ten minutes for the new
   system's adb. A first boot with the port takes a minute longer than stock's: on the unit above the port installed
   the ring's animation set (4,221 animations) and had hassmic up 47 s after the restart, and reached Home Assistant
   at 63 s (2026-12-17, from this layer). Its first install, on 2026-11-26, took four and a half minutes for the same
   set, before that install went in batches.

The Echo then runs this port on rooted stock Fire OS with TWRP in slot B's boot image. No button is pressed at any
point. A run that stops is resumed by running the same command again, with the same layer: it carries on from
wherever the Echo is, and from TWRP it makes the image again and writes slot A again. That resume ran on one Echo 4
on 2026-12-17, without a layer.

## How the layer works

As on the [Echo Dot 5](../cannoli/README.md#how-the-layer-works): `/system` is a read-only ext4 image
(system-as-root) and `scripts/install-system.sh`, the installer of the eMMC models, refuses this device
(`INSTALL=laser-emmc`), so the port goes into the image while gamer-firebreak makes it. The layer is the port's own
update bundle (every file of it under `/system/hassmic`, plus `update.pub`, `VERSION`, and `hassmic.rc` as
`/init.hassmic.rc`) and the SELinux chain: this model's [`sepolicy.rules`](sepolicy.rules) and hassmic's own, with
the mirror script's rules after each. `scripts/overlay.py` packs it; it takes the model from the bundle's
`device.conf` (`PRODUCT=laser`, `LAYER=1`) and the Fire OS build the layer names from its `FIRMWARE_FILE`, 8349, as
[on the Dot 5](../cannoli/README.md#how-the-layer-works). The stock image has room for it: [the sizes](#the-image-does-not-fit).

**The update key.** The released layer carries the project's release key's public half, the key `hassmic-laser.bundle`
is signed with: updates from a channel work on every Echo, and a pushed bundle has to be signed with the release key.
A bundle of your own, signed with your `secrets/update.key`, gives a layer with your `secrets/update.pub` in it:

```sh
cd ../echo-dot-assist
DEVICE=laser scripts/port-bundle.sh
scripts/overlay.py pack build/laser/hassmic.bundle hassmic-laser-mine.zip
```

`port-bundle.sh` makes the key pair when there is none and builds the Echo 4's binaries here where GitHub has no
release build of the commit, which needs `zig` 0.17.1 on the path for the radio program ([DEVELOPMENT.md](../../DEVELOPMENT.md)).

**What a layer may do.** gamer-firebreak bakes what the manifest names into the image and runs a mirror script on the
computer it runs on. Take a layer from a release you trust, as you take the bundle.

## After the install

The Echo boots into this port on rooted stock Fire OS: Amazon's system apart from root adb over USB, no updates, and
`/system/hassmic` holding the port. Its adb takes the key of the computer that rooted it alone, and nothing over the
network; [gamer-firebreak's guide][firebreak-guide] has the options. After an install by hand, set the Echo up from your phone as the other models'
pages say (the guided setup has done that by now): one Echo 4 was set up that way, joined Wi-Fi and was taken on by Home Assistant. Its settings page is on
port 28931. An Echo that was set up before keeps its setup through an install with the layer: the unit above came back
on Wi-Fi and on Home Assistant 63 s after its restart, its settings page answering.

**TWRP stays in slot B's boot image, started by a trigger in the boot metadata that nothing clears.**
`firebreak unlock --device laser --select-b` writes the trigger and boots TWRP, whose ring fills in TWRP's orange, and
every restart comes back into TWRP while slot B is selected; `--select-a` writes slot A's block instead and boots
rooted Fire OS again. Each needs only a preloader window, which it catches after a power cycle. Neither has run on a
Laser yet. The Echo's USB pads are the other way in, as they were for the install.

[Updates](../../README.md#updating) arrive over Wi-Fi: pick a channel on the settings page and Home Assistant
offers what that channel has, signed with the release key. A pushed update has to verify against `update.pub`
([above](#how-the-layer-works)):

```sh
DEVICE=laser scripts/ota-push.sh <echo-ip>
```

The DEVICE matters; the default is another model. On a commit GitHub has built, nothing compiles; on your own
unpublished commits it builds locally and needs the same toolchain as any build here. An update changes only the port,
under the writable overlay on `/data`; it never touches the boot loader or the TEE, so it cannot move the Echo off
build 8349.

## Going back to stock

```sh
cd ../gamer-firebreak
uv run firebreak stock --device laser
```

This puts the stock 8349 system, boot image and bootloader back on both slots from Amazon's update, each read back
and compared, and selects slot A. It works from TWRP; from rooted Fire OS, and from an Echo that shows nothing on
USB, it goes through the preloader's loader and TWRP first. TWRP goes with it: afterwards the Echo is Amazon's own
on both slots, and the only way back in is the preloader's USB window over the wires. The Echo's data is not touched,
so this port's files under `/data` stay with nothing to start them. It ran on an Echo 4 on build 6199 on 2026-12-29: 8349 on
both slots in about 4 minutes, and the Echo started from it. For an Echo 4 rooted by
the route gamer-firebreak had before, which wrote slot B and left slot A stock, `firebreak unlock --device laser
--select-a` selects stock slot A again and writes nothing else.

## Troubleshooting

### The layer is refused

gamer-firebreak stops before it touches the Echo, naming the file: *not a ZIP archive* (the download did not finish or
is not the layer), *no overlay.json*, or *the layer is not one gamer-firebreak can read*, which a layer is that *names
no Fire OS build*: one packed before its manifest named the build it was made for, so take a newer release's. Download
it again from [the releases][releases]. A layer of another model (`hassmic-cannoli-overlay.zip`) carries the Dot 5's
files and rules: take the one named `laser`. A layer that is read but does not fit the image, *the image already has …*
for a file of the stock image it would replace, is one made for another image or another gamer-firebreak: use the
layer of the release you took the rest from.

### The image does not fit

The stock `system_a` partition holds 1,048,576,000 bytes, all of it the stock image's filesystem. Its files leave
173,160 blocks of 4 KiB free, about 670 MiB. This port's layer takes 3,534 of them, about 14 MiB: the image
gamer-firebreak builds with it in keeps 169,620 free, 662 MiB (read off the image built on a computer with
gamer-firebreak's own code on 2026-12-17; `e2fsck` finds nothing in it that it does not in stock's). Should a later
port outgrow it, gamer-firebreak stops before TWRP writes anything, and no layer is to be had for that port until it
is smaller.

### The Echo is rooted already

Without a layer, `unlock` says the Echo is rooted and writes nothing; with one it roots the Echo again. To put this port on an Echo 4 that was
rooted without it, run the same command from rooted Fire OS: gamer-firebreak starts TWRP through the preloader's
window, with the two power cycles [above](#3-unlock-and-install), and from TWRP carries on with the image with the
layer in it and the writes to slot A. That has run on one Echo 4 without a layer, from the older route's rooted
system and from the one that run made, and with a layer on 2026-12-17, from the system the run before left.

### The Echo had this port on it before

An Echo 4 that got this port by gamer-firebreak's earlier route, from a baked image, keeps the copies the port left in
its data: the update it took, its factory copy in the overlay on `/system`, and any test binary `scripts/deploy.sh`
pushed. The port is made to run an installed copy and to fall back to the image's files only where there is none, so
after `unlock --overlay` such an Echo boots the new image, under the port's new policy, with the old version still
running: its log (`/data/local/hassmic/boot.log`) says the old version started `from /data/local/hassmic/ota/current`.
Nothing is lost by it, and updates go on as before. It is what the unit above did on 2026-12-17. To run the layer's
copy instead, as on a fresh Echo, stop the port and move those copies aside over adb (kept, nothing deleted), then
restart the Echo:

```sh
adb shell 'stop hassmic; stop hassmic_fw; K=/data/hassmic-before-the-layer; mkdir -p $K; chmod 700 $K
  mv /data/hassmic-system/upper/hassmic /data/hassmic-system/upper/etc /data/hassmic-system/previous $K/
  mv /data/hassmic-system/reached $K/; rm -f /data/hassmic-system/boots
  mv /data/local/hassmic/ota /data/local/hassmic/hassmic /data/local/hassmic/hassmic.over $K/; sync'
adb reboot
```

`hassmic.conf`, `state/` (the setup: Home Assistant's address and keys, the Sendspin pairing) and the logs stay, so
the Echo comes back set up. That ran on the unit above on 2026-12-17: the layer's copy started 24 s after the
restart, installed the ring's set in 6 s, and reached Home Assistant at 63 s, with no denial from hassmic's domain
under enforcing. The rest of a `deploy.sh` push (scripts, wake word files) stays inert under `/data/local/hassmic`;
delete it when you like.

### The Echo is not in TWRP where it was expected

Run the command again: it starts the recovery itself when the Echo is not in TWRP. A TWRP started by the trigger
keeps slot B selected, so a restart out of it comes back into TWRP rather than into rooted Fire OS: run the command
again, which ends by selecting slot A, or `firebreak unlock --device laser --select-a`.

## How the port runs

It installs as `INSTALL=laser-emmc`: gamer-firebreak bakes the layer's files into `/system/hassmic` of the stock ext4
image and patches the SELinux policy there, while it makes the image; `install-system.sh` refuses this model. As on
cannoli, the root is as flashed and `/system` gets a writable overlay on `/data` (`devices/laser/prepare.sh`, run at
`post-fs-data` by `/init.hassmic.rc`), where every promotion puts the factory copy; the rollback after two boots
without being reached is cannoli's too.

[gamer-firebreak]: https://github.com/Gamer92000/gamer-firebreak
[firebreak-guide]: https://github.com/Gamer92000/gamer-firebreak/blob/main/docs/laser.md
[releases]: https://github.com/Gamer92000/echo-dot-assist/releases
[firmware]: https://ftvdb.com/echo/firmware/com.amazon.laser.android.os/de6d85aee9055e1f5192ee186d11648c-13323246980-fire-os-6-5-7-5-ns6575-8349-2026-10-27/
