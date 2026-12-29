# Night mode

Between two times you choose, the Echo is quiet: no announcements, no wake sound, a lower volume, and, if you like, a
dimmer light ring and screen. In the morning everything is as it was before.

> [!TIP]
> **The short version.** On the [settings page](Settings-page.md), switch on **Features › Night mode**. The night then
> lasts from 10 PM to 7 AM, with Do not disturb on, no wake sound and the volume at 20 %. Timers still ring as loud as
> by day.

- [What it does](#what-it-does)
- [Changing something during the night](#changing-something-during-the-night)
- [Which clock it goes by](#which-clock-it-goes-by)
- [In Home Assistant](#in-home-assistant)
- [Copying it to another Echo](#copying-it-to-another-echo)
- [When something goes wrong](#when-something-goes-wrong)

## What it does

Everything is on the card **Features › Night mode**, which is off by default. **Night starts at** and **Night ends at**
are local time, and the night may go over midnight. Each of the others is a switch of its own:

| Setting | Default | During the night |
|---|---|---|
| **Do not disturb at night** | on | Announcements from Home Assistant are dropped, and Drop In calls are refused. |
| **No wake sound at night** | on | The Echo still listens for its wake word, but makes no sound when it hears it. |
| **Quieter at night** | on, 20 % | Music, voice replies and the Echo's sounds play at **Volume at night**. |
| **Dim the ring at night** | off, 5 % | The light ring stays at **Ring brightness at night**. At 0 it is dark, also while the microphones are off. |
| **Dim the screen at night** (Echo Show) | off, 10 % | The screen stays at **Screen brightness at night**. |

- **Timers ring as loud as by day.** They may be what wakes you. Turning the volume with the buttons while a timer
  rings changes that volume, not the night's.
- **Mute is left alone.** Night mode never switches the microphones on or off.
- **The ring and the screen may not need it.** With **LED auto brightness** and **Adaptive brightness** on, they get
  dim in a dark room by themselves. The night's brightness is a fixed one instead.
- **With [separate volumes](Music-and-volume.md#separate-volumes)**, voice replies and the Echo's sounds are turned
  down to the night's volume if they are louder. Timers and calls keep their volumes.
- **On a [Bluetooth speaker](Bluetooth-speaker.md)** the volume stays the speaker's own.

## Changing something during the night

What you change yourself wins. If you turn the volume up at 2 AM, it stays there, and the morning does not change it
back. The same goes for a change on the settings page, in Home Assistant or by an automation, and for each setting on
its own: the others still go back in the morning.

Switching night mode off, or moving its times so that it is not night any more, brings the day's settings back at
once. A restart or an update during the night changes nothing: the Echo keeps the day's settings aside until morning.

## Which clock it goes by

Night mode goes by the Echo's clock and time zone, which come from Home Assistant or, if you switch it on, from the
internet: see [Time and time zone](In-Home-Assistant.md#time-and-time-zone). The card shows the time the Echo has.
Daylight saving time is taken care of.

After a power cut the Echo does not know the time until Home Assistant or the internet tells it. Until then everything
stays as it was.

## In Home Assistant

| Entity | What it shows or does |
|---|---|
| **Night mode** | The same switch as on the settings page. It decides whether there is a night at all; it does not start one. |
| **Night mode active** | A sensor, on while it is night. For automations of your own. |

The times and the rest are on the settings page only.

## Copying it to another Echo

Night mode is in a backup and on [Compare & copy](Settings-page.md#compare-and-copy) like other settings. During the
night both use the day's volume, brightness and so on. If you copy them to an Echo that is in its own night, they
count there from the morning on.

## When something goes wrong

### It is night, but nothing changed

Look at the line on the card. It says until when the night lasts, or when the next one starts, and what time it is on
the Echo.

- **"The Echo does not know the time yet"**: connect it to Home Assistant with its
  [encryption key](In-Home-Assistant.md#the-encryption-key), or switch on **System › Time › Time from the internet**.
- **The time is wrong by whole hours**: the time zone is. See
  [Time and time zone](In-Home-Assistant.md#time-and-time-zone).
- **"The night starts and ends at the same time"**: then there is none. Change one of the two times.

The log says `night mode: on` when the night starts and `night mode: over` when it ends.

### In the morning something is not as it was

Somebody or something changed it during the night, and such a change stays. An automation that sets the volume or
Do not disturb is a usual reason. Set it as you want it once; the next night brings that back.

### An announcement did not play

**Do not disturb at night** drops announcements. Switch it off if they should come, at the night's volume.
