# In Home Assistant

What your Echo looks like in Home Assistant: the entities it always has, the ones a feature adds when you switch
it on, the encryption key, where its clock and time zone come from, and the Bluetooth proxy. If the Echo does not
show up or stops answering, see [Home Assistant connection](Home-Assistant-connection.md).

> [!TIP]
> **The short version.** The Echo is an ESPHome device to Home Assistant. Add it once (Home Assistant usually finds
> it by itself), pick an Assist pipeline on its device page, and you are done. Use **Home Assistant 2026.8 or
> later**: it gives the Echo its encryption key by itself, and the Echo's clock follows from that.

- [What is always there](#what-is-always-there)
- [Features: more entities when you want them](#features-more-entities-when-you-want-them)
- [Settings that are on the settings page only](#settings-that-are-on-the-settings-page-only)
- [The encryption key](#the-encryption-key)
- [Time and time zone](#time-and-time-zone)
- [Bluetooth proxy](#bluetooth-proxy)
- [When something goes wrong](#when-something-goes-wrong)

## What is always there

These entities are on the Echo's device page whatever you switch on or off (some only on the Echos that have the
part they need, as the table says).

| Entity | What it shows or does |
|---|---|
| **Assistant**, **Wake word** (and **Assistant 2**, **Wake word 2**) | Home Assistant's own selects for a voice satellite: which Assist pipeline, and which wake word. A second wake word starts its own assistant. See [Wake words](Wake-words.md#two-wake-words). |
| **Media player** | Plays replies (text-to-speech) and whatever `media_player.play_media` sends it. Its volume is the Echo's volume, the music's one if you use [separate volumes](Music-and-volume.md). |
| **Mute** | No microphone audio leaves the Echo, not even when Home Assistant asks to continue a conversation. An announcement still plays. |
| **Do not disturb** | Announcements from Home Assistant are dropped. The ring flashes purple when you switch it on. |
| **Wake sound** | A select: Off, On or Automatic (no tone when you go straight on after the wake word). Off keeps the sound you chose. See [The wake sound](Talking-to-your-Echo.md#the-wake-sound). It was a switch until 2026-12-07. |
| **Equalizer** (bass, mid, treble) | −6 to +6 dB each. Amazon's own equalizer, on everything the Echo plays. |
| **LED auto brightness**, **LED brightness** | Setting a level holds the ring at that level and switches auto brightness off. On an Echo Show: the brightness of the light band, with no automatic. |
| **Clock display**, **Clock brightness**, **Clock auto brightness**, **Clock face**, **12-hour clock**, **Timers on the clock**, the action `clock_show` | Echo Dot with clock only: what its display shows and how bright it is. See [Light ring](Light-ring.md#echo-dot-with-clock-the-clock-display). |
| **Adaptive brightness**, **Screen brightness**, **Adaptive brightness adjustment** | Echo Show only: the screen's backlight. See [Echo Show](Echo-Show.md#brightness). |
| **Android font size**, **Android color correction**, **Android color inversion**, **Android high contrast text** | Echo Show only: Android's display accessibility settings. See [Echo Show](Echo-Show.md#accessibility). |
| **Timer ringing**, **Ringing timers** | On from a timer's end until its ring is over; the names of the ringing timers (a diagnostic entity). See [Timers](Timers.md). |
| **Stop ringing** | A button: ends a ringing timer and nothing else. |
| **Next timer**, **Next timer name**, **Next timer length** | The running timer that ends first: when it ends (a timestamp), its name, and the length it was set for (in seconds). Unknown while no timer runs. |
| **Button** | An event for each press and each 1-second hold of the action button and the volume buttons. See [Buttons](Buttons.md). |
| **Light ring** | A light: colour, brightness, effects. The Echo's own lights (listening, mute, timers) always go first. See [Light ring](Light-ring.md). |
| **Light ring fill**, **Light ring rotation**, the action `light_ring_leds` | A share of the ring lit (a timer's progress, a battery), where it starts, and each LED its own colour. On the Echos with a ring, once the Echo has its LED-by-LED animations installed, or with Light ring live on. See [Light ring](Light-ring.md#a-share-of-the-ring-fill). |
| **Firmware** | An update entity. See [Updates](Updates.md). |
| **Identify**, **Restart**, **Factory reset** | Buttons. Identify makes the Echo show itself (a rainbow on the ring and a sound). Restart reboots the Echo. Factory reset: see [Reset and undo](Reset-and-undo.md#factory-reset). |
| **Web UI address** | A diagnostic entity: the address of the Echo's [settings page](Settings-page.md). |
| **Sendspin pairing token** | A diagnostic entity, disabled by default. It has no state until Home Assistant has given the Echo its [encryption key](#the-encryption-key). With Home Assistant 2026.11 and Music Assistant 2.10.9 or later, Music Assistant gets the token through Home Assistant by itself; see [Music and volume](Music-and-volume.md). |
| **Wake word engine** | A problem sensor, only while a [plugin](Plugins.md#a-plugin-as-the-wake-word-engine) is the wake word engine: on while that plugin does not listen. |
| **Built-in microWakeWord is deprecated: move to its plugin** | A problem sensor, only while the built-in microWakeWord is the wake word engine. See [Wake words](Wake-words.md#microwakeword-built-in-deprecated). |

## Features: more entities when you want them

Some things are optional. You switch them on the settings page: on the **Features** page, unless the table names
another page. While a feature is
on, its entities are in Home Assistant; switch it off and they are removed there. Home Assistant reconnects to the
Echo for a moment each time you switch one.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/page-features-dark.png">
  <img alt="The Features page of the settings page: a card for each feature with a switch, such as Sound detection, Whisper detection, Wake word events, Request and reply text and Wi-Fi signal." src="img/settings/page-features-light.png">
</picture>

A feature only shows on Echos that can do it: the table says which.

| Feature (and where to switch it) | Default | What Home Assistant gets |
|---|---|---|
| **Wake word arbitration with other Echos** (Echos page) | on | "Arbitration peers". See [Several Echos](Several-Echos.md). |
| **Sound detection** | off | "Sound", an event. See [Sensors](Sensors.md#sound-detection). |
| **Whisper detection** (where Amazon's whisper model is installed) | on | "Last request whispered". See [Sensors](Sensors.md#whisper-detection). |
| **Wake word events** | off | "Wake word", an event. See [below](#wake-word-events). |
| **Plugins** (Plugins page) | off | "Plugin", an event: `installed`, `updated`, `removed`, `synced`. See [Plugins](Plugins.md). |
| **Request and reply text** | off | "Last heard" and "Last reply". See [below](#request-and-reply-text). |
| **Light ring live** (Lights page, **Live from Home Assistant**) | off | "Light ring LED 1" to "12", the select "Light ring design", and four actions. See [Light ring](Light-ring.md#light-ring-live). |
| **Wi-Fi motion (experimental)** | off | A motion sensor and its sensitivity. See [Sensors](Sensors.md#wi-fi-motion). |
| **Light sensor** | off | "Illuminance". See [Sensors](Sensors.md#light-sensor). |
| **Wi-Fi signal** | off | "Wi-Fi signal", a diagnostic entity. See [Sensors](Sensors.md#wi-fi-signal). |
| **Ultrasound motion** (Echo 4, Echo Dot 4 and 5) | off | A motion sensor, its range and sensitivity. See [Sensors](Sensors.md#ultrasound-motion). |
| **Ambient temperature** (Echo 4, Echo Dot 5 with or without clock) | off | "Ambient temperature". See [Sensors](Sensors.md#ambient-temperature). |
| **Audio jack** (every Echo with a 3.5 mm jack: all but the Echo Dot 5, with or without clock) | off | "Audio jack", a plug sensor. See [Sensors](Sensors.md#audio-jack). |
| **Bluetooth proxy** | on | No entities: Home Assistant's Bluetooth scanner for this Echo. See [below](#bluetooth-proxy). |
| **Bluetooth audio from phones** (Music & Bluetooth page) | on | "Bluetooth pairing" and the button "Disconnect phones". See [Music from a phone](Music-from-a-phone.md). |
| **Play on a Bluetooth speaker** (Music & Bluetooth page) | off | "Bluetooth speaker search", "Play on Bluetooth speaker", "Bluetooth speaker", "Bluetooth speaker delay". See [Bluetooth speaker](Bluetooth-speaker.md). |
| **Drop In** | on | "Drop In", "Drop In with", "End Drop In", "Drop In result", and the action `drop_in`. See [Drop In](Drop-In.md#in-home-assistant). |
| **Phone calls over Bluetooth** | off | "Phone call", "Phone caller", "Phone", "Phone call waiting", the buttons "Answer phone call", "End phone call", "Take the phone call here", "Switch phone call", and the action `phone_call`. See [Phone calls](Phone-calls.md#in-home-assistant). |
| **Separate volumes** (Sound page, Volume card) | off | "Assistant volume", "Sounds volume", "Timer volume", "Call volume", each while it has a volume of its own (calls: with Drop In). See [Music and volume](Music-and-volume.md). |

### Wake word events

An event entity "Wake word" that fires each time this Echo hears its wake word. Its type says what came of it:

| Type | What happened |
|---|---|
| `detected` | The Echo took the wake word and started listening. |
| `near_miss` | Amazon's wake word engine heard something close, but did not wake. None with microWakeWord. |
| `answered_elsewhere` | Another Echo or satellite answered it. |
| `no_speech` | The Echo woke, then nothing was said. |
| `rejected` | Home Assistant's own wake word check did not hear the word (see [When Home Assistant checks the wake word itself](Talking-to-your-Echo.md#when-home-assistant-checks-the-wake-word-itself)). |

- A `detected` followed by `no_speech` or `rejected` is a false wake: count those to see how often the Echo wakes
  by mistake.
- Nothing fires while the Echo is muted.
- Near misses can come often while the TV plays, and each one is an entry in Home Assistant's history.

### Request and reply text

Two text sensors: **Last heard** (what speech-to-text understood) and **Last reply** (what the assistant answered).
For a dashboard beside the Echo, or an automation on a word it keeps mishearing.

- Both are cleared when a request starts, so saying the same thing twice still counts as a change.
- Home Assistant keeps at most 255 characters per state: a longer reply ends in "…".
- While this is on, every request and reply goes into Home Assistant's history.
- ESPHome only.

## Settings that are on the settings page only

Most settings are on the [settings page](Settings-page.md) only. Those that Home Assistant has too carry a small
Home Assistant icon beside their name there. Among those Home Assistant does not have:

| Setting | Where | Default | More |
|---|---|---|---|
| **Mic level**: how loud your speech reaches the voice assistant, −35 to −15 dBFS; the Echo adjusts its gain to match | Voice › Microphone | −26 dBFS | [Talking to your Echo](Talking-to-your-Echo.md#when-something-goes-wrong) |
| **Noise reduction**: Low, Medium and High take the background down by up to 6, 9 or 12 dB, in what the voice assistant gets | Voice › Microphone | off | [Talking to your Echo](Talking-to-your-Echo.md#when-something-goes-wrong) |
| **Wake sound removal** (experimental) | Voice › Wake sound | off | [Wake sound removal](Talking-to-your-Echo.md#wake-sound-removal) |
| **Wake word in the request** | Voice › Requests | off | [Wake word in the request](Talking-to-your-Echo.md#wake-word-in-the-request) |
| **End of request heard on the Echo** (experimental): Relaxed, Normal or Aggressive | Voice › Requests | off | [When a request ends](Talking-to-your-Echo.md#when-a-request-ends) |
| **Language you speak** | Wake word › How it hears you | automatic | [Wake words](Wake-words.md#the-language-you-speak) |
| **Learn how the wake word is said here** | Wake word › How it hears you | on | [Wake words](Wake-words.md#learning-your-home) |
| **Timers ring for**: 10 seconds to 10 minutes, or until stopped | Voice › Timers | 1 minute | [Timers](Timers.md) |
| **Timer sound**: Alexa's timer tone, its alarm tone, a beep, or a sound of your own | Voice › Timers | Alexa timer | [Timers](Timers.md) |
| **Bluetooth announcements** and **Announcement language** | Music & Bluetooth › Announcements | | [Music from a phone](Music-from-a-phone.md) |
| **Music Assistant without pairing**: off, only Sendspin servers paired with the token may play | Music & Bluetooth › Music Assistant | off | [Music and volume](Music-and-volume.md) |
| **Speaker gain**, **Music ducking**, **Even volume steps**, **Volume button step** | Sound | | [Music and volume](Music-and-volume.md) |
| **Check HTTPS certificates** | System › This Echo | on | [Home Assistant on HTTPS](Music-and-volume.md#home-assistant-on-https) |
| **Online updates** (the channel) | System › This Echo | off | [Updates](Updates.md) |
| **Debug access** (adb over Wi-Fi) | System › When something is wrong | | [adb over Wi-Fi](Advanced.md#adb-over-wi-fi) |
| Chip temperature and CPU usage | Overview, as tiles | | |

## The encryption key

Home Assistant gives the Echo its encryption key by itself, the first time it connects. From then on the connection
is encrypted, and only Home Assistant gets in.

That needs **Home Assistant 2026.8 or later**, which sends the key over an encrypted connection. Older versions
send it in the clear, where anyone on your network could read it, so the Echo refuses it
([issue #310](https://github.com/Gamer92000/echo-dot-assist/issues/310)). Voice works all the same, but without the
key:

- the connection stays unencrypted, and anyone on your network can connect to the Echo;
- Home Assistant's time does not set the Echo's clock: only an encrypted connection may move it, because the clock
  decides which certificates count. So online updates, the plugin index and "Download from Amazon" fail with
  certificates that are "not yet valid";
- plugins' switches and actions, and the Sendspin pairing token, wait for the key.

**How you notice:** every page of the settings page says "Home Assistant could not give this Echo its encryption
key", and the log says `encryption: key change refused (plaintext connection)`.

**What to do:**

1. **Update Home Assistant.** It gives the Echo the key the next time it connects. That is all.
2. Meanwhile, [Time from the internet](#time-from-the-internet) can set the Echo's clock.
3. Or set a key yourself, with adb (over USB, or [over Wi-Fi](Advanced.md#adb-over-wi-fi)). On your PC:

   ```sh
   KEY=$(python3 -c 'import base64, os; print(base64.b64encode(os.urandom(32)).decode())'); echo "$KEY"
   adb shell "cd /data/local/hassmic/state && echo '$KEY' > api_key && chown \$(stat -c %u:%g .) api_key && chmod 600 api_key && reboot"
   ```

   The first line makes a random key and prints it; the second puts it on the Echo and restarts it. Then delete the
   device in Home Assistant and add it again with that key: as discovered, or by hand with ESPHome, the Echo's IP
   address and port 26053.

## Time and time zone

The Echo takes both its time and its time zone from Home Assistant: when Home Assistant connects, and again every
6 hours. Only over the encrypted connection, so not before Home Assistant has given it its
[encryption key](#the-encryption-key). Change Home Assistant's time zone and the Echo follows within those 6 hours,
or at once when Home Assistant reconnects.

**How the Echo finds the zone's name.** Home Assistant tells the Echo only the zone's rule (the offset from UTC and
when summer time starts and ends), not its name. Several zones share each rule, so the Echo picks one from its own
time zone data:

1. **The country your home is in.** The Echo reads the location of Home Assistant's Home zone, like any other
   state, and keeps only the country, never the coordinates. In Germany it then picks Europe/Berlin, not
   Europe/Amsterdam, which has the same time.
2. **The country your Wi-Fi router says it is in**, when the home is within about 3 km of a border, or Home
   Assistant has no location.
3. **Neither**: it keeps a zone that was set on it before. Without one, it takes any zone with the right time, whose
   name may be another country's. Such a guess never sets the [language you speak](Wake-words.md#the-language-you-speak).

The log stays in UTC whatever the zone.

### Time from the internet

**System › Time › Time from the internet**, off by default.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--time-dark.png">
  <img alt="The Time card on the settings page: Clock (Set by Home Assistant), the Time from the internet switch, and Time server (pool.ntp.org, the default) with a Change button." src="img/settings/card-system--time-light.png">
</picture>

**Why it is there.** An Echo Dot has no battery for its clock. After a power cut it starts at 1970, and only Home
Assistant sets it again, over ESPHome, once it has given the Echo its key. Over Wyoming, or while Home Assistant
cannot reach the Echo, nothing does. Until then every certificate looks "not yet valid", and these fail:

- online updates and the plugin index;
- "Download from Amazon";
- `https://` media, and Music Assistant over `https://` or `wss://`.

The log then stamps its lines with seconds since start (`boot+...`) instead of the time.

**What it does.** Switched on, the Echo asks an NTP server (a time server on the internet or your network) for the
time whenever Home Assistant has not given it since the Echo started, and again every 6 hours. Home Assistant's
time always wins: once it came, nothing else is asked.

- **Time server** says which server: `pool.ntp.org` by default, or your router on a network kept off the internet.
  A host name or an IPv4 address. It goes into the settings file and Compare & copy together with the switch.
- The Echo needs UDP port 123 to that server.
- NTP has no signature: someone between the Echo and the server can set its clock wrong
  ([SECURITY.md](../SECURITY.md) has the detail).

The **Clock** row in the same card says who set the time. While nobody has, two minutes after the Echo started,
every page of the settings page shows a red warning with what does not work and a link to the switch.

## Bluetooth proxy

The Echo works as a Bluetooth proxy for Home Assistant, like an ESPHome `bluetooth_proxy` with `active: true`:
Home Assistant hears Bluetooth devices near the Echo (sensors, trackers) and can connect to them.

- **Scanning**, and **up to 3 connections** at a time.
- **Pairing**: "Just Works" only (devices that pair without a PIN).
- **While a phone plays music** over Bluetooth, the proxy stops scanning: the radio cannot do both without the
  music stuttering.
- **While Home Assistant talks to a connected device** (a desk moving, a lock), scanning pauses too, until a second
  after the last request, for about 30 seconds at a time (then it scans for 3 seconds).
- **Response time**: connected devices get the short link ESPHome's proxy asks for (about 10 ms; a device that asks
  for a link of its own gets that one). An exchange took about 25 ms, measured with a PC as the device (not yet
  with a desk).

**Switching it off.** It is on by default. **Features › Bluetooth proxy** switches it off: the Echo then tells Home
Assistant it is no proxy, so Home Assistant sets up no scanner for it, and the Echo stops scanning and refuses
connections. Disabling the Echo's Bluetooth entries in Home Assistant is not enough: the proxy is not an entity,
and the advertisements keep coming.

With the proxy off, these keep working: Bluetooth audio from phones, the [Bluetooth speaker](Bluetooth-speaker.md),
and [setting up from a phone](Setting-up-from-a-phone.md).

## When something goes wrong

[Home Assistant connection](Home-Assistant-connection.md) has each problem with the connection, by what you see:

- [Home Assistant does not find the Echo](Home-Assistant-connection.md#home-assistant-does-not-find-the-echo)
- [The wake word and the button do nothing](Home-Assistant-connection.md#the-wake-word-and-the-button-do-nothing)
- [Invalid encryption key](Home-Assistant-connection.md#invalid-encryption-key)
- ["Home Assistant could not give this Echo its encryption key"](Home-Assistant-connection.md#home-assistant-could-not-give-this-echo-its-encryption-key)
- [The clock is wrong, certificates are "not yet valid"](Home-Assistant-connection.md#the-clock-is-wrong-certificates-are-not-yet-valid)
- [Unavailable after a new address](Home-Assistant-connection.md#unavailable-after-a-new-address)

### A feature's entities are missing

- Is the feature switched on, on the settings page? Off, its entities are removed from Home Assistant.
- Not every Echo has every feature: the row only shows on Echos that can do it (see the table in
  [Features](#features-more-entities-when-you-want-them)).
- Entities are ESPHome's: an Echo set to Wyoming ([ESPHome or Wyoming](Advanced.md#esphome-or-wyoming)) has none.

### Bluetooth devices still show up through the Echo

Disabling the Echo's entities is not enough: switch off **Features › Bluetooth proxy** ([above](#bluetooth-proxy)).
