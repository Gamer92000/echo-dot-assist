# FAQ

Short answers to the questions people ask most, each with a link to the page that has the whole story.

**Which Echos work?** The table in [Supported Echos](../../README.md#supported-echos); every other Echo and its status
in [devices/MODELS.md](../../devices/MODELS.md). The model number is on the bottom. The [Echo Dot 3 refresh](../../devices/crumpet/README.md)
(C78MP8, 2019–2020) requires manual installation. The version with a clock (36EBT3) remains unsupported.

**Is it safe?** Read the warning at the top of the [README](../../README.md): the code was written by an AI with the
author, tried on one Echo of each model, and not audited. The install unlocks the boot loader and writes the system
partition, which can brick the Echo. What the software protects against, and what it does not:
[docs/SECURITY.md](../SECURITY.md).

**Does the Echo still talk to Amazon?** No: [Network and Wi-Fi](Network-and-Wi-Fi.md#does-the-echo-talk-to-amazon).

**Do I need an Amazon account?** No. Only to download Amazon's extra wake words ("Echo", "Computer", a language's
own "Alexa"): "Download from Amazon" on the settings page logs in with a code, as a new Echo would. "Alexa" in US
English comes with the firmware.

**Do I need Home Assistant?** Yes, 2026.8 or later, with a working Assist pipeline (speech-to-text, conversation
agent, text-to-speech). The Echo is its voice satellite; without Home Assistant it answers nothing.

**Does it work without internet?** Yes, if your Assist pipeline does: the Echo itself needs only your network. Online
updates, Download from Amazon and the plugin index need the internet; so does any speech-to-text or text-to-speech in
the cloud.

**Can I keep Alexa beside it?** No: hassmic replaces Alexa. [Reset and undo](Reset-and-undo.md) brings Alexa back.

**Can I use my own wake word?** Yes: the microWakeWord plugin, or Home Assistant's own wake word engine with any
openWakeWord model. microWakeWord hears significantly worse than Amazon's engine on the Echo's microphones; with
Home Assistant's it depends on the model:
[Wake words](Wake-words.md).

**Why does speech-to-text get "Ja", "xa" or "Gut" in front of my command?** A piece of the wake word reached it:
[The start of a request after the wake word](Wake-word-end.md).

**Why is "Wake word in the request" off by default, if it is recommended?** Because Home Assistant's built-in
sentences do not take a command with the wake word in front until you add one file to Home Assistant
([how](Wake-word-end.md#wake-word-in-the-request)). The Echo cannot add it for you.

**Why a Linux PC, and not a virtual machine?** The unlock needs the PC's USB directly. A live USB stick works. Once the
Echo is unlocked, the rest of the setup also runs on Windows: [An Echo from Windows](../WINDOWS.md).

**ESPHome or Wyoming?** ESPHome (the default) does nearly everything; Wyoming is voice, the wake word, buttons and
music only: [ESPHome or Wyoming](Advanced.md#esphome-or-wyoming).

**Why does Home Assistant show an ESPHome version for the Echo?** hassmic contains no ESPHome code; it speaks ESPHome's
protocol, and the second number names the newest ESPHome release whose protocol it speaks in full:
[ESPHome or Wyoming](Advanced.md#esphome-or-wyoming).

**Which speech-to-text should I use?** Not this project's to decide; people compare theirs in
[Discussions](https://github.com/Gamer92000/echo-dot-assist/discussions) and in
[issue #110](https://github.com/Gamer92000/echo-dot-assist/issues/110).
