# Talking to your Echo

What happens from the moment you say the wake word until the Echo answers, and the settings that change it. The
wake words themselves (which one, which engine, which language) are on [Wake words](Wake-words.md); timers have
[a page of their own](Timers.md).

> [!TIP]
> **The short version.** Say the wake word and go straight on: "Alexa, turn on the kitchen light", in one breath.
> You do not have to wait for the tone. If speech-to-text now and then writes a piece of the wake word ("Ja. Turn
> on ...") or loses your first word, switch on [Wake word in the request](#wake-word-in-the-request).

- [What happens when you talk](#what-happens-when-you-talk)
- [The wake sound](#the-wake-sound)
- [Wake word in the request](#wake-word-in-the-request)
- [When a request ends](#when-a-request-ends)
- ["Alexa, stop"](#alexa-stop)
- [When something goes wrong](#when-something-goes-wrong)

## What happens when you talk

1. **The Echo hears the wake word.** The ring lights up and the wake sound plays (if it is on).
2. **It sends what you say to Home Assistant**, starting right where the wake word ends. Home Assistant's
   speech-to-text writes it down, and its assistant works out what to do.
3. **Home Assistant decides when you have finished**: when it hears a pause. The ring shows that the Echo is
   thinking.
4. **The reply plays** as soon as its first words are ready: the Echo does not wait for the whole reply to be
   spoken by text-to-speech first. To interrupt, say the wake word and go straight on with your next request.
   The Echo stops the reply and listens.

A few things the Echo does on the way, so you know what you see and hear:

- **Every request starts with 0.8 seconds of silence.** Home Assistant's speech detector (the part that notices when
  you speak and when you stop) is deaf for the first three quarters of a second of a request, so a short command
  said quickly would be missed without it. The silence goes out at once and delays nothing; you see it at the start
  of Home Assistant's debug recordings.
  - With Home Assistant's own wake word engine the Echo streams all the time, so only a follow-up question, or the
    action button cutting a reply, gets the silence.
- **While a timer rings or music plays**, the wake word is taken more readily: Amazon's wake word models are tuned
  that way.
- **Replies and media come from the address Home Assistant hands out**, `http://` or `https://`. If Home Assistant
  serves HTTPS itself, see [Home Assistant on HTTPS](Music-and-volume.md#home-assistant-on-https).

## The wake sound

The tone that says "I'm listening". Set it on the [settings page](Settings-page.md) under **Voice › Wake sound**,
or with the "Wake sound" select in Home Assistant.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-voice--wake-sound-dark.png">
  <img alt="The Wake sound card on the settings page: Off, On and Automatic, and the Wake sound removal switch below." src="img/settings/card-voice--wake-sound-light.png">
</picture>

| Choice | What you hear |
|---|---|
| **On** | The tone after every wake word. |
| **Automatic** (default) | No tone if you go straight on. If you pause after the wake word, the tone plays about a second later, and the Echo keeps listening. |
| **Off** | No tone. Your own sound (see [Sounds](Sounds.md)) is kept for when you switch it on again. |

An Echo set up before 31 December 2026 keeps what it had, which is On unless you changed it.

**Why Automatic?** The tone plays while you may already be talking. Amazon's echo canceller (the part that takes the
Echo's own sound out of its microphones) removes most of it from what Home Assistant hears, but not all: what is left is about as loud as a quiet voice, enough to drown a short
command like "lights off". And if you pause, what is left of the tone can sound like speech to Home Assistant, which
then takes the quiet after it for the end of your request. With Automatic there is no tone when you go straight on, so there is nothing to drown it.

How Automatic decides:

- It listens for about a second after the wake word. If you keep talking at roughly the loudness you said the wake
  word, that counts as going on, and no tone plays.
- The end of the wake word itself (its last vowel, the room's echo) does not count.
- A single short syllable straight after the wake word can sound like its echo: you then get the tone, as with On.
- If you speak very quietly it may miss you and play the tone over your words. Nothing is cut off: Home Assistant
  still decides when you have finished, and it waits 15 seconds for you to start.
- While the tone plays, Home Assistant hears silence. Speak once it has played.
- The action button and follow-up questions always play the tone at once: there is no wake word to go straight on
  from.
- With Home Assistant's own wake word engine, the second starts when Home Assistant reports the wake word.

With **Requests and wake words in detail** on (System page, **What the log keeps**), the log says each time what it
did: `wake sound: speech followed the wake word, none` or `wake sound: nothing said within 1000 ms of the wake word,
played`.

### Wake sound removal

**Voice › Wake sound › Wake sound removal**, experimental, off by default. Another way to keep the tone out of a
request: the Echo holds back your audio while the tone plays, finds the tone in it and turns down only its few
pitches, then sends everything at once.

- The first second of what you said reaches Home Assistant about a second late.
- If you speak much louder than the tone, it changes nothing.
- The log says when it found nothing (`wake sound removal: ...`); with **Requests and wake words in detail** on, also
  what it found each time.

Automatic is the simpler choice; try removal if you want the tone every time.

## Wake word in the request

**Voice › Requests › Wake word in the request**, off by default. **We recommend it.**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-voice--requests-dark.png">
  <img alt="The Requests card on the settings page: Wake word in the request, End of request heard on the Echo (Off, Relaxed, Normal, Aggressive), and Stop after the wake word ends listening." src="img/settings/card-voice--requests-light.png">
</picture>

Normally the Echo cuts the wake word off and sends only your command. To do that it has to guess, within half a
second, where the wake word ends. It guesses right about three times in four; when it is wrong, speech-to-text sees
a piece of the wake word ("Ja. Turn on the light") or misses your first sound ("urn on the light").
[The start of a request after the wake word](Wake-word-end.md) explains why no setting makes that guess right every
time.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/wake-word-end-dark.svg">
  <img alt="A timeline. You say 'Alexa', a short breath, 'turn on the light'. Amazon's engine says 'heard' a little before the word's real end; the Echo finds the real end by lining up the sounds a-l-e-k-s-a. Home Assistant gets 0.8 seconds of quiet, then the audio from the end the Echo found: 'turn on the light' when the guess is right (about 3 in 4), 'urn on the light' when it is too late, 'xa turn on the light' when it is too early. With 'Wake word in the request' it gets the whole sentence, 'Alexa, turn on the light', and nothing is guessed." src="../img/wake-word-end-light.svg">
</picture>

With this setting on, the Echo sends the whole sentence from just before the wake word: speech-to-text hears
"Alexa, turn on the light". Nothing can be cut, and nothing is left over.

**What else you need:**

- **An AI conversation agent** (OpenAI, Google, a local model): nothing. It reads past the wake word by itself.
- **Home Assistant's built-in sentences**: one small file that tells Home Assistant to skip the wake word.
  [Wake word in the request](Wake-word-end.md#wake-word-in-the-request) has the file and where it goes.

**What still works as before:** "Alexa, stop" still stops a ringing timer or music, and "Alexa" with nothing after
it still ends quietly. It has no effect when Home Assistant listens for the wake word itself (the "Home Assistant"
wake word engine).

**A pause after the wake word is fine**, with **Wake sound** on Automatic or Off. Home Assistant hears the wake word as
you starting to speak, and would take a pause after "Alexa" for the end of your request. So the Echo plays that pause
faster, down to about half a second. It is sure of the quiet before it leaves any out, and your words, and what is just
before and after them, go as you said them. With Wake sound on On, the tone plays in the pause and the pause stays as
it was. When you speak in one breath, nothing changes.

With **Requests and wake words in detail** on (System page, **What the log keeps**), the log says `wake: the wake
word sent too, from 670 ms before its end`, and after a pause `wake word in the request: the pause after it shortened
by 670 ms`.

### When Home Assistant checks the wake word itself

Nothing to set. From Home Assistant 2026.12, with its next-generation voice preview switched on and a wake word its
Voice support app can check, Home Assistant asks the Echo for the wake word's audio as well. The Echo then sends the
request from just before the wake word, as soon as it hears the word, and tells Home Assistant how much of it came
before the moment it heard it. Home Assistant checks the word, finds where it ends, leaves it out of speech-to-text,
and gets your command as usual.

- Where several devices heard the word, Home Assistant answers on the one that heard it best. The Echo starts the
  request at once so that it is among them: until 18 December 2026 it started up to half a second later, and Home
  Assistant had already picked another device, often one in another room.
- If Home Assistant does not accept the word, the Echo stops quietly, as when nothing was said. The "Wake word"
  event (see [Wake word events](In-Home-Assistant.md#wake-word-events)) says `rejected`.
- If the Voice support app stops while you are speaking, Home Assistant stops asking for the wake word's audio, and
  the request you are making ends quietly; say it again. Until 20 December 2026 the ring showed listening for half a
  minute instead, and the next request was lost too.
- Anything in Home Assistant that listens to the request's audio before speech-to-text (speaker recognition, for
  example) hears the wake word too.
- With **Requests and wake words in detail** on, the log says `wake: Home Assistant told the first 580 ms are the
  wake word, up to its detection`.

## When a request ends

Home Assistant ends a request when the room goes quiet. That is usually what you want, but with other people
talking, the TV on or the dishes clattering, it keeps listening, and speech-to-text writes down their words after
yours ("Next. Eat some food please").

**Voice › Requests › End of request heard on the Echo**, experimental, off by default, ESPHome only. The Echo knows
how loud *you* said the wake word. With this on, a pause in your voice ends the request; quieter voices further
away do not keep it open, and they are not turned up for Home Assistant either. On the Echo Dots, Amazon's own
speech detector helps as well: a kettle or a door as loud as your voice does not keep it open.

| Choice | Ends after a pause of | Leaves out voices quieter than yours by about |
|---|---|---|
| Relaxed | 1.25 seconds | 17 dB |
| Normal | 0.7 seconds | 14 dB |
| Aggressive | 0.45 seconds | 11 dB |

- **Start with Relaxed.** If you turn away or drop your voice a lot in the middle of a sentence, the request may end
  too soon.
- A voice as loud as yours counts as yours.
- If you say the wake word again while the Echo still listens, the request stays open for what you say next.
  Said softly, this works mostly with Relaxed: the shorter pauses are often over before the word is recognised, and the
  Echo then starts a new request instead.
- Home Assistant's own end (its "Finished speaking detection") still applies: a request never runs longer than
  without the setting.
- With **Requests and wake words in detail** on, the log says `end of request: heard here (talker -41.2 dBFS, ...)`
  when the Echo ended it, and `not heard here first` with the numbers when Home Assistant was first. If it ends too
  soon or too late, send those lines along with your report.

**When nothing is said** after the wake word, the button or a follow-up question, the ring simply goes dark, as on
a stock Echo. No error.

**When Home Assistant is not there** (it restarts, or the connection to the Echo is lost), the wake word and the
action button show a short error animation and start nothing. The log says
`wake word: no Home Assistant link, nothing started` (or `button: ...` for the action button). There is no error
animation while the Echo is muted, nor before it was set up (the orange setup spinner shows then).

## "Alexa, stop"

"Stop" works differently from other commands, because the Echo acts on it itself, without waiting for Home
Assistant.

**What it stops**, in this order:

1. A ringing timer, a Drop In call, a reply that is playing, or a request Home Assistant is still working on. The
   Echo does not start listening afterwards.
2. If there is nothing like that: music playing on the Echo itself, from Music Assistant or a phone over Bluetooth.
   It pauses; press the action button to carry on. A phone without media controls (AVRCP) goes silent instead, and
   the button cannot resume it.

**When it works:** Amazon's wake word models listen for "stop" only in the two seconds right after the wake word.
Say "Alexa, stop" in one go, and nothing after it.

- Said with a pause, or with microWakeWord or Home Assistant's wake word (which have no "stop"), a request that is
  just "stop" does the same a moment later, once speech-to-text has written it down.
- "Alexa, stop the music" said in a quiet room is an ordinary command for Home Assistant.
- "Alexa, stop the timer" while a timer rings stops the ring. Otherwise what you say after "stop" goes to Home
  Assistant as a command, and the music plays on.

### Checking that "stop" was said

**Voice › Requests › Check that stop was said alone**, on by default. The models also hear "stop" now and then in
a command nobody said it in, the German "Alexa" model often ("Alexa, lauter", "Alexa, Licht aus"). Taken for "stop",
such a command paused the music, or cut a reply and was lost itself. So the Echo checks each "stop" first, by
itself, without speech-to-text:

- "Stop" is one word: it counts only when your voice ends right after it. If you go on talking, it is a command
  and goes to Home Assistant. The Echo decides within a second; until then the music stays turned down, as for any
  request.
- With the German "Alexa" model the "stop" also has to be a clear one. One the model is unsure of is left to
  speech-to-text, which stops on a request that is just "stop".
- A ringing timer stops at once, unchecked.

On test recordings with music the German model paused the music after 3 of 236 commands without "stop" with the
check (40 without it), and every clear "stop" counted. Switch it off if you would rather have every "stop" count at
once, false ones included. With **Requests and wake words in detail** on, the log says `stop: the voice ended ...:
said`, `stop: the voice went on past 750 ms: a request, not a stop`, or `stop: alexa-de-DE scored it ..., under
0.70: not acted on, the transcript decides`.

### Removing added text before "stop", "answer" and "hang up"

**Voice › Requests › Remove from the transcript**, empty by default. Home Assistant's speech-to-text usually passes
your words as you said them, but a speaker-recognition proxy can append who spoke, for example
`Answer [Recognized speaker: Johannes (role: Admin), confidence 81.5%.]`. The Echo then sees a whole sentence and does
not take "Answer" (or "Stop", "Hang up") for the word it acts on itself. Give an extended regular expression (POSIX)
whose matches are removed before the Echo compares them: for that example,
`[[:space:]]*\[(Recognized|Speaker not recognized).*` takes the note and the space before it out, leaving "Answer".
What Home Assistant is sent and the screen shows stay as they came. An invalid pattern is refused, with the reason.
Empty: nothing is removed. The value is in the settings file and copies with Compare & copy; Home Assistant has no
entity for it.

### "Alexa, stop" ends listening

**Voice › Requests › Stop after the wake word ends listening**, off by default, ESPHome only. For an Echo that wakes
by mistake (the TV, people talking): it then listens for up to 15 seconds, and Home Assistant acts on whatever it
made of that. With this on, "Alexa, stop" means "be quiet":

- The Echo stops listening at once, and nothing of the request reaches Home Assistant.
- Heard as one, "Alexa, stop" does not start a request at all, on any of your Echos.

What it costs:

- "Alexa, stop the timer" no longer reaches Home Assistant. Say "Alexa, cancel the timer".
- To pause media that Home Assistant plays on other speakers, say "Alexa, pause".
- Now and then the engine hears "stop" in a short command, and that command is lost (on one Echo: 2 of 354
  requests in a week). Say it again.

With **Requests and wake words in detail** on, the log says `stop: listening ended` or `stop: came during the round,
nothing started`.

## When something goes wrong

### Nothing understood, or short commands lost

Home Assistant says `stt-no-text-recognized`, the log says `pipeline: nothing said`, and the ring goes dark.

- **One-word commands** ("on", "off") are shorter than the 0.3 seconds of speech Home Assistant's speech detector
  waits for before it starts on a command. It then waits 15 seconds and finds nothing. Switch on
  [Wake word in the request](#wake-word-in-the-request): in a test, 334 of 335 commands under 0.6 seconds were heard
  with it.
- **The tone drowns a short command** said in one breath
  ([issue #82](https://github.com/Gamer92000/echo-dot-assist/issues/82)). Set the wake sound to
  [Automatic](#the-wake-sound), or Off.
- **A piece of the wake word, or your first word cut off:** [Wake word end](Wake-word-end.md).
- **Too quiet for speech-to-text:** **Voice › Microphone › Mic level** sets how loud your speech reaches Home
  Assistant, from −35 to −15 dBFS (the higher, the louder), −26 by default.

### Speech-to-text understands less than it should

- **Noise reduction** (**Voice › Microphone**, off by default) takes steady noise out, and with it parts of speech
  that some speech-to-text needs: worse recognition was measured in
  [issue #131](https://github.com/Gamer92000/echo-dot-assist/issues/131). Leave it off unless a fan or traffic
  drowns your voice, and compare.
- **Wake sound removal** (experimental) delays the first second of a request, and does nothing when you speak much
  louder than the tone.
- **Listen to what Home Assistant got.** Add this to Home Assistant's `configuration.yaml` and restart it:

  ```yaml
  assist_pipeline:
    debug_recording_dir: /share/assist_pipeline   # Home Assistant in a container: /config/assist_pipeline
  ```

  Each request leaves a folder there; its `01_stt-*.wav` is what speech-to-text heard. The first 0.8 seconds are
  silence on purpose ([why](#what-happens-when-you-talk)).

### The request does not end

Others talking keep it open: see [When a request ends](#when-a-request-ends).

### "Alexa, stop" does not stop

Say it in one breath: Amazon's models listen for "stop" only in the two seconds right after the wake word. Then say
nothing more for a moment: a voice that goes on after "stop" makes it a command
([Checking that "stop" was said](#checking-that-stop-was-said)). The log says which it was. More in
["Alexa, stop"](#alexa-stop).

### Music pauses on a command without "stop"

The wake word model heard "stop" in it. With [Checking that "stop" was said](#checking-that-stop-was-said) on, the
log tells why it counted; turn on **Requests and wake words in detail** and send the lines with an issue.

### The wake word is not heard, or the Echo wakes by itself

See [Wake words](Wake-words.md#when-something-goes-wrong).
