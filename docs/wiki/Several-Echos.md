# Several Echos

When several Echos hear the wake word, they compare over your network how clearly each heard it, and only the best
one answers. The others stay quiet. The Echos decide among themselves, without a cloud; Home Assistant only vouches
for each Echo once, when it joins ([The shared key](#the-shared-key)). Normally there is nothing to set up.

> [!TIP]
> **The short version.** Put all your Echos on one network segment (the same subnet, no VLAN between them), keep
> them on the ESPHome connection, and leave the settings at their defaults. If two Echos answer, or the wrong one
> does, see [When something goes wrong](#when-something-goes-wrong).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/arbitration-dark.svg">
  <img alt="Three Echos in kitchen, living room and hall. Someone in the living room says Alexa; that Echo heard it clearest and answers, the other two stay quiet. They compare over the network in a split second." src="../img/arbitration-light.svg">
</picture>

- [How the Echos decide](#how-the-echos-decide)
- [The settings](#the-settings)
- [How long they wait](#how-long-they-wait)
- [Echos in other rooms](#echos-in-other-rooms)
- [The shared key](#the-shared-key)
- [Together with Kiosk Satellite tablets](#together-with-kiosk-satellite-tablets)
- [When something goes wrong](#when-something-goes-wrong)

## How the Echos decide

Each Echo that hears the wake word sends the others a **claim**: a short message saying how clearly the word stood
out from the room's noise. The Echo with the best claim answers.

- **How clearly** comes from Amazon's own audio processing on the Echo, the same measure stock Echos use. It takes
  about 0.15 seconds to answer on the Echo Dots and up to 0.4 seconds on an Echo Show. The Echo keeps listening
  meanwhile; after 0.5 seconds without an answer it uses its own measure of loudness.
- **An Echo playing music is not held back by its own music.** What its speaker puts into its microphones would
  make it hear you less clearly than it should, so it takes that share back out of its claim. It learns by itself
  how quiet its room is without music; there is nothing to set. Standing next to it, it answers; far from it, the
  Echo near you still does.
- **The Echo you are talking to keeps the next wake word.** An Echo in a conversation, or one that is ringing, takes
  the next wake word even if another Echo heard it better.
- **Only Echos listening for the same word compete.** One on "Echo" and one on "Alexa" each answer their own.
- **With only one Echo there is no delay.**
- **By default the wake sound and the listening ring wait for the decision**, so only the Echo that answers lights
  up and plays the tone.
- **Nothing you say is lost while they decide.** The Echo that answers sends Home Assistant everything from the end
  of the wake word on, so you can speak straight on.
- **Other satellites** (ESP32 boards, the Voice Preview Edition) are not part of it. Home Assistant lets the first
  to report answer, and an Echo that comes second just goes quiet instead of flashing an error.
- **The Echo needs ESPHome management and local wake detection to take part.** A paired Echo can also arbitrate
  when [a Wyoming client owns voice](Advanced.md#esphome-with-a-wyoming-voice-client) and the Echo detects the word.
  With standalone Wyoming or remote wake detection, Echos do not compare.

## The settings

They are on the settings page's **Echos** page, in the card **Wake word arbitration with other Echos**. Its switch
turns this Echo's part in it on or off; the other rows show while it is on.

| Setting | Default | What it does |
|---|---|---|
| **Wake word arbitration with other Echos** | on | Whether this Echo takes part. Off, it answers every wake word itself, but stays in the Echo network, so the settings pages still find it. |
| **Show the ring while choosing an Echo** | off | Lights the ring as soon as this Echo hears the wake word, before the Echos have decided. If another Echo answers, this ring goes dark again. Only the Echo that answers plays the wake sound and sends the request. Not in Kiosk Satellite mode. |
| **Learn the wait from the network** | on | How long the Echo waits for the others' claims: [How long they wait](#how-long-they-wait). |
| **Arbitration window** | 400 ms | The fixed wait, 100 to 1000 ms, when "Learn the wait from the network" is off, and always in Kiosk Satellite mode. |
| **Arbitration mode** | Echo network | **Kiosk Satellite** to share wake words with Kiosk Satellite tablets: [below](#together-with-kiosk-satellite-tablets). |
| **Kiosk Satellite loudness offset** | 0 dB | Kiosk Satellite mode only: [below](#together-with-kiosk-satellite-tablets). |

While it is on, Home Assistant has a sensor **Arbitration peers**: how many other Echos in its network take part right now.
A muted Echo does not count.
With **Features › Wake word events** on, a wake word that another Echo or satellite answered fires the "Wake word"
event with the type `answered_elsewhere`.

A related setting on the Sound page, **Duck for other Echos** (on by default), turns this Echo's music down while
another Echo that heard you answers: see [With several Echos](Music-and-volume.md#with-several-echos).

## How long they wait

An Echo decides **as soon as every other Echo's claim is in**. Only when one did not hear you does it wait out its
full wait, its **window**. It does not wait for an Echo whose microphones are off.

It learns the window from your network: how late the other Echos' claims reach it. The window is the time that 95 %
of the last 64 claims took, plus 50 ms, kept between 0.15 and 1 second. Until it has measured ten claims, it waits
0.5 seconds.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/arbitration-window-dark.svg">
  <img alt="Timelines of one wake word round. Top: the other Echos' claims came between 0 and 372 ms late; 95 % within 356 ms, plus 50 ms gives a window of 406 ms. Every Echo heard you: the living room's claim at 30 ms and the hall's at 95 ms are in, so the Echo decides at 95 ms and skips the rest of the window. One Echo did not: the hall Echo missed it, so the Echo waits the whole 406 ms, then decides. A claim later than the window, at 440 ms: the Echo decided without it, but it is still measured, so the window learns from it." src="../img/arbitration-window-light.svg">
</picture>

- **Wi-Fi repeaters, and routers that hold broadcasts back** for devices saving power, make claims late. A few hundred
  milliseconds is common. A wait shorter than that lets the farther Echo answer.
- Under **Learn the wait from the network** the settings page shows the wait, what it measured, and which Echo's
  claims come latest.
- Switched off, the fixed **Arbitration window** applies instead.

With **Arbitration and Drop In in detail** on (System page, **What the log keeps**), the log notes how late each
claim came, and `after the decision` for one that missed it:

```
arbitration: a0dbbafe heard it, score 1791, +233 ms
```

## Echos in other rooms

Waiting only pays when the other Echo's claim could beat this one's, and that depends on where you stand. On the
sofa, this Echo may be far ahead; at the kitchen counter, the other one. How clearly this Echo heard you tells the
two apart.

So each Echo remembers, for its last 64 wake words, how clearly it heard you and how each other Echo's claim
compared. From that it estimates how likely each other Echo is to beat it, or come within 3 dB, when it hears you as
clearly as now:

- Wake words where it heard you about as clearly as now count most, and recent ones more than old ones.
- An Echo it knows little of, or a loudness it has not seen yet, is waited for.
- Heard clearly, an Echo no longer waits for the one at the far end of the house that catches a faint "Alexa" now and
  then. Heard faintly (you are elsewhere), it still waits for the one next door.
- A door opened or an Echo moved shows within a few wake words. With nobody worth waiting for, the Echo answers at
  once.

Nothing to set. The settings page names the Echos that never came close, and the log notes for each wake word how
many Echos it waited for (`waits up to 406 ms for 2 of 5`), or that it waited for nobody.

**A wrong guess** costs one wake word: either the farther Echo answers although the nearer one heard you better, or,
when both were sure of themselves, both start (Home Assistant then takes the first, and the other goes quiet).
Either way it is remembered, so the next wake word like it waits. In a simulated house the answer came after 177 ms
on average instead of 368, two Echos started on 0.1 % of wake words, and the best Echo was not the one that answered
on 0.02 %.

## The shared key

The Echos share a key, so that nothing else on your network can join them or keep them silent. Your Home Assistant
vouches for each Echo before another hands it the key:

- Every Echo reports a tag named after its key as scanned. Home Assistant's **Settings › Tags** lists one
  "Tag hassmic_…" per Echo.
- An Echo hands the key, encrypted, only to an Echo whose tag Home Assistant confirms.
- This needs the Tags integration, which is part of Home Assistant's default configuration. Names, rooms and renames
  do not matter.

**Without the Tags integration**, use one of these:

- Tick **Allow the device to perform Home Assistant actions** in each Echo's ESPHome options in Home Assistant.
- **Pair with the buttons:**
  1. Hold Volume up and Volume down together for 2 seconds on the new Echo.
  2. Do the same on an Echo that is already in the network.
  3. A tap sounds. Then the Bluetooth "connected" sound means it worked; the "disconnected" sound means it did not
     work within 2 minutes.

This works the same on an Echo Show: there both volume buttons held 2 seconds pair it (pressed together briefly
they are the Show's action button).

## Together with Kiosk Satellite tablets

**Echos › Wake word arbitration with other Echos › Arbitration mode** set to **Kiosk Satellite** switches an Echo to
[Kiosk Satellite](https://kiosksatellite.com/docs/voice-satellite/#wake-word-arbitration)'s way of deciding, so that
Echos and tablets listening for the same word answer once between them. The settings page shows both modes side by
side. (This is about tablets running Kiosk Satellite. The same app on an Echo Show's own screen has a page of its
own: [Kiosk Satellite](Kiosk-Satellite.md).)

- **Who answers:** the device that heard the word loudest over its room's noise.
- **When:** after the **Arbitration window** (400 ms, as on the tablets). Kiosk mode waits it out every time and
  learns nothing, since every device must count claims within the same window. If you change it, use the same as on
  your tablets.

**What Kiosk mode costs**, because that protocol does not have it:

- Anyone on your network can claim every wake word and keep the Echo silent: there is no key.
- An Echo in a conversation gets no preference: a louder device can take the next wake word in the middle of it.
- Every wake word waits the full window, even with no other device around.
- A claim lost on Wi-Fi leaves two devices answering (Home Assistant then lets the first through).
- The Echo's firewall opens UDP port 2330 while the mode is on.

**Use the same mode on every Echo.** Echos in different modes do not settle wake words with each other; the settings
page warns about it.

**Kiosk Satellite loudness offset** (−20 to +20 dB, default 0): the Echo's loudness is not yet calibrated against a
tablet's microphone, so this shifts it by hand. Raise it if a tablet answers when you spoke to the Echo, lower it
the other way round, and keep it the same on every Echo.

The log notes Kiosk claims at most once a second: anyone on the network can send them, and the log is kept on the
Echo's flash memory.

## When something goes wrong

### Two Echos answer, or "Duplicate wake-up detected"

Home Assistant says `Duplicate wake-up detected` when two satellites started a request for the same wake word. It
takes the first, and the other goes quiet. Between Echos it means they did not settle it among themselves:

- **Are they in one network?** The settings page's Echos page lists the Echos each one sees. An Echo missing there
  does not take part: see [The Echos do not find each other](#the-echos-do-not-find-each-other).
- **Wake word arbitration with other Echos** (on the Echos page, on by default) must be on for each.
- **Only Echos listening for the same word compete.** One on "Echo" and one on "Alexa" each answer their own.
- **Other satellites** (ESP32, Voice Preview Edition) are not part of it: Home Assistant lets the first to report
  answer.
- **Echos in different arbitration modes** do not settle wake words with each other.
- **A wrong guess.** An Echo that heard you very clearly does not wait for an Echo that, from its experience, never
  comes close. Once in a while both were sure of themselves and both start. It is remembered, so the next one like it
  waits ([Echos in other rooms](#echos-in-other-rooms)).

If it happens often, send the `arbitration:` lines of both Echos' logs from around that time
([Reading the log](Reading-the-log.md)).

### The wrong Echo answers

- **Late claims.** Each Echo waits for the others' claims for a window it learns from your network, 0.15 to
  1 second. Wi-Fi repeaters, and routers that hold broadcasts back for devices saving power, make claims late. The
  settings page shows the window under **Learn the wait from the network**, and which Echo's claims come latest. With
  **Arbitration and Drop In in detail** on, the log has each claim, `arbitration: a0dbbafe heard it, score 1791, +233 ms`, and `after the decision` for one that
  came too late.
- **An Echo in a conversation, or ringing, keeps the next wake word**, wherever you are
  ([issue #255](https://github.com/Gamer92000/echo-dot-assist/issues/255) is about a far Echo that woke by mistake
  and took the near one's request that way).
- **Music from another speaker** in the room makes that room's Echo hear you less clearly than it would
  ([issue #43](https://github.com/Gamer92000/echo-dot-assist/issues/43)). Music the Echo plays itself is taken out
  of its claim; with **Arbitration and Drop In in detail** on, the log says
  `wake: score 1637 with this Echo's own sound taken out (1037 as heard)`.
- **In Kiosk Satellite mode**, set **Kiosk Satellite loudness offset** so that the device you face answers.

### The Echos do not find each other

- **One network segment.** The Echos talk by UDP broadcast on port 28930, which does not cross subnets or VLANs. The
  settings page can still show an Echo on another subnet if you type its address under **Echos › Your Echos** and
  press **Add**, but that is only for the page: the two Echos still do not settle wake words with each other.
- **The shared key.** Home Assistant vouches for each Echo before another hands it the key, through a tag each Echo
  reports (**Settings › Tags** in Home Assistant lists one "Tag hassmic_…" per Echo). That needs the Tags
  integration, part of Home Assistant's default configuration. Without it, tick **Allow the device to perform Home
  Assistant actions**, or pair with the buttons: [The shared key](#the-shared-key).
- Check that the Echo uses ESPHome management and that its current voice client uses local wake detection.

### A Kiosk Satellite tablet and an Echo both answer

- Both must listen for the same wake word, and the Echo must be in **Kiosk Satellite** mode.
- If the settings page says **Port 2330 could not be opened**, the Echo answers every wake word itself; the log says
  why.
- Under the mode, the page says when it last heard a claim from another Kiosk Satellite device. Nothing heard: the
  tablets' claims do not reach the Echo: check that they are on the same subnet, and that wake word arbitration is
  set up in Kiosk Satellite on the tablets.
- A claim lost on Wi-Fi leaves both answering now and then; Home Assistant lets the first through.
