# Phone calls over Bluetooth

The Echo as your phone's hands-free speakerphone, the way a car kit is: calls ring on the Echo, and you talk through
its speaker and microphones. It uses Bluetooth's hands-free profile (HFP).

> [!TIP]
> **The short version.** Switch on **Features › Phone calls over Bluetooth**, then pair your phone with Home
> Assistant's "Bluetooth pairing" switch (again, if it was paired before). A call rings on the Echo: press the action
> button or say "Alexa, answer". Press the button again or say "Alexa, hang up" to end it.

- [Which Echos](#which-echos)
- [Setting it up](#setting-it-up)
- [When a call comes in](#when-a-call-comes-in)
- [Where a call talks: the phone decides](#where-a-call-talks-the-phone-decides)
- [A second call](#a-second-call)
- [Volume and sound](#volume-and-sound)
- [In Home Assistant](#in-home-assistant)
- [When something goes wrong](#when-something-goes-wrong)

## Which Echos

| Echo | Status |
|---|---|
| Echo Dot 2, Echo Dot 3, Echo Dot 5, Echo Show 5 | works; measured where each model's Bluetooth chip puts a call's audio |
| Echo 2nd gen, Echo 4, Echo Dot 4, Echo Dot 5 with clock, Echo Show 5 2nd gen, Echo Show 8 1st gen | set up from their firmware, not tried on them yet |
| Echo Input | the same, from its firmware; the call plays on its jack or a Bluetooth speaker |
| Echo Show 8 2nd gen | calls ring and can be rejected; an answered call was only noise. A fix is in since 31 December 2026, not tried yet |

The details for developers: [docs/re-hfp.md](../re-hfp.md); issue
[#233](https://github.com/Gamer92000/echo-dot-assist/issues/233).

## Setting it up

1. On the [settings page](Settings-page.md), switch on **Features › Phone calls over Bluetooth** (off by default).
2. In Home Assistant, switch on the Echo's **Bluetooth pairing** switch, as for
   [music from a phone](Music-from-a-phone.md#pairing-a-phone). That switch is there only while
   **Music & Bluetooth › Bluetooth audio from phones** is on (it is by default).
3. Pick the Echo in your phone's Bluetooth settings.

**A phone paired before you switched the feature on must be paired again**: forget the Echo on the phone, then pair
anew. A phone looks at what the Echo offers only when it pairs.

While the feature is on, every phone paired with the Echo sends its calls here whenever it is connected.

When a phone drops off (out of range, the Echo restarting), the Echo calls it back and connects for calls again, as
for music: see [When a phone drops off](Music-from-a-phone.md#when-a-phone-drops-off).

## When a call comes in

The Echo rings with its call animation, and the phone rings too.

**To answer:**

- press the action button;
- or say "Alexa, answer" (or any of [Drop In's words](Drop-In.md#answering-by-voice)). No setting is needed for phone
  calls.
- or press "Answer phone call" in Home Assistant.

The call then talks through the Echo's speaker, and its microphones go through Amazon's call processing (echo
cancelling, noise reduction, an even level; see [How the call sounds](Drop-In.md#how-the-call-sounds)).

> [!NOTE]
> While a phone call rings, those words answer it in any request, a question Home Assistant asks back included: an
> "accept" meant for Home Assistant answers the phone instead.

**To end it:** press the action button, say "Alexa, stop" or "Alexa, hang up", or press "End phone call" in Home
Assistant (which also rejects a call that still rings).

**When the Echo does not ring:** with do not disturb on or the microphones off, the Echo stays quiet and only the
phone rings. "Phone call" in Home Assistant still says `ringing`.

**One call at a time on the Echo:** during a [Drop In](Drop-In.md), a phone's call stays on the phone.

## Where a call talks: the phone decides

As with a car kit, the phone chooses where a call talks:

- A call answered on the phone talks on the Echo when the phone sends its audio over Bluetooth. Most phones do that
  for a connected hands-free device.
- The phone's audio picker moves it back to the handset.
- "Take the phone call here" in Home Assistant brings a call that talks on the phone to the Echo.

> [!WARNING]
> This means a paired phone can switch on the Echo's microphone for a call, without anyone at the Echo. The ring
> shows the call animation meanwhile, and "Phone call" says `connected`. **Pair only your own phones.** To unpair
> one, forget the Echo on that phone. More in [Security: Bluetooth](../SECURITY.md#bluetooth).

**Only for calls.** The Echo's microphone goes to the phone only while the phone has a call (or one dialled or answered
here). An audio connection the phone opens without a call (its voice assistant, an app) is refused.

**One phone at a time.** The first device that connects for calls has the Echo's calls.

- A phone takes that place from a device that is not a phone and has no call. An Android TV box paired for music, for
  example, connects for calls too, and most have no setting against it.
- Another phone waits, and gets the place when the first disconnects.
- A device that is not a phone is turned away until it connects again.

## A second call

A call that comes in while you are on one (call waiting), or one on hold, shows in "Phone call waiting" in Home
Assistant: its caller, or `unknown` where the phone gives none. It is empty when there is none.

- **The action button** answers a waiting call and puts the one you were on on hold.
- **"Switch phone call"** in Home Assistant does the same, and switches back and forth between the two.
- **Ending the call you are on** ("End phone call", the action button, "Alexa, hang up") brings the held one back.
- A waiting call you do not answer stops when the caller gives up. You can also answer or reject it on the phone.

## Volume and sound

**Volume.** A call plays at the Echo's call volume: the normal volume, or **Call volume** with
[separate volumes](Music-and-volume.md#separate-volumes).

- During a call, the phone's volume keys move it, and the Echo's volume buttons and Home Assistant move the phone's.
- Outside a call, the phone's volume does not touch the Echo's.

**Sound.** Wideband (HD voice, 16 kHz) where the phone offers it, which most phones do; narrowband (8 kHz)
otherwise. Measured on the Echo Dot 2, Dot 3, Dot 5 and Echo Show 5; on the Echo 2nd gen, Echo 4, Echo Dot 4, Echo Dot 5 with clock,
Echo Input, Echo Show 5 2nd gen and Echo Show 8, which have the same Bluetooth chips, not tried yet.

## In Home Assistant

Listed while **Phone calls over Bluetooth** is on:

| Entity | What it shows or does |
|---|---|
| **Phone call** | `no phone`, `idle`, `ringing`, `calling`, `connected` (talking on the Echo) or `on the phone` (talking on the handset: the phone kept the audio) |
| **Phone caller** | the number, or the name the phone gives |
| **Phone** | the connected phone's name |
| **Phone call waiting** | a second call's caller ([A second call](#a-second-call)) |
| **Answer phone call** | answers a ringing call |
| **End phone call** | ends the call, or rejects a ringing one |
| **Take the phone call here** | brings a call that talks on the phone to the Echo |
| **Switch phone call** | answers a waiting call, or switches between two |
| the action `esphome.<echo>_phone_call` | has the phone call `number:`, with the call on the Echo |

```yaml
action: esphome.echo_dot_3_5695c4_phone_call
data:
  number: "+15550100"
```

Answering, taking a call here, switching calls and calling out work only from Home Assistant itself, over its
encrypted connection, as with Drop In.

## When something goes wrong

### Calls do not ring on the Echo

- **The phone was paired before the feature was on.** Forget the Echo on the phone and pair it again: a phone looks
  at what the Echo offers only when it pairs.
- **Do not disturb is on, or the microphones are off.** Then only the phone rings.
- **Another device holds the Echo's calls.** One device at a time: a phone takes the place from a TV box or the like
  that has no call, and another phone waits until the first disconnects.
- **A Drop In is running.** The phone's call stays on the phone.
- **The phone dropped off** and is not back yet. The Echo calls it back by itself
  ([When a phone drops off](Music-from-a-phone.md#when-a-phone-drops-off)); pick the Echo on the phone to be quicker.

### A call answered on the phone talks on the Echo, or the other way round

The phone decides where a call talks. Move it with the phone's audio picker, or bring it to the Echo with "Take the
phone call here". See [Where a call talks](#where-a-call-talks-the-phone-decides).

### "Accept" meant for Home Assistant answered the phone

While a call rings, the answer words work in any request. Wait until the call stops ringing, or use other words.

### The other side sounds muffled

The phone did not offer wideband (HD voice), so the call runs at narrowband (8 kHz). Most phones offer wideband; there
is nothing to set on the Echo for it.
