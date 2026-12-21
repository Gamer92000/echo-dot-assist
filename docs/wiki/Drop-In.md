# Drop In

Talk between two of your Echos, as with Alexa's Drop In: one Echo calls another, and both rooms hear each other. The
sound goes straight from one Echo to the other, encrypted: no cloud, and not through Home Assistant either.

> [!TIP]
> **The short version.** Import the [Drop In blueprint](../../blueprints/automation/drop_in.yaml) into Home Assistant
> and make an automation from it. Then say "Alexa, drop in kitchen" to call the Echo in the kitchen. End the call with
> the action button or "Alexa, hang up", on either Echo.

- [What you need](#what-you-need)
- [Calling](#calling)
- [Answering](#answering)
- [During a call](#during-a-call)
- [Answering by voice](#answering-by-voice)
- [How the call sounds](#how-the-call-sounds)
- [In Home Assistant](#in-home-assistant)
- [When something goes wrong](#when-something-goes-wrong)

## What you need

- **Both Echos in the same Echo network.** Your Echos find each other on your network and share a key, so nothing
  else can call them: see [Several Echos](Several-Echos.md). The settings page lists them under **Echos**.
- **Features › Drop In** switched on, on both. It is on by default. Off, an Echo neither calls nor can be called.

Only your own Echos can call (the calls are signed with the Echo network's key), Home Assistant only over its
encrypted connection, the settings page only from a browser you approved. Details for the curious:
[Security: Drop In](../SECURITY.md#drop-in).

## Calling

There are three ways to start a call.

### By voice

1. Import the blueprint [`blueprints/automation/drop_in.yaml`](../../blueprints/automation/drop_in.yaml) into Home
   Assistant (2024.10 or later): Settings › Automations & scenes › Blueprints › Import blueprint, and paste the
   file's address on GitHub,
   `https://github.com/Gamer92000/echo-dot-assist/blob/main/blueprints/automation/drop_in.yaml`.
2. Create an automation from it. The sentences and the replies are inputs of the blueprint: change them there if you
   like.
3. Say "Alexa, drop in kitchen" (or "Alexa, verbinde mit Küche").

**Which Echo it calls**, from the Echo you spoke to, in this order:

1. the Echo in the area of that name (an alias of the area counts, and so does the name with accents left out:
   "Küche", "Kueche", "kuche");
2. else the Echo with that name;
3. else the Echo on that floor ("drop in upstairs");
4. else an Echo whose name has that word.

Of two Echos in one room, it calls one that is free.

**Languages:** sentences come for English, German, French, Spanish, Italian, Dutch and Romanian, and "drop in …"
works in every one. The reply is in the language of the voice assistant you spoke to.

**What it replies:** "Calling kitchen" once the call has started, otherwise why not:

- there is no Echo there;
- the other Echo has do not disturb on, its microphones off or Drop In off, is in a call, did not answer, is
  offline, or is not in this Echo's Echo network;
- the Echo you spoke to is in a call, has its microphones off, or is not an Echo with Drop In on;
- you named the Echo's own room.

When a call does not go through, the Echo you spoke to also plays the end-of-call sound. The reply comes at once,
except for an Echo that does not answer at all: that takes the 4 seconds the Echo waits for an answer.

**Renaming does no harm:** the blueprint finds the Echos by what they report about themselves, so renaming an Echo or
its entities in Home Assistant does not get in its way.

**The Echo Dot 3 refresh (Crumpet)** uses the same network name prefix as the Echo Dot 3. If calls to or from
this model fail with an older blueprint, choose **Re-import** from the blueprint's menu in Home Assistant.
You can keep your existing device names.

**In the automation's traces** each call shows up twice: once for the sentence, and once for the call itself, which
the automation makes in a run of its own. That way, if Home Assistant does not know an Echo's Drop In action, you are
not left with a plain "Done": the call's run ends with a repair that names the action, and the sentence's run still
answers.

### From Home Assistant

Call the action `esphome.<echo>_drop_in` of the Echo that should call, with `target:` the other Echo.

- `<echo>` is the calling Echo's node name, with underscores: `echo_dot_3_5695c4`. The node name is the name the
  Echo gave itself, from its model and the end of its MAC address (`echo-dot-3-5695c4`). It stays the same whatever
  you call the Echo in Home Assistant; the settings page shows it under **System › This Echo**.
- The target is the other Echo's name as it first appeared in Home Assistant ("Echo Dot 3 a1b2c3"), or its node
  name (`echo-dot-3-a1b2c3`).

```yaml
action: esphome.echo_dot_3_5695c4_drop_in
data:
  target: "Echo Dot 3 a1b2c3"
```

### From the settings page

On the **Echos** page, every other Echo's card has a **Drop In** button.

## Answering

**Features › Drop In › Drop In answers** decides what the called Echo does:

| Choice | What happens |
|---|---|
| **At once** (default) | Alexa's Drop In chime plays and the call connects straight away. |
| **After the action button** | The Echo rings for 30 seconds, and only a person at it connects the call: with its action button, on an Echo Show also with its screen, and with [Answer calls by voice](#answering-by-voice) on also "Alexa, answer". Nobody can listen into a room where nobody is. |

The ring shows Alexa's call animations while a call rings and runs.

**A call is refused** while the called Echo has do not disturb on, its microphones off, or another call running. The
caller's log and Home Assistant say why.

## During a call

**To end it**, on either Echo:

- press the action button;
- say "Alexa, stop" or "Alexa, hang up" (also "auflegen", "raccroche", "cuelga", "riattacca", "ophangen",
  "închide");
- or press "End Drop In" in Home Assistant.

**Also good to know:**

- **Music pauses** when a call connects, and does not start again by itself afterwards.
- **The volume buttons** set the call's volume. With [separate volumes](Music-and-volume.md#separate-volumes), calls
  have a volume of their own ("Call volume").
- **The wake word** works during a call, but not while the other side is talking: their "Alexa" for their own Echo
  would otherwise wake this one.

## Answering by voice

**Voice › Calls › Answer calls by voice**, off by default, settings page only. It lets "Alexa, answer" pick up a call
that rings on this Echo: a Drop In with **After the action button**, or a plugin's call. A phone's call over
Bluetooth answers by voice anyway, without this setting ([Phone calls](Phone-calls.md)).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-voice--calls-dark.png">
  <img alt="The Calls card on the settings page: the Answer calls by voice switch, off." src="img/settings/card-voice--calls-light.png">
</picture>

**The words**, each alone after the wake word (a few more of each language work too):

| Language | Words |
|---|---|
| English | "answer", "answer the call", "pick up", "accept" |
| German | "abnehmen", "annehmen", "rangehen" |
| French | "décroche", "réponds" |
| Spanish | "contesta", "responde", "atiende" |
| Italian | "rispondi" |
| Dutch | "opnemen", "neem op" |
| Romanian | "răspunde" |

**Only a request this Echo's own wake word began counts**, also one in which the wake word cut off a reply. A question
Home Assistant asks back, an announcement that listens, or Home Assistant's own wake word does not count: Home
Assistant opens those itself, and a call that only a person at the Echo may answer must not be answered by Home
Assistant.

**Say it to the Echo that rings.** If another Echo takes the wake word, nothing is answered.

**Off**, "answer" goes to Home Assistant like any other request, and the log says why the call was not answered.

> [!NOTE]
> **What it costs.** Home Assistant turns your speech into words. With this on, a Home Assistant that put "answer"
> into one of your requests could answer such a call, and so could a TV (or a sound Home Assistant plays on the Echo)
> that says the wake word and "answer" while it rings.
> [Security: Drop In](../SECURITY.md#drop-in) has more.

## How the call sounds

**Your side.** Every Echo sends what Amazon's own calls sent: the audio front end's call processing, with noise
reduction, an even level and an echo canceller made for calls. It sounds natural and steady, a little duller than the
voice assistant's sound (up to a little over 4 kHz), and it carries across a room. There is no setting for it.

- The Echo Shows and the Echo Input do it the way their own calls did, through Android's call mode.
- Should the call processing stop during a call, the Echo switches to the voice assistant's microphone sound at once.
- Measured on the Echo Dot 2, 3 and 5; used on the Echo Show 5. On the Echo 2, Echo 4, Echo Dot 4, Echo Show 5 2nd
  gen, Echo Show 8 and Echo Input it is set up from their firmware, not tried yet.

**Echo.** The Echo's call mode cancels the other side's voice from what its microphones hear, but some is left, which
would come back to the other Echo. So an Echo sends its room only while someone there talks, and while the other side
talks it is turned down by 25 dB. Two people talking at once works only if the one here is clearly louder than the
echo of the other. As on a speakerphone: take turns.

**The connection.** The sound goes straight between the two Echos, encrypted (UDP port 28932, Opus). Each call gets a
key of its own.

**In the log**, at the end of every call: `call: sent ...`, with which microphone was used, how much of the call this
side talked, the level in and out, the gain, and how much went out without being turned down. Send it along when you
report how a call sounded.

## In Home Assistant

Each Echo has, while **Drop In** is on:

| Entity | What it shows or does |
|---|---|
| **Drop In** | `idle`, `calling`, `ringing` or `connected` |
| **Drop In with** | the other Echo |
| **End Drop In** | a button that ends the call |
| **Drop In result** | an event for each call this Echo makes, as soon as its outcome is known |
| the action `esphome.<echo>_drop_in` | starts a call ([From Home Assistant](#from-home-assistant)) |

**The results** of "Drop In result":

| Result | Meaning |
|---|---|
| `connected` | the call is up |
| `ringing` | it rings there; `connected`, `declined` or `not_answered` follows |
| `declined` | someone ended it at the other Echo while it rang |
| `not_answered` | it rang there and nobody answered within 30 seconds |
| `busy`, `do_not_disturb`, `microphones_off`, `drop_in_off` | the other Echo refused, and why |
| `no_answer` | no word from the other Echo within 4 seconds: off or out of reach |
| `not_found` | the other Echo is not in this Echo's network |
| `busy_here`, `microphones_off_here` | this Echo refused: it is in a call, or its microphones are off |
| `cancelled` | ended here before it connected |
| `failed` | the call failed for another reason |

An automation reacts to it with a state trigger on the event entity and reads
`trigger.to_state.attributes.event_type` (put your own Echo's entity id in place of the example's):

```yaml
triggers:
  - trigger: state
    entity_id: event.echo_dot_3_5695c4_drop_in_result
conditions:
  - condition: template
    value_template: "{{ trigger.to_state.attributes.event_type == 'do_not_disturb' }}"
actions:
  - action: persistent_notification.create
    data:
      message: "The other Echo has do not disturb on."
```

## When something goes wrong

### The blueprint finds no Echo at all

A blueprint imported before 2026-10-11 cannot find Echos with newer versions. Import it again: the blueprint's menu ›
Re-import. Replies you changed by hand before then have fewer entries; the missing ones are said in English until you
add them.

### The reply is "The call to kitchen did not go through", after up to 4 seconds

The Echo you spoke to runs a version from before 2026-10-11, which does not report what came of a call. Update it:
newer versions give the reason at once.

### A call is refused

The other Echo has do not disturb on, its microphones off or Drop In off, or is already in a call. The caller's log
and the "Drop In result" event say which.

### "Not in this Echo's network"

The two Echos do not share an Echo network. See [Several Echos](Several-Echos.md#when-something-goes-wrong).

### The other side hears an echo, or words are cut off

Take turns: while the other side talks, this side is turned down by 25 dB, so two people talking at once only works
if the one here is clearly louder. Send the `call: sent ...` lines from both Echos' logs if it is worse than that.

### "Alexa, answer" goes to Home Assistant instead

**Answer calls by voice** is off, the call rings on another Echo than the one that took the wake word, or the request
was opened by Home Assistant (a question back). See [Answering by voice](#answering-by-voice).
