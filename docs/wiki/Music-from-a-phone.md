# Music from a phone over Bluetooth

Your phone (or a tablet, or a PC) can play on the Echo as on any Bluetooth speaker. This page is about pairing it and
what the Echo says when it connects. The other way round, the Echo playing on a Bluetooth speaker, is
[Bluetooth speaker](Bluetooth-speaker.md); calls from a paired phone are [Phone calls](Phone-calls.md).

> [!TIP]
> **The short version.** Switch on the Echo's "Bluetooth pairing" switch in Home Assistant, then pick the Echo in your
> phone's Bluetooth settings within two minutes.

- [Pairing a phone](#pairing-a-phone)
- [Playing](#playing)
- [When a phone connects or leaves](#when-a-phone-connects-or-leaves)
- [When a phone drops off](#when-a-phone-drops-off)
- [When something goes wrong](#when-something-goes-wrong)

## Pairing a phone

1. Check that **Music & Bluetooth › Bluetooth audio from phones** is on, on the [settings page](Settings-page.md). It
   is on by default.
2. In Home Assistant, switch on the Echo's **Bluetooth pairing** switch. The ring shows a blue chaser while the Echo
   waits for a phone.
3. Within two minutes, pick the Echo in your phone's Bluetooth settings.

After that, the phone connects again by itself whenever you choose the Echo on it, also while the pairing switch is
off. Phones the Echo does not know are turned away while the switch is off.

With **Bluetooth audio from phones** off, no new phone can pair, and the "Bluetooth pairing" switch is gone from Home
Assistant. Phones paired before still connect.

To see a label such as "Kitchen" in your phone's Bluetooth list, set an [Echo note](Settings-page.md#a-note)
and turn on **Music & Bluetooth › Use the note as the Bluetooth name**. It also applies when setting up the Echo
from a phone. It is off by default because anyone in Bluetooth range can read the advertised name. Turning it off
or clearing the note restores the fixed name without a restart. This option is not copied with settings.

## Playing

- **Codecs:** SBC, AAC, aptX and aptX HD, whichever the phone offers.
- **Media controls** (AVRCP): the Echo can pause and resume the phone, and with
  [double and triple press](Buttons.md#double-and-triple-press) the action button skips tracks.
- **One source at a time, the newest wins:** a phone that starts playing pauses Music Assistant (the whole group the
  Echo is in), and Music Assistant starting on the Echo pauses the phone. Not while the phone is
  [an input to Music Assistant](#into-music-assistant-instead-of-the-speaker).
- **"Alexa, stop"** pauses the phone, and **the action button** pauses and resumes it. A phone without media controls
  (AVRCP) goes silent instead, and the button cannot resume it.
- **While you talk to the Echo**, the music goes quieter: see
  [The music goes quiet while you talk](Music-and-volume.md#the-music-goes-quiet-while-you-talk).
- **Volume:** the phone plays at the Echo's volume, or its music volume with
  [separate volumes](Music-and-volume.md#separate-volumes).

## Into Music Assistant instead of the speaker

With **Music & Bluetooth › Bluetooth audio into Music Assistant** on, a phone's music does not play on the Echo: it
goes up to Music Assistant as an input, and you play it on any player there, grouped and in sync like Music
Assistant's own music. The switch of the same name is in Home Assistant too. Off (the default), the phone plays on
the Echo as on any Bluetooth speaker.

- **It needs Music Assistant 2.11 or later, paired with this Echo.** Pair it with the token as in
  [Music and volume](Music-and-volume.md#music-assistant). "Music Assistant without pairing" is not enough: Music
  Assistant takes an input only from a paired Echo.
- **No such Music Assistant connected** (it is off, older, or not paired yet): the phone plays on the Echo as usual
  until one connects.
- **You hear it only where Music Assistant plays it.** Once Music Assistant has the input, the phone plays nowhere
  until you start the input on a player there. This Echo's speaker stays out of it too: to hear the phone here,
  include this Echo's player.
- **The phone keeps streaming** for as long as it plays, whatever else plays on the Echo: nothing pauses it, and the
  [newest-wins rule](Music-and-volume.md#one-source-stops-when-another-starts) does not reach it while it is an
  input.
- **The action button and "Alexa, stop"** work on what you hear, so on the Music Assistant group while the phone
  feeds it.
- **The quality is the phone's own**, as the Echo decodes it; Music Assistant resamples for each player.

## When a phone connects or leaves

You hear a chime, and then, as on a stock Echo, "Connected to &lt;phone&gt;" or "Disconnected from &lt;phone&gt;".

- **The words come from Home Assistant**, in your voice assistant's voice. Home Assistant speaks them only once
  "Allow the device to perform Home Assistant actions" is ticked in the Echo's ESPHome options (Settings › Devices &
  services › ESPHome › the Echo › Configure). Without it you hear only the chime.
- **Music & Bluetooth › Announcements › Bluetooth announcements** (on by default) switches the words off.
- **Music & Bluetooth › Announcements › Announcement language** picks their language: English until you choose
  another (Deutsch, Français, Español, Italiano, Português, Nederlands, Svenska, Dansk, Norsk, Suomi, Polski,
  Română). Home Assistant does not tell the Echo which language your voice assistant speaks, so set it to match.
- **The chimes** are sounds of their own, "Bluetooth connected" and "Bluetooth disconnected": switch them off or
  replace them on [Sounds](Sounds.md).

Any of the three (the words, either chime) can be off with the others on. **Bluetooth announcements** and
**Announcement language** are in Home Assistant too.

## When a phone drops off

When a paired phone, tablet or TV box loses its connection (it went out of range, Bluetooth had a hiccup, or the Echo
restarted), the Echo calls it back, as a stock Echo does: within seconds, then less and less often (every five minutes
after the first ten), for up to twelve hours. The phone connects again without you touching it, for music and, with
[Phone calls over Bluetooth](Phone-calls.md) on, for calls.

- **A device you disconnect yourself** (in its Bluetooth settings, or usually by switching its Bluetooth off) is
  left alone until it connects to the Echo again.
- **A device that keeps dropping off** right after it connects (at the edge of range) is called back less and less
  often, as one that is away.
- **During a call, and while music plays**, the Echo calls back rarely or not at all: calling takes the radio for a
  few seconds.
- **Phones come first**: when several devices dropped off, the Echo calls the phones back before the others.
- **Music & Bluetooth › Connections › Reconnect to phones** (on by default) switches calling back off: then a phone
  connects only when you pick the Echo on it.

The Echo calls back only devices that were connected to it before: a phone paired but never connected is not called.

## When something goes wrong

### A phone does not pair

- Switch on the Echo's **Bluetooth pairing** switch in Home Assistant first, and pick the Echo on the phone within two
  minutes. Without the switch, only phones paired before can connect.
- Check that **Bluetooth audio from phones** is on: without it, Home Assistant has no "Bluetooth pairing" switch.

### No "Connected to …" words, only the chime

- Tick "Allow the device to perform Home Assistant actions" in the Echo's ESPHome options (Settings › Devices &
  services › ESPHome › the Echo › Configure): Home Assistant speaks the words, and only with that.
- Check that **Bluetooth announcements** is on.

### The words are in the wrong language

Set **Announcement language** to the language of your voice assistant. Home Assistant does not tell the Echo, so it
cannot follow by itself.

### The phone does not come back after it dropped off

- Check that **Reconnect to phones** is on.
- Within twelve hours the Echo keeps trying, at most every five minutes after the first ten: bring the phone near and
  wait, or pick the Echo on the phone.
- If you disconnected the phone yourself, the Echo leaves it alone: pick the Echo on the phone once, and from then on
  it is called back again.
- A phone that forgot the Echo (unpaired on the phone) is forgotten on the Echo as well when it is called: pair it
  again.

### Music Assistant stopped when the phone started

That is on purpose: one source plays at a time, and the newest wins. With **Bluetooth audio into Music Assistant**
on and Music Assistant connected, the phone does not play here at all — it is
[an input to Music Assistant](#into-music-assistant-instead-of-the-speaker) instead, and you hear it wherever Music
Assistant plays the input.

### The phone still plays on the Echo with "Bluetooth audio into Music Assistant" on

Music Assistant has not taken the input. It needs version 2.11 or later, connected and paired with this Echo's
token; until then the phone plays on the Echo. The log says which: "a phone's audio goes to Music Assistant" or
"plays on this Echo".
