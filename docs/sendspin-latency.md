# Sendspin: absolute output latency

A Sendspin client plays each chunk when the server says it is due, which only works if the client knows how long
its own output takes: from what it has handed over to the sound leaving the speaker.  hassmic keeps that as one
number per model, `board.music_latency_ms` (`devices/<codename>/board.c`), counted on top of what the audio backend
says is still queued.  The numbers here are measured with a microphone against the server's own clock, with the
latency station described below; anyone with a Raspberry Pi 4 and about €25 of parts can build one and check them
or measure a model that is missing.

## Results

Measured 2026-12-02/03 (the Echo Dot 4 2026-12-06) with the station's page: 30 chirps a run, three runs at 10 cm and three at 20 cm from the
grille, 70 s of stream before the first chirp, volume 60, 22–23 °C.  "Result" is when the sound arrived against
when it was due, with the latency the build counted then (late is positive); "counts" is what the model counts
since, the counted latency plus the result.

| Model | Codename | Counted | Runs | Result | Run medians | Std a run | Counts |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Echo Dot 5 | `cannoli` | 45 ms | 6 | +0.88 ms | +0.63..+1.72 | 0.05–0.30 | 46 ms |
| Echo Dot 3 | `donut` | 70 ms | 6 | -9.75 ms | -10.24..-9.05 | 0.07–0.25 | 60 ms |
| Echo 4 | `laser` | 70 ms | 5 | +20.02 ms | +19.76..+20.33 | 0.11–0.20 | 90 ms |
| Echo Dot 2 | `biscuit` | 70 ms | 6 | +24.58 ms | +24.09..+25.13 | 0.18–0.42 | 95 ms |
| Echo 2 | `radar` | 70 ms | 6 | +51.68 ms | +50.65..+52.58 | 0.18–0.42 | 122 ms |
| Echo Show 5 | `checkers` | 70 ms | 6 | -32.50 ms | -33.04..-32.32 | 0.05–0.30 | 38 ms |
| Echo Dot 4 | `brownie` | 70 ms | 6 | -23.44 ms | -23.66..-22.56 | 0.07–0.11 | 47 ms |

The Dot 5 is the check: measured with 45 counted, it came out within 0.9 ms, and counts 46 since.  The Echo 4's
sixth run found its chirps outside the recording and is left out.  The Dot 4's first session had 30 s of stream
before the chirps and slid from -35 to -24 ms within each run: mixsteer's glide onto the count (τ 20 s), still
under way.  Keep the 70 s.  The Dot 2 and the Echo 2 share the chip (MT8163)
and the mixer and still differ by 27 ms: what comes after the count is each model's own.

**Not measured:** the Echo Show 5 2nd gen (`cronos`), the Echo Show 8 1st gen (`crown`), the Echo Show 8 2nd gen
(`athena`) and the Echo Input (`cupcake`).  They count 70 ms, which stands in until someone measures them.

## What the number is counted from

**Models with Amazon's mixer** (Echo Dot 2, 3, 5, Echo 2, Echo 4): from the mixer's own count of what it has not
played yet (`MixerGetNumBytes`).  hassmic's model of its queue is steered onto that count (`mixsteer.h`), with any
difference at a stream's start glided out over about 20 s, too slowly to hear.  Where the mixer picks a new stream
up differs by up to ~10 ms from one stream to the next, and the sound moves with it; a model held at its own start
kept that offset for the whole stream (measured: six streams on the Dot 2 11 ms apart, on the Dot 5 16 ms).

**Android models** (the Echo Shows and the Echo Input): from Android's own presentation timestamp,
`AudioTrack::getTimestamp`, which says which frame the hardware presents and when.  OpenSL ES has no timestamp, so
hassmic finds the AudioTrack inside libwilhelm's player.  Counting only OpenSL ES's buffers misses what AudioTrack
and the HAL hold behind them (162 ms on the Show 5) and steps in a ±8 ms sawtooth against AudioFlinger's 24 ms
cycle, at a phase each stream starts with: the Show 5's streams lay 7.7 ms apart that way, against 0.7 ms by the
timestamp.  Where the AudioTrack is not found, or gives no timestamp within 1 s, hassmic counts the buffers alone and
says so in the log:

```
audio: the music player's AudioTrack not found: its queue from the slots
audio: music stream: no timestamp from AudioTrack in 1000 ms: timed by the slots
```

and where it works, for example:

```
audio: music stream: AudioTrack's timestamp 160.4 ms behind the slots (mean of 412; at its first +109.7 ms more), timed by it
```

