# Buttons

What each button on top of the Echo does, and how to use the buttons in Home Assistant automations.

> [!TIP]
> **The short version.** The action button (the one with the dot) starts a request without the wake word, pauses
> music and stops a ringing timer. In Home Assistant, the event entity **Button** fires for every press and every
> 1-second hold, so you can use the buttons in automations.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/buttons-dark.svg">
  <img alt="The buttons: action (talk, pause, stop an alarm, cancel; approve a login; hold 10 s for a factory reset), volume up and down (10 % steps; both held 2 s pairs Echos), microphone off (hardware mute), and your voice." src="../img/buttons-light.svg">
</picture>

- [The action button](#the-action-button)
- [The volume buttons](#the-volume-buttons)
- [The microphone button](#the-microphone-button)
- [The buttons in Home Assistant](#the-buttons-in-home-assistant)
- [Echo Show: no action button](#echo-show-no-action-button)
- [When something goes wrong](#when-something-goes-wrong)

## The action button

A press:

- **starts a request** without the wake word (with the first wake word's assistant, if you have
  [two](Wake-words.md#two-wake-words));
- **pauses music** playing on the Echo, and a second press carries on;
- **stops a ringing timer**;
- **cancels a request** while Home Assistant still listens or thinks, as on a Voice Preview Edition. Saying the wake
  word at that moment also cancels it, and the Echo listens for a new request. Both only when the Echo speaks
  [ESPHome](Advanced.md#esphome-or-wyoming) to Home Assistant, which is the usual way;
- **lets someone in** who is waiting for the button: a browser [logging in to the settings
  page](Settings-page.md#logging-in), or a phone [setting up the Wi-Fi](Setting-up-from-a-phone.md);
- **answers a call** that rings, [Drop In](Drop-In.md) or a [phone call](Phone-calls.md), and ends one that runs.

Held: the ring warns at 5 seconds, and at 10 seconds the Echo does a [factory reset](Reset-and-undo.md#factory-reset).

### Double and triple press

**Voice › Action button › Double and triple press of the action button**, off by default. The Echo Shows have no
action button, so not there.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-voice--action-button-dark.png">
  <img alt="The Action button card on the settings page's Voice page: the switch Double and triple press of the action button, off, with the line Press twice for next, three times for previous." src="img/settings/card-voice--action-button-light.png">
</picture>

- **Press twice** to skip to the next track, **three times** to go back to the previous one, for Music Assistant and
  for a phone playing over Bluetooth.
- Two or three presses count as one single press when nothing plays, during a Drop In call (ringing included), while
  a timer rings, and while a login waits for the button.
- **What it costs:** a single press waits 450 ms to see whether another follows, so a request starts, and music
  pauses, that much later.
- Home Assistant's **Button** event fires for whatever acts as a single press, never for a skip.

## The volume buttons

- **A press** turns the volume up or down by 10 points, from the nearest ten (at 43, a press up goes to 50), and the
  ring shows the level. While the Echo plays on a
  [Bluetooth speaker](Bluetooth-speaker.md), they set the speaker's volume. More on volumes:
  [Music and volume](Music-and-volume.md).
- **Both held together for 2 seconds** pair two Echos, so they can share wake words without Home Assistant's help:
  see [The shared key](Several-Echos.md#the-shared-key).
- **Held one second**, Volume up skips to the next track and Volume down to the previous one of what plays: Music
  Assistant, a phone over Bluetooth or a plugin's music. A short press still steps the volume, and Home Assistant's
  `volume_up_hold` and `volume_down_hold` events still fire.

The volume steps when you let go of the button within a second, so a step comes as you let go.

## The microphone button

The hardware mute, as on a stock Echo: the microphones are cut and the ring turns red.

- Home Assistant can mute the Echo too (its **Mute** switch), but only this button unmutes a hardware mute.
- **Mute also pauses the music**, from every source: Music Assistant, a phone over Bluetooth and a plugin's music are
  paused at their source, and unmuting resumes only what this mute paused (a track you paused from the phone or
  Music Assistant stays paused). Music that cannot be paused at its source, such as Home Assistant's media player, is
  silenced instead. Replies, sounds, timers and calls still play.
- It plays Alexa's own sounds for off and on ([Sounds](Sounds.md)). If the microphones are already off when the
  Echo's software starts, the ring shows it, but no sound plays.

## The buttons in Home Assistant

The event entity **Button** fires for each press and each 1-second hold, besides what the button does on the Echo:

| Event type | When |
|---|---|
| `action` | The action button pressed and let go within a second |
| `volume_up`, `volume_down` | A volume button pressed and let go within a second |
| `action_hold` | The action button held for 1 second |
| `volume_up_hold`, `volume_down_hold` | A volume button held for 1 second |

- **A press counts when you let go within the second**, so a hold never fires both.
- **A hold is Home Assistant's alone.** The volume steps, and the action button acts, only for a press let go within
  the second. Held on, the action button still warns at 5 seconds and resets the Echo at 10.
- **Nothing fires** for both volume buttons held (that pairs Echos), or for the press that lets in a browser or a
  phone setting up the Wi-Fi.
- **One exception for `action_hold`:** when a plugin was copied to this Echo from another one, the settings page
  shows a note about it. To take that note away, you hold the action button for a second while the ring shows the
  plugins' pattern (it waits a minute at most, three times an hour at most). That hold does not fire `action_hold`.
  See [Plugins](Plugins.md).

In an automation, trigger on the entity's state and check the event type:

```yaml
triggers:
  - trigger: state
    entity_id: event.kitchen_echo_button
conditions:
  - condition: template
    value_template: "{{ trigger.to_state.attributes.event_type == 'action_hold' }}"
actions:
  - action: light.toggle
    target:
      entity_id: light.kitchen
```

(Use your Echo's own entity id; in the automation editor: trigger "Entity", the Button event.)

## Echo Show: no action button

The Echo Shows have no action button. **Both volume keys pressed together and let go within a second** act as one:

- logging in on the settings page,
- opening debug access ([adb over Wi-Fi](Advanced.md#adb-over-wi-fi)),
- setting up from a phone,
- answering a call (Drop In or a phone call).

Held 2 seconds, the two keys pair Echos, as on a Dot. So there is no hold to reset an Echo Show: see
[Factory reset](Reset-and-undo.md#factory-reset) for the other ways.

## When something goes wrong

### The action button reacts late

With **Double and triple press of the action button** on, a single press waits 450 ms to see whether another
follows. Switch it off if you do not skip tracks with the button.

### An automation on `action_hold` missed a hold

A hold that took away the settings page's note about a copied plugin does not fire `action_hold`
([above](#the-buttons-in-home-assistant)). Neither does a press that let a browser or a phone in.

### The volume buttons do nothing in Home Assistant while held together

Both volume buttons held pair Echos, and fire no event: see [The shared key](Several-Echos.md#the-shared-key).
