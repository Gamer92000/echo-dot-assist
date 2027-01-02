# Advanced

For when you are at home with `adb` and a shell: the Echo's configuration file, adb over Wi-Fi, and Wyoming in place
of ESPHome. Nothing here is needed for everyday use; the [settings page](Settings-page.md) has everything else.

- [hassmic.conf](#hassmicconf)
- [adb over Wi-Fi](#adb-over-wi-fi)
- [ESPHome or Wyoming](#esphome-or-wyoming)
- [Echo Dot 5 development](#echo-dot-5-development)
- [When something goes wrong](#when-something-goes-wrong)

## hassmic.conf

One file on the Echo, `/data/local/hassmic/hassmic.conf`, is read at boot. The install writes it; you only change it
for the rare things below. It belongs to root and must stay readable by everyone (mode 644). Without it, the Echo
runs as a stock Echo.

To change it, edit it over adb and reboot:

```sh
adb pull /data/local/hassmic/hassmic.conf
# edit hassmic.conf on your PC
adb push hassmic.conf /data/local/hassmic/hassmic.conf
adb shell chmod 644 /data/local/hassmic/hassmic.conf
adb reboot
```

What it holds:

```sh
PROTO=esphome               # or wyoming (port 16700)
ARGS=""                     # extra options, below
#MODE=stock-online          # temporary: stock Alexa online without updates, see the model's install page
#ADB_WIFI=1                 # leave adb over Wi-Fi open, see below
#PLUGINS=0                  # no plugins at all
```

| Line | What it does |
|---|---|
| `PROTO` | How the Echo talks to Home Assistant: `esphome` (default) or `wyoming`. See [ESPHome or Wyoming](#esphome-or-wyoming). |
| `ARGS` | Extra options, in the table below. |
| `MODE=stock-online` | For now only: stock Alexa online, without updates. Your model's install page says when you need it. |
| `ADB_WIFI=1` | Leaves adb over Wi-Fi open for good: [adb over Wi-Fi](#adb-over-wi-fi). |
| `PLUGINS=0` | No plugins at all: [Plugins](Plugins.md). |

Options for `ARGS`, several separated by spaces (`ARGS="-E -L"`):

| Option | What it does |
|---|---|
| `-W 0` | No settings page (port 28931). |
| `-m <pryon.manifest>` | The wake word model to start with (the path of an Amazon model's `pryon.manifest`), until one is picked in Home Assistant. |
| `-w remote` | The wake word is heard by Home Assistant, not by the Echo: the Echo streams the microphone to it all the time. The same as the engine "Home Assistant" on the settings page, which then cannot change the engine. |
| `-E` | None of the Echo's own sounds: the wake sound, and the tones of the action button, the microphones, the volume and Bluetooth. Identify and calls still sound. |
| `-D` | Wyoming only: the microphone keeps streaming while a reply plays, for a realtime agent (such as hermes-talk's Echo surface). The echo canceller keeps the reply out. A wake word during the reply, the Echo's or Home Assistant's (`-w remote`), leaves the reply to that agent while it has the microphone. Once it has closed the microphone (`transcript`, as Home Assistant does before each reply), the Echo's own wake word ends the reply and listens again, as without `-D`. "Stop" after the wake word and the action button end the reply, and the agent is told (`played`): its next reply is heard once it sends a new `audio-start`. |
| `-L` | Leave the light ring alone. |
| `-V` | Leave the volume buttons alone. |
| `-z 0` | No Sendspin player (Music Assistant). |
| `-a 0` | No arbitration with other Echos (UDP 28930), and so no Drop In. |
| `-i 0` | No Drop In (UDP 28932). |
| `-B` | No Bluetooth. |
| `-p <port>` | Another port for Home Assistant's connection (26053 for ESPHome, 16700 for Wyoming by default). The Echo's firewall only lets in TCP ports 16384 to 32767, so pick one there. |

## adb over Wi-Fi

adb on an unlocked Echo is a root shell that asks for no password or key. So over Wi-Fi it is closed; over USB it
always works. Three ways to open it over Wi-Fi:

| Way | When to use it |
|---|---|
| **Debug access** on the settings page | Everyday troubleshooting. Open for 30 minutes. |
| **`scripts/adb-wifi.sh <echo-ip>`** on your PC | When the settings page or Home Assistant cannot help. Open for 30 minutes. |
| **`ADB_WIFI=1`** in `hassmic.conf` | Development. Open for good. |

Once it is open: `adb connect <echo-ip>:5555`.

> [!WARNING]
> While adb over Wi-Fi is open, anyone on your network has a root shell on the Echo. Open it only for
> troubleshooting.

### Debug access on the settings page

1. On the settings page, go to **System › When something is wrong › Debug access** and press **Open**.
2. Press the action button on the Echo. Opening needs the press even from an approved browser. While the button is
   for adb, the row says "a press opens adb" with the seconds left.
3. `adb connect <echo-ip>:5555`.

It closes after 30 minutes, when you press **Close now**, and at every reboot. If a login waits for the button at that
moment, the page says so and asks nothing of you: only one thing waits for the button at a time
([Logging in](Settings-page.md#logging-in)).

### adb-wifi.sh from your PC

`scripts/adb-wifi.sh <echo-ip>`, on the PC you installed from. It proves who you are with your `secrets/update.key`
(made by the guided setup) instead of through Home Assistant. That makes it the way in when:

- the Echo is not added to Home Assistant yet, or lost its key,
- it runs Wyoming,
- or Home Assistant is down.

It needs hassmic running on the Echo.

### ADB_WIFI=1

`ADB_WIFI=1` in [hassmic.conf](#hassmicconf) keeps adb over Wi-Fi open until you take the line out again, which needs
no reboot. It is for development, and the only way with `MODE=stock-online`.

The log (`boot.log`) says each time adb opens and closes. If hassmic does not run, or the update key is lost, only USB
is left.

## ESPHome or Wyoming

The Echo talks to Home Assistant as an ESPHome device by default. `PROTO=wyoming` in [hassmic.conf](#hassmicconf)
makes it a Wyoming satellite instead (port 16700). ESPHome does much more:

| | ESPHome (default) | Wyoming |
|---|---|---|
| Voice, wake word on the Echo or in Home Assistant, interrupting a reply | ✅ | ✅ |
| Interrupting a reply with Home Assistant's wake word | ✅ | ❌ (the button) |
| Buttons, light ring, hardware mute | ✅ | ✅ |
| Music Assistant (Sendspin) | ✅ | ✅ |
| Only the nearest Echo answers | ✅ | ❌ |
| Drop In between Echos | ✅ | ❌ |
| Timers, announcements, follow-up questions, media player | ✅ | ❌ |
| Settings and sensors as entities | ✅ | ❌ |
| Bluetooth from phones | ✅ pairing from Home Assistant | phones paired already |
| Playing on a Bluetooth speaker | ✅ | keeps one already set up |
| Bluetooth proxy, sound detection, whisper detection, Wi-Fi motion | ✅ | ❌ |
| Encrypted link | ✅ key set by Home Assistant | ❌ plain TCP |
| Online updates | ✅ | ❌ pushed from your PC only |
| Settings page, setup from a phone, factory reset | ✅ | ✅ |

### The ESPHome version on the device page

Home Assistant shows the Echo's firmware as, for example, "2026.12.03.091530 (ESPHome 2026.11.2)".

- **The first number is hassmic's** version.
- **The second is not ESPHome code on the Echo.** hassmic has none: it speaks ESPHome's protocol, written anew for
  the Echo. The number is the newest ESPHome release whose protocol hassmic speaks in full (API 1.19 at the moment).
- It moves with ESPHome's releases for as long as their protocol stays the same, and past a change once hassmic has
  caught up with it.
- What ESPHome improves in its own firmware (the Bluetooth stack of its ESP32 boards, its media components) is for
  those boards. None of it would reach an Echo, whatever the number says.

## Echo Dot 5 development

The Echo Dot 5 (cannoli) is installed another way than the other Dots: gamer-firebreak, Gamer92000's unofficial fork of [firebreak](https://github.com/bboe/firebreak), roots it with this project's
layer baked in, as [its page](../../devices/cannoli/README.md) says. The guided setup for it is new and has not run on a real Echo
Dot 5 yet. The Echo Dot 5 with clock ([its page](../../devices/cheesecake/README.md)), the Echo Dot 4 ([its page](../../devices/brownie/README.md))
and the Echo 4 ([its page](../../devices/laser/README.md)) go the same way. The guided setup for the one with clock has not run on a real Echo
yet either; those for the Dot 4 and the Echo 4 have. The work
still open on them is tracked in [PLAN.md](../../PLAN.md).

## When something goes wrong

### `FAILED busy ...` from adb-wifi.sh

From `scripts/adb-wifi.sh` (or `scripts/ota-push.sh`): the Echo's update port was busy at that moment. Either your
PC's address already had its two connections there, or all the port's places were taken. Run it again. If it stays,
another machine on your network keeps the port busy.

### adb connect is refused

- **Is it open?** Debug access closes after 30 minutes and at every reboot. Open it again.
- **Does hassmic run?** Both Debug access and `adb-wifi.sh` need it. If it does not, or the update key is lost, only
  USB is left.
