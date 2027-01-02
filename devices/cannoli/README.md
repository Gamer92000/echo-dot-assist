# Echo Dot 5th gen, 2022 (`cannoli`)

Model C2N6L4, MediaTek MT8519BAAV (the AZ2), Fire OS 6.5.7.5 (`NS6575`/8349, 2026-10-27),
`ro.product.device` = `cannoli`. The port is hardware-tested on two units, this one included:
unlocked from stock by the bundle route, set up from a phone, adopted by Home Assistant
(2026-11-14/15;
[PLAN.md](../../PLAN.md)).

You solder three wires and run gamer-firebreak, by hand as this page says or from the [guided setup](#the-guided-setup) ([Gamer92000's unofficial fork](https://github.com/Gamer92000/gamer-firebreak) of [firebreak](https://github.com/bboe/firebreak)), which
builds nothing and downloads the few pieces it needs, and you hand it this port's **layer**, a
file of about 7 MB from this repository's releases. What it installs is **rooted stock Fire OS
with TWRP and this port on it**: gamer-firebreak makes the rooted system image on your computer from
Amazon's stock one and bakes the layer in, as the OS builder used to bake the port in. Without
`--overlay` the Dot is plain rooted stock. What makes it all tick sits at the end of this page:
[the boot chain and the unlock](#reference-the-boot-chain-and-the-unlock).

- **Storage**: NAND (Micron NW942) with UBI volumes `boot_a`/`boot_b`, `uboot_a`/`uboot_b`,
  `system_a`/`system_b`, `tee1`/`tee2`, `scp`, `mcupm`, `brhgptlk_0..3`. No GPT, no eMMC;
  `scripts/otatool.py`'s remount path does not apply.
- **Radio**: MT7653BSN Wi-Fi/BT (eero mesh), two PCB antennas.
- **Audio**: 3 mics through a TI TLV320ADC5140 on the switch PCB, Maxim MAX98396 mono amp (no jack
  this gen), 12 RGB LEDs (W4970 driver), temperature and light sensors.
- **USB**: no connector. It comes out on the 3×3 matrix of gold test pads in a recess behind the
  base's rubber foot — wired up in [the first step](#1-open-the-dot-and-wire-usb) below.

## Read this first

- **The older the Echo's firmware, the likelier the unlock works.** Every unlock uses a hole in
  Amazon's software, and updates close such holes. Which versions still unlock is not tracked here,
  and an unlock that does not take can leave the Echo unusable. Never let the Echo update: do not
  set it up with the Alexa app, and keep it off Wi-Fi until the install is done (an update would
  also move it off build 8349, which everything here is pinned against).
- **Never connect +5 V to the test pads.** The Dot keeps running on its own 15 V adapter; the USB
  wires carry data and ground only.
- **Do not use TWRP's generic wipe, format or ZIP-install menus** on this Dot's NAND — only the
  commands this route uses.
- **Keep the wires soldered.** They are the only way back if both system slots are ever broken
  ([why](#reference-the-boot-chain-and-the-unlock)). gamer-firebreak also keeps a backup of slot A, slot
  B and the boot metadata on the PC, under `~/.local/share/firebreak-backups/` on Linux.
- A Dot on any build older than 8349 — every factory-fresh one, and not only those — needs one
  **one-way step**, which gamer-firebreak now does by itself during the install after asking (an
  anti-rollback fuse, the same one an Amazon update would burn) —
  [details](#troubleshooting).
- **The route has run on one Dot from end to end (2026-12-01)**, with this port started from the
  new image and answering ([what has and what has not][firebreak-guide]): back to stock, the
  bootloader handshake, the published recovery, the backup, the policy patched in recovery, the
  image built on the computer, read back by the Dot's kernel and written, then booted with root
  adb. Three runs that day stopped first, on things only a Dot could show, all fixed. What has
  run for longer is the older route with a bundle built by the OS builder. Keep the wires on,
  and expect to run the command again rather than lose the Dot.

## The guided setup

`scripts/setup.sh cannoli`, on Linux, goes through this page with you: it installs gamer-firebreak and
its USB rules, takes the newest release's layer or builds one from your checkout, shows the wiring, runs
gamer-firebreak (which asks its own questions, as [below](#3-unlock-and-install)), then puts the Dot on
your Wi-Fi, typed on the PC or given from your phone, and takes your settings. It can be stopped and run
again at any point, and `--dry-run` shows the steps without doing any. **It has not run on a real Dot yet**: read this page first, and
[report](https://github.com/Gamer92000/echo-dot-assist/issues) what it did.

## What you need

Besides the [general requirements](../../README.md#requirements) of the project:

- A T8 Torx screwdriver, a fine-tip soldering iron, flux, thin wire (26–30 AWG), and a USB cable to
  sacrifice or a USB breakout board — only its data and ground wires are used
- `adb`/`fastboot` (platform-tools), `uv`, and Python 3.12+; a Linux host, or Windows with gamer-firebreak
  run natively ([gamer-firebreak's guide][firebreak-guide])

### gamer-firebreak

gamer-firebreak runs from its checkout: the official `firebreak` on PyPI has no cannoli yet, whatever its
"outdated" notice says. Set it up once:

```sh
git clone https://github.com/Gamer92000/gamer-firebreak
cd gamer-firebreak
uv sync
sudo install -m 644 contrib/73-cannoli.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
sudo usermod -aG plugdev,dialout "$USER"
```

Log out and back in if your account was added to either group.

### The layer

This port's **layer** is the file `hassmic-cannoli-overlay.zip`, in every release of this
repository beside `hassmic-cannoli.bundle`: about 7 MB. It is this port as gamer-firebreak installs it:
everything an update of this port would put on the Dot, in the form gamer-firebreak bakes into the
system image while it makes it. Without it the Dot comes up as rooted stock with nothing of this
port on it. Take it from the newest release, beta or not:

```sh
curl -fsS "https://api.github.com/repos/Gamer92000/echo-dot-assist/releases?per_page=1" |
python3 -c 'import json, sys; a = [a for a in json.load(sys.stdin)[0]["assets"] if a["name"] == "hassmic-cannoli-overlay.zip"]
sys.exit("the newest release carries no layer yet: see the releases page") if not a else print(a[0]["browser_download_url"])' |
xargs curl -LO
```

GitHub lists the newest release first, betas included; by hand, it is the top one on the
[releases page][releases]. Download it anywhere and note where: [step 3 of the install](#3-unlock-and-install)
takes its path. Leave the file as it is. gamer-firebreak reads it the moment the command starts, and
stops before the Echo is touched if it is missing or is not a layer.

## Install

### 1. Open the Dot and wire USB

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../docs/img/cannoli-pads-dark.svg">
  <img src="../../docs/img/cannoli-pads-light.svg" alt="Wiring diagram, the board as printed with FLEX SIDE at the top: the 3×3 test-pad matrix in a silkscreen outline between the two large gold screw holes, a round pad above it. GND on the centre pad (cross-hatched, as the pad right of it); D− straight below GND, D+ the corner pad left of D−. The three pads are coloured as the USB wires they take; the +5 V wire stays unconnected.">
</picture>

Peel the rubber foot off the base (it comes off by hand; a spudger helps start it): the pad matrix sits in a recess right behind it.
Undo the four T8 Torx screws underneath for good access to the board. Hold the board as the
diagram draws it — `FLEX SIDE` printed at the top, a round pad just above the matrix, the matrix between the two
large gold screw holes, its centre pad and the one right of it cross-hatched — and solder three wires:

| Pad | Where | USB wire |
|---|---|---|
| GND | centre pad of the nine, or the metal shield (below) | black (or shield) |
| D− | straight below GND | white |
| D+ | corner pad left of D− | green |

**Tape over the pad right of the centre before you solder.** On the Echo Dot 5 with clock, whose pads are laid out the
same, that pad carries 12 V. Nobody has measured it on this model, so treat it as if it did, and solder with the Dot's
power cable out.

Soldering to the GND pad can be hard. Ground does not have to be the pad: tape the cable's ground wire onto the Dot's
metal shield instead.

Leave the cable's +5 V (red) wire unconnected and insulated. Insulate the joints, route the wires
out through the recess, put the screws back in, stick the foot loosely back on, and plug the USB
end into the PC.

### 2. Connect the Dot

Plug the USB cable into the PC. The Dot's own power cable can stay out: the first power cycle in
the next step starts with unplugging it anyway. If another device is on adb — a phone counts —
unplug it for the install, or set `ANDROID_SERIAL` to the Dot's.

### 3. Unlock and install

The Dot keeps two system slots: A runs Fire OS, B holds the recovery this install puts there. In
the gamer-firebreak checkout, with the path of the layer from [The layer](#the-layer):

```sh
cd gamer-firebreak
uv run firebreak unlock --device cannoli --overlay ~/Downloads/hassmic-cannoli-overlay.zip
```

What you do, and what it does, in order:

1. **"Type yes to continue"**: gamer-firebreak has checked the layer and Amazon's pinned 8349 update,
   and asks before the first write. Answer `yes`.
2. **The first power cycle.** It says *Disconnect the Echo's power, wait 5 s, then press Enter*:
   unplug the Dot's power cable, wait 5 s, press Enter. It listens, and at *connect the Echo's
   power now* plug the power back in. The Dot's boot loader answers on USB for under a second
   after power-on, so it only works in that order; if it says *did not answer*, cut the power and
   connect it again — it listens four times before it gives up. Then it writes TWRP to slot B.
3. **The second power cycle**, the same way: it selects slot B, and the Dot restarts into TWRP.
   On firmware older than 8349 it asks one question more here, the one-way upgrade of nine
   volumes ([details](#a-dot-on-firmware-older-than-8349)).
4. **The backup and the image.** It backs up slot A, slot B and the boot metadata to the PC, under
   `~/.local/share/firebreak-backups/` on Linux. It patches the SELinux policy in the recovery's
   memory and builds the rooted system image **on the computer**, in about a minute: Amazon's stock
   image with gamer-firebreak's edits and this port's files and policy rules from the layer baked in.
   The Dot's own kernel reads every file it changed back before anything is written.
5. **The writes.** The image, the stock boot image and the rooted boot loader go to slot A, each
   read back and compared: about four minutes, most of it the 131 MB image.
6. **The third power cycle**, the same way: it selects slot A, and the Dot reboots into the new
   system. gamer-firebreak waits for its adb, for up to ten minutes; a first boot after a new image is
   slow, and after a minute of nothing it suggests a power cycle, which does no harm. When adb
   answers it checks the Dot and says it is rooted.

The Dot then runs this port on rooted stock Fire OS with TWRP in slot B. `--force` skips the
questions.

No button is pressed at any point: gamer-firebreak catches the boot loader in the second after
power-on. So a Dot whose buttons no longer work installs the same way (a heat-damaged one did,
2026-12-01, [issue #289](https://github.com/Gamer92000/echo-dot-assist/issues/289)). Once it runs,
its settings page still asks for the action button to let a browser in; another Echo of the same
home can vouch for a browser instead (the page does that by itself when it is open on one).

A run that stops is resumed by running the same command again; it carries on from wherever the Dot
is, and rewrites what it was writing. If it says the Dot showed nothing for ten minutes, run it
again too: that starts the Dot in its boot loader and puts TWRP back.

## How the layer works

`/system` is a read-only SquashFS image and `scripts/install-system.sh`, the installer the other
models use, refuses this device (`INSTALL=cannoli-ubi`), so the port goes into the image while it
is made. Before, only the OS builder did that, baked into a bundle it built from a 26 GB source
tree; gamer-firebreak takes no bundle for cannoli now. A **layer** is the same thing without the builder:
a ZIP with a manifest, `overlay.json`, that names what goes into the image and how — where each
file takes its owner and its SELinux label from a node the stock image already holds, which init
files `init.rc` imports, and which policy rules follow gamer-firebreak's root rules. The layer is the
port's own update bundle: every file of it under `/system/hassmic` as an update installs it, plus
`update.pub`, `VERSION`, and `hassmic.rc` as `/init.hassmic.rc`; and the SELinux chain
`install-system.sh` applies on the Dot, the model's rules and hassmic's own with the mirror
script's after each. So the factory copy a boot falls back to is the set an update installs, and
[How the port runs](#how-the-port-runs) below is unchanged by it.

**The Fire OS it is made for.** A layer is made for one Fire OS build, and its manifest names it: the
`_user_<build>_` of the bundle's `device.conf` `FIRMWARE_FILE`, the stock update this port was worked out
against, so 8349 for `hassmic-cannoli-overlay.zip`. gamer-firebreak refuses a layer that names none, and
puts the build a layer names on the Dot before it bakes the layer in, whatever the Dot held: a Dot on
another build comes out on the layer's, with this port on it.

**The update key.** A layer carries `update.pub`: the Dot asks for that file before it installs
any update, and checks a pushed bundle against it. It is the key the bundle was signed with, so
a Dot takes what whoever built the bundle signs afterwards. The released layer has the project's
release key's public half, the key `hassmic-cannoli.bundle` is signed with: updates from a channel
work on every Dot, and a pushed bundle has to be signed with the release key. A bundle of your
own, built and signed here as `scripts/port-bundle.sh` does with your `secrets/update.key`, gives
a layer with your `secrets/update.pub` in it, with nothing to name:

```sh
cd ../echo-dot-assist
[ -f secrets/update.pub ] || python3 scripts/otatool.py keygen secrets/update.key secrets/update.pub
scripts/overlay.py pack build/cannoli/hassmic.bundle hassmic-cannoli-mine.zip
```

`secrets/update.pub` is taken when it verifies the bundle's signature; otherwise the release key
is, and a key named last is taken as named.

`build/cannoli/hassmic.bundle` comes from `make` as before (`DEVICE=cannoli STUBS=1 make all`,
`DEVICE=cannoli scripts/bundle.sh secrets/update.key "$(DEVICE=cannoli make -s version)"`), or is
`hassmic-cannoli.bundle` from a release. Nothing is compiled for a layer: it takes a bundle and
three files of this checkout, the two rule files and the mirror script.

**What a layer may do.** gamer-firebreak bakes what the manifest names into the image and runs a mirror
script on the computer it runs on. Take a layer from a release you trust, as you take the bundle.

## After the install

The Echo boots into this port on rooted stock Fire OS: Amazon's system apart from root adb over
USB, no updates, and `/system/hassmic` holding the port. Put the Dot on your Wi-Fi
[from your phone](../../docs/wiki/Setting-up-from-a-phone.md) (the guided setup has done that by now),
then add it in Home Assistant.

**Keep `~/.android/adbkey`.** The rooted Dot takes adb over USB from the PC that rooted it and no other
([gamer-firebreak's guide][firebreak-guide]).

[Updates](../../README.md#updating) arrive over Wi-Fi: pick a channel on the settings page and
Home Assistant offers what that channel has, signed with the release key. A pushed update has to
verify against `update.pub` ([above](#how-the-layer-works)): with the released layer
that is the project's key, so pushing your own builds needs a layer of your own.

```sh
DEVICE=cannoli STUBS=1 scripts/ota-push.sh <echo-ip>
```

The DEVICE matters; the default is another model. On a commit GitHub has built, nothing compiles;
on your own unpublished commits, or with the NDK in `toolchain/`, it builds locally: `STUBS=1` spares
that build the unpacked firmware. Volume Up at power-on enters the recovery in slot B.

## Going back to stock

```sh
cd ../gamer-firebreak
uv run firebreak stock --device cannoli
```

This puts the stock 8349 system, boot image and bootloader back on both slots from the OTA, with
readback verification, and selects slot A. It works from TWRP, from rooted Fire OS and from a Dot
that shows nothing on USB. TWRP and the rooted bootloaders go with it: afterwards the Dot is
Amazon's own, and the only way back in is the bootloader's USB loader over the wires — which is
why they stay the real safety net. The Dot's data is not touched, so this port's files under
`/data` stay with nothing to start them. A Dot on firmware older than 8349 is asked for the one-way
upgrade first, as in the install. It ran on one Dot on 2026-12-01: slot A held
Amazon's images again, compared with the OTA's, and the Dot came up in stock Fire OS.

## Troubleshooting

Two things that used to be separate fixes are now part of the install. Each has run on a Dot only
in its older, manual form; in the install they have not run yet.

### A Dot on firmware older than 8349

A Dot on any build older than 8349 cannot boot the rooted system: its TEE, SCP and MCUPM predate
it. gamer-firebreak sees this from the recovery it just installed, asks once — the upgrade is one-way,
the same commitment an Amazon update to 8349 makes — writes the nine volumes from the pinned OTA
with readback verification, and goes on with the install. A Dot already on 8349 is asked nothing
([#216][i216] has the history).

### The light ring stays dark

The 2022 launch boot loader (BL2) never starts the 8349 LED co-processor, so nothing ever owns the
ring: dark, or an endless boot swirl. gamer-firebreak compares the four `brhgptlk_0..3` partitions — raw
MTD, not UBI — with 8349's and writes only those that differ, asking first: after that upgrade,
and during the install that follows it, so a Dot brought to 8349 by an earlier route, whose ring
was dark, gets them there. The step runs only in an install: on a Dot that is rooted already,
`unlock` stops with "is rooted" and writes nothing.

### Ring dark although the LED chip works: the ring's co-processor does not answer

Seen on Dots installed by an older route that did not rewrite the early boot loader. The ring never lights in normal use, although the LED chip works: writing the brightness and colour files of one LED under `/sys/class/leds/` (for example `is31fl3246:ledmod_0/`) lights it. Three places show the same fault:

- The settings page log (System, Log) says `light ring live: cannot write the LED manager's slot (I/O error), tries again in 2 s`.
- `logcat` shows `mpcClient_init:Send fail: -2` and `aceLedMgr_init failed -2`, then `LedMgr not initialized` every 2 s.
- `dmesg` shows `scp_ipidev IPI 3 timeout`.

That is the ring's co-processor (SCP) not answering the LED manager; the LED chip and hassmic are not the cause. A quiet log is not proof of a healthy unit: the lines appear when the ring software starts, and a log read before it was restarted once showed none of them on the units we checked. The cause we verified, on one unit: its SCP and power-management images already matched 8349 in both slots, but all four early-loader copies (`brhgptlk_0..3`) were still the 2022 launch loader, because the recipe it was installed with had not included that step. After the four copies were rewritten with the matching 8349 loader, the kernel logged the SCP as ready at boot, none of the three lines came back (a deliberate restart of the ring software also started cleanly), and the ring lit. Two more units show the same three lines; we have not compared their loader copies or images yet. This is the case the installer's loader step above does not reach: on a Dot that is rooted already it writes nothing. Issue #271 reports a different cause for the same signs (the loader already 8349, the SCP and power-management images still the 2022 ones). This section is about a ring that never lights; a ring that lights and then freezes is a different fault.

### The layer is refused

gamer-firebreak stops before it touches the Echo, naming the file: *not a ZIP archive* (the download did
not finish or is not the layer), *no overlay.json*, or *the layer is not one gamer-firebreak can read*,
which a layer is that *names no Fire OS build*: one packed before its manifest named the build it was made
for, so take a newer release's. Download it again from [the releases][releases]. A layer that is read but does not fit the image
— *the image already has …* for a file of the stock image it would replace — is one made for
another image or another gamer-firebreak: use the layer of the release you took the rest from.

### The image does not fit its volume

The stock `system_a` volume holds 131,088,384 bytes; the rooted image with this port is about
125 MB, read without a Dot on 2026-12-01. Should a later port outgrow it, gamer-firebreak stops with
*Repacked system image exceeds its UBI volume* before anything is written, and no layer is to be
had for that port until it is smaller.

## How the port runs

The port keeps the stock kernel (5.4.86), Amazon's mixer, Pryon wake word engine and DSP firmware
(source identity `cannoli8349-037875a37199e1c67784b51c`). It installs as `INSTALL=cannoli-ubi`: the
files and the SELinux policy have to go straight into the SquashFS image — the ext4 installer the
other models use refuses this device — and `/system` gets a writable OverlayFS on `/data`, mounted
early in boot by `prepare.sh`. gamer-firebreak puts them there when it makes the image, from the layer;
nothing is written to the image afterwards. The satellite starts from storage and mixer readiness
instead of Alexa's launch flag, which lockdown clears; rooted stock keeps upstream automatic updates
disabled.

Tested on the two units, with the port baked in by the OS builder: cold-boot persistence, enforcing
microphone capture, Wi-Fi (with a DHCP `INFORM6` fix) kept out of power save, phone setup, Home
Assistant adoption, push updates, adb over Wi-Fi, Music Assistant, announcements, the buttons, the
light sensor, Wi-Fi motion, the wake word and echo cancellation in a room, and the ring — the
stock ring after the BL2 step above, Home Assistant's light, settings-page designs and the ring
live, frame by frame ([PLAN.md](../../PLAN.md) has the log). The image gamer-firebreak makes from the
same stock with a layer holds the same files with the same modes and labels, and the same policy
rules, as that one did, and it booted on a Dot on 2026-12-01 with this port running. Bluetooth
audio from a phone works (a user's Dot 5, issue #309: an iPhone over AAC, 19 minutes with a pause,
no dropouts). Open: playing to a Bluetooth speaker, the volume curve (the Dot 2's stands in),
a run of the guided setup on a Dot.

Updates never touch the read-only system image, so a broken update cannot brick the Echo. If a
new version works but cuts the Echo off the network, the Echo steps back by itself: after two
boots in a row in which nothing reached it — Home Assistant, the settings page, Music Assistant or
a push update — it goes back one step, to the version before, and each version it steps away from
is never installed again. Home Assistant simply being down counts too: after a power cut that
outlives two boots, the Echo steps back, so expect that after an outage. A broken update means
pulling the plug a few times, not opening the Echo ([the design](../../PLAN.md)). The system image
itself rarely needs reflashing again — only when a release says so in
[CHANGELOG.md](../../CHANGELOG.md); one made from a layer carries the version the layer was packed
from.

## Reference: the boot chain and the unlock

| Stage | Where | What |
|---|---|---|
| preloader | `brhgptlk`-adjacent, not in the OTA | exposes a USB serial (0E8D:2000) that accepts a D7 upload / D5 jump of an image to 0x200000 — no exploit needed |
| BL2/LK | `brhgptlk_0..3` | verifies the `uboot` partition FIT (RSA-PSS, `key-fit`, the key sits in an FDT inside BL2 at 0x353E8) |
| U-Boot | `uboot_a`/`uboot_b` | **2019.04-g71f44a240c** (built 2026-04-07), a FIT itself; AArch64, loads 0x44E00000; `mtk_boot` = `ubi read … ${boot_partition}; bootm …#conf-1`; Volume-Up hook is patched in by the builder |
| kernel | `boot_a`/`boot_b` | signed FIT, `sha256,rsa2048`, key `fireos-production`, one config per board rev (`cannoli-hvt`, `cannoli-evt-aluminum`, …, plus `cannoli-*-recovery` with a ramdisk) |

CVE-2026-46728 lives here: U-Boot's `fit_config_check_sig()` reads the `hashed-nodes` hint from
the FIT being verified (attacker-controlled, itself unsigned) — confirmed in the disassembly at
0x44E2FB90 (`fdt_getprop(fit, noffset, "hashed-nodes", …)`), strings `Can't get hashed-nodes
property` / `hashed-nodes property must be null-terminated`. The BL2→uboot check falls to the same
flaw. gamer-firebreak's `shadow()` (`firebreak/cannoli_build.py`) weaponizes it: the stock `kernel-1` node moves into an
`archive/` subnode, the signature's `hashed-nodes` is repointed at the archive copy, and the
patched payload replaces the real node — the signed byte stream is unchanged, so **Amazon's stock
signature verifies over a fully patched U-Boot** (proved offline against the real key).

This is also the recovery story: the preloader's USB route needs no working system at all, so even
a Dot with both slots broken answers on the pads again — keep the wires on. The route is tested
end-to-end in its earlier form, with a bundle built on a PC (rooted slot A, recovery slot B,
Volume-Up entry), and lives in [gamer-firebreak], whose [cannoli guide][firebreak-guide] tells this same
story at full length; [twrp_device_amazon_cannoli] builds and publishes the four files gamer-firebreak
downloads besides the OTA: the recovery, the adb daemon, the policy tool and the volume helper.
The bundle builder of the earlier route, cannoli-os-builder, is retired: gamer-firebreak needs no
bundle. The pinned OTA is the one [FTVDB's 8349 record][firmware] names
(sha256 `a55e7223…f5996d9`); if you keep a copy, it and its unpacked parts sit under
`firmware/cannoli/` (git-ignored, never in the repository).

[gamer-firebreak]: https://github.com/Gamer92000/gamer-firebreak
[firebreak-guide]: https://github.com/Gamer92000/gamer-firebreak/blob/main/docs/cannoli.md
[releases]: https://github.com/Gamer92000/echo-dot-assist/releases
[i216]: https://github.com/Gamer92000/echo-dot-assist/issues/216
[firmware]: https://ftvdb.com/echo/firmware/com.amazon.cannoli.android.os/0bf96b3cd8fca30fdd12f61208e44d76-13323246980-fire-os-6-5-7-5-ns6575-8349-2026-10-27/
[twrp_device_amazon_cannoli]: https://github.com/Gamer92000/twrp_device_amazon_cannoli
