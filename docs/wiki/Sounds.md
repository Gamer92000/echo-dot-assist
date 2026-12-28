# Sounds

The short sounds the Echo plays (the wake sound, the button, the microphones, Bluetooth, Drop In), how to replace
them with your own, and how to keep sets of them as sound packs.

> [!TIP]
> **The short version.** The Echo plays Alexa's own sounds from its firmware. On the settings page, under
> **Voice › Sounds**, you can switch most of them off one by one, or upload your own in their place. Whether the
> wake sound plays every time or only after a pause is a setting of its own:
> [The wake sound](Talking-to-your-Echo.md#the-wake-sound).

- [Which sounds the Echo plays](#which-sounds-the-echo-plays)
- [Your own sounds](#your-own-sounds)
- [Sound packs](#sound-packs)
- [When something goes wrong](#when-something-goes-wrong)

The timer's sound is on [Timers](Timers.md), and how loud the sounds play (the sounds volume) on
[Music and volume](Music-and-volume.md).

## Which sounds the Echo plays

- **Alexa's own sounds**, taken from the Echo's firmware, wherever the firmware has them.
- **Microphone off and on** play Alexa's own sounds. If the microphones are already off when the Echo's software
  starts, the ring shows it, but no sound plays.
- **The wake sound** is Alexa's own where the firmware has it. The Echo Show 8 (1st generation) has none and plays a
  short blip of this project's instead, or one of your own.
- **On the Echo Show 8 (1st and 2nd generation), the Echo Show 5 (2nd generation) and the Echo Input**, a sound
  that comes after a quiet moment starts 0.35 seconds late: their speaker takes that long to switch on, and swallowed
  the start of the sound. The Echo Show 5 (1st generation) loses nothing and plays it at once.
- **At start-up** the Echo is silent and dark.

Where the firmware has no sound of Alexa's for something, the Sounds card says **None on this firmware**; your own
sound still plays there.

## Your own sounds

**Voice › Sounds** on the settings page replaces any of the Echo's sounds with one of yours.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-voice--sounds-dark.png">
  <img alt="The Sounds card on the Voice page: a tile per sound in groups Voice (wake sound, action button), Microphone (off, on), Volume, Bluetooth (connected, disconnected), Identify, and Drop In (Drop In, call connected, call ended, incoming call, outgoing call). Each tile has a play area, Upload, and for most a switch; All off at the top." src="img/settings/card-voice--sounds-light.png">
</picture>

**The sounds you can replace:**

| Sound | Longest you can upload | Has a switch |
|---|---|---|
| Wake sound | 2 seconds | yes |
| Action button | 2 seconds | yes |
| Microphone off, Microphone on | 5 seconds | yes |
| Volume keys | 2 seconds | yes |
| Bluetooth connected, Bluetooth disconnected | 5 seconds | yes |
| Identify | 5 seconds | no |
| Drop In, Call connected | 2 seconds | no |
| Call ended | 5 seconds | no |
| Incoming call, Outgoing call (the ringtones) | 30 seconds, and they repeat | no |

**Why so short?** The wake sound plays over the start of your command, and the echo canceller leaves part of it in
what Home Assistant hears; the same goes for the button sound. The volume keys' tone plays at every press. And while
the call's opening chimes (Drop In, Call connected) play, the Echo turns its microphones down in the call, so the
other side hears almost nothing from this room meanwhile.

**To use your own sound:**

1. Click **Upload…** on the sound's tile and pick a file. Any file your browser plays works (MP3, WAV, OGG and so
   on).
2. The page offers to bring it to the loudness of Alexa's sound it replaces, so that one sounds volume suits both.
3. Click the tile to hear it: that plays it once at the sounds volume, even when its switch is off.

The bin on the tile deletes yours, and Alexa's plays again.

**The switches:** the wake sound, action button, microphone, volume and Bluetooth sounds each have one, and
**All off** sets them all together. A switch silences that sound and keeps your choice: switched on again, it plays
yours or Alexa's as before. Identify and Drop In have none: Identify only plays when you ask for it, and Drop In's
sounds tell the room that a microphone is open.

The wake sound's switch here is the same as **Off** on the **Wake sound** card above it, and turns it back to the
choice it had (On or Automatic): see [The wake sound](Talking-to-your-Echo.md#the-wake-sound).

Some sounds are
borrowed, and then play even with their switch off: **Bluetooth connected** for a settings page login, a phone
setting up the Wi-Fi and two Echos paired; **Bluetooth disconnected** for a refused login and a pairing of Echos
that failed.

**Each Echo keeps its own sounds.** Exports and **Copy models** leave them out, and a
[factory reset](Reset-and-undo.md#factory-reset) deletes them. To give several Echos the same sounds, use a sound
pack.

## Sound packs

A sound pack is a set of the sounds above, kept on the Echo and shared as one file. **Voice › Sound packs**, on the
same page.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-voice--sound-packs-dark.png">
  <img alt="The Sound packs card: the buttons Save these sounds and Import, no packs yet, and a line 1 KB of 30.0 MB used, 0 of 16 packs." src="img/settings/card-voice--sound-packs-light.png">
</picture>

| Button | What it does |
|---|---|
| **Save these sounds** | Keeps the sounds in use now as a pack. |
| **Use** | Puts a pack in use. It replaces your sounds; those it has none of go back to Alexa's. |
| **Export** | Saves the pack as a `.soundpack` file. |
| **Import** | Takes a `.soundpack` file, on any Echo. |

- The switches stay as they are when you change packs.
- A `.soundpack` file is a plain tar archive with a `pack.json` and one WAV file per sound, so you can make one
  yourself.
- Up to 16 packs and 30 MB in all. Nothing is written while the Echo has under 32 MB free.

## When something goes wrong

### An upload is refused

Each sound has a longest length (see the table in [Your own sounds](#your-own-sounds)): the page says how long it may
be. Cut the file, or pick a shorter sound.

### The wake sound cuts into short commands

The tone plays while you may already be talking. Set the wake sound to **Automatic**: see
[The wake sound](Talking-to-your-Echo.md#the-wake-sound). A long sound of your own makes it worse; keep it short.

### A sound tile says "None on this firmware"

The Echo's firmware has no sound of Alexa's for it, so nothing plays by default. Upload your own and it plays.

### A pack cannot be saved or imported

The Echo keeps 16 packs and 30 MB at most, and writes nothing with less than 32 MB free. Delete a pack you no longer
need.