Only the Echo Show 5 2nd gen (cronos) and the Echo Show 8 2nd gen (athena) are known to give good timestamps; the
figures above are the Echo Show 5 1st gen's (checkers), whose latency was measured timed by it.  Elsewhere (the Echo
Show 8 1st gen, crown; the Echo Input, cupcake) every new timestamp is checked against the buffers
(`src/hassmic/tsguard.h`, issue #408: on an Echo Show 8 1st gen one stream's timestamp fell behind by 36 s in six
minutes, in steps, and the music was dropped as late every few seconds).  While the buffers are being taken at the
rate, the output plays at the rate, so what the timestamp says AudioTrack holds behind them stays put: a jump of
more than 250 ms within 2 s of that, or a reading 500 ms from the stream's first, means the timestamp is wrong.  The
rest of that stream is then timed by the buffers plus the stream's own figure (its mean where that agrees with its
first reading, else the last good stream's, else its first reading), once, without switching back and forth; a
stream with such a reading does not set the next one's start, and one refused after its mean was learnt puts the
guess before it back.  After an underrun or a pause (nothing taken for 300 ms) the check waits 1 s; when
AudioTrack's output or device changes under a stream (a Bluetooth speaker), the check starts anew from the next
reading and that stream's mean is not learnt.  The log says so:

```
audio: music stream: AudioTrack's timestamp 868.1 ms behind the slots, +612.0 ms within: wrong, timed by the slots plus 256.1 ms for the rest of the stream
audio: music stream: its timestamp's mean not learnt for the next stream's start
```

