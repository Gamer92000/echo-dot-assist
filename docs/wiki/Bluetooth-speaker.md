# Playing on a Bluetooth speaker

The Echo can play everything (replies, timers, its sounds, music) on a Bluetooth speaker instead of its own, as a
stock Echo can. This page is about the Echo sending sound *to* a speaker; a phone playing music *on* the Echo is on
[Music from a phone](Music-from-a-phone.md).

> [!TIP]
> **The short version.** Switch on **Play on a Bluetooth speaker** on the settings page, put the speaker in pairing
> mode near the Echo, and switch on "Bluetooth speaker search" in Home Assistant. Within a minute the Echo plays on
> it. "Play on Bluetooth speaker" switches between the speaker and the Echo.

- [Setting it up](#setting-it-up)
- [In Home Assistant](#in-home-assistant)
- [Volume](#volume)
- [In time with your other players](#in-time-with-your-other-players)
- [Music on the speaker, replies on the Echo](#music-on-the-speaker-replies-on-the-echo)
- [Limits](#limits)
- [When something goes wrong](#when-something-goes-wrong)

## Setting it up

1. On the [settings page](Settings-page.md), switch on **Music & Bluetooth › Play on a Bluetooth speaker** (off by
   default). Its entities appear in Home Assistant.
2. Put the speaker in pairing mode near the Echo.
3. In Home Assistant, switch on the Echo's **Bluetooth speaker search**.
4. Within a minute the Echo pairs with the strongest device it hears that offers to play audio (a speaker,
   headphones, a PC) and plays on it.

**You cannot pick from a list.** Home Assistant reads the choices of an ESPHome select only when it connects, so a
list of speakers found would never be up to date. Keep only the speaker you want in pairing mode while the search
runs.

**After that it looks after itself:** the Echo connects again when the speaker comes back, and takes the speaker when
the speaker calls it as it switches on.

## In Home Assistant

| Entity | What it does |
|---|---|
| **Bluetooth speaker search** | Looks for a speaker in pairing mode and pairs with the strongest. |
| **Play on Bluetooth speaker** | Switches the sound between the speaker (on) and the Echo (off). |
| **Bluetooth speaker** | The speaker's name and state. |
| **Bluetooth speaker delay** | See [In time with your other players](#in-time-with-your-other-players). |

## Volume

- While the sound is on the speaker, the volume buttons, Home Assistant and Music Assistant set the **speaker's**
  volume, and the ring shows it. The speaker's own buttons move it too.
- Back on the Echo, the Echo's own volume returns.
- **With Bluetooth absolute volume** (most speakers have it), the Echo sends full level and the speaker turns it down,
  which sounds best. **Without it**, the Echo turns the sound down itself, as a stock Echo does.
- [Separate volumes](Music-and-volume.md#separate-volumes) work on the speaker too: the speaker is set to the loudest
  of them, and the Echo turns the others down.

## In time with your other players

A Bluetooth speaker plays a little late, by however much sound it buffers. With Music Assistant playing the same music
on several players, that puts the speaker behind the others.

**Music & Bluetooth › Play on a Bluetooth speaker › Bluetooth speaker delay** (also in Home Assistant), 250 ms by
default, 0 to 1000 ms, is how much the Echo allows for. Set it by ear: raise it if the speaker lags behind your other
players, lower it if it runs ahead. Every speaker differs; the Echo keeps one value.

## Music on the speaker, replies on the Echo

The Echo plays everything on one or the other, never music on the speaker and replies on the Echo at the same time:
Amazon's audio mixer on the Echo has a single output (and on the Echo Show 5, Android moves all of it). To get close
to it, an automation switches **Play on Bluetooth speaker** on when music starts and off when it stops.

**Music & Bluetooth › Play on a Bluetooth speaker › Stay connected when off** (off by default, settings page only)
makes that switch quick:

- Switched off, the speaker stays connected and only the sound moves back to the Echo. "Bluetooth speaker" shows
  "Standing by".
- Switching on again takes well under a second instead of a whole reconnect.
- If the speaker drops the connection meanwhile, the Echo connects again only once the switch is on.

What it costs (the settings page asks before you switch it on):

- The speaker stays taken: phones usually cannot connect to it.
- A battery speaker runs down sooner.
- Together with **Keep the speaker awake** (below), the Bluetooth stream never stops, which takes airtime from the
  Echo's Wi-Fi: they share one antenna.

## Limits

- **SBC only**, the basic Bluetooth audio codec every speaker has. One speaker at a time.
- **Setting it up needs ESPHome**, not Wyoming ([ESPHome or Wyoming](Advanced.md#esphome-or-wyoming)).
- **The Echo still listens for the wake word** while it plays on the speaker. How well it hears you over loud music
  from elsewhere in the room has not been measured yet.

## When something goes wrong

### The first word of every reply is cut off

Some speakers switch their amplifier off while the Echo is silent, and need about half a second to switch it on again
once sound comes: too late for the start of a reply.

**Music & Bluetooth › Play on a Bluetooth speaker › Keep the speaker awake** (off by default, settings page only)
plays a 20 Hz tone, very quiet (−50 dBFS), under everything: too low and too quiet to hear, so the speaker never hears silence.
Leave it off if your speaker plays replies whole.

With **Stay connected when off** as well, the Echo keeps sending that tone while standing by, against speakers that
switch themselves off when idle. Whether that works depends on the speaker.

### The search finds the wrong device

The Echo takes the strongest device in pairing mode it hears. Take the others out of pairing mode (or away), and
switch on **Bluetooth speaker search** again.

### A receiver in Bluetooth standby takes a few seconds to wake

Some AV receivers, such as Sony's, answer the first connection attempts while leaving Bluetooth standby with "limited
resources" (the log says `not reachable (0x0d)`) before they turn on. The Echo now tries again every second for up to
about a minute, then falls back to the slower retries. If it still does not wake, turn **BT STANDBY** on the receiver
(see its manual) and switch **Play on Bluetooth speaker** off and on again.

### The speaker plays behind or ahead of other players

Set **Bluetooth speaker delay** by ear: see [In time with your other players](#in-time-with-your-other-players).

### No sound from the Echo itself

While **Play on Bluetooth speaker** is on, all sound goes to the speaker, button sounds included. Switch it off to have
the sound back on the Echo.
