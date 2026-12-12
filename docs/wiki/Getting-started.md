# Getting started

What this project does to an Echo, what you need, and your first steps once it runs. New words are explained on
[Words used here](Words-used-here.md).

- [What it is](#what-it-is)
- [What you need](#what-you-need)
- [Installing](#installing)
- [Adding the Echo to Home Assistant](#adding-the-echo-to-home-assistant)
- [Your first request](#your-first-request)
- [The settings page](#the-settings-page)
- [Where to go next](#where-to-go-next)

## What it is

An Amazon Echo is good at hearing you: several microphones, Amazon's processing that cleans up your voice, and a wake
word engine that hears "Alexa" across the room and over music. This project keeps all of that and replaces only
Alexa. In its place runs **hassmic**, a small program that makes the Echo a voice satellite of
[Home Assistant](https://www.home-assistant.io/): you talk to the Echo, Home Assistant's assistant answers.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/overview-dark.svg">
  <img alt="Inside the Echo, Amazon's microphones, audio front end and wake word engine stay. hassmic replaces the Alexa client and talks to Home Assistant, Music Assistant and Bluetooth devices. A firewall keeps the Amazon cloud out." src="../img/overview-light.svg">
</picture>

- **Home Assistant finds the Echo by itself**, as an ESPHome device. No YAML, no add-on.
- **It never talks to Amazon.** A firewall on the Echo lets Amazon's programs reach only your own network.
- **It keeps what an Echo does**: timers, music, several Echos where only the nearest answers, Drop In between
  Echos, the light ring and buttons.
- **It adds what Home Assistant can use**: the buttons and the light ring in automations, sensors, a Bluetooth proxy.

> [!CAUTION]
> The install unlocks the Echo's bootloader and writes its system partition: it can leave the Echo unusable. The
> code was written with an AI and tried on one Echo of each model. Read the
> [README](../../README.md)'s warning before you start.

## What you need

- **A supported Echo.** [Supported Echos](../../README.md#supported-echos) lists them, each with its own page. The
  exact model and its firmware matter: an Echo Dot 3 from 2019–2020, or one with a clock, is a different model.
  **Never let the Echo update itself**: do not set it up with the Alexa app, and keep it off Wi-Fi until the install
  puts it there. Updates close the holes the unlock uses.
- **A Linux PC** with a USB port (Linux on the machine itself, or from a live USB stick; not a virtual machine). For
  an Echo that is unlocked already, Windows works too: [An Echo from Windows, step by step](../WINDOWS.md).
- **Home Assistant 2026.8 or later** with a working voice assistant (Assist): speech-to-text, a conversation agent
  and text-to-speech. Try it in the Home Assistant app first.
- **Wi-Fi** with a WPA2 password, or none, that reaches Home Assistant. No sign-in page, no company login.
- Optional: [Music Assistant](https://www.music-assistant.io/) for music.

## Installing

One guided setup, `scripts/setup.sh`, does it on your PC for most models. It walks you through each step, stops only
when you have to do something (plug a cable, unlock the Echo by hand, type the Wi-Fi password) and can be stopped
and started again. It wipes the Echo, so it asks you to type `yes` first.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/install-dark.svg">
  <img alt="The setup's steps: on your PC (tools, downloads, USB access), into the Echo (USB cable, unlock, stock firmware, root; this wipes it and is skipped on a rooted Echo), build (or GitHub's build), onto your network (lock down and join Wi-Fi, install). Then add it in Home Assistant." src="../img/install-light.svg">
</picture>

- **How to run it**: the README's [Install](../../README.md#install).
- **Your model's steps**, by hand and what to solder: its page in
  [Supported Echos](../../README.md#supported-echos).
- **When it does not go through**: [Install and setup](Install-and-setup.md).

## Adding the Echo to Home Assistant

1. Once the Echo is on your network, Home Assistant **discovers** it: a notification, or **Settings › Devices &
   services**, "Discovered". Press **Add**.
2. Home Assistant gives the Echo an **encryption key** for their connection. Nothing to type.
3. Home Assistant asks for the **voice assistant** the Echo should use, and a wake word. Pick your Assist pipeline.
4. **Give it a name.** The Echo calls itself after its model and the last six characters of its Wi-Fi hardware
   (MAC) address, for example "Echo Dot 3 5695c4". Rename it in Home Assistant ("Kitchen Echo"); that name is the
   one you see everywhere in Home Assistant.

Not found, or an error about the key: [Home Assistant connection](Home-Assistant-connection.md). Already set up and
moved to a new network: [Setting up from a phone](Setting-up-from-a-phone.md).

## Your first request

Say **"Alexa, what time is it?"**, in one breath. The light ring shows that the Echo listens (blue with a cyan
part), thinks (blue and cyan, spinning) and speaks (cyan), as a stock Echo does.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/ring-dark.svg">
  <img alt="Light ring: blue with cyan when listening, blue and cyan spinning when thinking, cyan when speaking, red when muted, orange spinning when not set up, purple for do not disturb, a blue chaser while phones can pair, a rainbow to identify the Echo." src="../img/ring-light.svg">
</picture>

- **The orange spinner** means the Echo is not set up with Home Assistant yet.
- **A red ring** means the microphones are off: press the microphone button on top.
- More on talking to it, and the one setting we recommend for everyone:
  [Talking to your Echo](Talking-to-your-Echo.md).

## The settings page

Most settings live on the Echo itself, on a web page: `http://<the Echo's address>:28931/`, or **Visit** on the
Echo's device page in Home Assistant. There is no password: the first time, the page asks the Echo, and you press
the **action button** (the one with the dot) to let this browser in.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/page-overview-dark.png">
  <img alt="The settings page's Overview: the Echo's name on the left with the menu (Voice, Wake word, Sound, Lights, Features, Plugins, Echos, Compare & copy, Models, System), and on the right the Home Assistant connection, the wake word engine, Wi-Fi, firmware, quick controls and features." src="img/settings/page-overview-light.png">
</picture>

A tour of every page, logging in, and copying settings between Echos: [Settings page](Settings-page.md).

## Where to go next

| You want to | Read |
|---|---|
| Talk to it with fewer misheard commands | [Talking to your Echo](Talking-to-your-Echo.md), [Wake words](Wake-words.md) |
| Use timers | [Timers](Timers.md) |
| Play music | [Music and volume](Music-and-volume.md) |
| Use several Echos | [Several Echos](Several-Echos.md) |
| Use the buttons and the ring in automations | [Buttons](Buttons.md), [Light ring](Light-ring.md) |
| See what Home Assistant gets | [In Home Assistant](In-Home-Assistant.md) |
| Keep it up to date | [Updates](Updates.md) |
| Fix something | [Troubleshooting](Troubleshooting.md) |
