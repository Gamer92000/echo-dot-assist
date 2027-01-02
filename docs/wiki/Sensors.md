# Sensors

Your Echo can be more than a voice satellite: it can tell Home Assistant about sounds in the room, a whispered
request, motion, the temperature, the room's light, the Wi-Fi signal and whether a plug is in its audio jack. Each
is a feature you switch on, on the settings page's **Features** page; until you do, Home Assistant has no entity for
it. Everything happens on the Echo itself: nothing goes to Amazon.

> [!TIP]
> **The short version.** Open the settings page's **Features** page and switch on what you want. Home Assistant
> reconnects to the Echo for a moment and then has the new entities. All of these need ESPHome (not Wyoming).

| Sensor | Which Echos | What Home Assistant gets | Default |
|---|---|---|---|
| [Sound detection](#sound-detection) | every model so far (Amazon's model is in the firmware) | "Sound", an event | off |
| [Whisper detection](#whisper-detection) | every Echo that has Amazon's whisper model, which you download | "Last request whispered" | on, once the model is there |
| [Wi-Fi motion](#wi-fi-motion) | every model (experimental) | "Wi-Fi motion (experimental)", "Wi-Fi motion sensitivity (experimental)" | off |
| [Ultrasound motion](#ultrasound-motion) | Echo 4, Echo Dot 4, Echo Dot 5 (with or without clock) | "Ultrasound motion", "Ultrasound detection range", "Ultrasound detection sensitivity" | off |
| [Ambient temperature](#ambient-temperature) | Echo 4, Echo Dot 5 (with or without clock) | "Ambient temperature" | off |
| [Audio jack](#audio-jack) | every Echo with a 3.5 mm jack: all but the Echo Dot 5 (with or without clock) | "Audio jack" | off |
| [Light sensor](#light-sensor) | Echos with a light sensor | "Illuminance" | off |
| [Wi-Fi signal](#wi-fi-signal) | every model | "Wi-Fi signal" (diagnostic) | off |

A switch only shows on the settings page where the Echo can do it. The rest of what Home Assistant gets from the Echo
is on [In Home Assistant](In-Home-Assistant.md).

- [Sound detection](#sound-detection)
- [Whisper detection](#whisper-detection)
- [Wi-Fi motion](#wi-fi-motion)
- [Ultrasound motion](#ultrasound-motion)
- [Ambient temperature](#ambient-temperature)
- [Audio jack](#audio-jack)
- [Light sensor](#light-sensor)
- [Wi-Fi signal](#wi-fi-signal)
- [When something goes wrong](#when-something-goes-wrong)

## Sound detection

**Features › Sound detection**, off by default. The Echo runs Amazon's own Alexa Guard model beside the wake word,
and the "Sound" event entity fires with one of these types:

`smoke_or_co_alarm`, `glass_break`, `dog_bark`, `baby_cry`, `snoring`, `cough`, `water`, `beeping_appliance`

Use it in automations: "When Sound fires with `smoke_or_co_alarm`, send me a notification".

> [!WARNING]
> **A hint, not an alarm system**, and never a replacement for a smoke or CO detector. A stock Echo has Amazon's
> cloud check every hit before it tells anyone. That cannot be had without Amazon, so here every hit counts. In
> tests it took a barking dog, pouring water and a toilet flush for breaking glass, and a cough for a beeping
> appliance.

- **It is slow.** The model listens in 10-second windows, so an event comes up to 10 seconds late, and once per
  window while the sound goes on.
- **It is coarser than on a stock Echo.** Smoke alarms, smoke sirens and CO alarms score the same, so they are one
  event; so are coughs and running water. "Human presence" is left out: it fired on any talk, TV or knock.
- **No events while muted**, nor for a window in which the Echo itself played something.
- **Private**: everything happens on the Echo, only the event leaves it (a stock Echo uploads the recordings).
- **Cost**: about 13 % of one CPU core while it is on (measured on an Echo Dot 2).
- **The model**: the one in the Echo's firmware. Amazon's newest can replace it: "Download from Amazon" on the
  settings page's [Models](Settings-page.md#models) page, or `scripts/artifacts.sh` ("Other artifacts"). It scored the
  same so far.
- ESPHome only. How the model was worked out: [re-aed.md](../re-aed.md).

## Whisper detection

A stock Echo answers a whispered request in a whisper. Here the binary sensor **Last request whispered** tells your
conversation agent that you whispered, so it can answer quietly too.

**Getting the model.** It uses Amazon's whisper detector on the Echo, with a model only Amazon hands out:

- **"Download from Amazon"** on the settings page's [Models](Settings-page.md#models) page, or
- `scripts/artifacts.sh <echo-ip>` on your PC: "Other artifacts" › "Whisper detection". Over Wi-Fi, open
  [debug access](Advanced.md#adb-over-wi-fi) first.

The model stays through updates. Without it there is no sensor. Amazon does not hand this model to the Echo Show 5
(it refuses that device type); "Copy models" from an Echo Dot that has it is the way there, not yet tried on a Show.

**Features › Whisper detection** switches it on and off; it is on by default once the model is there.

**When it is set.** The sensor is set when you stop speaking, before speech-to-text has finished, so your agent's
prompt can read it. Each request first sets it to unknown: a request that is not scored (the wake word alone, a
cancelled one) never leaves the answer of the one before standing.

**Using it in your agent's prompt.** For example, in the instructions of an AI (LLM) conversation agent. The
template finds the sensor of whichever Echo you spoke to, so one prompt serves every Echo, whatever you named them:

```jinja
{%- set w = device_entities(llm_context.device_id) | select('search', '_last_request_whispered$') | first | default(none) %}
{%- if w and is_state(w, 'on') %}
The user whispered. Start your answer with the literal tag [whisper].
{%- endif %}
```

Replace `[whisper]` with the markup your text-to-speech understands; Piper has none.

> [!NOTE]
> The sensor is reliable; the language model is less so. It may forget the tag or put it somewhere else, and nothing
> on the Echo checks what it wrote. A missing tag means a normal answer; a misplaced one may be read out loud. Expect
> a whispered answer most of the time, not every time.

How well it works:

- In tests (Echo Dot 2, German, 1 to 2 metres away), whispered commands scored 984 to 999 out of 1000, spoken ones
  0 to 18, quiet ones too. Above 500 counts as whispered.
- On an Echo Dot 3 among five Echos, with "Alexa" whispered too: 890 to 993 whispered, 0 to 1 spoken.
- Saying the wake word normally and whispering the rest is fine: the detector hears what Home Assistant hears, from
  the end of the wake word on.
- Sounds without words (breathing, rustling) can score high, but only what was taken for a command is scored.
- It runs on the Echo, during your request only. ESPHome only. Background: [re-whisper.md](../re-whisper.md).

## Wi-Fi motion

**Features › Wi-Fi motion (experimental)**, off by default. A motion sensor without extra hardware: someone walking
between the Echo and your Wi-Fi router changes how strongly the Echo receives the router.

- **Wi-Fi motion (experimental)** goes on while that happens, and off 30 seconds after, like a PIR motion sensor.
- **Wi-Fi motion sensitivity (experimental)**, 1 to 10 (default 5), sets how much change counts. Higher catches
  more, with more false alarms.

It was tried in one flat for a few minutes and one night, where it mostly did what it should. What to expect:

- **Motion, not presence**: someone sitting still does not show.
- **Only between the Echo and the router**, also in the next room if the router is there. Movement elsewhere in the
  room may not show at all.
- **False alarms** from other Wi-Fi devices, doors, and people in the router's room. Try the sensitivity before you
  rely on it. On the Echo Dot 2 and Echo 2 also when the router changes speed (the Echo Dot 3, Echo Dot 5 and Echo
  Show 5 allow for that).
- **It does not use the microphones**: muting does not stop it.
- **On an Echo Show** it can keep the screen on and wake it: see
  [Motion and the screen](Echo-Show.md#motion-and-the-screen).
- **On the Echo 4, Echo Dot 4 and Echo Dot 5** the settings page points to [Ultrasound motion](#ultrasound-motion),
  which watches the room the Echo stands in. Wi-Fi motion sees what that does not: the way to the router, through
  walls. Both can be on.
- ESPHome only.

**How it works.** The Wi-Fi drivers do not report what this needs, so the Echo loads a kernel module of this
project's own. It is loaded only once you switch Wi-Fi motion on (within 10 seconds), and stays loaded until the
Echo restarts.

- Should loading it ever bring the Echo down, it is not loaded again after that restart until you switch Wi-Fi
  motion off and on (from the version of 2026-11-27 on).
- Where switching Wi-Fi off and on reloads the driver (the Echo Show 5 does that), the module hooks the new driver by
  itself (from the version of 2026-11-17 on, once the Echo restarted). Nobody has watched that happen on an Echo
  yet.
- Should no frame reach it for a minute, the sensor shows unknown and the log says why.

## Ultrasound motion

**Echo 4, Echo Dot 4 and Echo Dot 5 (with or without clock) only**: the Echos whose firmware has it. **Features › Ultrasound motion**, off
by default.

This is Amazon's own motion detection. The speaker plays a tone too high to hear, the microphones listen for its
echo, and Amazon's audio processing tells the Echo when something in the room moves. Switched on, Home Assistant has:

| Entity | What it is | Choices |
|---|---|---|
| **Ultrasound motion** | A motion sensor: on while something moves, off when nothing has for a while (Amazon's timing). | |
| **Ultrasound detection range** | How far from the Echo it looks. | Low, Medium, High (default High) |
| **Ultrasound detection sensitivity** | How small a movement counts. | Low, Medium, High (default Medium) |

- Unlike [Wi-Fi motion](#wi-fi-motion), it sees the room in front of the Echo, and nothing behind a wall.
- **Motion, not presence**: someone sitting still may not show.
- **Unknown** while the feature is off, while the microphones are off (it listens with them; on the Echo Dot 5
  nothing comes then anyway), or while the Echo's sensor service is not there.
- Should Amazon's sensor service restart, the sensor shows unknown for up to half a minute, then carries on.
- Tried on the Echo 4, the Echo Dot 4 and the Echo Dot 5, not yet on the one with clock. ESPHome only.

## Ambient temperature

**Echo 4 and Echo Dot 5 (with or without clock) only**: the Echos whose firmware has Amazon's temperature service. **Features › Ambient
temperature**, off by default.

Amazon's service reads the sensor on the Echo's top board every 15 seconds and takes out what the Echo adds itself:
the board's own heat, playback, how hard it works. Switched on, Home Assistant has **Ambient temperature**, a
temperature sensor in °C with one decimal.

- It is sent at once, then whenever it moves by a twentieth of a degree.
- **Unknown** while the feature is off, and while the service gives no reading (after a minute without one).
- Should the service restart, the sensor carries on by itself. The service itself then starts again from 0 °C and
  climbs back slowly: about an hour and a half on the Echo 4, half an hour on the Echo Dot 5. After a restart of
  the whole Echo it does not.
- Tried on both. ESPHome only.

## Audio jack

**Every Echo with a 3.5 mm jack**: every model this project runs on but the Echo Dot 5 (with or without clock). **Features › Audio jack**, off
by default.

Switched on, Home Assistant has **Audio jack**, a binary sensor of device class "plug": on while a plug is in, off
while none is. For automations, such as moving the music to another speaker when the cable comes out.

- On the Echo 4 a change is sent at once, on most others within a second.
- **It only reports.** The Echo's own audio system decides where the sound goes: with a plug in, the Echo plays
  through the jack, not its speaker, as it did before this project (seen on the Echo 4 and the Echo Dot 3), whether
  this is on or off.
- A stuck jack detector can be overridden with **Sound › Force built-in speaker**
  ([Music and volume](Music-and-volume.md#force-the-built-in-speaker)).
- Unknown while the feature is off. ESPHome only.

## Light sensor

**Echos with a light sensor** (the switch only shows on those). **Features › Light sensor**, off by default.

Switched on, Home Assistant has **Illuminance**: the room's light in lux, for automations.

- The value is smoothed over a few seconds, so a single wrong reading never reaches Home Assistant. A light switched
  on shows within about 3 seconds.
- A new value is sent when the light changes by a fifth (at least 2 lx). Smaller changes are sent every 10 minutes
  at most, so Illuminance does not fill Home Assistant's history.

- With it on, "LED brightness" in Home Assistant also follows the ring while auto brightness moves it. That puts an
  entry in Home Assistant's logbook every few minutes.
- Off, auto brightness works the same; Home Assistant only sees the levels you set.

## Wi-Fi signal

**Features › Wi-Fi signal**, off by default. Switched on, Home Assistant has **Wi-Fi signal**, a diagnostic entity
in dBm: how strong the Wi-Fi is at the Echo. For finding a better spot, or why a stream stutters.

| Value | Signal |
|---|---|
| around −50 dBm | excellent |
| around −70 dBm | fair |
| under −80 dBm | poor |

The Echo reads the signal every 10 seconds, and Home Assistant gets the average of the last minute. So a large
change starts to show within 10 to 30 seconds, a small one within a minute or so, and the last dB or two of a change
at most a minute later. ESPHome only.

## When something goes wrong

### A sensor's switch or entity is missing

- The switch only shows on Echos that can do it (see the [table at the top](#sensors)).
- Whisper detection needs Amazon's model first ([Whisper detection](#whisper-detection)).
- Over Wyoming there are no entities at all: these all need ESPHome.

### Sound detection fires for the wrong sound

That is expected now and then: without Amazon's cloud check every hit counts. Treat events as hints
([Sound detection](#sound-detection)). Nothing fires while the Echo is muted or plays something itself.

### The agent does not whisper back

The sensor is reliable, the language model less so: check the sensor's history first. If the sensor says `on` and
the reply was normal, the model left out the tag ([Whisper detection](#whisper-detection)).

### Wi-Fi motion: false alarms, or it misses people

- It only sees movement between the Echo and the router. Move the Echo, or accept that.
- Lower **Wi-Fi motion sensitivity** for fewer false alarms, raise it to catch more.
- Someone sitting still never shows: it is motion, not presence.

### Wi-Fi motion shows unknown

No Wi-Fi frame reached the kernel module for a minute. The log says why. If the Echo restarted right after you
switched it on, the module is not loaded again until you switch Wi-Fi motion off and on.

### Ultrasound motion shows unknown

The microphones are off, or Amazon's sensor service is restarting (up to half a minute).

### Ambient temperature starts near 0 °C and climbs

Amazon's temperature service restarted and begins again from 0 °C. It climbs back by itself, within about an hour
and a half on the Echo 4 and half an hour on the Echo Dot 5.
