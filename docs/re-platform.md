# Platform interfaces without PuffinApp

Static analysis of `firmware/donut/rootfs` (NS65741). Nothing here has been run on a device.
**UNVERIFIED** marks anything not proven from the binaries or configs.
Paths are relative to `firmware/donut/rootfs/` unless absolute.

First thing to run on the device — it enumerates every IPC service, property and current value:

```sh
lipc-probe -a -v      # LIPC (dbus) publishers: com.doppler.audiod, ledcontroller, ...
aipc-probe -a -v      # AIPC services: LedController, uxeventsvc, ...
service list          # Binder services (expect "LedController")
```

## 1. LED ring

### Confirmed

- `ledcontroller` (`system/etc/init/start_animation_noart.rc:11`, user `ledcontroller`, started at `post-fs-data`)
  owns the LED driver at `/sys/bus/i2c/devices/0-003f/{frame,led_current,boot_animation}` and the mute-ring PWM
  (`/sys/class/pwm/pwmchip0/pwm1`). It runs independently of PuffinApp.
- The driver (donut, measured 2026-11-12 with `scripts/led-probe.sh`; PLAN.md "Light ring live") is ISSI's
  IS31FL3236 (`issi,is31fl3236`, DT `channel-offset` 3). `frame` is text: 12 x `RRGGBB` and a newline, LED 0 first in
  the animation files' order; `libacehal_led.so` writes it `%02X%02X%02X` per LED, the file's colour x the brightness
  table's `pwm` (`led_mute_ring_config.json` `rgbTable`, index = level 0..100, by idme alsparams `capcolor`). The
  driver scales each channel by the unit's calibration as it takes a frame (`ledcalibenable` 1, `ledpwmscaling`
  `586a55` = R/G/B of 127, `ledpwmmaxlimit` `dbffd6`, idme `ledparams`), and `frame` reads back the scaled values.
  `led_current` 0/1/3 (Imax, /2, /4) follows the table too. ledcontroller writes `frame` only when its picture
  changes (never while idle or static), so a frame written by someone else stays until its next change.
- The Dot 2 (biscuit, measured 2026-11-13) has the same driver and `frame` text, chowned by the same
  `init.ledcontroller.rc`, but no mute PWM (its mute is the red ring in `frame`) and one table (`default`, pwm 0.137 at
  level 1 .. 0.875 at 100). `frame` reads back exactly what was written (no calibration seen): solid_blue at
  100/50/25/10/1 reads `DF`/`C0`/`68`/`3C`/`22`, the table's pwm x 255 truncated. Idle, a frame written by someone else
  stays; over a static pattern ledcontroller writes its own frame again within 0.4 s (the Dot 3 never did). The Echo
  2's firmware matches the Dot 2's in all of it (kernel driver, device tree, the HAL's frame and scaling code,
  libled_controller.so, the table: PLAN.md "Light ring live").
- It exposes three front doors:
  1. **Binder** service `LedController` (`amazon::ILedController`, `libled_controller.so`). Client: `system/bin/ledctrl`.
  2. **AIPC** service (`LedCtrl/AipcService`). Client: `system/bin/ledctrl_aipc`, which connects as `com.util.ledctrl`.
  3. **LIPC** events it subscribes to, listed in `system/etc/ledlipcconfig.json`:
     `com.amazon.puffin` → `set_animation`, `unset_animation`, `set_brightness`, `set_brightness_table`;
     `com.doppler.lasp` → `beam_index`; plus `com.doppler.OTAUpdate`, `com.crumpet.oobed`, `com.amazon.factoryreset`, `com.util.ledctrl`.
- Amazon's own boot scripts use the Binder CLI, as a non-puffin user: `system/bin/start_animation.sh` is just `ledctrl -s $1`,
  `stop_animation.sh` is `ledctrl -u $1`. So `ledctrl` needs no PuffinApp and no sender identity.
- `ledctrl` options (from its usage text): `-s PATTERN` set, `-u PATTERN` unset, `-c` clear all, `-g` list active,
  `-b 0..100` brightness, `-l` get brightness, `-a on|off` auto-brightness.
- Pattern names are the file names in `system/etc/led-resources/` without `.animation` (247 files).
  Format is plain text: `<duration>:<12 × RGB hex nibbles>` per frame, optional `loop` marker — custom animations are easy,
  but the directory is on `/system`.
