# Light ring

What the light ring shows, how bright it is, and how Home Assistant puts colours on it: one colour, a share of the
ring, each LED on its own, or (with Light ring live) anything at all. Your own animations for the ring are on
[Light ring designs](Light-ring-designs.md).

> [!TIP]
> **The short version.** The ring speaks stock Alexa's language. In Home Assistant, the light **Light ring** puts a
> colour on it from your automations; the Echo's own lights (listening, a timer, muted) always come first. For any
> colour on any LED and effects that follow the music, switch on **Lights › Live from Home Assistant › Light ring
> live**.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/ring-dark.svg">
  <img alt="Light ring: blue with cyan when listening, blue and cyan spinning when thinking, cyan when speaking, red when muted, orange spinning when not set up, purple for do not disturb, a blue chaser while phones can pair, a rainbow to identify the Echo." src="../img/ring-light.svg">
</picture>

- [What the ring shows](#what-the-ring-shows)
- [Brightness](#brightness)
- [When Home Assistant is away](#when-home-assistant-is-away)
- [The light in Home Assistant](#the-light-in-home-assistant)
- [Light ring live](#light-ring-live)
- [Echo Show: the light band](#echo-show-the-light-band)
- [Echo Dot with clock: the clock display](#echo-dot-with-clock-the-clock-display)
- [When something goes wrong](#when-something-goes-wrong)

## What the ring shows

The picture above: listening, thinking, speaking, muted, not set up, do not disturb, Bluetooth pairing and Identify.
You can replace any of these with an animation of your own: [Light ring designs](Light-ring-designs.md).

- **Listening points at you**, as with Alexa: the cyan part of the ring faces whoever spoke. It does so also while a
  timer rings or Home Assistant's light is on (Amazon's own ring stops turning as soon as a second light shows; this
  one plays the listening ring already turned).
- **At start-up** the Echo is silent and dark.
- **The Echo Input** has a single LED instead of a ring. Amazon's patterns and the light **Light ring** show on it,
  but nothing turns towards you, there is no fill or LED by LED, and of your designs only the first LED shows.

## Brightness

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-lights--brightness-dark.png">
  <img alt="The Brightness card on the Lights page: LED brightness, a fixed level, at 80 %." src="img/settings/card-lights--brightness-light.png">
</picture>

- **Lights › Brightness › LED auto brightness**, on by default: the ring dims and brightens with the room's light, as
  on a stock Echo (Amazon's own logic, from the Echo's light sensor).
- **Lights › Brightness › LED brightness**: a fixed level. Setting one switches auto brightness off.

Both are in Home Assistant too.

## When Home Assistant is away

**Lights › Connection › Show when Home Assistant is disconnected** makes the ring pulse red while the Echo has no
connection to Home Assistant. It is off by default.

- It starts after a minute, so a short restart of Home Assistant does not show. It goes out as soon as Home Assistant
  is back.
- The Echo's other lights come first: the volume, a ringing timer, a call. The red comes back after them.
- Nothing shows while the microphones are off or in Do not disturb.
- It pulses for as long as Home Assistant is away, at night too. For a calmer or darker light, draw a design and use
  it for **No Home Assistant**: [Light ring designs](Light-ring-designs.md). Let it repeat: a design that plays once
  shows once, and then the ring is dark or shows Home Assistant's last light.
- On an Echo Show the light band pulses, and the face says "No connection to Home Assistant". This does not wake a
  dark screen.

Why the connection is gone: [Home Assistant connection](Home-Assistant-connection.md).

## The light in Home Assistant

The light **Light ring** puts a colour on the ring from automations:

- colour and brightness;
- the effects **Pulse**, **Spin**, **Blink** and **Rainbow**;
- "flash" blinks it for 2 seconds (short) or 10 seconds (long).

**The Echo's own lights always come first.** While it listens, answers, has its microphones off, rings a timer or
shows the volume, your colour waits, and comes back afterwards.

**The colours are the nearest of a fixed set:** 24 hues, each full or pale, and white, at three levels. The ring only
plays animations made beforehand, so the Echo makes this set at its first start with a new version and restarts the
ring for that (a second without light). Where they could not be written, there is no "Light ring" in Home
Assistant. [Light ring live](#light-ring-live) shows the exact colour instead.

### A share of the ring (fill)

**Light ring fill** (0 to 100 %) in Home Assistant lights only that share of the ring, in the light's colour; the rest
stays dark. For a timer's progress, a washing machine's, or a battery.

- It fills the way the volume does, LED by LED.
- **Light ring rotation** turns where it starts by that many LEDs, to suit how the Echo stands. It is a configuration
  entity in Home Assistant, and on the settings page under **Lights › Position › Light ring rotation** (default 0).
- Rounded up: 1 % lights one LED, and the whole ring shows only at 100 %.
- A part of the ring is a still colour: the effects are for the whole ring, and a flash blinks the whole ring.
- The fill stays as set while the light is off, as its colour does. After a restart of the Echo it is 100 % again.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-lights--position-dark.png">
  <img alt="The Position card on the Lights page: Light ring rotation, where Light ring fill starts, at 0 LEDs." src="img/settings/card-lights--position-light.png">
</picture>

A washing machine's progress on the ring:

```yaml
- action: number.set_value
  target:
    entity_id: number.kitchen_echo_light_ring_fill
  data:
    value: "{{ states('sensor.washing_machine_progress') | int(0) }}"
```

### Each LED its own colour

The action `esphome.<node>_light_ring_leds` gives each LED a colour of its own. `<node>` is the Echo's node name
with underscores, such as `echo_dot_3_5695c4`: the name the Echo gave itself from its model and the end of its MAC
address. It stays the same whatever you call the Echo in Home Assistant; the settings page shows it under
**System › This Echo**.

- `colors`: up to 12 colours as `#rrggbb`, `""` for a dark LED, in the order the fill goes (from where it starts,
  so the rotation counts).
- The light is on with them, at its brightness, each colour the nearest of the set. "Light ring fill" does not count
  meanwhile.
- A colour or an effect for the light makes it one colour again.

```yaml
- action: esphome.echo_dot_3_5695c4_light_ring_leds
  data:
    colors: ["#ff0000", "#ff0000", "", "#00ff00"]
```

**Fill and LED by LED need each LED's own animations**, 10 MB of the Echo's system partition. Where there is no room
for them, the Echo installs the ring without them: the light works, but Home Assistant has no fill, no rotation and no
action.

**On the Echo Dot 5** (with or without clock) the ring keeps its animations in a small co-processor that takes only a few hundred, too few
for the set above. There the Echo draws the light when it changes, into an animation the ring already holds, so it
needs no set made beforehand. The colours, effects, fill and LED by LED are the same as on the other Dots.

## Light ring live

**Lights › Live from Home Assistant › Light ring live**, off by default.

| Echo | Light ring live |
|---|---|
| Echo Dot 3, Echo Dot 2, Echo 4 | yes |
| Echo Dot 5, with or without clock | yes, at about 20 pictures a second instead of 30 (its ring is driven by a small co-processor) |
| Echo 2, Echo Dot 4 | set up from their firmware, the same as the Echo Dot 2's and the Echo 4's; not tried on one yet |
| Echo Shows, Echo Input | no (the Shows' band shows your designs at once anyway) |

With it on, the Echo draws its ring itself, from Home Assistant: any colour on any LED, up to 30 pictures a second,
and your [designs](Light-ring-designs.md) at once, without **Apply**. Home Assistant gets the lights
**Light ring LED 1** to **12**, the select **Light ring design**, and four actions. The Echo 4's ring has 24 LEDs:
there it is **Light ring LED 1** to **24**.

What shows comes in layers; the higher one shows over the lower:

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/ring-layers-dark.svg">
  <img alt="Four layers, top to bottom: the Echo's own lights (listening, thinking, replies, timers, volume, Drop In, muted), always first; an animation (your frames from an action, or one of your designs); the twelve lights Light ring LED 1 to 12, where an LED that is off lets the layer below through; and Light ring, the whole ring in one colour or an effect, with fill and LED by LED." src="../img/ring-layers-light.svg">
</picture>

1. **Light ring** (the light above), now in its exact colour instead of the nearest of a set. It fades when it
   changes, over Home Assistant's transition time, else over a quarter of a second. Fill, rotation and
   `light_ring_leds` work as before. It has more effects (below).
2. **Light ring LED 1 to 12**: twelve lights, colour and brightness each, for scenes and automations. LED 1 is where
   the volume starts, turned by "Light ring rotation". An LED that is off lets "Light ring" through.
3. **An animation** over everything: your own frames from the action `light_ring_animation`, or a design of your
   library from the select **Light ring design**, the action `light_ring_design`, or **Show on the Echo** on the
   settings page's Lights page (beside each design, and in the designer for what you are drawing, saved or not).
   **None** in the select, or **Stop** on the page, ends it.

### The effects

Beside Pulse, Spin, Blink and Rainbow: **Breathe**, **Color loop**, **Comet**, **Wave**, **Sparkle** and **Fire**, and
six that follow the music the Echo plays (from Music Assistant, a phone over Bluetooth, or Home Assistant's media):

| Effect | What it shows |
|---|---|
| **Music beat** | The ring blooms on every beat from LED 1 round to the back and settles to a glow; each beat of the bar a shade apart, every fourth whiter. |
| **Music spectrum** | Twelve bands LED by LED, the bass at LED 1 round to the highs at LED 12. |
| **Music VU meter** | Stereo: the right channel from LED 1 clockwise, the left the other way, green to red, peaks falling. |
| **Music orbit** | Two comets going round once a bar, opposite ways, flaring on the kick drum. |
| **Music drums** | The kick drum a wave from LED 1, the snare one from the back, hi-hats as sparks. |
| **Music aurora** | Light flowing slowly round, swelling on the beat, turning cooler with brighter sound. |

The Echo listens to the music itself: twelve bands, the kick drum, snare and hi-hat, the tempo and the beat, left and
right, how loud it gets. The music effects take the light's colour; for white, they use colours of their own. They
follow what comes out of the speaker, not what is still waiting to play, and the music's own loudness, not the
volume. With nothing playing they breathe quietly.

### The actions

All are `esphome.<node>_<action>`:

| Action | Fields | What it does |
|---|---|---|
| `light_ring_frame` | `colors` (12 × `#rrggbb` from LED 1 on, `""` dark), `brightness` (0 to 255), `timeout` (seconds, 0 for none) | Sets the twelve LED lights. |
| `light_ring_animation` | `frames` (one `"<ms>:RRGGBB,RRGGBB,..."` per picture, all 12 LEDs, as a design's lines), `repeat` (0 for until stopped), `brightness` | Plays your own frames. |
| `light_ring_design` | `name`, `repeat` (0 for as drawn), `brightness` | Plays a design of your library. |
| `light_ring_stop` | none | Stops the animation and turns the twelve LED lights off; "Light ring" stays as it is. |

The Echo plays animations itself, so they run smoothly whatever Home Assistant does meanwhile. About 600 pictures fit
in one action; a picture shorter than 33 ms is skipped.

```yaml
- action: esphome.echo_dot_3_5695c4_light_ring_animation
  data:
    repeat: 3
    brightness: 255
    frames:
      - "150:FF0000,000000,000000,000000,000000,000000,000000,000000,000000,000000,000000,000000"
      - "150:000000,FF0000,000000,000000,000000,000000,000000,000000,000000,000000,000000,000000"
      - "150:000000,000000,FF0000,000000,000000,000000,000000,000000,000000,000000,000000,000000"
- action: select.select_option
  target: { entity_id: select.echo_dot_3_5695c4_light_ring_design }
  data: { option: Sunrise }
- action: light.turn_on
  target: { entity_id: light.echo_dot_3_5695c4_light_ring }
  data: { effect: Music drums, brightness: 200 }
```

### What stays the Echo's

- **The Echo's own lights always come first**: listening, thinking, replies, timers, volume, Drop In and the red ring
  of muted microphones show as you set them, and your lights come back after them.
- **Nothing is brighter than the Echo's own lights.** The ring follows **LED brightness** (auto included) the way
  Amazon's ring does, and no LED goes above what Amazon's ring itself would show at that level.
- The current through the LEDs, the light of the microphone button and the ring at start-up stay Amazon's.
- **Switched off**, Amazon's ring program draws the ring again, and "Light ring" goes back to its set of colours.

An Echo installed before Light ring live existed needs one update first, which lets the Echo's software write the
ring's LEDs (it restarts the ring by itself). Until then the setting is not shown.

## Echo Show: the light band

The Echo Show 5, the Echo Show 8 (both generations of each) and the Echo Show 15 2nd gen have no ring. Their lights run along the bottom edge of the
screen instead: the ring laid out in a line.

- **Screen › Light band** (the Screen page, on the Shows only) sets how many pixels at the bottom are kept for it:
  10 by default (stock's line), up to 40; 0 gives the whole screen to the apps and shows no band. An app on the
  screen is never covered by the band.
- The side that faces the talker is always in the middle: two microphones tell directions apart too poorly to turn
  it.
- The patterns are drawn for the band, smoothly; listening swells with how loud you speak. The volume of voice
  replies shows in cyan, as on the Dots.
- The light **Light ring** works there too, in any colour, and so do your [designs](Light-ring-designs.md).
- The screen wakes for the band and sleeps 5 minutes after the last light (1 minute with the microphones off or in
  do not disturb). **Screen › When idle › Screen sleeps after** changes the 5 minutes (0 keeps the screen on), and
  **Clock when idle** shows the time instead of going dark.
- Your words, the reply and timers can show on the screen too. The screen itself: [Echo Show](Echo-Show.md).

## Echo Dot with clock: the clock display

The Echo Dot 5 with clock shows the time on its front. Its settings are on the settings page under
**Lights › Clock display**, and in Home Assistant.

| Setting | What it does |
|---|---|
| **Clock display** | On by default. Off leaves the front dark. |
| **Clock auto brightness** | On by default: the clock dims and brightens with the room's light. |
| **Darkest level** | How dark the clock gets in a dark room with auto brightness on. 30 % by default. Lower it if the clock is too bright at night. Only on the settings page. |
| **Clock brightness** | A fixed level. Setting one switches auto brightness off. |
| **Clock face** | **Time** (default), or **Time and temperature**: the time and a text from Home Assistant in turns, five seconds each. |
| **12-hour clock** | Off by default. The time from 1 to 12 in place of 0 to 23. |
| **Timers on the clock** | On by default: once less than an hour is left, a running timer counts down in place of the time (`05:23`), and 00:00 fades out and in while it rings. A dot at the top right is lit while any timer runs. |

The time and the time zone come from Home Assistant: [Time and time zone](In-Home-Assistant.md#time-and-time-zone).
After a restart the clock shows dashes, `--:--`, until the time has arrived.

### Put a temperature or a weather icon on the clock

Home Assistant gets an action for it, `esphome.<your Echo>_clock_show`. It takes two things:

- `text`: digits, `-`, `.`, `°`, `C` and `F`, and the icons `sun`, `cloud`, `partly`, `rain`, `storm`, `snow` and
  `fog`. For example `21°C` or `-3° snow`. It has to fit on the display; the Echo's log says so when it does not.
- `hold`: for how many seconds it shows. With 0 it is kept for the clock face **Time and temperature**, which shows it
  in turns with the time.

This automation keeps the temperature outside on the clock. Set **Clock face** to **Time and temperature** first:

```yaml
triggers:
  - trigger: state
    entity_id: sensor.outdoor_temperature
actions:
  - action: esphome.echo_dot_5_with_clock_5695c4_clock_show
    data:
      text: "{{ states('sensor.outdoor_temperature') | round(0) }}°C"
      hold: 0
```

The Echo forgets the text when it restarts, until the automation sends the next one.

## When something goes wrong

### There is no "Light ring" in Home Assistant

The Echo could not write the ring's set of colours to its system partition. The log says why: look for
`light ring` ([Reading the log](Reading-the-log.md)).

### No "Light ring fill", no rotation, no `light_ring_leds`

Each LED's own animations take 10 MB of the system partition. Where there is no room, the Echo installs the ring
without them: the light works, but without fill, rotation or that action.

### The settings page says the ring's animations are not installed

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-lights--light-ring-animations-dark.png">
  <img alt="The Light ring animations card saying: The ring's own animations are not installed on this Echo, so your designs cannot show either. The log says why (look for light ring)." src="img/settings/card-lights--light-ring-animations-light.png">
</picture>

Then your designs cannot show either. Look for `ring:` in the log: `stock's animations only` says why.

### My colour does not show, or goes away

The Echo's own lights come first: while it listens, answers, rings a timer, shows the volume or has its microphones
off, your colour waits, and comes back afterwards.

### Echo Dot 5: the ring stays dark, for the Echo's own lights too

This is about both Echo Dot 5 models, with and without clock. Rarely, the ring does not start after a power-up. The Echo notices and starts it again by itself, within about a
minute. If the ring is still dark after that, restart the Echo. The log says what happened: look for `light ring`
([Reading the log](Reading-the-log.md)).

### The colour is not quite the one I picked

Without Light ring live, the ring shows the nearest of a fixed set of colours. Light ring live shows the exact one.

### "Light ring live" is not on the settings page

It needs an update of the Echo's software first, on an Echo installed before it existed, and one of the models in
the table in [Light ring live](#light-ring-live).

### Echo Dot with clock: the clock stays dark, or shows Amazon's clock

Is **Clock display** on the settings page, under **Lights**?

- **It is there**: check that it is on, and that **Clock brightness** is not 0 with auto brightness off.
- **It is not there**: the Echo's software could not take over the display, and Amazon's own clock is left on it. Amazon
  builds this Echo with one of three display drivers, and only one of them has been tried so far. Please
  [open an issue](Getting-help.md) with the Echo's log; the lines that begin with `clock display:` say what it found.

### Echo Dot with clock: dashes in place of the time, or a wrong time

The time comes from Home Assistant, or from the internet if you switched that on. The clock shows dashes, `--:--`,
until one of them has set it. That is normal for a moment after a restart. The time zone comes from Home
Assistant only: an Echo that never had it shows the time in UTC. If the dashes stay, or the time is wrong, see
[Time and time zone](In-Home-Assistant.md#time-and-time-zone).
