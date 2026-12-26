# echo-dot-assist

**Turn an old Amazon Echo into a Home Assistant voice satellite that never talks to Amazon.**

The Echo keeps what it is good at: Amazon's microphone processing and wake word engine, so it still hears you across
the room and over its own music. Only Alexa goes. In its place runs `hassmic`, a small daemon that Home Assistant finds
as an ESPHome device, with no YAML and no add-on.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/overview-dark.svg">
  <img alt="Inside the Echo, Amazon's microphones, audio front end and wake word engine stay. hassmic replaces the Alexa client and talks to Home Assistant, Music Assistant and Bluetooth devices. A firewall keeps the Amazon cloud out." src="docs/img/overview-light.svg">
</picture>

> [!CAUTION]
> **Vibecoded, unaudited, your risk.** Code, notes and docs were written by an AI (Claude) in conversation with the
> author, and tried on one Echo of each model. The install unlocks the bootloader and writes the system partition: it
> can brick the Echo. A mistake in the firewall or the updates could leave it online or open on your network. Read
> what you run. No warranty, no support.

## Supported Echos

|    | Echo                         | Model  | Codename                                 | Way in                                           |
|----|------------------------------|--------|------------------------------------------|--------------------------------------------------|
| ✅ | Echo Dot 3rd gen (2018)      | D9N29T | [`donut`](devices/donut/README.md)       | open the case, wires on test pads                |
| ✅ | Echo Dot 2nd gen (2016)      | RS03QR | [`biscuit`](devices/biscuit/README.md)   | micro-USB, no soldering                          |
| ✅ | Echo 2nd gen (2017)          | XC56PY | [`radar`](devices/radar/README.md)       | open the case, solder USB to the amplifier board |
| ✅ | Echo Show 5 1st gen (2019)   | H23K37 | [`checkers`](devices/checkers/README.md) | micro-USB, no soldering; the ring as a band on screen |
| ✅ | Echo Show 8 1st gen (2019)   | C7H6N3 | [`crown`](devices/crown/README.md)       | micro-USB, no soldering; as checkers |
| ✅ | Echo Show 5 2nd gen (2021)   | C76N8S | [`cronos`](devices/cronos/README.md)     | micro-USB, no soldering; as checkers |
| ✅ | Echo Show 8 2nd gen (2021)   | A8H3N2 | [`athena`](devices/athena/README.md)     | micro-USB, no soldering (a serial-port unlock); the ring as a band on screen |
| ✅ | Echo Input (2018)            | C1125P | [`cupcake`](devices/cupcake/README.md)   | micro-USB, no soldering; no speaker (jack or Bluetooth), one LED |
| 🚧 | Echo Dot 5th gen (2022)      | C2N6L4 | [`cannoli`](devices/cannoli/README.md)   | open the case, solder USB to test pads; `firebreak unlock --device cannoli --overlay` roots it with this port on it, nothing to build — not yet run on a Dot in that shape |
| 🚧 | Echo Dot 4th gen (2020)      | B7W64E | [`brownie`](devices/brownie/README.md)   | as the Echo Dot 5: test pads, `firebreak unlock --device brownie --overlay`; the port runs on one Echo Dot 4, put there by that command from stock and set up from a phone into Home Assistant; voice not tried there yet |
| 🚧 | Echo Dot 4th gen with clock (2020) | B7W644 | [`ganache`](devices/ganache/README.md) | open the case, solder USB to test pads; `firebreak unlock --device ganache --overlay hassmic-ganache-overlay.zip` roots it with this port on it, nothing to build — runs on one unit (2026-12-22, Fire OS 8349), Home Assistant connected, wake word "Alexa" and a voice turn working; the clock display is driven by hassmic's `segclock.c` (runs on that unit since 2026-12-25); `stock` and the other five builds not run yet, no guided setup |
| 🚧 | Echo 4th gen (2020)          | L4S3RE | [`laser`](devices/laser/README.md)       | open the case, solder USB to test pads; as the Echo Dot 5: `firebreak unlock --device laser --overlay`, nothing to build; the port runs on one Echo 4 — put there by the route gamer-firebreak had before, and rooted again by this route with the layer on 2026-12-17, from which the port ran and reached Home Assistant; voice not yet asked of the layer's copy, and there is no guided setup; Thread and Zigbee radio |
| 🚧 | Echo Pop (2023)              | C2H4R9 | [`churro`](devices/churro/README.md)     | runs on one churro (Fire OS 6.5.7.5/8349, 2026-12-25): cannoli's platform (MT8519, kernel 5.4.86, NAND, UBI, `INSTALL=cannoli-ubi`), a 5-LED ACS ring, TAS5805m amplifier primary with MAX98396 alternate; unlocked and rooted by gamer-firebreak's `unlock --device churro --overlay hassmic-churro-overlay.zip` (repacked Dot 5 TWRP in slot B); the layer mounted, hassmic running in `u:r:hassmic:s0` under Enforcing, self test passed and audio capture working; Home Assistant connected and voice working (2026-12-26); `stock` and the other five builds not run yet; the light sensor, speaker gain and calls unconfirmed |