- Layering/priorities come from `system/etc/led-resources/layer_config_common.json`.
- Sender check: the LIPC path only accepts events from the sources in `ledlipcconfig.json` (it subscribes per source:
  `Unable to subscribe to event %s from sender %s`). LIPC lets any process open any source name, so
  `lipc-send-event com.amazon.puffin ...` is not authenticated — **UNVERIFIED** on device.
- **`ledcontroller` is what starts Alexa.** At `bin/ledcontroller` 0x1c012–0x1c026: when the animation named
  `anim_start_phase2` ends, it calls `property_set("com.amazon.puffin.PUFFIN_START", "1")`. That property triggers
  `start puffin`, `start puffinmrmd` (`init.mt8516.rc:228`), `start dacd` (`system/etc/init/ahe_noart.rc:16`) and
  `start smarthomed` (`system/etc/init/init.smarthomed.rc:36`). No other binary or rc file sets it.

### Suggested mapping for the satellite

| State | Pattern |
|---|---|
| listening | `ca-active-start` (UX config uses it; `ca-active-start_step-0..39` point at a direction) or `alexa_wake-up` |
| thinking | `active-thinking` |
| talking | `active-talking` |
| back to idle | `ca-active-end`, then unset |
| error | `anim_start_error_short` or `error` |
| mic muted | `mics-off_start` → `mics-off_on`; leaving: `mics-off_end` |
| volume | `volume_step-01..30` |

### Commands to try

```sh
ledctrl -g
ledctrl -s active-thinking ; sleep 3 ; ledctrl -u active-thinking
ledctrl -s ca-active-start ; sleep 2 ; ledctrl -u ca-active-start ; ledctrl -s ca-active-end
ledctrl -c
# LIPC alternative (parameter type assumed to be one string) — UNVERIFIED
lipc-send-event com.amazon.puffin set_animation -s active-talking
```

### `uxeventd` (animation + earcon bundles)

- `system/etc/init/init.uxeventd.rc`, user `uxevent`, AIPC service `com.amazon.visualindicator.uxeventsvc`.
  It plays the 155 named events in `system/etc/uxconfig.json` (`listening`, `thinking`, `talking`, `speech-end`,
  `mics-off-start`, `volume-step-NN`, `bluetooth-connected`, ...): LED animation through `ledcontroller` over AIPC,
  earcons through its own Reggae media player into `mixer`.
- Request names seen in the binary: `startEvent`, `stopEvent`, `customevent`, `CLEAR`, `CLEAR_LAST`; JSON fields
  `eventName`, `name`, `subName`, `earconName`, `caName`, `raName`, `preemptive`. It also has
  `requestWakeWordBlock` / `requestWakeWordUnblock` and `requestAudioFocus`, which call back into `com.amazon.puffin`.
- Exact request payload is **UNVERIFIED**. Capture it on a stock device:
  `aipc-wait-event -m` while saying "Alexa", then replay with `aipc-send-request -n com.amazon.visualindicator.uxeventsvc ...`.
- Recommendation: use `ledctrl` for LEDs and play earcons ourselves through `MixerOpenPlay(..., "Earcon")`.
  `uxeventd` expects PuffinApp for audio focus and is not needed.

### Timer and alarm patterns (disassembly of donut's PuffinApp, 2026-10-08)

- `ledcontroller` only plays patterns listed in `layer_config_common.json` ("Animation %s not in map. Check entry in
  layer_config file(s)"); a file in `led-resources/` is not enough. `active_timer`, `ready_timer`, `active_alarm`,
  `ready_alarm` and `micsoff-ready-*` have files but no entry, on donut, biscuit and radar alike.
- PuffinApp's `UXEventArbitrator::onAlertStateChange` (0x25cfc0) picks the event from the AVS alert (type at +0xc:
  0 ALARM -> `ready-alarm*`, 1 TIMER and 2 REMINDER -> `ready-timer*`; state at +0x10) and pushes it with
  `pushUXEventLockedToQueue` (0x25797c; 1 start, 2 stop):
  STARTED, FOCUS_ENTERED_FOREGROUND: start `ready-timer` (looping, layer 3: listening and replies show over it);
  FOCUS_ENTERED_BACKGROUND: start `ready-timer-short` (one shot, layer 4); READY, STOPPED, SNOOZED, COMPLETED,
  PAST_DUE, ERROR: stop `ready-timer`; DELETED, SCHEDULED_FOR_LATER: nothing.

### Verified on device (2026-09-21, unregistered device in setup mode)

