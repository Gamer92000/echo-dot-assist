# Advanced

For when you are at home with `adb` and a shell: the Echo's configuration file, adb over Wi-Fi, and using Wyoming for voice
while Home Assistant manages the Echo over ESPHome. Nothing here is needed for everyday use; the [settings page](Settings-page.md) has everything else.

- [hassmic.conf](#hassmicconf)
- [adb over Wi-Fi](#adb-over-wi-fi)
- [ESPHome or Wyoming](#esphome-or-wyoming)
- [ESPHome with a Wyoming voice client](#esphome-with-a-wyoming-voice-client)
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
| `-w remote` | The wake word is heard by Home Assistant, not by the Echo: the Echo streams the microphone to it all the time. Wyoming inherits this choice unless you set `-y`. This fixes the primary wake mode in the configuration file. |
| `-y local` / `-y remote` | Select where Wyoming detects the wake word. `local` uses the Echo’s engine. With `remote`, the Echo streams the microphone to the Wyoming client for detection. |
| `-E` | None of the Echo's own sounds: the wake sound, and the tones of the action button, the microphones, the volume and Bluetooth. Identify and calls still sound. |
| `-D` | Wyoming only. Keep streaming the microphone during replies. While the client has the microphone, it decides when a wake word interrupts playback. After `transcript` closes the microphone, the Echo’s own wake word cuts the reply and starts a new request. |
| `-Y <ip[/mask]>` | With ESPHome, let one [Wyoming client](#esphome-with-a-wyoming-voice-client) from the specified IPv4 host or network take voice on port 16700. |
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
makes it a standalone Wyoming satellite (port 16700). To use both protocols on the same Echo, see
[ESPHome with a Wyoming voice client](#esphome-with-a-wyoming-voice-client). The table compares the two standalone configurations.

| | ESPHome (default) | Wyoming |
|---|---|---|
| Voice, wake word on the Echo or in Home Assistant, interrupting a reply | ✅ | ✅ |
| Interrupting a reply with Home Assistant's wake word | ✅ | ❌ (use the action button for turn-based replies) |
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

### ESPHome with a Wyoming voice client

Keep `PROTO=esphome` in `hassmic.conf`, set `ARGS` to one of the following, then restart the Echo.
`-Y` requires an IPv4 address, with an optional CIDR prefix length or contiguous dotted-quad netmask.

```sh
PROTO=esphome
ARGS="-Y 192.168.1.40 -D"
# ARGS="-Y 192.168.1.0/24 -D"
# ARGS="-Y 192.168.1.0/255.255.255.0 -D"
# ARGS="-Y 0.0.0.0/0 -D"  # any IPv4 client (also 0.0.0.0/0.0.0.0)
```

An address on its own matches one host. With a prefix or netmask, the address must have zero host bits.
For example, `192.168.1.0/24` is valid and `192.168.1.40/24` is rejected.

Home Assistant stays on ESPHome. The Wyoming client connects to the Echo on TCP 16700 and sends `run-satellite` when
ready. Once the current Assist turn or announcement finishes, the wake word and action button start Wyoming turns.
With remote wake, the Echo streams to the client for wake-word detection as soon as it owns voice.

To keep the Echo's on-device wake engine with ESPHome and let a Wyoming client start capture by itself, leave the
ESPHome wake engine set to Amazon and configure `ARGS="-Y 192.168.1.40 -D -y remote"`. The client sends
`run-satellite`, receives `run-pipeline` with `start_stage: wake` and microphone audio, then sends `detection` to
start a voice turn. The on-device wake engine resumes opening ESPHome turns when Wyoming pauses or disconnects.
Only the current voice owner receives the mic stream. `-y local` selects on-device detection for Wyoming even
when ESPHome is set to detect wake words in Home Assistant. With ESPHome management, an on-device wake can take
part in arbitration with paired Echos. The microWakeWord model page shows and selects the on-device word when
that engine is in use.
For standalone `PROTO=wyoming`, an explicit `-y` selects the wake mode of the only voice protocol from `ARGS`.
With `-y local` you can still switch between installed on-device engines in settings.

With `-D`, the Echo keeps sending 16 kHz mono PCM while it plays the client's response. Leave out `-D` for
turn-based Wyoming. Send the response as `audio-start`, `audio-chunk` and `audio-stop` events, using 16-bit PCM
at 8–48 kHz with one or two channels. `played` marks the end of playback and the turn ends unless another request
already started.

Sending `transcript` ends microphone capture even with `-D`. If your client needs the microphone through playback,
it should send `audio-start` and withhold `transcript` until capture should end.

**Interrupting duplex playback** works the same with standalone Wyoming and with `-Y -D`.

- A wake word during live capture leaves playback under the client's control. If the client has already
  sent `transcript`, as Home Assistant does before replying, a locally detected wake word cuts the reply
  and starts speech recognition again.
- The action button cuts the open stream and queued clips immediately, even before `audio-stop`.
  The Echo sends one `played` per interrupted clip, then one `run-pipeline` from `asr` to `tts`
  with `restart_on_end: false`. Remote wake needs no second wake word. While muted the button
  silences playback without opening the microphone.
- A locally recognized “stop” ends playback without requesting a new command.

Clients should retire the interrupted audio producer on `played` even if they have yet to send
`audio-stop`. The Echo ignores late chunks and stops until the next `audio-start`. Finish sending
any old audio before starting a new stream, since Wyoming has no clip ID on these messages.

With `-Y`, ESPHome clients subscribed only to states still receive the **Mute** switch state and **Button**
events during Wyoming playback. The Echo handles the press itself. Clients should avoid triggering a
second interruption from the Button event.

**Home Assistant announcements and media** can play between Wyoming turns. With `-y local`, the Echo
accepts announcements and direct media URLs over ESPHome while it waits for the wake word. The wake word
or action button interrupts playback and starts a Wyoming request. If both clients send audio at once,
the first keeps the speaker and the Echo declines the overlapping playback. A Wyoming `audio-start`
sent while ESPHome has the speaker or handover is pending receives an `audio-queue-full` error.
The client should only wait for `played` on accepted clips.

The Echo declines ESPHome playback during Wyoming capture, processing or playback. With remote wake,
it reserves the speaker even during mute so capture can resume immediately. To play an announcement
during remote wake or start an Assist conversation after an announcement, have the Wyoming client
send `pause-satellite` or disconnect first.

Wyoming carries audio in plaintext and has no authentication. Any reachable host with a matching IPv4 source
address can connect on TCP 16700 and take voice until it pauses or disconnects. A wider range gives more hosts
that access, and `0.0.0.0/0` removes the source-IP restriction. Use the Wyoming link on a network you trust.
The Echo still advertises ESPHome for discovery. If `-Y` is missing its value, hassmic prints usage and exits.
An invalid value is logged and ignored, so the primary service still starts. See [Security](../SECURITY.md#links).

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
