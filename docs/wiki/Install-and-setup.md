# Install and setup

What to check before you install, how the guided setup works, and what to do when the install does not go through.
How to run it is in the README's [Install](../../README.md#install); each model's own steps, by hand too, are on its
page ([supported Echos](../../README.md#supported-echos)).

> [!TIP]
> **The short version.** Keep the Echo off Wi-Fi and away from the Alexa app, use a Linux PC (not a virtual machine),
> and run `scripts/setup.sh`. If it stops, run it again: it carries on where it left off.

- [Before you start](#before-you-start)
- [The unlock](#the-unlock)
- [The guided setup](#the-guided-setup)
- [The firmware file](#the-firmware-file)
- [Afterwards](#afterwards)
- [What each model's page covers](#what-each-models-page-covers)
- [When something goes wrong](#when-something-goes-wrong)

**Which models the guided setup covers:** `scripts/setup.sh` is one guided run for every model marked ✅ in the
README ([README › Install](../../README.md#install)). The [Echo Dot 5](../../devices/cannoli/README.md#the-guided-setup) and the
[Echo Dot 5 with clock](../../devices/cheesecake/README.md#the-guided-setup) each have a guided setup that is new and has
not run on a real Echo yet.

## Before you start

- **Is it a supported model?** The model number is on the bottom of the Echo. An Echo Dot 3 from 2019–2020 (C78MP8)
  or one with a clock (36EBT3) is another model, and not supported. Every Echo and its status:
  [devices/MODELS.md](../../devices/MODELS.md).
- **Never let the Echo update.** Do not set it up with the Alexa app, and keep it off Wi-Fi until the install puts it
  there. Every unlock uses a hole in Amazon's software, and updates close such holes. Which firmware versions still
  unlock is not tracked here.
- **A Linux PC, running on the machine itself**: not macOS, not a virtual machine or WSL, because the unlock needs
  direct USB. A live USB stick works; keep the repository on a drive, since the live session's own disk is RAM.
- **An Echo that is unlocked already** can be set up from Windows: [An Echo from Windows](../WINDOWS.md).
- **Home Assistant 2026.8 or later**, with a voice assistant that works (speech-to-text, a conversation agent,
  text-to-speech). Try it in the Home Assistant app first. Older versions cannot give the Echo its
  [encryption key](In-Home-Assistant.md#the-encryption-key).
- **Wi-Fi with a WPA2 password, or an open one**, that reaches Home Assistant. No company login and no sign-in page:
  [What the Echo can join](Network-and-Wi-Fi.md#what-the-echo-can-join).
- **Free disk space and the tools**: the README's [Requirements](../../README.md#requirements) list them. The setup
  offers to install what is missing.

## The unlock

Getting into the Echo is [R0rt1z2](https://github.com/R0rt1z2)'s work, not this project's. He asks that his unlock
and boot-root are only ever run by hand, as his XDA thread for the model says, never from an installer or a script.
So the setup shows you the thread, waits, and checks the Echo afterwards.

The Echo Dot 5 (with or without clock), Dot 4 and Echo 4 are rooted another way, with gamer-firebreak, Gamer92000's unofficial fork of [firebreak](https://github.com/bboe/firebreak)
([Echo Dot 5](../../devices/cannoli/README.md), [Echo Dot 5 with clock](../../devices/cheesecake/README.md), [Echo Dot 4](../../devices/brownie/README.md),
[Echo 4](../../devices/laser/README.md)): ask about it there.

If the unlock gets stuck, or the setup does not see that it went through: see
[When something goes wrong](#when-something-goes-wrong).

## The guided setup

- **You can stop at any time.** Ctrl-C is safe. Run `scripts/setup.sh` again and it carries on where it left off.
- **Already rooted on the right firmware?** The setup offers a shortcut: no unlock, no wipe.
- **Nothing to compile:** on a commit GitHub has built (every push to `main` and `release`), the setup takes that
  build, checked against the project's key. On a commit of your own it builds, which needs the Android NDK (about
  1 GB).
- **Its options:**

  | Option | What it does |
  |---|---|
  | `--from <step>` | Skips ahead to that step. |
  | `--dry-run` | Shows every command without running one. |
  | `--restart` | Starts over, for the next Echo, without asking. |

## The firmware file

The setup asks for one download, the Echo's firmware: Amazon's own file. It waits for it in `~/Downloads`.

- It takes only that exact file. Save it under the name it has, do not rename it, and let the download finish.
- The model's page names the version. Each model needs exactly that one.

## Afterwards

- **Back up `secrets/update.key`.** The setup made it, in the folder you ran it from. It signs the updates you push
  from your PC, and opens adb over Wi-Fi without Home Assistant ([adb over Wi-Fi](Advanced.md#adb-over-wi-fi)).
  Without it no update can be pushed from your PC; online updates and **Debug access** on the settings page still
  work.
- **Add the Echo in Home Assistant.** Home Assistant discovers it: add it, pick an Assist pipeline, say "Alexa". If
  it does not: [Home Assistant connection](Home-Assistant-connection.md).
- **Name it.** The Echo names itself after its model and the end of its network address ("Echo Dot 3 5695c4"). Give
  it your own name in Home Assistant ([The name](Settings-page.md#the-name)).
- **The next Echo:** run `scripts/setup.sh` again. Once an Echo is set up, it asks whether you are setting up
  another one: answer yes and it starts over for the new Echo. Downloads, the build and the Wi-Fi details are kept.
  If the Echo you set up is still plugged in, it asks you to unplug it first.
  `scripts/setup.sh --restart` does the same without asking. To give the new Echo the first one's settings, export
  them on the first one's settings page ([Export and import](Settings-page.md#export-and-import)); the install step
  asks for the file, or pass it as `--preset hassmic-settings.conf`.

## What each model's page covers

Some models have troubleshooting of their own, for problems that only happen there:

- [Echo Show 5 (checkers)](../../devices/checkers/README.md#troubleshooting): every reboot lands in fastboot, a boot
  fails after flashing, logs from the boot loader.
- [Echo Dot 5 (cannoli)](../../devices/cannoli/README.md#troubleshooting): firmware older than 8349, the light ring
  stays dark, the layer is refused, the image does not fit.
- [Echo Dot 5 with clock (cheesecake)](../../devices/cheesecake/README.md#troubleshooting): the firmware it came with
  in 2022, the light ring or the clock stays dark, the layer is refused.
- [Echo Dot 4 (brownie)](../../devices/brownie/README.md#troubleshooting): the layer is refused, the Dot is rooted
  already, not in TWRP where expected.
- [Echo 4 (laser)](../../devices/laser/README.md#troubleshooting): the layer is refused, the Echo is rooted already or
  had this port before, not in TWRP where expected. Where the guided setup stops, and why:
  [its section](../../devices/laser/README.md#the-guided-setup).

## When something goes wrong

### The unlock gets stuck

The tool stops, the Echo sits in its boot loader or in fastboot, or the exploit does not take. Ask in the model's XDA
thread, linked from its page, with what the Echo did and the tool's output as it is. This project cannot help with
the unlock itself.

### The unlock went through, and the setup does not see it

That is ours. Open an issue with the
[install form](https://github.com/Gamer92000/echo-dot-assist/issues/new?template=install.yml) and the setup's log.

### A step failed

The setup shows why and offers to try again. The full output is in `build/<codename>/setup.log`, where `<codename>`
is your model's short name from the README's [table](../../README.md#supported-echos) (`donut` for the Echo Dot 3, for
instance). Send that file with an issue.

### The setup stopped, or you closed the window

Run `scripts/setup.sh` again: it carries on where it left off.

### Setting up from Windows went wrong

The table in [Something went wrong](../WINDOWS.md#something-went-wrong).

### The setup waits for the firmware file

It takes only the exact file the model's page names, under the name it was downloaded with, and only once the
download has finished: see [The firmware file](#the-firmware-file).
