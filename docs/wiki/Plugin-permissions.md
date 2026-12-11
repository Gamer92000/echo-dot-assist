# What a plugin may do

When you install a plugin, the settings page lists what it may do, one line for each thing, and you accept that list
with a press of the Echo's action button. This page explains each of those lines: what it lets the plugin do, and
what it never lets it do. How to install a plugin, and everything else about them, is on [Plugins](Plugins.md).

> [!TIP]
> **The short version.** A plugin can do what its lines say and nothing else. It has no files, no network and none of
> the Echo's keys of its own. Be most careful with the lines that let it **hear** (the microphone, every request,
> calls) combined with lines that let it **send** (your network, the internet, a server): that pair is what could
> carry your words out of the house.

- [Every line at a glance](#every-line-at-a-glance)
- [Its data, the log and its server](#its-data-the-log-and-its-server)
- [Music, volume and what the Echo is doing](#music-volume-and-what-the-echo-is-doing)
- [Your network](#your-network)
- [The internet, any device at home, the whole log](#the-internet-any-device-at-home-the-whole-log)
- [Entities and actions in Home Assistant](#entities-and-actions-in-home-assistant)
- [Calls](#calls)
- [The buttons](#the-buttons)
- [A copy of each request](#a-copy-of-each-request)
- [Hearing the microphone all the time](#hearing-the-microphone-all-the-time)
- [Rules that hold whatever a plugin asks for](#rules-that-hold-whatever-a-plugin-asks-for)

## Every line at a glance

The lines are written as the install dialog shows them. Words in angle brackets are filled in from the plugin.

| The line at install | What it lets the plugin do | What it never can |
|---|---|---|
| Keeps up to *N* kB of its own data on this Echo | Save its own data, up to that size | Read anything else on the Echo |
| Reads the files you give it on its page (*lists*, up to *N* MB) | Use the files you upload on its card (wake word models, for instance) | Fetch files itself |
| Reads this Echo's technical log | Follow the Echo's log | See what was said, names, addresses ([list](#the-log)) |
| Reads this Echo's whole log, including what was said | Follow the whole log, private lines included | Be a community plugin or one from a file; see a wake word plugin's lines |
| Connects to the server you enter | Connect to the address you type on its card, at the ports its install named | Connect anywhere else, or pick its server itself |
| Sees when this Echo listens and speaks | Know: idle, listening, thinking, speaking, microphones off, the volume | Know what was said |
| Plays sound on this Echo's speaker, whenever it likes | Play as a music source, like Music Assistant or a phone | Keep playing once you pause it |
| Changes this Echo's volume | Set the volume, as the volume keys do | |
| Can be reached from your network, and sends to devices on it (*N* UDP ports of its own) | Talk to devices at home over UDP | Be reached from outside your network, or send outside it |
| Searches your network for its server (UDP port *N* ...) | Look for its server, once a second at most | Set what it finds as its server: only your click does |
| Takes connections from devices on your network (*N* TCP ports of its own) | Be connected to, like a speaker a phone plays to | Be reached from outside your network |
| Announces itself on your network, for devices to find (...) | Show up in other devices' lists (an AirPlay receiver, say) | Pretend to be Home Assistant or the Echo's own services |
| Keeps time with AirPlay 2 speakers and other devices on your network (PTP, UDP ports 319 and 320) | Keep in step with other speakers | Send outside your network, or to other ports |
| Connects to any device on your network (TCP, ports ...) | Connect to any home address it names, at those ports | Look up names, reach the Echo itself or your router's name service |
| Connects to the internet (TCP, port ...) | Connect to any address or name on the internet, at those ports | Reach your home network that way |
| Shows in Home Assistant: "*label*" (*kind*), ... | Have entities of its own on the Echo's device | Take over another entity's id |
| Home Assistant can tell it to: "*label*", ... | Have actions Home Assistant (and its card) can call | Be called by anything but Home Assistant's encrypted connection or an approved browser |
| Makes and takes calls: a call coming in is answered only at the Echo, one goes out only when Home Assistant or the settings page asks. Hears the room during a call | Ring the Echo, and make calls you start | Answer a call by itself, or hear the room before someone answers |
| Hears presses of this Echo's buttons, as Home Assistant's "Button" does | Know each press and hold Home Assistant's "Button" hears | Change what the button does |
| **Hears everything said to this Echo after the wake word or the button** | Get a copy of each request's audio | Hear anything between requests, or change a request |
| Reads what was said to this Echo and what it answered | Get the text of each request and reply | |
| **Hears this Echo's microphone all the time, to listen for its wake words** | Be the wake word engine | Have any way out: only files and its own data besides |

The two lines in bold are the ones the dialog shows in bold too.

## Its data, the log and its server

### Its data

*"Keeps up to N kB of its own data on this Echo."* The card shows how much the plugin keeps under **Its data**,
within the size you accepted.

- It goes when you remove the plugin.
- It stays when the plugin is updated, with what the old version saved as it stopped.
- A plugin is told to stop, and has up to 2 seconds to save, when it is switched off, updated or removed, and when
  hassmic itself restarts (an update, a restart or a reboot from the settings page). Not when the Echo loses power or
  hassmic crashes: then it goes on from what it saved last.
- [Copy plugins](Copying-plugins.md) has a row **What it keeps** for such a plugin. It
  is copied only if you pick it (it is usually about the Echo it was made on), sealed on its way, and never from a
  wake word plugin into one that is not. Both Echos need a version from 2026-11-21 or later for that: the page says
  "update it first" of an Echo that seals the older way.

### The log

*"Reads this Echo's technical log."* The card says **Reads the log** and how many lines the plugin was given. It
never gets:

- what was said to the Echo or what it answered,
- names of networks, devices, timers or light ring designs,
- media addresses, Amazon's login code, your home's country, Home Assistant's error texts,
- addresses of devices.

The settings page's own log shows such lines marked "(private)", and a wake word plugin's lines marked "(sealed)".
"Does not answer LOG ..." on the card means the plugin was built with an older kit and gets no more of the log: that
is for its author to fix.

### Its server

*"Connects to the server you enter."* The server is a setting on the plugin's card. The plugin connects to what you
enter there and nowhere else, at the ports its install named.

- Nothing happens until you enter one. A plugin that comes with a server of its own already filled in is refused.
- Changing or clearing it starts the plugin again. Cleared, it is unset.
- **Its server** on the card says when it last connected.

## Music, volume and what the Echo is doing

### Playing music

*"Plays sound on this Echo's speaker, whenever it likes."* For a plugin that is a player (a Squeezebox client, a
radio).

- It plays as music, beside Sendspin (Music Assistant) and a phone over Bluetooth: **the newest wins**, and the one
  playing before is paused.
- Its music plays at the music volume, goes quieter while the assistant listens and answers, and drives the light
  ring's music effects.
- The action button pauses and resumes it, "Alexa, stop" (your wake word, then "stop") pauses it.
- Home Assistant's media player of the Echo offers pause and play while such a plugin is switched on, and shows the
  plugin's state (playing, paused).
- It may start playing at any time, as the newest music source. Whatever pauses it (the action button, "stop",
  another source, Home Assistant) keeps it silent until it is resumed or starts anew, **whether the plugin obeys or
  not**.
- Its card says **Plays music** with what it plays.

### The volume

*"Changes this Echo's volume."* As the volume keys do: for a player whose server sets the volume.

### What the Echo is doing

*"Sees when this Echo listens and speaks."* The plugin learns: idle, listening, thinking, speaking, whether the
microphones are off, and the volume. Never what was said.

## Your network

"Your network" means the private addresses of your home network. The Echo's firewall lets nothing else reach these
ports.

### UDP ports of its own

*"Can be reached from your network, and sends to devices on it (N UDP ports of its own)."*

- The ports are between 28940 and 28999, kept for that plugin and shown on its card.
- Only devices on your network can reach them, and the plugin sends only to such devices.

### Searching for its server

*"Searches your network for its server (UDP port N, to every device on it)"* (or *"to the group a.b.c.d"*).

- One search a second at most, to the port its install named, never one of the Echo's own.
- The answers come to a UDP port of its own, which devices on your network can reach while it runs.
- What a search finds is **proposed** on its card ("Found 192.168.1.20 ... Use it?"). Only your click writes it into
  the plugin's server, and the plugin then starts again. A plugin never sets its server itself, and only an address
  on your network can be proposed.

### Taking connections

*"Takes connections from devices on your network (N TCP ports of its own)."*

- TCP ports between 28940 and 28999, kept for it and shown on its card with the connections it got.
- Devices on your network connect to it, as a phone connects to a speaker it plays to.
- Nothing from outside your network gets through, and nothing from the Echo itself.

### Announcing itself

*"Announces itself on your network, for devices to find (...)."* It shows up in other devices' lists under a name of
its own (an AirPlay receiver in a phone's list of speakers, say), always on one of its own ports.

- Its card shows the name and the kind of service.
- It cannot announce itself as Home Assistant, as this Echo's own services, or as another kind than its install named.

### Keeping time (PTP)

*"Keeps time with AirPlay 2 speakers and other devices on your network (PTP, UDP ports 319 and 320)."* These are the
Precision Time Protocol's own ports: an AirPlay 2 receiver keeps in step with the phone and the other speakers by
them.

- Shown on its card as **Keeps time (PTP)**.
- Only devices on your network reach them, and the plugin sends from them only to devices on your network, to those
  two ports.
- One plugin at a time has them.

## The internet, any device at home, the whole log

These three name exactly what the plugin may reach, for example:

- *"Connects to any device on your network (TCP, ports 80, 443)"*: any address of your home network the plugin names
  itself, at those ports, or at any port where it says "any port".
- *"Connects to the internet (TCP, port 443)"*: any address or name on the internet, but never an address of your
  home network. A plugin that needs both asks for both.
- *"Reads this Echo's whole log, including what was said."*

What holds for each:

- **On your network**, a plugin reaches devices by their address only: it cannot have a name looked up. And never at
  the name service's ports 53 and 853: your router answers there by asking the internet, which would be a way out for
  a plugin that should stay at home.
- **Neither** reaches the Echo itself, loopback, adb's port 5555, or a broadcast. The card shows when it last
  connected.
- **Your router's own public address** counts as one on the internet and answers like any server there: that can be
  its settings page or, through a port it forwards, a device of your home.

> [!WARNING]
> "Your network" is not a wall against the internet. A device on it that passes traffic on (a proxy, your router's
> own services, a box that fetches what it is told to) can carry what the plugin sends further. Give "your network"
> only to a plugin you would trust with the internet too.

**The whole log** is what the settings page's log shows you, the lines marked "(private)" included, but never a wake
word plugin's lines. Only plugins the plugin index lists as official may have it: a community plugin or one from a
file that asks for it is refused, and one whose official listing is gone does not start (its card says why).

## Entities and actions in Home Assistant

*"Shows in Home Assistant: ..."* and *"Home Assistant can tell it to: ..."*, each with the labels and kinds the plugin
brings.

**Entities**: sensors, switches, numbers, choices, buttons and events of its own on the Echo's device in Home
Assistant.

- They are named "Plugin *length of its id* *id*: *label*", for example "Plugin 9 testmusic: Position" (entity id
  `sensor.echo_dot_3_5695c4_plugin_9_testmusic_position`).
- Why such odd names: Home Assistant removes an entity that is no longer listed, and the next one to come along under
  the same entity id took it over, history and automations included. Named this way, no entity id of the Echo's own
  or of another plugin's can ever be made, so none is taken for another when a plugin is switched off and on again.
- Rename them in Home Assistant as you like: the Echo still knows them by its own name for them.

**Actions**: `esphome.<node>_p<length of its id>_<plugin>_<name>`, for example
`esphome.echo_dot_3_5695c4_p9_testmusic_search`, like the Echo's own `drop_in` action.

- An action without arguments can also be a button on the plugin's card.
- An entity can also be a read-only row on its card, under **What it shows** while the plugin runs and Home
  Assistant lists it: its label and what it shows now ("Connected", "21.5 °C"). It only shows you what Home Assistant
  is told anyway, so it asks for nothing at install, and an update that adds or takes away such a row needs no press.

When they come and go:

- Listed while the plugin is switched on (unavailable while it does not run).
- Gone when it is switched off, withdrawn, removed, updated to a version without them, or when plugins are switched
  off. Home Assistant reconnects to the Echo once for each such change.
- Only Home Assistant's own encrypted connection can set them or call the actions. Until Home Assistant has given
  the Echo its [encryption key](In-Home-Assistant.md#the-encryption-key) (it does so as it adopts the Echo), nothing it
  sets reaches the plugin, and the plugin's card says so.

## Calls

For a phone line's plugin, say, written by someone else (hassmic comes with none). Its line at install: *"Makes and
takes calls: a call coming in is answered only at the Echo, one goes out only when Home Assistant or the settings page
asks. Hears the room during a call"*. Each action that may start a call adds *"and have it place a call"*.

**A call coming in** rings as a [Drop In](Drop-In.md) does: the ringtone, the ring's call light, and on an Echo Show
the plugin's name beside the caller's ("Test phone: Mum").

- Answer it at the Echo: the action button or the screen's Answer. The ringtone stops as you press, and the light
  shows the call connected while the other side comes in.
- **Nothing else answers**: not Home Assistant, not the plugin's card, not an automation, and nothing answers by
  itself. The plugin hears nothing of the room until someone has.

**A call going out** starts only from one of the plugin's actions marked as placing calls, in Home Assistant (an
automation too) or with its button on the card.

- Each such call gives the plugin a one-time permission, good for ten seconds, for a call going out and nothing else.
- The call shows on the ring and the screen the whole time.
- An automation that calls the plugin's other actions cannot start a call.

> [!WARNING]
> "Answered only at the Echo" is about the Echo's own ring. What a call going out means on the other side is the
> plugin's business: a phone line's plugin could, for instance, use its "Call" action to pick up a call that is
> ringing at its server, and so connect to someone who called first. On the Echo that is a call going out, shown from
> its first moment, which you allowed by calling the action (or by an automation of yours calling it). **An automation
> that calls such an action can therefore connect a caller without anyone at the Echo.** Mark an action as placing
> calls, and call it from automations, only where that is what you want.

While a call is connected:

- It sounds like a Drop In: the call microphone where the Echo has one, the same echo suppression, music paused,
  and the call's volume where calls have their own.
- The action button, "Alexa, stop" (your wake word, then "stop"), "hang up" or the screen's End end it, on either side.

Limits:

- One call at a time: a Drop In while a plugin's call is on is refused as busy, and so is a plugin's call while a
  Drop In is on.
- Do not disturb and the microphones off refuse it.
- Three rings nobody answered within ten minutes stop the plugin ringing until the ten minutes have passed.
- Home Assistant sees the call only through the plugin's own entities (the "Drop In" entities are Drop In's). The
  card says **Calls** and whether one rings or is on.
- Its own lines in the log are private.

## The buttons

*"Hears presses of this Echo's buttons, as Home Assistant's "Button" does."* The plugin hears each press and hold of
the action and volume buttons that Home Assistant's "Button" event entity hears, at the same moment.

- Never the press that let a browser in, opened adb, accepted a plugin, ran a withdrawn one anyway or authorized a
  phone's setup.
- Never the hold that took off a copied plugin's note.
- Never a double or triple press that skipped a track.
- It only hears: what the button does on the Echo (the assistant, pause, answering a call) happens all the same.

It tells the plugin when someone is at the Echo and touches it, as it tells Home Assistant: give it only to a plugin
you would let know that. A wake word plugin cannot have it.

## A copy of each request

For a plugin that tells who is speaking, or keeps a log, written by someone else (hassmic comes with none). Its lines
at install: ***"Hears everything said to this Echo after the wake word or the button"*** (the audio) and *"Reads what
was said to this Echo and what it answered"* (the text).

**The audio** is exactly what Home Assistant is sent of each request: from the wake word, the button or a follow-up
question to the end of the request, the voices and the room behind them.

- Never between requests.
- Never while the microphones are muted: muting during a request ends its copy.
- Never on an Echo that did not answer the wake word (another Echo won).
- With Home Assistant listening for the wake word itself, only from Home Assistant's wake word on.

**The plugin only listens.** It cannot change, delay, end, start or answer a request: Home Assistant answers as
always. What the plugin finds goes to Home Assistant through its own entities (an event "Anna spoke", say), for your
automations. A plugin that falls behind loses parts of its copy; Home Assistant loses nothing.

**The text** is what speech-to-text understood and the reply (with Wyoming only what was said), also while "Last
heard" and "Last reply" are off. A "stop" the Echo acted on itself is not passed on.

**Two presses.** A plugin that hears every request and can also send what it hears somewhere (to a server you enter,
to devices on your network, to the internet) needs the action button twice:

1. Press the button once, as for any install.
2. The page then shows a screen of its own, which says where the plugin could send what it hears ("This plugin hears
   every request and can send what it hears to the server you enter.", or "to the internet and your network").
3. Ask for the second press there, and press the button once more. The Echo installs nothing without it.

A copy from another Echo asks for the second press on the Echo it goes to, and an update that gives such a plugin a
way out asks for both again. The plugin index lists such a plugin with the internet only as an official one.

**Not beside a wake word engine you cannot vouch for.** If your wake word engine is a plugin from a file or a
community plugin, its false wake words would open the microphone to the listener. So the Echo:

- refuses to install a listener while such an engine is chosen,
- refuses to choose such an engine while a listener is switched on,
- does not start the listener if both are there all the same (its card says why).

The top of the Plugins page names every plugin that hears requests while it runs, and each one's card says how many
requests it had and whether it lost parts of them. Its own lines in the log are private.

## Hearing the microphone all the time

*"Hears this Echo's microphone all the time, to listen for its wake words."* This is a wake word engine, such as
microWakeWord. It hears what the Echo's own wake word engine hears.

- **Besides it a wake word plugin can only have the files you give it and its own data**: no network, no Home
  Assistant entities, no buttons, no way to send anything anywhere. A package that asks for more is refused.
- Its lines in the log are sealed: no other plugin ever reads them, not even one with the whole log.
- How it becomes the engine and what happens when it is down: [Plugins](Plugins.md#a-plugin-as-the-wake-word-engine).

## Rules that hold whatever a plugin asks for

- A plugin has no files, no network and none of the Echo's keys of its own: it runs as a user of its own, inside a
  filter that leaves it no files and no sockets of its own making. Everything it gets comes through the Echo, which
  checks each request against what you accepted.
- The Echo's firewall lets nothing out from a plugin's own user at all; every connection a plugin has is one the Echo
  made for it, under the rules above.
- A later version of a plugin that asks for more than you accepted waits for the button again
  ([updates of a plugin](Plugin-index.md#updates-of-a-plugin)).

For writers of plugins: the capabilities, their parameters and the manifest are in the design document,
[docs/plugins.md](../plugins.md#33-capabilities). What the sandbox does and does not protect against:
[security](../SECURITY.md#plugins).
