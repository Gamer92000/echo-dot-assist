# Timers

Timers you set by voice ("Alexa, set a timer for 10 minutes") are Home Assistant's own: its assistant keeps them
and tells the Echo when one starts, changes or ends. This page is about what the Echo does with them: how a
finished timer rings, how to stop it, which sound it plays, and how to see running timers in Home Assistant.

> [!TIP]
> **The short version.** A finished timer rings for a minute. "Alexa, stop" or the action button ends it; "Alexa"
> alone only pauses it while you talk. If "Alexa, stop the timer" does not work, switch on
> [Any request stops a ringing timer](#stopping-a-ringing-timer).

- [How a timer rings](#how-a-timer-rings)
- [Stopping a ringing timer](#stopping-a-ringing-timer)
- [The timer sound](#the-timer-sound)
- [Timer progress on the light ring](#timer-progress-on-the-light-ring)
- [Timers in Home Assistant](#timers-in-home-assistant)
- [When something goes wrong](#when-something-goes-wrong)

The settings are on the [settings page](Settings-page.md) under **Voice › Timers**:

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-voice--timers-dark.png">
  <img alt="The Timers card on the settings page: Timers ring for (a slider, 1 min), Timer sound (Alexa timer, Alexa alarm, Beep, Your own, with Play and Upload a sound buttons), and Any request stops a ringing timer." src="img/settings/card-voice--timers-light.png">
</picture>

## How a timer rings

- **For one minute**, with the cyan timer animation on the light ring. **Voice › Timers › Timers ring for** sets
  10 seconds to 10 minutes; all the way to the left, it rings until someone stops it.
- **Several timers can ring at once.** Each new one starts the ringing time again, and one stop ends them all.
- **The wake word alone pauses the ring** while you talk, and it goes on afterwards.
- **A timer that ends while the Echo listens or answers** rings once the answer is over, for its whole ringing time.
  Over music, a radio station or other media it rings at once.
- On an Echo Show, running timers can also show on the screen: see [Timers on screen](Echo-Show.md#timers-on-screen).
- On an Echo Dot with clock, a running timer counts down on the clock: see
  [the clock display](Light-ring.md#echo-dot-with-clock-the-clock-display).
- How loud it rings is the timer volume: with **separate volumes** on, timers have a volume of their own (see
  [Separate volumes](Music-and-volume.md#separate-volumes)); otherwise it is the music volume.

## Stopping a ringing timer

Only a real stop ends the ring:

- **"Alexa, stop"** (with your wake word).
- **The action button** on the Echo.
- **"Stop ringing"**, a button in Home Assistant. The media player's stop button works too, but also stops whatever
  the media player plays.

When Amazon's engine misses the "stop", and always with **microWakeWord** or **Home Assistant's wake word engine**
(which have no built-in "stop"), the Echo goes by what speech-to-text wrote: "stop" on its own (also "stopp",
"stoppen", "stoppa", "halt", "arrête", "basta", "para", "pare", "oprește") ends the ring before Home Assistant even
answers.

**"Stop the timer" is not "stop".** It goes to Home Assistant as a command, and Home Assistant has already forgotten
the finished timer, so it says no timer is running, and the ring goes on. Two ways out:

- Say "Alexa, stop".
- Switch on **Voice › Timers › Any request stops a ringing timer** (off by default). While a timer rings, whatever
  you say after the wake word stops it, in any language ("Alexa, stop the timer", "Alexa, Ruhe"). The cost: a
  question asked during a ring ("how long is left on the pasta timer?") only stops the ring and is not answered.

### With several Echos

When several Echos hear you, the ringing one wins and takes the "stop", but only if it heard you. From the next
room, or over its own ring, it may not, and another Echo gets the "stop" instead (and pauses its own music).

**Voice › Timers › A stop another Echo heard ends the ring** (off by default) fixes that. Switch it on for the Echos
whose rings may be stopped this way. Then "Alexa, stop" said to *any* Echo of the same [Echo network](Words-used-here.md)
ends their ring, and the Echo you spoke to leaves its music alone. The Echos tell each other directly, without Home
Assistant.

- It reaches every room, so a stop said anywhere ends the ring everywhere.
- A "stop" that has something to end on the Echo you spoke to (its own ring, a reply, a call) ends only that.
- The Echo you speak to needs a version of hassmic with this setting as well.
- The setting is on the settings page only where the Echo network runs: with the ESPHome connection and a wake word
  the Echo hears itself (not Home Assistant's wake word engine).
- **Any request stops a ringing timer** is not passed on: only "stop" travels to the other Echos.

How Echos form a network: [Several Echos](Several-Echos.md).

## The timer sound

**Voice › Timers › Timer sound** picks what a finished timer plays:

| Choice | What plays |
|---|---|
| **Alexa timer** (default) | Alexa's own timer tone, from the Echo's firmware. Where the firmware has none, the default is Beep. |
| **Alexa alarm** | Alexa's alarm tone. |
| **Beep** | A short triple beep, as loud as Alexa's tone. |
| **Your own** | A sound you upload. |

**Your own sound:**

1. Press **Upload a sound…** and pick a file. Anything your browser can play works (MP3, WAV, OGG, M4A, ...), up to
   20 MB. Its first 30 seconds play over and over while the timer rings.
2. The page measures how loud it is compared with Alexa's tone. If it is more than 3 dB louder or quieter, the page
   says by how much and offers to match it before uploading: turned up, its loudest moments are held back so nothing
   distorts (at most 24 dB up). Or keep it as it is and set the timer volume to suit it.
3. **Play** plays the chosen sound once, at the timer volume.

Whichever sound plays, a stop cuts it off at once, and it pauses while you talk.

Each Echo keeps its own sound. A settings export says which choice is set, but your own sound file stays on the Echo
it was uploaded to: upload it on each Echo.

## Timer progress on the light ring

**Lights › Timer ring progress** (off by default) fills the ring when an Assist timer starts, then turns LEDs off
in order as time runs down. The active timer ending first wins. When all timers are paused, the one with the least
time remaining pulses slowly with its progress frozen. Adding or removing time recalculates the fraction.

Choose a colour and a brightness percentage of the ring's normal level, including automatic dimming. Voice,
volume, mute and alerts take priority. This requires ESPHome timer events and hardware that supports
[Light ring live](Light-ring.md), but **Light ring live** itself can stay off. The settings persist; Home Assistant
still manages the timers.

## Timers in Home Assistant

### Timer ringing

The binary sensor **"Timer ringing"** is on from the moment a timer ends until its ring is over, and the sensor
**"Ringing timers"** has the names of those timers. When a timer ends during an answer, the sensor is on while the ring
waits for the answer to finish, so it can stay on for longer than the ringing time. An automation can tell from them
that nobody heard the timer (the entity ids here are examples: use your Echo's):

```yaml
triggers:
  - trigger: state
    entity_id: binary_sensor.kitchen_echo_timer_ringing
    to: "on"
    for: "00:00:50"     # ring time 1 min: still on after 50 s = probably nobody is there
actions:
  - action: notify.mobile_app_phone
    data:
      message: "Timer {{ states('sensor.kitchen_echo_ringing_timers') }} is ringing in the kitchen"
```

### Running timers

Home Assistant keeps voice timers, but has no entity for them: it only tells the Echo that set them. So the Echo
passes them on as three sensors:

| Sensor | What it shows |
|---|---|
| **Next timer** | When the running timer that ends first ends (a timestamp). |
| **Next timer name** | Its name; empty for "set a timer for 5 minutes". |
| **Next timer length** | The length it was set for, in seconds. Time added or taken off later does not change it. |

- They follow the timer as it starts, pauses, resumes, gets time added or taken off, is cancelled or rings.
- A paused timer is left out. With no running timer (or only paused ones), all three are unknown.
- If Home Assistant restarts while a timer runs, it forgets the timer and never rings it. The Echo drops it
  10 seconds after its end.

Because "Next timer" is a fixed point in time, a countdown on a dashboard or another device needs no update every
second. The seconds left on the kitchen's next timer, for a template sensor or a display (again with an example
entity id):

```yaml
"{{ (as_timestamp(states('sensor.kitchen_echo_next_timer')) - now().timestamp()) | round(0) | int(0) if
    has_value('sensor.kitchen_echo_next_timer') else 0 }}"
```

## When something goes wrong

### "Alexa, stop the timer" does not stop the ring

Home Assistant answers "no timer is running" and the ring goes on: see
["Stop the timer" is not "stop"](#stopping-a-ringing-timer). Say "Alexa, stop", or switch on **Any request stops a
ringing timer**.

### Another Echo took the "stop"

The ringing Echo did not hear you, so another one answered: switch on
[A stop another Echo heard ends the ring](#with-several-echos) on the ringing Echo.

### A timer never rang

Home Assistant restarted while it ran: Home Assistant forgets its timers when it restarts, and the Echo cannot ring
a timer Home Assistant no longer has.