- `ledctrl -s active-thinking` shows and loops until `ledctrl -u active-thinking`. Works as root, no PuffinApp needed.
- `ledctrl -g` is unreliable: it keeps listing a pattern after `-u` stopped it (log: `LedCtrl/Leds: Stop <pattern>`) until `-c`,
  and it never listed the `setup-mode` spinner. Trust the `LedCtrl/Leds: Start|Stop` log lines instead.
- `uxeventd` starts the orange `setup-mode` spinner on an unregistered device (`uxconfig.json`: `state-boot-up-oobe`,
  `oobe-setup-mode-on`, groupId 5). `ledctrl -c` does **not** clear it; `ledctrl -u setup-mode` does. While it runs it hides
  other patterns (`mics-off_on` was not visible), and `ledcontroller` first looks for `<pattern>-setup-mode`.
- `ledctrl -l` reports `Current brightness = 0` although patterns are visible: auto brightness in a dark room (level 0 is
  the dimmest step, not off; see "Auto brightness").

### Auto brightness (disassembly of donut's `ledcontroller`, device 2026-10-01)

- All of it is in `ledcontroller`: `AutoBrightnessManager` with an `EchoAmbientEngineHal` over
  `libacehal_ambientLightSensor.so`. PuffinApp has no part in it (`changeAdaptiveBrightnessState` in libPuffinUtils is
  a demo-mode event name). Binder slots 0x2c/0x30 of the Controller (`ledctrl -a on|off`) start and stop it; no static
  call to the start was found, yet it runs after every boot (Echo Dot 2: auto off, level 50, reboot: 9 again at 40 lx).
  The on/off flag is not saved anywhere.
- Engine config, hardcoded (`Config(3, 20, 100, 0, 100)` at 0xd704): response time 3 s, 20 Hz, brightness cap 100,
  lux range replaced by the HAL's `getMinLux`/`getMaxLux` = 0..400. Curve coefficients -43, 1053, 0, 0 (0xc6f0).
- Per sample (0xca38): lux clamped to 0..400, exponential average with a = 1 - 0.01^(1/(3 s × rate)) (99 % in 3 s),
  t = avg/400, level = clamp((-43 + 1053 t) / 1000, 0.005, 1) → on donut 0.26 × lux - 4.3, full at ~400 lx.
- Loop (0x20a60): 20 Hz while the target is more than 0.005 away, 1 Hz once settled; each step moves 1/60 of the range
  (half that when brightening in the dark, target < 0.2), so full range in ~3 s. `start` begins from 1.0: switching it
  on ramps down from 98. Each step goes through `Controller::setBrightness`, which writes
  `persist.ledbrightness.bootup` (restored at boot; 80 when unset).
- A manual level (`ledctrl -b`, AIPC `set_brightness`) does not stop it; the engine overwrites it once the light
  changes by more than half a step. `ledctrl -a off -b N` in one call applies in that order.
- HAL lux on donut (`als_donut_puffin_facade`): `atof` of `/sys/bus/i2c/devices/0-0039/iio:device0/calibrated_lux`
  (computed by the kernel driver from ch0/ch1, the DT coefficients and idme `alscal`). radar and biscuit facades name
  `0-0029/iio:device0/calibrated_lux` (TSL2584, no driver bound on our units) and `0-0039/als_calibrated_lux` (TSL2540).
- `set_brightness_table` is ignored; the brightness-table symlinks point at files donut does not have.

### Open questions

- ~~Do two active patterns layer as `layer_config_common.json` says?~~ Yes, per LED: a higher layer's black pixels
  show the lower ones; in one layer only the first listed active one shows, the rest wait. Every `layer_config*.json`
  becomes a compositor of its own, and two of them overwrite each other; ledcontroller loads all animations once, at
  its start (PLAN.md "Light ring as a Home Assistant light", where our own set is described).
