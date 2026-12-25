# Wake words

Which word wakes your Echo, which engine listens for it, and the settings that help the Echo hear where the word
ends. What happens after the wake word (the tone, how a request ends, "Alexa, stop") is on
[Talking to your Echo](Talking-to-your-Echo.md).

> [!TIP]
> **The short version.** Keep Amazon's engine: it hears best. Pick the word in Home Assistant, with the "Wake word"
> select on the Echo's device page. For a word other than "Alexa", or "Alexa" in your own language, use
> **Download from Amazon** on the settings page. Check that **Language you speak** says the language you speak at
> home.

- [The three engines](#the-three-engines)
- [Amazon's wake words](#amazons-wake-words)
- [Two wake words](#two-wake-words)
- [Home Assistant listens for the wake word](#home-assistant-listens-for-the-wake-word)
- [microWakeWord (built in, deprecated)](#microwakeword-built-in-deprecated)
- [The language you speak](#the-language-you-speak)
- [Learning your home](#learning-your-home)
- [When something goes wrong](#when-something-goes-wrong)

## The three engines

A wake word engine is the part that listens all the time for the wake word. You pick it on the
[settings page](Settings-page.md) under **Wake word › Engine › Wake word engine**.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-wake--engine-dark.png">
  <img alt="The Engine card on the settings page's Wake word page: Amazon's engine (Default), microWakeWord built in (Deprecated), and Home Assistant, with a link to compare what each one gives and costs." src="img/settings/card-wake--engine-light.png">
</picture>

| | Amazon's (default) | microWakeWord (built in, deprecated) | Home Assistant's |
|---|---|---|---|
| Words | "Alexa"; "Echo", "Computer" and more downloaded from Amazon | Okay Nabu, Hey Jarvis, Hey Mycroft, Alexa, your own | any openWakeWord model, your own too |
| How well it hears | best | **much worse** | depends on the model |
| "Alexa, stop", and listening more keenly while something plays | yes | no | no |
| Only the nearest Echo answers ([Several Echos](Several-Echos.md)) | yes, by how clearly Amazon's audio processing heard the word | yes, by how loud it was: a rougher guess | no: Home Assistant lets the first one answer |
| Runs | on the Echo | on the Echo | in Home Assistant, with the microphone streamed to it all the time (about 256 kbit/s) |

A [plugin](Plugins.md) can be a wake word engine too, such as the microWakeWord plugin. It then shows up as a
fourth choice here.

## Amazon's wake words

"Alexa" comes with the Echo's firmware. Every other word ("Echo", "Computer", "Amazon", "Ziggy", and "Alexa" for
other languages) only Amazon hands out. To get them:

- **Download from Amazon** on the settings page's Models page: see [Models](Settings-page.md#models).
- **Copy models** on the same page, from another Echo that has them.
- `scripts/artifacts.sh` from the PC is the old way, kept as a fallback. It registers the Echo to an Amazon account in
  the Alexa app for a few minutes and undoes that afterwards.

Then pick the word in Home Assistant, with the **Wake word** select on the Echo's device page. The same word in two
languages shows with its language and region: "Computer (de-DE)", "Computer (en-US)".

Only the word you picked wakes the Echo. Amazon's English (US) "Computer", "Amazon" and "Ziggy" are one model that
also knows the others and "Hey Disney", but the Echo answers only to the one picked.

## Two wake words

The **Wake word 2** select in Home Assistant, beside "Wake word", picks a second word. The Echo listens for both at
the same time, as a Home Assistant Voice Preview Edition does. ESPHome connection only.

- **Each word starts its own assistant**: "Assistant" and "Assistant 2" on the Echo's device page. So "Alexa" can
  run one assistant and "Computer" another.
- Both words come from the engine that runs, and you pick both in Home Assistant. With microWakeWord the settings
  page marks the second one, and its **Use** button goes back to one word.
- **"No wake word"** in "Wake word 2" goes back to one word.
- The action button starts the first word's assistant.
- With [several Echos](Several-Echos.md) each word is settled on its own, and "Alexa, stop" works after either word.

**What it costs:** the second word runs a second copy of its engine all the time. With Amazon's engine that is a
second model as large as the first, so the Echo works harder while it listens. Not measured on an Echo yet; on the
PC's emulator of the Echo, hassmic as a whole needed about two thirds more. Leave "Wake word 2" at "No wake word" if
you need only one.

### Using Gemini Live on one wake word

You can keep Home Assistant on one wake word and send the other straight to Google's **Gemini Live API** for
real-time voice conversation:

1. Make sure the Echo has the right time (from Home Assistant or the **Time server** setting on **System**), since
   the encrypted connection needs it.
2. Enable two wake words (see above).
3. On the settings page, open **Wake word → Gemini Live → Set up…**:
   - Turn on **Enable Gemini Live**.
   - Pick which **Wake word slot** goes to Gemini (**Wake word 2** by default, leaving **Wake word 1** for Home
     Assistant).
   - Paste your Google AI Studio **API key**. It is sent sealed to the Echo, saved with restricted permissions
     (`0600`), sent only in the `x-goog-api-key` request header, and never shown again, logged, or included in
     settings exports.
   - Optionally change the **Model** (default `gemini-live-1`), **Voice** (`Puck`, `Charon`, `Kore`, `Fenrir`,
     `Aoede`, `Zephyr`, `Leda`, `Orus`), or **System instructions**.
   - Select **Save**.

The Gemini wake word works even if Home Assistant is disconnected. To disable it or erase the stored key, use
**Remove key** on the same card.

## Home Assistant listens for the wake word

With **Home Assistant** as the engine, the Echo stops listening for the wake word itself. It streams its microphone
to Home Assistant all the time, and Home Assistant's wake word engine listens: openWakeWord, with your own models
too.

When you pick it, the settings page walks you through Home Assistant's side:

1. **A wake word engine in Home Assistant.** With Home Assistant in a container, run `wyoming-openwakeword` beside
   it and add it with the **Wyoming Protocol** integration (port 10400). Otherwise install the openWakeWord app
   (**Settings › Apps**) and press **Configure** on what **Settings › Devices & services** then discovers.
2. **Your own wake words (optional).** They must be `.tflite` files; an `.onnx` model (as EchoMuse's Forge makes them)
   needs converting first. The app reads them from `/share/openwakeword`; for `wyoming-openwakeword`, put them in the
   folder you give it as its custom model folder.
3. **The assistant.** **Settings › Voice assistants**, open the assistant the Echo uses, then **⋮ › Add streaming
   wake word**, and pick openwakeword and the wake word.
4. **The Echo.** Pick that assistant as the **Assistant** on the Echo's device page.

When Home Assistant hears the wake word, the Echo answers as it would on its own (ESPHome and Wyoming): the wake
sound, the ring, and its microphones aimed at you until the command ends.

- **Muted, the Echo sends Home Assistant nothing**, so no wake word is heard until you unmute.
- **During a reply** (ESPHome only): once Home Assistant has finished it, the Echo has it listen for the wake word
  again while the reply plays. Saying the wake word cuts the reply, and what follows is the next request. That relies
  on the Echo's echo canceller keeping its own voice out of the microphone, so over a loud reply the wake word may be
  missed. "Alexa, stop" right then ends the reply and nothing goes to the assistant. With Wyoming, the action button
  cuts a reply.
- **When Home Assistant fails the listening run** (its wake word engine restarting, for instance), the Echo asks
  again after 1 second, then 2, 4 and so on, up to every 30 seconds. The error ring shows once, and not at all in do
  not disturb.
- **Switching to or from it** restarts the voice satellite on the Echo for a few seconds.

**What it costs:** choosing between [several Echos](Several-Echos.md), the "stop" keyword (a request that is just
"stop" does the same a moment later), listening more keenly while something plays, the wake word whenever Home
Assistant is down, and likely some reliability.

`-w remote` in the Echo's [`hassmic.conf`](Advanced.md#hassmicconf) does the same as this choice; the settings page
then cannot change it.

## microWakeWord (built in, deprecated)

[microWakeWord](https://github.com/kahrendt/microWakeWord) is the engine of ESPHome's own voice satellites (Home
Assistant Voice Preview Edition). Its small models were trained mostly on synthetic speech and never with the Echo's
microphones, so **expect more missed wake words**, above all from across the room or over music, and more false
wakes.

> [!WARNING]
> **The microWakeWord built into the Echo's software is deprecated.** The microWakeWord [plugin](Plugins.md) is the
> same engine in a sandbox of its own (a model file it reads can break the wake word, and nothing else), and a later
> release takes the built-in one out. While the built-in engine listens, the Wake word page says so, and Home
> Assistant's problem sensor "Built-in microWakeWord is deprecated: move to its plugin" is on.

**While it is the engine you lose** "Alexa, stop", listening more keenly while the Echo plays, rings or speaks,
Amazon's wake words, and Amazon's measure of how clearly the word was heard when [several Echos](Several-Echos.md)
decide (the Echo uses loudness instead). Sound and whisper detection keep working.

**Switching it on**, the settings page lists these costs and, on an Echo without a model yet, asks for one to start with:
one of ESPHome's (your browser fetches it from GitHub) or your own `.tflite` file with its `.json` manifest. The same
page then adds, renames, tunes (the threshold), saves and deletes models, 16 at most. **Copy models** on the Models
page copies them to your other Echos. The models are ESPHome's own files (TensorFlow Lite, not ONNX); the Echo runs
them with its own interpreter, which gives the same results as TensorFlow Lite. Switching back, or deleting the last
model, gives you everything back.

### Moving to the plugin

The card **Move to the microWakeWord plugin** on the Wake word page does it with one button, **Move to the plugin**,
wherever the built-in engine has models or listens. Each step shows as it is done:

1. **Plugins are switched on** if they are off. The dialog says so first, and names the other plugins you have
   switched on, which start with them. Home Assistant reconnects once. If nothing gets installed, plugins are switched
   off again.
2. **The Echo fetches the official microWakeWord plugin** from the plugin index, shows what it may do and waits for
   you to press the action button on the Echo, as for any install. Without the press nothing is installed and the
   move stops.
3. **Your models are copied** into the plugin's own list. The plugin checks each as it checks an upload, with the
   threshold and window you set. A threshold outside the plugin's 0.50 to 0.99 is moved to the nearest end, and the
   card says so. A model it refuses is named with the reason, and nothing of it is kept.
4. **The plugin becomes the wake word engine**, listening for the same words in the same slots ("Wake word" and
   "Wake word 2").

If anything fails on the way, the built-in engine keeps listening as before.

**The built-in engine keeps its own models**, as they were. What you delete or change on the plugin's card changes
the plugin's copy only, and the other way round. So on the same card:

- **Switch back to the built-in engine** (or the engine's choice above it) listens for the same words again, tuned as
  before.
- **Copy the models again** brings over models added to the built-in engine since. A model the plugin has already
  gets the built-in engine's files and keeps the threshold and window you set on the plugin's card; the card names
  those. The plugin stays the engine, with the wake words it has.

**Where another engine listens** (Amazon's, another plugin), the card copies the models and changes nothing else. It
then offers **Listen with the plugin for …** as a step of its own, which says which words the Echo would answer to and
which it would no longer.

Good to know:

- Nothing moves by itself, not with an update either.
- A plugin installed under the name microwakeword that is not the official one (a file, or another author's) is
  named on the card with its author, its author key's fingerprint and where it came from, and the card asks before it
  copies your models to it.
- An Echo whose plugin used the built-in engine's folder under an earlier version got the plugin's own copies once,
  at its first start with this version (the official plugin only).
- Copying microWakeWord models from another Echo copies each model's two files only.

## The language you speak

After the wake word, the Echo finds where the word ends by lining up its sounds ("a-l-e-k-s-a") with what the
microphone heard, so that your request starts right after it.
[The start of a request after the wake word](Wake-word-end.md) explains how, and how often that is right.

It finds those sounds best in the language you **speak**, which need not be the wake word's. German voices saying
the English "Alexa" were found in 48 of 75 tests with German sounds, and in 23 with English ones. So tell the Echo:
**Wake word › How it hears you › Language you speak**.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-wake--how-it-hears-you-dark.png">
  <img alt="The How it hears you card on the Wake word page: Language you speak set to Automatic, with a line under it saying what Automatic found, and the switch Learn how the wake word is said here, on." src="img/settings/card-wake--how-it-hears-you-light.png">
</picture>

**Which languages have sounds:** German, English (US, UK, Canada, Australia, India), French, Spanish (Spain and Latin
America) and Japanese, for Amazon's wake words (Alexa, Amazon, Computer, Echo, Ziggy). microWakeWord's Okay Nabu, Hey
Jarvis and Hey Mycroft have German and English sounds. It was measured with German, English, French and Spanish
voices; Japanese is made the same way and untried.

**Listed, but no sounds yet:** Italian, Portuguese, Dutch, Swedish, Danish, Norwegian, Finnish, Polish and Romanian
(Amazon's Hindi wake words have none either). Picked by hand or by Automatic, they count as "not said" for the wake
word: the Echo goes by your time zone where it has sounds for that zone's language (in Brazil: English), else by the
wake word's own language (English for "Alexa"). The Echo Show writes its date on the screen in the language picked,
whichever it is.

**Automatic** (the default) goes by your time zone in Home Assistant:

| Time zone of | Language |
|---|---|
| Germany, Austria, Switzerland | German |
| France | French |
| Spain | Spanish |
| Mexico, the Spanish-speaking countries of Central and South America, Cuba, the Dominican Republic, Puerto Rico | Latin American Spanish |
| Japan | Japanese |
| the UK, Ireland, the US, Canada, Australia, India | English |
| Italy, Portugal, Brazil, the Netherlands, Sweden, Denmark, Norway, Finland, Poland, Romania, Moldova | that country's language (no sounds yet, see above) |
| anywhere else | the wake word's own language |

Home Assistant tells the Echo only the time zone's offset and summer time, which Germany shares with France, the
Netherlands and others. So the country comes from Home Assistant's home location (its Home zone); near a border, or
without a location, from your Wi-Fi router; with neither, only a time zone set on the Echo before counts. The line
under the setting says what Automatic found and from what. More: [Time and time
zone](In-Home-Assistant.md#time-and-time-zone).

## Learning your home

**Wake word › How it hears you › Learn how the wake word is said here**, on by default. Leave it on.

The Echo learns from your requests how the wake word sounds in your home: your voices, your room, its microphone.
It then finds where the word ends more often, from the sixth request on. How much more depends on your home:

- On the synthetic test voices, 74 % right instead of 55 % without it. Each of those voices sounds the same every
  time, which suits learning, so expect less at home.
- On an earlier, smaller test (220 wake words from two voices) it gained about 2 points: 163 right instead of 158.

Good to know:

- It forgets the oldest requests as new ones come.
- What it learns stays on the Echo.

## Clips of false wakes

**Wake word › Finding false wakes › Keep wake word clips**, off by default.

For people who train a wake word model of their own, for example for microWakeWord, and want to train its false
wakes away. With the switch on, the Echo keeps a clip each time the wake word engine takes a word, and each time
Amazon's engine reports a near miss. A clip is the 7 seconds before the word ended and half a second after it,
exactly as the engine heard it. Amazon's engine reports a near miss about a second after the word, so in a near
miss's clip the word ends about a second before the clip does. That is not what Home Assistant gets: its recordings start at most a second before
the word's end, and the Echo has already raised the level for speech-to-text.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-wake--finding-false-wakes-dark.png">
  <img alt="The Finding false wakes card on the settings page's Wake word page: the Keep wake word clips switch, Save all and Delete all, and a list of clips with their time, wake word, what came of it and Play and Save for each." src="img/settings/card-wake--finding-false-wakes-light.png">
</picture>

Each clip in the list says what came of it, once Home Assistant has said:

- **Nothing said after it**: the Echo listened and nobody spoke. Most likely a false wake.
- **Home Assistant did not hear the word**: Home Assistant's own check of the wake word refused it.
- **Another device answered**: another Echo heard you better.
- **Near miss, not taken**: Amazon's engine almost took it.
- **Taken, nothing known yet**: a request that went on as usual, or one whose outcome never came.

**Play** plays a clip in your browser and **Save** saves it as a WAV file. **Save all** saves every clip in one
`.tar` file, with an `index.json` that lists each clip's time (UTC), wake word and outcome, for a training script to
read. The clips are 16 kHz mono, as the engine gets them.

Good to know:

- The Echo keeps the newest 50 clips, none older than 7 days, about 240 KB each.
- A clip holds whatever was said in the room in those seconds. The clips stay on the Echo: nothing sends them
  anywhere, only a browser you approved with the action button can play or save them, and exports and copies leave
  them out.
- No clip is kept while the microphones are off.
- Switched off, the clips already there stay until you delete them (**Delete all**) or they are a week old. A factory
  reset deletes them too.
- With Home Assistant as the engine there is nothing to keep: the setting is not there.

## When something goes wrong

### The wake word is not heard

- **Muted?** A red ring means the microphones are off (the button on top). Home Assistant's mute switch also keeps
  every request from starting.
- **Near misses.** Amazon's engine reports words it heard but did not take: `wake: ALEXA type=0` in the log (with
  **Requests and wake words in detail** on), with no sound and no light. Switch on **Features › Wake word events**
  and Home Assistant gets a `near_miss` event for each, so you can count them. microWakeWord has no near misses.
- **German (and other non-English) speakers saying "Alexa":** the firmware's "Alexa" is Amazon's US English model.
  Amazon's model for your language hears you better: **Download from Amazon** on the settings page, then pick it in
  Home Assistant's "Wake word" select. On one Echo in a German household, near misses went from 12 % to 3.5 % of the
  times the wake word was said ([issue #254](https://github.com/Gamer92000/echo-dot-assist/issues/254)).
- **microWakeWord** hears much worse than Amazon's engine, above all from across the room and over music.
- **Home Assistant's engine** hears nothing while Home Assistant is down or the Echo is muted.
- **With several Echos**, another one may have answered: see [Several Echos](Several-Echos.md#when-something-goes-wrong).

How readily Amazon's engine takes a word is the model's own and is not a setting
([issue #254](https://github.com/Gamer92000/echo-dot-assist/issues/254) asks for one).

### The Echo wakes by itself

The TV or people talking can sound like the wake word. Two settings help:

- **Voice › Requests › Stop after the wake word ends listening** (off by default): "Alexa, stop" then means "be
  quiet". The Echo stops listening at once and nothing reaches Home Assistant. What it costs: "Alexa, stop the timer"
  no longer reaches Home Assistant ("cancel the timer" does), and now and then a short command with "stop" in it is
  lost. More: ["Alexa, stop" ends listening](Talking-to-your-Echo.md#alexa-stop).
- **Features › Wake word events**: a `detected` followed by `no_speech` or `rejected` is a false wake. It is in Home
  Assistant's history, so you can see when and how often.
- **Wake word › Finding false wakes › Keep wake word clips**: what the engine heard before each false wake, to
  listen to or to train a model of your own against. See [Clips of false wakes](#clips-of-false-wakes).

microWakeWord wakes by mistake more often than Amazon's engine.

### A piece of the wake word reaches speech-to-text, or your first word is cut

See [The start of a request after the wake word](Wake-word-end.md). Check that
[The language you speak](#the-language-you-speak) is right and [Learning your home](#learning-your-home) is on.
