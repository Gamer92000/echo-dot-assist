# The start of a request after the wake word

You say "Alexa, turn on the light", and Home Assistant's speech-to-text writes "Ja. Turn on the light", "xa turn on
the light", "Gut." or "urn on the light". Something of the wake word reached it, or the first sound of your command
did not. This page explains why that happens, why the Echo cannot get it right every time, and what you can do
about it.

> [!TIP]
> **The short version.** The Echo has to guess where the wake word ends and your command begins, from the
> microphone's audio, within half a second. It guesses right about three times in four, and nearly always right
> when you pause briefly after the wake word. No setting makes it right every time.
>
> **Wake word in the request** (settings page, **Voice › Requests**) does away with the guess: Home Assistant gets the whole
> sentence, wake word included, and nothing can be cut or left over. It is the setting we recommend. With an AI (LLM)
> conversation agent, switch it on; with Home Assistant's built-in sentences, add
> [one small file](#wake-word-in-the-request) to Home Assistant as well.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/wake-word-end-dark.svg">
  <img alt="A timeline. You say 'Alexa', a short breath, 'turn on the light'. Amazon's engine says 'heard' a little before the word's real end; the Echo finds the real end by lining up the sounds a-l-e-k-s-a. Home Assistant gets 0.8 seconds of quiet, then the audio from the end the Echo found: 'turn on the light' when the guess is right (about 3 in 4), 'urn on the light' when it is too late, 'xa turn on the light' when it is too early. With 'Wake word in the request' it gets the whole sentence, 'Alexa, turn on the light', and nothing is guessed." src="../img/wake-word-end-light.svg">
</picture>

- [What the Echo does after the wake word](#what-the-echo-does-after-the-wake-word)
- [How often it gets it right](#how-often-it-gets-it-right)
- [Why it cannot be perfect](#why-it-cannot-be-perfect)
- [What you can do](#what-you-can-do)
- [Before you open an issue](#before-you-open-an-issue)

## What the Echo does after the wake word

1. **Amazon's wake word engine says "heard".** It does so near the end of the word, not at it, and where exactly
   depends on the word, the model, the voice and the room: for the German "Alexa" typically a tenth of a second
   before the end (a drawn-out one, or one in a room that echoes, up to half a second before), for the English one,
   "Echo" and "Ziggy" a little after it, already in your command. On the Echo Show 5 the built-in English "Alexa"
   reportedly says it about a third of a second early ([issue #139](https://github.com/Gamer92000/echo-dot-assist/issues/139),
   being measured).
2. **The Echo looks for the real end.** It keeps the last seconds of audio, waits half a second after "heard", and
   lines up the sounds of the word ("a-l-e-k-s-a") with what the microphone picked up, the way the Montreal Forced
   Aligner does (its pretrained models, cut down to the wake words). The sounds are those of the language you speak
   (**Wake word › How it hears you › Language you speak** on the settings page), which need not be the wake word's. It also learns your voices
   and your room from every request, and uses that from the sixth on ("Learn how the wake word is said here").
3. **A pause after the word wins.** If the aligned word runs into silence, or the level finds a short pause within
   200 ms after it, the request starts in the middle of that pause.
4. **A word without a model for this** (a microWakeWord model of your own, a language without sounds): the Echo
   waits for the pause after the word and starts there. **An alignment that came out nowhere near "heard"**: it looks for no pause
   (a short stop inside your command can pass for one) and leaves out at most 0.12 s.
5. **0.8 s of silence goes first.** Home Assistant's speech detector is new for each request and deaf for its first
   three quarters of a second, so every request opens with silence ([issue #80](https://github.com/Gamer92000/echo-dot-assist/issues/80)).
   That is the silence at the start of Home Assistant's debug recordings; it is not a delay.
6. **Home Assistant takes it from there**: its speech detector decides when you have finished, speech-to-text writes
   down what it got.

With **Requests and wake words in detail** on (System page, **What the log keeps**), the log says what the Echo
found, every time ("Pryon" is Amazon's wake word engine). Which model it used:

```
wake: alexa aligned by .../alexa-de-DE.wa (de-DE spoken)
```

then one of:

```
wake: the word ends -180 ms from Pryon's end (aligned in 132 ms)             the aligner's end
wake: 260 ms of the word's tail left out (a pause)                           the fallback's
wake: the aligner's end, from Pryon's end: -680 ms, with the speaker ...     an answer too far off, not used
```

## How often it gets it right

Measured on a corpus of 4586 wake words: 30 synthetic voices (children to elderly, whispering, accents) in German,
English, French and Spanish, in a simulated room, through Amazon's real wake word engine. "Right" means the request
starts between 40 ms before the end of the wake word and 40 ms after the start of the command.

| | Requests | Right |
|---|---|---|
| Command said in one breath with the wake word | 2776 | 64 % |
| A short pause after the wake word | 1427 | **90 %** |
| The wake word alone | 210 | 85 % |
| "&lt;wake word&gt;, stop" | 173 | 80 % |
| **All** | 4586 | **74 %** |

Amazon's "heard" alone would be right in 42 %, and the rule of earlier versions in 47 %. When the Echo is wrong, it
is mostly by a little: in 12 % of all requests it cuts 40 to 100 ms off the first sound of the command (nearly all
said in one breath), in 5 % it leaves 100 ms or more of the wake word in (one syllable, "-xa"), and in 1.5 % it cuts
more than 200 ms (a short word like "an" or "aus").

Real homes differ from the corpus: real voices vary more than synthetic ones, and the Echo's own microphone
processing was not simulated. Every number, and how it was measured: [Where the request starts after the wake
word](../wake-word-end.md).

## Why it cannot be perfect

**There is often no edge to find.** Said in one breath, "Alexa, an" runs together: the last vowel of the wake word
glides into the first sound of the command. There is no silence and no clear point between them, only a stretch
where one turns into the other. Even with the whole sentence known in advance, aligners and people disagree by
tens of milliseconds there.

**The Echo has to decide alone, at once, and knows only half the sentence.** It knows which wake word you said, but
not what comes after it, and it has about half a second to decide before your command must be on its way. A
speech-to-text engine that hears the whole sentence knows much more than that.

**Both mistakes cost something, in opposite directions.** Starting later leaves no stray "-xa", but cuts short
commands: a 300 ms search for the pause scored best overall, and lost "Alexa, an", "Echo on" and "Hey Jarvis off"
entirely, because it took the silence after the one-word command for the pause after the wake word. Starting
earlier keeps every command whole, but leaves more of the wake word in. Every rule moves errors from one side to the
other.

**A fixed offset only fits one voice.** Where the word ends relative to Amazon's "heard" changes with the speaker,
the speed, the language, the model and the room. An offset that removes your tail cuts someone else's command, or
yours when you say it faster. In the measurements the word's end lay anywhere from 250 ms before Amazon's "heard"
to 450 ms after it, and an offset learned for each household gained nothing. That is why the Echo measures the end
each time instead ([issue #318](https://github.com/Gamer92000/echo-dot-assist/issues/318) asks for
an offset).

**The microphone does not hear what you said.** It hears the room: echo, the Echo's own echo cancelling and
beamforming, the TV. The aligner's models were trained on clean read speech.

**Speech-to-text makes words of fragments.** 100 ms of "-xa" is a syllable. A German speech-to-text model hears
"Ja", others "a" or "the". A single stray syllable is enough to change a short command, and some speech-to-text
answers nothing at all to audio that opens in the middle of a word.

**The wake sound makes it harder.** The tone plays while you may already be speaking, and Amazon's echo canceller
leaves about as much of it in the audio as a quiet voice. That is a second thing at the start of a request that is
not your command ([issue #82](https://github.com/Gamer92000/echo-dot-assist/issues/82)); see below.

## What you can do

### Wake word in the request

**Voice › Requests › Wake word in the request** (settings page, off by default) sends the audio from just before the wake word
on. Speech-to-text then gets the whole sentence, "Alexa, turn on the light", as it was said: nothing of the first
word can be cut, and no stray piece of the wake word turns up, because there is no cut at all. It also helps short
commands: one-word commands ("on", "off", "an") are too short for Home Assistant's speech detector to start on, and
with the wake word in front it heard 334 of 335 commands under 0.6 s in a test.

The Echo still handles what it handles itself: "Alexa, stop" as a transcript still stops a ringing timer or music,
and "Alexa" with nothing after it still ends quietly. With **Requests and wake words in detail** on, the log says
`wake: the wake word sent too, from -670 ms relative to its end (the command from ...)`.

**A pause after the wake word.** Home Assistant's speech detector hears the wake word as the start of your command,
and from then on it ends the request after 0.7 seconds of quiet. "Alexa", a breath of a second, "wie spät ist es"
used to end in the breath: speech-to-text got "Alexa" alone
([issue #349](https://github.com/Gamer92000/echo-dot-assist/issues/349)). Now the Echo shortens such a pause to
about half a second. Nothing is moved: the wake word, the pause and your command go in the order you said them, and
only quiet is left out. This needs no guess about where the word ends. Every 10 ms of the pause gets a score for how
likely it is voice, from its level against the room's own noise and, on the Echo Dots, from Amazon's own speech
detector. Anything that may be voice goes as it was, and so does everything within 0.2 seconds after it and 0.25
seconds before it: the fading end of the wake word and the soft start of a command ("s", "sch", the closure before a
"p") are kept whole. Of clear quiet, nearly all is left out; in between, less. Only a pause that begins within 0.2
seconds of the wake word's end is shortened, so the quiet after a short command said in one breath ("Alexa, on") is
left alone: that quiet is how Home Assistant knows you are done.

Measured on our test recordings with the Echo's own answers for where the wake word ends: of 1427 requests with a
pause, 1233 were shortened, and nothing left out was nearer than 120 ms to the wake word or 109 ms to the command. Of
2776 said in one breath, 3 were shortened: in each the wake word's end was found after the command, and Home
Assistant ended the request up to 2.5 seconds later than it would have; nothing was cut. In Home Assistant's own
speech detector, of 100 requests with a 1.2 second pause 62 ended in the pause before, none now; with a 0.8 second
pause 9 before, none now. When Home Assistant checks the wake word itself (above) it leaves the word out before its
detector, and nothing is shortened.

Not with the wake sound On: it starts 0.2 to 0.3 seconds after the word, inside the pause. The Echo cannot tell the
sound's echo from you talking over it, so it counts the sound as voice, and a pause with the sound in it stays as it
was. With the wake sound on Automatic or Off it works. Automatic plays its tone after a second of quiet; Home Assistant
gets silence for it, and the pause is shortened through it, for up to 5 seconds after the tone began.

**What it costs, and how to avoid that:** Home Assistant's built-in sentences expect the command alone, so on their
own they do not recognise "Alexa, turn on the light". An AI (LLM) conversation agent understands it without
trouble. So:

- **With an AI conversation agent** (a large language model), switch it on. Nothing else to do.
- **With Home Assistant's built-in sentences** (alone, or with "Prefer handling commands locally" before an agent),
  tell Home Assistant to skip the wake word: a file in its `custom_sentences` folder, one per language you speak,
  then restart Home Assistant. Tried with the sentence matcher of Home Assistant 2026.12: "Alexa, turn on the
  kitchen light" and "Alexa, wie spät ist es" matched with this file, and did not without it.

  ```yaml
  # <config>/custom_sentences/de/wake_word.yaml  (the folder named by the language code: en, de, fr, ...)
  language: "de"
  skip_words:
    - "alexa"
  ```

  Put every wake word you use into the list ("computer", "echo", "okay nabu"), in lower case. The transcript in Home
  Assistant's debug view and history still starts with the wake word; only the matching skips it.

Not with Home Assistant's own wake word engine (Home Assistant hears the wake word there itself).

### Pause briefly after the wake word

A short pause after the wake word ("Alexa … turn on the light") lets the Echo start in it: 90 % right instead of
64 %. You need not wait for the tone.

### Let the Echo learn your home

- **Wake word › How it hears you › Language you speak**: the language you speak, not the wake word's. German voices
  saying the English "Alexa" were found in 48 of 75 tests with German sounds, in 23 with English ones. Automatic
  goes by Home Assistant's time zone and home location; the page shows what it found.
- **"Learn how the wake word is said here"** (on by default): leave it on. It starts to help from the sixth request
  and keeps adapting (74 % right instead of 55 % without it in the corpus; expect less with real voices:
  [Learning your home](Wake-words.md#learning-your-home)).

Amazon's Italian, Portuguese and Hindi wake words have no sounds for this yet, and neither have the languages listed
without them ([which](Wake-words.md#the-language-you-speak)): there the Echo goes by the simpler rule of step 4.

### Keep the wake sound out of the request

"Wake sound" set to **Automatic** (**Voice › Wake sound** on the settings page, or the select in Home Assistant) plays no tone when you go
straight on after the wake word, so none of its echo gets into your request; it plays the tone only when you pause.
Or switch the tone **Off**: the light ring shows that the Echo listens.

## Before you open an issue

We know the start of a request is sometimes wrong, and why: this page is the answer to "a piece of the wake word
reaches speech-to-text" and "the first word is cut". **An issue that reports only that will be closed with a link
here.** Please open one if you have:

- **a new idea** how to find the end better, one not listed below; or
- **a case far outside the numbers above**: the wrong start on most requests, with a pause after the wake word, and
  with "Language you speak" and "Learn how the wake word is said here" set as above.

For such a report, send:

- the `wake:` lines of the log for each request ([Reading the log](Reading-the-log.md)), with the time you spoke;
- Home Assistant's debug recordings of the same requests: add `debug_recording_dir` to Home Assistant's
  configuration (below) and restart it; the file `01_stt-*.wav` of each request is what reached speech-to-text;
- the wake word, the model (built in, or downloaded from Amazon and for which language), "Language you speak", and
  whether you paused.

```yaml
# configuration.yaml
assist_pipeline:
  debug_recording_dir: /share/assist_pipeline   # Home Assistant in a container: /config/assist_pipeline
```

**Tried already, and why it was not kept** (details in [Where the request starts after the wake
word](../wake-word-end.md) and [PLAN.md](../../PLAN.md)):

- an offset after Amazon's "heard", learned for each household (no gain: the word's end lies from 250 ms before
  "heard" to 450 ms after it);
- a longer search for the pause (300 ms: more right overall, but one-word commands lost entirely);
- a pause threshold relative to how loud the wake word was ("s" and "sch" in a command took its place);
- tighter limits on how far the aligner may move the end (they trade a stray syllable for a lost word);
- learned templates of the word's end, and its level contour, in place of the aligner (worse than the aligner).

Related open issues: [#164](https://github.com/Gamer92000/echo-dot-assist/issues/164) (German "Alexa"),
[#318](https://github.com/Gamer92000/echo-dot-assist/issues/318) (an offset),
[#139](https://github.com/Gamer92000/echo-dot-assist/issues/139) (the Echo Show 5's built-in model).
