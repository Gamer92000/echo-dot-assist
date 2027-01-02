# Music and volume

How the Echo plays music, how loud it plays everything, and how it fetches what Home Assistant gives it to play.
Playing *on* a Bluetooth speaker has [a page of its own](Bluetooth-speaker.md), and so do
[Drop In](Drop-In.md) and [phone calls](Phone-calls.md).

> [!TIP]
> **The short version.** Music Assistant finds the Echo by itself and, with Home Assistant 2026.11 and Music
> Assistant 2.10.9 or later, sets it up by itself too. Phones play on it over Bluetooth once you switch on Home
> Assistant's "Bluetooth pairing" switch. While you talk to the Echo, its music goes quieter; if it does not go quiet
> enough for your commands to be understood, raise **Music ducking**.

- [Where music comes from](#where-music-comes-from)
- [Music Assistant](#music-assistant)
- [Music from a phone over Bluetooth](#music-from-a-phone-over-bluetooth)
- [The music goes quiet while you talk](#the-music-goes-quiet-while-you-talk)
- [Volume](#volume)
- [Separate volumes](#separate-volumes)
- [Speaker gain: louder than full volume](#speaker-gain-louder-than-full-volume)
- [Force the built-in speaker](#force-the-built-in-speaker)
- [Equalizer](#equalizer)
- [Home Assistant on HTTPS](#home-assistant-on-https)
- [When something goes wrong](#when-something-goes-wrong)

## Where music comes from

| Source | How it reaches the Echo |
|---|---|
| **Music Assistant** | The Echo is a Sendspin player (Sendspin is Music Assistant's own way of streaming to speakers). |
| **A phone over Bluetooth** | The phone plays on the Echo as on any Bluetooth speaker. |
| **Home Assistant's media player** | `media_player.play_media` on the Echo's media player: a radio stream, a sound file. |

**One source plays at a time, and the newest wins.** A phone that starts playing over Bluetooth pauses Music
Assistant (the whole group the Echo is in), and Music Assistant starting on the Echo pauses the phone.

To stop or carry on:

- **"Alexa, stop"** (your wake word, then "stop") pauses the music. More in
  ["Alexa, stop"](Talking-to-your-Echo.md#alexa-stop).
- **The action button** pauses and resumes it.

## Music Assistant

Music Assistant finds the Echo on your network by itself.

**Pairing.** Music Assistant has to be paired with the Echo before it may play there. Pairing proves to the Echo that
this is your Music Assistant: an unpaired connection is encrypted with a key everyone knows, so anything on your
network could play on the Echo or get in between.

- **Home Assistant 2026.11 and Music Assistant 2.10.9 or later:** nothing to do. The Echo tells Home Assistant its
  Sendspin id, and Home Assistant hands Music Assistant the Echo's pairing token, only over the encrypted
  connection. This needs the Echo to have its
  [encryption key](In-Home-Assistant.md#the-encryption-key) from Home Assistant, which it gets when you add it.
- **Older versions:** pair it by hand with the Echo's token. You find it in Home Assistant as the diagnostic entity
  "Sendspin pairing token" (disabled by default: enable it first), and at the end of the guided setup. The steps
  are in your model's install instructions, "Optional: Music Assistant" (for example
  [the Echo Dot 3's](../../devices/donut/README.md#6-optional-music-assistant)).
- **Music & Bluetooth › Music Assistant › Music Assistant without pairing** (off by default) lets any Music
  Assistant on your network play here without the token.

**Good to know:**

- **When Music Assistant restarts**, the Echo announces itself on the network again until Music Assistant is back:
  after 30 seconds, then less and less often, at most every 30 minutes.
- **Another subnet or VLAN:** Music Assistant cannot see the Echo's announcements there. Add `<echo-ip>:28928` under
  Music Assistant's Sendspin provider, "Manual IP addresses for discovery". The port is needed: an address alone means
  Sendspin's usual port 8928, which is not the Echo's.
- **Both versions of Sendspin work**: Sendspin 1.0 of Music Assistant 2.10.8 and later, and the earlier draft of
  Music Assistant up to 2.10.6. The Echo uses whichever the server speaks, each time it connects.
- **Several Echos as one speaker** (Music Assistant 2.11's multi-channel speakers: a stereo pair, for example): Music
  Assistant tells each Echo which speaker it is part of and which channel it plays, and the Echo keeps that. Only a
  paired Music Assistant may tell it, or any while the Echo is paired with none. Music Assistant 2.10.7 and 2.10.8 do
  not know these speakers and write one warning per Echo into their log when they start ("declared unrecognized
  supported_commands"): nothing is wrong, music plays as before.
- **On an Echo Show**, Music Assistant's library, search and queue are on the screen too: see
  [Echo Show](Echo-Show.md).

## Music from a phone over Bluetooth

Phones play on the Echo as on any Bluetooth speaker. Pairing, the "Connected to …" announcements and their chimes are
on [Music from a phone](Music-from-a-phone.md).

## The music goes quiet while you talk

From the moment the Echo hears the wake word until the reply has ended, it turns its music down (Music Assistant and
a phone over Bluetooth alike), so that it hears you and you hear the reply. This is called ducking.

**Sound › Speaker › Music ducking** sets how far: 16 dB by default, from 0 (ducking off) to 60 (silence). Raise it if
the Echo has trouble understanding you over loud music or an audiobook: the quieter the music in what the microphones
hear, the better speech-to-text understands you.

### With several Echos

When several Echos hear the wake word, each of them turns its music down, by its own **Music ducking**, until the
Echo that answers is done. This needs wake word arbitration on, on every Echo involved
([Several Echos](Several-Echos.md)). Two Echos in one room playing the same Music Assistant group both go quiet for your
command and the reply. An Echo in another room, which did not hear you, plays on.

- The Echos tell each other over their own network, without Home Assistant and without touching the volume: the
  answering Echo says every 2 seconds that it is busy, and then that it is done.
- A follow-up question keeps the others down for your answer too.
- Music that Home Assistant then plays on the answering Echo (a radio you asked for) does not keep the others down.
- If the "done" is lost on the way, the music comes back about 7 seconds after the last "busy".
- **Sound › Speaker › Duck for other Echos** (on by default) switches this off for one Echo: its music then drops
  only when it answers itself.

With **Arbitration and Drop In in detail** on (System page, **What the log keeps**), the log says
`duck: echo-living-room answers what we heard too, music down until it is done`, then
`duck: echo-living-room is done, music back`, or, when the "done" was lost,
`duck: nothing from echo-living-room for 6500 ms, music back`.

## Volume

The Echo has one volume, from 0 to 100, set from wherever you like: the volume buttons, Home Assistant's media
player, Music Assistant, or **Sound › Volume** on the [settings page](Settings-page.md).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-sound--volume-dark.png">
  <img alt="The Volume card on the settings page: a choice between One volume for everything and Separate volumes, and one Volume slider at 40 %." src="img/settings/card-sound--volume-light.png">
</picture>

### Even volume steps

**Sound › Speaker › Even volume steps**, on by default. Every point of the volume is the same step:

- each point is 0.5 dB, each press of a volume button 5 dB (with the usual
  [step of 10 points](Buttons.md#the-volume-buttons));
- 1 is about 50 dB under full: quiet, but you hear it;
- 100 is full, as loud as a stock Echo;
- 0 is silent.

**Why:** a stock Echo's steps are uneven. The Echo Show 5 has only 31 volume steps of its own for the 100 points (three
or four points play the same), and puts 46 dB of change in the bottom half and only 20 in the top. The Echo Dot 2
gets 1 dB louder from 60 to 70, and 10 dB from 90 to 100.

**How:** the Echo sets its own volume to the nearest step above, by a curve measured on that model, and turns the
sound down the rest of the way itself. These Echos' speakers play 16-bit audio, so that loses nothing.

**What changes against a stock Echo:** low volumes are louder (an Echo Show 5 at 10 is 45.5 dB under full instead of
51), middle ones somewhat quieter (50 is 25 dB under full instead of 20 to 22).

- Switched off, the Echo's own steps come back.
- A Bluetooth speaker that sets its own volume is set to the number as before.
- Copied with the settings to other Echos ([export and import](Settings-page.md#export-and-import)).

## Separate volumes

Normally one volume covers everything the Echo plays. On **Sound › Volume**, choose **Separate volumes** and five
kinds of sound each get a volume of their own, 0 to 100 %:

| Kind | What it covers | In Home Assistant |
|---|---|---|
| **Music** | Music Assistant, Bluetooth from a phone, `media_player.play_media` (not announcements) | the media player's volume |
| **Voice replies** | what the voice assistant says, and announcements (also `tts.speak`, or `play_media` with `announce` on the media player) | "Assistant volume" |
| **Echo sounds** | the wake sound, button presses, the Bluetooth and Drop In chimes | "Sounds volume" |
| **Timers** | the ring of a finished timer | "Timer volume" |
| **Calls** | the other side of a [Drop In](Drop-In.md) call or a [phone call](Phone-calls.md); shown only while one of the two is on | "Call volume" |

The volume buttons' own tone is not an Echo sound: it plays at the volume the buttons have just set, so you hear the
step (at 0, as quiet as the lowest step).

**Own volume or Follow music.** Voice replies, Echo sounds, Timers and Calls each have two choices:

| Choice | What it does |
|---|---|
| **Own volume** | A volume of its own, as the slider says. |
| **Follow music** | Plays a set number of points above or below the music, and moves with it. Timers set 20 above music at 40 play at 60. Home Assistant then has no number for it: the media player's volume and the volume buttons move both. |

Calls start on **Follow music**.

**The volume buttons** change what is playing: a Drop In call, a reply (the ring shows the steps in cyan), a ringing
timer, otherwise the music.

**Good to know:**

- The same number sounds the same on every slider. With [even volume steps](#even-volume-steps) off, it also sounds
  as that volume does on a stock Echo: measured on an Echo Dot 2 (within 0.3 dB) and on an Echo Show 5, whose top
  end is much flatter and bottom end steeper than the Dot's. Other models use the Dot 2's curve until someone
  measures theirs (how: [Volume curve](../../devices/README.md#volume-curve), for developers).
- **On a Bluetooth speaker** that sets its own volume, the speaker is set to the loudest of the volumes and the Echo
  turns the others down, as on its own speaker. How loud a number is then depends on the speaker. The speaker's own
  buttons move the music.
- **Copying settings** to another Echo ([Compare & copy](Settings-page.md#compare-and-copy), export) takes the
  choices and the "above or below the music" numbers, never a volume itself: like the Echo's volume, that belongs to
  the room it is in.

## Speaker gain: louder than full volume

**Sound › Speaker › Speaker gain**, +0 dB by default, settings page only. For an Echo that is too quiet even at full
volume.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-sound--speaker-dark.png">
  <img alt="The Speaker card on the settings page: Speaker gain at 0 dB, Music ducking at +16 dB, and Even volume steps switched on." src="img/settings/card-sound--speaker-light.png">
</picture>

It raises the gain in front of the speaker, above where Amazon leaves it, so everything the speaker plays gets
louder at every volume step. The 3.5 mm jack and Bluetooth speakers keep their level. The slider goes as far as your
Echo allows:

| Echo | Range | What it turns up |
|---|---|---|
| Echo Dot 2, Echo 2 | +0 to +12 dB | the sound chip's headphone driver gain |
| Echo Dot 3 | +0 to +2 dB | the amplifier's output level: all it has above Amazon's setting |
| Echo Dot 4 | +0 to +6 dB with a Maxim amplifier, +0 to +4 dB with a TI one | the amplifier |
| Echo Dot 5, with or without clock | +0 to +6 dB | its Maxim amplifier |
| Echo Show 5 | +0 to +12 dB, in steps of 1.5 dB (each dB you set goes to the nearest step) | the sound chip's line out |
| Echo Show 5 2nd gen | depends on the parts in your unit: as the Show 5 with a Realtek sound chip, +0 to +4 dB with a TI amplifier, +0 to +6 dB with a Maxim one | the sound chip or amplifier |
| Echo Show 8 1st gen | as the Show 5, and down to −6 dB, since it is loud at full volume already | the sound chip's line out |
| Echo Show 8 2nd gen | +0 to +9 dB, in steps of 0.5 dB; the top stays below where bass distorts | the amplifier's digital volume |

Other models have no Speaker gain.

> [!WARNING]
> Raise it one step at a time and turn it down at the first crackle. Loud music near full volume distorts above
> what your speaker takes, and a speaker played distorted for long can be damaged. Owners of an Echo Dot 2 found
> +6 dB loud and clean at full volume, but speakers differ: some Dot 2s are much louder than others at the same
> gain.

For the same reason, Speaker gain is not copied to other Echos with the settings.

## Force the built-in speaker

**Sound › Force built-in speaker** (off by default): plays through the Echo's own speaker even when the 3.5 mm jack
detector reports a cable plugged in. It is for an Echo whose jack detector is stuck: with the jack empty it still reads
"plugged in", so Amazon's mixer sends all audio to AUX and the built-in speaker's amplifier stays muted.

When on, the Echo presents an empty jack to Amazon's mixer and unmutes its speaker. While it is on, the 3.5 mm jack
never plays, even with a cable connected. Switching it on or off restarts Amazon's audio mixer, so sound and the
microphone drop out for a few seconds. Your Echo's files are left untouched; a reboot restores stock behaviour until
the setting is applied again. On models without a jack (the Echo Dot 5), or without Amazon's mixer (the Echo Shows and
the Echo Input), the switch is not shown.

## Equalizer

**Sound › Equalizer**: bass, mid and treble, each from −6 to +6 dB, 0 by default. It is Amazon's own equalizer, applied
to everything the Echo plays: replies, timers, music, Bluetooth. **Flat** puts all three back to 0. Home Assistant
has them as number entities too.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-sound--equalizer-dark.png">
  <img alt="The Equalizer card on the settings page: Bass, Mid and Treble sliders at 0 dB, and a Flat button." src="img/settings/card-sound--equalizer-light.png">
</picture>

## Home Assistant on HTTPS

The Echo fetches every reply, announcement and media file itself, from the address Home Assistant gives it:
`http://` or `https://`. Usually that is Home Assistant's internal URL (Settings › System › Network) or its local IP
address, over plain `http://`, and there is nothing to set.

**If Home Assistant serves HTTPS itself** (`ssl_certificate` under `http:` in its configuration), it gives out its
**external** URL instead, to every device, not only the Echo. So:

1. **The Echo must reach that name from inside your network**: either your router sends it back in (called NAT
   loopback or hairpinning), or a local DNS entry points the name to Home Assistant. The port counts too: the
   address keeps the port your router forwards (`:8443`, say), so a local DNS entry only helps when Home Assistant
   itself listens on that port. Setting an internal URL in Home Assistant changes nothing here: with
   `ssl_certificate` set, Home Assistant prefers the external URL and never hands out an internal one that is an IP
   address. Ways around it: Home Assistant on the same port inside and out plus a local DNS entry for just that name;
   or no external URL set in Home Assistant; or HTTPS done by a reverse proxy in front of Home Assistant, so Home
   Assistant itself serves plain `http://` and hands out its local address.
2. **The certificate must check out.** By default the Echo checks it against the certificate authorities its firmware came
   with, as a browser does. A self-signed certificate, or one that does not name the address Home Assistant gives
   out, is refused: the reply stays silent, and the log says
   `the certificate of <name> does not check out: ...`.
3. **The Echo's clock must be right**, or a valid certificate looks "not yet valid": see
   [Time and time zone](In-Home-Assistant.md#time-and-time-zone).

Every TLS version Home Assistant offers works, "Modern" (TLS 1.3 only) included: the Echo speaks TLS 1.2 and 1.3
itself.

**If you run your own certificate authority (CA):** keep **Check HTTPS certificates** on.

1. Go to **System › Home Assistant media › Import**.
   Choose one **public CA certificate** in PEM format. Keep the private key on the machine that signs certificates.
   The page refuses a server's certificate, a file with several certificates, a CA that has expired or whose key is
   too weak, and a CA limited by Name Constraints, which the Echo cannot check.
2. Give the exact HTTPS address used for media, including the port if it differs from 443, for example
   `https://media.example:8443`. Leave off the path. Compare the SHA-256 fingerprint with your CA's before confirming.
3. Play an announcement. If it stays silent, check the name on the server certificate and the Echo's clock.
   **Replace** and **Remove** apply to new requests. An invalid import leaves the previous setting in place.

What comes from this address the Echo always checks against your CA, and against nothing else. If the server sends the
Echo on to another address, that one is checked against the authorities the Echo came with, and a plain `http://` one
is refused. Updates, plugins and Music Assistant do not use your CA. It stays on this Echo and is not in the settings
file.

**System › This Echo › Check HTTPS certificates**, on by default. Switched off, the Echo takes any certificate, so a
self-signed one works too, but then anyone on your network could pass the Echo audio of their own in place of Home
Assistant's. Only the address you gave a CA for is still checked. The same setting covers a Music Assistant given as `https://` or `wss://` on an
[Echo Show](Echo-Show.md). Plain `http://` addresses are not affected.

## When something goes wrong

### No sound from replies, announcements or media

The Echo fetches each of them itself, from the address Home Assistant or Music Assistant gives it (see
[Home Assistant on HTTPS](#home-assistant-on-https)).

- **The Echo must be able to look up the name** in that address (through your router's DNS; `.local` names work)
  and reach it.
- **On a network without internet**, the address must be one inside it.
- **The log says what failed**: `net: cannot resolve <name>` (the name is unknown), or for every address the name
  stands for, its kind and what came back: `media: https://<name>:8443/...: <name>:8443: IPv6, public: connect: No
  route to host; IPv4, public: connect: no answer within 10 s`. The address itself is left out of the log.
- **"public" from inside your network** means the name points at your router's internet address, as names for reaching
  Home Assistant from outside do (a DynDNS or MyFRITZ name, for example). The Echo is inside, so your router must send
  the connection back in (called NAT loopback or hairpinning), on that port. Many routers do not, and over IPv6 a
  router's own address usually leads nowhere. See [Home Assistant on HTTPS](#home-assistant-on-https) for the ways
  around it.
- **"local" and still nothing**: the device at that address is off, or nothing listens on that port.
- **Very long addresses are not fetched.** The Echo takes addresses of up to 8191 characters, which is more than
  servers usually accept. For a longer one the log says `an address of <length> bytes, longer than the 8191 this
  Echo takes: not fetched`. Nothing plays, and Home Assistant shows the announcement as not played or the player as
  idle. A sound to play before an announcement that is too long is left out, and the message plays without it.
- **No button sounds either?** Check the volume (and, with [separate volumes](#separate-volumes), each kind's), and
  whether a [Bluetooth speaker](Bluetooth-speaker.md) has taken the sound.

### Replies stay silent with Home Assistant on HTTPS

The log says `the certificate of <name> does not check out`. The certificate is self-signed or does not name the
address Home Assistant gives out, or the Echo's clock is wrong. If your own certificate authority signed it, import that
CA; if you did, its certificate may have expired, or the address may not be the one you gave. See
[Home Assistant on HTTPS](#home-assistant-on-https).

If the log says `Cannot read the media CA`, nothing plays over HTTPS until you replace or remove it under
**System › Home Assistant media**.

### A reply plays twice, or starts over

With some voice assistants the Echo starts speaking before Home Assistant has finished the request. If the reply
stops coming in the middle, for example while the assistant waits on a slow tool, the Echo gives up after 15 seconds
with nothing new. The log then says `nothing came for 15 s`. When Home Assistant finishes the request, the Echo plays
the whole reply again from the start, so you hear the rest. A reply that played to its end is not played again. One
you stop is usually not played again either, but if you stop it during that pause, it can still start over.

There is nothing to change on the Echo. A faster model or tool avoids the pause.

### Music Assistant does not find the Echo, or cannot play on it

- **Another subnet or VLAN:** add `<echo-ip>:28928`, with the port, under Music Assistant's Sendspin provider,
  "Manual IP addresses for discovery".
- **It finds the Echo but may not play:** it is not paired. With Home Assistant 2026.11 and Music Assistant 2.10.9 or
  later that happens by itself once Home Assistant has given the Echo its
  [encryption key](In-Home-Assistant.md#the-encryption-key); with older versions pair it by hand
  ([Music Assistant](#music-assistant)).
- **After Music Assistant restarted:** give it a moment. The Echo announces itself again, after 30 seconds and then
  less often.
- **It worked, then after a while of nothing playing music hangs at 0:00, until Music Assistant is restarted:** a
  dropped connection that Music Assistant was not allowed to make again. Fixed in the updates from 18 December 2026;
  update the Echo.

### A phone does not pair, or no "Connected to …" words

See [Music from a phone](Music-from-a-phone.md#when-something-goes-wrong).

### Commands over loud music are not understood

Raise **Sound › Speaker › Music ducking** (16 dB by default; 60 is silence while you talk). See
[The music goes quiet while you talk](#the-music-goes-quiet-while-you-talk).

### One source stops when another starts

That is on purpose: one source plays at a time, and the newest wins. A phone starting pauses Music Assistant, and the
other way round.

### The Echo is too quiet at full volume

Raise [Speaker gain](#speaker-gain-louder-than-full-volume), a step at a time, where your Echo has it.

### Low volumes are too loud, or the volume jumps

With **Even volume steps** on (the default) each point is the same 0.5 dB step, so low numbers are louder than on a
stock Echo. Use a lower number, or switch [Even volume steps](#even-volume-steps) off for the Echo's own steps.
