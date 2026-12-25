# Clock

The Echo Dot 4 with clock (`ganache`) has a four-digit seven-segment display beside its light ring. This page is
about what it shows and how it behaves. The Echo Show's screen clock is on [Echo Show](Echo-Show.md#clock-when-idle);
where the Echo's time and time zone come from is in [In Home Assistant](In-Home-Assistant.md#time-and-time-zone).

> [!TIP]
> **The short version.** The display shows `--:--` until Home Assistant has set the Echo's time, then the time in
> Home Assistant's time zone. It follows **LED brightness**, and goes dark when hassmic stops.

- [What it shows](#what-it-shows)
- [Brightness](#brightness)
- [When something goes wrong](#when-something-goes-wrong)

## What it shows

- **`--:--`** until Home Assistant has set the time (over its encrypted connection, see
  [In Home Assistant](In-Home-Assistant.md#time-and-time-zone)). With **Time from the internet** on, NTP can set it
  too.
- **The time** in Home Assistant's time zone, in 24-hour form, or 12-hour where the Echo's language is US, Canadian
  or Australian, as the Echo Show's clock. It changes on the minute.
- **Nothing else yet**: alarms, timers and marquee text that stock's `displayd` showed are not drawn; stock's
  `displayd` is stopped while hassmic runs and started again when Alexa is turned back on.

## Brightness

The display follows **LED brightness** (auto included): 0 is dark, 1 to 100 scales its brightness the way Amazon's
ring does. It goes dark when hassmic stops.

## When something goes wrong

### The display stays dark

- Check that the Echo is a **Dot 4 with clock** (`ganache`); the other clock chips are not driven yet.
- Look in the log for `clock:` ([Reading the log](Reading-the-log.md)): "no lp5036 frame clock found" means the
  clock's chip was not found, and a write error names the file it could not write.
- Check that **LED brightness** is not 0.