Each model needs exactly the firmware its page names (`donut`: Fire OS 6574.1 only). A Dot 3 from 2019–2020 (C78MP8) or
with a clock (36EBT3) is another model, and not supported. Every other Echo, and which are being worked on:
[all models](devices/MODELS.md); how to add one: [`devices/`](devices/README.md).
✅ works, tried on one Echo of that model · 🧪 untested: builds and installs on paper, never run on a device · 🚧 works, but manual install only (no guided setup)

> [!IMPORTANT]
> **Getting into the Echo is [R0rt1z2](https://github.com/R0rt1z2)'s work, not this project's.** Every model above
> unlocks with their exploits for MediaTek's chips ([amonet](https://github.com/R0rt1z2/amonet),
> [kamakiri](https://github.com/R0rt1z2/kamakiri), saiyaku), their bootloader payload
> [kaeru](https://github.com/R0rt1z2/kaeru) and TWRP as they ported it to each model, and their XDA threads walk
> through the unlock and root. Without them none of this would run on an Echo.
> The unlock and boot-root you do by hand, as the model's thread says: R0rt1z2 asks that they are never run from an
> installer or a script, so the setup sends you to the thread, waits, and checks the Echo before it goes on.

## What you get

|                                         | Stock Alexa                    | With hassmic                                          |
|-----------------------------------------|--------------------------------|-------------------------------------------------------|
| Voice assistant                         | Alexa, in Amazon's cloud       | Home Assistant Assist                                 |
| Hears you across the room, over music   | ✅                             | ✅ the same front end                                 |
| Wake words                              | Alexa, Echo, Computer, …       | the same, or [any microWakeWord or openWakeWord model](https://github.com/Gamer92000/echo-dot-assist/wiki/Wake-words) |
| Only the nearest Echo answers           | ✅ decided in the cloud        | ✅ decided on your network                            |
| Timers, announcements, follow-ups       | ✅                             | ✅                                                    |
| Drop In between Echos                   | ✅ through Amazon              | ✅ [on your network](https://github.com/Gamer92000/echo-dot-assist/wiki/Drop-In)           |
| Hands-free for your phone's calls       | –                              | ✅ [over Bluetooth](https://github.com/Gamer92000/echo-dot-assist/wiki/Phone-calls) |
| Multiroom music                         | Amazon speaker groups          | [Music Assistant](https://github.com/Gamer92000/echo-dot-assist/wiki/Music-and-volume) (Sendspin)     |
| Bluetooth speaker for your phone        | SBC                            | SBC, AAC, aptX, aptX HD                               |
| Plays on a Bluetooth speaker            | ✅                             | ✅                                                    |
| Bluetooth proxy for Home Assistant      | –                              | ✅                                                    |
| Do not disturb, equalizer, ring brightness | Alexa app                   | [entities in Home Assistant](https://github.com/Gamer92000/echo-dot-assist/wiki/In-Home-Assistant) |
| Buttons and light ring in automations   | –                              | [an event and a light in Home Assistant](https://github.com/Gamer92000/echo-dot-assist/wiki/Buttons) |
| Light ring animations of your own       | –                              | [drawn on the settings page](https://github.com/Gamer92000/echo-dot-assist/wiki/Light-ring-designs), for each of the Echo's |
| Echo Show: your words, the reply and timers on screen | Alexa's screens | [large letters over the screen](https://github.com/Gamer92000/echo-dot-assist/wiki/Echo-Show), experimental |
| Louder speaker (Echo Dot 2, Echo 2, Echo Dot 3) | –                      | [up to +12 dB](https://github.com/Gamer92000/echo-dot-assist/wiki/Music-and-volume#speaker-gain-louder-than-full-volume) on the settings page (Echo Dot 3: +2 dB) |
| Sound detection (smoke alarm, glass, …) | Alexa Guard, checked in the cloud | [on the Echo](https://github.com/Gamer92000/echo-dot-assist/wiki/Sensors#sound-detection), less reliable |
| Whisper detection                       | answers in a whisper           | [a sensor](https://github.com/Gamer92000/echo-dot-assist/wiki/Sensors#whisper-detection) for your conversation agent |
| Motion sensor                           | –                              | [from the Wi-Fi signal](https://github.com/Gamer92000/echo-dot-assist/wiki/Sensors#wi-fi-motion), experimental |
| Wi-Fi setup from a phone                | Alexa app                      | [Home Assistant app](https://github.com/Gamer92000/echo-dot-assist/wiki/Setting-up-from-a-phone) |
| Talks to Amazon                         | always                         | **never** (firewalled)                                |
| Updates                                 | from Amazon, automatic         | [signed](#updating): from your PC, or from Home Assistant |

The table is for the ESPHome mode (the default). The Echo can be a Wyoming satellite instead: voice, wake word,
buttons and Music Assistant work, most of the rest does not ([details](https://github.com/Gamer92000/echo-dot-assist/wiki/Advanced#esphome-or-wyoming)).

## On the Echo

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/buttons-dark.svg">
  <img alt="The buttons: action (talk, pause, stop an alarm, cancel; approve a login; hold 10 s for a factory reset), volume up and down (10 % steps; both held 2 s pairs Echos), microphone off (hardware mute), and your voice." src="docs/img/buttons-light.svg">
</picture>

The light ring speaks stock Alexa's language, unless you [draw your own](https://github.com/Gamer92000/echo-dot-assist/wiki/Light-ring-designs):

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/ring-dark.svg">
  <img alt="Light ring: blue with cyan when listening, blue and cyan spinning when thinking, cyan when speaking, red when muted, orange spinning when not set up, purple for do not disturb, a blue chaser while phones can pair, a rainbow to identify the Echo." src="docs/img/ring-light.svg">
</picture>

With several Echos, all of them hear you, but only one answers. They settle it among themselves, without Home
Assistant and without a cloud; nothing to set up ([how](https://github.com/Gamer92000/echo-dot-assist/wiki/Several-Echos)).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arbitration-dark.svg">
  <img alt="Three Echos in kitchen, living room and hall. Someone in the living room says Alexa; that Echo heard it clearest and answers, the other two stay quiet. They compare over the network in a split second." src="docs/img/arbitration-light.svg">
</picture>

Everything else is set on the Echo's own **settings page**, `http://<echo-ip>:28931/` ("Visit" on its device page in
Home Assistant): every setting with what it does, the features to switch on and the entities each adds, your Echos side
by side to copy settings and wake words between them, the log. A press of the action button lets your browser in. [More](https://github.com/Gamer92000/echo-dot-assist/wiki/Settings-page).

## Requirements

- A [supported Echo](#supported-echos), and a USB way into it (its page says what: a cable, or wires). **The older
  its firmware, the likelier the unlock works**: every unlock uses a hole in Amazon's software, and updates close such
  holes. Which versions still unlock is not tracked here, and an unlock that does not take can leave the Echo
  unusable. Never let the Echo update: do not set it up with the Alexa app, and keep it off Wi-Fi until the install
  puts it there.
- A **Linux PC**, running Linux on the machine itself (not macOS, not a VM or WSL: the unlock needs direct USB; a live
  USB stick works), with `adb`, `fastboot`, `python3`, `make`, `unzip`, `debugfs` (e2fsprogs), and free disk:
  about 7 GB for an Echo Show (a 16 GB stick), under 1 GB for the others, 5 GB more to build here instead of taking
  GitHub's build (8 for an Echo Input); an Echo Dot 5 needs nothing built, only gamer-firebreak's cache, under 1 GB
  ([its page](devices/cannoli/README.md#what-you-need)); an Echo 4 as much, and about 3 GB more for the gigabyte
  images gamer-firebreak keeps in its cache and for its backup of the Echo's slot A
  ([its page](devices/laser/README.md#what-you-need)). On a live USB stick
  the session's own disk is RAM: keep the repository on a drive.
  The setup offers to install what is missing. An Echo that is **unlocked already** (by hand, as its XDA thread
  says) can also be set up from **Windows**: Git Bash (Git for Windows, with its `unzip` and `curl`), `adb`
  (platform-tools) and `python3`.
- **Home Assistant** 2026.8 or later with a working Assist pipeline (speech to text, conversation agent, text to
  speech). Try it in the app first. Older versions cannot give the Echo its encryption key, and then do not set its clock
  ([The encryption key](https://github.com/Gamer92000/echo-dot-assist/wiki/In-Home-Assistant#the-encryption-key)). Optional: Music Assistant (tested with 2.10.4).
- **Wi-Fi** with a WPA2 password or none (no captive portal, no enterprise login) that reaches Home Assistant.

## Install

```sh
scripts/setup.sh
```

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/install-dark.svg">
  <img alt="The setup's steps: on your PC (tools, downloads, USB access), into the Echo (USB cable, unlock, stock firmware, root; this wipes it and is skipped on a rooted Echo), build (or GitHub's build), onto your network (lock down and join Wi-Fi, install). Then add it in Home Assistant." src="docs/img/install-light.svg">
</picture>

One guided run for every supported model. It does everything itself but the unlock, which you do by hand as the
model's XDA thread says (it shows you the thread and checks the Echo afterwards), and stops only when you have to act:
download a file (it picks it up from `~/Downloads`), plug a cable or solder, unlock, type the Wi-Fi password. It wipes the
Echo, so it asks for a typed `yes` first.

- **Stopped?** Ctrl-C any time; the next run continues where it left off. When a step fails it shows why and offers to
  try again (full output in `build/<codename>/setup.log`).
- **Nothing to compile** on a commit GitHub has built (every push to `main` and `release`): the setup takes that build,
  checked against the project's key, and skips the 1 GB Android NDK.
- **Already rooted** on the right firmware? It offers a shortcut: no unlock, no wipe.
- **Windows**: run `scripts/setup.sh` in Git Bash, with GitHub's build of a published commit. It takes an Echo
  unlocked already (on adb, in Fire OS or TWRP) and does everything after the unlock. **New to command lines? [An Echo
  from Windows, step by step](docs/WINDOWS.md)**, every command to paste and what each step asks of you.
- **More Echos**: run `scripts/setup.sh` again; after a finished setup it asks whether this is the next Echo and starts
  over for it (`--restart` does the same without asking). `--preset hassmic-settings.conf` gives it the settings
  exported from another.
- `--dry-run` shows every command without running one; `--from <step>` skips ahead.
- **Back up `secrets/update.key`**, made by the setup: it signs your updates and opens adb over Wi-Fi without Home
  Assistant.

The steps by hand, and what to solder: each model's page in [Supported Echos](#supported-echos).

Once the Echo is on your network, Home Assistant discovers it: add it, pick an Assist pipeline, say "Alexa". The Echo
names itself after its model and MAC address ("Echo Dot 3 5695c4"); give it your name in Home Assistant.

## Updating

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/update-dark.svg">
  <img alt="An update comes from your PC (signed with your key) or from Home Assistant (a GitHub release, signed with the release key). Root checks the signature: a bad one is refused. The new version starts and tests itself within 30 seconds; if it passes it is kept for good, if it fails the Echo falls back to the last copy that worked." src="docs/img/update-light.svg">
</picture>

- **Online, installed from Home Assistant**: pick a channel under "Online updates" on the Echo's settings page. `release` gets releases (the
  `release` branch), `beta` also every build of `main` that changes the Echo's software, `off` (the default) nothing.
  The Echo's firmware entity then shows new versions and installs them. ESPHome mode only. The Echo downloads them
  itself, so it needs internet access to GitHub; the page checks that before it takes a channel. A mirror on your
  network, or a fork's releases on Forgejo or Gitea: [where software comes from](https://github.com/Gamer92000/echo-dot-assist/wiki/Updates#where-software-comes-from).
- **From your PC**: `git pull`, then `scripts/ota-push.sh <echo-ip>` (it remembers the address). It builds, or takes
  that commit's build from GitHub as the setup does, signs with your `secrets/update.key` and pushes over Wi-Fi
  (TCP 28929).

Either way a broken update cannot strand the Echo: until a new version has passed its self test, the Echo falls back
to the last one that worked. What changed: [CHANGELOG.md](CHANGELOG.md). What online updates trust:
[security](docs/SECURITY.md#updates).

## When something is wrong

The settings page's **Log** (System page) shows what the Echo did; over adb it is
`adb shell tail -30 /data/local/hassmic/boot.log`. Lines start with UTC once the Echo has the time from Home Assistant
(the page shows your time zone), `boot+<seconds>` before that: behind the firewall only Home Assistant sets the clock,
on connecting and every 6 hours.

<details>
<summary><b>The wake word and the button do nothing</b></summary>

Most likely no connection to Home Assistant; the Echo does not show that yet. In the log, `wake: ALEXA type=2` means it
heard you, `client connected` / `voice assistant: subscribed` means Home Assistant is there. Nothing after the last
`client disconnected`: check the Echo's address (`adb shell ifconfig wlan0`), that Home Assistant reaches it (TCP
26053) and the Echo reaches Home Assistant (8123). Keep exactly one Wi-Fi profile on the Echo.
</details>

<details>
<summary><b>No sound from replies or music</b></summary>

The Echo fetches every reply, announcement and `play_media` from the URL Home Assistant or Music Assistant gives it.
Home Assistant builds it from its internal URL (Settings › System › Network), or its LAN IP. The Echo must resolve
that name (DNS from DHCP; `.local` works) and reach the address: on a network without internet, a URL inside it. The log says what
failed (`net: cannot ...`). No button sounds either? Check the volume.
</details>

<details>
<summary><b>An update installs, but the old version comes back</b></summary>

The log says `== update ... installed`, then `hassmic <old version>` and `the self test that passed was another
build's`: a test build from the setup or `scripts/deploy.sh` is left in `/data/local/hassmic/hassmic` and runs in place
of the installed one. Since 2026-11-28 the Echo removes it by itself at the next update. Before that:
`adb shell rm /data/local/hassmic/hassmic`, then `adb shell reboot`.
</details>

<details>
<summary><b>"Invalid encryption key" in Home Assistant</b></summary>

After a reset of the Echo, or when something else set a key first:

`scripts/adb-wifi.sh <echo-ip>`, then `adb shell rm /data/local/hassmic/state/api_key`, reboot the Echo, delete the
device in Home Assistant and add it again.
</details>

More symptoms and their answers, and why some things cannot be fixed for good:
[the wiki](https://github.com/Gamer92000/echo-dot-assist/wiki/Troubleshooting). Open issues and measurements:
[PLAN.md](PLAN.md).

## Undo it

- **For now**: `adb shell rm /data/local/hassmic/hassmic.conf`, reboot. A stock, unregistered Echo, which updates itself
  if it gets internet.
- **For good**: `scripts/install-system.sh --uninstall`. On the Echo Shows this also wipes the Echo's data, which
  Amazon's apps need to start again: it starts at Amazon's setup.
- **All of it**: reflash the stock firmware from TWRP, step 1 of the model's page (cannoli: its
  page's [Going back to stock](devices/cannoli/README.md#going-back-to-stock)).
- **Start over** but keep the install: [factory reset](https://github.com/Gamer92000/echo-dot-assist/wiki/Reset-and-undo#factory-reset) (hold the action button 10 s).

## Security

No cloud: the firewall lets Amazon's programs reach only your local network, and firmware updates never get out. The
link to Home Assistant is encrypted with a key Home Assistant sets; until you add the Echo, anyone on the network can connect.
The settings page lets in only browsers you approved with the action button. adb is closed over Wi-Fi. Updates
install only with a valid signature. The whole model, including what it does not protect against:
[docs/SECURITY.md](docs/SECURITY.md).

## More

- [The wiki](https://github.com/Gamer92000/echo-dot-assist/wiki): the user guide. Every feature and setting,
  troubleshooting by symptom, and why things work as they do (made from [docs/wiki/](docs/wiki/)).
- [DEVELOPMENT.md](DEVELOPMENT.md): how it works, building, tests, contributing.
- [docs/](docs/): what was found taking the Echo apart.

## Licence

[MIT](LICENSE), for everything written here. `src/third_party/` keeps its own licences, stated in each file: monocypher
(BSD-2-Clause OR CC0-1.0), `dr_flac.h` (public domain or MIT-0), `minimp3.h` (CC0-1.0), `rnnoise/` (BSD-3-Clause,
`COPYING` beside it), `freeaptx.c`/`.h` (LGPL-2.1-or-later, `COPYING.LGPL-2.1`; linked statically, and everything needed to rebuild and
relink it is in this repository), `mbedtls/` (Apache-2.0 OR GPL-2.0-or-later, `LICENSE` beside it), `qrcodegen/` (MIT). `wakealign/` is CC BY 4.0 (its README); `geo/` is made from Natural Earth's public
domain borders.

The Echo 4's radio programs are not all ours ([NOTICE](NOTICE) has each one's notices): `src/gprcp/` is ot-qorvo's
GP712 platform for OpenThread (BSD-3-Clause, The OpenThread Authors, each file's header kept; ours are `timed.c`,
`glibc_shim.c` and the edits to `radio.c`, `system.c`, `openthread-core-gp712-config.h` and `CMakeLists.txt`). The
`gprcp` it builds links OpenThread and mbedTLS, and statically Qorvo's `libQorvoGP712_ftd.a`, which is fetched at
build time, never in this repository, under [Qorvo's EULA](https://github.com/Qorvo/qpg-openthread/blob/2762d55db1d218be57f251a8c8eafbb1938c36a7/Qorvo_EULA.txt)
(use only with Qorvo's chips, which the Echo 4's GP712 is): Copyright (c) 2017-2021, Qorvo Inc., a line `gprcp` also
carries in itself (`gprcp --notice`); Zig links musl and its compiler_rt into it (MIT). `otbr-agent` and `ot-ctl` are
ot-br-posix with the options and patches of `scripts/otbr-build.sh`: OpenThread (BSD-3-Clause) with its tcplp
(BSD, much of it FreeBSD's), mbedTLS (Apache-2.0 OR GPL-2.0-or-later), cJSON and cpp-httplib (MIT), and the NDK's
libc++ (Apache-2.0 with LLVM Exceptions, older parts MIT).

[NOTICE](NOTICE) is what every model's programs contain of others' work, with the notices their licences ask to go
with the binaries; each update bundle and install carries it as `NOTICE` beside them, cut to its model's parts
(`scripts/notice.py`).

Nothing of Amazon's is in this repository or covered by this licence: firmware, libraries and wake word models come
from your own device and stay Amazon's. Not affiliated with or endorsed by Amazon, Home Assistant or Music Assistant;
"Alexa" and "Echo" are Amazon's trademarks.