On checkers, cronos and athena (`board.music_ts_trusted`) the same is judged and only logged ("looks wrong: still
timed by it (trusted on this model)"): their timing is the timestamp's, as before the check.

Sendspin's resync line gives both counts, `queued` (what the timing counts) and `slots` (the buffers alone).

Why a timestamp goes wrong is not known yet.  So the Echo keeps what AudioTrack said every 80 ms (the timestamp and
its status, the buffers' counts, AudioTrack's own position, underruns, output and device), and when a timestamp is
refused or doubted it writes the last 5 s and the next 3 s into the log (`audio: ts ...` lines), followed by the audio
path's lines of Android's own log (`audio: logcat: ...`, private: kept from plugins; the audio policy's, which may
name a Bluetooth speaker, only with the log's words on).  Each at most once in 10 minutes.  Those lines are what to
send with a report.

The Show 5 (checkers) ran the timestamp timing first; on the other Android models the AudioTrack is looked for the
same way (the Show 8 2nd gen, on Android 9, one level deeper).  The check and its log have run on none yet.

`HASSMIC_OUTPUT_LATENCY_MS` overrides the model's number for a test.  Music Assistant's per-player delay is the
owner's, for whatever comes after the Echo (an amplifier, a soundbar), and applies on top of this.

## How accurate

Each model's runs lie within 0.6 to 1.9 ms of each other, at 10 and 20 cm alike, so the distance and the speed of
sound are taken off correctly.  The spread within a run (std 0.05 to 0.42 ms) is mostly the Echo's own clock
filter over Wi-Fi; both the Pi and the Echos were on Wi-Fi for these runs.

Not checked independently: whether ALSA's DMA timestamps on the Pi lag the moment a sample was taken by more than a
few µs, and the microphone's group delay, which comes from its datasheet.  Both would shift every result by the
same amount.  Read the numbers as ±1 ms per model plus that common unknown.

## The station

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/latency-station-dark.svg">
  <img alt="A Raspberry Pi runs the Sendspin server. It sends the Echo under test audio due at T0; the Echo plays it, and an I2S MEMS microphone at distance d picks the sound up. The microphone sends its samples back over jumper wires on the Pi's header, clocked by the Pi's own I2S bit clock, so they are on the server's clock." src="img/latency-station-light.svg">
</picture>

- **The Pi is the Sendspin server and the recorder**, one program on one clock: aiosendspin's server keeps
  `CLOCK_MONOTONIC_RAW` (not `CLOCK_MONOTONIC`, which NTP steers), and the capture is stamped on it.
- **The microphone is clocked by the Pi.**  An I2S MEMS microphone is its own ADC; the Pi drives its bit and word
  clocks, so its samples come at the Pi's rate.  On a Pi 4 that clock comes from the same crystal as the system
  timer: -0.03 ppm against `CLOCK_MONOTONIC_RAW`.
- **When each sample was taken:** `capstamp.c` polls ALSA's DMA position and its timestamp every 25 µs;
  `fit.py` fits sample index to time, $T(n) = a + b\,n$, to the early edge of those stamps (a stamp is taken when the
  kernel looks, at or after the moment the position got there, never before; 80 % of them lie within 29–38 µs of
  the edge).
- **The run:** `station.py` pairs with the Echo as a Sendspin server, streams silence, then 30 chirps (500 Hz to
  10 kHz, 50 ms, -12 dBFS) one a second, each due at a known server time.  The arrival is found by the matched
  filter's envelope in a window from 200 ms before to 500 ms after the due time: the first rise over half the
  strongest peak, then its own peak within 2 ms (a later reflection can be the stronger one).  A chirp found at the
  window's start is refused.

The result per chirp:

$$L = T(n_\text{audio}) - \tau - T_0 - \frac{d}{c}$$

$n_\text{audio}$ the arrival's sample, $\tau$ the microphone's group delay (INMP441: 17.2 samples, 358 µs at
48 kHz, datasheet rev 1.1), $T_0$ the due time, $d$ the distance from the grille to the microphone's port, and $c =
331.3\sqrt{1 + t/273.15}$ m/s at $t$ °C.  At 10 cm the flight is ~0.29 ms; 5 mm of error in $d$ is 15 µs, 1 °C of
error in $t$ 0.5 µs.

## Building one

### Parts

| Qty | Item | Price |
| --- | --- | --- |
| 1 | Raspberry Pi 4 with Raspberry Pi OS | (existing) |
| 1 | I2S MEMS microphone breakout, **pin header soldered on**: a GY-INMP441 module, or Adafruit's ICS-43434 | €3–15 |
| 1 | Female-to-female jumper wires | €3 |
| 1 | Clamp or small stand for the breakout | €10–15 |
| 1 | Thermometer | €5–10 |

Check that the breakout comes with its header on (many come with a loose strip).  Another microphone needs its own
group delay from its datasheet (`station.py --tau-frames`).  A Pi 5's I2S is on its RP1 chip, with a clock of its
own: untried, and its tie to the system clock would have to be measured first.

### Wiring

With the Pi switched off:

| Breakout | Pi 4 pin |
| --- | --- |
| VDD | 1 (3.3 V) |
| GND | 6 |
| SCK (bit clock) | 12 (GPIO 18) |
| WS (word clock) | 35 (GPIO 19) |
| SD (data) | 38 (GPIO 20) |
| L/R | 39 (ground: the left channel) |

In `/boot/firmware/config.txt` (`/boot/config.txt` on releases before Bookworm): `dtparam=i2s=on` and `dtoverlay=googlevoicehat-soundcard`, then reboot.  The
microphone is then card 1 (`arecord -l`), S32_LE stereo, the 24 bits in the left slot.  The station captures from
`hw:` directly, never through `plughw:` or PipeWire, which would resample.

### Installing

From this repository on a PC, with SSH access to the Pi:

```sh
tools/latency-station/install.sh <user>@<pi>
```

It copies the station into `~/station`, builds `capstamp` there, installs aiosendspin 10.2.1, numpy and aiohttp into
`~/venv`, writes what each model counts now (from `devices/*/board.c`) for the page, and runs the page as the
systemd service `latency-station` on port 8080.  Run it again after pulling to update.

## Measuring

1. **Place the microphone** on its clamp, port towards the speaker, on its axis, 10 cm from the grille.  Close, so
   the room's first reflection comes well after the direct sound.  Measure $d$ to the port hole, not the board's
   edge.
2. **Open the page,** `http://<pi>:8080/`.  Pick the Echo (Sendspin players announced over mDNS), enter the room's
   temperature.  The defaults are what the results above used: positions 10 and 20 cm, 3 runs per position, 30
   chirps per run, volume 60, 70 s of stream before the chirps (the mixer models glide onto the count and the
   Android models learn their timestamp in that time).  The station sets the Echo's volume for each run and back after; it stops with an
   error where the Echo does not take it.
3. **The first time for an Echo, the pairing token:** Home Assistant's "Sendspin pairing token" entity of that
   Echo.  The station keeps the pairing; later sessions need none.  Music Assistant is pushed off the Echo for each
   run and takes it back after.
4. **Run.**  The page asks you to move the microphone to each position, runs there, and shows every chirp, each
   run's median and spread, and inside any chirp its spectrogram, waveform and matched filter.
5. **Read the result.**  The runs and both positions should agree within about 2 ms; if not, look for a run whose
   chirps were refused or a reflection taken for the arrival.  "What the Echo should count" is the model's new
   `music_latency_ms`: put it into `devices/<codename>/board.c`, or post it, with the session's numbers, on the
   model's issue.

Sessions stay on the Pi in `~/station/sessions/<id>/` (each run's recording, stamps, due times and clock tie) and on
the page under History, grouped by Echo.  The page asks nobody who they are and plays chirps on any Echo it finds:
keep it on your own network.  Its top bar switches the page between metric and Freedom units (°F and inches, an
eagle, a flag and a red-tailed hawk's scream: Jonathon Jongsma's recording, xeno-canto XC71575, CC BY-SA 3.0,
`web/scream.mp3.txt`); the station itself always works in °C and cm.

Without the page, on the Pi:

```sh
cd ~/station
~/venv/bin/python station.py --player ws://<echo-ip>:28928/sendspin --token token.txt --distance 0.10 --temp 23.5
~/venv/bin/python station.py --again <run folder> --distance 0.10 --temp 23.5    # analyse a kept run again
```

## References

[Sendspin specification](https://www.sendspin-audio.com/build/spec/),
[client guide](https://www.sendspin-audio.com/build/guide/client/);
[ALSA timestamping](https://docs.kernel.org/sound/designs/timestamping.html).