- How layers mix (disassembly of `ledcontroller`, donut and biscuit the same code, 2026-10-21, issue #57): per LED,
  the active animations' frames top layer first (composer 0x19758 on donut); each pixel weighs what is left of 1
  after the ones above, and takes its own brightest channel / 255 off what is left; channels are summed and
  truncated. Black weighs nothing (transparent); a dark pixel covers almost nothing (`000001` over red leaves
  254/255 of it). The HAL (`libacehal_led.so` `scaleDutyCycle`) then multiplies each channel by its brightness
  table's `pwm` (< 1 at every level on both models, from `led_mute_ring_config.json`) and truncates: a channel of 1
  never reaches the driver. 3-digit pixels are nibble-doubled (`001` = `000011`).
- The layer config (parser 0x1b144): `numberOfLayers` is any int; each key "0".."N-1" must be an array of strings,
  else the whole file fails and that compositor knows no animation. The number only orders the layers; within one,
  the lowest index of the active ones shows. The joined name looked up before composing is "<lower>-<higher>-...",
  once per change of the active set, not per frame. `ledctrl` takes repeated `-s`/`-u` in one run (getopt loop, one
  Binder call each, in order) and starts with the flag that lets the layers below show; there is no call for several
  patterns at once, nor for a raw frame or per-LED colours (ILedController codes 1-12).
- ~~Does `ledcontroller` still follow `com.doppler.lasp beam_index` (published by `mixer`) when PuffinApp is down?~~
  Yes, but only for `active-start` and `active-end`, and only while that is the one active animation (issue #22,
  biscuit 2026-10-11; the chain and the measurement are in PLAN.md under "LED ring states"). The `ca-active-*`
  patterns never turn. `lipc-set-prop -i com.amazon.ledd BeamDirection N` sets the turn by hand (N LEDs).

## 2. Volume

### Confirmed

- Volume lives in `mixer` (`libaudioCtrl.so`), published on LIPC as **`com.doppler.audiod`**. `mixer` also registers
  `com.doppler.mixerpb`, `com.doppler.mixerrec`.
- CLI: `system/bin/audio_manager_set_prop` / `audio_manager_get_prop` → `liborpheusaudiomanager.so` → LIPC
  `com.doppler.audiod` (`LipcSetIntProperty`, `LipcGetIntProperty`, `LipcSetStringProperty`). No PuffinApp involved.
- User EQ (the Alexa app's bass/mid/treble) is on a third `mixer` source, **`com.doppler.lasp`** (`libasp`), also without
  PuffinApp (verified 2026-09-24):
  ```sh
  lipc-get-prop -s com.doppler.lasp LASP_CMD_GET_USER_EQ_INFO
  lipc-set-prop -s com.doppler.lasp LASP_CMD_SET_USER_EQ_INFO '{"bands":[{"name":"BASS","level":4},{"name":"MIDRANGE","level":0},{"name":"TREBLE","level":-2}]}'
  lipc-set-prop -s com.doppler.lasp LASP_CMD_ADJUST_USER_EQ_INFO '{"bands":[{"name":"TREBLE","levelDelta":3,"levelDirection":"DOWN"}]}'
  ```
  Levels are whole dB, clamped to -6..+6; the mixer stores them in `/data/misc/audio/audioCtrl.cfg`. `lipc-probe -v
  com.doppler.lasp` lists the other `LASP_CMD_*` properties (ultrasound, crossover, volume curve, debug info).
- Cheesecake's wake arbitration now uses the same service through liblipc: set the micAsr-derived metadata string, then
  read the arbitration JSON once, and send stream-stopped through the integer setter when the command ends. These calls
  share the LASP FIFO with listening-mode and EQ writes, preserving their order without blocking the core-lock caller.
  The getter starts AFE diagnostics even on a failed or malformed reply, so Hassmic records an attempted call and still
  sends cleanup; it never repeats that getter through a CLI fallback. See [FINDINGS.md](FINDINGS.md#listening-mode) for
  the property details and failure behavior.
- Properties and ranges, from the tools' help text:

| Property | Values |
|---|---|
| `MainVolume`, `AlarmVolume`, `TTSVolume`, `TelephonyVolume`, `RingVolume`, `NotificationVolume`, `AccessibilityVolume`, `SystemVolume`, `NavigationVolume` | 0–100 |
| `MaxVolumePercentage` | max volume limit |
| `Mute` | 1 = mute, 0 = unmute |
| `MuteVolType <type> <0/1>`, `ToggleMute <type>` | per volume type |
| `AllowMic` | 1/0 — "Set Mic Recording allow state" |
| `SilenceMic` | 1/0 — silences mic audio while mic is active |
| `LPMState` (get) | low-power-mode state |
| `MixerInfo` | dumps mixer state to `/var/lib/audioserver/MixerState.txt` |
| `InvalidateRecordStreams`, `DumpPlayback`, `CaptureRecordStart <stream>` / `CaptureRecordStop` | debug |

- Change events on the same source: `MainVolumeChanged`, `DebouncedMainVolumeChanged`, `TTSVolumeChanged`,
  `AlarmVolumeChanged`, `MuteChanged`, `muteStateChanged`.
- LIPC's callback signature is `callback(handle, event_name, event, user_data)`; argument two is the event name, not the publisher.
  `LipcGetEventSource(event)` returns the publisher, and `LipcSubscribe(handle, "com.doppler.audiod")` scopes the subscription to audiod.
- Cheesecake 8349's direct LIPC subscriber confirmed `MainVolumeChanged`, `TTSVolumeChanged`, and `MuteChanged` on both property changes and restoration under enforcing Hassmic identity; `MusicAudibleChanged` also appeared beside playback-Mute transitions, though its meaning was not tested with active playback.
- Cheesecake Hassmic now uses `LipcGetEventSource` for publisher filtering; the production daemon adopted an external MainVolume change and corrected TTSVolume and playback-Mute changes under enforcing Hassmic SELinux.
- Volumes persist in `/data/mixer_meta/audiodVolumes` (`init.mt8516.rc:154`).
- Which stream follows which volume (Echo Dot 2, 2026-10-17; a 1 kHz tone through `mixplay -t <type>` per stream,
  recorded in micRaw, each property in turn 70 -> 30 with the others at 70; hassmic stopped with SIGSTOP):

| Stream | `MainVolume` | `TTSVolume` | `AlarmVolume` |
|---|---|---|---|
| Music | −12.4 dB | 0 | 0 |
| TTS | 0 | −10.9 dB | 0 |
| Earcon | −12.0 dB | 0 | 0 |
| Alarm | 0 | 0 | −12.0 dB (tops out early: below) |
| Voip | about −12 dB | about −7 dB | 0 |

  Voip is the call mode's: its tones were cut to ~200 ms and its level wandered ±2 dB from one to the next (noise
  dependent volume), so its row is rough.  `NotificationVolume`, `SystemVolume`, `RingVolume`, `TelephonyVolume`,
  `AccessibilityVolume`, `NavigationVolume` answer nothing on the Dot 2 (`audio_manager_get_prop` prints nothing).
  The mixer itself ducks nothing: music held its level under Earcon, Alarm and TTS tones alike (hassmic ducks).
  `audio_manager_set_prop` takes ~105 ms to return, and the mixer ramps to a new volume over ~150 ms more.
- The volume curve (same tone at -30 dBFS, so speaker and mic stay linear; Music, Earcon and TTS within 0.5 dB of
  each other), dB under volume 100: 90 -10.0, 80 -14.0, 70 -18.4, 60 -19.5, 50 -22.4, 40 -26.5, 30 -30.5, 20 -35.7,
  10 -40.6, 5 -47.3, 0 silent.  The top of it is not the mixer's: libasp's speaker pipeline has a volume of its own
  (`CurrentVolume` in `LASP_CMD_GET_ASP_DEBUG_INFO`, settable with `lipc-set-prop -i com.doppler.lasp
  LASP_CMD_NOTIFY_CURRENT_VOLUME <n>`) and adds +7.6 dB to the whole output at 90 and +14.5 dB at 100, nothing at 70
  or below (MainVolume fixed at 50, `CurrentVolume` stepped).  It follows whichever of `MainVolume` and `TTSVolume`
  was set last; `AlarmVolume` does not move it, hence the Alarm stream's top end 12 dB under the others.
- Voip's curve, with speech instead of tones (call mode cuts tones; Echo Dot 2, 2026-10-17: 4.5 s of
  `testdata/alexa_espeak.raw` at 16 kHz through `mixplay -t Music` and `-t Voip` in turn, MainVolume and TTSVolume
  both at 80, 50, 20, micRaw, each play aligned to the speech's own envelope and measured on its active frames): the
  same shape as Music's, a constant ~6.5 dB under it (80: -6.5 dB, 50: -6.9, 20: -6.0; from 80 to 20 Voip falls
  19.2 dB, Music 19.8).  So the curve above holds for calls too, and the 6.5 dB are call mode's processing, which a
  stock call has as well.  `device-logs/volexp/callcurve.*`.

### Commands to try

```sh
audio_manager_get_prop MainVolume
audio_manager_set_prop MainVolume 40
audio_manager_set_prop Mute 1 ; audio_manager_set_prop Mute 0
audio_manager_get_prop AllowMic
lipc-get-prop -i com.doppler.audiod MainVolume          # same thing via LIPC — property name UNVERIFIED
lipc-set-prop -i -- com.doppler.audiod MainVolume 40
lipc-wait-event -m com.doppler.audiod '*'               # watch volume/mute events
```

### Open questions

- Exact argument order of `audio_manager_set_prop` (help text suggests `<prop> <value>`). **UNVERIFIED**
- ~~Does TTS played on the `TTS` stream follow `TTSVolume`, `MainVolume`, or both?~~ `TTSVolume` alone (table above).
- Note for the mixer work: `AllowMic` may default to 0 until PuffinApp sets it, which would give silent capture. Check it
  first if `micAsr` returns zeros. `CaptureRecordStart micAsr` is a built-in capture dump worth trying.

## 3. Buttons and mic mute

### Confirmed

- `system/etc/acebutton_config.json`: one GPIO keypad at **`/dev/input/event3`**, `EV_KEY`:

| Button | Key code | Values |
|---|---|---|
| volume up | 115 (`KEY_VOLUMEUP`) | 1 down, 0 up, 2 repeat (300 ms, then 150 ms) |
| volume down | 114 (`KEY_VOLUMEDOWN`) | same |
| action ("uber") | 138 (`KEY_HELP`) | same |
| mic mute | 113 (`KEY_MUTE`) | 1 down, 0 up |

  Timing: 5 s hold on action = OOBE/setup mode, 21 s = factory reset (`oobeHold`, `factoryResetHold`).
- `acebuttond` (`init.mt8516.rc:385`, started at line 71) reads the device; `aceinputmanager`
  (`system/etc/init/init.inputmgrd.rc`) republishes through `ace_eventmgr` (`aceEventMgr_publish`, source
  `com.ace.inputmanager`). `mixer` also knows a `com.doppler.buttond` LIPC source and asks it for the mic-mute state
  (`AudioCtrl:getMicMuteState: get mic state from button failed`).
- Simplest subscription for our daemon: open `/dev/input/event3` and read `struct input_event`. evdev allows several
  readers. Whether `acebuttond` takes an exclusive grab (`EVIOCGRAB`) is **UNVERIFIED** — `getevent -l /dev/input/event3`
  on the device answers it in one second.
- If `acebuttond` keeps running it keeps its own behaviour: 5 s action hold starts `oobed` (setup mode, soft AP),
  21 s hold factory-resets. Keep that as a rescue path, or stop `acebuttond` and handle everything ourselves.
- **Mic mute is a hardware circuit with a kernel driver**, `gpio-privacy` (strings in the kernel in `firmware/images/boot.img`:
  `gpio-privacy-state-gpios`, `privacy_enable_gpio`, `privacy-button`, `gpio-privacy: no state-gpios`). Sysfs:
  `/sys/devices/platform/gpio-privacy/state` and `/enable`, owned by `ace_button_mgr` (`init.mt8516.rc:62-63`).
  The driver reports the latch state and emits the key event; software can read `state`.
  That the latch cuts the microphones electrically, and that software can only *enter* privacy mode through `enable`
  but not leave it, matches Amazon's published `gpio-privacy` driver — **UNVERIFIED** for this board.
- The red mute ring is software: `ledcontroller` drives PWM1 using the brightness table in
  `system/etc/led_mute_ring_config.json` (copied to `/data/ledcontroller/`). Whether it lights by itself from the
  privacy state or waits for a `mics-off_*` pattern is **UNVERIFIED**.

### Commands to try

```sh
getevent -l /dev/input/event3                 # press each button
cat /sys/devices/platform/gpio-privacy/state  # before and after pressing mute
lipc-probe -v com.doppler.buttond
lipc-wait-event -m com.doppler.buttond '*'
ace mw buttonmanager get_button_number
```

### Open questions

- With mute active, does `micAsr` deliver zeros, stop delivering, or does `mixer` close the stream?
- Does the red ring come on with PuffinApp stopped?

## 4. What depends on PuffinApp

### Confirmed

- Nothing in any rc file restarts, watches or reboots on PuffinApp. `puffin` and `puffinmrmd` are plain `disabled`
  services without `critical` or `onrestart` (`init.project.rc:9`, `init.mt8516.rc:448`). The only `critical` services
  are AOSP's (`ueventd`, `servicemanager`...).
- `healthcheck` (`init.mt8516.rc:442`) is a boot-time oneshot gated by `/proc/idme/dev_flags`; it checks the A/B slot, not Alexa.
- `perfrecoveryd` (`system/etc/perfrecoveryd/perfrecoveryd_config.json`): reboots only on critical memory pressure after
  ≥ 7 days uptime and 15 min idle; kills named processes over a memory limit (`perfrecoveryd_memory_guardrail.json`).
  It does not care whether PuffinApp exists. Our daemon is not in its list, so it has no limit.  The Dots' list is
  Alexa's daemons and `wifisvc`, all stopped by us; on the Echo Input it named `system_server` with a limit a satellite's
  is always over, so it is stopped there and on the Shows, whose lists name system_server too (`MEMGUARD_SERVICES`,
  docs/re-cupcake.md).
- Power: `system/etc/pwrsvc_config.json` has `"autosleep_forbidden": true`, and low-power mode is only switched on when
  PuffinApp sets `com.amazon.puffin.LPM_ELIGIBLE=1` (`system/etc/init/pwrsvcd.rc:24`). Without PuffinApp the device never autosleeps.
- PuffinApp start chain: boot animation `anim_start_phase2` ends → `ledcontroller` sets
  `com.amazon.puffin.PUFFIN_START=1` → init starts `puffin`, `puffinmrmd`, `dacd`, `smarthomed` (see section 1).
- OOBE: `oobed` only runs when someone sets `com.amazon.puffin.OOBED_START` to `on_boot`, `on_button_press` or
  `on_network_disconnect` (`system/etc/init/init.oobe.puffin.rc`). The setter is PuffinApp (`com.amazon.puffin.OOBED_START`,
  `OOBE_SETUP` strings in it) and, for the 5 s hold, the button path. With PuffinApp stopped, a deregistered device
  should sit idle rather than enter setup mode — **UNVERIFIED**.
- **Firewall — this matters for the satellite port.** `def_firewall` runs `system/bin/firewall.sh start default` at
  `sys.boot_completed=1`: policy `INPUT DROP`, `OUTPUT` open. Inbound TCP allowed on `wlan0`: 4070, 4071,
  **16384–32767**, 40317, 55442–55443, 55445, 6543, 5540, 5541. Inbound UDP 5353 (mDNS) and 1900 are allowed.
  Wyoming's 10700 and ESPHome's 6053 are **blocked**. Two fixes that need no edit of Amazon files:
  - listen inside 16384–32767 (for example 16053) and advertise that port over mDNS, or
  - create `/system/bin/debug_firewall.sh`; `firewall.sh` sources it as root at the end of the default setup if it exists
    (`DEBUG_RULES_HOOK`), e.g. `iptables -A INPUT -i wlan0 -p tcp --dport 6053 -j ACCEPT`.
- Wi-Fi: standard `wpa_supplicant` with `/data/misc/wifi/wpa_supplicant.conf` and control socket `wpa_wlan0`
  (`init.connectivity.rc:121`). Amazon's HAL (`libacehal_wifi.so`) drives it with `ADD_NETWORK` / `SAVE_CONFIG`, so
  profiles persist in that file; `netmgrd` + `wifisvc` keep the link up and run DHCP, independent of PuffinApp.
  A device already set up with the Alexa app keeps its Wi-Fi after PuffinApp is disabled.

### Commands to try

```sh
getprop | grep -iE "puffin|oobe|audio_mixer|init.svc"
stop puffin ; stop puffinmrmd ; stop dacd ; stop smarthomed
sleep 600 ; uptime ; getprop | grep init.svc | grep -v running      # nothing should have rebooted or restarted
iptables -S INPUT
# Wi-Fi without the app
wpa_cli -i wlan0 -p /data/misc/wifi/sockets status
wpa_cli -i wlan0 -p /data/misc/wifi/sockets add_network            # then set_network N ssid/psk, enable_network, save_config
ace mw net_cli                                                     # lists Amazon's own network commands
```

### Open questions

- Persistent way to keep PuffinApp off. Candidates, least invasive first: (a) our own init service that runs
  `stop puffin; stop puffinmrmd; stop dacd; stop smarthomed` after `PUFFIN_START=1` and starts our daemon on the same trigger;
  (b) comment out `start puffin`/`start puffinmrmd` in `init.mt8516.rc:230-231`. Option (a) leaves Amazon's files untouched
  but lets PuffinApp run for a moment at boot.
- Does `netmgrd` raise a captive-portal/"no internet" state that triggers anything when Amazon endpoints are blocked?
- Deregistering a running stock Echo that is online resets it to factory settings: all of `/data`, so
  `/data/local/hassmic` and the Wi-Fi settings as well (user report, 2026-10-05, Echo Dot 3 deregistered during
  `scripts/artifacts.sh`). Deregister only once Amazon cannot reach it (hassmic running, or no internet).

## 5. OTA

### Confirmed

| Service | Defined | Starts | Role |
|---|---|---|---|
| `otad` | `init.mt8516.rc:431` | automatically (`class main`) | Amazon OTA client; decides, downloads, launches `update_engine` via `ctl.start`, reboots when idle (`idleOTAReboot`, `acePWR_reboot`) |
| `ace_otad` | `system/etc/init/init.ace.otad.rc:14` | automatically (`class core`) | ACE middleware OTA for components/companions |
| `update_engine` | `system/etc/init/on_demand_update_engine.rc:3` | on demand, `disabled` | applies A/B payload |
| `rollback`, `system_rollback` | `init.mt8516.rc:437` | on demand | `update_verifier` slot rollback |
| `GoogleOtaAgent`, `rbfota` | `init.mt8167.rc` | MediaTek leftovers; binaries likely absent | — |

- State and tuning: `persist.otad.target_sw_version`, `persist.otad.update_count`, `/data/ota_package/`,
  `system/etc/ota-update.conf` (`TIME_TO_FORCE_UPDATE=86400`: a pending update is forced after one day).
- `otad` also watches LED events (`com.doppler.OTAUpdate set_animation`) and announces through `uxeventd`.
- `dacd` is not OTA; it is started by `PUFFIN_START` and belongs to the Alexa side.

### Disabling, least invasive first

1. Runtime, no file changes: `stop otad; stop ace_otad; stop update_engine`. Neither service is `oneshot`, so init will
   not restart a stopped service until reboot. Put it in our boot script.
2. Persistent: add `disabled` to both service blocks (`init.mt8516.rc:431`, `system/etc/init/init.ace.otad.rc:14`).
   `update_engine` is already `disabled` and only `otad` starts it.
3. Belt and braces: `chmod 000 /system/bin/update_engine`, and block the update hosts on the router/DNS.
   A successful OTA replaces `/system` and `boot`, which removes root and everything we installed.

### Commands to try

```sh
getprop | grep -iE "otad|rota|update_engine"
ls -la /data/ota_package /cache
stop otad ; stop ace_otad
logcat -d | grep -iE "otad|update_engine" | tail -40
```

### Open questions

- **Cheesecake 8349 static trace:** `otad` contains `getClientConfig` and `com.amazon.softwareupdate.service`; its OTA dependency chain reaches
  `libace_ota_downloader.so` and `libnative_dev_ota.so`, which contains
  `https://softwareupdates.amazon.com/software/inventory/companionBatch`. This is a confirmed companion-inventory endpoint, not the OS-payload host list.
- `libArcusCppClient.so` and `libace_arcus_client_api.so` contain `arcus-uswest.amazon.com` and `authn.arcus-uswest.amazon.com`, as well as remote-configuration query symbols;
  runtime `ACE_CONN_MGR` logs also show `arcus-uswest.amazon.com`. This is the strongest remote-configuration candidate, but direct attribution to `otad` and its request path are unproven.
- Of the user-supplied hosts, `updates.amazon.com` was not found as a separate literal (the string matched only within `softwareupdates.amazon.com`), and no exact rootfs literal was found for
  `amzdigital-a.akamaihd.net` or `a2ds1q2tpdj48u.us-east-1.prod.service.minerva.devices.a2z.com`.
- `d3p8zr0ffa9t17.cloudfront.net/HTTPConnTest.txt` is used by connectivity checks, and the image contains `web.diagnostic.networking.aws.dev` checks;
  the exact `cloudfront.web.us-east-1.prod.diagnostic.networking.aws.dev` hostname was not found. Do not block these connectivity-validation endpoints during an OOBE internet test.
- These findings do not yield a safe, complete router blocklist: the OS-payload host may be supplied dynamically, and blocking Arcus without observing its service-specific requests could disrupt other device features.
- Capture router DNS/firewall logs while `otad` is active to identify dynamic payload hosts, but do not treat a block on
  `softwareupdates.amazon.com` alone as complete OTA protection.
- Does stopping `ace_otad` upset `neo-service-coordinator` or `ace_eventmgr`? **UNVERIFIED**
