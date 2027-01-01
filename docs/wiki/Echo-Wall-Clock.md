# Echo Wall Clock

Amazon's Echo Wall Clock is the battery clock with 60 lights around its face. Paired with an Echo, it sets its hands
to the Echo's time and shows the Echo's timers, as it did with Alexa.

> [!TIP]
> **The short version.** On the settings page, switch on **Music & Bluetooth › Echo Wall Clock** and press **Pair a
> clock**. Hold the button on the back of the clock until its light pulses orange. Within a minute the card says
> `Connected`.

- [Setting it up](#setting-it-up)
- [What it shows](#what-it-shows)
- [In Home Assistant](#in-home-assistant)
- [One Echo per clock](#one-echo-per-clock)
- [Batteries](#batteries)
- [When something goes wrong](#when-something-goes-wrong)

## Setting it up

1. On the [settings page](Settings-page.md), switch on **Music & Bluetooth › Echo Wall Clock** (off by default).
2. Press **Pair a clock** on its card.
3. Hold the button on the back of the clock until its light pulses orange (about 6 seconds).
4. Within a minute the Echo pairs with the nearest clock in pairing mode. The card shows the clock's name and
   `Connected`.

After that the Echo keeps the clock connected by itself. It connects again when the clock comes back, and takes the
clock's call when the clock wakes up (its light flashes blue).

Home Assistant is not needed to set it up. The clock talks Bluetooth Classic, so it pairs with the Echo itself: a
Bluetooth proxy in Home Assistant could not do this.

## What it shows

- **The time**, in Home Assistant's time zone. Until the Echo has talked to Home Assistant, it uses the zone it had
  the last time. The Echo sets the clock when it connects, every half hour, and at once when the zone or the Echo's
  own clock changes. A clock that is already right does not move its hands.
- **Timers**: each timer the Echo runs shows from its start, one light a minute, the soonest as a filled arc and its
  last minute by the second. Timers come from Home Assistant's voice assistant, so they need it (see
  [Timers](Timers.md)).
- **A paused timer** goes dark until it runs again; time added to a timer moves its lights.
- **A timer that rings** makes the ring of lights pulse for about 10 seconds. Stopping the ring clears it.

## In Home Assistant

With Home Assistant, the feature adds two entities for automations:

| Entity | What it does |
|---|---|
| **Wall clock search** | The same search as **Pair a clock** on the settings page. |
| **Wall clock** | The clock's name and state, as the card shows it: `Connected`, `Connecting`, `Not reachable`, `Off`, or `None` when no clock is paired. |

## One Echo per clock

A clock has one partner at a time, the last one it paired with. Pairing it with this Echo takes it from the Echo (or
the Alexa) it had; to give it back, pair it there again.

Switching **Echo Wall Clock** off lets the clock go but keeps the pairing, so switching it on again reconnects.
**Forget** on the card unpairs it.

## Batteries

While nothing changes, the Echo keeps the link in Bluetooth's low-power mode, as Alexa did, so the clock's batteries
last for months.

## When something goes wrong

### The clock's light blinks red

Its batteries are low. A clock in that state may pair but then ignores the Echo, drops the link or keeps the wrong
time. Put in new batteries, then press **Pair a clock** again.

### "Pair a clock" finds nothing

The clock is only found while its light pulses orange. Hold its button until it does, then press **Pair a clock**
again; the search runs for a minute. With more than one clock in pairing mode, the Echo takes the one it hears best.

### The card says "No clock paired yet." after it worked

The clock paired with another Echo (or Alexa) since, and no longer knows this one, so this Echo forgot it. Pair it
here again if this Echo should have it.
