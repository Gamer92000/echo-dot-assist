# Words used here

The words this wiki uses, in plain terms. Home Assistant's own words are explained in
[its glossary](https://www.home-assistant.io/docs/glossary/).

| Word | What it means |
|---|---|
| **Action button** | The button on top of the Echo with a dot on it. It talks without the wake word, stops a ringing timer, and lets a browser into the settings page. The Echo Shows have none: there both volume buttons pressed together briefly are the action button (held for 2 seconds, they pair the Echo with your other Echos instead). See [Buttons](Buttons.md). |
| **adb** | Android's debugging tool. Over USB or Wi-Fi it gives a command line on the Echo. Closed over Wi-Fi unless you open it. See [adb over Wi-Fi](Advanced.md#adb-over-wi-fi). |
| **Amazon's wake word engine** | The program from the Echo's own firmware that listens for "Alexa", "Echo", "Computer" and the others. The log calls it **Pryon**. |
| **Assist** | Home Assistant's voice assistant. An **Assist pipeline** (a "voice assistant" in Home Assistant's settings) is the chain it runs for each request: speech-to-text, then a conversation agent, then text-to-speech. |
| **Audio front end** | Amazon's processing of the Echo's microphones, kept from the firmware: it takes the Echo's own sound out (the **echo canceller**), aims the microphones at whoever speaks, and cleans up the voice. |
| **Conversation agent** | The part of Home Assistant that works out what you meant and what to do: Home Assistant's own built-in sentences, or an AI (a large language model, LLM). |
| **dB** | Decibel, a measure of how much louder or quieter: 6 dB more is twice the sound pressure, and 10 dB more sounds about twice as loud. **dBFS** is a level below the loudest sound the audio can hold (0 dBFS); by default the Echo brings your voice to −26 dBFS for speech-to-text. |
| **Drop In** | A call between two of your Echos, over your own network. See [Drop In](Drop-In.md). |
| **Echo network** | Your Echos that found each other on the network and share a key. They decide among themselves which one answers a wake word. See [Several Echos](Several-Echos.md). The settings page and the code also call it the **arbitration network**. |
| **Encryption key** | The secret Home Assistant gives the Echo when you add it, so nobody else on your network can listen in or take over. See [The encryption key](In-Home-Assistant.md#the-encryption-key). |
| **ESPHome** | A system for small home-made devices that Home Assistant knows well. The Echo speaks its language, so Home Assistant treats it like an ESPHome voice device. hassmic contains no ESPHome code. |
| **Experimental** | Works, but new or not tried widely. Off by default, marked on the settings page. |
| **Feature** | An optional part that adds entities to Home Assistant while it is on, such as sound detection. Switched on the settings page's **Features** page. |
| **Fire OS** | Amazon's software on the Echo, a version of Android. Each model needs exactly the Fire OS version its page names. |
| **Firmware** | All the software on the Echo as it came from Amazon. hassmic runs on top of it. |
| **hassmic** | This project's program on the Echo, in place of Alexa. Its version is a date and time, for example `2026.12.10.232213`. |
| **Kiosk Satellite** | Another app that turns tablets and Echo Shows into Home Assistant satellites. hassmic can share the screen with it and take part in its "who answers" rounds. See [Echo Show](Echo-Show.md). |
| **Light ring** | The ring of lights on top of an Echo Dot or Echo. The Echo Shows draw a band along the bottom of the screen in its place. See [Light ring](Light-ring.md). |
| **Log** | What the Echo writes down as it works, line by line. Read it on the settings page (**System › Log**). See [Reading the log](Reading-the-log.md). |
| **microWakeWord** | A free wake word engine from the ESPHome project, with community models ("Okay Nabu", "Hey Jarvis"). It hears worse than Amazon's engine. Runs as a plugin; the copy built into hassmic is deprecated. See [Wake words](Wake-words.md). |
| **Music Assistant** | A music server for Home Assistant. It plays on the Echo through **Sendspin**, its way of streaming music to speakers in sync. See [Music and volume](Music-and-volume.md). |
| **Mute** | The microphone button on top: the ring goes red and nothing is heard. Home Assistant has a mute switch of its own as well. |
| **Near miss** | Something Amazon's wake word engine heard as almost the wake word, but did not take: no sound, no light. The log shows it as `type=0`. |
| **Node name** | The Echo's name written for programs: small letters and dashes, `echo-dot-3-5695c4` for "Echo Dot 3 5695c4". Home Assistant's actions for an Echo carry it, as `esphome.echo_dot_3_5695c4_drop_in` (dashes become underscores there). The settings page shows it under **System › This Echo › Name**. |
| **Plugin** | A program by someone else that runs beside hassmic on the Echo, in a sandbox, with only what you allowed. See [Plugins](Plugins.md). |
| **Request** | Everything from the wake word (or the action button) until the Echo has answered. Home Assistant calls one a **run**. |
| **Root** | Full control over the Echo's software. The install needs it, and the unlock gives it. |
| **Satellite** | A device that only listens and speaks, while Home Assistant does the thinking. The Echo becomes one. |
| **Settings page** | The Echo's own web page, at `http://<the Echo's address>:28931/`. See [Settings page](Settings-page.md). |
| **Speech detector** | The part of Home Assistant's voice assistant that notices when you start and stop speaking, and so ends a request. Also called VAD (voice activity detection). |
| **Speech-to-text** | The part of Home Assistant's voice assistant that writes down what you said (Whisper, Home Assistant Cloud, and others). Often shortened to STT elsewhere. |
| **Text-to-speech** | The part that speaks the reply (Piper, Home Assistant Cloud, and others). Often shortened to TTS elsewhere. |
| **Thread, Zigbee** | Two kinds of radio for smart home devices. The Echo 4 has a radio for them. See [Thread and Zigbee](Thread-and-Zigbee.md). |
| **TWRP** | A recovery program for Android devices. On most models the unlock starts it, and the install writes the Echo from it. |
| **Unlock** | Opening the Echo's bootloader so it runs software Amazon did not sign. On most models it is R0rt1z2's work, done by hand as their XDA thread says. See [Install and setup](Install-and-setup.md). |
| **Wake word** | The word that makes the Echo listen: "Alexa", "Computer", "Okay Nabu"... |
| **Wake word engine** | The program that listens for the wake word: Amazon's, microWakeWord, or Home Assistant's own. See [Wake words](Wake-words.md). |
| **Wyoming** | Another way for a satellite to talk to Home Assistant. The Echo can use it instead of ESPHome, with fewer features. See [ESPHome or Wyoming](Advanced.md#esphome-or-wyoming). |
