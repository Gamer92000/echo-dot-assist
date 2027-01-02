# Echo Dot 3 (donut) → Home Assistant voice satellite

Other models: `devices/` (layout and porting guide in [devices/README.md](devices/README.md)); this plan is the donut's.

Goal: keep Amazon's audio front end (`mixer` + `libasp`: AEC, beamforming, mic calibration, speaker path),
replace the Alexa client (`PuffinApp`) with a small daemon that talks to Home Assistant.

Firmware analysed: `donut_puffin` NS65741 / Fire OS 6574.1. Findings: [docs/FINDINGS.md](docs/FINDINGS.md),
[docs/re-pryon.md](docs/re-pryon.md), [docs/re-platform.md](docs/re-platform.md).

Legend: `[x]` done, `[~]` partly done (note says what is missing), `[ ]` open. **(device)** = needs the physical Echo.
"Done" in phases 0–2 means done on the PC. Device unlocked + rooted 2026-09-21 (kamakiri-donut, boot-root); satellite installed and in daily use since, reachable over Wi-Fi (adb, push updates).

## Phase 0 — Workspace (no device)

- [x] Unpack OTA `payload.bin` (`tools/payload_dump.py`)
- [x] Extract rootfs into `firmware/rootfs/`, partition images into `firmware/images/`
- [x] Map audio stack: services, binaries, libraries, configs
- [x] Cross toolchain: Android NDK r21e in `toolchain/`, API 24, armv7, linker lld
- [x] Run device binaries on the PC: `tools/qrun.sh` (qemu-arm + PID namespace, see FINDINGS)
- [x] Disassembly helper that resolves string references: `tools/annotate_thumb.py`
- [x] Findings document `docs/FINDINGS.md`
- [x] `.gitignore` for proprietary blobs and toolchain

## Phase 1 — Reverse the interfaces (no device)

- [x] `libmixerAPI.so` prototypes: open/get/release/drain/flush/pause/resume/close/getters, record and playback
- [x] `libmixerAPI.so` client registration (`DataTrans` ring + descriptor file in `/data/mixer_streams/`)
- [x] C header `src/include/mixer_api.h`
- [x] `mixer` single-client logic and mic gating. Known: log string proves eviction of the previous `micAsr` client; — on device: `AllowMic` is 1 without PuffinApp, `micRaw` can be captured beside `micAsr`
      mic mute comes from LIPC `com.doppler.buttond/muteState`. `AllowMic` is 1 by default without PuffinApp (Phase 3)
- [x] `mixer` playback stream types: `TTS`, `Earcon` and `Music` streams mix; volume per stream type (`MainVolume` for Music and Earcon,
      `TTSVolume` for TTS). hassmic ducks music itself, so the mixer's own ducking rules were never needed and stay unread
- [x] `libpryon.so` prototypes, structs, call sequence (`docs/re-pryon.md`)
- [x] C header `src/include/pryon_api.h`; result fields and `detectionType` values verified by running the library
- [x] LED ring: `ledctrl` CLI, pattern names, state mapping
- [x] Volume: `audio_manager_set_prop` / LIPC `com.doppler.audiod` properties
- [x] Buttons: input device, key codes, `gpio-privacy` driver
- [x] What depends on `PuffinApp`: nothing restarts or reboots; `ledcontroller` is what starts it
- [x] Firewall: inbound only TCP 16384–32767 → daemon port 16700
- [x] OTA services and how to disable them

## Phase 2 — Build the tools (no device)

- [x] `Makefile` linking against stock libs in `firmware/rootfs/system/lib`
- [x] `mixcap`: `micAsr` → stdout / TCP (builds; cannot run off-device)
- [x] `mixplay`: stdin / TCP → `TTS` stream (builds; cannot run off-device)
- [x] `pryon_test`: stock "Alexa" model over a raw file
- [x] `pryon_test` under `qemu-arm`: **detects "Alexa"** in `testdata/alexa_espeak.raw` (Accept, score 0.937)
- [x] `hassmic` daemon: capture + Pryon wake word + Wyoming server + playback queue + LED states
- [x] Protocol test against reference `wyoming` 1.10.2 library: `tests/fake_ha.py` passes (host build)
- [x] Same test with the ARM build and real Pryon under qemu: `tests/fake_ha.py --qemu` passes
- [x] Host-side PoC script `scripts/poc-host.sh` (reference `wyoming-satellite` on PC, Echo only moves audio)
- [x] Deployment scripts: `scripts/deploy.sh`, `scripts/probe.sh`, `scripts/capture-test.sh`, `scripts/device/alexa-{off,on}.sh`
- [x] Action button = manual trigger; mic-mute latch blocks triggers and drives the LED (`src/hassmic/buttons.c`)
- [x] Volume buttons → `MainVolume` + LED volume step (switch off with `-V` if a stock daemon already does it)
- [x] Barge-in: wake word or button while speaking cuts TTS and opens a new pipeline (tested: 0.10 s on PC)
- [x] Cancel while listening/thinking (user request 2026-10-03, as a VPE's center button): button sends
      `VoiceAssistantRequest start=false` (ESPHome's `voice_assistant.stop`; HA `_abort_pipeline` cancels the pipeline task,
      LLM and pending tool calls), wake word the same plus a new pipeline. Events of the aborted run still on the wire are
      dropped until the new run's RUN_START (`proto_esphome.c` `cancelled`); a streamed reply already being fetched has
      its socket shut down and `media_busy` released by `cancel()` itself (`media_job.aborted`): the fetch can wait on HA
      for seconds and held the slot against the next run's reply (found in review, test fails without it); releasing it
      only when the thread noticed still lost a reply that came at once (release CI, 2026-10-04). Button during listening/thinking wins over music pause.
      PC: `fake_ha_esphome.py`. Device 2026-10-04 (radar, kitchen Echo): button and wake word while thinking work (user)
- [x] Wake earcon: generated blip on the `Earcon` stream (`-E` disables). Since 2026-09-23 Amazon's own sounds from the system image
      (`src/hassmic/sounds.c`: WAV, or MP3 through minimp3, mixed to mono): `ui_wakesound` for the wake word, `ui_wakesound_touch`
      for the action button, `state_volume_adjust_tone` for the volume keys, `state_privacy_mode_on/off` for mute; the blip stays
      the fallback where a file is missing (PC build). Only `ui_endpointing` (end of listening) is left out: the image has it as
      Ogg Vorbis only and there is no decoder for that on board
      User: ~30 % of button sounds silent. Cause: `MixerDrain` returns at once, so the stream was closed milliseconds after it
      was opened; the mixer learns of a stream by inotify on `/data/mixer_streams/` and opens the shared ring a moment later,
      by then unlinked (`Mixer_DataTrans:InitFailed:reason=shmOpenFailed,errno=2`, 4 of 10 opens in a burst). `play_earcon`
      now waits until the mixer starts consuming the ring (`MixerGetNumBytes` falls), then until it is empty, and reopens a
      stream the mixer never picked up. 70 sounds in bursts of ten: every ring opened by the mixer (checked per stream in
      the `ShmService` log, the mixer's own lines get dropped by logd for chattiness), no retry needed. Streams that live
      seconds (TTS, music) never hit this; the mixer also plays out what is queued after a close
- [x] Mic after a hassmic (re)start: the mixer delivers nothing on the new `micAsr` client for ~15 s (`InCapture-GetReadBuff:
      retcode=110` every 1.5 s from 21:46:22 to :36 after the 21:46:17 open), then data flows. Same picture when `mixcap` opened
      right after hassmic was stopped and gave up after 17 s. So each push update means ~20 s without wake word.
      **Cause (2026-09-23):** after `AddNewStream` for a record stream the mixer's `AlgoMetadataDecoder` connects over AIPC to
      `perfmonitord` (`/dev/aipc/182`, CPU usage for its corrupted-frame metric) and only opens the HAL record stream after
      `pollConnect: epoll_wait timeout with timeout_ms: 20000`. `lockdown.sh` stopped `perfmonitord` as a cloud daemon. With
      it running the mic opens 2 ms after the stream is added. `lockdown.sh` leaves it running now (~0.1 % CPU)
- [x] mDNS: `scripts/device/hassmic.service` for the stock `avahi-daemon` (`/data/misc/avahi/services/`)
- [x] `scripts/device/run.sh`: Alexa off, mDNS on, daemon in foreground

## Phase 2b — Never contact Amazon

Order matters: lock egress first, join Wi-Fi second. `netmgrd` runs a captive-portal HTTP check on connect and a
dozen daemons phone home within seconds.

- [x] Survey of what phones home (Amazon host names in `PuffinApp`, `dacd`, `gadgetsd`, `assetmgrd`, `otad`, `logmgr`, ...)
- [x] `scripts/device/lockdown.sh <lan-cidr> [watch]`: LAN-only egress (IPv4 + IPv6), stops cloud daemons. Applied on device with
      `10.0.0.0/8,172.16.0.0/12,192.168.0.0/16` (comma list works); `mixer`, `netmgrd`, `wifisvc` stay up. Tighten to the real subnet after DHCP
- [x] `scripts/device/wifi-join.sh`: join via stock `wpa_supplicant`, refuses to run without lockdown (untested). PC wrapper
      `scripts/wifi-join.sh` pushes git-ignored `secrets/wifi.conf` (line 1 SSID, line 2 passphrase), SSID sent as hex
- [x] **`wifi-join.sh` keeps one profile (issue #213, 2026-11-24).**  On the Dots it added a network on every run and
      saved it before knowing whether it joined; a failed run did `enable_network all` and saved that too.  #213's
      cannoli, joined a few times over USB, had one profile a try, all enabled, and moved between its networks.  Now as
      wifi.sh's switch: nothing saved until COMPLETED, then every network saved before removed (P2P groups,
      disabled=2, left alone) and saved; a failure removes the new one and enables only what was enabled before,
      unsaved, so the file on disk never changed.  A CR at a line's end is dropped (a `wifi.conf` from Windows), and a
      missing line 2 is named as such (#213 got "the password is not one WPA2 takes").  An Echo with duplicates
      already: one more successful run clears them.  `tests/fake_wifi_join.py`'s Dot block (cannoli, the stand-in
      wpa_cli of fake_wifi_tools.py; four of its checks fail on the script before).
- [x] **(device)** Never-registered device, USB/ADB only → `lockdown.sh` → `scripts/wifi-join.sh`: joined IoT SSID (no-internet VLAN),
      192.168.100.147/22, lock tightened to `192.168.100.0/22`, `ping 1.1.1.1` fails, `lockdown.sh ... watch` running.
      Stock INPUT drops ICMP (PC ping fails) but TCP 16700 is reachable from the PC (VLAN if `enp5s0.2`).
      adb works over Wi-Fi too: stock init sets `service.adb.tcp.port 5555` and stock `firewall.sh` opens the port, so
      `adb connect <ip>:5555` from a PC on the Echo's VLAN is the root shell. Verified 2026-09-22. Wrong at the time: "same
      key authentication as over USB". boot-root sets `ro.adb.secure=0` and the idme `fos_flags` say `noadbauth`, so
      there is no authentication at all (issue #1); closed since 2026-09-30, see "adb over Wi-Fi closed" below.
      Wi-Fi Direct group `p2p-p2p0-0` (left by `oobed`) removed with `wpa_cli -i p2p0 p2p_group_remove`; now in `alexa-off.sh`.
      Do not stop the supplicant: the same `wpa_supplicant` process runs `wlan0`
- [x] **(router)** Echo is on the user's no-internet IoT VLAN — covers the boot window before `lockdown.sh` runs
- [~] **(device)** Verify: `tcpdump`/router log over one full reboot shows zero non-LAN packets. No `tcpdump` on the image (`NFLOG`
      target exists if packet-level proof is wanted). 2026-09-22 after 16 h uptime: `hassmic_out` counters 93 packets / 5.6 kB dropped
      IPv4, 0 IPv6 (the Echo has no global IPv6 address), 80k packets to 192.168.0.0/16 passed. logcat names the source: `tokend`
      posting to `api.amazon.com`, plus DHCP hands out 8.8.8.8 as second DNS. Not covered: the boot window before `lockdown.sh`
      (router-side only)
- [x] **(device)** Persistent: rules in `/system/bin/debug_firewall.sh` (stock `firewall.sh` runs it after its own flush) plus init service for `lockdown.sh watch` — solved differently: init service `hassmic_fw` runs `lockdown.sh watch` from `on boot`
- [x] Clock: no NTP once locked down; Home Assistant sets it (below, 2026-10-06).  Over Wyoming or without a link it stayed
      at 1970 after every power cut (a Dot has no battery for it) and every certificate looked "not yet valid" (discussion
      #268): setting `internet_time` (2026-12-02, off by default) asks an NTP server, hassmic's own SNTP client
      (`sntp.c`), not stock's sntpd (one of the cloud services, stopped).  Below.

## Phase 3 — First contact **(device)**

Run in this order. Each step says what it proves.

- [x] `scripts/probe.sh` — libs identical to analysed firmware (2026-09-21) — records stock state; flags if device libs differ from analysed firmware
- [x] Confirm SELinux state: `getenforce` = Enforcing, but adb shell runs in permissive `u:r:su:s0`; children keep that context
- [x] `logcat` while saying "Alexa" on stock — baseline for mixer log lines — obsolete: stock Alexa never ran registered; our own detector is verified instead
- [x] `scripts/deploy.sh`, then `adb shell /data/local/hassmic/alexa-off.sh` — `mixer` stays up
- [x] Wait 10 min: no reboot, no service restarts — device ran for hours across the session without reboots; `wifisvc` link resets found and fixed (Phase 5)
- [x] `scripts/capture-test.sh 10` — 16 kHz mono confirmed by data rate (32 kB/s); `AllowMic` = 1 without PuffinApp.
      **AIPC refuses uid 0** → all mixer clients run through `runas puffin aipc,audio,...` (`src/tools/runas.c`; no `su` on device).
      `MixerGetRate/NumCh/SampleSizeBits` return -1 on record handles. Still open: listen to the WAV
- [x] `mixplay` test tone: audible at `MainVolume` 50 (scale 0–100; 7 was too quiet to notice). `audio_manager_set_prop MainVolume N` works as root.
      Volume buttons are dead once the Alexa stack is stopped → `hassmic` must handle them (do not pass `-V`)
- [x] AEC test (pink noise + tones at `MainVolume` 50, room quiet): residual converges from −41 dB to −65 dB (noise floor) in ~10 s. Good.
      Open: reproducible low-frequency thumps (80–120 Hz, ~100 ms, up to clipping) in `micAsr` at playback start, ~3–4 s in, and
      ~1.5 s after playback ends. A `Silent` keep-alive stream does not change them → not HAL/amp standby. Need to know if the
      thump is audible from the speaker (acoustic) or only in the capture (AEC/reference glitch). Retest with speech-like TTS audio.
      User listened (2026-09-21): **no audible thump** → capture-side only (AEC/reference path or our ring-buffer read). Check `micRaw` next.
      2026-09-22 attempt over Wi-Fi: `micRaw` is 16 kHz mono like `micAsr` and can be read beside hassmic, but the Echo hung on an
      external speaker through the 3.5 mm jack (internal speaker silent, mic peak 330 at volume 80): no thump can show, not decided.
      Also seen: `mixcap` right after killing the `micAsr` client gets no data on either stream (`status=110`, getters -1 on
      `micRaw`); the mixer stops the mic path when its client dies, unlike after a clean start. Retry with the internal speaker.
      **Resolved 2026-09-22** (internal speaker, volume 50, 440 Hz tone + espeak sentence): recorded from inside hassmic
      (`kill -TTIN <pid>` toggles a dump of the post-AEC stream to `state/capture.raw`, the only way to read `micAsr` while it runs)
      with `micRaw` beside it. No burst at playback start, end, or after; the AEC takes the tone below the noise floor (rms 255 raw
      → 9), speech leaves residual peaks of rms ~140 for a second. Five control dumps at rest: flat. The old thumps came from
      `mixcap` captures that had just opened: a freshly opened record stream starts with zeros and one garbage block (seen again
      in `micRaw`, first 100 ms clipping), not from the AEC
- [x] `pryon_test` on device: canned file Accept (type=2) at 1.39 s; live `mixcap | pryon_test` 6/6 spoken "Alexa" accepted, no near-misses
- [ ] `alexa-on.sh` restores Alexa without reboot

## Phase 4 — End-to-end PoC **(device)**

- [x] `scripts/poc-host.sh <ip>` with HA-side wake word: superseded, the local wake word worked end to end before this was
      needed. Script kept for isolating the audio path from the daemon if that ever comes up
- [x] `run.sh` runs detached on device (log `/data/local/hassmic/hassmic.log`), listening on 16700, PC can connect. mDNS not seen from
      the PC. Added in HA by IP `192.168.100.147`, port 16700.
      **2026-09-21: end-to-end works** — "Alexa" → HA pipeline → TTS reply on the Echo, user verdict "works perfectly"
- [x] LED ring states look right: listening / thinking / talking / idle / error / muted / volume — confirmed by the user during the ESPHome tests (listening / thinking / talking / mute / volume / timer)
      Listening ring towards the talker (issue #22, 2026-10-11; Dot 2 reported, worked out on biscuit's binaries and a
      Dot 2 over USB): stock turns it, hassmic did not. Chain: libasp (in `mixer`) sends LIPC `com.doppler.lasp
      beam_index` on its front end's beam event; ledcontroller (subscribed as `com.amazon.puffin.ledcontroller`, no
      PuffinApp needed; also its own int property `com.amazon.ledd BeamDirection`, same handler 0x18ed0) runs
      `EchoAnimationStore::getBeamIndexTask` (libled_resources.so), which sets the turn of every frame of exactly
      `active-start` and `active-end` (names at 0xc8c4/0xc8d1); `LedDevice` (0x1ea18) writes LED i from pixel
      (i + n - turn) mod n. The AnimationThread hands it the animation's own frame only when one animation is active;
      with two or more it composes into a fresh frame (turn 0). `AnimationFrame::onBeamIndex` in ledcontroller itself
      is dead code. hassmic played `ca-active-start`/`ca-active-end` (uxconfig.json's names, same look), which are
      never turned. Measured with BeamDirection on `active-start` alone: 0, 3, 6, 9 put the cyan pair on LEDs 10-11,
      1-2, 4-5, 7-8; with `mics-off_on` beside it, or with `ca-active-start`, nothing moves. BeamDirection read 3
      before any test: libasp does send under hassmic. Now `active-start`/`active-end` (in the map on donut, biscuit,
      radar). The other models by their binaries: libled_resources.so is byte-identical on all three; donut's
      ledcontroller differs from biscuit's only in the build id and the light curve at 0xc6f0; radar's is another build
      with the same chain (LIPC handler -> setter 0x18ce0 -> beam task -> onBeamIndex, LedDevice turn, one-animation
      pass-through); every libasp.so sends `beam_index`. Not yet seen with a real wake word: that Dot 2 was muted. Stock's limits stay: a second animation (a
      ringing timer, DND) leaves the ring unturned.
      An Echo alone (2026-11-26, Dot 3): libasp sends `beam_index` only when it is told where the wake word was
      (`LASP_CMD_SET_WAKEWORD_METADATA`, then a read of `LASP_CMD_REQUEST_ARBITRATION_JSON`), which hassmic did only in
      an arbitration round. Without a peer BeamDirection was -1 after boot, then 1 for good (143 reads over 90 s, three
      wake words from opposite sides, no lasp event). The two commands by hand: a `beam_index` each (5, 3, 3), the
      mixer logging "Selected Beam Number" and "SNR at WW". Now also without a round and in Kiosk mode (`afe_beam`, not waited for:
      `ring_tick` turns the open ring ~150 ms later); the ring then followed the talker. The four microphones
      recorded raw from TDM_Capture (mixer stopped, 4 ch S32 16 kHz) were all alive, within 1.6 dB.
- [x] Buttons: `getevent -l /dev/input/event3` works beside `acebuttond`; volume keys not handled twice — volume, action and mute buttons verified; mute comes from `/dev/input/event1`
- [x] Barge-in acoustically: the detector hears "Alexa" while speech plays on the `TTS` stream (4/4 on the device, also during HA's own
      reply), so neither the mixer nor the AEC is in the way. It was ignored because `barge_in` doubled as "already being cut" and as
      "continue conversation", which HA sets for every reply ending in a question. Fixed (cut is now keyed on `flush_playback`), test
      added that fails on the old core. Installed; user: "perfect now" (log: wake → barge-in → listening during a reply)
- [x] Barge-in with the wake word at Home Assistant (`-w remote`, PR #134, 2026-11-06): nothing listened during a reply, only the
      button cut it. Once the reply's run has ended (`RUN_END`; earlier would cancel it: HA's ESPHome satellite cancels the running
      pipeline on a new start), `wake_listen` opens a run for the wake word stage beside the reply; its `WAKE_WORD_END` cuts the reply
      and the same run goes on as the request (HA keeps the audio after the word), listening at once: STT_START, VAD end and RUN_END
      can all come before the cut's Q_STOP, which `wake_cut` then swallows. `reply_cut` shuts the fetch's socket (a streamed reply's
      next chunk can be 15 s away). A wake-only run that ends is asked for again; one that fails too (its late events dropped as
      cancelled), 3 failures per reply at most. HA checks duplicate wake-ups before WAKE_WORD_END (`accept_wake_word`), so an Echo
      that loses that check never cuts its reply. "Last heard"/"Last reply" now clear at WAKE_END with remote wake (the idle run's
      RUN_START blanked them right after every reply), and a bare "stop" within 10 s of a cut cancels the run (`core_transcript`,
      no "stop" keyword at HA). Verified by the author on a Dot 2 with HA 2026.11; `tests/fake_ha_remote_bargein.py`
- [x] Follow-ups with the wake word at Home Assistant (`-w remote`, PR #128, 2026-11-08): the run after a reply with
      `continue_conversation` (or `start_conversation`, or the button cutting a reply: all through `barge_in`) asked for the wake
      word stage again (flags 3), so HA waited for a wake word and dropped the answer. `core_pipeline_finish` marks it
      `follow_up` while `pipeline_start` runs: flags 1, the lead-in, listening mode and LISTENING, as with a local wake word.
      Such a run has no WAKE_WORD_END, so "Last heard"/"Last reply" clear at its RUN_START (`stt_run` in proto_esphome.c). The
      30 s pipeline timeout now covers remote runs too (one waiting for the wake word stays IDLE, so it is never timed out).
      Verified by the author on a Dot 2; `tests/fake_ha_remote_followup.py` (fails on the old core: flags [3, 3, 3]).
      Seen meanwhile, fixed with PR #195 (2026-11-29): with `-w remote` an ERROR outside a reply (e.g. nothing said) ended the
      run and asked for the next, then its RUN_END found that new run and asked again: two starts, HA cancelled the first.
      proto_esphome.c `error_ended` now drops the one RUN_END after such an ERROR (until the next RUN_START), only where
      the core ended the run (`core_error`/`core_no_speech` return 1; not a complaint taken for a cancelled run's: set
      for those too, the review found an Echo left with its stream open and no run after the button cancelled a request)
- [x] A wait after a failed run with the wake word at Home Assistant (`-w remote`, PR #195 by tkone88, reworked in review,
      2026-11-29): an Echo Dot 2 asked for 5289 runs in 170 s (up to 510 a second, each with the error ring) while the
      openWakeWord app restarted and every run ended at once with `no_wake_word`, until HA's supervisor restarted its core;
      on the PC's build with a stand-in HA, 131229 runs in 7.6 s.  `core_error` (outside a reply), for -w remote's own
      stream (IDLE, `run_source` 0: no wake word, button or follow-up; `core_pipeline_finish` now passes 0 for that
      restart, it said FOLLOW_UP), sets `retry_at`: 1 s doubling to 30 s, 1 s again after a run longer than 30 s, the
      error ring once a series, none in do not disturb.  A request's failure: the ring as always, the next at once (each
      needs a person).  `core_pipeline_finish` starts nothing while `retry_at` waits, `pipeline_start` clears it (a run
      asked for meanwhile: the button, unmute, the link; the review found the Echo deaf for the rest of the wait after
      such a run ended), `volume_led_thread` (200 ms ticks) starts the run when due, unless muted, unlinked or one
      streams.  Muted: main's `mics_off`/`mics_on` (b294fa0's review), which the PR had in its own form.  Runs beside a
      reply keep their bound (3 failures a reply, PR #134).  `tests/fake_ha_remote_retry.py` (the wait at 1 s to 4 s,
      `HASSMIC_REMOTE_RETRY`); not tried on an Echo with a wake word engine taken away
- [~] Bluetooth proxy latency (issue #167, 2026-11-12/13): the Idasen desk stutters through a Dot 2, not through an ESP32
      proxy (the report). HA's `idasen_desk` (idasen-ha 3.0, idasen 0.14) moves by a loop: write the target with response
      (bleak 3 picks with-response when the characteristic has it), sleep 100 ms, GATT read of height and speed; the desk
      stops between refreshes that come late. Its up and down buttons are writes without response. Measured on the Dot 2
      (2026-11-13, the PC's BlueZ as the device, `bluetoothctl advertise peripheral`; descriptor write with response + 100
      ms + read of the device name, 150 rounds a run; builds run by hand with an empty `HASSMIC_STATE`, plaintext API): LE
      Create Connection's 30-50 ms gives 50 ms, each request and answer 100 ms (two events), the loop 300-350 ms, 464-506 ms
      while Wi-Fi is saturated; at 11.25 ms 22-24 ms a request, the loop 146-150 ms, 261-301 ms under load. Wi-Fi PC -> Echo
      (toybox nc, 24 MB, 3-6 runs each): idle link 2.06-2.63 MB/s at 11.25 ms, 1.71-2.31 at 50 ms; with the loop running
      2.15-3.00 against 2.35-2.53: no cost found, but the measurement is weak (one early run at 0.8-1.6 did not repeat; the
      house's Wi-Fi varies 0.68-2.05 without any link). Changed: (1) ESPHome's 8.75-11.25 ms (`MEDIUM_*_CONN_INTERVAL`,
      esphome/components/ble_device_base/ble_client_state.h, dev branch 2026-11-12) asked for by LE Connection Update once
      the MTU exchange is done (`fast`; HASSMIC_IVAL/NOUPD experiment builds, not in git, for the interval sweep), not in LE
      Create Connection: there 14 of 16 tries to the PC failed (it ends the link, 0x13, when its LE Read Remote Features is
      refused 0x1a, btmon; at 30-50 ms 12-14 of 24 failed, old and new build alike, so the PC is a flaky test device). A
      device that asked for its own parameters (L2CAP) gets them (ours not sent when it asked first); one update at a time
      (`upd_wait`, 5 s cap), refusals retried after 1 s (ours 2 tries, its 3), neither during encryption or pairing; never
      on the peripheral link. Linux apparently asks only when the interval is outside its 30-50 ms, so the PC stayed at
      11.25 (the update's Complete came 430 ms after the connect). The interval is logged (`connected to ..., interval`, LE
      Connection Update Complete). (2) Scan paused for GATT (`gatt_busy`: 1 s after each request HA sends, spells of about
      30 s, then 3 s of scanning). ESPHome keeps scanning while connected, in its 30 ms window (`connection_scan_window`,
      esphome/components/esp32_ble_tracker/__init__.py, dev branch 2026-11-13). Measured at 11.25 ms, 3 runs each (a local
      experiment build, not in git: `gatt_busy` returning at once when an env variable was set): loop 146-148 ms (p90
      158-162) with it, 158 ms (p90 180-191) without; under load 270-301 (p90 315-360) against 292-305 (p90 372-439); Wi-Fi
      with the loop running 2.15-2.65 against 2.04-2.55. At 50 ms no difference (300 ms both). `ble_scanning()` says what HA
      was told, so a subscribe during a pause does not hear idle. (3) Each ESPHome message in one `writev` (`write2`;
      TCP_NODELAY was on already, `net_accept`): one segment instead of two, effect not measured.
      `tests/fake_ha_bt_proxy.py`: the connect at 30-50 ms, the update to 8.75-11.25, a device's own wish kept, the pause
      and its end, the scanner state asked for during it. **Open:** not tried with a desk, nor whether the Idasen asks for
      parameters of its own (then it keeps its own interval). Not tested: the 30 s spell and 3 s break; writes without
      response and service discovery starting a pause; refused updates, their retries and a failed LE Connection Update
      Complete; a device's request arriving while ours is in flight or during encryption; no update when the link is already
      at 11.25 ms or less; the `!c->srv` guards; the report after a controller lost during a pause and the 100 ms report
      cap; `write2`'s short writes. Fixed too, older than this: an encryption that never finished (a pairing timed out in
      S_ENC, or a bonded link's Start Encryption never answered) left `enc_pending` set, which held GATT requests (and now
      both updates) until the link ended; 30 s after Start Encryption went out (`enc_t`, SMP_MS) the link is closed now (not
      tested). Left: a key refresh event clears `enc_pending` early (older, harmless here).
- [x] A slim log (issue #363, 2026-12-13): `log_private()` lines without their words unless `log_words` is on (the head
      up to the format's first ": " and a length in characters for each string, the mark kept), and ~250 routine lines (each step of a request,
      rounds, streams, links, LED patterns, plugin chatter) behind seven topics (logread.h `LOGT`, settings `log_<topic>`,
      page only, not exported), off again 24 h after the last was switched on (`state/log_until`: the boot's clock
      within a boot, the wall clock across one, kept on until the clock is set, a day of the new boot at most;
      tests/fake_log_detail.py).  A string argument becomes its length, the format's own words stay (logread.c
      `blanked`: each conversion again with its own argument; the head is the format's, never a value's ": "; "%-s"
      marks hassmic's own words, kept); the plugin broker's and plugin_net.c's lines whole (`log_marked_whole`: private
      only to keep them from plugins, their values hassmic's words, ids, addresses).  Errors, the start, owner-visible
      changes and one line per request (transcript, reply, "nothing said") stay.  Tests run with
      `HASSMIC_LOG_TOPICS=all` (tests/run.py, the shared helpers, the Makefile's unit tests); `make unit-logread`
      checks the switches and the words' placeholder without it.  Not yet: root's own lines (main.sh, wifi.sh) are as
      before; a request's log on a real Echo measured before and after.
- [x] Wake word clips (issue #356, 2026-12-13): a Dot 5 owner training a Polish microWakeWord model wanted the false
      wakes as the engine heard them; Home Assistant's debug recordings start 1 s before the word's end at the earliest
      and are the pipeline's audio after micgain, and one false wake played back through the same model got 0.37
      against its cutoff 0.97 at any gain.  `wakeclip.c`, setting `wake_clips` (Wake word page, off, not exported, no
      entity, listed only with a local engine): each detection (`on_wake`) and Pryon near miss (`on_near_miss`, which now
      carries the end sample: `wake_miss_cb`'s third argument, `r->endSampleIndex`) marks a clip, not while muted; the
      capture thread copies [end - 7 s, end + 0.5 s] out of the ring once the tail is in (`wakeclip_feed` after
      `ring_put`; the ring is 8 s now, was 4), the writer thread writes `state/wakeclips/<id>.wav` (statefile) and the
      `index` ("id wall kind slot outcome word"; wall 0 without a set clock); the outcome (no_speech, rejected,
      answered_elsewhere) onto the clip of the detection it is about within 2 min, found by its end sample: the run's
      (`run_end`, `pipeline_start`'s from, which is that detection's end all the way from `on_wake`), a lost round's
      (`arb_from`).  Until a review of d3e760da it went onto the last detection's clip: a wake word heard again while
      a run listened (`trigger` does nothing then) or while its round ran took the run's outcome, and the first kept
      "detected" (the test now has that case; it failed so on the old code).  The lost round's path is read, not
      tested (two Echos).  The list from memory (no disk under
      the lock the capture thread takes); the page's GETs keep no counter on the flash (`signed_ok(r, !get)`).  The newest 50 (`HASSMIC_WAKECLIP_MAX` for tests), none older than 7 days, nothing with less
      than 32 MB free; files the index does not name removed at start.  `/api/wakeclips` (list, a WAV, delete all;
      signed), page card "Finding false wakes" (play in the browser, save one, save all as a tar with index.json).
      `tests/fake_web_wakeclips.py` (a ramp of prime period as the microphone: every sample of the window checked
      against the word's end the log names).  Pryon's near miss end, measured on the speech corpus under qemu
      (build/corpus-eval's pryon_test results, the firmware's Alexa and the DAVS sets): all 186 near misses carry an
      `endSampleIndex` on the pushed-sample clock, none 0; it comes 1.12 s after the word's end as MFA timed it
      (median; 1.02 to 1.24 s for 80 %, 0.38 to 1.43 s), where accepts end at it (median -0.01 s, 2899 of them).  So a
      near miss's word ends ~1.1 s before the mark, 5.9 s of it ahead of the word in the clip: inside, as wanted.
      Not tested in hassmic itself: the PC's SIGTTOU stands in for Pryon's near miss.  Not done: no Home Assistant entity naming the clip (ESPHome's event carries only
      its type; the owner's decision: matched by time); no near misses from plugins (the owner's decision).  Not tried
      on an Echo: whether a 240 kB write per wake word shows in the capture's timing on a Dot 2 (it is the writer
      thread's, never the capture's).
- [~] Phones called back after a link loss or a restart (issue #324, 2026-12-13): stock pages its last sources; we
      only ever waited for the phone (page scan), and a Redmi 12C or an Android TV box out of range, or any phone
      after the Echo restarted, stayed away until someone picked the Echo on it.  a2dp.c "reconnecting": up to 4
      sources in `state/bt_sources` (0600, "addr cod want av hf": wanted, had AVDTP, had a hands-free SLC), written
      only on a change; `src_gone` by the Disconnection Complete's reason (0x13/0x14/0x15: left, want 0; a link whose
      profiles the device closed first: left too, `src_closed`; else lost: paged after 2 s), `src_failed` backoff 5,
      10, 20, 40 s, then 60 s, 5 min after 10 min, given up after 12 h; a link that ends within 60 s of coming up
      (`SRC_STABLE_MS`: the edge of range, a device dropping our call back) pages on that backoff, not anew (no tight
      loop, no "Connected to" every few seconds); phones (class of device major 0x02) first; a source with neither
      A2DP nor a hands-free connection had is not paged; one page at a time, none while the speaker pages or
      searches (nor they beside ours), pairing is on or a wake word round keeps the radio quiet (`ble_quiet_left`; a
      page out when a round begins is cancelled, Create Connection Cancel, and tried again after it without counting
      as a failure), none during a call (call.c's claim), one per 5 min while music streams either way
      (`a2dp_streaming`); one link kept free for the speaker; the controller's thread woken for the next page
      (`a2dp_wake_in`), not every 500 ms for hours.  A
      paged link: Authentication then Encryption by us (an auth failure 0x06 forgets the key as before), then AVDTP's
      signalling channel and, for a source that had calls and with `bluetooth_calls` on and the place free or a phone
      taking it from a non-phone (`hfp_may_connect`), SDP for the Hands-Free AG's RFCOMM channel (a client of our own,
      continuation followed) and RFCOMM as the initiator (hfp.c `hfp_connect`: C/R flipped, the DLC's direction bit
      0, PN asking credit flow, MSC, then the SLC as before).  A source that configures nothing within 12 s (Android
      does after ~8 s, from memory of Fluoride's BTA_AV_SIGNALLING_TIMEOUT_MS; iOS waits for the sink) is configured
      by us: DISCOVER, GET_CAPABILITIES, SBC intersected with ours (`sbc_pick`), SET_CONFIGURATION, OPEN, the media
      channel.  Collisions on a link we paged (both sides opening AVDTP or RFCOMM): a channel of ours already
      configured wins, else ours is closed (`chan_close`, or `drop` until its answer); a request of ours unanswered
      for 10 s gives its slot back.  hfp.c: a session of ours that fails (DM, no answer, closed) hands the place to a
      phone that waits, as a phone's own end does (`place_over`); a phone taking the place from a box we connected
      closes our L2CAP channel there; a gateway's own DLC while ours is set up is refused.  Setting
      `bluetooth_reconnect` (Music & Bluetooth › Connections, on, exported).  `tests/fake_bt_reconnect.py` (a
      controller that answers pages, a quiet gateway phone, an Android-like box; `HASSMIC_RECONNECT_SCALE` divides
      the times): the order, the backoff while away, auth and encryption, SDP with continuation, RFCOMM as initiator
      to the SLC, our configuring for a quiet source and leaving it to one that configures, lost/left/closed
      profiles, a link that comes and goes, a restart, the setting off at start, a forgotten key, an AVDTP collision,
      a refused DLC.  Not in a test: the setting switched at run time, the gates (streaming, a call, a round and its
      cancel, pairing, the speaker), give-up, PN without credit flow, the place handed to a waiting phone after our
      session.  **Open:** not tried on an Echo with a real phone; what a page costs a stream it runs beside (the
      5 min is a guess); whether a phone refuses or ignores a call back while its own reconnect runs (collisions in
      the air, not only in L2CAP); the box and a phone both wanting the one A2DP stream (the second is refused, as
      before); "Connected to <phone>" spoken at every call back, also after a night's update restart.
- [~] Phones disconnected from here (2026-12-25): Home Assistant's button "Disconnect phones" (`disconnect_phones`, listed
      with "Bluetooth pairing").  a2dp.c `a2dp_leave` -> `src_leave` on the controller's thread: every source `src_left`
      (want 0: not called back, `state/bt_keys` untouched), every link but the speaker's ended with 0x13.  A source whose
      page is out is disconnected when its Connection Complete comes; the page itself is not cancelled.  A profile that
      comes up between the press and the link's end no longer makes the source wanted again (`src_seen`, `dropping`).
      `tests/fake_bt_reconnect.py`: a phone and a box connected, a box being paged, a box's AVDTP answer after the press.
      On an Echo 2 the same disconnect, started by voice in Echo Direct (built on this project), let one phone go within a
      second and it did not come back by itself (2026-12-26).  **Open:** this button itself on an Echo, other phones; a stream or a call running is not in the test.
- [x] Bluetooth proxy: a link's end before its slot (issue #352, 2026-12-13): HA logged "Reconciling stale connection to
      <addr>: not in allocated list []" ~8 s after each SwitchBot Lock Ultra action (a Dot 2).  `free_conn()` gave the
      slot back (`set_slot` -> connections free) before the caller sent connected=0; bleak_esphome takes a free list
      without an address it holds connected as a stale link, untracks the client and runs its disconnect handler
      itself, then the real connected=0 comes.  ESPHome sends `send_device_connection` first, then `set_address(0)`'s
      connections free: `conn_end()` does that on every proxy path (HA's disconnect, the device's, a connect failed or
      refused, dropped while waiting, a close never confirmed, the controller lost).  `tests/fake_ha_bt_proxy.py`
      holds the order for HA's disconnect, the device's (Disconnection Complete 0x08) and a failed connect (LE
      Connection Complete 0x3e); all three failed with the old order.  Not tried with a lock.
- [x] Bluetooth proxy as a feature (issue #152, 2026-11-09): setting `bluetooth_proxy` (Features, on by default, exported).
      Disabling HA's entities left the scanner: HA subscribes to raw advertisements whenever the device info carries
      proxy flags. Off: `proto_esphome.c` `bt_proxy()` leaves fields 11, 15 and 18 out of the device info, refuses
      subscribe, scanner mode, connection slots and GATT requests; switching closes the links (feature), and the last
      client leaving ends the scan and the connections, now through `ble_disconnect_all` (queued behind the requests:
      a connect HA asked for that ble.c's thread had not taken yet came up afterwards and stayed, a slot taken for
      good). ble.c keeps the controller for A2DP, the speaker and Improv. `tests/fake_ha_bt_proxy.py` (fake_improv.py's controller; `HASSMIC_BT_MAC` stands in for idme's
      `bt_mac_addr` in ble.c). **Open:** not tried on an Echo with a real Home Assistant (whether HA drops the scanner at once).
- [~] "Stop" forwarded to a ringing Echo (issue #161, 2026-11-10): `ringstop.c`. A ringing Echo claims with prio 2
      and every Echo that heard "<wake word>, stop" runs the keyword (`stop_word`, round lost or not), so what failed
      was only a ringing Echo that never detected the wake word (too far, or its ring over it): no claim, the other
      Echo won alone and had nothing to stop. Setting `timer_stop_from_others` (Voice, page only, exported, off) on
      the ringing Echo: while `alarm_on` (`alarm_set` -> `ringstop_ringing`) it broadcasts `T_MSG` `{0x41, 1}` (three
      copies 0/100/300 ms, then every 2 s) and `{0x41, 0}` when it stops or the setting goes off; every Echo keeps the
      members that ring, `HOLD_MS` 6.5 s past each "on". `stop_word` with nothing of its own to end (no ring, call,
      SPEAKING/THINKING run, nor a LISTENING one its wake word cut) and a member ringing: `ringstop_forward` queues
      `{0x42, id32}` (three copies, one id; receivers take each sender's id once), the "stop" counts as ended (music
      not paused, the wake word's LISTENING run dropped, `trigger` starts none in the round). Not via `wake_cut_ms`:
      that made a "stop" transcript within 10 s look like one of a cut here and skip the forward (found by the test).
      One rule for keyword and transcript (`stop_is_here`): a ring here, SPEAKING, THINKING (keyword only: at the
      transcript the run itself is THINKING), or a cut by the last wake word (`wake_cut_ms >= heard_ms`). Not "a cut
      within 10 s": a ring here cut and stopped kept a "stop" for another Echo's ring 7 s later from going out (found
      by the test's control). `core_transcript` forwards before `music_stop`; `cut` (10 s) only when not forwarded.
      `ringstop_forward` sends nothing and returns 0 without its thread, outside our mode or without members (arb's
      lock under `core_lock`, as proto_esphome.c's `arb_peers()`), so the "stop" stays this Echo's.
      **Open (accepted):** on the ringing Echo, a stop that arrives before its own detection of the same wake word is
      processed finds `heard_ms` newer than `stop_ms`, and that run starts with "stop" in its audio; the "stop" is said
      after the word and travels the network, so it would need the capture thread late by that much. `timer_stop_any` is not
      forwarded. Whole house: the ringing Echo took no part in the round, so nothing tells how near it is (the rivals'
      table only knows members that claim). The setting is the ringer's so that off (default) changes nothing on any
      Echo. Kinds 0x41/0x42 beside the duck's 0x40: #165's builds take only 0x40, older ones drop a T_MSG to all.
      Kiosk mode: no messages; its claims carry no priority either (Kiosk Satellite's protocol, not ours).
      The receiver carries a stop out on ringstop's thread (`core_alarm_stop_elsewhere`; not on arb's, whose socket
      would wait for `core_lock`) and drops a run its own wake word opened over the ring (it heard the word, not the
      "stop"), as `stop_word` does. Taken only in our mode; no forward without the sender's thread. A remote ring wins
      over local music, one stop ends every ring that allows it, and a false "stop" keyword (2 in 354 requests on one
      Echo) now ends a ring elsewhere where it only paused music before: accepted for an opt-in setting.
      `tests/fake_ha_arbitration_ringstop.py`. **Open:** not tried on two Echos; redeye86's case (biscuit + athena)
      not confirmed to be the "never detected" one (logs of both Echos of one failed stop would say).
- [~] Ducking on the other Echos that heard it (issue #165, 2026-11-10): `duck.c`. An Echo whose round runs ducks
      from the wake word (`duck_round` in `wake_heard`'s score wait and `claim`, until the decision + `LOST_WAIT_MS`
      1.5 s; `duck_won` clears it on the winner, whose state ducks from there). The winner, for a run a round it won
      started (`WON_MS` 3 s; a button run or an announcement tells nobody), broadcasts a 2-byte `T_MSG` (`0x40`,
      on/off) to every member (`arb_tell(NULL)`: `to` = ff x 8; older builds drop it; `hooks->message`'s `all` keeps
      it from Drop In, whose invite to all would ring every Echo) on each change, three copies (0/100/300 ms), "on"
      again every 2 s; only with members and in our mode. A follow-up or barge-in restarts from the IDLE that ends the
      run (`core_pipeline_finish`; the next run is LISTENING in the same call, but the sender's thread woke between
      the two and said "off", "on"): `duck_follow` bridges 5 s at most. HA's media is no run (`speak_media`: at the
      request when nothing plays, else at the stream's start in `tts_kind`). A loser takes "on" within `ACCEPT_MS` 5 s
      of its round from members that claimed in it (`arb_round_claimed`: `round_.cl`, kept until the next round),
      up to 4 at once (two may both answer), each held `HOLD_MS` 6.5 s past its last "on", ended by its "off" (the own
      round's duck, `round_until`, stays). The round stands in for "same room": HA has areas, but an automation would
      act after the window plus its link, move the real volume (MA, ring, a change meanwhile lost) and need per-pair
      setup. Setting `duck_for_others` (on) gates the receiving side and the round's own duck. `duck_active()` replaces
      `core_state() != IDLE` in sendspin.c and a2dp.c. `tests/fake_ha_arbitration_duck.py` (each fix checked by
      undoing it). **Open:** not tried on two Echos with real music.
- [x] The page's eight connections (web.c `conns`, 2026-12-26): each `recv` had 10 s and the request as a whole no limit, so
      eight silent connections kept every browser out, and one that sent a byte now and then stayed for good.  Now 10 s
      for the head, 10 s and its size at 4 kB/s for the body, and with all places taken the connection whose time is up
      first goes for the newcomer.  `tests/fake_web_conns.py`: silent, dripping, opened ahead, a slow phone and upload.
      Open: a client that asks and reads its answer slowly still holds its place (10 s for each `send`).
- [x] A note per Echo and the other Echos from its name (issue #153, 2026-11-11): the name is fixed (model + MAC end), so
      Echos of one model differ by six hex digits. `web.c`: `state/note` (one line, control characters as spaces,
      trimmed, 80 bytes cut before a split character; empty removes the file), `note` in `/api/hello` (unsigned like
      the name: the login page shows it, where it says which Echo's button to press) and so in the state's `device`,
      signed `POST /api/note`; not exported (it is this Echo's), gone with a reset. HA's own name or area would be
      better, but ESPHome sends neither to the device and it does not know its entity ids. Page: the line under the
      name and a "Note" row on System edit it; the tab's title, the Echos page and the overview show it; the name is a
      menu of the other Echos (the Echos page's `others`, read again on opening when a round is over 30 s old)
      linking to the same `#/page` on each. `tests/fake_web.py`; the layout in Chromium (desktop, phone, login).
      The same note now labels peers in "Log in through…", arbitration and pairing warnings, and Drop In (including
      the Show's caller label). The peer's `/api/hello` supplies the label: use the note, then the fixed name, then the
      node identifier if neither is available. The label is display-only; Home Assistant and Drop In still use the
      same names and identifiers, with no `/api/name` endpoint.
      **Use the note as the Bluetooth name** (Music & Bluetooth) is off by default because anyone in range can read
      the advertised name. It is saved on this Echo and not exported. When enabled, the controller's local name,
      inquiry response and Improv scan response use the note. Edits apply without restarting; turning it off or
      clearing the note restores the fixed name. `tests/unit/web_peer_labels_test.js`; `tests/fake_improv.py` (simulated
      controller, including UTF-8 shortening in the scan response).
- [x] `/api/hello` says less (web.c `hello_for`, 2026-12-26): it answers anybody, web pages too, and told the version and
      the Echos of the network.  Who needs what before a login: the login page all but the version; the Echos page of
      another Echo key, name, node, `start`, the note and, looking for an Echo at a new address, the members; the Show
      note and name; `setup.sh` only an answer; Home Assistant nothing.  So the version comes with the state, and a page
      that is not at a private address or a `.local` name gets name, node, key, `start` and port.  `tests/fake_web.py`.
      The page's own files (`respond_file`) go without CORS and with `Cross-Origin-Resource-Policy: same-origin`: public
      in the repository, they told a web page the build.  Left open: DNS rebinding (no Origin; docs/SECURITY.md).
      Open: a page behind a proxy is such a page too: no notes of Echos it is not logged in to, and no way to find an
      Echo at the address its router newly gave it (a fixed one the page knows, and asks there).
- [x] A login only from the Echos' own pages (web.c `login_from`, 2026-12-28, GHSA-cwx7-fxfw-cr5f): `POST /api/login` was
      taken from any web site's page.  Now 403 `why` "origin" ahead of `login_ask` (nothing armed, no contest), unless
      there is no Origin, it is a private address or a home's name (`home_name`), `Sec-Fetch-Site` is same-origin, or Origin's host
      is Host's (the port too where it is ours).  A proxy over plain HTTP must hand on Host; a page under a public name cannot log in to other
      Echos.  Left open: DNS rebinding.  `/api/vouch/nonce` and `/login` stay open to any page (a page under a public name
      gets into the members by them), so they keep nothing for strangers: the nonce carries its time and a MAC
      (`nonce_make`; eight places were pushed out by anyone), refusals are logged once a minute without their words.
      `tests/fake_web.py`, `tests/fake_ha_arbitration_rounds.py`.
- [~] Ducking depth and multi press (2026-11-08): `DUCK` (a sixth, -15.6 dB) was fixed; the setting `music_duck` (0..60 dB, default 16,
      about the old 15.6) is the target of `music_duck()`'s glide in sendspin.c and a2dp.c, read through `settings_duck_gain()` (any thread).
      Reason: over a loud audiobook 15.6 dB left too little voice for STT. Setting `multi_press` (off): the action button pressed
      twice = next, three times = previous (`sendspin_skip` for the Sendspin controller commands, only while the group plays;
      `a2dp_skip`: AVRCP pass-through 0x4B/0x4C), else a single press; a press waits `MULTI_MS` 450 ms in `buttons.c`; the HA "Button"
      event hears what acts as a single press, never a skip. `tests/unit/buttons_test.c`. **Open:** ducking depth that is enough not measured; skip not
      tried against a phone over Bluetooth; a Dot 2 ran the build (settings listed) but presses were not tried yet.
- [ ] Wake-word accuracy at distance and with music playing: ten tries from across the room, count `wake:` lines in `boot.log`,
      once in silence, once with Music Assistant playing (threshold hints are in place, see "Stop" below)
- [~] Wake word "Echo": firmware ships only `ALEXA` (+`STOP`) in `words.shrunk.txt`. Stock gets other keywords from DAVS (cloud) into
      `/data/.../speech/wakeword_models/davs/resources/`. Options: pull an ECHO model set from another source, or non-Pryon engine
      (microWakeWord on device / openWakeWord on HA via `-w remote`)
      - [x] DAVS route, done 2026-09-21: `MODE=stock-online` in `hassmic.conf` (`main.sh` + `lockdown.sh ota-only watch`) = stock
            Alexa with internet, hassmic off, only the updaters cut off (`otad` + `ace_otad` share uid `ace_otad` → owner-match DROP;
            `update_engine` kept stopped). Verified on the device through registration and OOBE: nothing downloaded, slot and
            build unchanged. The app sits on "updating" for a while (day-0 OTA check that never answers); harmless
      - [x] Real request seen with `src/tools/curlspy.c` (LD_PRELOAD in `assetmgrd`, `scripts/device/davs-spy.sh`):
            `GET https://api.amazonalexa.com/v2/deviceArtifacts/?artifactFilter=<quoted base64 JSON>` + `Authorization: Bearer`;
            answer = JSON with a signed CloudFront `downloadUrl` (expires in minutes). The `/v3/segments/` strings in
            `libacsdkDavsClient.so` are not what this build uses (404). `tools/davs-fetch.py <map.db> <key> [locale]` does the same
            from the PC: fetched echo/computer/alexa/amazon/ziggy de-DE and echo/computer en-US into `device-logs/models/`
      - [x] `echo-de-DE` (1.4 MB, `ECHO` + `STOP`) with stock `libpryon.so` under qemu: 2/2 espeak "Echo" accepted (type=2).
            Installed in `/data/local/hassmic/models/echo-de`, `ARGS="-m …/pryon.manifest"`; hassmic starts with it
      - [x] **(device)** spoken "Echo" live through hassmic with `echo-de-DE`: in daily use since 2026-09-21 ("echo stop works")
      - [ ] **(device)** `echo-en-US` (5 MB, NTT fusion) live. Loads under qemu after all (2026-09-22,
            the earlier "insufficient permissions" on `ntt.cfg.json` did not come back) but gives only a type=0 near miss on espeak
            "Echo" where `echo-de-DE` accepts; the NTT fusion models want a real voice, test on the device
      - [x] Models across Echos (2026-09-28): the DAVS sets are account-independent files, so one fetch serves every Echo.
            Under qemu the NTT fusion sets (`alexa-de-DE`, `echo-en-US`, `computer-en-US`) fail on every model with
            "insufficient permissions" on `ntt.cfg.json`, but load on the real donut (`pryon_test` on 192.168.100.147:
            both load, `alexa-de-DE` scores espeak "Alexa" type=0): a qemu artefact, so compatibility is checked on the
            Echo. The plain sets (`echo/computer/amazon/ziggy-de-DE`) load under qemu with donut's, biscuit's and radar's
            engines, `echo-de-DE` detects espeak "Echo" (type=2) on all three. radar's engine lists `wakeword_ecids` up
            to 35 (donut, biscuit: 37) and throws on the NTT sets under qemu: `davs-fetch.py --ecids` asks with the
            Echo's own list, which `scripts/wakeword.sh` reads from `pryon_test`'s attributes line
      - [x] One keyword per pick (2026-10-08, GitHub issue 14): DAVS's en-US computer/amazon/ziggy is one multi-keyword
            set (`words.shrunk.txt` AMAZON COMPUTER HEY_DISNEY STOP ZIGGY; `op.cfg.json` lets each wake from sleep, no
            switch in the set), so with "Computer" picked "Amazon" and "Ziggy" woke the Echo too (reproduced on biscuit;
            espeak-free, a real voice). `main.c` `wake_open_word`: the keyword is the set id up to the language, applied
            only if a `words.shrunk.txt` of the set (top or one folder down) lists it; `on_wake` drops others but STOP.
            Also HA's ESPHome select keys options by name: of `computer-de-DE` and `computer-en-US` ("Computer" both) it
            showed one and picked the later; a name two sets share now carries the id's region.
      - [x] DAVS token without stock Alexa, for downloads from the settings page (2026-10-06, `docs/re-davs-login.md`,
            probe `tools/davs-login.py`): the Echo's own code pair login gets as far as the code entry on amazon.de/code,
            then `/auth/register` answers `InvalidDevice` (the missing piece is the device attestation token).
            **Built since** (2026-10-06, same day): `dha.c` builds that token exactly as MAP does (biscuit and radar,
            verified against libace_map.so instruction by instruction; the key's TEE session needs group `drmrpc`, now
            in every model's `DAEMON_GROUPS`) and
            `davs.c` does the whole login from the page (code shown with the link, register polled with the token,
            tokens in `state/davs` 0600 never sent to the page, refresh, deregister with a fresh token, the registration
            kept on its own Amazon when a login on another one fails or is cancelled), asks DAVS with this engine's own
            ecids (`wake_attributes`), downloads the tar.gz (streamed to disk, capped as artifacts.c, free space checked
            as it arrives), unpacks it (PAX headers and directory entries skipped, unpacked size and free space checked;
            two levels of folders kept), and stages it through artifacts.c's checks incl. pryon_test and root's installer.
            artifacts.c, the page's Echo-to-Echo copies and `artifact-install.sh` keep two levels of folders too (files
            named `sub/file`, `sub/sub/file`, 127 characters, 128 files; links and deeper folders refused, root still
            reads as the daemon's user). Two levels and 128 files since 2026-10-08 (GitHub issue 14): every en-US set
            (alexa, echo, computer, amazon, ziggy) and alexa-de-DE carry `nttfusionconfig/ntt_conv/` etc. and 67-69
            files; with one level and 64 the page refused each ("a file this Echo cannot keep"). The PC path
            (`davs-fetch.py`, adb push) never had a limit. Page card
            "Download from Amazon" (Echos section) in three steps: the Amazon site (every one with Alexa, by region,
            guessed from the browser language), the code (countdown, cancel), the picker (wake words of a language,
            whisper, sound detection; what is installed, each download's progress and outcome, kept over the reload
            after installing). Tests: `tests/unit/dha_jwt_test.c` (byte for byte), `tests/fake_web_davs.py` (53 checks
            against a fake Amazon: token shape, session header, ecids, region, whisper's own request, every file of each
            set installed byte for byte, folders, a deeper one refused, other sites, cancel, a revoked token at logout,
            an Echo that cannot attest, the Dot 3's drvV3 login and download), `tests/fake_web_artifacts.py` (a whisper set with its folder copied Echo to
            Echo, a set two folders deep with 69 files copied and installed; root refusing a link in a folder and three levels); the card checked in headless Chromium.
            **Against the real Amazon (2026-10-06, biscuit, amazon.de): works.** Register answers `401 Unauthorized`
            until the code is entered, then the tokens; no device secret needed (none sent); Amazon names the device
            after the account whatever `device_name` says; the Echo's clock was a day behind and the token's `dat`
            passed; deregister answered 200. Downloaded and installed: computer, amazon, ziggy (de-DE) and the sound
            detection model. alexa-de-DE (`BDPGeneratedFiles/`) and whisper (`whisper_components/`) were refused for
            their folders, hence the folder support. Found on the way: `untar` never skipped a file's padding, so every
            set arrived as its first file only (the fake's pryon_test passed it; the real one would have refused).
            Not done: the folder sets from the real Amazon, sites other than .de, the Alexa app login route
            **donut's drvV3 attestation reversed and built (2026-10-09):** the Dot 3 proves itself with the dhav2
            certificate its EC key in the TEE had Amazon sign (`/persist/dha_certificate.pem`, HAL field 0x203):
            `dha.c jwt_v3` builds the header `{"typ":"drvV3","alg":"ES256","x5c":["<the PEM's body, CR and LF
            dropped>"]}` and a payload with a cpuid literal of donut's MAP (`dfae219fe47947c7`) and no "cust" part,
            signed like drvV1 but over the DER ECDSA the HAL answers, split into 32-byte R and S (the JWS raw form;
            the token carries the certificate, ~1.9 kB). The HAL's public key tells the shapes apart by its algorithm
            OID: rsaEncryption on biscuit and radar (read off biscuit's HAL 2026-10-09), id-ecPublicKey on P-256 on
            donut; any other key is refused by name rather than tried as drvV3 — biscuit's and radar's HALs hold a
            dhav2 certificate file too (same NS65741 family), unused by their MAPs, so the certificate alone cannot
            tell them apart. The TEE (`/dev/trustzone`, 0660 system:drmrpc = gid 1026 on the device) and the
            certificate file (`/persist/dha_certificate.pem`, 0660 keystore:keystore = 1017) need two more groups →
            `drmrpc,keystore` in donut's `DAEMON_GROUPS`, as puffinmrmd's list has them (without keystore the HAL
            answers field 0x203 with -1, measured). Checked on a real Dot 3 with `dha_test` as puffin plus those
            groups: the EC SPKI, the CRLF PEM at 0x203 (682 bytes, cut at the END marker), a 71-byte DER signature.
            Tests as drvV1's (both shapes byte for byte) plus a third Echo in `tests/fake_web_davs.py`
            that logs in and downloads with the drvV3 token. **Against the real Amazon (2026-10-09, amazon.de): it
            works** — register 401 until the code, then the tokens and the account's name ("Julians Echo Dot");
            alexa/echo/computer/amazon it-IT arrived whole (the two-level folder sets on real data) and root
            installed them, ziggy it-IT answered 404 (none for that language), the registration survived the
            restart of the install.
      - [x] Settings page as pages (2026-10-30): one column 780 px wide and 9900 px long at 1440 x 900 became a menu
            and eleven pages (`PAGES`, `LAYOUT` in `web/app.js`), all built at once and hidden (the polls keep them
            current; a copy or a sign-in goes on behind another page), routed by `#/<page>[/<setting or id>]` (`route`,
            `reveal`); `#vouch=` stays. `flow` places cards in as many columns as fit, each under the shortest, fewer columns
            if that leaves more than 5 % less empty, never moving a card that grows. A card is one list of rows, every row
            name, one line (`SUB`), control: a switch beside the words, a slider or choice under them or, from a card of
            720 px, in a column of 340 px; the long words behind an ⓘ (`moreOf`). Tried and dropped: rows side by side
            inside wide cards, which raised the share of the page under cards and made it unreadable (the eye zig-zags
            and every control is somewhere else; seen on the Dot 2 at 1800 px). That share is no measure of a page; the
            audit in Chromium (each page at 360 to 2560 px, with a Dot 2's settings laid over the PC build's, all
            open too) now checks what does matter: nothing past its box, one column of rows per card, every switch of
            a card on one edge. Tried with 15 Echos (15 `build/hassmic-host`, three setups, a few of their own):
            all columns in 0.9 s, a table drawn in under 10 ms, 89 requests a round; at 168 px a column 2760 px of table
            in a 1470 px box, so past six columns they narrow (126 px, no addresses: 2070 px) and grouping starts on
            (5 columns, no sideways scroll). The Echos are asked only while a page shows them (`othersShown`):
            six requests each every 30 s, a design library of up to 4 MB among them, and this Echo's own every 15 s. `NPEER` holds 16 others.
            Models: Download and Models on file down the side, the Copy table beside them (a
            list of 15 models in the card left a hole above Copy; it is in a dialog now, for a moment's choosing). Search
            over the settings' labels and words (`searchHits`, `FINDABLE`). `start` waits for DOMContentLoaded: ring.js
            and matrix.js could arrive after the first answers.
            Compare & copy: `web/matrix.js` (`hmmatrix`, no DOM, `tests/unit/web_matrix_test.py` under node) keeps a plan,
            row -> { from: an Echo, skip }, never by column, since columns merge and split with the values
            (`groups`: an Echo joins a group only if it agrees with all of it, an absent row being no difference, so
            a group never has two values in one cell). `changes()` is all Apply reads, a plan outliving refreshes
            simply stops being a change. Copy any way round needed each Echo's `/api/state` too (`d.state`: the words
            of settings this model has not got), and `ringCopy` from any Echo's snapshot. Driven by hand in headless
            Chromium against four `build/hassmic-host` (no browser in CI): pick, turn around, skip, lock, a whole column,
            grouped, both ways on real daemons, a design between two others, login from the table, scroll and filter
            kept over refreshes, 390 px with no sideways scroll on any page, light and dark.
      - [x] Models on file (2026-10-26, forum #172: Echos that downloaded once and later could not sign in any
            more): the page's card "Models on file" (Wake word section, also on an Echo alone) saves the ticked models
            into one tar and puts them back from one, all through the artifacts API as Copy models does (`sendArt`,
            the file in place of the other Echo; no C change). `hassmic-models.json` first (id, digest, files of
            each), then `<id with : as />/<file>`. The digest travels in the file: `crypto.js`'s BLAKE2b on BigInt is
            far too slow for 24 MB, and the Echo checks it at commit anyway. `web/tar.js` writes ustar (prefix split
            for paths past 100 bytes) and reads ustar, GNU long names and pax paths from File slices (never all in
            memory), "./" paths and a folder around it all too (a file unpacked and packed again); sizes octal digits
            only (review: a header that adds up with a negative size had the reader loop forever), long records capped;
            the manifest's ids, kinds and names held to artifacts.c's rules before anything is sent. Found on the way:
            the page's first signed calls go out together and the Echo took a browser's counters only rising
            (`signed_ok`), so one of them often came back refused, and its card said "cannot" until the next round
            (30 s; on every fresh login here). Now each counter is taken once, above a floor and not among the last
            64 taken (`ctr_fresh`/`ctr_take`; the floor = the highest on disk after a start, raised to each counter
            that leaves the window); `fake_web.py` sends two crossed, replays both, holds one back past 60 and 65;
            four fresh page loads in Chromium got every list at once. `tests/unit/web_tar_test.py` holds tar.js
            against Python's tarfile both ways, plus those lying headers. Tried in Chromium
            against two host Echos: saved 4 models (78 entries, GNU tar lists it, contents and digests match the
            folders), loaded into the other (3 installed by root's installer, the broken set refused by pryon_test,
            the page back after the restart, a second load shows them as there), a text file, a cut file and a tar
            without the manifest refused by name; GNU tar repacks (a folder around it, "./" paths) installed byte for byte.
      - The spied `assetmgrd` must run in its own SELinux domain (`runcon u:r:assetmgrd:s0`, shim labelled `system_file`, log in
        `/data/davs`): from the `su` domain its AIPC service is unreachable and the Alexa app shows the device as unavailable
- [x] Assistant replies ignored the volume: the mixer keeps one volume per stream type, the `TTS` stream follows `TTSVolume`, and
      only `MainVolume` was ever set. `core_set_volume()` now sets both, and `TTSVolume` is synced once at start. Pushed
      2026-09-22, user: works. Untouched: `AlarmVolume`, `NotificationVolume`, `SystemVolume`.
      Then found `MainVolume` 80 / `TTSVolume` 50 on the device (moved from outside): hassmic now polls both every 2 s, adopts an
      outside `MainVolume` change (reported to HA and MA) and pulls `TTSVolume` back in line. Verified 2026-09-22 over adb
- [x] "Stop": Amazon's models report `STOP` only in the `awake` state of `op.cfg.json` (175 frames after the wake word; same in
      the firmware's ALEXA model and the DAVS sets), so it is "<wake word>, stop". hassmic treated every keyword as the wake
      word and reset the engine (= back to `sleep`) when a reply was cut: "stop" was lost, or opened a prompt after an alarm.
      Now: `STOP` never starts a pipeline; it silences an alarm, cuts a reply without listening again, or drops the pipeline
      the wake word opened up to 4 s before (HA's "nothing heard" for it stays quiet); no engine reset for 3 s after the wake
      word (Pryon has no reset at all since 2026-11-23, issue #218). 4 cases in `tests/fake_ha_esphome.py` (SIGHUP =
      "stop"). Pushed 2026-09-22, user: "echo stop works".
      Open: bare "stop" with a changed `op.cfg.json` (loads; synthetic test inconclusive, not tried with a voice); the models
      lower the wake word threshold through client properties `AlarmState` / `AudioPlayerState` / `audio_playback`: set since
      2026-09-22 (`PryonDecoder_PushClientEvents`, reversed in `docs/re-pryon.md`; verified under qemu: ECHO threshold 0.751 → 0.452
      with `AlarmState`; `pryon_test -p name=value`). hassmic: alarm ringing, Sendspin stream, reply playing. Pushed 2026-09-22, user: works nicely
      The `pryon WARN ... Invalid bitmask frame indices` line in `boot.log` is one per wake word in every version since 0.0.2: harmless
- [x] The decoder started again when the engine ends it (PR #243, 2026-11-26, Dot 3). After twelve detection events in
      about a minute libpryon logs "Defensively restarting Pryon decoder due to too many detection events in a short
      period of time. Accept count: 12" and ends the decoder; every push after fails ("Decoder thread hassmic-dec has
      terminated in PryonDecoder_PushAudioEventSamples", 2729 of them in 1.5 minutes). The restart is the client's:
      stock's libWakeWordManager.so "Restarting ape due to engine failure". hassmic ignored the push's status and stayed
      deaf to its wake word until it was restarted, connected to Home Assistant all the while. Now `restart_decoder`
      (wake_pryon.c): the decoder made again on the loaded model set, its client properties pushed again; a new one
      that fails is tried once a second, nothing pushed meanwhile. Measured: the guard at 13:52:30.773, "wake: the
      engine ended its decoder, started again" at .857, the next wake word heard at 13:52:34.5, none refused after.
      Under qemu with donut's libpryon (an "Alexa" every 2.6 s, 110 s): accepts and near misses count alike, the guard
      at 8 + 4 ("Accept count: 8, NearMiss count: 4"), every ~32 s; five restarts, each on the one push the guard
      refused (no "Decoder thread ... has terminated" line), accepts after each. Not seen: a new decoder that fails
      (then tried once a second, said once; whether a failed one keeps its name taken is not known).
      The guard's text is in every model's libpryon. The sound detection's decoder (sound_pryon.c, a spotter decoder
      too) is started again the same way; never seen to end there.
- [~] A wake word begun while a reply ends was lost (issue #218, 2026-11-23). `core_pipeline_finish()` resets the
      engines (`wake_reset()`) unless the wake word came in the last 3 s; on Pryon that was `PryonDecoder_SessionEnd`,
      which drops the audio heard so far, while the capture thread feeds the engine through the reply. Echo Dot 2, log
      of 16 days: 326 wake words while idle, none within 0.8 s of a run's end (a whole "Alexa" had to fit after it), 1
      at 0.81 s, 16 at 1–2 s. Pryon has no reset any more (`wake_pryon.c`), so no path through `core_pipeline_finish()`
      (replies, errors, cancels, a lost link, privacy) ends its session; stock ends one only on a gap in the audio
      (`docs/re-pryon.md`). That the session end drops the audio is not from the disassembly but from that Dot 2, with a
      first version (no `wake_reset()` in `core_pipeline_finish()` at all: the same for Pryon): 4 requests, one 0.22 s
      after the reply (its wake word began ~0.4 s before the reply ended), no false wake; no `STOP` outside the awake
      state without the session end (one came, 0.6 s after the wake word, while listening). This version runs there
      since 2026-11-23, not measured yet. No PC test: the PC build has no Pryon (`wake_none.c`). microWakeWord keeps its
      reset (the window emptied, ~1 s without detections): the same second after a run, not measured, left alone.
      Open: a day's log for false wakes on a reply's tail (`audio_playback` lowers the threshold while it plays); other
      models (radar's older engine); a session through many replies (before, most runs ended one); a reset where the
      capture loses audio (`cap_read`).
- [x] Latency wake → STT start; TTS playback glitch-free — replies start before TTS_START with streaming TTS; user verdict fine
- [x] Nothing lost between the wake word's end and the stream (2026-10-12). Pryon accepts 116-128 ms after the keyword's
      end (`endSampleIndex` against samples fed at the callback: 6 accepts 116-128 ms, 11 type-2 results 116-144 ms, from
      `device-logs`), on its own thread; the stream started with the capture thread's next 50 ms block, so 120-180 ms
      after the word were cut (a command spoken straight on lost its first sound). With arbitration the ring replayed from the capture thread's
      sample at the claim, the same gap. Now every pipeline a wake word starts (`pipeline_start(from)`, barge-in through
      `barge_from`) sends the ring from the keyword's end up to the live block (`replay_from`, capture thread), arbitration
      included. microWakeWord reports its detection point as the end: no change there. Home Assistant side checked
      (2026.10.1, aioesphomeapi 46.6): the request's `handle_start` and every `handle_audio` run as eager tasks in message
      order; the queue is cleared at the start and filled from then on, so audio right behind the request is kept. Host
      tests: the SIGUSR1 wake word ends 128 ms back now; fake_ha_esphome checks 4096 bytes from the ring ahead of the first
      live block, fake_ha_arbitration the window's (12096 bytes). On the Dot 2 (biscuit) the same day: user "way better".
- [ ] The word's tail left out of that replay (forum, 2026-10-19). With the ring, a child's drawn-out "Alexa" plus
      a pause came out of STT as "Ja." and HA's VAD ended the run in the pause; the build before ad224f5 (stream from
      120-180 ms after the end) did not do it for that user. First try (a4fe0bd) `word_tail_end`: 10 ms frames from
      Pryon's end, skipped up to the first 12 dB under `keyword_db`, or the deepest dip before a 3 dB rise, at most
      200 ms and never past the live block.
      Issue #72 (2026-10-27, Dot 2 in a kitchen, Scribe v2; HA debug recordings = what STT got, 50 ms frames): the tail
      still came through ("The …", "Anna, …", "Faint …"; "next track" no longer matched). 07:28, keyword -40.3 dBFS:
      the recording opens with -40 -34 -36 -38 then decays to -54 over 150 ms (gain of +14.3 dB taken out), the command
      at 0.9 s: the last vowel sounds 200 ms past Pryon's end, louder than the keyword's rms, and the 3 dB rise came at
      once (nothing left out). 07:39: 60 ms left out (12 dB under at a single quiet frame), then 150 ms as loud as the
      word: the "ks" of "Ale-ks-a", Pryon sure before the last syllable. Room before the word as loud as it at 07:28
      (-43.1 dBFS, 3 dB under), but -55..-68 after it: the "noise" there was not the room.
      Also measured (stock Pryon under qemu, `pryon_test`): the result's `endSampleIndex` = metadata
      `kwSampleDetectionIndex`; `kwSampleEndIndex` is 70 ms earlier; on `testdata/alexa_espeak.raw` the "a" ends 35 ms
      after the detection and is the word's loudest part (-16 against -22 dBFS rms). No capture in `device-logs/` has a
      spoken "Alexa" (Pryon over all of them: one accept, on played audio).
      Now (2026-10-28, `wordtail.c`): the word ends at a pause, frames (30 ms means) 9 dB under the word's loudest so far
      (keyword rms or the tail's peak) for 100 ms; the replay starts where that pause is 12 dB under, else at its lowest.
      A consonant inside the word is shorter. No pause within 500 ms says nothing about the word's end: a dip may be
      inside the command ("turn | on" when the word ended before Pryon was sure), and a command word cut is worse than a
      syllable of the word left in. So then the least: the first dip's lowest point if it starts within 150 ms, never
      later than a4fe0bd's rule would have cut (what the releases since 2026-10-19 did; with its live-block bound,
      120 ms without arbitration, as `first_version` caps it), else nothing (the ring's
      behaviour from ad224f5 on). A first draft of this (same day) took the first dip wherever it was and a fixed
      150 ms without one: the latter is the pre-ring loss of a straight-on command's first sound, in a loud room, and
      the former could cut a command word; both reverted before release. The live stream waits for the decision (up
      to 500 ms, then caught up from the ring at once). `tests/unit/wordtail_test.c`: both recordings (cut at 250 and
      310 ms, before the command), espeak's word (50 ms; the same under qemu with stock Pryon, `fake_ha.py --qemu`),
      a pause then the command (nothing of it cut), straight on with an early dip, straight on with the word already
      over (its first dip at 160 ms: nothing), never more than a4fe0bd, a room as loud as the word (nothing), a child's
      450 ms vowel (nothing: the tail stays, as before), a flickering room; fed a frame at a time each as the capture
      thread does. Only where a pause shows can it leave out more than before; the one way that hurts is a 100 ms gap
      inside the command within 500 ms while the word ran straight into it. Logged as
      "wake: <n> ms of the word's tail left out (<why>)", 0 ms too. Open: the reporter's verdict; a capture dump
      (`kill -TTIN`) with the `wake: ... samples` lines of the same runs would show the frames before the cut.
- [~] The wake word's end by alignment (2026-10-29, issues #72, #79; PC, `wakealign.c`). #79 (Dot 2, 004a2f6,
      Parakeet TDT v2; the Echo's capture beside what HA got, 18 requests): `wordtail_cut` reproduces every logged cut;
      "Alexa lights on" in one breath: a 90 ms gap (one frame short of a pause), "Ligh", the 100 ms closure of "ts" taken
      for the pause, cuts of 220-310 ms. A first fix (a longer pause once the voice came back) and every later rule on
      the level or the spectrum were measured and dropped:
      Data: OmniVoice (k2-fsa, zero-shot clones of two German voices on the owner's server; every clip transcribed back
      by canary-1b-v2 and kept only when it says what it should), 77 + 37 "Alexa [,] <command>" and 119 for Amazon,
      Computer, Echo, Ziggy; a synthetic room (RIR 50 ms decay, noise -58 dBFS); Pryon's end from the stock models under
      qemu (`tools/qrun.sh build/donut/pryon_test -m device-logs/models/<id>/unpacked/pryon.manifest -x 4`). Truth: the
      Montreal Forced Aligner 3.4.3 (german_mfa acoustic model and dictionary, `alexa` = a l ɛ k s a) on the dry audio
      with the whole sentence; checked on 96 clips of a separate "Alexa." and command joined: its end -31 ms against the
      -50 dBFS end of the joined word, p90 61 ms (torchaudio's MMS_FA CTC aligner put it 100-200 ms early: not usable).
      Pryon's end against MFA's: Alexa median 90 ms before (in the final /s/ or /a/, 30 ms after the /a/ starts), Computer
      25 before, Amazon at it, Echo 75 and Ziggy 20 after (-250 .. +450 ms over all).  Right (the cut within 40 ms of
      the end, or in the pause after it), of 220: Pryon's end 80; the release's `wordtail_cut` about as many (for Alexa 20
      of 77, cutting into the command in 25); the 150 ms change no better; a
      phonetic rule for Alexa (the /s/ -> /a/ change by 3-7 kHz against 150-900 Hz energy, then the vowel's own
      spectrum) 47+28 of 114 for Alexa but at or under Pryon's end for the others; templates of learned word endings
      (DTW on log-mel) 56+24 for Alexa, and the same with the other voice's templates (so: the word's shape, not the
      speaker's); a learned offset per household: no gain. Combinations of these: none better than the best alone.
      MFA with only the wake word known (the rest as its "spn"), room audio, no speaker adaptation: 152 of 220.
      `wakealign.c` is that, cut down: MFA's first pass (final.alimdl, LDA after 7 spliced MFCC frames) over the word's
      triphones (from MFA's tree; the first after silence or at the start, the last before silence or into spn: with
      only the spn variant of the last /a/ the decay before a pause went to silence, 59 of 77 equal to MFA, with both
      71 and none off by more than 40 ms), the dictionary's silence probabilities, acoustic scale 1/12, self loops 0.1;
      the mean over the window for CMVN (MFA's per speaker or a long-term mean: 157 either way); a window of 1.5 s
      before to 0.5 s after Pryon's end (+0.3 s: 140; -0.9 s: 151): 158 of 220 (Alexa 88/114, Amazon 14/29, Computer
      24/32, Echo 24/30, Ziggy 8/15). A phone loop instead of spn after the word: worse (108-139). Amazon's misses: its
      final /n/ runs on into a command starting with m, l, w. `tools/wakealign/` (extract.py in MFA's env, walign.py the
      numpy reference and writer, build.sh) makes `build/wakealign/<id>.wa`, 360-490 KB, float32: C and numpy give the
      same end on all 220 to the sample (tests/unit/wakealign_ref.py holds them together on synthetic models; ASan and
      UBSan clean, cut or altered files refused). Time for the 2 s: 10 ms on the PC, 0.2 s under qemu-arm, run in the
      capture thread before it takes core_lock (`align_ahead`). Accepted only 400 ms before to 500 ms after Pryon's
      end; else, and without a model, `wordtail_cut` as before. Bundles carry the models next to hassmic; the factory
      copy only where /system has room.
      Issue #79 again (2026-10-30, Dot 2, en-US Alexa, Parakeet, 055ab9f, six requests in one breath, one clean, five
      paused controls all clean): two aligner answers rejected, then `wordtail_cut`'s pause at +320 ms, the closure of
      "lights": "So on.", "And so on."; the reporter's replay of the second with those 320 ms put back: "The lights
      on.", with zeros instead: unchanged. Rejected can only mean under -400 ms or no alignment (the window ends at
      +500), and one accepted at exactly -400 ms kept "Alexa": early, as #82's on a Dot 2 may be. "The lights on."
      from +60 and +100, clean once at +100: the word may end ~130 ms later against Pryon's end than in the corpus, as
      in the Dot 2 recording of wordtail.h. Now with a model and no answer `wordtail_cut` has no pause (`pause_ok` 0),
      and `align_thread` logs what the aligner said (`wake: the aligner's end, from Pryon's end: ...`). Tighter bounds
      than -400 ms measured and dropped: docs/wake-word-end.md. Why it answers early on real audio: open
      Later the same day: every language MFA has an acoustic model for (`tools/wakealign/build.sh`: Amazon's five words
      in de-DE, en-US/GB/CA/AU/IN, fr-FR/CA, es-ES/MX, ja-JP (katakana), the firmware's "alexa", microWakeWord's
      okay_nabu, hey_jarvis, hey_mycroft in English and German); pronunciations: every one in the dictionary (3 at most,
      a path each), else MFA's G2P (2 best): "alexa" is in no English dictionary; pt-BR left out (portuguese_mfa is MFA
      2.0's, position-dependent phones and no phone table), Italian (only a Common Voice model, no G2P), Hindi and
      Arabic (none). Format 2: 16 Gaussians a pdf (the heaviest, renormalised) in float16: 158 of 220 as with all of them
      in float32 (24: 159, 12: 153, 8: 152), 80-160 KB a file, ~5 MB for all, 4 ms for the window on the PC. English:
      92 OmniVoice requests in the two German voices (canary in English kept 92 of 96), the firmware's en-US Pryon and
      computer/echo-en-US (75 accepted; Pryon's end 205 ms after the word for Alexa, 70 for both others), MFA english_mfa
      with the whole sentence as truth: Pryon's end 20, release's rule 18, english aligners 23 (Computer 2 of 26: its end
      180 ms early), german aligners 48. So the language spoken decides, not the wake word's: setting
      `speech_language` (auto/de/en/fr/es/ja), auto by the time zone Home Assistant gave, then the word's locale
      (main.c `speech_locale`, `align_resolve` at each detection). Phone loop after the word (MFA's phone_lm.fst as
      bigrams, loop phones in silence's context, the word's last phone in each loop phone's): 136-158 of 220; with the
      first loop phone in the word's context 159-161 at 7x the size: dropped. Speaker adaptation (fMLLR, Kaldi's
      fmllr-diag-gmm, stats from the first pass of 5 or 20 other requests of the same voice): 166, 169 of 220 (Amazon
      16 -> 22, Echo 23 -> 28, Ziggy 7 -> 10, Alexa 88 -> 86). Built then as the Echo would learn it, online: per
      voice the requests in a fixed random order, each aligned with the transform so far, then added (forgetting 0.98 a
      request, from 5 requests on; the transform's result only where it lies near Pryon's end, else the plain one):
      German 158 -> 163 of 220, German-voiced English 48 -> 53 of 75. `wakealign_end_adapt`, `wakealign_estimate`
      (Kaldi's row update; A^-1 by Sherman-Morrison between a round's rows, G_i's upper halves): C and walign.py Adapt
      the same ends and the transform to 5e-6 (tests/unit/wakealign_ref.py). Per request under qemu-arm: the alignment
      0.03 s, with the update 0.22 s (0.47 before those two), all of it in `align_thread`, off the capture thread
      (issue #77) as the answer is out first; statistics in state/wakealign-<space>.adapt (557 KB), written at most
      every 10 minutes and at the 5th request. Setting `wake_word_adaptation` (on).
      Open: the time on a device, real recordings (rmaffeo's, the #72 reporter's), native English and the untried
      languages. The models are in git (`wakealign/`, CC BY 4.0, credited in its README), every bundle carries them.
      A fresh install did not (#160, derFinlay, 2026-11-09: an Echo Dot 3 and two Echo 2 set up from 28ff81c's beta,
      German): `install-system.sh` and `install-boot.sh` push file lists of their own, the aligners not on them, so
      /system/hassmic had none until the first update's promotion and `word_tail_end` went by the level, #72's pause
      included, on every request (the Dot 3: 36 wake words, 0-360 ms of tail left out, 151 on average for the 31 with a
      pause; no aligner line). After a push of the same build: `alexa aligned by .../alexa-de-DE.wa (de-DE spoken)`,
      +40 ms from Pryon's end, aligned in 115 ms.  Both lists name them now.  `sysinstall.sh`'s room check held the
      aligners alone against what is free: a first install with room for them and not much more took them and then
      failed on its other files, and a promoted update counted installed aligners again against the room they took, so
      a nearly full partition lost them and got them back the time after.  It counts what the run writes as `new()`
      does: every file that differs from its destination (a first install's policy twice, the old one kept; the home screen app twice), and writes new
      aligners only with a megabyte over it; those already there and the same stay whatever the room, others go
      after `commit()` (a failed write leaves them) (`tests/unit/sysinstall_aligners_test.sh`, sysinstall.sh on the PC
      with its paths in a folder).  Room seen: 754 MB free on the Dot 3's /system, 502 MB on an Echo 2's.
      Open: an install through the changed scripts on a device; whether requests come out better with the aligner
      (13 on two of the Echos since, a television on, what was said not known).
      Format 3 (2026-10-29): the 62 files were 6.58 MB (gzip 6.05, xz 2.09: the same data again and again), 16 of
      them byte for byte another's (en-CA = en-US, en-AU = en-GB, fr-CA = fr-FR: the same acoustic model and
      dictionary; alexa = alexa-en-US). Now a .was per acoustic model holds each GMM once (german 557 KB, english 757,
      french 283, spanish 438, japanese 313), 46 word files name theirs by place and FNV-1a check (1.5-3 KB): 2.45 MB,
      made from the format 2 files without MFA (the GMMs of a pdf are the same bytes in every word that has it).
      The ends of all 62 old files against the new ones on 8 windows: 496 of 496 the same. Memory as before (only the
      word's GMMs are read). align_resolve: the spoken locale, else the word's own (en-US where the id has none), the
      three aliased; sysinstall.sh removes older names from /system/hassmic.
      Review (2026-10-29): the replay waits for align_thread's answer until 1 s past its window, then the level
      (a CPU that busy held the whole request: HA got the lead-in only); a wake word change while a run goes on no
      longer sleeps the capture thread (up to 2 s, issue #77): the old model is freed by align_resolve after the run;
      a language picked on the page takes the zone's variety (English in London: en-GB); five adaptation slots, the one
      used longest ago saved and replaced; build.sh's full rebuild made aside, put in place only when every word was.
      tests/fake_ha_wakealign.py covers it in the daemon (file per language, too slow, busy, adaptation in use and
      saved) on a German "Alexa" of an OmniVoice designed voice (testdata/alexa_omnivoice.raw), each wake word timed
      by the capture's clock: the aligner takes the first "Alexa" in its window.
      On the speech corpus (2026-10-29, testdata/corpus, tools/wakealign/corpus_eval.py): 6337 clips with a wake word
      in a room (the issue's: 50 ms reverb, -30/-58 dBFS), stock Pryon under qemu (de-DE models; en-US: firmware Alexa,
      computer/echo-en-US; fr/es Amazon words through de-DE as a proxy; Amazon/Ziggy in English: no model) or
      pymicro-wakeword: 4586 detected (Pryon 2899 of 3267). Pryon one clip a run, at -x 2: clips back to back at -x 4
      with 24 qemu at once had its backlog at 14 s and 5 s of audio skipped (skipped_audio_backlog_since_last_ww_msec),
      5 of 30 ends where real time has them, and even -x 1 skipped with 40 clips a stream; a run that skipped is made
      again in real time. Right (40 ms either side of MFA's boundary, anywhere in a pause, after the word alone):
      Pryon's end 42 %, release 47 %, aligner alone 45 %, adapted 63 % at first. Where it ran into a pause the aligner
      ended early (median -40 ms joined, -70 the word alone; one breath +20): its last vowel and the reverb taken for
      silence or spn. Now the replay from a pause's middle, the aligned silence's (5 frames and more) or one at the
      room's floor (10th percentile of the window's 10 ms levels + 6 dB, 80 ms and more, starting within 200 ms of the
      aligned end; at the floor, not under the word: a command's "s", "sch" lie 10-20 dB under its vowels, and a
      threshold relative to the word cut "stopp", 83 -> 58 % in the first run, before the Pryon fix). Then: aligner alone 55 %, adapted / the Echo 74 %
      (joined 63 -> 90, alone 56 -> 85, one breath 62 -> 64, stop 79 -> 80; de 75, en 73, fr 79, es 79, the fr/es
      proxies 73/65; words 67-82 %). 300 ms ahead gave 76 % but found the silence after one-word commands ("Alexa,
      an", "Echo on": the whole command skipped): starts over 300 ms into the command 45 against 23 (150 ms: 22); a
      guard on a rising level (6, 10 dB) or on the time at speech level before the pause (6-15 frames under the
      window's 90th percentile - 12 dB) kept 25-30 of them, so 200 ms it is. Left: one breath, +30 ms late in the
      median (the truth is the dry clip's, the aligner hears the reverb); 2776 one-breath requests 64 %. All of it, how
      far off each start is too, and how to make it again: docs/wake-word-end.md (tables generated into
      docs/wake-word-end/, each request in its .jsonl).
      Issue #80 on the corpus (tools/vad_leadin.py, HA 2026.10.1's VoiceCommandSegmenter on MicroVadSpeexEnhancer as
      default_pipeline.py makes it; its VAD sees the audio before speex in any case): the 773
      commands alone, opening the request: heard and ended within 3 s without the silence 87 %, with 800 ms 97 %
      (under 0.4 s 17 -> 57 %, 0.4-0.8 s 63 -> 93 %). The rest are too short for HA's 0.3 s of speech before a
      command starts; with the wake word in the request (wake_word_in_request) 334 of 335 commands under 0.6 s.
      British English "alexa" (2026-12-05, PR #312; a Dot 3, en-GB, HA Cloud STT: "So relax 100.", "Sir, relax 100.",
      "So what's the time?", 2 of 5 requests in one breath with the wake sound off). On the corpus the en-GB and en-AU
      voices' Alexas were 23 of 76 right, 44 with the tail left in (en-gb-f-elderly 22 of 26, 340 ms of it: the whole
      "-xa"; the US voices 0-3 of 25): english_uk_mfa's dictionary has "alexa" as "a l ɛ ɡ z", no last vowel, so the
      aligner's word ended before "-xa" (the German "Ja" of issue #164 is not this). alexa-en-GB.wa (english_uk_mfa
      dictionary and G2P) against alexa-en-US.wa (english_us_mfa) on the same voices: right 23 -> 64, tail 44 -> 5, cut
      9 -> 7; their other Amazon words with en-US's files got worse (tail 14 -> 31), so only "alexa" changes
      (`tools/wakealign/build.sh` `models`): all 4586 73.7 -> 74.6 %, the 4200 requests of other voices the same to the
      sample, the en-GB/en-AU voices' other words 99 -> 102 right (the speaker adaptation they share). Measured with
      corpus_eval.py's Pryon ends taken from the published docs/wake-word-end/corpus.jsonl (no firmware on that PC); the
      published run came out again request for request (4586 of 4586) before the change; alexa-en-GB.wa remade by
      build.sh with MFA 3.4.3 (2026-12-07) came out byte for byte. Tighter bounds on how far before Pryon's end the
      aligner may put it (align_near, 400 ms) tried and dropped: 100 ms took en-US Alexa 65.8 -> 69.0 % but all 73.7 ->
      70.8 %.
- [~] Silence ahead of each request (2026-10-29, issue #80, PR #71; PC).
      HA's VAD (assist_pipeline MicroVadSpeexEnhancer, pymicro-vad 1.0.1, HA 2026.10.1) is a new one per run:
      `Process10ms` gives -1 for chunks 0-75 (from zeros: first value at chunk 76), the segmenter takes -1 as 0 and
      starts after 0.3 s over 0.2 (`VoiceCommandSegmenter`, timeout 15 s). Measured with the real classes on espeak
      words at -26 dBFS, room -55 dBFS after: "lights off" (0.47 s) started without a lead-in, "on" (0.2 s) only with
      160 ms or more ahead, "stop" (0.29 s) unreliably at any (under the 0.3 s); content of the lead-in (zeros, -75 or
      -55 dBFS noise) made no difference. The reporter's Echo: "Alexa lights off" waited for the 15 s timeout before
      the tail rule existed; home-assistant/core#175735: the same with ESPHome satellites, 800 ms of silence cured it.
      Parakeet offline on two requests cut 20 and 0 ms: "" as received, "The lights on." with 50-300 ms of silence in
      front. PR #71 had it as an opt-in setting for local wake words over ESPHome; `lead_in` (main.c) sends 800 ms of
      zeros at once after `proto->start()` for every run with the wake word on the Echo (wake word, button, follow-ups,
      both protocols): each starts HA's VAD cold. Not with `-w remote`. Tests: the 25600 zero bytes ahead of the ring's
      4096 (`fake_ha_esphome.py`). Open: the reporter's verdict on a device.

## Phase 5 — Make it permanent **(device)**

- [x] init service for `hassmic`; keep `puffin`, `puffinmrmd`, `dacd`, `smarthomed` off across reboots.
      Written, **not installed**: `scripts/system/{hassmic.rc,boot.sh,sepolicy.rules}` + `scripts/install-system.sh <lan-cidr>` (via TWRP;
      `/` is dm-0 and cannot be remounted rw live: wrong, only toybox cannot, see the live system writes below). Services run with `seclabel u:r:su:s0`; needs `allow init su process transition`
      in `/sepolicy` (that file is the active policy; boot-root's vendor path does not exist here). Patched copy was test-loaded
      live with `magiskpolicy --live`: kernel accepts it. Kill switch: delete `/data/local/hassmic/hassmic.conf`.
      **Installed 2026-09-21 by the user; verified after reboot:** `hassmic` + `hassmic_fw` running from init in `u:r:su:s0`, hassmic as
      `puffin`, Alexa services + `oobed` stopped, `hassmic_out` first in OUTPUT, HA reconnected on its own ~60 s after power-up.
      `magiskpolicy` aborts inside TWRP (even with `/system` bind-mounted) → installer patches the policy under the running OS
      and only copies it in TWRP, with md5 checks on base and transfer
- [x] Adopted Echo offered again as "discovered" (radar, 2026-09-28): the boot-time avahi service file had hassmic's
      placeholder MAC 02:00:00:00:00:01 (radar's wlan0 appears after main.sh ran), Home Assistant keys ESPHome devices by
      MAC. main.sh now waits for the wlan address (max 120 s, hassmic keeps starting) and gives the service directory to
      DAEMON_USER, so hassmic's own rewrite on a key change (mdns_refresh) works on the device too (it could not write
      there before). avahi's host name was "linux"/"linux-2" (shown by HA as "Küchen Echo (linux)"); now the node name,
      via a copy of avahi-daemon.conf with host-name. Checked by hand on radar: `k--chen-echo.local`, real MAC
- [x] Setup voice prompts + orange spinner at boot (unregistered device): played by `uxeventd`. `boot.sh` now stops `uxeventd` and
      `oobed_*` at `on boot` and again after PuffinApp is stopped. Reinstalled + rebooted 2026-09-21: user confirms no audio, no LED at boot; `uxeventd` stays stopped, device stable
- [x] Volume buttons felt dead: step was 3 %, `volume_step-NN` patterns were never unset (they loop black forever and pile up),
      start value hardcoded, key repeat counted. Now 10 % steps, start value read via `audio_manager_get_prop`, previous pattern
      unset, cleared after 2.5 s. Installed; user verdict: fine. Installer made idempotent for re-installs (patches from
      `/sepolicy.pre-hassmic`, skips the policy write when the installed md5 already matches)
- [x] Disable OTA: `otad`, `ace_otad`, `update_engine` stopped at every boot by `alexa-off.sh`/`lockdown.sh`, egress firewall + no-internet
      VLAN block the hosts. Not removed from the image, by design: the uninstaller must be able to give the stock device back,
      and three layers (stopped, owner-match DROP, no-internet VLAN) are enough
- [x] Wi-Fi provisioning without the Alexa app: `scripts/wifi-join.sh`, profile persists in `wpa_supplicant.conf`, rejoins after reboot
- [x] ESPHome native API (`src/hassmic/proto_esphome.c`, default; Wyoming stays as `-P wyoming`): voice pipeline with TTS over the API
      connection (16 kHz), announcements + `play_media` as WAV over HTTP (HA transcodes to the advertised 48 kHz mono), timers
      (alarm until button / wake word / 60 s), volume both ways, wake-word config, generated mDNS file (`hassmic -S`).
      Port **26053** (stock firewall admits inbound TCP 16384–32767 only). `tests/fake_ha_esphome.py` against `aioesphomeapi`:
      20/20. With real HA (2026-09-21): discovery, voice pipeline, settings entities, mute confirmed by the user.
      Settings entities (saved in `/data/local/hassmic/state/settings`): mic level (since 2026-09-29, see "Mic gain"; replaced
      noise suppression, auto gain and mic volume multiplier, which HA ignored), wake sound; mute switch.
      Mute: button = hardware latch, reported by the `gpio-privacy` input device (`/dev/input/event1`, not the keypad); software can
      set the latch (`enable` <- 1) but not clear it (write 0 rejected while set, second 1 does not toggle; DT has one output, one
      input) → HA switch = soft mute, shows latch OR soft, button unmute clears both.
      Encryption (2026-09-23): Noise_NNpsk0 like ESPHome, key provisioned by HA itself (DeviceInfo 19 supported + 26 provisionable,
      `NoiseEncryptionSetKeyRequest` 124 over a zero-PSK Noise connection, HA core `esphome/manager.py`
      `_handle_dynamic_encryption_key`), stored in `state/api_key` (600), empty key clears. Plaintext and zero-PSK refused once a key
      is set; a plaintext connection from before is closed on its next request. mDNS TXT `api_encryption_supported=` / `api_encryption=`,
      service file rewritten by hassmic (dir is 777, avahi republishes on change, both checked on the device). `fake_ha_esphome.py`:
      17 more checks with aioesphomeapi 46.4.1 (the version HA pins). Real HA (2026-09-23, pushed): plaintext -> zero-PSK -> key set ->
      old plaintext connection closed -> two plaintext retries refused -> encrypted, voice assistant subscribed; mDNS shows api_encryption.
      Home Assistant before 2026.8 (2026-12-08, issue #310): core PR 176144 (merged 2026-07-15, first in 2026.8.0; not
      in 2026.7.x) brought the zero-PSK flow; before it `_handle_dynamic_encryption_key` sent `NoiseEncryptionSetKeyRequest`
      over the plaintext link it had, which we refuse (the key would cross the LAN readable), so such an Echo never gets a
      key and, since the clock takes keyed links only (3135d40), never Home Assistant's time (reporter: 2026.7.2, clock at
      2010, Download from Amazon failed on certificate dates).  Not taken over plaintext: refused, noted per link
      (`plain_key`), `key_refused()` while a link subscribed to states has it -> `/api/state` `ha_key` {keyed, refused} ->
      the page's warning on every page (app.js `keyCallout`) and `clockCallout`'s reason.  README asks for 2026.8;
      GUIDE "The encryption key" has the manual key.  `fake_ha_esphome_timers.py`: a link that never subscribed does
      not count, HA's does, gone once keyed.
      A link that stops reading (2026-12-13, issue #358; reporter's three Echos on weak Wi-Fi: 59, 13 and 0 capture
      stalls of 1 s or more in a boot): every message was written under `core_lock`, each write up to SO_SNDTIMEO's 5 s,
      so a peer that took nothing stalled the capture (`a block took 10003 ms`, micAsr status 112), the other clients and
      Home Assistant's reconnect, whose `VoiceAssistantConfigurationResponse` (5 s) timed out; HA 2026.12's
      `assist_satellite.async_added_to_hass` catches `TimeoutError` only, not aioesphomeapi's `TimeoutAPIError`, so the
      link stayed up without a satellite until it dropped.  Now `send_to` frames (and encrypts) into the client's queue
      (`struct outq`, `out_put`: whole messages or the link closed, 1 MB at most) and a writer thread per link writes it
      without a lock; SO_SNDTIMEO 15 s on ESPHome links (`OUT_STALL_S`), a link closing still sends 2 s of what waits.
      `fake_ha_esphome_address.py`: a client with a 4 kB receive window asks for the entity list 2000 times and reads
      nothing; before: HA's `device_info` 5.01 s, `a block took`; after: 0.00 s, none, that link closed at 1 MB.
      SO_SNDTIMEO ends only a write that made no progress: a peer that takes a little at a time is closed only once 1 MB waits for it.
      A thread more per link (4 links at most).  Wyoming still writes under the lock (one client).  Not on a device yet.
      Found on the way: every push update left one more `lockdown.sh watch` running (18 on the device; `main.sh firewall` re-runs
      by exec without stopping the old one), and the satellite's one-shot `lockdown.sh` rebuilt the chain concurrently with the
      watcher (duplicate rules seen). Now `main.sh firewall` kills earlier watchers first and the satellite runs
      `lockdown.sh services` (daemons only). Verified after three pushes: one watcher, clean chain.
      Egress for hassmic (2026-09-23): `lockdown.sh` RETURNs `-m owner --gid-owner 3990` in both tables before the DROP; the owner
      match checks the socket's fsgid. First try, 3990 as primary group: playback fine, but the mixer refused recording
      (`InCapture-GetReadBuff:retcode=110`, wake word deaf for ~50 min). Saved group does not survive exec. What works:
      `runas -r 3990` = real group 3990, effective aipc; `net_connect` switches the thread's fsgid to the real group around
      `socket()`. Children get plain aipc first (`child_ids()`: mksh would make the real group effective, which AIPC refuses), so
      the volume read is fork/exec instead of popen. On the device: no retcode=110, capture has audio, wake word ECHO/STOP accepted,
      volume reads right; `net_connect` to a public IP hits DROP without `-r`, the gid rule with it. Note `micAsr rate=-1` in the
      log says nothing: it also shows on working starts. DNS still needs the resolver rule (netd resolves, not hassmic).
      **Installed permanently 2026-09-21**, verified after reboot: ESPHome on 26053 from `/system/hassmic`, own avahi in `su` domain answers
      mDNS queries, HA reconnected, settings file read, no test binary left in `/data`.
      First real announcement (2026-09-21) failed twice over: HA's media URL host (`192.168.0.3`, main LAN) was outside the
      `/22` the egress lock allowed, and the URL was MP3 (HA bypasses its transcoding proxy for TTS and asks the engine for
      WAV only after a pipeline has run). Fixed in the repo: `lockdown.sh` allows all local addresses (RFC 1918, link-local,
      multicast, IPv6 link-local/ULA) and takes no CIDR any more; MP3 decoding with vendored minimp3 (CC0), format sniffed from
      the first bytes. Test has an MP3 case (21/21). Installed; real announcement from HA verified in the log 2026-09-21:
      chime as 48 kHz WAV through HA's proxy, then TTS as 24 kHz MP3 from `192.168.0.3`. `play_media` from Music Assistant verified 2026-09-21 (MA serves `…:8097/flow/….wav`; first failed because the router only let the
      IoT VLAN reach HA on 8123 — fixed by the user on the network side, not in hassmic). Timer with real HA verified ("Stell einen Timer für 10 Sekunden": started → finished → alarm ringing → wake word
      silences it). 
- [x] Wi-Fi drops: Amazon's `wifisvc` runs HTTP connectivity tests against AWS hosts (`AceNetSvc_HttpTest ... unreachable`); behind the
      egress lock they fail and it rebuilds the link (seen ~100 s after boot, link down 193 s; explains earlier stray
      "client disconnected/connected" pairs). Verified live: with `wifisvc` stopped, `wpa_supplicant` + `dhcpcd` keep the link and
      survive a forced disconnect/reconnect. `boot.sh` `netwatch`: stop `wifisvc` once there is an address, start it again only after
      60 s without one. hassmic: 5 s send timeout + TCP keepalive on the client socket, so a dead link no longer blocks `core_lock`
      and the single client slot. Installed 2026-09-21: `netwatch: link up, wifisvc stopped` at boot, link stable through the
      user's tests. Long run 2026-09-22: 13 boots in `boot.log`, `wifisvc` stopped at each, never started again by `netwatch`,
      link up 16 h without a gap
- [x] Reply quality: SPEAKER flag dropped (feature flags 61). HA then renders TTS in the media player's announcement format (48 kHz
      mono WAV) and sends the URL (RUN_START with streaming TTS, TTS_END otherwise); hassmic fetches it like an announcement, starts
      at INTENT_PROGRESS `tts_start_streaming=1` when offered, and reports VoiceAssistantAnnounceFinished. Before: 16 kHz over the
      API connection. Test 22/22. Installed; with real HA 2026-09-21: reply arrives as `tts_proxy/….wav`, 48 kHz, playback starts before
      TTS_START (streaming), follow-up question re-opens the mic (continue conversation). User verdict: fine
- [~] A streamed reply played twice (2026-12-20).  Of 26 replies, the 8 with TTS_START 5-16 ms after playback
      ended played twice.  In the other 18 TTS_START came 1-44 ms before the end.  A late TTS_END fetched the
      reply again because `played()` had cleared `tts_expected`.  `tts_streamed` remembers a fetch started at
      INTENT_PROGRESS until the next RUN_START, even if `start_run()` asks for a follow-up.  A busy refusal, a fetch
      with no whole frames or a read error still allows a retry once `tts_expected` clears.  On HTTPS a byte left
      unread in the socketpair on failure gives the decoder ECONNRESET after the buffered body.
      PC (`fake_ha_esphome.py`): same URL next run, stop, follow-up, busy, 404, empty WAV and a stall past the
      read limit (5 s in the test, normally 15) over HTTP and HTTPS.  A stop during the wait can take that long.
      A stop after a failed fetch can still be followed by a retry.  A clean EOF after some frames counts as complete,
      even if cut short, and mixer failures go undetected here.  The follow-up test omits the old RUN_END: if sent,
      it can end the follow-up where the old code replayed the reply.  Not yet tried on an Echo
- [~] The reply heard out before a follow-up listens (issue #226, PR #372, 2026-12-17): `audio_mixer.c` `play_close`
      closed right after `MixerDrain`, which returns at once, and the core opened the follow-up while the mixer still
      played the reply (Echo Dot 2: the last frame 549 ms after the switch to listening, part of the question in the
      recording).  Now `MixerGetNumBytes` down to 0 (2 s at most; the TTS ring is 16 x 50 ms = 800 ms at every rate,
      from `MixerOpenPlayAdv`, the same in the six mixer models' libraries), the close, then 200 ms at the end of a reply
      or an announcement (`PLAY_OUT`; not between a chime and its message).  With the queue alone the reporter still had
      a short transient in micRaw and micAsr; its source is open: the close itself, or what the mixer and the output
      hold behind the count (46-122 ms, `board.music_latency_ms`).  The wait after the close, as tried, covers both.  A
      wake word, the button or a "stop" meanwhile ends the wait and drops the rest.  Home Assistant hears "finished" and
      "idle" up to ~1 s later than before, once it is true.  A Bluetooth speaker's own latency is not covered.  `make
      unit-playclose`: `audio_mixer.c` before a stand-in mixer.  The reporter's local build of the two waits on a Dot 2:
      no transient, a "Ja" at the cue heard and transcribed.  This code: PC only, not yet run on an Echo
- [~] Sendspin player (`src/hassmic/sendspin.c`, port 28928, mDNS `_sendspin._tcp`, `-z 0` disables): dialect of aiosendspin 9.1.1 = Music
      Assistant 2.10.4, which differs from the published spec in 22 places (`docs/sendspin-digest.md` §0). WebSocket (`ws.c`), Noise
      KKpsk2 responder (`noise.c`, Monocypher), Sentinel PSK + unpaired access (operator approves in MA), player@v1 PCM 48k stereo,
      Kalman clock filter, scheduler (hard snap, then a rate of its own steered by the error, `resample.c`; ≤6 frames/chunk nudging until 2026-11-04), volume/mute/static delay, ducking under the
      voice assistant. `tests/fake_ma_sendspin.py` against the reference server: 9/9 (4.000 s of 4.000 s played, no discontinuity,
      clock ±0.07 ms). `make unit`: WebSocket vs aiohttp, Noise vs python noiseprotocol, hash vectors. WebSocket frames written
      by hand too (2026-11-07; aiohttp never fragments): fragments with a ping, a pong or a close among them, a message over
      4 MB in fragments (read to its end, its first 256 bytes kept, return 2; one crossing 4 MB only in a later fragment kept
      all that came before it, up to 4 MB, until the test showed it), a ping over 125 bytes or a frame over 64 MB ending
      the connection; the 64 MB limit is a frame's, 68 MB in frames of 4 MB is read through like 4.2 MB.
      **Real Music Assistant 2026-09-21:** MA found the Echo by mDNS, dialled 28928 over its IoT-VLAN interface (no router rule),
      admitted it unpaired without an extra step, music plays; sync err ≈ +0.3 ms vs schedule, clock ±0.27 ms over Wi-Fi, 2 MB buffer
      full, 30 frames nudged in the first minute, hassmic 8 % CPU. Output latency measured with `src/tools/latency.c` (clicks in
      the Music stream found in `micRaw`, which can be captured beside hassmic): 83–88 ms incl. capture path → default 70 ms.
      Controller role: action button pauses the group while music plays and resumes it (within 30 min), otherwise it wakes the
      assistant; local volume changes are reported. Pairing: `pairing_psk` token flow (`hassmic -T` or the boot log prints the
      token; fresh long-term PSK, stored only after `server/pair-finalize`, up to 8 records), in-band re-handshake (prologue =
      previous handshake hash, hello again), `server/unpair`. Servers: one thread per connection, arbitration at the first
      activate (playback > pairing > idle; idle tie only for the last-playback server), loser gets `another_server` /
      `concurrent_attempt`. `tests/fake_ma_sendspin.py`: 17/17 against aiosendspin 9.1.1.
      Codecs: FLAC (vendored `dr_flac`, fed chunk by chunk through its read callback), Opus (the firmware's own `libopus.so`, one packet
      per chunk), PCM; preference `flac,opus,pcm`, override with `HASSMIC_SENDSPIN_CODECS`. Test passes with each (`CODEC=… tests/fake_ma_sendspin.py`).
      Device with real MA: MA picks FLAC, hassmic stays at 8 % CPU, sync err ≤ 0.3 ms; decoded queue sized for the 30 s horizon (8 MB) after
      the PCM-sized limit dropped FLAC audio silently; paired session resumes directly with the long-term key after a reboot.
      Real MA 2026-09-21: token pairing done by the user (sentinel → pairing key → long-term key), action button pause/resume works.
      Radar with real MA 2026-09-28: played without the token (unpaired access, as designed then). Switch "Music Assistant without
      pairing" (2026-09-28, state/sendspin.unpaired, default off since the same day, user's call): off = hello says `unpaired_access.enabled:false`, a Sentinel/pairing-key
      session that declares playback or roles gets `client/goodbye pairing_required`, an admitted unpaired one is cut off.
      `tests/fake_ma_sendspin.py`: approved unpaired → no player role; paired with the token → plays (19/19)
      The pairing token is also an ESPHome text sensor ("Sendspin pairing token", diagnostic, disabled by default) so it can be copied
      from Home Assistant.
      **Paired through Home Assistant (2026-11-11).** HA 2026.11's ESPHome integration tells Music Assistant the Sendspin client
      ids of devices whose DeviceCapabilitiesResponse has `sendspin.feature_flags & PAIRING_TOKEN` (`sendspin/subscribe_clients`),
      and fetches the token with SendspinPairingTokenRequest (159/160, `sendspin/get_pairing_token`); MA 2.10.9's
      `hass_auto_pair.py` pairs any unpaired encrypted client both announced and connected. Until then the list stayed empty for
      Echos (seen on five Echos, each paired by hand). `proto_esphome.c` now answers DeviceCapabilitiesRequest (149/150: the proxy's
      and voice assistant's flags as in DeviceInfo, Sendspin with the client id) and the token request (OK only on the keyed link,
      else ENCRYPTION_REQUIRED, as ESPHome's `api_connection.cpp`; DISABLED with `-z 0`, before the key check; NOT_READY without
      a client id, a guard only: sendspin_start sets it before the API serves). The text sensor's state likewise goes only to
      a keyed subscriber (`send_token_state(c)`): before, every plaintext client read it until HA set the key, even with the
      entity disabled in HA (setting a key first instead takes the Echo from HA, which shows). HA
      asks for capabilities only from API 1.15 on (`device_capabilities_compat`), so the API version went 1.10 -> 1.15: 1.11 makes
      the media player's feature flags its own (now sent: the set 1.10 implied, 1184268), 1.13 climate's, 1.14 object_id optional
      (always sent); 1.16 (proxy acks) not taken. aioesphomeapi 46.4.1 -> 46.25.0 (HA 2026.11's) for the tests.
      Not implemented: PIN pairing (CPace: SHA-512 + Elligator2) → refused with `pair/abort method_not_supported`;
      metadata/artwork roles (no display). Installed and in daily use. Missing: listening test against another synced player in the
      same room (trim with MA's static delay); an absolute measurement per model in place of the one 70 ms: the station and the results in `docs/sendspin-latency.md`; the station built (Pi 4 + INMP441, `tools/latency-station/`), its clock tie -0.03 ppm against CLOCK_MONOTONIC_RAW; first runs 2026-12-02: the Dot 5 plays 40.4 ms early at 20 cm (std 0.42 ms; the INMP441's group delay 17.2/fs = 358 µs from its datasheet taken off), its own latency ~30 ms against the 70 ms assumed (a 10 cm run's -18 ms was a peak inside a search window that began 20 ms early, after the direct sound); three more at 10 cm: -44.5, -46.4, -37.1 ms, each run's result minus its mixsteer reference -24.95 ± 0.55 ms at both distances: the reference moves by ~10 ms per stream and the sound with it, so the Dots' music queue should be the mixer's count (the reference a correction), and the Dot 5's output latency after that count is ~45 ms.  Built 2026-12-02: `board.music_latency_ms` (cannoli 45), mixsteer.h's `absolute` (the model steered onto the count from the reading that takes the mean, the same 20 s follower; held as before where unmeasured); `make unit-mixsteer` with the mixer's pickup 0/10/22 ms: held 0/10.3/22.1 ms off, onto the count 65.0/65.1/65.0 (K + half a block, whatever the pickup).  Checked on the Dot 5 with the station's page (2026-12-02, 6 runs x 30 chirps at 10 and 20 cm, 70 s of stream first): +0.88 ms, run medians +0.63..+0.90 and one +1.72 (before: -35.25 and -50.98 in one session), the distances +0.85/+0.90; cannoli's music_latency_ms 45 -> 46.  Pushed to the Dot 5 and the Dot 2 (unchanged there: not measured).  The Dot 2 the same day with the station (6 runs, 70 counted, the old mode): runs -28.43..-39.56 ms, 11 ms apart, each run's std 0.03-0.69: the same per-stream offset.  Then, the maintainer's decision: steered onto the count on every mixer model (audio_mixer.c ms_reset absolute 1), measured or not: one meaning for every measurement.  Not measured then, 70 standing in: biscuit, donut, radar, laser (the mixer; measured 2026-12-02/03, below); the Android models (checkers, cronos, crown, athena, cupcake) count from their AudioTrack model, also 70 standing in.  The Show 5 with the station (2026-12-02): 133 ms late with 70 counted, runs 7.7 ms apart, each steady: the slots' count against AudioFlinger's 24 ms cycle (a ±8 ms sawtooth, the phase each stream's own) plus whatever AudioTrack and the HAL hold.  `src/tools/sltime.c` (AudioTrack::getTimestamp of the OpenSL player's track, found by its vtable inside libwilhelm's CAudioPlayer and the player as its callback's user data): six streams 162.1 ms behind the slots, each within 0.14 ms of the others' means, std 4.7 (the sawtooth).  Built 2026-12-03: `music_ahead_us` (audio.h), audio_android.c `t_queued_us`: timing from the timestamp, pacing still by the slots (paced by the timestamp the writer starved AudioTrack, whose first timestamp comes 5-200 ms after the start and only while fed); until it comes the slots + what the last stream was behind them + what its first timestamp added (within ±8 ms of the first timestamp on the Show 5); none in 1 s: the slots alone, logged.  Tried: waiting for the first timestamp with silence (80 ms more queued and still a drop), dropped.  hassmic streams on the Show 5: 153-165 ms behind the slots per stream, now followed; each stream still resyncs ~100 ms at its start (the pipeline deeper than the server's first lead).  athena: libaudioclient.so's AudioTrack, TrackPlayerBase's mAudioTrack at +52, a scan one level deeper; cronos: checkers' libwilhelm; crown, cupcake: their own builds, the symbols there: untried.  Measured with the timestamp (2026-12-03, the station, 70 counted, 6 runs x 30 chirps at 10 and 20 cm): -32.50 ms, run medians -32.32..-33.04 (five within 0.21 ms; before: 7.7 ms apart), the timestamp 160.2-163.2 ms behind the slots per stream; only the first stream after the restart resynced (-28.8 ms), none of the five after it; checkers' music_latency_ms 38.  The Echo 2 with the station (2026-12-03, the count followed, 70 counted, 6 runs x 30 chirps at 10 and 20 cm, 22 C): +51.68 ms late, run medians +50.65..+52.58 (10 cm +50.65/+51.53/+52.28, 20 cm +52.05/+51.50/+52.58), std 0.18-0.42 a run, the first run gliding +1.25 ms over its 30 s; radar's music_latency_ms 122.  The Dot 2 the same way (2026-12-03, 23 C): +24.58 ms late, run medians +24.09..+25.13 (10 cm +25.13/+24.40/+24.99, 20 cm +24.29/+25.08/+24.09; before the count was followed 11 ms apart), std 0.18-0.42 a run; biscuit's music_latency_ms 95.  The Dot 3 the same way (2026-12-03, the test Dot, 23 C): -9.75 ms early, run medians -9.05..-10.24 (10 cm -9.42/-9.52/-10.24, 20 cm -9.05/-9.92/-9.88), std 0.07-0.25 a run; donut's music_latency_ms 60.  The Echo 4 with the station (2026-12-02, on the build that followed the count, 22 C): +20.02 ms late, run medians +20.09/+20.33/+20.21 at 10 cm, +19.78/+19.76 at 20 cm (a sixth run's chirps outside its recording), std 0.11-0.20 a run; laser's music_latency_ms 90: every mixer model measured (brownie later, 2026-12-06: 47, its section).  Not yet: the first stream after a start (nothing learnt: up to ~150 ms dropped at its start); cronos, crown, athena, cupcake untried, 70 standing in
      **Sendspin 1.0 beside the 9.1.1 dialect (2026-10-26, GitHub issue #64).** MA 2.10.8 pins aiosendspin 10.2.1 (2.10.4 and
      2.10.6: 9.1.1), which implements spec 1.0 and tolerates the old wire with a warning per difference ("non-compliant
      client ...: client/hello declared player supported_commands, superseded by client/state", list-shaped
      `supported_pair_methods`, `static_delay_ms`, `set_static_delay`). It runs lenient only because MA's hidden
      `allow_legacy_clients` (default true) says so; strict, it refuses the Echo. `supported_commands` in the hello's
      `player@v1_support` is what puts a connection on 10.x's legacy wire (9-byte audio header, fragments 2/3, hellos again
      after a re-handshake, pairing without `client/pair-init`); 9.1.1 rejects a hello without it, so no single hello
      suits both. The dialect is picked per connection from Noise message 1: only 10.x sends `psk_category` there, before
      our hello. 1.0: `psk_category` selects the PSK (a key held as another category is a miss, another server's record
      fails the handshake), hello without the player's commands and with `supported_pair_methods` as an object,
      `client/state` with `output_delay_ms` and `supported_commands` volume/mute/set_output_delay, `available` only once the
      clock filter converged, `set_output_delay` clamped to 0-5000, 13-byte audio header (`send_ahead` read past), type 1
      fragments, `client/pair-init` (`pairing_index`) before `client/pair-finalize`, `unauthorized` for a paired session
      asked to pair. Both: objects of inactive roles ignored, the controller's state dropped with its role, fragments
      reassembled (up to 1 MB), filter input in integer halves with `max_error <= 0` dropped, message 2 and the key swap
      under one lock, nothing else sent from a re-handshake's message 1 to the next activate (a gate under the send lock;
      10.2.1 flags it; a `client/state` held back goes after it), flac or pcm always listed (pcm added when
      `HASSMIC_SENDSPIN_CODECS` leaves both out; 10.2.1 flags it), WebSocket upgrades carrying `Origin` refused (403; spec
      #324). 10.2.1's differences from 9.1.1 as a client sees them: `docs/sendspin-digest.md` §0a. `tests/fake_ma_sendspin.py`: 34/34
      against aiosendspin 10.2.1 and 34/34 with `--legacy` against 9.1.1 (`build/aiosendspin-9.1.1`, hash-pinned wheel made by
      `--setup`, which `tests/run.py` runs), both servers strict (`allow_noncompliant_clients=False`), plus a delay command
      now; `CODEC=opus` and `CODEC=pcm` pass too. Not done: time sync in bursts of 8 (spec since 2026-10-21, after 10.2.1).
      Not exercised: Sendspin's fragments (the library fragments only beyond 65518 bytes; WebSocket continuation frames are,
      `make unit-ws`), a volume change during a re-handshake.
      Not yet against a real MA 2.10.8
      **In sync without a cut (2026-11-04, PR #113).** The Echo Show 5's output clock runs ~350 ppm slow against the
      system clock (its log: "nudged -170 frames" every 10 s, 2026-11-02): the frames skipped to catch up, up to 6 at one
      point, were a step in the waveform, a tick several times a second in quiet music. The PR resampled the whole 25 ms
      chunk instead (0.5 %, linear): no step, but the threshold loop stayed, a pitch blip of 8.6 cents for 25 ms every
      ~0.36 s. Now the rate follows the drift (`resample.c`): a PI servo (error averaged over 2 s, Kp 0.1/s, Ki
      Kp²/4, critically damped; 0.25 s and 0.2/s until the Show 5's log below; drift held to ±2000 ppm, rate to ±0.5 %) steers a stereo cubic (Catmull-Rom) resampler
      that carries its position and last frames across chunks; the error counts where the next frame out lies
      (`rs_lag`). The drift learnt is kept across snaps and streams, one per route (the Echo's speaker, a Bluetooth
      one: another clock). The Bluetooth sink (a phone playing here) resamples through it too (was linear). A model of the Show 5's queue (20 ms slots,
      polled every 5 ms, 5 ms of jitter) against the old loop, 180 s: the error's swing 5.3 → 2 ms, 0.5 % rate jumps
      6/s (even at 0 ppm: the noise crossed the 400 us threshold) → none, the rate's noise ~280 ppm rms below 1 Hz
      (0.5 cent); the drift is learnt within a minute (20 s the Show 5's way). The cubic: 1 kHz within rounding,
      8 kHz -32 dB under the sine (linear dips 8 kHz by 1.3 dB at half-frame phases). Log every 10 s: `rate +350 ppm
      (integral -350)` (the rate's mean over those 10 s; the integral's share, kept), and every snap past 20 ms as
      `resynced`. The drift learnt survives restarts and updates in `state/sendspin.drift` ("<Echo ppm> <Bluetooth
      ppm>", saved as the output closes and every 10 min, only once moved by 5 ppm). Ducking glides over 30 ms (Sendspin and the A2DP
      sink; a step at a block's edge clicked). `make unit-resample` (the resampler, a step changing per call as
      the sink's, the servo against the queue model at ±350, 0, -1500 ppm), `tests/fake_ma_sendspin.py` with `HASSMIC_FAKE_MUSIC_PPM=-500` (`audio_file.c`'s buffer
      drains that much slower): the tone's phase step 0.000 rad (the nudging: 0.232; limit 0.03, was 0.3), no resync.
      **On the Show 5 (2026-11-04, 2026.11.04.201339+7b3751a, real MA):** after 10 s `sync err -0.46 ms, rate +161 ppm
      (integral -63)`; but every stream's second chunk came 135-139 ms early, `resynced` (the old loop did the same,
      silently): 137 ms of silence after the stream's first 25 ms of music. AudioTrack takes its buffer's worth of the
      slots at once as it starts, which `s_queued_us` leaves out as a steady latency, and the first snap waited with
      nothing written until the chunk was 200 ms from due: the queue ran dry, AudioTrack emptied, and its next burst came
      after the chunk was timed. Now `music_prime_us()` (150 ms on Android, 0 on the mixer) primes a fresh output with
      silence and waits for the burst ("output primed with 150 ms of silence, N ms of it taken at once"), and the snap
      writes silence as it plays, 20 ms at a time (an Android slot each: prime and all, 150 ms fit the 8 without a
      wait), the error read again before each. And the -4.8 ms the second snap
      left had taken the integral from -127 to -328 ppm in 4 s: it is held for 5 s after every snap (`SERVO_HOLD_S`).
      `audio_file.c`'s `HASSMIC_FAKE_MUSIC_BURST_MS=137` (137 ms hidden at once as the output starts) reproduces it:
      without the prime `+137.0 ms off the schedule, resynced`, with it none; the test's tone is 8 s (learning after
      the hold: -54 ppm saved).
      **Then 10.5 min of real MA on the Show 5 (2026.11.04.205835+dd75395):** primed, 89 ms taken at once, no resync at
      all. Its clock is about right (the 350 ppm were the PR author's Show 5; this one's frame nudging said +16..+54
      ppm): the -328 saved by the jolt unlearnt in ~2.5 min, then the integral within ±18 ppm of 0, the 10 s mean error
      within ±0.3 ms. But the 0.25 s average of the error swung ±4..7 ms reading to reading (the queue read in slots
      that AudioTrack takes back in bursts: ~10 ms of noise a reading, chunks of ~96 ms), and at 0.2/s the rate wobbled
      ~800 ppm rms at about 1 Hz (1.4 cents; the old nudging ticked on the same swings). A model with that noise
      (15 min): averaged over 2 s at 0.1/s (Ki Kp²/4) the wobble is ~120 ppm rms, the true error 0.7 ms rms, the
      integral's spread 17 ppm (51), 350 ppm learnt in ~2 min, 3.4 ms off at worst meanwhile: now the gains. The unit
      model runs 6 min; the PC test learns -15 ppm in its 8 s. **At these gains, 11 min on the Show 5
      (2026.11.04.211845+4775064):** the 2 s error's sd 1.3 ms (±3.7 at most), the 10 s rate's sd 62 ppm, the integral
      within ±115 ppm (slow excursions: ~1.5 ms early for 30-60 s, twice, then back), mean drift ~+10 ppm. One resync,
      +24.3 ms 0.4 s into a stream that resumed 0.5 s after Music Assistant reconnected, its clock still ±5.33 ms
      (±0.1 after a minute): older builds snap the same. Still to see: the sink's resampler (no PC test reaches it)
      **The mixer's queue steered by its own count (2026-11-24, issue #225).** Two Echo 2s (radar) in one MA group
      drifted apart audibly over 46 min while both logged `sync err ±0.00 ms, rate +25 ppm`; pause/resume brought them
      back. On the mixer `music_queued_us` was a model only (written minus `CLOCK_MONOTONIC_RAW` at the nominal rate),
      blind to an output that drains at a rate of its own or stalls. Measured on biscuit (`MixerGetNumBytes` against
      the model, 48 kHz stereo silence written as sendspin.c does, the model held at 120 ms, 560 s): the count read
      51-125 ms against the model's 95-145, their difference -58..-68 ms at every 10 s reading with no trend, the
      mixer taking the stream at +0.05 ppm against `CLOCK_MONOTONIC_RAW` (least squares over 20 ms readings): the Dot
      2's output is the CPU's clock, exactly; radar is the same MT8163V and codec, so a rate of its own is unlikely
      there too, but stalls (xruns under load) or a path of its own are not ruled out, and nothing of radar was
      measured. Now `mixsteer.h` (audio_mixer.c's music, Bluetooth speaker and plugin streams; not Voip): the count
      minus the model is learnt 2 to 10 s after a stream's first write as its reference, then the model's t0 follows
      it with a 20 s time constant, at most 10 ms a second; readings at random 10-30 ms intervals (read every 20 ms
      on a 5 ms grid, the count's 10 ms steps biased the mean by 2-4 ms as a 25 ppm drift moved across them, in the
      unit test); a count that never moved while the reference was taken steers nothing.  `make unit-mixsteer`
      (12 seeds): an exact output moves < 1 ms in 30 min; ±25, +350, -1500 ppm followed within the 20 s lag (0.5,
      7, 30 ms) + 1; an 80 ms stall followed, a 500 ms one at 10 ms/s. On biscuit with the header (the probe steering
      as audio_mixer.c does, 850 s; a second probe beside it, 1490 s, drained at -0.01 ppm): the reference at 10.0 s,
      moved within -0.28..+0.32 ms all along, no trend. The
      log: Sendspin's 10 s line ends in `mixer %+.2f ms` (the model moved since the reference, on the mixer only),
      and `audio: music stream: the mixer counts -x ms against the model, its reference` at each stream's 10 s.
      Asked of the reporter: those two lines from both Echos while they drift.
      **The time exchange's pace by the clock's predicted error (2026-11-24, CI's flakes).** The next client/time came
      3 s later once `sqrt(poo)` (the offset's error now) was under 1 ms, with the drift known from a few exchanges
      200 ms apart: over the 3 s the prior grew to several ms (an unloaded PC run: 3.4 ms at the fourth exchange), and
      a reply the receive thread read late (half its delay in z, the same in e) was weighted by that prior: the clock
      moved by up to the prior's width.  CI's parallel run: `sendspin-9` learnt +6.9 ppm against an output 500 ppm
      slow (a ~3 ms shift in its last 3 s suffices: the integral learns from 5 s on), `sendspin` one resync of -104 ms
      (a 96 ms chunk dropped whole, 105 ms of tone missing; a player thread away longer than the queue gives the same
      line, which now says which: queued and the time since the last write).  Simulated (this filter, exchanges
      ±0.3-1.5 ms, one reply 50 ms late, 270 runs): 26 ms off at most, 12 at the 95th percentile; with the pace chosen
      by `tf_error_at` (the clock within 1/2/5 ms at the next exchange, else 200 ms) 1.2 ms, 14 exchanges in the first
      30 s instead of 11.  A move over 5 ms by one exchange is logged.
      Its first CI run after that (45464536456, sendspin-9) logged the -104's kind again: `-690.0 ms off the schedule,
      resynced (queued 116 ms, 82 ms since the last write)`, so not a player away, and before it `one time exchange
      moved the clock +843274.7 ms`: the filter's second sample, whose drift is `(z2 - z1) / dt`, came 40 us after the
      first (a stalled server answering two at once), a drift of +2300, then 16 % that passed `use_drift`'s test.
      Shown by holding the receive thread 250 ms before the first reply (both read back to back): resyncs of +40 and
      +56 ms in 2 of 6 players.  Now the drift's first estimate waits until it can be within 1 % (sd,
      `TF_INIT_DRIFT_SD`), each sample before weighed into the offset by its variance (`tf.base` the time it stands
      for): the same hold, no resync, the drift ~1e-5 four samples in; samples ±0.1 ms 200 ms apart start as before.
- [x] mDNS: init's `avahi-daemon` runs in SELinux domain `avahi-daemon`, which is denied read on `/data/misc/avahi/services`
      (so nothing was ever published, also not for Wyoming). `magiskpolicy` cannot parse a rule for a type with a hyphen →
      `boot.sh`/`run.sh` stop the init service and start avahi themselves in the `su` domain. Verified: answers queries from the PC.
      Host name is `linux.local` (system host name is `localhost`); HA connects by IP and follows the MAC in the TXT record
- [x] Push updates over Wi-Fi (`scripts/ota-push.sh <host>`), so TWRP is needed once per device only.
      `/system/hassmic/boot.sh` is now a stable bootstrap: runs `/data/local/hassmic/ota/current/main.sh` (root-owned, installed from a
      signed bundle) or the factory `main.sh`; an update that fails to start 3 times is skipped (`ota/tries`, reset after hassmic
      ran 60 s). Bundles: `src/tools/otatool.c` (pack + EdDSA sign on the PC with `secrets/update.key`; verify + unpack on the Echo as
      root with `/system/hassmic/update.pub`). hassmic (puffin) only receives on port 28929, pre-checks the signature and leaves a
      request; `ota_watch` in the firewall service re-verifies, installs, restarts the satellite service and re-execs itself.
      `/data/local/hassmic` is now root 755 (was 777), `state/` puffin 700. `tests/ota_push_test.sh`: good / foreign key / tampered /
      garbage. **On the device 2026-09-21:** bootstrap installed, two real pushes over Wi-Fi (`OK 0.3.0+…`, services back in ~10 s,
      previous version kept). The first push found two bugs, both fixed: unpacked directory was 0700 (root umask 077) so the
      daemon's user could not start hassmic, and the fallback did not cover a daemon crash loop (now: self-check as `puffin`
      before switching, and five quick exits → factory copy at once). Rollback tested with two signed, deliberately broken bundles:
      one that cannot run → refused at install, current version untouched, hassmic never stopped; one that passes the self-check
      and then exits → factory copy running again 26 s later, push port open, HA + MA reconnected; then the real version was
      pushed again over Wi-Fi
- [x] ESPHome API serves up to 4 clients at once (one thread each): replies to the asker, entity states to every state subscriber,
      voice assistant traffic to its one subscriber (first come, first served, like ESPHome firmware). Test with two `aioesphomeapi` clients
- [x] Diagnostics in Home Assistant: SoC temperature (thermal zone `mtktscpu`, 44 °C idle) and CPU usage (`/proc/stat` delta) as
      sensor entities, diagnostic and disabled by default, pushed every 30 s to state subscribers. Other zones on the SoC:
      `skin_virtual`, `case_virtual`, `wifi_temp`, `therm0..3_s`; load average sits around 6 with hassmic at ~8 % CPU (Amazon's
      daemons make the rest)
- [x] Mute sounds: the ESPHome satellites play theirs from the device firmware, Home Assistant sends nothing for it, and hassmic
      only set the red ring. Now Amazon's own `state_privacy_mode_on/off.wav` (48 kHz stereo, on the system image under
      `/system/local/share/earcon/base/`) play on the `Earcon` stream when the effective mute changes: hardware button always,
      HA switch once the satellite runs (not when the saved setting is restored at start). The "Wake sound" switch silences them too
- [x] Log: `boot.log` rotated by `boot.sh` at 1 MB (copy + truncate, because several long-lived processes append to it; one old
      part kept as `boot.log.1`); `ledctrl` / `audio_manager_set_prop` stdout no longer logged (two lines per LED change before)
- [x] Bluetooth proxy (2026-09-24, `src/hassmic/ble.c`): no kernel Bluetooth stack (no BlueZ, no HCI sockets); the MT8516's combo
      chip is `/dev/stpbt` (MediaTek WMT, H4 framing, `bluetooth:net_bt_stack 0660`), driven by Amazon's `btmanagerd`
      (`ro.btstack=blueangel`, started on `audio_mixer.init=true`). The node opens a second time beside `btmanagerd` without
      complaint, so both would lose events: `alexa-off.sh` stops it and hassmic waits for `init.svc.btmanagerd` to leave
      `running`. Controller: HCI 4.2 (version 8), address = `/proc/idme/bt_mac_addr`. hassmic resets it, scans while an API
      client is subscribed and forwards raw advertisements (feature flags 97 = passive scan, raw advertisements, scanner
      state and mode; HA sets passive mode itself). Measured (10 MB adb pull over Wi-Fi during active scanning): no scan
      4.3 MB/s, 30 ms window / 320 ms 3.8, 80/160 3.1, continuous 0.6–1.6; advertisements received were about the same
      (~240/s), so ESPHome's Wi-Fi default 30/320 it is. ~2700 advertisements from 29 devices in 15 s. A daemon killed while
      scanning leaves the chip scanning: startup drains for at most 300 ms, resets, resyncs the H4 stream.
      Connections (same day): GATT client in `ble.c`, feature flags 103 (+ active connections, remote caching: HA caches
      the database and writes CCCDs itself), 3 slots, scanning paused while a connection is set up. Controller: LE ACL
      32 x 251 bytes. Checked with aioesphomeapi against two SteamVR base stations (MTU 23: discovery of 6 services in
      1.3 s, 64-byte value by Read Blob, both connected at once, CCCD write + read back) and a BlueZ peripheral on the PC
      (MTU 517, 500-byte write + read back, 505-byte notification reassembled from 251-byte ACL packets, indications,
      write without response); an absent address fails after 20 s with error 8. Not exercised: prepared writes (needs a
      device with a small MTU and a >20-byte write). Not done: connection parameter requests from HA.
      `BTSinkPlayer` still runs idle
- [x] Bluetooth pairing (2026-09-24, `ble.c` + `ble_crypto.c`): SMP initiator, Just Works, feature flags 111 (+ PAIRING).
      AES-128 / AES-CMAC / f4 f5 f6 c1 s1 ah in software, checked against FIPS-197, RFC 4493 and the spec's sample data
      (`make unit`). LE Secure Connections with the controller's P-256 (supported commands octet 34 bits 1-2: present).
      **Controller quirk:** MediaTek returns its P-256 public key and the DHKey most significant octet first, and wants
      the peer key that way too (spec: least significant first). Found because only the byte-reversed key was on the
      curve and BlueZ refused ours with "unspecified"; converted at the HCI boundary. Bonds in `state/ble_bonds` (0600);
      IRK kept to recognise devices behind private addresses. On reconnect the link is encrypted with the bond, but only
      once the device has sent its first packet: Start Encryption straight after the connection complete killed the link
      (0x3e). A bonded BlueZ peripheral refuses our MTU request until encrypted (asked again afterwards) and runs its own
      exchange first, then refuses ours (its value is kept). Checked against a BlueZ peripheral with an encrypt-read
      characteristic: insufficient encryption -> pair (LE SC) -> read ok -> 8/8 reconnects read with the stored bond ->
      unpair; bonds cleaned up on both sides. Not exercised on air: legacy pairing (BlueZ on the PC always takes Secure
      Connections; `btmgmt sc off` needs root), key sizes below 16
- [x] Bluetooth speaker (2026-09-24, `a2dp.c` + `sbc.c`): A2DP sink on BR/EDR beside the LE proxy, same controller thread
      (`hci.h`: a2dp.c gets the non-LE events and ACL links, sends its commands from `upkeep()`). BR/EDR buffers apart
      from LE: 8 x 1021 (READ_BUFFER). Class 0x240414, EIR with name + AudioSink UUID, SSP NoInputNoOutput / PIN 0000,
      both only inside the pairing window (HA switch "Bluetooth pairing", 120 s, closes after one pairing; the ring runs
      `scone-setup` meanwhile: stock "discovery-in-progress", same frames as the unlisted `btpair-setup`); page scan
      only once a key exists. SDP: one A2DP sink 1.3 record. AVDTP: one SBC SEP, 44.1/48 kHz, bitpool 2..53, delay
      reporting (reports 280 ms). SBC decoder written from the spec (float synthesis); checked against libsbc's `sbcdec`
      in every mode sbcenc offers (`tests/unit/sbc_ref.sh`, part of `make unit`): ~80 dB, <= 9 LSB apart, which is
      libsbc's own fixed-point rounding. Checked on air with BlueZ/PipeWire on the PC: pair, 48 kHz joint stereo
      bitpool 53, 3 min without an underrun with LE scanning on, reconnect with the stored key, pairing off; music
      heard by the user. **micRaw is no proof of playback**: a 6000-amplitude mixer tone at volume 60 moves its rms
      from ~6 to ~20 only; the early "+22 dB in micRaw" checks passed on a sink PipeWire had at 25 % (-36 dB). The
      minute log line now carries the peak level written to the mixer instead. Jitter buffer 150 ms (settles at ~130 ms, first minute
      nudged ~3700 frames, then none), mixer 60 ms. hassmic 6 % CPU while streaming. Not done: refusing an unknown device on air (no second source at hand), phones (only BlueZ)
- [x] Bluetooth speaker codecs (2026-09-24, `a2dp_codecs.c`): stock `bluetooth.default.so` (Fluoride) is SBC only
      (`A2D_BldSbcInfo` / `A2D_ParsSbcInfo`, nothing else). One AVDTP endpoint per codec now, the source picks:
      SBC; AAC (MPEG-2/4 LC, 44.1/48 kHz, VBR <= 320 kbit/s) through the firmware's `libavcodec.so`, FFmpeg 4
      (`avcodec_version` 58, `aac_latm` built in; dlopen, AVFrame/AVPacket offsets of FFmpeg 4 on 32-bit ARM, packet
      layout checked at start), payload = LATM with in-band config, LOAS header put in front for FFmpeg; aptX (raw, no
      RTP) and aptX HD (RTP) through vendored libfreeaptx 0.2.2; Google's A2DP Opus (vendor 0xe0/0x0001, RTP + frame
      count byte) through the firmware's libopus. Formats as PipeWire's `spa/plugins/bluez5` codecs send them.
      `make unit`: aptX / aptX HD / Opus glue with encoded 1 kHz tones (level +-0.02 dB). On air with PipeWire on the
      PC, each codec in turn (profiles a2dp-sink-sbc / -sbc_xq / -aac / -aptx / aptX HD / -opus_g): 880 Hz at
      amplitude 10000 reaches the mixer at peak 10064 / 10097 / 10257 / 11626 / 10995 / 10969, user heard them; hassmic
      6-15 % CPU whatever the codec (AAC 6-12 %). Switching the codec makes PipeWire drop and recreate the sink:
      players fall back to the default sink.
      Jitter buffer now primed with the mixer's share too (150 + 60 ms): before, the mixer took 60 ms at once and the
      drift control duplicated ~3000+ frames per start; now +11 frames in 3 min of AAC. Not done: aptX LL, LDAC
      (no decoder; would also crowd Wi-Fi), HE-AAC
- [x] Bluetooth on the Echo 2 (radar, 2026-10-10): it installed with `-B` ("until tried"), and HA still listed the
      Bluetooth entities, since `ble_present()` only checked for `/dev/stpbt`: the "Bluetooth pairing" switch fell back
      off at once, no thread took the request. `ble_present()` is now false under `-B`, and radar installs without it.
      Tried on the kitchen Echo: controller ready (4C:EF:C0:8E:D2:3F, ACL 4 x 1021, pairing: legacy only, the LE 4.0
      fallback as on biscuit), a Pixel 10 Pro XL paired (key type 4) and picked aptX HD with delay reporting, AVRCP up,
      the "connected" announcement spoken, 48 kHz stream 7 s: longest packet gap 35 ms, ran dry 0 times.
- [x] Speaker gain (issue #19, 2026-10-11, `spkgain.c`, setting `speaker_gain`, page only): Echo Dot 2 users find it
      quieter than they like at volume 100, and digital gain is spent (the HAL's stream_volume is 1.0 at 100, 0.398 at
      50). Codec TLV320AIC32x4 at 2-0018; `HP Driver Gain Volume` (ctl 62, 2 channels, 0..35 = -6..+29 dB in 1 dB) feeds
      the speaker amplifier; `Ext_Amp_Gain` (6..24 dB) does nothing for the speaker (EchoMuse issue 630). The HAL
      (`audio.primary.mt8163_headless.so`, `/system/etc/audio_device.xml`) sets 0 in its init sequence, then 6 in
      `ext_speaker_output`, 11 in `ext_headphone_output` (3.5 mm jack); radar's file has the same values, checkers'
      (RT5616) has nothing alike. Donut's (`/system/vendor/etc/audio_device.xml`, MediaTek's generic one, naming
      controls this card does not have) and its `mixer_paths.xml` set no analog gain, but its amplifier has one: below.
      Who writes it, on the Dot 2 with 12 set by hand: nothing while idle (20 s), during and after a mixer TTS stream
      (Standby/open cycles: the HAL logs `mDacOn=1`, the path is not re-applied), MainVolume/TTSVolume 50 -> 40 -> 50:
      stays. `stop mixer; start mixer`: init 0, path 6 (logcat `ApplyDeviceTurnonSequenceByName ext_speaker_output`),
      so at every boot and mixer restart, and per the XML on a jack change. hassmic (puffin, group audio) opens
      `/dev/snd/controlC0` (system:audio 0660, context su) itself: no root. Trial build on the Dot 2: probe found the
      control 0..35; +6 dB from the page -> 12; `tinymix ... 6` (as the HAL) back to 12 before the next tinymix ran
      (control event); 11 left alone, 6 after it -> 12; mixer restarted: HAL wrote 6 at 09:17:55.570, hassmic 12 at
      .586 (16 ms); restart with speaker_gain=6 in state/config and the control at 6 -> 12 at start; +3, +12, +0 ->
      9, 18, 6. Not measured: loudness or distortion (the Echo's mics were muted by the button, so no micRaw; nobody
      listened). Range +0..+12 dB: reports are +6..+7 clean at full volume (issue #19), +9 and +14 fine, +29 clean at
      half volume on one white Dot 2 and far too loud on a black one (EchoMuse 630). Not exported: speakers differ.
      Found on the way: `run.sh` starts avahi-daemon as hassmic's child (`&` before `exec runas`), and with SIGCHLD
      ignored hassmic's first waitpid then blocks until avahi exits: the trial run hung before the settings page until
      avahi was killed. Installed Echos are not affected (main.sh starts avahi).
      Echo Dot 3 (donut, echo-dot-3-dd7b93, 2026-10-11): idme board_id 0160001400020018, i2c 2-0044 bound to
      `tas2770` (so an EVT..HVT board of the DTBs, not Proto's TLV320AIC32x4), mics on two TLV320AIC3101 (0-0018,
      0-001a). Card 0 `mt-snd-card`, 229 controls; the amplifier's two, decoded from the kernel's soc_mixer_control and
      TLV tables (kernel of boot.img): `DAC Playback Volume` ctl 104, reg 0x03 shift 0, 0..20, TLV 11.00 dB
      + 0.5 dB a step: TAS2770 AMP_LEVEL, 11..21 dBV full-scale output; and `PCM Playback Volume` ctl 105, reg 0x05,
      0..255 inverted, TLV -127.5 dB + 0.5: the amplifier's digital volume, 255 = 0 dB. The MT8167 codec's own
      (`Audio Amp`/`Voice Amp Playback Volume`, PGAs) drive the 3.5 mm jack only. Stock values: DAC 16 (19 dBV, also
      what the hardware held: regmap debugfs with cache_bypass, reg 03 = 0x10), PCM 255. The driver logs every register
      write to dmesg (`tas2770_codec_write`), so who writes what is plain: nobody writes reg 0x03 (no firmware file
      names the control; idle, a mixplay stream, `stop mixer; start mixer` (it reads it), volume 60 -> 70 -> 60 by
      the keys: none). `PCM Playback Volume` is mixer_paths.xml's: 255 in `normal-playback speaker`, 0 (reg 0xff, mute)
      in `normal-playback headphone`, put back to 255 when the stream stops. So the headroom is DAC 16 -> 20: +2 dB,
      0.5 dB steps (board field `speaker_gain_steps` 2; the page's top comes from the control, `spkgain_max()`); none
      digital. 21 dBV is 15.9 V peak, above the 15 V adapter's: if that is the amplifier's supply (not measured),
      full-scale samples clip by a fraction of a dB at the top. Trial build on the Dot 3 (binary in
      /data/local/hassmic, the installed satellite around it): probe `"DAC Playback Volume" 0..20, stock 16`;
      speaker_gain=2 in state/config -> 20 at start; `tinymix ... 16` -> hassmic's 20 0.5 ms later (dmesg); 18 left
      alone over a 10 s poll, 16 after it -> 20; mixer restarted, a stream played, volume keys: 20 throughout (hardware
      read 0x14); page: max 2, +1 -> 18, +3 refused, +0 -> 16, +2 -> 20. Not measured: loudness. This Echo reports
      a plug in its 3.5 mm jack (`/sys/class/switch/h2w` 1: the HAL takes the headphone path, HPOUT Mux AUDIO_AMP, and
      mutes the TAS2770), so its speaker was silent throughout.
- [x] AVRCP + one music source at a time (2026-09-24, `a2dp.c`, `main.c` `core_music`): SDP records AVRCP 1.5 target
      (category 2) and controller over AVCTP 1.4; target answers UNIT/SUBUNIT INFO, GetCapabilities (company, events:
      volume changed only), RegisterNotification(volume) with INTERIM / CHANGED, SetAbsoluteVolume (0..127 <-> 0..100 %,
      no CHANGED back for the device's own change); controller sends PLAY / PAUSE pass-through (press + release).
      BlueZ opened AVCTP on one connect out of three: we open it ourselves 2 s after AVDTP signalling when the device
      has not (outgoing L2CAP connection, only for AVCTP). Checked with BlueZ/PipeWire: volume Echo -> PC (30 % shows as
      30 %) and PC -> Echo while streaming (50 %, 60 %); PipeWire sends nothing while the sink is idle; transport
      Volume 57 -> Echo 45 %. Action button while streaming: pause accepted, second press play accepted (a device may
      stream silence after pausing, so the second press resumes). Whether a phone's player really pauses: not seen
      (no phone; the PC has no MPRIS bridge). Arbitration in `core_music`: Bluetooth start -> `sendspin_pause()`
      (controller command to the group; a Sendspin client cannot see the group's members, MA sets no group name, a
      leader's group ID does not change when others join, so "only when alone" is impossible); Sendspin start ->
      AVRCP pause, or without AVRCP the Bluetooth audio is dropped until Sendspin stops or the device starts again.
      Sendspin <-> Bluetooth: checked by the user with Music Assistant and a Pixel, both directions work
- [x] Bluetooth speaker on a real phone (2026-09-24, Pixel 10 Pro XL, Android 17; its logcat over adb):
      **Opus not offered**: Android uses A2DP Opus only as its low-latency codec (`btif_av_source_set_low_latency_codec`:
      Opus priority highest when a stream starts with `is_low_latency=true`, -1 otherwise). The Pixel alternated both on
      every stream start (`StartRequest: is_low_latency=true/false`; the audio HAL lists LOW_LATENCY and FREE, the
      output then recommends FREE only): SET_CONFIGURATION Opus, OPEN, START, CLOSE before a single packet, then aptX HD
      the same way, forever, silence. Not the Echo's doing as far as its log shows; the decoder is fine (PipeWire's
      opus_g plays). Endpoint kept in `a2dp_codecs.c`, not offered (`never`). Untested idea: the Echo reports 280 ms
      of delay, maybe Android gives up low latency because of that.
      **Volume dropouts**: SetAbsoluteVolume ran `core_set_volume` on the controller thread (forks audio_manager_set_prop
      and ledctrl, takes core_lock): every slider move stalled the ACL reader, the jitter buffer ran dry. Now a
      volume thread applies it (latest wins), and the volume is read once at start instead of under core_lock.
      **Stutter with aptX HD (576 kbit/s)**: the Pixel's own counters (`dumpsys bluetooth_manager`, TxQueue) showed
      packets dropped at the phone (140, up to 28 in a row) while LE scanning ran. A/B over 3 min each, same stream:
      scanning paused 0 dropped / 1 dry-out, passive scanning 28 dropped / 3 dry-outs. LE scanning now pauses while
      A2DP streams (`a2dp_streaming()` in ble.c's scan decision; HA sees the scanner idle meanwhile).
      **Drift**: dropping / repeating single frames against the buffer level ran continuously after refill bursts
      (-6600 frames/min, heard as roughness). Now linear resampling at a ratio = slow drift estimate (+-1 %) + level
      error x 2e-5/ms: 4 min at 149-154 ms buffer, no dry-out, 0 dropped at the phone, the Pixel measured -261..-1072 ppm.
      The minute log line carries buffer level, clock estimate, peak level, longest packet gap and dry-outs.
      First aptX HD attempts failed because Opus was offered; the Opus loop took aptX HD with it
- [x] Bluetooth connect announcements (2026-09-24, heard on the device with the Pixel): stock Alexa chimed and said "Now
      connected to <name>". Chime: `state_bluetooth_connected.mp3` / `_disconnected.mp3` from the earcon directory. Name:
      HCI Remote Name Request on every ACL connection. Announced once the link has opened AVDTP signalling and the name is
      in (success or failure); "Disconnected from" when an announced link goes. No TTS engine on the image (no pico/svox/
      flite libraries), so the words are Home Assistant's: HomeassistantActionRequest (34/35) `assist_satellite.announce`,
      `preannounce: {{ false }}` (plain data arrives as strings, the schema rejects "false"), entity found by a template over our Wi-Fi MAC in the device registry's connections (entity ids
      can be renamed); the phone's name travels as plain data, never through the template. Needs HA's "Allow the device to
      perform Home Assistant actions". Checked on the PC: aioesphomeapi decodes the request (name with quotes and braces
      intact), the template renders to the satellite in a Jinja sandbox with mocked registry functions. Switch "Bluetooth
      announcements" (config), 6th field in `state/settings` (5-field files load with it on). On the device: a Pixel
      "disconnecting" in its settings closes AVDTP + AVRCP but keeps the ACL link, so the announcement follows AVDTP. HA
      resolved the template to `assist_satellite.echo_dot_assist_satellite`; connect and disconnect both spoken. A reconnect
      during "Disconnected from" got SatelliteBusyError from HA: requests now go one at a time, latest wins: 1 s after
      the previous announcement ended (HA still refuses in the instant after our "finished", its announce call has not
      unwound yet), or 15 s after a request that never played; dropped after 30 s. Checked on air by toggling the
      Pixel's connection quickly: first sentence, then the one for the latest state
- [x] Bluetooth announcement language (2026-09-24): the words were English whatever the satellite's pipeline speaks.
      Following the pipeline's language automatically is not possible: HA's esphome assist_satellite sends no language
      in any pipeline event (STT_END text, INTENT_END conversation id/speech, TTS_END url only), TTS URLs are random
      tokens (`/api/tts_proxy/<token_urlsafe(16)>.<ext>`), the pipeline select's state is the pipeline name only,
      `assist_pipeline` registers no actions (websocket only, needs a user token) and templates cannot read pipeline
      settings or `hass.config.language` (checked in HA `dev` source). So a select "Bluetooth announcement language"
      (config, only with Bluetooth), 12 languages shown by native name, whole sentences per language (cases and
      articles differ between "connected to" and "disconnected from", and for an unnamed device). 8th field in
      `state/settings` as the language code, so the list can grow; older files load as English. Host test covers
      persistence (the select only exists with a Bluetooth controller). On the device: select listed in HA, switched de / es,
      Pixel connect and disconnect spoken as "Verbunden mit" / "Getrennt von" and "Conectado a" / "Desconectado de"
- [x] Do not disturb (2026-09-24): the Alexa app's "Do Not Disturb" (shown as "Focus mode" in the Alexa app we saw) pulsed
      the ring purple once. Switch "Do not disturb" (no entity category: a main control like Mute), 7th field in
      `state/settings` (older files load with it off). While on, VoiceAssistantAnnounceRequest is answered with
      AnnounceFinished success=false and nothing is fetched, except while our own Bluetooth request is out
      (`bt_asked_ms`). Replies, `play_media`, timers and music are left alone. LED: stock `do_not_disturb.animation`
      (layer 2 in `layer_config_common.json`, purple 0x0A0014 → 0x5200A5 → off over about 2 s, nothing after its `loop`
      marker), set when switched on while a client is connected, unset 2.5 s later. No DND earcon on the image
      (`uxeventd` names `do-not-disturb-enable-earcon`, no file in `earcon/base`). Host test covers switch, persistence,
      the dropped announcement and playback after switching off. On the device (2026-09-24): pulse seen, announcement dropped
- [x] Equalizer (2026-09-24): stock path found in the firmware: the Alexa app's bands go PuffinApp (`EqualizerLipcHandler` in
      `libReggaeDevice.so`) → LIPC `com.doppler.lasp` string property `LASP_CMD_SET_USER_EQ_INFO` → `mixer`'s `libasp` user EQ
      (`ASP/UserEq`, `AUDIOALG: setUserEq`). JSON `{"bands":[{"name":"BASS","level":N},{"name":"MIDRANGE",...},{"name":"TREBLE",...}]}`,
      whole dB steps clamped to -6..+6 by the mixer (12 → 6); also `LASP_CMD_ADJUST_USER_EQ_INFO` (`levelDelta`, `levelDirection`),
      `LASP_CMD_RESET_USER_EQ`, read back with `LASP_CMD_GET_USER_EQ_INFO`. Kept by the mixer in `/data/misc/audio/audioCtrl.cfg`
      (not the `userEq.cfg` named in `libasp`). Works with PuffinApp stopped and as `puffin` with hassmic's groups: hassmic runs
      `lipc-set-prop` like `audio_manager_set_prop`, reads the bands once at first use and caches them. Three number entities
      "Equalizer bass / mid / treble" (named so they sort together: HA lists a device's controls alphabetically and
      has no custom groups; sliders, dB, no entity category), ESPHome only. Listening test with pink noise on the device, 3.5 mm
      line-out to external speakers: +6/-6 and -6/+6 audible on both the Music and the TTS stream. Set from an API client on the
      device: mixer reads back the values. Not done: survives a reboot (only by the file), the stock `equalizer-change` ring animation
- [~] Settings page (2026-10-06, asked: fewer entities in HA, features still there, no CLI, simple and secure). Served
      by hassmic on TCP 28931 (inside the firewall's range), files of `web/` gzip'd into the binary. Login by approval:
      the browser's X25519 key waits up to 60 s for a press of the action button (ring `authenticated_setup_mode`, on
      all three models), a second browser asking meanwhile refuses both; approved keys in `state/web_clients`. Requests
      signed (BLAKE2b-128 keyed with K = BLAKE2b(X25519) over method, path, counter, body); counter per browser, each taken
      once (a window of 64: the page's calls cross on the way), the highest on disk for writes. Plain HTTP, so no secrets in answers. `crypto.subtle` is missing on plain-HTTP pages: `web/crypto.js`
      has X25519 (after TweetNaCl) and BLAKE2b (BigInt), 20 + 262 cases equal to Python's. Settings by name
      (`settings.c`, `state/config`, old positional file moved once; loaded at start for Wyoming too). Phases: (1) done:
      page, login, status warnings, settings, export/import, revoke; host test `fake_web.py` (23 checks) and the real
      page in jsdom against the host build (login, set, no errors). (2) done: features (arbitration, sound, whisper,
      Wi-Fi motion, Bluetooth audio, Bluetooth speaker): their entities only while on (`listed()` gates list and
      states); a switch closes the HA links, HA re-lists on reconnect and deletes what is gone from the registry
      (`entity.py` `async_static_info_updated` -> `entry_data.async_remove_entities`, checked in HA dev). Lean core
      (user's pick): media player, mute, DND, wake sound, LEDs + illuminance, EQ, firmware, Sendspin token (a secret,
      never on the page). Page-only: mic level, noise reduction, BT announcements + language, update channel, adb (a
      press of its own), Sendspin unpaired, diagnostics (`diag.c`). Bluetooth speaker defaults to on where a speaker
      played before (first `state/config`); the volume-key pairing switches arbitration on through the settings.
      `main.sh` reads `wifi_motion=on` from `state/config` for the module (it read field 13 of the old file). Tests
      reworked onto `tests/webclient.py`: fake_web 35, fake_ha_esphome 97, fake_ha_update 21, fake_ha_arbitration 31. (3) done: arbitration card (`arb_status_json`: network, members with name + IP from
      signed beacons via `recvfrom`, others as none / younger / older with how long; warning when HA does not show our
      handoff entity), Echos card (heard ones + added by address, `host:port` too; a login each with its own button,
      settings that differ, copy one or all). Checked in jsdom with two host builds (log in to B from A's page, 1
      setting differs, copied, B's state/config has it; arbitration card shows B in a second network) and in
      fake_ha_arbitration / fake_web (status JSON, CORS preflight). (4) done: presets: `scripts/setup.sh --preset <export>` or asked
      at the install step, checked as name=value lines, pushed to `state/preset` (daemon user's, 600), hassmic
      restarted; it applies the file once at start like an import (unknown lines logged) and keeps it as
      `preset.applied`; fake_web checks it, `setup.sh --dry-run --preset` walks it. Not done: on the device (the ring
      animation, the press)
- [x] Settings page: names and a way past the menu (2026-12-25). axe found seven switches without a name: six sounds, "Only what
      runs on this Echo"; the development flag's had none either. "Skip to content" (index.html `#skip`) moves the focus to
      `<main>` and leaves the address alone, which `route()` reads. Checked with axe and by keyboard in Chrome, not with
      a screen reader.
- [x] The pairing hold by the clock (2026-12-25). Both volume keys held 2 s did nothing on an Echo Show 8 1st gen (crown).
      buttons.c looked at the time only when a key event came, so without repeats never during the hold; the reader's
      other holds go by the clock already, and this one does now. With it the Show 8 paired with an Echo 2. That its keys
      do not repeat is inferred from this, not measured (getevent). Test: `unit-buttons`, held 2.3 s without repeats.
- [x] Settings page: text contrast (2026-12-25). axe over the twelve pages, 1200 and 390 px: `--faint` had 2.7 to 3.1:1
      in the light theme and 3.5 to 4.4:1 in the dark one, `--accent` on `--accent-soft` 4.49:1; WCAG AA asks for 4.5:1.
      Both take the nearest tone that has it on every background text sits on; `unit-web_contrast` holds the colours to
      it. The light theme's `--muted` went from #5b6876 to #4d5966 with it: `--faint` had come within 1.08:1 of it, now
      1.35:1 (dark: 1.31:1). Not covered: text dimmed by opacity (an Echo that does not answer, in the list under the name).
- [~] Wake word arbitration between Echos (2026-09-25), stock's ESP ("Echo Spatial Perception", decided in Amazon's cloud)
      on the LAN, `arb.c`. Home Assistant alone only has first-come: `assist_pipeline/run.py` `accept_wake_word` drops a
      second wake-up with the same phrase within `WAKE_WORD_COOLDOWN` = 2 s (we send `wake_word_phrase` "Alexa") with error
      `duplicate_wake_up_detected`; that error is now a quiet finish, not the error ring. Round: score = SNR of the keyword
      (Pryon `beginSampleIndex`..`endSampleIndex`, same index space as `wake_feed`) against 0.5 s ending 0.1 s before it, on
      a 4 s ring of the micAsr stream; claim broadcast twice, decision 200 ms later, lookback 1 s, prio 2 while not idle or
      ringing, winner broadcasts "answers" for late detections; the window's audio is streamed from the ring. No peers: no
      wait. Network: shared key, MAC + counter (reserved in blocks of 4096 in `state/arbitration`). Joining, first way
      (entity lookup: HA showed each Echo's public key on an "Arbitration ID" text sensor, peers read it with
      SubscribeHomeAssistantStateResponse `once`) dropped the same day: HA derives entity ids from the device name the
      user gave it (the installed Echo's was `sensor.julian_echo_dot_arbitration_id`), and a diagnostic entity can be
      disabled. Now: a member hands K to an Echo outside its network (or in a younger one) as a HomeassistantActionRequest
      for `esphome.<node>_arbitration_key`, the receiver's own user action (ListEntitiesServicesResponse; HA names it
      `build_service_name`: `device_info.name` with `-`→`_`, i.e. the node name the Echo reports, not the HA device name),
      which HA delivers as ExecuteServiceRequest over the receiver's keyed link only (accepted only from a client with
      the device key). Sender needs "Allow the device to perform Home Assistant actions" (else HA's
      `service_calls_not_allowed` repair; checked in HA `dev`). K sealed with XChaCha20-Poly1305 under BLAKE2b(X25519(sender,
      receiver's beacon key), both keys, network id), so HA's traces and logbook never hold it readable. No
      network after 5 s: create; two networks merge into the lower id. UDP 28930 broadcast (stock `firewall.sh` admits UDP
      16384-32767 inbound). Under qemu with the stock model and `testdata/alexa_espeak.raw`: detection 2400 samples (150 ms)
      after `end`, keyword -22 dBFS, score 68 dB after silence, 2 dB right behind other speech.
      Host test (`tests/fake_ha_arbitration.py`, fake HA routing actions as its esphome manager does; 3/3 runs): merge
      through HA, K not readable in what HA carried, better score answers alone, prio, different keywords both answer,
      duplicate error quiet, forged beacons (unknown name, a real Echo's name with another key, fake older network) and a
      forged claim change nothing, leave wipes the key, create after 5 s, no key without the actions option, join once allowed.
      Joining without the actions option (2026-10-05): HA gates only action calls; devices fire `esphome.*` events and
      request any entity's state without it (`components/esphome/manager.py` dev: `async_on_service_call` is_event
      branch, `async_on_state_subscription`/`async_on_state_request` unchecked). The entity lookup of 09-25 comes back
      without the guessing: every Echo shows "HMA1 <pub>" on the diagnostic text sensor "Arbitration handoff", asks HA
      (SubscribeHomeAssistantStateResponse `once`: no tracker piles up in HA, and no "old_state None" gap for new
      entities) for `sensor.<node>_arbitration_handoff`, `_2`, `_3` (and one further each time HA answers for the last
      with anything but its key: another device of that name, "unavailable" if it is off; asking only the next one, so
      linear; at most as many as hosts in the subnet: no more Echos of a name can share a broadcast group) until one shows
      its own key, and broadcasts that id
      (`T_ENTITY`, ignored by older Echos). A member asks HA for a newcomer's named entity every 3 s and offers K
      ("<net> <to> <sealed K>", 224 chars, HA's limit 255) on its own entity only once HA shows the beacon key there; the
      newcomer polls members' entities and takes an offer addressed to it. No confirmed entity after 20 s: the action as
      before (so owners without the option see no repair when the entities work). Third way without HA: Volume up +
      Volume down held 2 s (stock gives the combo no meaning; acebuttond owns the 5 s/21 s action holds) = 2 min
      pairing: `T_PAIR` every 1 s, a member hands `T_GIVE` (3 copies, 500 ms apart) 2 s after its press if exactly one
      Echo outside its network asked since 2 min before, and none of an older network is pairing (it gives instead); two =
      refused; taking a key any way ends the window (found by the test: a newcomer that joined through the entity
      mid-window then handed K to a forged request it had recorded). An offer not taken by the next push (30 s) goes
      through the action too. Limit: a LAN attacker who keeps asking gets the key of an Echo pressed while alone in its
      own network. Tap on start, BT connected/disconnected sound for the result. Host test: merge through the entities with actions refused (K not in the states HA saw, offer taken
      down after), a forged `T_ENTITY` naming a real Echo's entity gets no offer, the action after 20 s with neither,
      pairing joins, a second requester refuses it, a forged give does not open, entities back = join without permission,
      action path still joins. Not done: on the device (whether HA really names the entity `sensor.<node>_…` on a fresh
      adoption; the combo under acebuttond; the sounds)
      Not done: on the device with two Echos (score separation at distance, whether the micAsr stream's gain control
      flattens it, claim delay over Wi-Fi with power save)
- [x] Wake word select (2026-09-25): VoiceAssistantConfigurationResponse had "alexa" hard-coded since the ESPHome API
      went in (and VA_SET_CONFIG was ignored), so HA never showed the model `-m` loaded; the request phrase was "Alexa"
      too. Now: stock ALEXA + every `<models>/<keyword>-<lang>/pryon.manifest` offered (name from the folder), HA's pick in
      `state/wake_word`, loaded live in the capture thread (`wake_close` + `wake_open`; under qemu with the stock library
      and echo-de: ECHO detected right after the switch, sample index continuous), phrase = the active name.
      Arbitration compares only claims with the same keyword (BLAKE2b of the lower-case name in the claim).
- [~] micAsr stall (2026-09-25, installed Echo): after hours, every MixerGetBufRec returned NULL, logcat
      `Mixer_DataTrans:InCapture-GetReadBuff:reason=EmptyQueueHungUp` for our stream (plus Minerva metric errors: logd at
      23 % CPU), wake word and capture dump dead, buttons fine; restarting hassmic fixed it (mixer itself untouched,
      started before hassmic). Now 3 empty reads in a row (up to 1.5 s each) reopen the stream. Not seen again yet: the
      fix is untested against the real fault
- [x] Revert procedure tested 2026-09-21: `install-system.sh --uninstall` leaves no trace on `/system` (`/sepolicy` md5 back to the pre-hassmic
      value, stock Alexa + `uxeventd` + `otad` run again, no egress lock: only the VLAN protects then); reinstall brings everything back, and
      `/data/local/hassmic/state` (Sendspin identity, pairing record, settings) survives both. `alexa-on.sh` (no reboot) still untested
- [~] Multi-model layout (2026-09-28): model-specific parts moved to `devices/donut/` (`device.mk`, `board.c` behind
      `src/hassmic/board.h`, `device.conf`, `hassmic.rc`, `sepolicy.rules`); `DEVICE` selects (default donut), outputs in
      `build/<codename>/`, firmware in `firmware/<codename>/`. Device scripts read `device.conf` next to them (bundles and
      `/system/hassmic` carry it); PC adb scripts detect the model via `ro.product.device` and install refuses another
      firmware than `FIRMWARE_ID`; `main.sh` refuses bundles for another product. Firewall still goes up without
      `device.conf`. PC: build clean, unit + all protocol tests, qemu Wyoming test and OTA test pass. Not done: push
      update and `install-system.sh` on the Echo with the new scripts
- [~] Mic gain (2026-09-29, user report: quiet speech misrecognised or cut off, fine on a Voice PE and on stock): HA ignored
      our three mic settings all along. HA core `dev`: `esphome/assist_satellite.py` `handle_pipeline_start` takes
      `audio_settings` and drops it, `assist_satellite/entity.py` builds `AudioSettings(silence_seconds=...)` only; the
      speex AGC/NS in `assist_pipeline/audio_enhancer.py` never runs for ESPHome satellites (Voice PE/ReSpeaker do it on the
      device and offer no such entities). micAsr has no AGC either: AFE.cfg ASR path ends in a fixed "ASR Output Gain"
      +5.2 dB. Measured on the installed Echo: 10 wake words at -49 to -62 dBFS (keyword rms) over a -64..-69 dBFS floor;
      old captures: speech -38..-55 dBFS in 100 ms windows, floor -64..-67, close transients up to 0 dBFS.
      Now `micgain.c` on what goes to the pipeline (wake word still gets the stock stream): per 10 ms frame floor tracker,
      frames 9 dB above it count as speech; their power mean over ~0.5 s is the talker's active speech level (ITU-T P.56
      style, pauses left out), gain = target - that level in -12..+36 dB, falls at once, rises 12 dB/s during speech only,
      per-frame peak limit 29000. Starts from the wake word's rms so the first words already arrive at level. Always on;
      one entity "Mic level" (-35..-15 dBFS, default -26 = P.56's -26 dBov reference) is the output's active level.
      First version aimed an upper envelope (up ~50 ms, down ~2 s) at the target instead: its distance to the active level
      depends on the speech, +4 dB on the unit test's syllables, -7..+2 dB on the captures, so no fixed offset could make
      the slider mean the output. Output active level at -26 on the captures (speech frames, whole file): 1 s mean
      -25.2..-27.0, 0.5 s -26.2..-26.5, 0.33 s -26.4..-26.7 (0.5 s kept: shorter evens out words); micAsr-170444 at
      -31.7 (starts cold with its loudest word, fades 15 dB in 2.5 s). Noise suppression, auto gain
      and mic volume multiplier entities removed (a multiplier on top of an AGC only moves its target). Request carries
      neutral audio settings (0, 0, 1.0). Settings file format 2 (9th field); older files: default level. On the
      captures: speech -22..-30 dBFS in 100 ms windows, floor ~20 dB below it, no clipping.
      `tests/unit/micgain_test.c` (synthetic syllables at -55 and -16 dBFS over a -67 floor: active level within 1.5 dB of
      the target after 1 s, within 3 dB in the first 250 ms, no pumping in pauses, peaks limited, lowest level); `fake_ha_esphome.py` checks migration, neutral settings,
      level. Pushed to the installed Echo; logs "mic gain: talker .. dBFS, gain .. dB" per pipeline.
      Not done: STT results with quiet speech on the device, a second capture with the gain on. The captures this was
      tuned on were made without listening mode (next entry): check the default again
- [~] Listening mode (2026-09-30): the AGC left a user recording at -32 dBFS with speech barely over the noise. Captures
      of micRaw (mixcap beside hassmic) and micAsr (SIGTTIN dump) at once, quiet sentence, no wake word, SNR against the
      silence before and after:
      | | micRaw first 1.5 s / rest | micAsr first 1.5 s / rest |
      | stock, 4 captures | 12.2 / 8.8, 10.9 / 8.5, 10.7 / 10.0, 9.2 / 8.0 | 11.9 / 0.6, 10.7 / 3.2, 10.4 / 5.6 (end 1.9), 5.7 / 2.1 |
      | NDVC bypass | (third row above) | no change |
      | AFE.cfg ARA mu 0.01, all modes | 10.7 / 9.3 (end 8.2) | 10.7 / 9.2 (end 5.9) |
      | listening mode 1, stock AFE.cfg | 7.9 / 6.7 (end 6.6) | 7.5 / 6.1 (end 5.8) |
      Floors: micRaw -77 dBFS, micAsr -65 dBFS. Cause: nobody told the front end that a command was being spoken, so
      its cancellers adapted to the talker; stock does it by reading LASP_CMD_REQUEST_ARBITRATION_JSON after the wake
      word (FINDINGS.md "Listening mode", from libasp.so). hassmic now sets LASP_CMD_SET_LISTENING_MODE 1 at pipeline
      start and 0 when the mic stream stops (HA heard enough, reply starts, pipeline ends or times out) and at start-up;
      not with `-w remote`. On the Echo: SIGUSR1 pipeline logs "set listening mode 1" / "Utterance start detected", 15 s
      later (HA: no text recognized) "set listening mode 0". Host build + fake_ha_esphome, fake_ha, fake_ha_arbitration pass.
      The AFE.cfg bind mount of the test is gone (mixer restarted on the stock file; that restart also showed the
      micAsr stall recovery of 2026-09-25 working: "delivers nothing (status 110), reopening", audio back).
      Not done: a spoken command through HA with the fix, sentences over 4 s, wake word during music (both cancellers
      freeze for the command unless the stream is TTS), "internal" speaker mode (this Echo: lineout), the mic level
      default with the fix. Ideas: voiceEnergy / ambientEnergy of the arbitration JSON as arbitration score; RNNoise if
      6-8 dB SNR of quiet speech stays too little for STT
- [~] Wake sound in the pipeline's audio (2026-09-30): HA's recording at mic level -26 had the wake sound at -15 dBFS and
      the command at -32. 4 triggers without speech, micRaw beside micAsr: the sound is +21..+22 dB over the floor in
      micRaw, +4..+8 dB in micAsr (-57 dBFS): the echo canceller takes ~15 dB, the rest is as loud as a quiet talker
      (this Echo plays through the 3.5 mm jack, "lineout" tuning). Listening mode forced off during the sound: -57.8 and
      -62.4 dBFS against -57.1 and -56.9 with it: not the cause. The gain took the sound for speech (+35.7 dB -> -15 dBFS)
      and came down for the command. Now the gain holds (levels and gain frozen, peak limit on) while one of our sounds
      plays and 250 ms after. The sound itself stays in the stream (RNNoise takes another 4..17 dB of it on the captures).
      Not done: a recording from HA with the fix; whether to skip the stream during the sound as the Voice PE does
      Issue #82 (2026-10-30): the hold went by the time a block is sent, and the ring's replay goes out in one burst
      during the sound, so audio captured before it was held too: the gain stayed at the wake word's (+17..+31 dB on a
      Dot 2 whose "Alexa" came at -43..-57 dBFS), and the frames of a louder command were each cut to the peak limit,
      the gain jumping with every syllable. Now by the capture clock (`sound_in`, `sound_spans`: from where the sound
      can first be in the stream, 85 ms after the mixer took it, to 250 ms after it ended; a slow aligner's replay can
      come after the hold with the sound in it),
      and what the limit takes while held stays off until the hold ends (`limit_stays`, the pipeline only: Drop In
      holds for whole sentences). Taken into the gain as well (a first version) changed nothing: at the hold's end the
      level is on a talker 5-40 dB over the wake word within 2 frames, at every phase of a syllable, and a sound's peak
      would have stayed.
      PC: 4 Hz syllables at -24 dBFS over the wake sound, frames of the first 300 ms on the limit: 9 of 30 -> 0
      (`tests/fake_ha_wakesound.py`). A command that starts inside the hold (a pause under 0.9 s) still comes hot, its
      peaks at the limit; not cut
- [~] Wake sound removal (2026-10-12, experimental, setting `wake_sound_removal`, off by default; `earsup.c`): since the
      pipeline gets the audio from the wake word's end, people talk over the sound. A residual echo suppressor keyed
      to the sound we play, not a second linear canceller (it would have to adapt during the talker's voice, and what
      the stock one leaves is mostly non-linear). Stock `ui_wakesound`: 650 ms, loud for ~400 ms, 90 % of its energy in
      8 of 5178 FFT bins, 99 % in 48, mostly under 1.1 kHz: speech keeps nearly all of its spectrum. The earcon thread
      registers the PCM (resampled to 16 kHz) and the capture clock before `play_earcon`, and again when the mixer takes
      it (`audio_earcon_started`: the queue starts draining). The pipeline audio from there is held until delay range +
      sound + 300 ms tail have passed, then: delay by correlating log magnitudes in the sound's ≤96 strongest bins
      (centred per frame and per bin, so broadband speech drops out), -50..+400 ms after the mixer took it in 4 ms
      steps; coupling per bin = 25 % quantile of mic/sound over the frames where the sound is strong (not its modelled
      tail); gain 1 - 2 E²/|Y|² floored at -30 dB (E: coupling x sound, tail -3.2 dB per 16 ms); only (gain - 1) x mic is
      overlap-added back, so frames left alone come out bit-exact. Released at once (Home Assistant buffers), the gain
      holds over it. Match under 0.13: nothing done.
      `tests/unit/earsup_test.c` (chime like stock, echo -57 dBFS 100 ms after with reflections at 3 and 10 ms, noise
      -65, espeak speech): echo alone 20.4 dB down; speech as loud as the echo: echo left + speech lost 16.6 dB under
      the echo, speech level kept within 0.1 dB; speech 22 dB louder: delay still found, 9.2 dB; 32 dB louder or no
      echo: untouched, bit-exact. Plain magnitude correlation had lost the delay once speech was 7 dB louder.
      `tests/fake_ha_wakesound.py` (`HASSMIC_FAKE_ECHO=90:-20` in `audio_file.c`): found at 94 ms, the blip's tones
      in Home Assistant's audio 23.3 dB over the room off, 2.6 dB on; stream whole. Cost on the Dot 2 (armv7, biscuit):
      61 ms once per sound, under `core_lock` (77 -> 96 ms before log tables and 4 ms steps).
      Not done: anything on a device with the real sound and room (the delay and how much the canceller leaves, per
      model and output: jack, speaker), STT results with it, whether the 1 s held hurts with streaming STT
- [~] Wake sound after a pause only (2026-12-07, issue #313; setting `wake_sound` off/on/auto, `wakeauto.c`): the
      setting was a switch; "auto" starts a wake word's run without the sound and plays it only when nothing is said
      within `WAKEAUTO_WAIT_MS` 1 s of the word's end (`talker_from`, the aligner's or wordtail's; `-w remote`: from
      Home Assistant's detection, no ring to look back into).  The run is Home Assistant's throughout: nothing here ends
      or holds back a request, so a miss costs a sound over quiet speech (as "on") or none in a pause (as "off"), never
      words; Home Assistant's VAD waits `timeout_seconds` 15 s for speech to begin (assist_pipeline vad.py, 2026.12.0),
      the sound after 1 s leaves the rest.  Leans to speech: 80 ms of frames within 15 dB of the talker (micend.c's
      relaxed 12 + 3) or over the floor + 6 dB with Amazon's VAD saying speech, never under the floor + 6 dB (micgain's
      floor tracker), our own sounds time only.  Button, follow-ups and a button's barge-in play at once as "on".
      Home Assistant's entity: a select (Off, On, Automatic) in place of the switch, same object id: a new entity there,
      automations on `switch.<echo>_wake_sound` break (the maintainer's choice over keeping both).  Exports: "on"/"off"
      read as before, an older build refuses "auto" for that line only; `1`/`0`/`true`/`false` still taken.
      On the Dot 4 (2026-12-07, first try): every run with the sound ended "nothing said" 1.6 s after it: its echo
      (the gain holding the talker's +20 dB over it) passed Home Assistant's VAD as speech, then its 0.7 s of quiet
      ended the run.  "on" was thought safe (its sound in the lead-in's 800 ms, which that VAD cannot hear): wrong, the
      lead-in goes out ahead of the sound.  2026-12-31, Home Assistant's classes on issue #82's Dot 2 recording with a
      pause, cut 1.2-1.5 s in (after the sound), then a synthetic room at -55/-45/-35 dBFS: 8 of 12 ended 1.8-2.1 s
      after the lead-in, as issue #248's logs (1.5-2.2 s) and probably discussion #411; the sound silenced, none.  So
      auto is the default since then (saved settings keep theirs).  Now
      Home Assistant gets silence while the sound "auto" played is in the audio (`wake_auto_quiet`, the sound's span
      in `sound_in` to 250 ms past its end); people speak once it has played.
      The word's tail (2026-12-09, a reporter's micAsr, German "Alexa" from 3 m, talker -50, floor -69 dBFS, 12
      runs): after the aligned end the level stays over the line (the floor + 6 dB there) for 90-150 ms, Amazon's VAD
      says speech for 130-210 ms, so the tail alone made `SPEECH_FRAMES` and every run was "speech followed" at 80 ms,
      0 of 5 pauses (also after 10 s).  Now counting starts after `TAIL_QUIET` 30 ms under the line or `TAIL_MAX`
      400 ms (the wait still from the word's end): their replay 4 -> 12 of 12; real speech came 230 ms or more after
      the word.  The tail's length does not tell it from a command said in one breath (a vowel 5 dB over the talker,
      RT60 1 s: 333 ms over the line; a first try that took 300 ms over the line for the talker took that for speech,
      and dropped commands under ~230 ms, review), its shape does: a tail only falls, the next syllable rises.
      `RISE_FRAMES` 2 frames `RISE_DB` 8 over the tail's lowest frame end it as the talker, counted from there.
      Synthetic probes (not in the tree; wakeauto_test.c's `tail()` tone with a new random level every 10 ms, 200 runs
      a setting, seeds varied; review's and ours): a loud vowel's tail (talker -40, -35 -> -71 dB over 0.6 s) taken
      for speech at +-2..4 dB ripple never, +-5 about once, +-6 16-25 %, +-7.5 65-73 %; a short one (talker -50, -50
      -> -75 over 0.3 s) +-6 4 %, +-7.5 16 % (the unit test runs +-3 20 times); a command after an 8 dB dip at +-3 dB
      ripple, rising 10 dB: 100 ms missed 41 of 200, 200-400 ms 1-4;
      rising 14 dB: none.  The limit (review): one syllable glued to the word, at its peak as the word ends and only
      falling, is a tail by its level, the sound after it (as "on", the request whole; a unit test pins it), and with
      `-w remote` a command under way at the detection that ends within 400 ms without another syllable the same.  No
      cue in the level separates those; Amazon's VAD says speech on the tail too.  Own sound in the tail is neither
      speech nor quiet.  Not done: real rooms' tails and ripple (the reporter offered per-frame levels).
      `tests/unit/wakeauto_test.c`, `tests/fake_ha_wake_sound.py` (a 2.5 s talker / 5 s room loop, each run judged by
      what Home Assistant got after the lead-in; `HASSMIC_FAKE_ECHO`: none of the sound's echo after "auto"'s, some
      after "on"'s).  Not done: on a device (the 1 s and the 15 dB in real rooms; with
      RNNoise on a Dot 2 the replay can run up to ~2.6 s behind, and the sound with it)
- [~] Noise reduction (2026-09-30): RNNoise 0.1.1 (`src/third_party/rnnoise`, BSD-3) in `micdenoise.c`, ahead of the gain,
      only on what goes to the pipeline; HA switch "Noise reduction", off by default, in the settings file's first
      field (superseded the same day: a select with three strengths and no level change around RNNoise, see "Noise
      reduction strengths"). 16 kHz -> 48 kHz (x3, 96-tap low-pass) -> RNNoise -> 16 kHz; +24 dB on the way in and back out (RNNoise was
      trained on levels down to -40 dB, ours is -55 dBFS); reduction capped at 18 dB by mixing the delayed input back in
      (uncapped the floor went from -65 to below -108 dBFS: gated). Delay 12 ms + framing. It hears the second before
      the command from the ring first (cold it needs 2 s on white noise, 0.2 s on the Echo's room noise).
      On the captures of the listening mode entry: floor -65 -> -83 dBFS, SNR of a quiet sentence 7.5 / 6.1 dB (first
      1.5 s / rest) -> 22.8 / 19.1 dB, speech itself ~3 dB down; clean espeak speech passes with correlation 0.978 and
      the same level. With the gain behind it: pauses -33 -> -50 dBFS, speech -27.7 -> -30.1 dBFS (both files in
      `device-logs/denoise/`). CPU: 11 ms per second of audio on the PC, 2755 ms for 15.1 s on the Echo (18 % of one
      A35 core, only while a pipeline runs). Binary +41 kB. `tests/unit/micdenoise_test.c`, switch and stream in
      `fake_ha_esphome.py`. Not done: what STT makes of it (the reason to have it), a listening test
      Its output stays float until the gain has been applied (2027-01-02, PR #522), rounded to 16 bits once, not twice.
      Measured on the PC (espeak speech at -50 / -57 / -62 dBFS over white noise at -67, caps of 6 and 12 dB): the old
      output differs from the new by -79 / -72 / -68 dBFS, with speech at -30 and the pauses' noise at -41 to -57 dBFS,
      so 22 dB or more under that noise: precision, nothing to hear. Not tried on an Echo
- [~] Wake word in the request (2026-10-28, setting `wake_word_in_request`, off by default; asked for with #66/#72): the
      replay from 100 ms ahead of the keyword's begin (`replay_whole`: the pipeline's `from` is the last detection's
      `kw_end`; `kw_begin` from Pryon's beginSampleIndex, mww's end - 1 s, the PC's SIGUSR1 0.6 s back). Pryon's begin
      on `testdata/alexa_espeak.raw` is 110 ms ahead of the word's onset; the 100 ms lead is for real speech, not
      measured. word_tail_end still runs (its decision is where the command starts: `talker_from`, so `micend` does
      not count the word itself, or the word plus a wait for the tone would end the request before the command).
      `core_transcript` drops a leading wake phrase (`wake_phrase_bare()`, normalised), so "Alexa, stop." is "stop";
      the wake word alone ("Alexa.", from a false wake or nothing said) is what HA's "no text recognized" was without
      the word: the run cancelled quietly, `no_speech` told, no ring stopped by timer_stop_any (found in review).
      Trade-off: Home Assistant's built-in sentences may not take a command with "Alexa" in front: for LLM agents.
      Tests: `fake_ha_esphome.py` (24000 bytes ahead of the first live block: 700 ms of ring plus the block in hand;
      off, 4096: the 128 ms, and the block in hand comes out as one 1600-byte chunk that passes for the first live one),
      `fake_ha_esphome_timers.py` ("Alexa, stop." stops a ring), `micend_test.c` (the word sent too, a 1 s wait, the
      command: ends after it; counted, it would end in the wait).
      A pause after the word (2026-12-12, issue #349, `pausemove.c`): Home Assistant's VAD (assist_pipeline vad.py,
      `VoiceCommandSegmenter` on pymicro-vad) takes the word for the command's start (0.3 s of speech over 0.2), and in
      the command it ends on 0.7 s of silence summed (the count is reset only by 1 s of speech without a gap), the
      command at least 1 s: "Alexa", ~0.9 s or more of pause, ended; STT got "Alexa", `no_speech`.  Home Assistant
      skips the word itself only while subscribed with WAKE_WORD_AUDIO (above), i.e. with voice_support's check, which
      few have.
      First built as a reorder (the pause's middle sent ahead of the word, 2026-12-11, never committed); the
      maintainer's question (a speed ramp, by how sure the Echo is that it is voice) replaced it: the pause is
      shortened in place, nothing moves.  Built: `pausemove_start` at the run's first audio (`mic_begin`, armed by
      `pipeline_start` where `replay_whole` and not `start_held`; only with the word's level, so not the PC's plain
      SIGUSR1), the stream as Home Assistant gets it (after the gain, `mic_out`) held 300 ms (the look ahead).  Per 10
      ms of the ring main.c `pause_conf` says how sure it is that it is voice, 0..100: the level from 3 dB under the line
      (0) to 3 dB over it (100), the line the room's floor + 6 dB (the quietest 10 ms of the 1.5 s before the replay,
      `ring_floor`: micgain's is the last request's, maybe in a louder room, and under noise reduction's; digital
      silence skipped, -75 dBFS at least) and never within 23 dB of the word's level (`PAUSE_UNDER_WORD`: a TV, music's
      echo or talk before the word put the line where soft onsets lie; the Shows have no VAD bits); Amazon's DNN VAD
      where higher (`ring_vad`, its 4 buckets as 0/50/80/100); a frame the ring lost 100; our sounds `PAUSEMOVE_OWN`
      as voice (100): kept, with the margins, and ending a pause (an independent review found the earlier rule, the
      first frame after the sound, cut a command that ended under it: "Alexa Licht" with "an" under the sound; and a
      run carried across the sound delayed the end by up to 1.9 s; sweep of the final rule: 0 cuts in 379,176
      combinations of word end -100..+200 ms, sound place and length, command place).  pausemove.c: an
      envelope, the most confident frame from 200 ms before to 250 ms after (`BEHIND`, `AHEAD`; the reorder's margins,
      measured), eased over 50 ms beyond; at envelope >= 50 a frame goes as it was, under it (e / 50)^2 of the frames
      go (25: 1 in 4, 0: none), whole 10 ms frames left out, an equal-gain 5 ms crossfade at each join (a constant stays
      constant).  Only a quiet run that begins from 0.4 s ahead of `talker_from` (`BACK`: the aligner's answer is the
      pause's middle) to 0.2 s after it (`LOOK`: the room after a one-breath command is the request's end, and
      shortened Home Assistant's end would come as much later), ended by 3 frames of voice (`ONSET`), at most 2.5 s
      after the word (`SPAN`).  `heard_end` flushes before `proto->end`; `mic_stopped` drops.  Samples are counted from
      the replay's start: earsup's jump (`earsup_dropped`), the ring's overrun in `tx_pump` and a mic setting changed
      mid-run (`mic_begin` again: earsup and RNNoise start anew) flush first (`pause_break`).
      Measured (pausemove.c under a driver, the level alone: no VAD, stricter than a Dot; 2026-12-12):
      - The chain's own answers (build/corpus-eval/results.json: stock Pryon, the aligner, `talker_from` as the Echo
        has it; corpus_eval's room, 50 ms reverb, speech -30, room -58), `LOOK` swept:
        | LOOK | pauses (1427, stretched by 0.8 s) shortened | median removed | inside a word | nearest word / command | one breath (2776) shortened |
        |---|---|---|---|---|---|
        | 100, 150 ms | 1220, 1228 | 360 ms | 0 | 120 / 109 ms | 3 |
        | 200 ms (built) | 1233 | 360 ms | 0 | 120 / 109 ms | 3 |
        | 250 ms | 1293 | 400 ms | 0 | 120 / 109 ms | 11 |
        | 300 ms | 1322 | 430 ms | 0 | 120 / 109 ms | 26 |
        The 3 one-breath ones ("Okay Nabu off.", "Okay Nabu on.", "Hey Mycroft off."): `talker_from` after the
        command, the room after it shortened, Home Assistant's end up to 2.48 s later; nothing cut.
      - The 2013 comma requests and 1945 said in one breath, the pause stretched by 0.8 s, speech -26, room -55, the
        word's end as found = MFA's + an offset (MFA's word boundaries: "word side" from MFA's end):
        | reverb, end found | pauses shortened | inside a word | nearest word / command | one breath shortened (max) |
        |---|---|---|---|---|
        | 50 ms, -0.15 s | 378 | 0 | 50 / 155 ms | 0 |
        | 50 ms, 0 | 1997 | 0 | 50 / 105 ms | 0 |
        | 50 ms, +0.2 s | 2013 | 0 | 50 / 105 ms | 73 (1.79 s) |
        | 50 ms, +0.35 s | 2013 | 0 | 50 / 105 ms | 193 (2.06 s) |
        | 100 ms, -0.15 s | 18 | 0 | 200 / 165 ms | 0 |
        | 100 ms, 0 | 673 | 0 | 200 / 135 ms | 0 |
        | 100 ms, +0.35 s | 1499 | 0 | 200 / 105 ms | 98 (1.81 s) |
        The 50 ms on the word's side is one request whose MFA end lies before its reverb tail.  +0.2 s and more for
        a one-breath request is past the chain's p95 (+180 ms; above: 3 of 2776).  With 100 ms of reverb the word's
        tail stays over the line past `LOOK` and fewer pauses are shortened: those go as before (not cut, not saved).
      - Home Assistant's own VAD (HA's classes, build/ha-venv 2026.12) on 100 random comma requests, the pause made
        0.2..1.2 s of silence, room -55, 50 ms reverb, the 800 ms lead-in, the word's end found exactly and 0.3 s late
        (the same both), cut = ended before the command was over:
        | pause | as sent before: cut | shortened: cut | timeout | median removed |
        |---|---|---|---|---|
        | 0.2 s | 0 | 0 | 0 | 0 |
        | 0.5 s | 0 | 0 | 0 | 0 |
        | 0.8 s | 9 | 0 | 0 | 205 ms |
        | 1.2 s | 62 | 0 | 0 | 605 ms |
      Not measured: a room whose noise swings over 6 dB (a TV): less is shortened there, not more; a room at -47 (21
      dB under the talker): nothing (the cap), the request ends as before; reverb over 100 ms; Amazon's VAD (only
      raises confidence: shortens less).  `HASSMIC_PAUSE_MOVE=0` off.  Log `wake word in the request: the pause after it
      shortened by N ms` / `no pause after it to shorten`.  Tests: `make unit-pausemove` (25),
      `tests/fake_ha_pause.py` (`HASSMIC_FAKE_WAKE_PHASE`: SIGUSR1's word waits for its place in the looped capture).
      LIMIT: the wake sound On (the default until 2026-12-31) starts 0.2-0.3 s after the word, in the pause: such a pause is left as it
      was (sweep: pauses >= 0.6 s shortened 2100/2100 without the sound, 30681/80724 with it, only where it comes late:
      an arbitration round, Automatic).  Its echo does not keep Home Assistant's VAD from ending: #349's commenter's
      log (sound On or Off, not Automatic) ended 0.84 s after the word.  The level cannot tell the sound's echo from a
      talker under it; next: record on a Dot what Amazon's DNN VAD (afemeta) says under the wake sound alone and with
      speech over it, and shorten the sound's frames only where it says no voice (the Dots; the rest as now).
      On main since 2026-12-31, with Automatic's sound: its frames are silence to Home Assistant (`wake_auto_quiet`), so
      `pause_conf` says 0 there and the pause is shortened through it, `pausemove_extend` to 5 s past the sound's start
      (`PAUSE_AFTER_SOUND`; else 2.5 s after the word).  Home Assistant's own VAD on 100 comma requests (the level alone,
      room -55, the word's end exact, 0.9 s of silence from 1.0 s after the word where the pause is over 1 s), cut =
      ended before the command was over; "branch" = the sound as voice:
        | pause | as sent before | branch | now | median left out |
        |---|---|---|---|---|
        | 0.5 s | 1 | 1 | 1 | 0 |
        | 0.8 s | 6 | 2 | 2 | 205 ms |
        | 1.2 s | 79 | 69 | 1 | 1310 ms |
        | 1.6 s | 79 | 79 | 2 | 1295 ms |
        | 2.4 s | 79 | 79 | 2 | 1810 ms |
        | 4.0 s | 79 | 79 | 2 | 3405 ms |
      At 1.2 and 1.6 s the command begins under the sound, and what is said there is silence to Home Assistant (so before
      as well): 33 and 3 of 100 found no end of the request, nothing of a short command being left.
      Open: an end-to-end A/B through real STT, a run on an Echo; the sound On (above).  Whisper detection still gets the
      ring as it was (it is not Home Assistant's VAD).
- [~] Home Assistant's wake word audio (2026-12-08; Home Assistant 2026.12, ESPHome API `VoiceAssistantFeature`
      `WAKE_WORD_AUDIO` 1 << 7). Home Assistant subscribes with the flag of that name (`SubscribeVoiceAssistantRequest`
      field 2, 8) only while its `voice_support` (labs "next generation voice" and the Voice support app) can verify every
      active wake word; aioesphomeapi hands `wake_word_audio` to Home Assistant only then, and only with a non-empty
      `wake_word_id`. Advertised with a local wake word (`va_features`); while subscribed every wake word run is
      `replay_whole`, the start held until the capture thread knows `talker_from` and sent there as `start_wake(bytes)`:
      field 6 the active wake word's id (`core_wake_id`, the slot named as the phrase), field 7 the bytes from 100 ms
      ahead of `kw_begin` to `talker_from`. The 800 ms lead-in goes after those bytes (`mic_out` `wake_split`, counted on
      what goes out, so earsup and RNNoise holding audio do not move it): Home Assistant skips `wake_word_audio_ms`
      ahead of its audio enhancement, VAD and STT (`default_pipeline.py` `_skip_audio`) and gets lead-in + command as
      without the word. Where the app accepts the word Home Assistant skips to the app's own end of it instead (voice_support
      `WakeWordAccepted.wake_word_audio_ms`, "the verified boundary replaces the satellite detection time", whole 10 ms
      chunks): one earlier than ours leaves the word's tail ahead of the lead-in, one later shortens the lead-in by
      that much. The app's models are named by phrase (`normalize_wake_word`: "alexa", "okay_nabu"), so Amazon's words
      are checked only once the app has a model of that name. The word's bytes are made whole 10 ms by starting
      the replay up to 9.9 ms earlier: Home Assistant floors them to ms, then to whole 10 ms chunks, and the rest of a
      word of 572.5 ms went ahead of the lead-in. Phrase, id and `kw_begin` are taken at `pipeline_start` (`held_phrase`,
      `held_id`, `run_kw_begin`): `on_wake` writes them at every detection, and one heard while the start was held (the
      other slot's word, a command that begins with one) named that word to Home Assistant and moved the replay onto it
      (review of #323; `run_kw_begin` also for the setting alone, where the replay moved the same way). Not changed: a
      run ended while its start is held (button, mute, "stop") still sends end of audio and `start=false` for a run Home
      Assistant never got; it has no task for it (or aborts the one a new start would have replaced), and `cancelled`
      and `quiet_abort` are reset at the next start. `WAKE_WORD_REJECTED` (event 13): a quiet end, the "Wake word"
      event `rejected`, a new type (`no_speech` is the word taken and nothing said after it). The setting alone,
      unsubscribed: unchanged (the bytes would be dropped by aioesphomeapi). Tests: `fake_ha_esphome.py` (feature flags
      189; with `wake_word_audio=True`: id `alexa`, 580 ms = 18560 bytes, the word then 25600 bytes of silence (until
      #393: now no lead-in), the setting's 24000 bytes replayed and the 256 put ahead), `fake_ha_esphome_buttons.py` (a refused word: `detected`,
      `rejected`, no error ring, the next run's events its own); the PC tests on aioesphomeapi 46.30.0 (Home Assistant 2026.12's), uv's
      lock limited to Linux (46.30 cannot be resolved for an Intel Mac). Echo Show 8 (2nd gen), unsubscribed: requests
      as before. Not done: a run with Home Assistant subscribed (needs the Voice support app with a model for the word)
      2026-12-18, issue #393 (Dot 3, microWakeWord plugin "hey_jarvis", HA 2026.12.2, Voice Support app 0.4.0, a Voice PE
      and an Echo Show on TECHO5 beside it): the Dot's run began 486 ms after the Voice PE's (in the next room) and was
      `wake_word-rejected answered_elsewhere` 32 ms after its start, every time: the app settles which satellite answers
      ~0.5 s after the first run-start, and the start held for `talker_from` (hey_jarvis has an aligner: its 0.5 s window
      after the detection, then the run) came after that. Now the start goes out in `pipeline_start` (`told`; `start_held`,
      `wake_split`, `held_phrase`/`held_id` gone): bytes = 100 ms ahead of `kw_begin` to `kw_end` (ESPHome's meaning:
      audio ahead of the detection), whole 10 ms; `talker_from` = `kw_end` (micend, the wake sound "auto"); the stream
      whole, no lead-in. Why no lead-in: HA asks for the audio only where the app verifies every active word, takes the
      app's end of the word in place of ours, and while the app listens HA's VAD (the lead-in's reason, #80) is not used
      (`default_pipeline.py` `_speech_to_text_stream` `run`); 800 ms of zeros at the engine's end, which lies 250 ms
      before to 450 ms after the word's, would cut the word in two for the app. Without the app's verdict (2 s, or the
      app gone) HA skips our length: STT may hear the word's last sound. `fake_ha_esphome.py`: 580 ms told, the replay
      alone (24256 bytes) ahead of the first live block. Not yet tried against the app itself.
      2026-12-20, issue #370 (Home Assistant 2026.12.2 with its labs preview, an app speaking the Voice support
      protocol that lists `alexa`; the PC build, then an Echo 2): a run with Home Assistant subscribed works (the
      app's verdict taken, the command ended by its `stt-vad-end`; "Alexa", 1.5 s, the command: not ended in the
      pause; "Alexa" alone: a quiet end at HA's 15 s).  The fault found there: with the app gone Home Assistant
      unsubscribes and subscribes again in one go, 2 ms into a run (core#198179); `SUBSCRIBE_VA` set `va_fd` -1 before
      `core_link(1, 0)`, so the run's `stop()` went nowhere, and with `cancelled` 0 HA's events of it set LISTENING (31 s,
      no stream) and its RUN_END ended the next run: two requests lost.  Now `core_link(1, 0)` runs while `va_fd` is
      still the client's (the abort reaches the new subscription's handlers, the same entity's run) and `cancelled = 1`
      where a run was open (`core_run_open`: past IDLE or streaming; an idle unsubscribe marks nothing, or a next run's
      events would wait for a RUN_START).  One request lost, not two.  Not taken: keeping the run through an unsubscribe
      that a subscribe follows at once (no request lost; needs a deadline the blocking readers do not have, and rests
      on HA keeping the run on the entity).  `fake_ha_esphome_buttons.py`: the abort told, the run's STT_START and its
      RUN_END after the next start dropped, the next run ended by its own events
- [x] ESPHome, a reply interrupted (#493, 2026-12-29). Playback can end before Home Assistant sends the reply's
      `RUN_END`. If the Echo has already asked for another run, that event closed its microphone and aborted the run.
      `proto_esphome.c` remembers the outstanding end until it arrives or the new run starts. PC test
      `fake_ha_esphome.py`: a wake word during a three-second reply, the old end before the new `RUN_START`, then live
      microphone blocks. Also a streamed reply that asks a follow-up question. Before, both got a stop and an abort.
      The same with `-w remote` (`fake_ha_remote_followup.py`: the reply over, a question back, the button; before, the
      new run was stopped or a second one asked for). Until that end everything Home Assistant says is the old run's and
      is dropped, an error and a question back too: its `_cancel_running_pipeline` waits for the old run's end before
      the new one starts (read in 2026.12.0). Not tried on an Echo yet
- [x] ESPHome, a run left before its `RUN_START` (2026-12-29, found in the review of #494). Cancelled, the next asked for
      at once: the first one's late `RUN_START` ended the wait (`cancelled` 2) as if it were the second's, and its
      `RUN_END` stopped the second (with `-w remote` its `STT_START` also set the ring listening). No event names its
      run. Home Assistant 2026.12.0 (`assist_pipeline/run.py`): an aborted run sends `RUN_START`, its stages' starts and
      `RUN_END`, or nothing if it had not begun. So `runs_left` counts the runs left unseen, and that many that end
      without a word are dropped. Home Assistant also ends the current run like that, for an announcement
      (`_cancel_running_pipeline`; with do not disturb nothing plays here): no `RUN_START` within 3 s of a dropped end
      and it was the current run's (`tick`). The first version had no such limit and left `-w remote` deaf (its review).
      Known limit: one of them that failed by
      itself (an `ERROR` in the same moment) still passes for the new run's. PC tests `fake_ha_esphome_buttons.py`,
      `fake_ha_remote_followup.py`. Not tried on an Echo yet
- [~] End of request heard on the Echo (issue #66, 2026-10-28; experimental, setting `end_of_request`, off by default;
      `micend.c`). Reporter (Dot 2, busy kitchen, Scribe v2): "Alexa, next" came out as "Next. Eat some food please
      Now", capture 3.58-5.78 s; four of five runs that evening had others' talk after the command. HA's VAD ends on
      silence; any voice keeps the run open. And `micgain` learns from any frame 9 dB over the floor: others alone after
      the command were brought up to speech level at 12 dB/s (`tests/fake_ha_end.py`, off: others 20 dB under in the
      room, 12 dB under in what HA got).
      Now, on: the talker = whoever said the wake word, its level the keyword's rms (button/follow-up: the gain's talker
      level). 10 ms frames within 12/9/6 dB of it (relaxed/normal/aggressive) are the talker; after 300 ms of them, a
      pause of 1.25/0.7/0.45 s (HA's own "Finished speaking detection" values) ends the run on the Echo. Frames under the
      margin do not feed the gain either (`micgain` `talker_min_db`). Voiced frames peak ~5 dB over their rms, so others
      are left out from ~17/14/11 dB under; a command 6 dB quieter than its keyword still counts. Our own sounds stop the
      clock (`mic_gain.hold`). HA's VAD stays on: only ever sooner.
      The wake word again while the request is open (#487, 2026-12-28; main.c `trigger`): the pause begins anew; where the
      talker was not heard since that word began (said too softly, and so likely the command after it), the 300 ms of
      talker too. `trigger` runs only once the word was detected (and its round is over), and a soft word does not stop
      the pause: aggressive's 0.45 s is over before a word of ~0.6 s is, normal's 0.7 s nearly so; the run is THINKING
      then, cancelled and begun anew as before. Not tried on an Echo.
      Ending: `VoiceAssistantAudio end=true` only (`proto->end`, `end_audio`): aioesphomeapi maps it to
      `handle_stop(False)` -> HA `_stop_pipeline` (audio queue closed, STT goes on); `VoiceAssistantRequest start=false`,
      which `stop()` also sends, is `handle_stop(True)` -> `_abort_pipeline` (task cancelled). Wyoming: none.
      In a real Home Assistant 2026.10.1 (`tests/ha_real_end.py`, CI's home-assistant job; stand-in STT/TTS as a custom
      component): its STT stream ended within 0.1 s of the Echo's end (238400 bytes), then stt-end, intent-end ("4:31
      PM"), tts, run-end; its own VAD had heard speech start and no end (the dishes, the others).
      Tests: `tests/unit/micend_test.c` (each mode's pause, quieter voices after, one as loud, a quieter command with a
      pause, 200 ms only, our sound before the command), `tests/fake_ha_end.py` (off: nothing ends; normal: end of audio
      0.55 s after the talker's last sound, no abort, no audio after, others 19 dB under in what HA got).
      Amazon's VAD (docs/re-vad.md, same day): the front end's DNN VAD (`vad_lite.tflite`) rides in the lowest bit of
      every 128 micAsr samples, record version 3.3, 2 bits (`afemeta.c`). Checked here on the captures: every frame
      passes sync and checksum; record RMS within 0.2 dB of the measured (Dot 2); loud frames at >= 2: normal voice
      98-100 %, quiet 82 %, whisper 39 %, sounds without words 0-23 %. A speech detector, not a talker detector, and it
      misses quiet far speech: so a veto in `micend` (a frame is the talker only when loud *and* speech to it), never
      an end of its own. `ring_speech` reads it from the ring. Tests: `micend_test.c` (dishes as loud: open without it,
      ended with it; a talker it misses: never ended here), `afemeta_test.c`, `fake_ha_end.py` (records written into the
      capture, phase moved every loop: ends 0.8 s after the talker, the dishes in between). Logged per request: vetoed
      frames, or "not heard here first" with the talker's time and quiet when HA's VAD came first.
      Review (same day): `mic_end` kept the last request's `ended`, and the capture thread's `heard_end()` check runs
      while a wake word's pipeline still waits for the tail decision (up to 0.5 s, nothing sent yet): a request right
      after one ended here was ended at once, before any audio (device only: the PC's SIGUSR1 had no level, so no
      wait). `pipeline_start` now resets it; `HASSMIC_FAKE_KEYWORD` gives SIGUSR1's wake word a level so the PC waits
      as a device does, and `fake_ha_end.py` runs a second request (failed before: 0 bytes, ended). Also the transcript's
      wake phrase strip takes `wake_phrase_bare()` ("Echo", not "Echo (de-DE)" on an Echo with two "Echo" sets).
      Second review: the VAD vetoed every frame under 2, but inside commands it dips under 2 for up to 0.44 s (mostly
      to 1) and aggressive ends after 0.45 s: now a veto only at 0 (`ring_speech`: VAD >= 1 is speech).
      Open: the reporter's kitchen; background talkers / TV against the VAD (no capture); whether the Android Echos'
      HAL keeps the bits (else level only there).
- [~] Arbitration score from the front end (2026-09-30): stock's numbers instead of our own SNR of the mic stream.
      `wake_pryon.c` inflates the result metadata (stock libz.so) for the keyword's place on the front end's clock,
      `main.c` hands it over and reads voiceEnergy / ambientEnergy (FINDINGS.md "Listening mode"); score =
      1000 * log10(voice / ambient), the unit of the old score, which stays as fallback (no marks in the stream, lipc
      fails, PC build, simulated detection) and is logged beside it. Reading it starts the front end's utterance state
      and diagnostics: LASP_CMD_NOTIFY_ASR_STREAM_STOPPED when the Echo loses, answers without a pipeline, or the
      pipeline ends. Checked: metadata parsing under qemu (fake_ha.py --qemu, and pryon_test on a file with a capture's
      low bits: 8823 / 9559 ms for a 770 ms keyword); the lipc line by hand as the daemon's user on the Echo
      (`{"voiceEnergy":10690,"ambientEnergy":66408,..}`, 150 ms); fake_ha_arbitration passes (its scores are given).
      Not done: a spoken wake word on the Echo (the log then shows both scores), two Echos, biscuit and radar (their
      libasp unread: the fallback applies if the property is missing)
- [~] Arbitration with Kiosk Satellite (asked 2026-10-05; analysis in `docs/kiosk-arbitration.md`): theirs is UDP
      broadcast on 2330, plain JSON claims (phrase, dB over the noise floor), ±400 ms window, no authentication, no
      priority, no "answers" message. Done 2026-10-06 as a second mode rather than a bridge: setting
      `arbitration_mode` (`hassmic` default / `kiosk`), page-only, the page compares the two. Kiosk mode speaks only
      their protocol, as they designed it (three copies at 0/15/30 ms, ±window, highest e, lower id on a tie; no
      priority, always waits), window `arbitration_window` 100-500 ms (400). Score: their formula on micAsr's last 3 s,
      frames lifted +30 dB first (micAsr runs ~30 dB under speech level, which would sit on their -75 dBFS floor clamp),
      plus the owner's `arbitration_offset` (-20..20 dB, default 0) added to e on the wire, to even out by ear.
      Beacons flag the mode (1 quiet + 2 kiosk), so own-mode Echos do not wait and the page warns of mixed modes.
      Firewall: `lockdown.sh` admits UDP 2330 while `state/config` has `arbitration_mode=kiosk`. fake_ha_arbitration
      (fake kiosk socket): wire format, loudest wins, kiosk louder silences both, other phrase and malformed claims
      ignored, no priority, offset flips the winner, back to own mode. Not done: a device test next to a real kiosk (calibrate the +30 dB lift,
      claim delay over Wi-Fi), the firewall rule on the Echo
- [x] Clock from Home Assistant, times in the log (2026-10-06). Found: nothing sets the clock behind the egress lock,
      the Dot 2 was 83082 s behind. hassmic asks Home Assistant (ESPHome GetTimeRequest 36, aioesphomeapi answers it
      itself) on each keyed link once it subscribes and every 6 h on its pings; `clock.c` hands "<epoch> <boot clock as
      /proc/uptime>" to root (state/clock); `main.sh` netwatch adds the time since, `date -u @`, `hwclock -w -u`, setprop
      `hassmic.clock.synced`. Log: hassmic's stderr/stdout through a pipe to a reader process ("hassmic-log",
      double-forked: Amazon's DHA module `wait()`s for its idme child and with SIGCHLD ignored that waited for the reader,
      hassmic never opened its ports - seen on the Dot 2, fixed before commit), stamps "2026-10-06 15:41:29.417Z" or
      "boot+31027.076"; drops the idme tool's 3-line error (4x per signing) and the DHA module's setgroups warning.
      Scripts: `say` / `stamped` in main.sh, boot.sh's one line. mksh is 32-bit: all shell numbers stay below 2^31.
      Dot 2: clock set 83082 s, RTC follows, stamps UTC from then on, viewer shows local time. Tests: fake_ha_esphome
      (state/clock only from the keyed link), fake_web (boot+ stamps), fake_ha_arbitration (UTC stamps); clock_set's
      branches run under the Echo's mksh with stubs
- [x] Time from the internet (2026-12-02, discussion #268; setting `internet_time`, off).  `sntp.c`: SNTP (RFC 4330) to
      pool.ntp.org or the owner's server (`state/ntp_server`, page `POST /api/time`; exported after the switch as
      `internet_time_server=`, settings.c's one line that is no row of the table), each of up to 4 addresses 2 s, on a
      connected `net_socket` (the egress lock: hassmic's real group; the answer by the firewall's RELATED,ESTABLISHED);
      taken only to our 64 random bits as the originate time, mode 4, version 3-4, stratum 1-15, LI not 3 (Kiss-o'-Death:
      its code on the page), from 2026 on and below 2^31 (mksh); the time at receipt is the transmit time plus half the
      delay less the server's own time, handed as "<epoch> <boot clock less the fraction> ntp" (`clock_from_ntp`, never
      within 30 s of Home Assistant's handoff nor once the clock is Home Assistant's).  Root's `clock_set` takes the third
      word, ignores "ntp" while `hassmic.clock.from` is `ha`, sets that property before `hassmic.clock.synced` (an older
      main.sh reads "<at> ntp" as not understood: the page says root did not take it after 30 s).  Again every 6 h,
      after a failure 15 s doubling to 30 min.  `clock_ha()` (Home Assistant's since boot) for the plugin index's
      serials (`pi_clock`); `clock_synced()` (anyone's) for certificates and log stamps.  Page: `/api/state` `clock`
      (`warn`: not set past 2 min after start, `HASSMIC_CLOCK_GRACE_MS`), a red callout on every page linking to
      `#/system/internet_time`, the System page's card Time (Clock, the switch, Time server).  Tests:
      `tests/fake_web_time.py` (a stand-in server on loopback, `HASSMIC_NTP_PORT`, root played through
      `HASSMIC_CLOCK_FROM`; clock_set cut out of main.sh with stubs).  Not run on an Echo yet.
- [x] Log viewer on the settings page (2026-10-06): `GET /api/log/0|1`, signed, tail of 2 MB of `boot.log` / `.1`,
      Sendspin pairing token blanked (signed is not encrypted: a sniffer reads the answer); filter, older part, download.
      Kiosk claims logged once a second at most (unauthenticated, and `boot.log` is on flash: /data, mmcblk0p16 ext4).
      fake_web: both parts, token blanked, 401/404; fake_ha_arbitration: 200 claims at once give 1-3 lines
- [x] Rename on the settings page (2026-10-06): display name (`state/name`) and, confirmed, the node name (`state/node`);
      node stays derived from `NAME` otherwise. HA's ESPHome manager (dev, 2026-10) keeps the entry on a new name with
      the same MAC and just stores it; entity ids stay, so arbitration's `sensor.<node>_arbitration_handoff` lookup misses
      after a node rename until they are renamed in HA. Restart via `state/restart` -> root `stop/start hassmic`. Not
      tried on a device yet. fake_web: refused names, both kinds, link not followed by `-S`. Bluetooth speaker delay
      also a page setting (`bluetooth_speaker_delay`, not exported).
- [x] Identify (2026-10-06, a user's idea: which Echo is which on a full desk): `zzz_rainbow` for 10 s (a loop, identical
      on donut/biscuit/radar) + `state_setup_discovery_beacon` (all three). Page header, per Echo in the list, HA button
      (`LIST_BUTTON` 61 / `BUTTON_COMMAND` 62, device class identify, diagnostic). fake_web: page, unsigned, HA button.
      Not seen on a device yet.
- [x] Fixed network address (issue #191, 2026-11-24; asked more than once: routers whose reservation list is full).
      System page "Network address", every model.  Root's wifi.sh `address`: refused where another device answers ARP
      for it, set, the router's ARP within 30 s, then up to 120 s for a TCP connection on the new address that was not
      there as it was set (`/proc/net/tcp`, ESTABLISHED or TIME_WAIT; the page answers one request a connection and
      closes first, so its connections sit in TIME_WAIT on the Echo), else back to what it had.  The Dots: Amazon's
      `dhcpcd-static` init service (donut, biscuit, radar, cannoli: `/system/bin/dhcpcd_static.sh`, label
      dhcpcd-static_exec, `dhcpcd -S ...` from `dhcp.wlan0.*`; never used by stock that we found).  Dot 2, 2026-11-24
      by hand: 192.168.103.250/22 in a second, routes, resolv.conf (8.8.8.8 added third by Amazon's hook), github.com
      resolved; back to `dhcpcd-wlan0`: its lease (BOUND) at once; init's stop kills it outright, so the address goes
      by `ifconfig 0.0.0.0`.  Then the whole chain from the page (this build, ota-push): kept in 14 s, the page followed
      it there, hassmic announced the new address (netaddr), Home Assistant back by itself.  After a reboot: back on
      the fixed address at boot+34 s by netwatch's keep, but wifisvc (still running) started its dhcpcd again and keep
      set it once more at +50 s: keep now waits until wifisvc is stopped.  Back to DHCP from the page: 2 s, the old
      lease.  Android: checkers (Android 7) took `addOrUpdateNetwork` with a `StaticIpConfiguration` (dumpsys: IP
      assignment STATIC) and stayed on its lease; `reassociate()` -> the fixed address ~14 s later (route in table
      wlan0, DNS from it).  Back to DHCP the same way: its DhcpClient asked for the address it had and the router gave
      it (192.168.103.212, then .213: the fixed one).  Whole chain on checkers through the API from a page: kept in
      32 s; DHCP again by root's request.  `mkwifictl.py --framework`: every signature on checkers, cronos, crown,
      athena (Android 9), cupcake.  Not tried: athena and cupcake on a device; the Show's own dialog in a browser (its
      voucher login does not finish in headless Chromium; the dialog itself was run on the Dot 2).
      The guided setup asks too (`fixed_ask` with the settings to start with, defaults from the Echo's lease;
      `fixed_set` after the preset: the request over adb, the PC's own GETs of the new address as the reach).  Its
      `fixed_set` against the Dot 2 over USB: kept, said so.  Improv (the phone's setup) has no field for it.
- [x] Roaming between the access points of one network (issue #234, 2026-11-25; reported on an eero mesh: a donut on a
      far node at -90 dBm, ~50 % loss, for hours, with another node 30-40 dB stronger).  Root's `scripts/device/roam.sh`,
      sourced by main.sh, `roam_look` every netwatch round on the models that stop wifisvc (device.conf `WIFI_SERVICE`:
      donut, biscuit, radar, cannoli; the Android models' framework roams).  Measured on our UniFi mesh (three APs, one
      SSID on 2437/2462/5500/5560; the IoT SSID offers 802.11k neighbor reports, not BTM or FT; a sister SSID offers
      FT-PSK and BTM) with biscuit (USB), donut, cannoli:
      *What does not roam today.*  wpa_supplicant `v2.6-devel-7.1.2_mbedtls` on every Dot (four builds, one source):
      no bgscan module (`bgscan simple`/`learn` absent; the `bgscan` field parses and does nothing: the reporter saw
      no scan, a cannoli's BSS entries were 35992 s old), `SIGNAL_MONITOR` FAIL (no CQM), `NEIGHBOR_REP_REQUEST` FAIL
      ("Insufficient RRM support in driver"), `WNM_BSS_QUERY` OK.  Amazon's own picker (`adptClntPickBss`,
      `adptClnt_bgscan`, `adptClntScanDfsChannels`) prefers 5 GHz at association: biscuit joined 5500 at -76 dBm with
      2462 at -59 there, 34 of 160 pings to the router lost; it does not pull back by itself (biscuit 15 min on 2462).
      The MediaTek drivers have firmware roaming (`roamingFsm`, neighbor requests, BTM, FT auth) switched off in
      `/system/vendor/firmware/wifi.cfg` (`DisRoaming 1`, donut and cannoli); `iwpriv wlan0 driver "SET_CFG DisRoaming
      0"` reads back 0 and starts nothing (no ROAMING event in a reassociation's driver log).  The drivers run
      wpa_supplicant's SME (`mtk_cfg80211_auth`/`_assoc`).
      *802.11r*: `key_mgmt WPA-PSK FT-PSK` or `FT-PSK` against the FT SSID: "Association request to the driver failed:
      err=22" at once on biscuit (gen2) and donut (gen4m), as issue #90's PSK-SHA256 (the 4-way handshake is never
      reached).  Cannoli (eero's backport of the MediaTek driver) takes it: associated, then the 4-way handshake failed
      on the wrong key (the FT SSID's PSK is another one, so no FT roam could be tried).  No FT offered: two of three
      driver families refuse it, and on cannoli an FT transition (the driver's FT authentication) is untried.
      *Moves.*  `wpa_cli roam` alone: biscuit 2462<->5500 ~200 ms, 7 of 200 pings lost around it; cannoli (gen4m: a
      deauthentication and a fresh authentication) once went to another AP than the one named (Amazon's picker) and
      once hung 5 s in authentication and fell back, ~90 pings lost.  With the target pinned (`set_network <id> bssid
      <target>`, roam, `bssid any` at once): cannoli both ways landed where told, 160 and 240 ms, 1-2 of 160 lost.  A
      roam to a BSS older than the table keeps (no scan for minutes) answers FAIL: roam.sh moves only right after a scan.
      *Scans while associated* (age of the current BSS back to 0): 4 channels 0.5 s, every channel 3.2 s (biscuit) and
      4.2 s (cannoli); the reporter's donut ~6 s.
      *roam.sh*: weak = signal_poll under -70 dBm for 3 rounds (30 s); then, where the AP's Extended Capabilities say
      BSS Transition (bit 19), a BTM query (reason 16) and one round for the AP to move it (wpa_supplicant follows the
      request itself); then a scan, every channel first and at most every 10 min, the network's own channels (learnt
      from every scan: the stand-in for a neighbor report) in between, one a minute, then 2, 4 and every 5 min while none
      is found (one router far away has nothing to move to; a level of -9999 or 0 counts as none); a candidate 8 dB stronger
      and at least -67 dBm, pinned, roamed, unpinned; a target that does not take within 5 s: pinned back to the old AP
      and roamed there at once (issue #282, below), then unpinned, the target left alone 10 min (doubling to 1 h, a hold
      per target, 8 kept); 60 s of
      quiet after any change.  A pin a killed netwatch left (`wifi/roam-pin`) goes at the next round; a network the
      owner pinned is left alone; the setting `wifi_roaming` (System page, on, exported) off: nothing but the record.
      Every change of AP said in boot.log (ours, the AP's, the supplicant's own after a lost link) and kept for the
      page (`wifi/roam`: the AP and the last 5 moves; wifi.c, the Wi-Fi row; the signal from /proc/net/wireless, which
      the MediaTek drivers fill as an unsigned byte: 199 = -57).  Thresholds as Apple's and Android's rules of thumb;
      measured here: -73..-76 dBm lost 20-45 % of pings, -54..-64 under 4 %.
      On the Echos with roam.sh alone (looks every 10 s, real wpa_supplicant): biscuit parked on 5500 at -74 moved
      itself to 2462 at -54 in 360 ms after its minute and one scan, learning 2462/2437/5560; cannoli (thresholds
      loosened to make it move on this mesh) to the AP its picker had refused before, 340 ms, unpinned after.
      `tests/fake_wifi_roam.py` (fake wpa_cli with the picker, the country column of a Dot 5's scan_results, BTM),
      `tests/fake_web_wifi.py` (the page's JSON).
      [ ] the BTM query against an access point that offers it: none here takes it on the IoT SSID (UniFi's "BSS
      Transition" off), so only its decision and the fake were run; the radar not tried (same driver family as biscuit).
      [ ] 802.11r on cannoli, whose driver takes an FT association: needs an FT network whose key we have.
      Issue #282 (2026-12-01, radar, FRITZ!Box 7590 + 6490 Cable + FRITZ!Repeater 1200 AX, one SSID, WPA2-PSK only): every
      authentication to the repeater (both bands, -63..-65 dBm, the Echo on the 6490 at -73..-79) timed out, by roam.sh and
      by a manual `wpa_cli roam` alike.  roam.sh unpinned after its 5 s; wpa_supplicant went on to its own 10 s, then
      Amazon's picker tried every BSS of the SSID strongest first, ASSOC-REJECT status 16 after 9-10 s each, until one
      took: 43-65 s off the network, 44 % of pings lost, every 2.5 min (one hold for all: the repeater's other band was
      the next target).  The boot's 74 s to Wi-Fi looks the same (the picker starts at the repeater).  Now: back to the
      old BSS pinned at once (`rm_go ... back`: `roam`, or `reassociate` when there is no current network to roam from),
      within 10 s or left to wpa_supplicant; holds per target.  The fake's `hang`.
      [ ] the way back on a device (radar), and why the repeater never answers the Echo 2 (dmesg, `wpa_cli bss` asked).
- [~] No IPv4 address after a boot: wifisvc never started DHCP (issue #289, 2026-12-01, a user's second-hand Dot 5,
      once in about six power cycles, one unit of four).  wpa_supplicant COMPLETED at boot+31 s, `init.svc.dhcpcd-wlan0`
      never set, wifisvc `running` for 5+ minutes, only SLAAC's IPv6 on wlan0; logd's chatty throttling dropped
      wifisvc's lines, so why it skipped DHCP is unknown.  `setprop ctl.start dhcpcd-wlan0` by hand: a lease within a
      second, netwatch stopped wifisvc, Home Assistant connected.  netwatch started wifisvc only when it was not
      running, so a running but stuck one was never helped.  Fix (main.sh `dhcp_nudge`, the reporter's patch reworked):
      the fourth look in a row on the network with no address and neither of init's dhcpcd services running starts
      `dhcpcd-wlan0`, as wifisvc does at every boot (every Dot's firmware has the service); a fixed address then goes
      the usual way (keep, once the address stopped wifisvc).  `tests/fake_web_wifi.py`.  Not yet seen fire on an Echo
      (the reporter's four Dots run the patch: every boot since got its lease the normal way).
- [~] Wi-Fi switch on the settings page (2026-10-07, asked: scan plus a name typed by hand, password before or after
      picking, back to the old network if the new one fails, warn about the new address). hassmic (puffin) may not talk
      to wpa_supplicant: `state/wifi-request` for root (`main.sh` ota_watch, every 2 s) -> `scripts/device/wifi.sh` in the
      background, answers in root's `/data/local/hassmic/wifi/` (status, scan, result, lock/). The password: sealed by
      the page with K (BLAKE2b key stream over the request counter, `web.c` unseal, `crypto.js` seal, padded to 64 bytes);
      `wifi.c` turns it into the PSK (PBKDF2-HMAC-SHA1, 4096) and only that goes to root (0600 request, removed on read)
      and into `wpa_supplicant.conf`. Switch: add + select in wpa_supplicant only; kept once `wpa_state=COMPLETED` on
      it (30 s), an address and the router answers ARP (`/proc/net/arp` flags 0x2 after one ping; 30 s); then every
      other saved network goes (asked: no fallback to an old network once the new one works; P2P groups, disabled=2,
      stay), `save_config`. Else removed, the old network selected and the others enabled again (select_network
      disabled them), nothing ever saved. Why it failed from the furthest `wpa_state`: never
      associating = not found, 4-way handshake = password. netwatch: no wifisvc while `lock/` exists. WPA2-PSK and
      open only (SAE-only, WEP, EAP, OWE shown, not offered). `tests/fake_web_wifi.py`: real wifi.sh against
      `tests/fake_wifi_tools.py` (wpa_cli, ifconfig, getprop, ping...): escapes, merge, PBKDF2, wrong key, out of reach,
      no DHCP, silent router, replacement, open, save failure, replay, busy, interrupted, junk requests.
      Dot 2 (biscuit), 2026-10-07, over USB: wpa_cli as parsed (`get_network` prints no newline; key_mgmt of Amazon's
      entry "WPA-PSK WPA-PSK-SHA256"), toybox `ifconfig`/`ping -W`/`sed [[:space:]]`, no `ip`, no `head -c`; mksh's `echo`
      eats backslashes (`\x41` -> A), hence printf for SSIDs. Scan 5.3 s. Unknown SSID: notfound, back 4 s after the 30 s;
      wrong PSK on a real SSID: wrongkey (4-way handshake seen), back 6 s after; `wpa_supplicant.conf` md5 unchanged
      both times. Found there: back() let its own reconnect overwrite why (reported noassoc); fixed, fake now settles
      through ASSOCIATING. dhcpcd: init's `dhcpcd wlan0 -AdLK` (6.8.2), `-K` = no link events: 15 s on a missing network
      and back left address, router ARP entry (0x2) and `dhcp.wlan0.*` untouched, so the address-only check would have
      passed on another network with the old lease. Then `setprop dhcp.wlan0.result hassmic` + `dhcpcd -n wlan0` (a restart since 2026-11-15) and only
      a lease its hook (`95-configured`) writes counts; same network: RENEW in 1 s, switch in 5 s. Other subnet
      (192.168.100.0/22 -> DasImhof'scheTortenstueck 192.168.0.0/23): 17.8 s; there dhcpcd did see the drop (EXPIRE,
      CARRIER, a moment of IPv4LL) and REBIND gave 192.168.1.242, router 192.168.0.1; lockdown re-applied with the new
      resolvers by itself; Music Assistant back at once, Home Assistant after 3 min (zeroconf: mDNS announced the new
      address, checked from the PC). Whole chain through the page API with the biscuit build in /data and a root loop
      for main.sh's part: sealed wrong password -> wrongkey; the real one -> PBKDF2 on ARM right (switched); back from
      the new address with a fresh login, page lost the Echo (as meant), USB: ok on the old network. Also found: the
      page showed the old network while on the new (status written only on link up): netwatch now writes it on every
      change of address. And `wpa_cli reconfigure` (cleanup) took wlan0's socket in /data/misc/wifi/sockets away until
      wpa_supplicant restarts; wifi.sh then talks to the global one (`-g@android:wpa_wlan0 IFNAME=wlan0`, Android's
      way), checked on the Dot 2 with a scan and a failed switch. Not on a device: main.sh's dispatch and netwatch
      parts (an update brings them), the page in a real browser against the Echo.
      IPv6 (issue #319, PR #320, 2026-12-08): on a network with router advertisements and DHCPv6 a Dot 5 went back
      with "no address after 30 s" on its lease: `95-configured` (md5 the same on all ten models that have it) writes
      `reason` at every event and `result`/`ipaddress` only at IPv4's (and STATIC), and `dhcp.wlan0.reason` read
      BOUND6, REBOOT6, ROUTERADVERT after it (the contributor's Dot 5, 8349).  `online()` takes `*6|ROUTERADVERT`
      beside the lease's own reasons (dhcpcd 6.8.2's IPv6 reasons all end in 6); freshness stays `result` (set to
      `hassmic` before each start), the address and ARP.  `dhcpcd_static.sh` is dhcpcd with `-S` and no `-4`, so
      `static_up()` takes them after STATIC too: by reading, not seen on a device.  Switch with REBOOT6 left: 7 s on
      the Dot 5.  Fake: `reason_after_lease` per network, both ways (IPv6's taken; TIMEOUT, INFORM, NOCARRIER refused).
- [x] Echos dropping out of each other's network (2026-10-07, seen on the settings page: the Echo Dot missing from
      the Echos list for seconds, then back). Watched from all three for 5 min: the Echo Dot heard both others' beacons
      every 30 s (max age 29 s), both others heard its beacons only every 90 s (max age 72/74 s, PEER_TTL_MS 75 s: out
      for ~15 s each cycle, out of rounds too). A wired PC on the VLAN got all of its beacons. Counting rule on the
      Dot 2 (iptables, no target): the lost ones never reached its kernel. From the wired PC, broadcast vs unicast to
      the Dot 2, 60 each: 44/60, 51/60, 48/60 vs 60/60 every time; on the other AP 54/60. Not power save (driver log:
      PS mode CAM since boot; DTIM skip 0; autosleep off, no suspend). The PC's own Wi-Fi card on the same APs, at
      -71 dBm against the Echo's -61, from a spare address (raw frames out of the wired card): 113/120 broadcast,
      120/120 unicast. hassmic stopped: 59/60. Cause: the BLE scan (30 ms per 320 ms, ble.c) has the shared antenna;
      APs never repeat broadcasts. Unicast to every peer was tried and dropped (traffic grows with the square of the
      Echos, claims' copies multiplied). Instead: ble_quiet(1000) when a round starts (main.c wake_heard), so an Echo
      that heard the wake word hears the others' claims: 40 broadcasts in 0.8 s, 4 times each, 136/160 scanning vs
      158/160 in the pause. Beacons every random 20-40 s (no sender stuck in a bad phase), PEER_TTL_MS 150 s (about four
      missed in a row); Dot 2 with it, 5 min: never dropped the Echo Dot (longest gap 59 s). Then 5 min (about ten
      missed, asked): an unplugged Echo stays listed and waited for that long. With that, a restarted Echo (same
      identity) is still counted by the others, so they did not answer its first beacon and its own list stayed empty
      until their next one (up to 40 s; also what was seen first on the page after a push; fake_ha_arbitration's
      action step flaky past its 60 s). F_HELLO (flags bit 4): its beacons for 40 s after a start or a join; members
      answer at once; answers never carry it (two hellos would answer each other for ever); older builds ignore it.
      Still flaky 1 in 3 after that: a newcomer restarted 1.1 s after the last one got no answer (members answer
      newcomers once a second at most), sent its next beacon only after LONER_MS 10 s, and started a network of its
      own at DISCOVER_MS 5 s, which the member then joined. A lost broadcast does the same. Now a newcomer asks every
      LOOK_MS 1.2 s during its first DISCOVER_MS. The other two still on
      the fixed 30 s / 75 s until updated.
- [x] Arbitration key handoff through HA tags (2026-10-07, issue #8: three Echos on the latest beta, all with the
      settings page's "handoff entity under another name" warning). HA 2026.9 names entities from area + parent device +
      device + entity name (`helpers/entity_registry.py` `_async_get_full_entity_name`, default parts AREA,
      PARENT_DEVICE, DEVICE, ENTITY, user-configurable in the registry's `entity_id_parts`; #179996, #183610): the
      issue's ids were `kitchen_echo_dot_kitchen_arbitration_handoff`, so `sensor.<node>_arbitration_handoff` never
      matches once a device has an area, and they had joined through the action. Nothing HA sends a device names an
      entity id (ESPHome API checked: state responses answer an id the device names; templates render in events and
      actions, but only actions answer, with permission). Sub-devices without an area would dodge the area, not the
      parent-device part. Tags do: `tag.async_scan_tag` makes `tag.<slug(tag_id)>` (`object_id_base=tag_id`, no device,
      no area), state = last scan (ISO, ms), and the esphome manager fires `esphome.tag_scanned` in its is_event branch,
      before the permission check. So: tag `hassmic_<pub hex>` scanned every 10 s (12 times, then every 5 min; back to
      fast at most once per 5 min on a new key, as anyone can make keys up) while an Echo outside a network is in sight
      or we are outside one; the other side polls `tag.hassmic_<pub>` every 3 s and confirms the key once the state
      differs from its first read (a stale tag of a removed device never changes; no clock needed); a confirmed member
      sends `T_GIVE` every 5 s, a newcomer takes one outside pairing only from a confirmed Echo for the network it
      beacons. Action after 30 s unconfirmed (was 20). The "Arbitration handoff" entity, `T_ENTITY` and the id search
      are gone (key 38 kept free); older Echos meet new ones through the action. Merge in the host test ~20 s.
      fake_ha_arbitration (fake tag integration): merge without actions, scans stop once in one network, a forger with a
      stale tag and a forged `T_GIVE` gets nothing, no tags = action, tags again = in without permission. Not tried
      against a real HA yet. On the three Echos (2026-10-06 23:11, network key removed on all, restarted together):
      radar started a network after 5 s, all three tags scanned at 23:11:28, both others confirmed and joined by
      23:11:31 (23 s in all), no action, no pairing; so HA 2026.9 names the tag entity `tag.hassmic_<pub hex>` as expected.
      The 30 s run from the newcomer's first beacon or our link to HA, whichever is later (`ha_since`, 2026-10-29): CI's
      arb-join failed so (runs 40560756025, 2026-10-27, and 40914090327, PR #78, 2026-10-29), HA linked 1.3 s after both Echos started (at
      0.1 scale: the action at first + 3 s, the tag, which needs both links and up to two scans, confirmed 0.2 s later).
      HA connecting 1.0, 1.5, 2.0 s late to both: the old rule handed through the action in 6 of 6, this one in none.
- [x] Claim copies spread (2026-10-06): after the rejoin, a wake word heard by radar (score 5836) and biscuit (2187)
      was answered by biscuit and HA turned radar away as a duplicate. biscuit's log has no claim from radar in 2 of 3
      rounds (donut got it, 28 ms after biscuit's), only radar's "answers" 188/279 ms later; claims seen elsewhere
      arrived -17..+59 ms from the own detection, so not the 200 ms window: both copies, sent in the same ms, were lost
      together. Now claim and "answers" go out at 0/30/80 ms (`COPY_MS`, loop woken by a pipe so they leave on time;
      kiosk copies too). fake_ha_arbitration: copies at 0/31/81 ms.
- [~] Arbitration window learned (issue #27, 2026-10-12). Report: two Dot 2s (biscuit) behind a Fritz!Box, 1.5 days of
      boot.log: the other Echo's claim came a median 232 / 150 ms (p75 311 / 243, p90 387 / 312) after the own
      detection, 60 of 101 and 31 of 82 after 200 ms; the farther Echo answered in 16 / 19 rounds, 34 of them (all but
      one) with the louder claim arriving after the decision. Replayed: missed louder claims 18 / 19 of 39 / 45 at 200 ms,
      6 / 5 at 300, 2 / 2 at 400, 0 / 2 at 500. In their example round each Echo saw the other's claim 317 and 233 ms after
      its own detection, i.e. ~275 ms on the air and 42 ms between the detections: delivery (DTIM buffering of
      broadcasts for stations in power save, a multiple of 102.4 ms), not the engines. On the developer's network no
      claim over 175 ms. Now (`arb.c`): every member's first claim in a round of ours (until 1.5 s, so a window too
      short still sees what it missed; 0 if it came before ours) is a sample, the last 64 kept with the member's id in
      `state/arbitration` (`delay <id hex> <ms>`, older builds skip the lines). Window = 95th percentile (nearest
      rank) + 50 ms, over the samples of the members counted now and of each alone with 3 or more (the slowest sets
      it), within 150-1000 ms; 500 until 10 samples. Decision early once every member that takes part claimed, or one
      beat us (`arb_settled`, checked per capture block): the outcome cannot change then, so the window costs only when
      an Echo did not hear it. Setting `arbitration_window_auto` (on); off, `arbitration_window` (now 100-1000, both
      modes; Kiosk mode always waits it, nothing learned: their devices count claims within ±window, and their claims
      are unauthenticated). The log: each claim's lateness (`+233 ms`, `after the decision`), the window per round and
      why it ended, the learned window when it moves 10 %; the page's status line under the setting (`arb_status_json`
      `window`, members' `late_ms`). BLE scan paused for the window + 0.5 s (1 s at least). fake_ha_arbitration: both
      heard = decided after 0.03 s (was the 200 ms window); a fake third member signing with K, claims 300-355 ms late:
      learning 500 ms, learned 406 ms (its p95 356 + 50), each lateness logged as sent, the round nobody else heard
      answered after 0.50 s, fixed 200 ms misses the claim, a restart keeps it, a member out of rounds no longer counts.
      On the three Echos (2026-10-12 20:42, first "Echo" after the push): the Echo 2 and the Dot 2 both answered.
      Not the window: the Echo 2 (only echo-de-DE) claimed "Echo", the Dot 2 (echo-de-DE and echo-en-US) "Echo (de-DE)",
      the name `wake_words_scan` gives sets that share one, for HA's select; the keyword hashes differed, each passed
      over the other's claim (no `+ms` on it, no early end) and answered at its window's end. A bug since the region
      suffix came in. Now the claim takes the name without it (`wake_phrase_bare`; Kiosk mode's phrase too).
- [x] Rivals (forum #166, 2026-10-25): six Echos, several at opposite ends of a house, the wake sound later with each
      one added: every round waited the whole window for members that never hear what this one hears (`arb_settled`
      wanted a claim from every member counted). Two first takes dropped before release: a member that claimed in none
      of our last 4 of 16 rounds left out (an Echo that hears now and then, faintly, kept rounds waiting after each
      claim; a claim says nothing of whether it could win), then the nearest 8 of 32 rounds by own score, wait if one
      was a close call. Compared in `tools/arbsim.py` (synthetic: 5 rooms in a row, 6 Echos, talker at room hotspots,
      score = level - 20 log10 distance - walls (door open 6 dB, shut 20) + N(0, 2 dB), detection logistic at 12 dB,
      doors toggling at 1 % per wake word, window 400 ms, claims and "answers" 50-350 ms on the way; every Echo decides
      at its due or when a better claim or an "answers" reaches it; 3 seeds x 6000 wake words; time to the answer /
      best Echo not answering / two answering): always wait 368 ms / 0 / 0, never 30 / 0 / 100 %, oracle 30 / 0 / 0;
      last-4-of-16 368 (no better than always); a running mean of the difference 368 (bimodal by talker position:
      always "could"); a line of their score on ours, forgetting, no claim censored, 331 / 0.12 / 0.15 %; nearest 8 of
      32 176 / 0.16 / 0.43 %, 16 of 96 148 / 0.06 / 0.29 %. Now (`arb.c`, `rival_waits`): per member our last 64
      rounds, own score and its claim's difference (until 1.5 s; none; its priority beat ours), one
      `obs <id> <own>:<diff|-> ...` line each in `state/arbitration`. Share of close calls (beat ours or within
      `RIVAL_DB` 3 dB, a guess: the spread between two detections of one wake word is not measured), each round
      weighted exp(-|own - ours| / 4 dB) x 0.99^age, a close call 3 times (one after a run of quiet rounds counts
      sooner), prior 0.5 in 2; waited for above 0.15: 177 ms / 0.02 / 0.11 %. Same curve: 0.2 142 / 0.02 / 0.23 %;
      close x1 at 0.12 172 / 0.06 / 0.19 %; a stronger prior only moves along it. Both answered (each waited for
      nobody; Home Assistant's cooldown takes the first): kept as a close call (`round_.won`, `hw`), as in the sim.
      A new member: waited for twice at a score, then not unless close. A close call fades slowly (weight 3, 1 % a
      round: 13 quiet rounds in the test): time only. Its lateness leaves the window when not waited for; nobody left:
      the next capture block decides (`waits for nobody`), and the BLE scan pauses for what the round waits (main.c,
      after `arb_claim`; `arb_wait` gone), 1 s at least. Samples and rivals go to disk at most once a minute
      (`SAVE_MS`; up to 16 lines of 64 a round otherwise). Members on another wake word never claim ours: not waited
      for either. Page members `rounds`/`close`, the status line names those never close. fake_ha_arbitration_window,
      a fresh fake member: claims at 100 against 500 waited for twice (0.31 s, its claim ends the wait), then 0.02 s;
      one late 99999 (wrong Echo once), the next round waits 0.53 s; both answering kept as 0; restarted at 1500 (no
      round near): waited for, and it won. `HASSMIC_ARB_RIVALS=0` for tests of what happens in a round
      (fake_ha_stop_word: each Echo hears alone there). To do: real scores of both Echos for one wake word, then
      RIVAL_DB and RISK from them (arbsim with their spread).
      fake_ha_arbitration: "Echo (de)" against "Echo", the better one alone. The same run showed a sample booked to the
      wrong round: in the conversation test the other Echo's claim for the next wake word, 0.6 s later, went in as
      601 ms late for the round before. Now a new round takes back the last round's samples that came nearer to it
      than to that one (`delays[].ms` -1, not saved); the new round counts them as come first.
      Not done: on the reporter's two Echos (they offered to test a build)
- [x] Stale `-m` after the wake word migration (2026-10-06, donut kept going back to Alexa): `artifact-install.sh
      migrate` renamed `models/echo-de` to `echo-de-DE` and moved `state/wake_word`, but hassmic.conf kept
      `ARGS="-m .../models/echo-de/pryon.manifest"`; `wake_words_scan` added the -m path unchecked, so HA's select had two
      "Echo (de)", the user's pick landed on the dead one (`state/wake_word` = echo-de) and every start logged "cannot
      load ... trying Alexa". Now `wake_word_find`: an id matches itself, else the one set `<id>-<region>` (unique); -m
      only added when readable; a failed live switch sets the active one back to Alexa. On donut: `echo-de-DE` active.
- [x] Firewall service stuck at boot on the Echo 2 (2026-09-30, found when a push update got "the installer did not
      answer"): `main.sh firewall` scanned /proc/*/cmdline with `tr` for old lockdown watchers; a process (pid 209)
      exited between the open and the read, and radar's toybox `tr` (Fire OS 6572) then spun on the read error for ever
      (state R, ~100 % of a core). The service never reached `lockdown.sh watch` or the installer: **no `hassmic_out`
      chain for the 7 minutes of that boot** (OUTPUT accepted wlan0; otad, ace_otad, update_engine and PuffinApp were
      stopped by the satellite service). Killing the `tr` let it run on: 14 rules, first in OUTPUT. Fix: the scan reads
      with the shell's own `read -r -d ''` (returns on the error; checked on radar and donut). Pushed to both Echos
      (radar's first push update with the new build: Pryon metadata format the same as donut's under qemu, mixer takes
      listening mode). The factory copy in /system/hassmic of an installed Echo keeps the old scan until it is
      installed again; it only runs when no update is installed or one failed three times.
      Not done: a check at the end of boot that the chain exists (done the same day, next entries)
- [x] First spoken test of the three entries above (2026-09-30, user beside the Echo 2 "Küchen Echo", the Dot 3 further
      off, both on the new build, wake word "Echo", two commands):
      | | Echo 2 (radar) | Dot 3 (donut) |
      | 1: front end voice / ambient -> score (own score) | 870552 / 16962 -> 1710 (2458) | 169 |
      | 2: the same | 284756 / 26900 -> 1025 (1972) | 77289 / 67210 -> 61 (671) |
      The Echo 2 answered both times, the Dot 3 stayed quiet ("another Echo answers") and its front end left the
      utterance state ("Utterance end detected", "AFE Diagnostics stopped"). Front end on the Dot 3 took the times:
      "WWStartOffset from AFE timestamp:867 ms, WWEndOffset 299 ms, length of WW: 568 ms", "Calling new
      getSpectralFeatures API which receives WW start and end time offset" (no fallback). So the metadata path works on
      radar's Pryon and libasp too, and claims cross the two subnets (192.168.100.x / 101.x).
      Pipeline on the Echo 2: 1 without noise reduction, gain +23.2 dB, transcript "Wie geht es dir so?"; 2 with it,
      gain +26.4 dB, transcript "Und wie geht es dir so mit Noise Reduction?", 844 ms CPU for 4.3 s of audio (20 %).
      Both transcripts right; spoken at normal level near the Echo, so no verdict on quiet speech or on noise reduction.
      `pryon WARN .. {KWS} Bitmask frame indices (currentFrameIdx < wwEndFrameIdx), setting wwEndFrameIdx to
      currentFrameIdx since its within delta` on the Echo 2 before command 2: nothing new and harmless. The Dot 3's log
      has it since hassmic 0.1.0: of 235 accepted wake words 99 with this one (keyword end 1..7 frames ahead, delta 8)
      and 59 with "Invalid bitmask frame indices" (8..21 frames ahead), each followed by the normal accept. It is about
      the audio fingerprint in the result's metadata (the "FP" of JSON_GZ_AND_FP, which Alexa matched against known
      recordings of its wake word): its extractor is a few 10 ms frames behind the keyword's end when the result is
      built. hassmic does not use the fingerprint; the front end's times in the same metadata came through in that
      very detection (score 1025 from the front end).
      Not done: quiet speech at a distance with and without noise reduction, HA's recordings of it, a wake word where
      the two scores disagree about the nearer Echo
- [~] Noise reduction strengths (2026-09-30): two recordings from HA through the Echo 2, both transcribed right: without,
      speech -23.7 dBFS (active level) over a floor of -31..-35; with the 18 dB cap, -27.5 over -50, but the weak parts
      of words down to -35..-45 mid-sentence and artefacts audible to the user. Listening versions of one quiet capture
      at caps 6 / 9 / 12 / 18 dB (pauses -37 / -40 / -43 / -49 dBFS against -33 without): 18 too many artefacts, the
      others fine. So the switch became a select: Off, Low (6 dB), Medium (9), High (12); settings field 0..3 (a "1"
      from the switch reads as Low). Tried for a measure of the artefacts: log-spectral distance to clean espeak speech
      over the Echo's room noise gets better with every dB of reduction (SNR 6 dB: 10.9 dB at cap 6, 9.9 at 18, input
      12.3), so it does not show them; and the +24 dB around RNNoise made no difference (0 / 12 / 24 / 36 dB within
      0.2 dB): removed. Not done: a case where STT fails without noise reduction and succeeds with it
- [x] `scripts/mic-compare.sh` + `tools/mic-compare.py` (2026-09-30): the two scratch scripts of the listening mode
      hunt as a tool. Records micRaw (mixcap) beside hassmic's micAsr dump, `-l` with listening mode, finds the sentence
      in micRaw and prints both streams' signal to noise for its first 1.5 s, the rest and the last 1.5 s. On the two
      captures of that entry it finds the sentences (4.3..7.2 s, 4.5..8.7 s) and gives the hand-measured numbers
      (micAsr rest 2.1 dB without, 6.1 dB with listening mode). Run against the Dot 3 and the Echo 2 (mixcap from the
      installed update's directory); the Echo 2 was muted: it says "digital silence" instead of numbers
- [x] Pryon's two fingerprint warnings ("Bitmask frame indices", "Invalid bitmask frame indices", see the spoken test
      above) no longer go to boot.log (2026-09-30): `on_log` in `wake_pryon.c` drops them. Other Pryon warnings still show
- [x] Firewall check from the satellite service (2026-09-30): its 10 s loop in `main.sh` looks whether `hassmic_out` is
      first in OUTPUT; missing on two looks in a row it logs "== no egress lock ..", stops `hassmic_fw`, applies
      `lockdown.sh` once itself and starts the service again. On the Dot 3: firewall service stopped and the chain
      removed by hand -> lock back after 19 s (14 rules, first in OUTPUT), service running, one log line; a jump
      removed with the watcher running comes back through the watcher within 7 s without the check firing; no alarm in
      normal running on the Dot 3 and the Echo 2. Not covered: MODE=stock-online (no satellite service there; the
      firewall service's own scan no longer hangs), and the seconds before the satellite service starts at boot
- [x] Firewall check covers every rule (2026-09-30, issue #1 comment, Dot 3: stock's `-A OUTPUT -o wlan0 -j ACCEPT`
      missing after one boot; `hassmic_out` was first and only RETURNs, policy DROP, so nothing left the Echo: HA
      "unavailable", hassmic running, adb still up through the `--sport 5555` rule. Both checks only looked at the
      jump). `lockdown.sh`: the chain is one list (`rules`, worded as `iptables -S` prints it), loaded from it and
      compared with it. `keep` is the second list: stock's rules the satellite needs, same wording. OUTPUT: `-o wlan0`
      and `-o lo` ACCEPT. INPUT: `-i lo`; on wlan0 RELATED,ESTABLISHED tcp and udp, 16384:32767 udp and tcp, mDNS
      5353 (avahi announces the Echo to HA); icmp RELATED,ESTABLISHED; adb 5555 on stock's own condition
      (`persist.sys.usb.config` has adb). ip6tables: the lo, wlan0-out and RELATED rules, icmpv6, DHCPv6 546 (hassmic
      listens on IPv4 only but connects out over either). `load` appends those that are missing and sets INPUT policy
      DROP after them. `wrong` names what is off: a rule of the chain missing, changed, added or out of order; the
      jump not first in OUTPUT; INPUT policy not DROP; which of the kept rules are missing; without ip6tables, an
      interface with IPv6 on. The watcher applies again on any of these and logs which; `lockdown.sh check` is the
      same check without changing anything, and `fwcheck` in `main.sh` calls it. MODE=stock-online: same check, its
      own two-rule chain.
      How a stock rule gets lost: stock `firewall.sh` calls iptables without `-w`. Dot 3, two writers side by side:
      2 of 100 appends without `-w` failed with "Another app is currently holding the xtables lock" and were simply
      not there (the 100 with `-w`: all there). At `sys.boot_completed` its run takes 4.4 s on the Dot 2 (logcat
      `Firewall`), so a look of our watcher always falls into it, and the rebuild that follows is such a second
      writer. Seen on the first boot with this build (Dot 2): stock's `-A INPUT -i br0 -p udp --dport 1900` was
      missing afterwards (127 of its 128 rules there). Not proven to be what happened on the reporter's Echo.
      Checked: `check` on the Dot 3 (with ip6tables), the Echo 2 and the Dot 2 against the rules of a normal boot:
      nothing wrong, 0.23 / 0.16 / 0.15 s a look (cutting the OUTPUT rules out of the whole listing with `${x#*..}`
      took mksh 0.9 s: a listing of its own instead). On the Dot 2 (USB), by hand: each of the nine kept rules
      removed, INPUT policy ACCEPT, IPv6 on for p2p0, and earlier a chain rule removed, one added, DROP moved up: each
      named, exit 1. The new watcher in place of the installed one: two INPUT rules, the policy, the way out, the
      chain's DROP each back within 7 s with its log line, no duplicates. `fwcheck` with no watcher running: second
      look logs "== firewall rules wrong .. (iptables: missing: -A INPUT -i wlan0 -p tcp -m tcp --dport 16384:32767
      -j ACCEPT ..)", rule back, service started. Dot 3: rules loaded once by hand with the new script, then ip6tables
      rules removed (icmpv6, wlan0 out, 546, a chain rule, policy): named, back after the next load. `-S` wording of
      the stock-online rule read from a scratch chain (`--uid-owner 5008`).
      Pushed to the Dot 2 (0.3.0+65cb60d-dirty) and rebooted: the rules go up at "on boot" with INPUT already DROP,
      Wi-Fi and the address come up behind them, stock's run falls into our first load ("re-applied .. not first in
      OUTPUT" when its `ahe_out` went in front, then the resolvers), HA connected, `check` clean at 87 s. Four of
      the kept rules are there twice on that boot (lo in and out, icmp, 5555: ours went in before stock reached
      them); harmless.
      Loading in one call (same day): `load_once` puts the whole change into one `iptables-restore -w --noflush`
      (chain declared again = emptied, its rules, the old jumps out and one in at 1, the missing kept rules, `:INPUT
      DROP`), after one listing; `load` tries it twice, then falls back to the rule-by-rule loader (`load_each`), which
      still loads what it can when the kernel refuses a rule. Here `iptables-restore` is the iptables binary, takes the
      xtables lock and knows `-w` (all three models; `ip6tables-restore` on the Dot 3). A refused line commits nothing
      (rc 2). The input has to be complete before the call: with the listing inside the pipe the restore held the lock
      while the listing waited for it, for ever (first try, Dot 2). Dot 2, beside a loop of stock-style appends
      (no `-w`): 57 of them failed during 60 loads of 0.3 s (0.95 a load); rule by rule 38 during 6 loads of 4.7 s
      (6.3 a load; `-w` waits in 1 s steps, and once a `-w` append of ours failed as well). So about seven times
      fewer of stock's rules lost per rebuild, not none, and the chain is never half built.
      Checked on the Dot 2: plain load 0.7 s for the whole script; second jump + another rule in front + kept rules
      gone + policy ACCEPT + chain changed -> one jump, first, check clean; no restore tool (name changed in a copy)
      -> "!! iptables-restore failed twice: loading rule by rule", check clean; a group that does not exist -> restore
      refuses, rule by rule loads the rest with "!! hassmic limited to local addresses", DROP last. Dot 3: both
      tables loaded by hand through the restore tools, ip6tables rules removed and back. Pushed to the Dot 2 and
      rebooted: no fallback line, HA connected, `check` clean at 92 s, every one of stock's 128 rules there on this
      boot; seven kept rules twice (our first load fell into stock's 4.6 s run).
      Not done: the Dot 3 and the Echo 2 still run the old build (only the Dot 2 was updated); the stock-online
      watcher was not run. Not covered: stock's other rules (what Alexa itself needs in stock-online: Spotify,
      multi-room, Matter ports) can still be lost when a rebuild falls into stock's run, about one per rebuild
- [x] adb over Wi-Fi closed (2026-09-30, issue #1 comment: root adb open to the whole LAN without authentication,
      confirmed from another PC). On all three Echos: `ro.adb.secure=0`, `ro.secure=0`, `amazon.fos_flags.noadbauth=1`,
      no `adb_keys`, adbd listening on `:::5555`, stock's `-A INPUT -p tcp --dport 5555 -j ACCEPT` (firewall.sh adds it
      when `persist.sys.usb.config` has adb). The stock adbd does have key authentication (`adb_auth_client.cpp`,
      `/data/misc/adb/adb_keys`) but decides from `ro.adb.secure` (boot ramdisk on radar/biscuit, the system root on
      donut) and `/proc/idme/fos_flags`: switching it on means a change to what boot-root flashed, through TWRP, not
      by push update, and a lost key would lock USB out as well (no screen to confirm a new key). Not done.
      Instead `lockdown.sh` `adb_gate`, every run and every 5 s in both watchers (satellite and stock-online): open
      while `hassmic.adb.until` (uptime s, a property: survives a watcher restart, not a reboot) is ahead or
      `hassmic.conf` has `ADB_WIFI=1`, else `service.adb.tcp.port 0` + `ctl.restart adbd` (USB unaffected) and stock's
      rule taken out (`load_once`/`load_each`) and checked for (`wrong`: "port 5555 (adb) admitted"; `keep` has it only
      while open). hassmic's switch "Debug access (adb over Wi-Fi)" (`adbwifi.c`, config category) writes
      `state/adb-request`; the watcher sets 30 min (`ADB_SECS`) or 0 and removes it; `/data/local/hassmic/adb-open`
      (root's directory, so root never writes through a name the daemon controls) is the answer hassmic reports. The
      switch reports the request until it is taken, then the file; unanswered after 15 s the request is withdrawn.
      Opening is refused unless the command came over the keyed connection (before adoption anyone can connect).
      A request left over from before a reboot is dropped when the watcher starts. `main.sh` makes `hassmic.conf`
      root:root 644 before sourcing it: it was 666 on the Dot 2 and the Echo 2 (`adb push`), i.e. writable by the
      daemon, and root runs it.
      Dot 2 (USB), 0.3.0+1646bc1-dirty pushed: closed at the update, `check` clean, conf 644; request file -> "OPEN"
      within 9 s, `adb connect` over Wi-Fi gives root; end of window moved to 12 s ahead -> closed, rule gone, connect
      times out; `ADB_WIFI=1` -> open, a "0" request does not close it, line removed -> closed; rebooted with a stale
      request and `adb-open`: "closed, USB only (uptime 14s)" before `netwatch: link up`, both files gone, HA back.
      Over the ESPHome API with the device key (aioesphomeapi, beside HA): switch listed, off; on -> reported on at
      once, port 5555 and the rule within 9 s; off -> closed within 9 s. `fake_ha_esphome.py`: refused over plaintext,
      request/answer/expiry and the 15 s withdrawal. Builds for donut/radar/biscuit. Not done: the Dot 3 and the Echo
      2 (both only reachable over Wi-Fi: they close it at the push, set `ADB_WIFI=1` first to keep working as before);
      `wakeword.sh` over Wi-Fi (keeps `ADB_WIFI=1 # wakeword.sh` through its two reboots) not run.
      Gap found the same day: a new Echo that does not get adopted (or loses its key, or runs Wyoming) had no way in
      but USB, and on donut and radar that is soldered wires the setup says may come off. So the push port also
      opens it for the holder of the update key: `HMOTA-ADB1` -> 32 random bytes as hex -> EdDSA signature over
      "HMOTA-ADB1\n" + nonce (never a valid bundle, which starts "HMOTA1\n"; a fresh nonce each time, so a sniffed
      exchange does not replay) -> same request file -> "OK" once `adb-open` is there. `otatool adb`,
      `scripts/adb-wifi.sh`. `ota_push_test.sh`: right key opens, other key refused without a request, new nonce each
      time. Dot 2: `scripts/adb-wifi.sh` -> "OK ... open for 30 min" and root over Wi-Fi in 3.5 s. Left: hassmic not
      running at all, or the update key lost -> USB only.

- [x] Mute shown inverted on the Echo 2 (2026-09-30, user: button lit and mics cut, no red ring, HA "unmuted", each
      press the wrong way round). radar and biscuit ran with `privacy_latch = 0`: `buttons.c` counted KEY_MUTE from
      "unmuted", so a daemon started with the latch on (push update, restart) was wrong from then on (boot.log: two
      "mic mute button: 1" in a row = a restart between them). The state is there after all, not under
      `gpio-privacy` but in the keypad driver: `/sys/devices/soc/10010000.keypad/amz_privacy/state` (world-readable;
      read 1 on the Echo 2 with the button lit while hassmic said 0; `privacy_state` beside it read 1 too; DT
      `amz_privacy/hw_latch` = 0). Both boards now name it with `privacy_latch = 1`; same path in biscuit's
      `init.mt8163_amazon.rc`, not read on a biscuit. `buttons.c`: one `latch_check()` for every model (reports when
      sysfs differs from what was last reported), called on KEY_MUTE / the gpio-privacy event and once a second, so a
      lost event or a read before the driver switched heals itself; a named file that is missing falls back to
      counting, with a log line. Builds for donut/radar/biscuit, `fake_ha_esphome.py` all good.
      Pushed to the Echo 2 with the latch still on: "mic mute button: 1" and the mics-off sound at start, before HA
      connected (the old build said 0 there); the user then pressed the button both ways: ring and HA follow.
      Echo Dot 2 (biscuit) the same day: pushed 0.3.0+58b9b63 (its boot.log after the restart and after a reboot:
      from `ota/current`, HA connected, Bluetooth controller and A2DP up, Sendspin session, `tries` back to 0 after a
      minute). The file is there, world-readable, 0 with the mics on, no "counting presses" line. The reboot was not
      planned: `cat` on every file in `amz_privacy/` reached `power_button_state`, whose show function takes the
      kernel down (`gpiod_get_raw_value` on a NULL gpio from `get_power_button_state`, watchdog reset, last_kmsg);
      only `state` may be read. Rest of `board.c`/`device.conf` checked there: event1 `mtk-kpd` (KEY_HELP, KEY_MUTE,
      volume down), event2 `keys` (volume ±), `mtktscpu` = thermal_zone1, 30 `volume_step` animations, product
      `biscuit_puffin`, slot `_a`, hassmic as puffin with all ten groups, `probe.sh`: the five stock files identical
      to the pinned firmware (its `head -c` does not exist in the image's toybox, on donut neither: now `dd`).
      Live: `kill -USR1` (simulated wake word) → arbitration "this Echo answers", listening, wake sound, HA answers
      `stt-no-text-recognized`, idle; `kill -USR2` (action button) the same with the touch sound. micAsr dump, 28 s
      in a quiet room: -73 dBFS, -45 dBFS in the second of the wake sound (speaker and mics work, the canceller
      leaves that much).
      Not done on the biscuit: the button pressed with this build (latch 1, red ring, HA), a spoken wake word and
      command, a phone on A2DP. The last two reported working (issue #106, 2026-11-02, 2026.11.02.000053-beta set up
      from Windows 11 with firebreak): Alexa, and Echo and Ziggy de-DE from DAVS, through four Assist pipelines;
      microWakeWord (Hey Jarvis, microwakeword.com models); a phone on A2DP; request and reply text
- [x] System partition written from the running OS, no TWRP (2026-09-30, from issue #1: toybox `mount -o remount,rw /`
      fails because `/proc/mounts` names `/dev/root`, which does not exist, while `mount(2)` with MS_REMOUNT works).
      On all three models: `dm-0` named `system` spans the whole active slot (donut `system_b` = mmcblk0p14, radar
      and biscuit `system_a` = mmcblk0p13, same size), `ro=0`, `ro.boot.veritymode=disabled` (boot-root). `otatool
      remount rw|ro PATH` (walks up to the mount point: `/`, system-as-root) tried rw then ro on each, nothing written.
      `scripts/system/sysinstall.sh` does the writing: every script `sh -n`, product checked, each file staged as
      `.new` then renamed (boot.sh last), unchanged files skipped, remount ro on exit. `install-system.sh` uses it when
      the OS is up (`--twrp` the old way). Every bundle now also carries `boot.sh`, `otatool`, `sysinstall.sh`,
      `hassmic.rc`, `pryon_test`; `ota_watch` first has the bundle's own otatool verify it (it may become the one on
      /system). `ota-push.sh` pushes, asks the user to try it, and on "y" (or `--approve [host]` later: the version in
      `build/<model>/pushed-<host>`) sends `HMOTA-FACTORY1 <version>`: nonce challenge as for adb, the signature covers
      the version. hassmic drops `state/ota/factory`; `ota_watch` promotes `ota/current` only if its VERSION is that one
      and a running hassmic's `/proc/<pid>/exe` is its binary (not after a fallback, not a deploy.sh test binary).
      First version made it the factory copy automatically after a minute of running (`--factory`); the user wanted the
      approval step instead. 2026-10-02, with online updates, the user: no approval at all, every update (pushed or
      online) promoted after the shortest self test that means something: `main.c` selftest_thread once startup is
      through (capture open, wake word engine loaded, ports bound) and 1 s of mic audio came through the capture loop,
      30 s at most; `ota_healthy()` -> `state/ota/healthy` -> `ota_watch` -> `factory()`. `--approve`, `otatool factory`
      and `HMOTA-FACTORY1` removed. Trade-off: a version that passes and misbehaves later is the fallback too. Older installs get there with one push: the old `ota_watch` installs the bundle, its new
      `main.sh` handles the approval.
      On biscuit over `adb forward` to the push port: install by 0.3.0+1646bc1's ota_watch, then (automatic version) "sysinstall factory: 9 files written, factory copy is 0.3.0+aa353bb-dirty", `/` back ro, no `.new` left; with
      `tries` = 3 and a reboot it ran from `/system/hassmic` (lock up, HA/MA reconnected). Approval version: push without
      a terminal → "not the factory copy yet"; `otatool factory` for 0.0.1+nope → "FAILED … is not the installed update";
      `--approve` → "OK … is now the factory copy" (6 changed files), again → "already"; after a forced fallback
      (tries = 3, reboot) → "FAILED … installed but not what runs now". `tests/ota_push_test.sh`: approval with the
      key, another key, shell characters in the version, a bad signature. `install-system.sh "Echo Dot 2"` live: policy already
      patched, 0 files changed, stale `latency`/`VERSION` removed, rebooted into the factory copy, `/` ro.
      Not tried on a device then: the live policy write (only when the policy changes) and live `--uninstall`; both
      failed on a first install, fixed below (issue #2).
- [x] Light sensor and LED brightness in Home Assistant (2026-10-01). Stock's auto brightness is `ledcontroller`'s own
      (AutoBrightnessManager, `docs/re-platform.md` §1), not PuffinApp's, and it starts at boot without anyone asking:
      Echo Dot 2 with `ledctrl -a off -b 50`, rebooted, showed 9 again at 40 lx; radar and biscuit kept rewriting
      `persist.ledbrightness.bootup` under hassmic. So hassmic already had stock's behaviour and leaves it running.
      New: sensor "Illuminance" (the file the stock HAL reads: donut `0-0039/iio:device0/calibrated_lux`, TSL2572;
      radar/biscuit `0-0039/als_calibrated_lux`, TSL2540, after a `0-0029` TSL2584 path for another revision:
      `board.light_sensor`), switch "LED auto brightness" (default on), number "LED brightness" 0..100 (a level of its
      own switches auto off: the engine would overwrite it at the next change in light). Fixed level = one
      `ledctrl -a off -b N` (in that order within one call; two calls race). Nothing stock keeps the auto flag, so the
      settings file does (two more fields) and a fixed level is applied again at start. Level shown =
      `persist.ledbrightness.bootup`, which ledcontroller writes on every change, auto steps included; polled 1 s,
      lux sent at 10 % (≥ 1 lx) change or after a minute. `fake_ha_esphome.py`: entities, flicker not sent, fixed
      level turns auto off, settings kept (at the end of the test: its sleeps moved the mic checks' place in the 8.4 s
      capture loop and they failed).
      Echo Dot 3 (pushed, not approved): 67-68 lx in HA = sysfs, auto 13 (engine: 0.26 × 67 − 4.3); 60 → ring 60, auto
      off, file `0 60`; auto on → 74, 51, 26, 13 over 4 s (engine restarts from 98 and ramps); fixed 40, then
      `ledctrl -a on` as at boot (13) and hassmic killed: 40 again once HA reconnected. Echo Dot 2 over USB: 40 lx,
      auto 9, same sequence. Echo 2: builds, not tried. Left at auto on all Echos.
      Auto level to HA throttled (2026-10-11): it went 11/12/11/12 every 2 s to 2 min in HA's history at dusk. The
      engine is stock's and does that: settled, its average (fixed weight, so 60 s at 1 Hz) moves the ring once it is
      0.005 (half a step, ~2 lx) off, and in light near a step's edge the sensor's 1-2 lx flicker crosses it. Biscuit
      in steady light (81-87 lx): 19 for 40 s. Now sent at 2 steps off the last sent or after 5 min; fixed levels at
      once. The ring is unchanged (one step is ~3.5 % on donut's mute LED table); the user saw the mute LED flicker,
      not the ring. Not tested by fake_ha_esphome.py: the host build has no auto engine.
      Feature "Light sensor" (2026-10-17, off by default): still an entry in HA's logbook every few minutes with auto
      on (forum, 2026-10-15; number entities are not filtered from the logbook as sensors with a unit are). Off:
      no "Illuminance", the level goes to HA only on subscribe and when set. On: as before. `fake_ha_esphome.py`:
      no illuminance by default, listed and sent once switched on on the page.
      Illuminance damped (2026-12-23, forum): a room at 24-27 lx sent every swing (12 % against the 10 % rule) every
      2-10 s, and single 0 lx readings went out and back; within a week Illuminance was the second largest entity in
      the reporter's recorder.  Now (`luxfilt.h`): the median of the last 5 one-second readings (a lone 0 or spike never
      gets out, a light switched on shows after 3 s), then a change of 20 % (at least 2 lx), or any change after 10
      minutes.  The sensor is read only while the feature is on (nothing else here uses it).  The Show 8's TCS3400
      (athena, `docs/re-athena.md` "Light sensor"): gain, time and clear read before and after the colours, a reading
      whose two looks differ read again (3 tries a second), one with a channel at 65535 dropped (`lux_tcs3400_checked`):
      counts of one gain with another's are both the jumps seen under a lamp and a 0 (colours of a higher gain than
      clear's make the IR estimate as large as the colours).  `make unit-lux`, `fake_ha_esphome_timers.py` (12 %
      flicker and a lone 0 not sent).  Not tried on an Echo yet.  The reporter's is an Echo Dot (its generation not
      known), so the athena part is not theirs: there the 0s come from the driver's own `calibrated_lux` (the Dot 5:
      from `lux_tsl2540`), their cause not looked into; the median keeps them from Home Assistant.
- [x] Sound detection (Alexa Guard) as Home Assistant events (found 2026-10-01; stock path and model worked out, and
      built, the same day: `docs/re-aed.md` section 4). ESPHome switch "Sound detection" (off by default, in the
      settings file) and event entity "Sound" (8 types; smoke/CO merged, human presence left out). A window is dropped
      when the Echo played something in it. CPU 13 % of one core (Echo Dot 2, `aed_test`). `fake_ha_esphome.py`: entities, default off,
      event, announcement window dropped. `hassmic-qemu` on the stock model: glass clip gives `glass_break`, footsteps nothing.
      Echo Dot 2 (pushed, not approved), room audio, about 45 min with the switch on: a real cough gave `cough` in
      two windows in a row, twice; nothing else fired. The firmware ships Amazon's acoustic event detector on all three models
      (`/system/local/models/AED/`): 12 types with their thresholds in `AED.json`. `libAED.so` is only the AVS-SDK
      wrapper; `/system/vendor/lib/libaed.so` is MediaTek's crash reporter, unrelated.
      **Stock:** PuffinApp runs a second Pryon decoder on its one mic ring (`puffin-micStream`, fed from `micAsr`,
      the same as the wake word). It is off until the cloud enables it through `SmartHomed`, and it is paused by the
      front end's low-power sound detector. `SmartHomed` cuts the clip out of that ring and sends it to Amazon to
      verify or to report. The ring flashes cyan (with `state_sent_to_cloud.mp3` if the user's "acoustic
      confirmation" is TONE) when a clip goes out for verification. Only a verified event reaches the app or
      routines. Near-miss audio is uploaded for training.
      **Under qemu** (`src/tools/aed_test.c`, stock `libpryon.so`): the same API as the wake word, plus
      `PryonApi_SetAcousticEventDetectionResultCallback` and the client properties `AcousticEventDetectionEnabled` and
      `aed_<type>_enabled`. Without those properties nothing is reported. There is one report per 9.98 s window
      with all enabled types' scores, so up to ~10 s latency. ESC-50 clips:
      - found: dog, glass, snoring, water and real `micAsr` speech; a synthetic T3 smoke alarm 0.990;
      - not found: synthetic T4 CO beeps;
      - false hits: glassBreak on a dog, pouring water and a toilet flush; humanPresence on knocks and an alarm clock;
        beepingAppliance on a cough;
      - shared scores: smokeAlarm = smokeSiren = carbonMonoxideSiren, and cough = runningWater, in all 28 windows.
      Newer DAVS model (`scripts/artifacts.sh`, then `wakeword.sh`, 2026-10-01): retrained weights, smoke/CO
      threshold 0.845, the same results on all clips except a near miss on the CO beeps. The /system model is good enough.
      Open: played test sounds in the room (smoke alarm, glass, dog) and some talking or TV; whether to require a
      type in two windows in a row.
- [x] Whisper detection (asked for 2026-10-04, built the same day; `docs/re-whisper.md`). Binary sensor "Last request
      whispered" for the conversation agent's prompt template (`whisper_pryon.c`): one detector per request, fed from
      the start of streaming, scored on HA's VAD end, so the state is in HA before STT ends. Listed only with the
      model in `/data/local/hassmic/whisper` (`scripts/artifacts.sh`). `fake_ha_esphome.py`: unknown until a request,
      on at its VAD end. Live with HA (Echo Dot 2): fed from the start of streaming, the normally spoken wake word's
      tail took whispered requests to 641-979; with the first 0.5 s not fed, whispered 999/984, normal 1/0.
      Broken by the replay from the ring (2026-10-12: the stream waits for the arbitration round and the word's tail):
      the live audio at the start of streaming lay 0.8-1.7 s past the word's end, the 0.5 s skip on top. Echo Dot 3
      among five Echos (2026-11-13, "Alexa" whispered too, German, capture dump replayed with `whisper_test` on the
      Echo): 7 whispered requests 763/186/57/203/68/997/40 as fed (live: 764/192/57/215/68/997, the replay matches),
      890/989/943/993/992/975/978 from Pryon's word end, 962-998 from its begin; 8 normal ones 0-225 as fed, 0-1 from
      either. Now fed from the ring at the request's start (`whisper_from`: the tail's end, as sent to HA; the first
      block without a wake word; live with `-w remote`, no ring), no skip, cut-off 500 (AHE's) instead of the result's
      922. The detector is finished in a thread right after its end of utterance (backlogWait, session end, delete):
      its result came now and then only when the next request retired it. The sensor goes unknown at each run start;
      a request not scored logs why. Open: the live numbers with this build.
      Open: that the agent's template sees the new state in time (not checked with an LLM yet), other speakers.
      Background: stock has it on the device: `libpryon.so`
      exports `WhisperApi_*` (a detector of its own: audio in, end of utterance in, one `confidence` out, whispered
      above 500 as AHE reads it). Only AHE (the local "hybrid" engine) calls it, and only when Amazon's
      `ahap-policy` selects static Litespeed pipelines. Donut's policy (2026-09-21) selected caching, so the model was
      never fetched and the detector never ran. PuffinApp has no whisper code; for cloud requests the cloud decides
      from the audio, and the result inside AHE goes upstream only through a stub. API reversed from AHE's call
      sites. On the Echo Dot 2 (same libpryon): attributes `engineCompatibilityIds [1]`, model set load and the
      handlers work, and `createWhisperDetector` refuses a set without a whisper section in `pryon.config`.
      Model: DAVS `alexa-hybrid`/`whisper-static`, AHE's filter `ecid` "6" plus `modelClass` `odie-litespeed`.
      `tools/davs-fetch.py ... whisper` and the "Other artifacts" list of `scripts/artifacts.sh` ask for that with
      `locale` en-US, the only request DAVS answers (2026-10-05, Echo Dot 2's and Dot 3's tokens: 5 filter variants x 13
      locales, 64 x HTTP 404 each; no model per language, none per device type). Fetched 2026-10-04: a DNN on 64 LFBE plus a DNN speech
      detector, thresholds per locale (default 922, de-DE 862). `src/tools/whisper_test.c` on the
      Echo Dot 2, German commands from 1–2 m, one detector per command: whispered 996/995/998, normal 1/0/1, quiet
      voice 18/1/2; with 0.5 s before and 1 s of silence after the speech 997-999 against 0-8. Non-speech sounds
      score high (859), so only the command span may be scored.
- [x] Playing on a Bluetooth speaker (2026-10-01, `btout.c`, `a2dp.c`, `sbc.c`; `docs/re-a2dp-source.md`): the mixer
      keeps its own A2DP route; hassmic stands in for btmanagerd towards it. LIPC `com.doppler.audiod`
      `A2DPSourceConnect` `1:<12 hex>` / `0:…` switches the mixer's single output; the HAL's abstract sockets
      `.a2dp_ctrl` / `.a2dp_data` served as Fluoride does (CHECK_READY only with a stream, START acked once AVDTP START
      is), 44.1 kHz stereo s16 read paced (unpaced the HAL wrote 234 kB/s; paced exactly 176.4 kB/s, 0 drops over
      minutes). AIPC service uuid 0 through `libace_aipc.so` (`thread_option` 1, else `aceAipc_start` never returns),
      created as `btmanagerd_aipc_tmpfs` via fscreate; `alexa-off.sh` removes btmanagerd's `/dev/aipc/0`. Without it
      every route change stalled ~20 s (`lipc-set-prop` timed out at 10 s); with it 0.08 s. SBC encoder (analysis
      filter from the spec, joint stereo per subband, CRC): `make unit` decodes it with libsbc at every bitpool tried,
      SNR equal to libsbc's own encoder within 0.1 dB, first frame bit-identical apart from the CRC we got wrong at
      first. Radio: inquiry (class audio/video or service bits rendering + audio, strongest wins), Create Connection
      (paged every 10 s, then every 60 s), SSP / PIN 0000 only with the chosen speaker, AVDTP initiator (discover, caps,
      SBC 44.1 kHz joint stereo 16/8 loudness, bitpool min(53, sink max), open, media channel) or acceptor when the
      speaker configures our source SEP 0x30; SDP: A2DP source record added, AVRCP controller now categories 1 + 2.
      Checked on air, Echo Dot 2 with BlueZ 5.87 / PipeWire on the PC as the speaker: pairing, configuration (bitpool 53,
      MTU 1021, 8 frames per packet), route switch, reconnect with the stored key; a 48 kHz stereo tone through `mixplay`
      arrived at the PC as 1000.2 / 3000.5 Hz on the right sides, 74 s without a gap. Levels: PipeWire applied the
      Echo's 30 % as AVRCP volume (we answered as a phone's target), -31 dB more: the speaker link offers no absolute
      volume as target now. Volume model: a volume of its own while on the speaker, taken from the speaker
      (RegisterNotification INTERIM), Echo buttons / HA / MA set it (SetAbsoluteVolume), the speaker's CHANGED come
      back; mixer at full scale meanwhile (`core_speaker`), the Echo's own volume set aside in `state/volume.speaker`
      and restored before the route goes back. BlueZ refused the volume event (REJECTED, invalid parameter) while our
      controller record said category 1 only (`avrcp_volume_supported`, `volume_category`); the PC keeps the SDP
      records of the first pairing, so the fix needs a fresh pairing there: **absolute volume not yet seen working**.
      Not done: a real speaker; the speaker's own reconnect to us; echo cancellation with the sound coming from a
      speaker elsewhere (the wake word through loud music); choosing among several speakers (an ESPHome select's
      options reach Home Assistant only on connect, `manager.py` `device_info_and_list_entities`, so it would need a
      reconnect: kept as "strongest in pairing mode"); `BTUnpair` (line out) only switches playing on the speaker off.
- [~] Bluetooth speaker keep-awake (2026-10-12, issue #24: Echo Dot 2 + a speaker named "BT HIFI AUDIO", the first
      ~0.5 s of every reply missing, music fine, the wake sound no help). Not the stream: the mixer's keep-alive table
      (0x733e4, the names around `keepalive_strategy` in biscuit's `mixer`: Bose, UE, Tailgater, ~30) has no such name,
      so it plays continuously, silence as digital zero, and btout.c sends all of it (START/SUSPEND only with the
      route). Cheap receiver/amplifier boards by that name mute their amplifier on zero and unmute late. A silence
      pre-roll (the issue's idea) would not wake them. Now setting `bluetooth_speaker_keep_awake` (page only, inside
      the speaker's card, off, not exported: per speaker; btout.c keeps it, state/config): a 20 Hz tone at -50 dBFS
      (amplitude 100) added under every block after the peak statistics, saturating, phase continuous. SBC at bitpool
      53 keeps such tones whole (sbc.c encoded, libsbc decoded: 1 LSB 0.82 rms in, 0.94 out; 32 LSB 22.64 / 22.64; zero
      stays zero). Open: whether the reporter's speaker counts -50 dBFS at 20 Hz as sound (its threshold, a DC/high
      pass before its detector); not tried with a speaker that mutes.
- [~] Bluetooth speaker: stay connected when off (2026-10-12, issue #25: music from Music Assistant on the speaker,
      replies, timers and sounds on the Echo; the reporter flips "Play on Bluetooth speaker" from an automation, and
      every flip was a full reconnect). **Decision**: no split by stream. The mixer has one output
      (`docs/re-a2dp-source.md`: routed, the Echo's speaker is silent), so the two ways to split were: (a) route the
      mixer only while music plays: replies during music still go to the speaker, and moving the route around each
      reply drags the music along, costs a gap, an AVDTP START plus the speaker's unmute (#24) per reply, and jumps
      Sendspin's latency (`btout_latency_us`); (b) feed Sendspin / the phone's A2DP past the mixer straight into
      btout's SBC encoder: the real split, but the front end then has no echo reference for the music the mic hears
      from the speaker (whether it uses the routed one is unmeasured either), so wake word and STT over music from a
      speaker nearby would get worse by an unknown amount; it would also lose the mixer's volume, equalizer and
      ducking, and ESPHome media player URLs share the TTS queue anyway. Neither was worth it for a niche wish. Instead
      the switch gets fast: setting `bluetooth_speaker_stay_connected` (page only, off, not exported: battery or mains
      speaker; state/config; a2dp.c gets it only while the feature is on, so switching the feature off still drops
      the link). Switch off then only moves the route (`btout_route`; the mixer switch took 0.08 s with our AIPC
      service, 2026-10-01); the link and AVDTP stay ("Bluetooth speaker" says "Standing by"); a link lost meanwhile is
      not paged for until the switch is on (a sleeping speaker stays asleep), one that calls us is kept. With
      keep-awake on too, btout.c's hal_thread makes the tone itself while not routed (zeros + tone, paced, same RTP
      stream), so AVDTP stays started: against the speaker's auto-off, and the mixer's START is acked at once on the
      way back (no AVDTP START, no unmute). That tone does not count as streaming for the BLE proxy's scan pause
      (`a2dp_streaming`), or the proxy would never scan again. Volume while standing by: the Echo's own; the speaker's
      buttons only update the value kept for the route (`btout_speaker_volume` gates both ways, set around
      `core_speaker`). The page lists the costs under the row and asks before switching on: the speaker taken from
      phones, battery, speakers that switch off anyway, whether the tone keeps one awake, constant airtime beside Wi-Fi.
      Open: not tried on a device yet; switch time on air; which speakers' auto-off the tone defeats.
- [x] First install from the running OS fixed (2026-10-01, issue #2: an Echo Dot 2 set up by someone else, guided
      setup). Four faults on the way, all first-install only: `firmware/<model>/images` was never created
      (`payload_dump.py` makes it now); adb gone for a moment between `deploy.sh` and the lockdown (now `wait_adb`);
      `otatool remount rw /system/hassmic` before that directory exists (realpath fails; also after `--uninstall`, so
      `/` stayed rw until the reboot: both now `/system`); and no new file can be made in `/` under the running OS.
      `/` is labelled `rootfs` on the ext4 system partition, a new file inherits that, and the policy has `file_type
      labeledfs` and `rootfs rootfs` associate but not `rootfs labeledfs`: biscuit `touch /hm-direct` → "avc: denied {
      associate } scontext=u:object_r:rootfs:s0 tcontext=u:object_r:labeledfs:s0", although `su` is permissive (the
      check's source is the file's label). Relabelling to `rootfs` is refused the same way. A file made in `/system`
      (`system_file`) and renamed into `/` keeps its label, also over an existing file (tried). `sysinstall.sh` stages
      files for `/` that way; `/sepolicy` and `/sepolicy.pre-hassmic` end up `system_file`, as TWRP's install left the
      backup. On biscuit: live `sysinstall uninstall` (base policy back, md5 = `device-logs/backup`, `/system/hassmic`
      gone, `/` ro), then `install-system.sh` with neither `/system/hassmic` nor the backup: 17 files, policy written,
      rebooted Enforcing with the patched policy from a `system_file` `/sepolicy`, hassmic from `/system/hassmic`, lock
      up, puffin stopped. Setup's unlock step now takes an Echo already unlocked (Fire OS on adb: stock has none) to
      TWRP with `adb reboot recovery` instead of asking for the unlock (biscuit: "unlocked already", TWRP up; donut's
      kamakiri and radar's amonet also leave TWRP on the recovery partition). Not tried: donut and radar first installs.
- [x] Ultrasound motion sensing (2026-10-01): tried, not possible with any of these Echos. donut's mics can: the two
      TLV320AIC3101 on TDM in (`TDM_Capture`, card 0 dev 1, 4 ch S32; mixer opens it at 16 kHz) record at 48 and 96 kHz
      with `tinycap` once `mixer` is stopped, and keys jingled over the Echo raise every band by ~40 dB up to 45 kHz. The
      speaker cannot: a 2-23.8 kHz sweep at -24 dBFS on DL1 (pcm6p, which feeds both the TAS2770 and the line out)
      reaches the mics at -22 dB at 2 kHz, -55 dB at 13 kHz and nothing past 13.4-13.6 kHz, the same with playback at
      44.1 kHz and with the mics at 48 kHz (the TAS2770 follows the stream's rate, `0x0a` = 0x17 / 0x37: no resampler).
      The DL1 loopback (`DL1_AWB_Record`) has the sweep clean up to 22.8 kHz, so the cut is the speaker or its output
      stage. 19 / 20.5 / 22 kHz tones at -12 dBFS: nothing over the -120 dB floor. biscuit and radar: the mic PCM
      (`amzn_mt_spi`, dev 24) is 16 kHz, 9 ch S24_3LE only (`tinypcminfo`); `TDM_Debug_Record` (dev 13) opens at 48 kHz
      x 8 but reads all zeros. Amazon's own "Ultrasound Presence Detection" (USPD) is in donut's firmware but off:
      `LASP_CMD_SET_ULTRASOUND*`, `UltrasonicPresenceDetector` in libasp, Alexa.MotionSensor in PuffinApp, no
      `*Uspd.tflite` models, no ultrasound section in AFE.cfg. A `mixer` record stream `ultraSound` exists (reports
      2000 Hz x 9 ch x 32 bit) but the HAL refuses it (`Could not open input stream -22`), and **mixer retries every 10 ms
      for ever after the client has gone** (35 % CPU, logd 18 %) until `stop mixer; start mixer`: do not open it.
- [x] Ultrasound motion through Amazon's USPD (2026-12-06, PR #288 by Mongey; `ultrasound.c`): where the firmware has
      the whole chain it is one client of `ace_sensorsd`: the virtual sensor "USPD" (stream 0x33), fed by
      `libaspevents.so` in `ace_sensorsd`, `libUSPDCatalog.so`, `/system/etc/sensors/uspd_wifi_csi.json`, ultrasound in
      the DSP firmware (`dsp_firmware.bin`; cannoli `dsp_cancheese.bin`).  In the firmware: laser, brownie, cannoli
      (NS6575/8349).  Not donut, biscuit, radar (libasp's `LASP_CMD_SET_ULTRASOUND*` names and the udss configs only:
      the entry above), checkers, crown, cronos, athena, cupcake.  Attaching and starting the stream switches
      ultrasound on (openAsp); range and sensitivity by LIPC `com.doppler.lasp` (0..2 each, read back with
      `lipc-get-prop`).  laser: the contributor's two Echos.  brownie (2026-12-06): sensor 1, `detected` 0x1/0x2 and
      `clear` 0x0 within seconds of walking past, range Low read back as 0; no denial with brownie's stock rules
      (data comes back over hassmic's own connection to `/dev/aipc/43/ss`, not by a connection into hassmic).
      `ace_sensorsd` restarted by hand: our client went with it and nothing more came, the sensor stuck on its last
      state; attaching again was refused (-27) while the library kept the dead client.  Now the library's disconnect
      handler (`aceSensors_registerDisconnectHandler`, `int (*)(void)`, one per process) marks it, the worker deinits
      the library and attaches anew.  The handler outlives deinit: cannoli, two restarts each after streaming was
      back, both seen.  The first sensor list after a restart blocks ~21 s and fails (-1); the retry 5 s later
      streams: ~26 s unknown a restart.  Where the handler cannot be registered (another one in the process first):
      the library is reset every 6th failed start (30 s).  Starts that keep failing leave LASP's ENABLE 1 behind
      until the setting goes off, then 0 (`asp_on`).  Stock's own clients do not recover: ledcontroller's ambient
      light loops "Duplicate attach rejected" every 2 s until ledcontroller restarts (brownie's init one, cannoli's
      root's `ledcontroller-hm`).  cannoli (2026-12-06): sensor 1, `detected` 0x1/0x2 and `clear` 0x0 about 30 s
      after, LASP 1/range 2 read back, no denial with its stock rules.  Mute (cannoli's button, 2026-12-06): no
      event for minutes after a `detected` (no `clear`): the front end hears nothing; the sensor would have stood on
      "detected".  Now unknown while `core_muted()` (`ultrasound_mute` from `mute_update`, soft mute too: the
      microphones are not ours to use then), events dropped, clear again once unmuted; the stream stays.
      `fake_ha_esphome_features.py` holds it on the PC (HASSMIC_FAKE_ULTRASOUND).  Not handled: a mixer restart
      (Amazon's UdssCampD re-enables USPD after one, `onLipcNotifyASRStatus`; we would stay attached and hear
      nothing).
- [x] Ambient temperature through Amazon's atsd (2026-12-07, PR #287 by Mongey; `ambtemp.c`): atsd (init's, user
      `ats`, at `sys.boot_completed`) reads the top board's TMP112 (2-004b) or AS6200 (2-0048), the thermistors and the
      load every 15 s and runs `/system/etc/atsd/atsd_model.tflite`; hassmic is its client through
      `libambienttemp.so` (AIPC service 204), as `libambtempsensor.so` in ace_sensorsd is (the "AMBTEMP" virtual
      sensor, stream 0x0a, every 300 s: the contributor's first version used both, now atsd's own library only, so
      ultrasound.c stays the one owner of the ace_sensors library, which it deinits after an ace_sensorsd restart).
      From the library's code (laser): `ATS_RegisterClient(cbs, const double *threshold)` -2 NULL, -3 registered
      already (one client a process), -4 no connection, `on_registered(status, id, double temp, accuracy)` called
      before it returns; Deregister/GetCurrentTemperature -5 when not registered; Deregister closes the connection
      only when its RPC worked (else `ats_rpc_deinit`, exported).  atsd's connection lost: the library's handler deinits
      and registers again after 5 s with the callbacks it kept; if atsd is not back then, -5 from then on and the
      worker registers again.  Echo 4 80f66d (2026-12-07, a trial of this build): registered, 24.3 °C, no denial
      for atsd; `stop atsd`/`start atsd` (12 s): "server 204 is down", a poll in that time failed -21 (not -5), AIPC
      connected again by itself and calls worked, but nothing registered us again (no on_registered, no callbacks):
      the first answer after a failed call now registers anew (`ats_rpc_deinit`, register); a restart between two
      polls is seen by no call, the 30 s polls carry on.  atsd restarted by hand starts from 0 °C and climbs 0.0625 °C
      per 15 s cycle, accuracy 1 (1.3 °C after 5 min); after a reboot it reads `/data/atsd/snapshot` (22.6 °C at
      boot+67 s; accuracy 0 until the clock is set, then 1): what atsd says is shown.  In the firmware: laser, cannoli (atsd, both libraries); donut, biscuit, radar, brownie
      have `libambienttemp.so` without atsd: the feature goes by `/system/bin/atsd`.  laser: the contributor's two
      Echos, 24.26 and 24.20 °C in Home Assistant, with `atsd` in laser's sepolicy connectto list (not checked whether
      it is needed: the callbacks may come over hassmic's own connection, as ultrasound's do).  Echo Dot 5 fc66a9
      (cannoli, 2026-12-07, a trial of this build, enforcing, no rule added): registered, 24.3 °C as atsd's log, no
      denial.  Its `libambienttemp.so` is another build than laser's (atsd the same file) and acts otherwise on
      `stop atsd`: a poll failed -1, the next -5 (the registration dropped), "registering again", -4 while atsd was
      down, registered once it was back; atsd restarted by hand started from 0 °C and climbed ~0.22 °C a 15 s cycle
      (accuracy 1); after a reboot 22.0 °C from the snapshot at boot+61 s, accuracy 0 at first.
      `fake_ha_esphome_features.py` (HASSMIC_FAKE_AMBTEMP, a stand-in atsd) and `make unit-ambtemp` hold it on the PC.
- [ ] Audio jack sensor (2026-12-07, PR #286 by Mongey; `jack.c`): whether a plug is in the 3.5 mm jack, as Home
      Assistant's "Audio jack" (binary sensor, device class plug), setting `audio_jack` (Features, off by default: a new
      entity nobody asked for otherwise; ESPHome only), on every model with a jack.  Every one of them has Amazon's
      build of MediaTek's accessory detector (platform driver `Accdet_Driver`, strings of each boot image); the Echo Dot
      5 has no jack and no such driver (only ASoC's generic jack code).  Three ways it tells, taken in this order:
      the input device `ACCDET` with an insertion switch (laser and brownie, one kernel: events), else
      `/sys/class/switch/h2w/state` (switch_dev_register in biscuit, radar, donut, cupcake, checkers, cronos, crown,
      athena; 0 none, else the kind of plug; read every second), else `/sys/bus/platform/drivers/Accdet_Driver/
      accdet_plugged` (all ten, the attribute every Dot's stock mixer reads; every second).  No board field: the kernel
      says.  Measured: laser (Echo 4 80f66d, 2026-12-07, read only and a trial of this build): `ACCDET` is event0,
      `SW=2080` (bits 7, SW_JACK_PHYSICAL_INSERT, and 13, SW_LINEIN_INSERT), `accdet_plugged` "0\n" (0664) without a
      plug, `/sys/class/switch` has extcon0 only; the trial chose the input device and said "no plug"; a cable
      in (19:34:40): "a plug in" at once, SW_JACK_PHYSICAL_INSERT set and SW_LINEIN_INSERT not (a plain plug; line in
      is a mode stock's app chose), `accdet_plugged` 1, the kernel's "accdet_report_status jack PlugIn", and the stock
      mixer by itself: AuxPluggedState 1, "EnableLineout", "ChangeOutput: to primary hal:lineout", OutputDeviceChanged
      AUX (the sound to the jack as on stock, hassmic not asked); out (19:39:20): "no plug" at once, the mixer
      "Disabling Lineout", back to the speaker.  The final build again: the input device, "no plug".
      donut (Echo Dot 3 dd7b93) and checkers (Echo Show 5 fdd111), a cable in each, 2026-12-07: `ACCDET` has keys
      only (`EV=3`, no switches: skipped), h2w 1 (0444), accdet_plugged 1 on the Dot 3 but 0 on the Show 5 (h2w first
      for that reason too), the driver's folder with its device's link (`1001b000.accdet`, `soc:accdet@`); a trial
      of this build on each took h2w and said "a plug in" at its start.  The contributor's two Echos listed it, "off".  donut: h2w said 1 with a plug in (2026-09, the speaker gain above).
      The input device's state read whole (EVIOCGSW) at the start and after every batch of events, the device gone:
      unknown, opened again every 5 s; a file unreadable: unknown, read again the next second.  `accdet_plugged` is a
      driver attribute, there with the driver built in whether or not a jack is: taken only with a device bound
      (a link in the driver's folder, `accdet` on the Echo 4).  The Echo Dot 5's ramdisk labels the h2w and
      accdet_plugged paths (Amazon's shared policy) and its mixer names them, but its kernel has no accdet driver.  Where the input device has SW_JACK_PHYSICAL_INSERT
      only that bit counts (line in is a mode, not known never to be set without a plug).  The contributor's first
      version crashed under HASSMIC_FAKE_JACK (a thread on a NULL device).  `make unit-jack` (bits, text, which source a kernel's files make it take,
      the thread against the stand-in; TSan, ASan clean) and `fake_ha_esphome_features.py` (HASSMIC_FAKE_JACK) hold it on the PC.
      Open: the other seven models (biscuit, radar, cupcake, cronos, crown, athena, brownie: which source each takes
      is from strings; the Echo Dot 4 with a cable is not on the network); a plug out on the Dot 3 and the Show 5; the Echo
      4's jack as line in (stock PuffinApp set that mode through AudioManager setAuxMode; nobody does here, so it
      stays line out).
- [x] Wi-Fi signal sensor (2026-12-07, PR #284 by Mongey; `wifirssi.c`): the station's level from `/proc/net/wireless`
      (wireless extensions, anyone may read it) as Home Assistant's "Wi-Fi signal" (dBm, signal strength, diagnostic
      as ESPHome's own wifi_signal), setting `wifi_signal` (Features, off by default: a new entity nobody asked for
      otherwise; ESPHome only: the poll starts with its link).  laser: the contributor's two Echos showed -64 and -67
      dBm in Home Assistant; `193.` = -63 dBm while `iw` said -63 (5 GHz, 2026-11-26).  The Dot 2's driver words it the
      same way (`199.` = -57, 2026-11-25, the roaming row).  One parser for both (`wifirssi_parse`; wifi.c's own went):
      a level over 63 is the unsigned byte, under -127 or 0 and above no reading (MediaTek's 0 while not associated:
      unknown, never 0 dBm).  Read every 10 s.  Home Assistant's recorder writes every state it is sent, so it gets the
      mean of the last six readings (`wifirssi_mean`; held against one reading, a level swinging 3 dB either side
      would be told every other reading; how much an Echo's level swings is not measured), told once it moved 3 dB, a
      smaller move once a minute at most (a 9 dB step after a report within the minute: -3 at the second reading, -6
      at the fourth, all 9 at the sixth; after a quiet minute: -2 at the first, -5, -8, and the last dB a minute after
      that).  No reading twice in a row: unknown at once; a single one is passed over (a reassociation or a scan may
      leave one; not seen yet).  Present wherever the kernel has the file: the `wlan0` row comes with the Wi-Fi driver,
      which the Android models' framework may load after hassmic started.  `fake_ha_esphome_features.py`
      (HASSMIC_PROC_WIRELESS, HASSMIC_WIFIRSSI_MS), `make unit-wifirssi`.  Not seen on an Echo yet: donut, cannoli,
      brownie and the Android models' rows (the parser takes either form).
- [x] Wi-Fi motion's hook lost with the driver (2026-11-13): an Echo Show 5 showed the sensor unknown for 37 h with
      `hassmic_rcpi4m` loaded: `/proc/hassmic_rcpi4m` AGE 134762780 ms, FRAMES frozen at 75444, and `wlan_mt76x8_sdio`
      newer than our module in `/proc/modules`: there Android's Wi-Fi HAL rmmods and insmods the driver on Wi-Fi off/on
      (NetWatchDog's restarts before #168), the patched `bl` went with the old text, the new copy was
      unpatched, and the module had no way back (permanent, no exit).  hassmic said nothing: a counter that does not
      move is "no new frame" (`r == -2`), never a failure, so the sensor kept its last state (unknown there, likely
      as a hassmic started after the freeze never had a reading).  Now: the module keeps the driver's name
      (`__module_text_address` of the hooked function; cannoli: `drv_mod`) and a module notifier
      (`register_module_notifier`) runs the same hook again at MODULE_STATE_LIVE of that name (init done, symbols
      listed; module_mutex not held there, so cannoli's `HM_LOCK` around `find_module` works as in init), GOING logs
      it and clears HOOKED; `HOOKED` in the proc file.  The proc entry is made once in init, not per hook.  `hook()` is idempotent
      (a call already to hm_fill counts as done) and runs under a mutex of its own; init hooks, registers the
      notifier, and hooks again, so a reload between the first hook and the registration (its LIVE heard by nobody)
      is caught.  The freeze message goes by `HOOKED`: 1 "Wi-Fi down?", 0 "unloaded or not hooked again", missing on
      an rcpi4m file "Wi-Fi down, or the Wi-Fi driver reloaded, which this older module does not hook again: restart the Echo if Wi-Fi is up" (the old module until a reboot).
      60 s is no quiet link: idle, 13-17 frames/s came from the access point (donut, checkers above), broadcasts ~2/s;
      and without frames nothing is measured, so unknown is the truth either way.  A driver found GOING (kallsyms and find_module still list it until it is freed) is not patched: hook_lock
      held from that check through the patch keeps its text, as its GOING notifier waits for the lock.  Only the
      hassmic side is tested (PC, a stand-in file); the module's re-hook has not run anywhere yet.  Athena's and cannoli's
      `Module.symvers` got the new imports' CRCs (`tools/kcrc.py --check` against their stock modules:
      register_module_notifier, strcmp, strlcpy; athena also __module_text_address, preempt_schedule, mutex_lock,
      mutex_unlock).  Whether the
      Dots' drivers are ever reloaded is not known (their init rcs insmod only the prealloc module); harmless there.  hassmic: the counter unchanged for 60 s (`FROZEN_MS`; 3 s on the PC) logs why once and sets the sensor
      unknown (`motion = -1`), and the first new frame resets the detector and the kind levels (a new link may sit at
      another level).  Test: `fake_ha_esphome_features.py` (the module's lines with a counter, stuck, moving again).
      Not yet seen on the Echo: a reboot is needed for the new module (the old one stays loaded).
- [~] Wi-Fi motion, experimental (2026-10-01, `wifimotion.c`): the receive level of the Wi-Fi radio as a motion sensor.
      donut's driver (`wlan_mt76x8_sdio.ko`, MT7668, gen4m) has CSI commands: `SET_CSI <mode 0/1> <wf 0/1> <frame slot
      0-3> <frame type 0 = beacon>` (argc 2 or 5, band fixed 0, role 1; command 0x4c to the firmware, 8 bytes) and
      `GET_CSI 0|1` (I or Q, up to 256 values, `nicEventCSIData` registered in the event table), but on 2.4 GHz
      channel 6 the firmware never sends any ("No CSI Data" for every variant; the RAM code is encrypted, 7.97
      bits/byte). `RX_STAT` works, also as puffin: RCPI RX0 (RX1 = 255, one chain), SNR, frequency offset, instant
      RSSI, FAGC, counters; ~10 answers a second from a shell loop. Recording at 10 Hz for 7.5 min (router one room
      behind the Dot, -52 dBm): scatter of RCPI over 2 s 0.57 empty room / 0.60 someone still / 1.21 walking (to
      2.2 crossing the path), mean RCPI 112 -> 115 and SNR 31 -> 34 while walking; single odd frames give 2.4 in an
      empty room. SNR, wideband RSSI and FAGC separate less. Detector: median of 3, scatter of 20, at least 10 of the
      last 20 over 1.2 x 1.15^(5 - sensitivity), 30 s hold. Replayed on the recording: motion at 18.7 s (leaving),
      123.6 s (walking), 323.6 s (leaving), 359.7 s (unknown), nothing in the still or empty parts. Entities only where
      the driver answers (biscuit: no private ioctls at all; radar likewise). ESPHome switch (config, off by default),
      binary sensor `motion` (unknown while off), sensitivity 1-10; settings file fields 13 and 14. Tests:
      `tests/unit/wifimotion_test.c`, `fake_ha_esphome.py` (HASSMIC_FAKE_WIFI). Pushed (not approved) to donut, biscuit, radar:
      donut "available, off unless switched on", the other two "not available on this Wi-Fi driver", Home Assistant
      connected on all three. The real ioctl path as puffin on donut (test program around wifimotion.c, 30 s): readings
      from the first poll, "still", "moving" after 16 s (not known whether someone moved).
      biscuit and radar (gen2 driver for the MT8163 connsys, built in): `/proc/net/wireless` makes the driver query the
      firmware on every read (`nicCmdEventQueryLinkQuality: rRssi`, ~7/s) but prints a stale value; the firmware's own is
      smoothed, whole dB (-57 -> -54 over 15 s), only in the kernel log; `signal_poll` is cached; Android's private
      `RSSI` command returns nothing. The driver keeps the access point's beacon level (`scanAddToBssDesc`: RX header
      byte 9 -> `BSS_DESC_T` +90, time in ms at +56; BSSID +8), but its entry was 4 h old: connected, the firmware
      filters beacons. Station record RCPI (+61, 444-byte records) is only set at association and by a statistics
      query. Data frames carry it in the same RX header (`SW_RFB_T` +16), unread. Kernel 3.18.19 (both, different
      builds, the hook site byte-identical): modules, no signing, no modversions, `kallsyms_lookup_name`, no kprobes,
      text writable (no DEBUG_RODATA). `src/kmod/hassmic_rcpi.c`: `b` from `nicRxProcessDataPacket`'s first
      instruction (`push {r3-r9, lr}`, checked) to a trampoline, under `stop_machine`; reads via `probe_kernel_read`;
      `/proc/hassmic_rcpi` "RCPI RX0 / AGE / FRAMES"; no exit. Built against kernel.org 3.18.19 + IKCONFIG from
      `boot.img` (identical to `/proc/config.gz` on both), AOSP arm-eabi-4.8 ("gcc version 4.8 (GCC)" as in the
      Echos' version string; its asm-offsets guard against 4.8.0-4.8.2 removed); vermagic "3.18.19 SMP preempt
      mod_unload ARMv7 p2v8 " and `this_module` 0x170, as Amazon's perfinfo.ko. On biscuit by hand: loaded, no oops,
      ~13 frames/s from the access point at idle, RCPI 103-104, hassmic unaffected (a wake word with arbitration
      meanwhile); `wifimotion.c` reads it as puffin. Pushed to biscuit and radar: "available ... (through the kernel
      module)"; main.sh loads it once the switch is on (radar: below).
      donut the same way since (2026-10-01): RX_STAT is the firmware's last frame from anyone on the channel and one
      firmware query per poll; `src/kmod/hassmic_rcpi4m.c` reads every frame from the access point instead. Kernel
      4.4.22+ arm64 (`boot.img`: MTK header, gzip Image; built by "gcc version 4.9 20150123 (prerelease)"), **no IKCONFIG**,
      no kprobes, `kallsyms_lookup_name` and `aarch64_insn_patch_text` there, `kptr_restrict` 2, SELinux enforcing
      but `su` permissive (insmod logs the `module_load` denial, loads). Stock modules: vermagic "4.4.22+ SMP preempt
      mod_unload aarch64", no `__versions`, no signature, `this_module` 0x300 with init at 0x158 and exit at 0x2d8:
      kernel.org 4.4.22 arm64 defconfig + `devices/donut/kconfig` (PREEMPT, LOCALVERSION "+") gives exactly that, with
      AOSP aarch64-linux-android-4.9 and `-fno-pic` (its default PIC clashes with modules' `-mcmodel=large`). The driver
      is a module itself (`wlan_mt76x8_sdio.ko`, same md5 on the Echo as in the image, not stripped): gen4m
      `nicRxFillRFB` parses the RX descriptor groups into `SW_RFB_T` (`ucGroupVLD` +32 from DW0 bits 25-28, group 3 =
      RX vector at +64); RCPI0 = byte 0 of RXV word 3 (`nicRxGetRcpiValueFromRxv`); `nicRxProcessDataPacket` calls it
      once at +0x50 and then copies the RXV into the AP's `STA_RECORD_T`. The module turns that `bl` into `bl hm_fill`
      (found by target, bl-for-bl is hot-patch safe, written through `aarch64_insn_patch_text`). On donut by hand:
      loaded, "nicRxProcessDataPacket+0x50 (call to nicRxFillRFB) hooked", ~17 frames/s at idle; 60 s beside RX_STAT
      polled at 5 Hz: both 112-120, mean 115.0 / 115.1, scatter over 2 s 1.77 / 1.71. Pushed: hassmic "available ...
      (through the kernel module)". main.sh now loads a module only with the link up (donut's driver loads late in
      the boot; a failed load is not retried until reboot). Rebooted with the switch on: driver up at 19 s
      (`initWlan`, started by wifisvc), main.sh's insmod at 52 s ("kmod: hassmic_rcpi4m.ko loaded"), hooked, no oops,
      hassmic reporting motion. That boot joined at RCPI 92-94 (-64 dBm, before 113-115): RX_STAT says the same.
      **Then motion all the time** (from 23:06): readings at 90-94 and 99-101, interleaved frame by frame. A second,
      throwaway module chained onto `hm_fill` logged descriptor and RX vector per frame (231 s, 2968 frames, 12.9/s):
      three kinds, by RX vector word 0 (bits 0-6 rate, 12-14 mode, 15-16 bandwidth): 0x1000b legacy OFDM 6 Mbit/s
      (WTBL entry 4: broadcasts, 549 frames) at 99-101, 0x14008 VHT80 MCS 8 at 92-94, 0x14009 MCS 9 at 90-91 (entry 5,
      the access point's unicast). The AP sends each rate at its own power. Scatter over 2 s, 10 Hz last-frame polls,
      same recording (nobody walking through, as far as known): all frames 2.16 (63 % of windows over 1.2), unicast
      only 0.62 (3 %), broadcasts only 0.10 but 2 a second, every frame against its own rate's running level (30 s)
      0.21 (p90 0.44, max 0.82, none over 1.2). So the modules report KIND (packed with the RCPI in one atomic) and
      `wm_kind_norm` feeds the detector each reading's distance from its kind's level (30 s); RX_STAT has no kind (one
      level). donut: KIND = RX vector word 0 & 0x1f07f. Before the reboot (113-115, RX_STAT and module alike, presumably
      2.4 GHz) the mix did not show. Replayed through the real detector (10 Hz last-frame polls): one level 96 % of
      the time motion, rate-keyed 0 %; the labelled RX_STAT walk recording (out 0-120 s, walking 120-220, still
      220-320, out again; phases from that session) gives the same events as before (18.7, 123.6, 323.6, 359.7 s).
      biscuit and radar: the gen2 RX header has no rate (bytes 5-7: reorder flags, sequence number + TID, qmHandleRxPackets;
      radar's nicRxProcessDataPacket byte-identical); data frames come as 802.3 behind the 12-byte header plus
      (byte 4 & 3) padding, so `hassmic_rcpi.c` gives KIND = destination address bit 0 (group): the broadcast mix is
      gone, the unicast MCS steps are not. That keying replayed on donut's recording: motion 19 % of the time at
      sensitivity 5 (MCS 8/9 in runs of 1-5 s, 2 dB apart). Neither a step-tolerant statistic (spread after one fitted
      step: 14 % at the threshold that keeps the walk events) nor spread AND mean successive change (0 % but at a third
      of the threshold, 14 % just under it, and the 323 s event lost) holds up, so the detector stays. The Dot 2 and Echo 2
      have no VHT (a/b/g/n). On them (2026-10-01, 10 Hz polls): with the old module, 60 s each, biscuit one broad hump
      66-75 (scatter 0.99, 26 % of windows over 1.2; a weak link), radar two groups 76-80 / 83-87 (30 %): the mix
      there too. After pushing the KIND module and a reboot (main.sh loaded it at 50-60 s on both, radar's first load
      that way; hooked at c03aac70 / c03ad864, no oops) both sat higher (another band or AP: biscuit 97-98, radar 108).
      3 min each: biscuit 17 frames/s, unicast 96-99, broadcasts (8 %) 96-99, no motion either way; radar 9.4/s,
      unicast mostly 108, broadcasts (10 %) 107-109 (109 most), motion 15 % of the time keyed or not, from stretches of
      104-107 with frame-to-frame noise (00:08:10-00:08:45 and shorter), no two-level steps: looks like movement, not
      rates. Open: the threshold (1.2 was set on RX_STAT's 0.57 still scatter) needs a walk test on the normalised
      readings; a gen2 recording where the router changes rate.
      adb after a reboot: the signed open (`adb-wifi.sh`) sets the port and restarts adbd, but adbd resets every
      connection until the HA switch goes off and on again (twice, 2026-10-01). Later the same "offline" on
      biscuit and radar after their reboot, gone with `adb kill-server` on the PC: the PC's adb server keeps the
      transport from before the reboot, `adb disconnect` + `connect` answer "already connected". Not the Echo.
      User, 2026-10-01: with RX_STAT the Dot 3 triggered a lot while nobody was on its floor (what led to its module).
      2026-10-01, all three on with the modules, user's verdict: "seems to mostly work" (not counted). Open:
      false alarms counted over a day and a night; while music streams (more frames, other rates). Without the kernel toolchain the donut build has no module
      and RX_STAT stays the source.
- [ ] Online updates and CI (2026-10-02, issue #3: "centralized config/update instead of the OTA command line").
      `.github/workflows/build.yml`: main -> prerelease `v<version>-beta`, release -> `v<version>`, bundles
      per model signed with a release key (secret `RELEASE_SIGNING_KEY` of environment `release`, main/release only, used by
      the release job alone: build jobs run PR code and sign with a throwaway key; public `keys/release.pub`, generated 2026-10-02 with
      `otatool keygen`). No firmware in CI: `make STUBS=1` links against stand-ins built from `devices/<codename>/stubs/*.syms`.
      First stub lists (one shared list, empty C functions) gave different binaries on biscuit: the stock libraries also
      define or refer to `main`, `_end`, `_edata`, `__bss_start`, `__emutls_get_address`, so lld exports those from the
      executable, in the order it meets them in the libraries (and the GNU hash table orders a library's dynsym by bucket,
      the integrated assembler sorts symbols by name). Now per model, in each library's own order, as GNU as assembly
      linked with a SysV hash: all 18 binaries (6 x 3 models) byte-identical to the firmware link (`tools/mkstubs.sh`).
      That needed reproducible builds: ESPHome's "compiled" time is the commit's (`BUILD_TIME`, `LC_ALL=C`: "Okt" vs "Oct").
      Wi-Fi motion's module in CI for all three: biscuit's and radar's IKCONFIG committed as devices/<codename>/kconfig
      (device.mk KCONFIG, in place of extracting it from boot.img at build time; modules byte-identical either way),
      Linux 3.18.19 (sha256 as kernel.org lists it) and arm-eabi-4.8 pinned to marshmallow-release 26e93f6.
      aarch64-linux-android-4.9's gcc is a Python 2 wrapper around real-*: CI links past it.
      Device side (`update.c`): HA select "Online updates" off/beta/release (settings field 15, off by default) and an
      ESPHome update entity (messages 116-118); GitHub's API (`/releases/latest`; beta: the highest version among
      `/releases?per_page=10`: first published day, the Dot 3 on beta was offered the release 150841 before the newer
      beta 154443, because GitHub's list starts with the release it marks latest, not the newest), bundle download
      through the firmware's libcurl 7.50.1 (dlopen; OpenSSL, CA store has USERTrust/DigiCert/ISRG roots), sockets opened
      by us as group 3990 (curl's own would be firewalled), `ota_handoff` -> root, which takes `update.pub` or the release key.
      `tests/fake_ha_update.py` (fake GitHub + aioesphomeapi + installer): 19 checks, incl. unkeyed channel/install refused,
      wrong-key bundle refused before root, channel kept across restarts. fake_ha_esphome 93/93, ota_push_test all good.
      The firmware's libcurl under qemu-arm (donut rootfs, names given with CURLOPT_RESOLVE: no netd there):
      api.github.com TLS 1.2 ECDHE-ECDSA-AES128-GCM, Sectigo chain verified from /system/etc/security/cacerts, 200; the
      download's 302 to release-assets.githubusercontent.com followed, 200 (ECDHE-RSA-CHACHA20).
      Versions: first semver `0.3.0-rc.<commit count>`, which needed VERSION bumped after every release (HA ranks 0.3.0
      above its candidates). Now the commit time in UTC, `2026.10.02.091530`, the same for beta and release of a commit:
      AwesomeVersion 25 (HA's) takes it as CalVer and orders it right across day and month boundaries; a suffix of any
      kind (`+sha`, `-dev`, `.dev0`) makes it "unknown" and incomparable, so local builds (`+<commit id>`) are offered
      whatever is on the channel (HA: incomparable and different = update available).
      Secret set 2026-10-02 (environment `release`). Open: branch protection on main/release, first real beta; on a device: DNS through netd and the egress lock's group match
      on curl's sockets; biscuit/radar kernel module in CI.
      2026-10-03, issue #5: setup builds lacked Wi-Fi motion's module (the setup never fetched the kernel tools);
      `make kernel-tools` (scripts/kernel-tools.sh, pins in device.mk / Makefile) now does, for the setup and CI alike.
      Radar module from a fresh download = one from the existing toolchain/ apart from .note.gnu.build-id (paths).
      Prebuilt installs (scripts/lib/build.sh): the release of HEAD (tag at HEAD, clean tree) instead of a build here.
      donut's v2026.10.03.203213-beta against `make STUBS=1 RELEASE=1` of ba40444 here: hassmic, runas, otatool, mixcap,
      mixplay, pryon_test, latency byte-identical. The PC's otatool is Python now (scripts/otatool.py, stdlib: EdDSA as
      Monocypher's, BLAKE2b): same keys and byte-identical signatures as the C one (tests/otatool_test.sh, 9 checks), the
      real release bundle verifies, one flipped byte does not; ota_push_test and fake_ha_update pass with it.
      probe.sh: devices/<codename>/probe.md5 from the pinned firmware (all three firmwares' sha256 match their pins).
      - [x] Sources: the update server and the plugin index of the owner's (2026-11-24, issue #175: an Echo on a fork's
        own release key without internet, updated from a Forgejo on its LAN through the test hooks
        `HASSMIC_UPDATE_API`/`_DOWNLOAD`, which hassmic.conf exported).  `sources.c`, the System page's card "Where
        software comes from", state/sources (not exported, not in HA).  Updates: a repository URL, github.com's form
        or Forgejo's/Gitea's (`<root>/api/v1/repos/<o>/<r>`, assets at `<root>/<o>/<r>/releases/download/<tag>/`),
        told apart by the host.  A server alone is applied at once: root still checks the release key and update.pub.
        A key of the owner's (trusted BESIDE the project's) or no signature check, per source, only for a server of the
        owner's, and only with the action button (web.c `W_SOURCE`, the maintainer's decision: page + button, root
        trusting a key hassmic names, said in docs/SECURITY.md); taking either away or going back is at once.  Root:
        `state/update-key` (32 bytes or empty) -> main.sh `page_pub` -> `/data/local/hassmic/page-update.pub`, a third
        key in ota_watch's loop, gone with a factory reset; no check = hassmic's own key (`state/update-own.key`, 0600)
        signs what update.c downloads (no .sig fetched), which works with every installed otatool (no new mode).  The
        push port still takes update.pub only.  Plugin index: `pi_source` (plugin_index.c, before any plugin thread),
        the owner's key after the built-in ones (`PI_KEYS` 3; 5.2's relist rule counts `pi_keys_builtin`), no check:
        `pi_signer` takes any 64 bytes as the owner's and a missing .sig as 64 zeros (`get_sig`); least serials 0 with a
        key or no check for the index's own lists, never for a package's listing (`*purpose`: a file would pass for
        official); a change of what
        is trusted forgets `.serial`, `.revoked`, `.revoked-at`, `.listed` (a mirror keeps them: no older list of the
        project's replayed; forgotten at the next start, mark `state/sources-forget`, not under the running process),
        any change restarts hassmic (state/restart "plugin index"); members' revocation lists neither told nor taken
        with a key or no check (`pi_source_trusts`; a mirror as ever); a listing of a built-in key never relisted to
        the owner's (`relist_better`, any tier); a listing by a built-in key keeps the build's least under any index
        (`pi_least_listing`); no `@` in addresses (a password would show in the log and the page).  A second review of
        the fixed state found the least, the mark, the tier and the docs' claim on keyless indexes.  Root is asked for the update key at every change (a request for a
        key taken away may still wait for root's look), and a press is put in force only over what it was armed
        against (`sources_apply`'s `expect`, under `sl`).  Review of the first cut (2026-11-24) found those.  Page: yellow callout on every page for a server, red for a key or no check;
        `/api/state` `sources`.  Tests: `tests/fake_ha_sources.py` (56 checks: a stand-in Forgejo and root, the press,
        a change between arming and press, no check without .sig, the owner's index with its key and without
        signatures); fake_ha_update, plugins-fetch, plugins, plugins-sync, web, plugins-selftest, unit plugin_index,
        plugin_store, plugin_broker and hassmic-plugins' `make check` pass.  Not tried on an Echo yet.
- [~] microWakeWord as a second wake word engine (2026-10-07, user request: a switch on the page, Amazon's engine the
      default, what is lost said plainly, the models managed on the page).  No TensorFlow on the Echo: `mww_features.c`
      ports TFLite Micro's microfrontend with microWakeWord's settings (30/10 ms, 40 channels 125-7500 Hz, noise
      reduction 10/0.025/0.06/0.05, PCAN 0.95/80/21, log shift 6) including kissfft's 16 bit fixed point FFT;
      `mww_model.c` is an int8 interpreter for exactly the ops microWakeWord's streaming models use (all 9 models of
      esphome/micro-wake-word-models v2 + experiments, and pymicro-wakeword's 4: CONV_2D, DEPTHWISE_CONV_2D,
      FULLY_CONNECTED, LOGISTIC, QUANTIZE, CONCATENATION, STRIDED_SLICE, SPLIT_V, RESHAPE, VAR_HANDLE, READ_VARIABLE,
      ASSIGN_VARIABLE, CALL_ONCE); anything else is refused at upload.  The user asked for "ONNX" models: microWakeWord's
      are .tflite (ONNX is openWakeWord's, a different and much heavier engine), so .tflite + .json it is.
      Measured on the PC: features bit-identical to pymicro-features 2.0.2 (what microWakeWord trains with) on synthetic
      audio, espeak phrases and three micAsr captures (3580 windows), and 13094 windows of cap-first against TFLM's own
      sources; every inference of the 13 models within 1/256 of TFLite 2.3 (ai-edge-litert) with BUILTIN_REF kernels,
      variables carried along (`tests/unit/mww_ref.py`, in `make unit`).  First port differed: kissfft's real-FFT
      twiddles use the complex half's length; TFLM's current tables are single precision (cosf, log1pf, powf).
      The armv7 build under qemu (bionic) gave 2 filterbank weights one step off: bionic's log1pf is not correctly
      rounded; now from double functions rounded to float: tables, features (13094 windows) and probabilities (4364
      inferences) identical ARM vs PC.  Level: espeak "Alexa"/"Okay Nabu"/"Hey Mycroft" at -20..-62 dBFS keyword rms over a
      -67 dBFS white floor, window means 229-255 of 255 with 0, +12 or +24 dB gain alike (PCAN): micAsr goes in as is.
      testdata/alexa_espeak.raw: alexa model fires twice per loop (window mean 255), okay_nabu stays under 10.
      CPU on the PC: 0.05 ms per 30 ms of audio (okay_nabu).  Untrusted files (page uploads, copies from other Echos):
      flatbuffer offsets bounds-checked, zero points and scales validated, accumulators bounded (kernel <= 32768
      products, bias <= 2^30); fuzzed 120k mutated models (22k of them loaded and ran) and 300k mutated manifests under
      ASan + UBSan, clean after fixing what the first run found (an int32 overflow from a huge zero point).
      Engine switch live (`core_wake_engine`): the list is per engine, Home Assistant's link is closed so it reads the
      new one (`fake_web_mww.py`, 32 checks: uploads with and without manifest, refusals, switch refused without a model,
      rename/threshold/window, the page's and Home Assistant's pick, download, copy as artifact `mww:<id>`, a copy that
      does not load, deletes down to none = back to Amazon's engine and saved, a restart loads microWakeWord directly).
      Page (headless Chromium): engine cards with pros and cons; picking microWakeWord opens the page's own dialog (no
      browser popups anywhere on the page now) naming the losses and, without a model, the wake word to start with
      (ESPHome's from GitHub, or files: a lone manifest refused in the dialog), added before the switch; the models card
      only while microWakeWord is on; files paired .tflite/.json, rename, tune, use, delete (the last one: Amazon's again).
      Lost with it, on the page: "<wake word>, stop" (Pryon's second keyword), Pryon's threshold hints while playing,
      Amazon's wake words, the front end's ESP energies in arbitration (`wake_afe_times` 0: the own SNR score; Echos on
      different engines with the same wake word name still compete, on different scores).
      Third engine, "homeassistant" (user request: openWakeWord stays in Home Assistant, the Echo only streams; asked
      after a user's EchoMuse Forge model, an openWakeWord .onnx classifier, which HA's openWakeWord app does not load:
      .tflite only per its README and HA's docs): the existing -w remote, now from the page.  Decided at start
      (arbitration, the protocol's flags): switching writes state/config, then state/restart for root's watcher
      (main.sh, as a rename); main() reads it before anything else.  -w remote in ARGS wins and the page cannot change
      it.  New with it: EV_WAKE_END (Home Assistant heard it) -> wake sound, ring, and the front end's listening mode
      until the command ends (before, -w remote never set it, so a command longer than ~1.5 s faded under the
      cancellers, 2026-09-30 captures).  fake_web_mww.py +9 checks (restart asked, wake=remote after it, no wake words
      offered, the stream at once with USE_WAKE_WORD, the event answered, back again, -w remote refuses).  The page's
      dialog and guide follow HA's docs of 2026-10 (add-ons are "Apps"); not checked against a live HA here.
      Open (device): detection rate against Pryon at the same distances, false wakes per day (TV, music), CPU on the
      Echo, an Echo with Pryon and one with microWakeWord in one arbitration network; the remote path with a real
      openWakeWord on the Dot 2.  Not done: ESPHome's "stop" model
      as a second model while a timer rings or a reply plays (as Voice PE does); openWakeWord/ONNX.
- [~] Two wake words at once (GitHub issue 18, 2026-10-11).  Home Assistant's ESPHome integration always makes two
      wake word selects and two pipeline selects (select.py, index 0 and 1; only `max_active_wake_words < 1` hides
      them), sends the ids of both in one VoiceAssistantSetConfiguration, in the order its selects were last set (a
      dict of index -> id), and runs the pipeline of the select whose state equals the run's `wake_word_phrase`
      (assist_satellite.py `handle_pipeline_start`).  Before, the Echo took the first known id of that list: a pick in
      "Wake word 2" was dropped (or, set before "Wake word", replaced the first).  Now `wake.h` has slots: one Pryon
      decoder per slot on a model set of its own (`hassmic-dec`/`hassmic-ms` as before, `hassmic-dec2`/`hassmic-ms2`),
      or one microWakeWord front end + model per slot; the result callback (one for the process) finds the slot by the
      decoder's name.  Both words come from the engine that runs; up to 2 active, saved one id per line in
      `state/wake_word` / `state/mww_word` (older builds read the first line), `max_active_wake_words` 2 (1 with a
      single model installed), the first stays first whatever order HA sends, an empty list keeps what is there.  The
      run's phrase is the slot's name; the button and SIGUSR1 use the first.  Arbitration claims the word heard.  "Stop"
      counts only from the slot whose wake word was heard last (two en-US sets in both slots: both decoders wake on
      either word and would both report "stop").  Front end ESP times per slot.  A second word that does not load is
      dropped until the next pick or start; a first one falls back as before.  Wyoming stays at one.
      Under qemu (hassmic-qemu, real libpryon, ESPHome, `-W 0`): firmware "Alexa" + DAVS `echo-de-DE` on espeak
      "Alexa" and "Echo" (de) looped, 90 s: 20 accepts (9 ALEXA in the first slot, 11 ECHO in the second, none the
      other way), 19 runs named after the word in the audio (one accept fell into a run); `echo-de-DE` alone on its clip: 10 runs in 45 s.  `echo-en-US` accepts nothing on
      `testdata/echo_espeak_en-us.raw` alone or beside Alexa (near misses only): the clip, not the second slot.  CPU
      under qemu, 72 s each, same audio: 69 s with both words, 42 s with Alexa alone (emulated: only the ratio means
      anything).  PC tests: `fake_ha_esphome.py` (+4: two picked in HA's order, the first kept first, both saved, the
      run names the first; none = kept, unknown ids and doubles dropped; at most two), `fake_web_mww.py` (+5: "Alexa"
      heard in the second slot beside "Hey Jarvis", run named "Computer Alexa"; the page shows both; a model edit
      rescans and keeps both; HA reads both back; back to one).  Open (device): CPU and temperature on the Dot 3 with
      two Amazon words, detection of each beside the other at a distance, the multi-keyword en-US sets in both slots.
- [~] Setup from a phone (OOBE) and factory reset (2026-10-07, asked: found over Bluetooth by the HA app, Wi-Fi, the
      node name if possible; rainbow while not set up (then stock's orange setup-mode spinner, asked the same day); "not set up" = after the install or a reset until HA took it on;
      no button press while not set up; reset wipes all of hassmic plus Wi-Fi, by the action button held 10 s, HA, the
      page). Improv Wi-Fi over BLE (spec of improv-wifi.com, packets as py-improv-ble-client 2.0.1, HA's improv_ble):
      `ble.c` got the peripheral role: legacy ADV_IND 100-150 ms (flags, the 128-bit service, service data 4677 =
      state + capabilities 0x0f: 31 bytes exactly; the name in the scan response), one link a phone opens (conns[SRV],
      outside the proxy's three slots), a GATT server (Generic Access + Improv; MTU, Find Information, Find By Type
      Value, Read By Type / Group Type, Read / Blob, Write / Command, prepared writes, notifications), SMP pairing
      refused (not supported). `improv.c`: advertises when not set up (`core_oobe`) and 20 s offline (authorized), or
      set up and 600 s offline (authorization required, the action button gives 60 s); "provisioned" 60 s after, then
      off. RPCs: Wi-Fi (through `wifi.c`/root's `wifi.sh`, as the page's switch; error 3 on its failure), identify,
      device info, scan (one result, WPA2/open only, as many as fit 255 bytes); host name = node, device name =
      display name: dropped again the same day (asked: one name, never stored, given in HA only; see the name item).
      Adopted = HA's voice assistant subscribed
      (`core_link` ready) -> `state/adopted`; existing installs with `state/api_key` count as adopted. Ring:
      `setup-mode` (stock's orange OOBE spinner) while not set up; `authenticated_setup_mode` while a phone waits for the button; `factory-reset`
      from 5 s of holding and while root resets (all three on donut, biscuit, radar). Reset: `state/reset` -> root
      (`main.sh` ota_watch): stop hassmic, `wifi.sh forget` (every network but P2P groups, save_config), state/ emptied,
      avahi's service file removed, start hassmic. netwatch no longer starts wifisvc with no network saved. wifi.sh's
      lease on an Echo that never had one (no `dhcp.wlan0.*`): `start dhcpcd-wlan0` (wifi-join.sh's fallback), not
      `dhcpcd -n` (would start a daemon outside init). `tests/fake_improv.py`: a controller on a pty (H4: commands,
      LE Connection Complete as peripheral, ACL with credits), a phone's GATT client, py-improv-ble-client's packets,
      real wifi.sh on the fake tools, aioesphomeapi for adoption and the reset button, the keypad as a FIFO for the
      holds.  Open (device): the MT7668 advertising beside scanning/A2DP; a real phone (HA app on Android and iOS);
      whether wifisvc or Amazon's own Wi-Fi store brings forgotten networks back after a reset; acebuttond's 5 s hold (Amazon's setup mode; its services are stopped) doing
      nothing visible; a Wi-Fi password with non-ASCII characters (refused, as on the page).
- [x] One name (2026-10-07, asked after the first reset on the Dot 2 kept "Echo Dot 2" from hassmic.conf: no name in
      several places, a reset resets, the name comes from Home Assistant's adoption; default by model). HA's API has no
      message that gives a device a name, so as the Voice PE: `name_make` = model (board.default_name: Echo Dot 3 /
      Echo Dot 2 / Echo 2) + the Wi-Fi MAC's last 3 bytes, waited for (radar brings wlan0 up late), stored nowhere.
      Gone: hassmic.conf `NAME` (ignored, main.sh no longer passes `-n`), install-system.sh's and setup.sh's name,
      device.conf `DEFAULT_NAME`, `state/name`/`state/node` (deleted at start), the page's rename (`/api/name`) and
      Improv's host name/device name commands (capabilities 0x07). `-n` stays for the PC. Existing Echos change node
      name on update (asked: no migration); HA keys on the MAC. fake_web: old files ignored and the model's name.
- [~] Timers in Home Assistant (2026-10-08, GitHub issue #12: a ringing state that clears on dismissal or timeout,
      the timer's name, a configurable ring time). HA keeps several timers per satellite and pops each from its list
      before it sends "finished" (`intent/timers.py` `_timer_finished`), so a "cancelled" never names a ringing timer;
      the old code stopped the ring on any cancel, and a second "finished" during a ring was dropped (`alarm_on` already
      1, the 60 s not restarted). Now `main.c` keeps up to 4 ringing timers by HA's timer id (field 2), one ring for all,
      the ring time restarted by each, stopped all at once by button / wake word / "stop" / media player STOP (the only
      way from HA) / ring time (`timer_ring`, 0-600 s, 0 = until stopped, default 60, page-only, exported).
      ESPHome: binary sensor "Timer ringing" (`timer_ringing`, always listed), text sensor "Ringing timers" (diagnostic,
      names in order or the length of an unnamed timer: "5 min", "1 h 30 min", "90 s"), names sent before the ring's
      on. fake_ha_esphome: two at once, a cancel of another timer, button, media stop, ring out at 1 s.
      LED (reported the same day: dark while ringing, also on the wake word): hassmic started `active_timer`, which has
      a file in `led-resources/` but no entry in `layer_config_common.json` on donut, biscuit or radar, and
      ledcontroller refuses those ("Animation %s not in map"); every other pattern hassmic uses is in the map on all
      three. Stock (PuffinApp `UXEventArbitrator::onAlertStateChange` at 0x25cfc0, AVS alert type at +0xc, state at
      +0x10): ALARM -> `ready-alarm*`, TIMER and REMINDER -> `ready-timer*`; STARTED / FOCUS_ENTERED_FOREGROUND start
      `ready-timer` (looping, layer 3), FOCUS_ENTERED_BACKGROUND starts `ready-timer-short` (one shot, layer 4),
      READY / STOPPED / SNOOZED / COMPLETED / PAST_DUE / ERROR stop `ready-timer`. Now the same: `ready-timer` with
      the ring, `ready-timer-short` when the state leaves IDLE during one.
      Stopping (asked the same day: explicit stop only): the wake word alone no longer stops a ring; it starts a
      pipeline as usual, with the ring in the background (blips paused while state != IDLE: STT must hear the user;
      stock attenuates instead), and `wake_cut_ms` set so the Pryon "stop" right behind it drops that pipeline too.
      Stops: action button, "stop" keyword, media player STOP, ring time, and `core_transcript` (STT_END text alone
      "stop"/"stopp"/"stoppen"/"stoppa"/"halt"/"arrête"/"basta"/"para"/"pare", punctuation dropped) for engines
      without the keyword: the run is cancelled as by the button (HA forgot the timer when it finished, so no intent of its
      can stop the ring; what it would answer to "stop" is not checked). Arbitration unchanged: a ringing Echo still claims with priority 2,
      so the "stop" goes to the one that rings. Open (device): both seen, with and without
      the mic latch (`micsoff-ready-timer` is not in the map either; layer 3 is above `mics-off_on`'s 1), with real
      HA, and an automation on "still on after 50 s".
      Issue #21 (2026-10-11): German STT made "Alexa, stopp den Timer" `stoppdentimer`, no stop word, so the run went to
      HA ("no timer is running") and the ring went on. Now ESPHome button "Stop ringing" (`stop_ringing`, KEY_TIMER_STOP,
      no entity category: ends the ring only, where media player STOP also flushes what the media player plays), and
      setting `timer_stop_any` (page-only, exported, off by default): any non-empty normalised STT_END text during a
      ring stops it and cancels the run, as EchoMuse does (wilbowes/EchoMuse#759). Cost: a question during a ring is
      not answered. fake_ha_esphome: the button, "Stopp den Timer" with the setting, a request without a ring untouched.
      Issue #63 (2026-10-28, a Dot 3 user: the ring "strangely quiet" at full timer volume): the ring was the built-in
      blip (main.c `earcon_thread`: 3 x 120 ms at 6000 = -14.7 dBFS peak, then 0.8 s of silence: -23.3 dBFS RMS over
      the 1.2 s). Stock's tones, from `libEarconAdapter.so` `EarconsAudioProvider` (each getter binds a file name):
      timerDefault `system_alerts_melodic_02.mp3`, timerShort `_02_short`, alarmDefault `system_alerts_melodic_01.mp3`,
      alarmShort `_01_short`, reminderDefault/Short `alerts_notification_03.mp3` (one function), notificationDefault
      `alerts_notification_01.mp3`. melodic_02: 6.08 s, 48 kHz stereo, -7.2 dBFS peak, -19.0 dB mean (ffmpeg
      volumedetect), so ~4 dB louder on average and 7.5 dB at the peaks than the blip at the same volume. In
      `/system/local/share/earcon/base/` on donut, biscuit, radar; on checkers and athena in
      `priv-app/com.amazon.alarms` (`res/raw/system_alerts_melodic_0[12].mp3` = `default_timer_earcon` /
      `default_alert_earcon`, same CRC, stored; the app is in STOCK_APPS_OUT, so read from `/system/hassmic-removed`);
      cronos and crown: the same entries assumed (verify), greyed out on the page where the entry is missing
      (`sound_present` reads the APK's central directory once, `zip_find`).
      BS.1770 integrated loudness (the decoded mono, a Python meter that agreed with ffmpeg ebur128 to 0.01 LU):
      melodic_02 -16.56 LUFS on donut, -16.17 on checkers (another encode); melodic_01 -17.26; the blip's ring cycle
      at peak 6000 -20.81. So the ring's blip went to peak 9850 (`BEEP_PEAK`, -16.5 LUFS; the wake/touch stand-in
      stays 6000), and the page's target is -16.5 (`TS_LUFS`).
      On the Echo Show 8 (2nd gen), an update can leave the same raw resources under shorter filenames. For the
      timer and alarm only, if the board's APK entry is missing, `find_sound` looks up the default raw resource by
      name in `resources.arsc` for both the page and playback. Stored entries only, one package, dense 32-bit offsets
      and simple string values. `make unit-sounds` puts a qualified resource before the default one.
      Now setting `timer_sound` (timer / alarm / beep / custom, page-only, exported; default stock's timer tone, the
      blip where the firmware has none, `core_timer_sound_default`; a sound without its file is refused, also at
      start, and deleting the chosen upload goes back to the default). The chosen file loops through `play_earcon_while` with `alarm_go`: cut at once
      by any stop, the ring time, a pipeline (busy), our other sounds and a Drop In's ring, then again from the top;
      at `timers_q16`. Custom: the page decodes any file the browser plays (decodeAudioData), down-mixes and resamples
      it to 48 kHz mono (OfflineAudioContext; files over 20 MB refused first: decoded whole in the tab), measures it
      looped to 3 s as it rings (`web/loudness.js` `ringLufs`: BS.1770-4 K-weighting and gates; a clip under 400 ms
      has no block of its own); more
      than 3 LU from -16.5 it asks: match (gain, and where peaks would pass -1 dBFS a limiter with 5 ms look-ahead, a
      5 ms average and ~80 ms release; the gain searched between the plain difference and +24 dB, secant and halving
      by turns, since the limiter takes loudness away: 30 s in ~250 ms in node) or keep. It posts the first 30 s as
      16-bit WAV to `POST /api/timer-sound` (signed); the Echo checks the format only (sounds.c `sound_custom_save`: no decoder or resampler on its side)
      and keeps `state/timer_sound.wav` (statefile), not in exports or artifacts. `POST /api/timer-sound/play`: one
      ring, 10 s at most. Tests: fake_ha_timer_sound.py, unit-sounds (format checks, a replaced upload read again,
      the Show models' tones decode), unit-web_loudness (loudness.js against BS.1770 in Python; `BEEP_PEAK` at
      `TS_LUFS`; matching quiet, loud and peaky clips, the limiter never over -1 dBFS). Open (device): heard on a Dot 3 and a Show.
      Running timers (2026-11-04, for a countdown on another device): an Assist timer has no entity in HA, and HA
      sends its events only to the satellite that started it (ESPHome `VoiceAssistantTimerEventResponse` 115: type
      0 started / 1 updated / 2 cancelled / 3 finished, id, name, `total_seconds` = the length it was created with,
      `seconds_left`, `is_active`; HA esphome `assist_satellite.py` `handle_timer_event`), so the Echo republishes them. `main.c` keeps up to 8
      by id from started/updated (end = `mono_ms` + left; paused: left kept; full: the oldest paused one goes, else
      the oldest), drops them on cancelled/finished, and `core_timer_next` gives the active one that ends first. A timer HA never finishes (HA restarted: its timers live
      in memory only) goes `TIMER_STALE_MS` (10 s) after its end, checked by the earcon thread (`timers_stale_at`).
      ESPHome: "Next timer" (`next_timer`, text sensor, device class timestamp: HA's ESPHome text sensor parses ISO
      8601; a float sensor would round a 2026 epoch to 128 s), "Next timer name" (text, "" when unnamed), "Next timer
      length" (sensor, s, duration), all missing_state while none runs, name and length before the end. The end is
      `now_ms` + HA's time as an offset (`ha_time` in proto_esphome.c: the Echo's own clock is wrong until root has set
      it, and jumps then), the Echo's clock before any answer. The time is asked on links without a key too: the clock
      takes keyed answers only, the timer's end goes back to the HA that said it. The offset moves only by 2 s or
      more (whole seconds read at another moment, on subscribe and every 6 h: a second either way would be a new
      state and fire automations on "Next timer" again). Wyoming unchanged (no timers there). fake_ha_esphome_timers:
      two at once, pause, resume, time taken off, cancel, finish (rings, next unknown), one never finished forgotten
      after 10 s, a ninth timer pushing out a paused one and not the next. Open (device): with real HA and "set a timer".
- [x] Sounds of one's own in place of stock's (2026-11-01, asked by a Dot 3 user who renamed the assistant): every
      `enum sound` from SND_WAKE to SND_RING_OUT (13: not the timer and alarm tones, which `timer_sound` picks) by an id
      of `sounds.c` (`wake`, `ring_in`, ...; stored as file names: keep them). `state/sounds/<id>.wav`, the timer
      upload's format and checks (`sound_own_save`; `sound_custom_*` are now its SND_CUSTOM case), looked for before
      stock's in `sound_get`; a generation per sound (was SND_CUSTOM's only) has the earcon thread read it again after
      an upload or delete. Lengths (`sound_own_secs`): wake, touch and volume 2 s (over the start of the request:
      the echo canceller leaves ~a quiet voice's worth of it to STT, wake sound removal holds the audio until its echo
      passed; stock's wake sound is 0.65 s; the volume tone at every key press), drop in and call connected 2 s (the far end hears nothing while the near mic is ducked 40 dB), ringtones 30 s, the other chimes 5 s (our sounds freeze gain and end of request and drop sound detection while they play). Past 2 s a chime goes through `play_earcon_while` (`chime_go`); a sound over 256 kB of PCM is read again per play (`sound_played`). API (signed): `POST
      /api/sound/<id>` (WAV; empty: delete), `/play` (`core_sound_preview`: queued past `use_earcon`, as Identify),
      `GET /stock` (stock's decoded, as a WAV at its own rate); `/api/state` `sounds` [{id, own_ms, stock, max_s}].
      Page: Voice's "Sounds" card, a row per sound; upload as the timer's (`pcmOf`, `timerSoundLevel` with the stock
      sound's `ringLufs` as the target, measured looped: the volume click is under one 400 ms block). Not exported or
      copied (per Echo, as the timer's); a factory reset empties state/. Tests: fake_web_sounds.py (list, stock WAV, refusals,
      Play, the wake word playing one's own, replaced, kept over a restart, deleted, unsigned refused), unit-sounds (own
      first, stock's again, ids and lengths). Open (device): heard on a Dot 3.
      Sound packs (`soundpack.c`, `/api/sound-pack`, page's `packsCard`): `state/sound-packs/<id>/` = `name` + `<sound>.wav`;
      a pack is a whole set (apply: `sound_own_save`, or delete where it has none), every file checked before the first is
      touched. WAV is 96 kB/s: 9.6 MB a pack at the limits, ~1.7 MB at stock-like length. Cap 30 MB, 16 packs, 32 MB left free
      on the partition (`/data`'s size not measured on any model: `df /data` still open). Pack file: tar (`pack.json`
      {hassmic_sounds:1,name}, then WAVs), checked by the Echo per sound. Tests: fake_web_sounds.py, unit-web_soundpack (`hmtar.packWrite`/`packRead`
      against tarfile). The page itself (cards, dialogs, download) was driven once in headless Chromium, not part of CI.
      A switch per sound: `wake_sound` (Home Assistant's, unchanged key) is the wake sound's alone, `sound_touch`,
      `sound_mics_off`/`_on`, `sound_volume`, `sound_bluetooth_on`/`_off` are page settings, exported (main.c `sound_request`
      asks them; `use_earcon` had covered four sounds since 29c86e0 by way of one code path, nobody chose it). None for
      Identify and Drop In's (`sound_queue`), nor the login's cue that borrows Bluetooth's. "All off" is one `/api/set`.
      Laid out as the ring designs (full width under the settings cards, groups of tiles), not as `LAYOUT`'s rows.
      `settings_load`: a config with `wake_sound=off` and no `sound_touch` gets the four off once. Imports too
      (2026-11-07): `settings_apply_text` (the page's Import, `setup.sh --preset`), after its loop, turns them off
      (those it changed counted in `applied`; saved) for a text with the export's first line (`SETTINGS_EXPORT_HEAD`,
      unchanged since exports came in adaa7d8, after 29c86e0, so every export without the switches meant all four),
      `wake_sound=off` and none of the four's lines. A `wake_sound` line on its own (the page's switch, Compare & copy:
      changed rows, no first line; HA's switch is `core_wake_sound`) and a newer export (it lists them) leave them.
      Tests: fake_web_sounds.py (an export without them imported, again with them off, a newer one, a line alone, the
      first as a preset).
- [x] Buttons as Home Assistant events (2026-10-12, issue #26: a Dot 2 user moved from EchoLocal, whose automations
      stopped an HA-run alarm clock with the action button and used volume holds for next track / play-pause). ESPHome
      event entity "Button" (`button`, KEY_BUTTON, device class `button`, always listed), types `action`,
      `action_hold`, `volume_up`, `volume_up_hold`, `volume_down`, `volume_down_hold` (`core_button_events`), beside
      what the key does on the Echo. `buttons.c`: a press is one let go within `SHORT_PRESS_MS` (1 s, the action
      button's old short-press limit), a hold fires once at 1 s while still down (own deadline in the reader's poll,
      beside the 5 s / 10 s reset stages), so the two never both fire; a release found past 1 s before the deadline
      ran still sends the hold. A second volume key pressed while the first is down makes both a pair: neither
      fires (`COMBO_MS` pairing). The action button's short press is told by `on_action` after `web_approve` and
      `improv_authorize`, so the press that lets in a browser or a phone is not an event. Volume keys still change the
      volume on press (until the next entry). Wyoming has no event entities: nothing there.
      Holds HA's alone (2026-10-12, asked by the user the same day): the volume steps on a release within 1 s
      instead of on the press, so `volume_*_hold` leaves the volume alone and a pair (both keys) no longer steps it
      up and down; a tap's step comes ~0.1 s later. The action button already acted on short release only; its 5 s
      / 10 s reset stages stay (the only factory reset on the Echo). fake_ha_esphome: no step while down, one on
      release, none for a hold or a pair. fake_ha_esphome: hassmic's `-b` keypad is a FIFO
      of `input_event`s written by the test (press, hold, pair, login press, action press starting a run). Not yet
      pressed on an Echo; biscuit's `mtk-kpd` also lists KEY_VOLUMEDOWN besides `keys` (getevent -lp), unchecked
      whether it ever sends it (that would double volume down, as before).
- [~] Light ring as a Home Assistant light, and the listening ring turned over other animations (2026-10-12, issue
      #26; the user asked for colours, and for the beam turn to survive a second animation, or else for nothing else
      to show beside it). Measured on a Dot 2 (biscuit) with the ring's frame read back from
      `/sys/bus/i2c/devices/0-003f/frame` (12 x RGB, after brightness), our files tried through a bind mount of a copy
      of `led-resources` (labelled system_file; a tmpfs with context= was refused):
      - ledcontroller loads every file at its start (`AnimationStore::loadAnimations`, 0.9 s for stock's 266, 1.3 s
        with ours, 893; RSS 7.5 -> 8.6 MB) and never again: a file rewritten later plays as loaded. So no colour on
        demand; a palette made beforehand.
      - Names must be in a layer config. Every `layer_config*.json` gets a ConfigManager and a Leds of its own (two
        "Dumping state" in the log); a light in `layer_config_hassmic.json` and stock's `solid_blue` overwrote each
        other's frames, and when blue stopped the ring went dark instead of back to ours. Each config also needs every
        layer 0..numberOfLayers-1 as an array ("Layer is not an array"). So ours go into stock's file.
      - One config composes per LED, black transparent (half blue in layer 5 over red in layer 0: half each); in one
        layer only the first listed active one shows, the others wait and resume (active-end set while active-start
        ran: "Stop active-start", "Start active-end", "Finished active-end", "Start active-start"). Before composing
        it looks for a made-up animation "<higher>-<lower>" ("Animation not found"). A black loop finishes by itself; a
        lit loop stays until unset, and so does a file without "loop": it plays again from the start (seen 2026-10-16
        on a Dot 2 in PR #39: a talking ring made from stock's, which has none, stayed on after a 5.8 s reply; stock's
        call rings and zzz_* have none either). ring.c took those for finished after one pass until 2026-10-19.
      - Pixels may be 3 or 6 hex digits (stock mixes them); restarting ledcontroller left `PUFFIN_START` at 0.
      - Turned copies: "hassmic_listen_3" (active-start turned by 3) gave the very frame stock's own turn gives at
        BeamDirection 3; beside `ready-timer` stock's stayed at LEDs 10-11, ours turned (LEDs 1-2), `hold_9` at 7-8,
        `end_9` finished and the timer came back.
      Now: `ring.c`. `hassmic -G dir` (root) makes 627 animations: active-start / its last frame / active-end turned by
      each of the 12 LEDs (`hassmic_listen_N`, `hassmic_hold_N`, `hassmic_end_N`, first in layer 4) and the light's
      palette (24 hues x full/half saturation + white, 3 levels at 1 / 0.4 / 0.12 linear, x solid / pulse 2.4 s / spin
      two comets 1 s / blink 0.5 s, and a rainbow per level; last in layer 0, under stock's), plus stock's
      `layer_config_common.json` with these names added, and a SHA-256 digest of all of it. `main.sh leds()` at every
      satellite start: `-G -` (digest only, 0.07 s on top of the 0.3 s any hassmic start costs) against
      `/system/etc/hassmic-leds.digest`; if it differs, `-G` into /data and `sysinstall.sh leds` (stock's config kept as
      `/system/etc/layer_config_common.json.pre-hassmic`, ours copied in bulk: 1.4 s on the Dot 2, the digest last),
      then ledcontroller restarts, before alexa-off.sh. `sysinstall.sh uninstall` puts stock's config back. hassmic
      lists the light ("Light ring", RGB, effects None/Pulse/Spin/Blink/Rainbow) only when the installed digest is its
      own. Every pattern the core plays goes through `ring_set`/`ring_unset`, which keeps how long each shows (from
      its file: a lit loop until unset, else to the end of its last lit frame); while any shows, the light is off
      (unset before the Echo's pattern is set), and it comes back on the 200 ms tick. "active-start"/"active-end" are
      played as the turned copies when the beam is known: `com.amazon.ledd BeamDirection` through liblipc in-process
      (`LipcOpenNoName`, `LipcGetIntProperty`; same library on all three models; read 5 after `lipc-set-prop` on the
      Dot 2 as the daemon's user), polled while the ring is open, a new beam swaps in `hassmic_hold_N` (no second
      opening). Without the beam: stock's names, as before. Flash: blink in the asked colour for its length, then as
      before. The light left on the ring is unset at the next start (`state/ring-light`). Tried on the Dot 2: the set
      installed by `sysinstall.sh leds` (backup byte-identical to stock's, labels system_file, read-only again), the
      light listed, an orange light while the mute latch was on stayed behind the red ring; then removed again.
      Open: the light seen on an unmuted ring, a real wake word turning ours (that Dot 2 was muted), donut and radar
      (same files and library by their firmware; the Dot 3's 12 LEDs not checked against its frame file).
      tests/fake_ha_ring.py: the set from stand-in stock files, the light's names, the Echo's patterns first, the
      turn and the move, flash, restart.
      Gamma (2026-10-12, the user on the Dot 2: Home Assistant's coral 255,110,84 came out nearly white): the palette
      took the colour as duty, and half duty on green and blue is three quarters as bright to the eye. Now every
      channel goes through gamma 2.2, as Amazon maps its own: `solid_orange` is F30, Home Assistant's orange 255,165,0
      becomes 255,98,0 (Amazon's other orange, ff6000). Coral is now the pale 15° hue, FF5B37; levels as seen 1 /
      0.66 / 0.382 = the same duty as before (1 / 0.4 / 0.12); pulse from 35 %, spin tails 65 / 42 / 25 %.
      ledctrl in order (2026-10-16, issue #40): `run_argv` forks ledctrl and does not wait, so two calls started together
      reach ledcontroller in either order. Measured on the kitchen's Dot 2 with the ring's frame read back: `ledctrl -s`
      and `-u` of a talking ring started at once left it lit 2 times in 5, 20 ms apart 0 in 5, the `-u` after the `-s`
      returned 0 in 15 (`ledctrl -g` is no help here: it lists patterns already unset). Seen on two Dot 2s after replies
      of 19 and 41 ms (talking set and unset in that time): the talking ring lit on an idle Echo until the next wake word.
      `ledq.c`: one thread runs them one at a time, each waited for (a pipe the child keeps across exec, closed when
      ledctrl exits: SIGCHLD is ignored, and stdout ends no wait, ledctrl chats on it), killed with its process group
      after 2 s so a hanging ledctrl does not stop the ring for good; stderr still in the log; 64 queued at most, then
      the oldest queued set gives way (an unset lost is this bug again). The brightness calls (`ledctrl -a`, `-a off -b
      N`) go through the same queue: a slider dragged in Home Assistant sends levels ms apart, each its own ledctrl, and
      the last to arrive stayed. The fake file of the PC tests is written at once, in the caller (the tests read it
      right after an action); `tests/unit/ledq_test.c` runs the queue against a shell stand-in for ledctrl.
      Measured on a Dot 3 (donut, 2026-10-17, ring frame `/sys/bus/i2c/devices/0-003f/frame` read back 1.5 s later):
      one ledctrl takes ~35 ms (20 in 0.70 s), so a call behind two others shows ~0.1 s late. Raw ledctrl -s and -u of
      active-talking started together left the ring lit 5 of 10, one after the other 0 of 10. Through hassmic, Home
      Assistant's light switched on and off back to back: 2026.10.13 left it lit 5 of 10, this build 0 of 10.
      Brightness 10, 20 .. 90, 37 sent at once: 37 stays. With ledcontroller stopped ledctrl never returns (5 s
      `timeout` seen): each call was killed after 2000 ms and logged, the next one ran, the API kept answering, and the
      ring worked again once ledcontroller was started.
- [x] Light ring designs (2026-10-19, issue #38; PR #39 had four fixed themes made from stock's rings; any
      animation instead): a designer on the settings page (`web/ring.js`), a library
      of up to 100 designs in `state/ring/<id>` (`ringdesign.c`; text: name, leds, loop k|once, `<ms>:RRGGBB,...`
      as seen, at most 1000 frames, 4 MB in all), and per slot (`ring.c` `ring_slots`: the 21 patterns `main.c`
      plays) Amazon's or a design. Drafts change nothing; Apply writes every assigned design into
      `state/ring-applied` and `state/leds-request`; root's `ota_watch` runs `leds()` (one at a time, `leds.lock`),
      whose `-G` reads that file too, then answers `<id> ok|same|failed <why>` in `/data/local/hassmic/leds.result`
      after ledcontroller restarted (2 s); hassmic's `rd_tick` reads it: ok -> `ring_reload` (what showed set again
      under the new names, a fixed LED level again: ledcontroller starts with auto on, HA's light listed anew if it
      came or went); failed -> the applied file back to what is installed, so a restart of hassmic still finds its own
      set. A design goes just before the stock name it replaces in that name's layer (it waits and covers as stock's
      did); listening and its end are made turned by each LED (`hassmic_s_listen|hold|end_N`; hold = its loop) and
      go first in layer 4 after stock's turned ones; volume steps (`hassmic_s_volume_NN`, and the Assistant's
      `hassmic_assist_NN` instead of cyan) take the design's first frame through stock's step at stock's brightness.
      Colours through the light's gamma 2.2 (the page shows them as seen; Amazon's files taken as a start go the other
      way). Designs can add at most 3 MB (`DESIGN_BYTES_MAX`; listening is there 24 times, its end 12), checked
      before root is asked; `sysinstall.sh leds` checks the partition's room. With no design applied the set is byte
      for byte what it was. `tests/fake_web_ring.py`: refusals, assignments, apply with the test as root, the files
      made, what plays (beam 3, moved to 7), the light set again, root failing, the cap, deletes, 100 designs, a
      start, a link as the applied file. Not yet on an Echo: the restart from ota_watch while hassmic runs (the same
      `stop; start ledcontroller` as at a satellite start).
      Review (2026-10-19): what is confirmed installed is kept apart (`state/ring-installed`; `ring-applied` is only what
      root is asked for). ring.c `installed()` checks the set's digest against the installed designs, then against the
      applied ones and promotes those (root installed them at a boot, or hassmic missed the answer); `rd_start` keeps
      waiting for a request still out, else puts a draft never installed back (it would be retried at every boot, and
      the ring would lose its set to hassmic's digest). Root takes the request by renaming it into its own folder before
      it looks (no link or FIFO swapped in between), keeps sysinstall's whole reason, and a lock left by a killed install
      is taken over when its pid is gone. The wait is CLOCK_MONOTONIC (clock.c steps the wall clock): 180 s for root to
      take the request, then 15 min. New designs skip ids the ring still names; a design's big body is read only from an
      approved browser key; ring.c's buffers stop on out of memory instead of writing past their end.
      Theme packs (2026-10-19): `state/ring/packs/<id>` (50), version 2 in ringdesign.h: name, author, about, shot,
      `has <design id>` (its designs: a folder of the library) and `use <slot> <its design id>|stock`. A design is in
      one pack at most (the Echo refuses a second); a pack's animations show only its own designs, so packs do not
      reach into each other; a design from elsewhere comes in as a copy. The first version embedded its designs (two
      copies of everything, nothing to look at or change); the second without `has` let packs share designs: the page
      converts both once (fixPacks). A design deleted leaves the pack holding it; new designs skip ids packs name.
      Shared a pack carries its designs (version 1, the page's): `.ringpack` files and "Copy models" make a folder of
      new designs on the other Echo. The page: one "Designs" card, packs as folders (packshot covers) above the
      designs in no pack; a pack opened in place with its animations (the main card's tiles) and designs; Move…,
      Details (packshot style), Save as pack, delete keeping or deleting its designs. tests/fake_web_ring.py: kept as
      sent, ten refusals (not its own design, one in two packs among them), 50 at most, deletes, a pack larger than a
      request, a deleted design leaving its pack.
- [~] Light ring fill, rotation and LED by LED (2026-10-21, issue #57: a timer's progress, a washing machine, a
      battery; any LED in any colour).  ledcontroller's compositor (disassembly of donut's and biscuit's, same code;
      the frame tick 0x19228, composer 0x19758): per LED, the active animations' frames top layer first, each pixel's
      weight is what is left of 1 after the ones above, less its own brightest channel / 255; channels summed and
      truncated.  So black is transparent, and nothing dark covers: `000001` over red leaves 254/255 of it (and
      becomes 0 anyway: the HAL scales each channel by its brightness table's pwm, < 1 on both models, and
      truncates).  A first try with masks over the light (a dark pixel on the LEDs to hide) was dropped for that.
      Now one layer per LED under stock's: layers 0..11, LED i's 147 solid colours of the palette each
      (`hassmic_led_<i>_<colour>`, 1764 files; the set is 2422 files, 0.75 MB, 9.7 MB in blocks; biscuit's system
      image has 506 MB and 45000 inodes free), stock's layers moved up to 12..17 (`ring.c` `relayer`).  The parser
      (0x1b144) takes any numberOfLayers (an int, vectors sized at run time) but wants every key "0".."N-1" as an
      array, else the whole file fails and no animation plays; the layer number only orders the compositor.
      `ledctrl -s` passes the flag that lets the layers below show (only LIPC's set_animation can cut them off).
      `ledctrl` takes repeated -s/-u in one run (getopt loop, one Binder call each, in order): `ledq.c` runs the
      sets and unsets queued one behind the other in one ledctrl (32 at most), so a fill off the ring for a wake word
      is one call, ~35 ms.  Fill: HA number "Light ring fill" 0-100 % in `struct ring_light` (not saved, as the light
      is not), rounded up (1 % one LED, only 100 % the whole ring, as the light's pattern with its effect); from
      where stock's volume steps start (volume_step-01 LED 11, -05 LEDs 11 and 0, -10 11 to 2), turned by the setting
      `ring_rotation` (page, HA config number "Light ring rotation"; not exported: how this Echo stands).  0 % leaves
      the ring dark, the light on in HA.  LED by LED: action `light_ring_leds`, `colors` a string array from the
      fill's start, `#rrggbb` or dark, each the palette's nearest at the light's brightness; HA's rgb or effect
      ends it.  Every new pattern goes on before an old one goes; all of them are in `state/ring-light` for the next
      start.  FORMAT "hassmic ring 4": every Echo installs the set again once.  No room for the 9.7 MB: main.sh
      leds() makes the set again with HASSMIC_RING_LEDS=0 when sysinstall says so (stock's 6 layers, the light, no
      fill), and an installed one of those counts as current; hassmic takes either as its own (`installed` builds
      both) and lists the fill's entities only with the LEDs' own (`ring_per_led`).  A batch of ledctrl calls
      killed after the timeout has its unsets run again, each alone.  tests/fake_ha_ring.py: the set and
      its 18 layers, the entities, 50 %, rotation, 1 %, 0 %, 100 %, the action, back to one colour, the restart;
      tests/unit/ledq_test.c: queued calls in one ledctrl.
      On the Dot 2 (2026-10-21, pushed with ota-push.sh, one design applied: 2446 files): installed by main.sh in 4 s,
      ledcontroller "Number of layers=18", loadAnimations 1.54 s (1.32 with the 947 before), RSS 9.5 MB (8.6).
      Through the ESPHome API, the ring's frame read back (brightness 11: red = 40): red at 50 % lit LEDs 11, 0..4;
      25 % 11, 0, 1; rotation 3 then 2..4; 1 % LED 2; 0 % none; 100 % all; the action (red, -, green, -, blue,
      white) LEDs 11 40, 0 dark, 1 green, 2 dark, 3 blue, 4 404040; HA's green then one colour at 75 %.  Identify
      over a 50 % fill: the rainbow 0.12 s after the press, the fill back at 10.3 s.  No ledctrl errors.
      Open: the Dot 3 (its system partition's room; no system image of it here) and the Echo 2.
- [~] Light ring live (feature/led-live): any colour on any LED from Home Assistant, frame by frame, without a
      ledcontroller restart.  Measured on a Dot 3 (donut NS65741, "Büro", 2026-11-12, `scripts/led-probe.sh`
      read/stock/write; logs in device-logs/):
      - The driver is ISSI's IS31FL3236 (36 channels, I2C 0-003f, DT `issi,is31fl3236`, `channel-offset` 3).  `frame`
        is text: 12 LEDs x `RRGGBB` in hex, LED 0 first, in the order of the animation files (active-thinking's lines
        match LED for LED, no turn), a newline after it; the HAL writes `%02X%02X%02X` per LED (libacehal_led.so
        `setLedFrame`, path `k_framePath`).  ledcontroller keeps it open read-write (fd 15).
      - The driver scales every channel as it takes a frame and `frame` reads back what it got after that:
        `ledcalibenable` 1, `ledpwmscaling` 586a55 (R 88, G 106, B 85 of 127: out = in x s / 127, truncated),
        `ledpwmmaxlimit` dbffd6; all three root's 0644, from the unit's calibration (idme `ledparams`), never touched.
        Checked: 0000FD written reads 0000A9, 0000A9 reads 000071; solid_red F00 at brightness 100 reads AF0000,
        green 0F1 00D30A, white AFD3A9, orange F30 AF2900, cyan 0EF 00C4A9.  So the frame ledcontroller writes is the
        file's colour x the brightness table's `pwm` (led_mute_ring_config.json `rgbTable`, per cap colour (idme
        alsparams `capcolor`, 0 = black), 102 levels: pwm 0.122 .. 0.993 on black), and FD is the most it ever writes.
      - Brightness: the frame's values and `led_current` (the chip's current setting: 0 = Imax, 1 = /2, 3 = /4 in the
        table) both follow it.  solid_blue: level 100 -> A9 with led_current 0, 50 -> 76 / 3, 25 -> 31 / 3, 10 -> 1D / 3,
        1 -> 15 / 3.  The mute button's PWM (pwm1, period 40000) follows the level too (duty 39739 at 100, 1268 at 1:
        `muteTable`), lit while not muted.
      - ledcontroller writes only when its picture changes: idle, and with a static pattern (solid_blue) on, 0 writes
        in 10 s, 0 CPU.  A frame written by someone else stays: solid_blue's own value on an idle ring for 5 s, the dark
        frame over a showing solid_blue for 4 s.  Over a moving pattern (active-thinking, 100 ms frames) the next frame
        of ledcontroller's replaced ours after 40 ms.  It writes its frame again on every set and unset (unset of the
        last one: dark).
      - Speed: one write takes ~15 ms however it is made (cat or the shell's own print: 70 and 68 a second, 100 in
        1.50 s), nearly all of it waiting for the I2C bus: 1.3 ms of system CPU a frame (0.13 s for 100).  The Echo was
        at 54 % of its 3 CPUs before, 55 % while writing flat out, 64 % at 15 a second with a fork a frame.  Reads: 50 in
        20 ms.
      - Who may write: `/init.ledcontroller.rc` chowns frame, led_current, boot_animation and pwm1's period, duty_cycle
        and enable to ledcontroller at boot (0644, label sysfs_ledcontroller).  hassmic (uid 5100, effective gid aipc,
        real gid 3990) may read them, write none.  SELinux is no wall here (su permissive; hassmic's domain may do what
        su may), the file mode is.
      Now (`ringlive.c`, feature "Light ring live", off by default; CLAUDE.md has the parts): root's main.sh gives
      that one file to group 3991 (LED_GID, only hassmic's) at each satellite start, g+w; hassmic writes colours as
      seen through gamma 2.2 and the table's pwm for the ring's level (capcolor 0 = black), so at most what
      ledcontroller writes there (FD at 100); 30 frames a second at most, latest wins; never while one of the Echo's
      own patterns shows (ring.c `ring_busy`) or the microphones are off, ours again 150 ms after; read back every
      200 ms and put back, 5 s of rest after 3 overwrites in 3 s (something hassmic did not set animates); nothing
      left: the dark frame once.  Home Assistant: 12 lights, `light_ring_frame|animation|design|stop`, the select
      "Light ring design" of the library; "Light ring" drawn live as the bottom layer (exact colour, 11 effects, fades),
      the LED lights over it, an animation over all; the page's "Show on the Echo".  Tests:
      tests/unit/ringlive_test.c (stock's solid_blue at the five levels as the driver was written, the cap, the
      table, the writer against a file), tests/fake_ha_ring_live.py (aioesphomeapi: entities, LED/frame/animation/
      design/select, the wake word's ring and mute first, written over, "Light ring" against live, timeout, stop).
      On the Dot 3 ("Büro", 2026-11-12, a trial build in /data with the frame given to keystore by hand: main.sh's
      grant comes with the update), read back from the driver: LED 1 red AF0000, white AFD3A9, blue 0000A9, green
      00D300, each the very value stock's solid_* gives at level 100; muted: stock's 680000 ring, not one write of
      ours, ours back after; an animation of 12 frames at 50 ms played twice by the Echo; stop: dark; led_current 0 and
      pwm1 39739 as before.  Second build (ae31dd4 and after): "Light ring" magenta drawn live AF00A9 (stock's
      scaling of FD00FD), LED 1 green 00D300 over it; Comet, Fire and Rainbow move by themselves with LED 1 staying;
      off over 2 s: 220021 half way, then dark; muted (stock's 680000 ring), then `stop hassmic` and `start hassmic`:
      the red ring untouched throughout.  init's stop kills outright (no SIGTERM: an LED left blue stayed blue); the
      next start's own unsets had ledcontroller draw its frame, dark.  So the marker (`state/ring-live`) carries the
      boot id: after a reboot or a power cut the chip was redrawn by ledcontroller and the marker is only deleted.
      Review before the PR (2026-11-12): the marker held the frame as read back and was written (fsync'd) on every
      change Home Assistant made and every 5 s while an effect moved (tests: 17 writes in 8 s at a change every 0.4 s,
      ~17000 a day with an effect on: flash wear for nothing, since a moving frame never matched after a kill), and a
      kill while an effect or a fade ran left that frame frozen (no match, and with live on ring.c has no palette
      pattern to unset at the start).  Now the marker is the boot id only, written once a run, deleted at a clean end;
      the next start in the same boot darkens the ring once the mute and the Echo's own patterns are known
      (`ringlive_begin` after settings_load), unless one of them shows.  Also found and fixed: `light_ring_frame` with
      brightness 0 lit each LED at its colour's own level; "Light ring live" off left "Light ring" on an effect not in
      its list any more; a SIGTERM within the writer's 200 ms after the Echo's own pattern was set wrote the dark frame
      over it (now `ringlive_yield` from main.c `led()` and the mute).  ASan/UBSan and TSan over fake_ha_ring_live.py
      and a stress run (400 random actions with absurd values, reconnects, the setting toggled, designs saved): clean;
      no top-level ESPHome message can exceed its buffer (pb `over` drops nothing that went out before).
      Live states are not kept over a restart: everything starts off, and Home Assistant is told so (asked: always off).
      Music effects (`musiclight.c`, asked for with variants): the PCM Sendspin, the A2DP sink and Home Assistant's
      media write, each 10 ms: six RBJ band-passes (60 Hz .. 6 kHz) and the level against running peaks (24 / 30 dB
      under, falling 2 dB/s), beats when the bass is 1.6x its 0.7 s average and rising, 250 ms apart; stamped with the
      output's queue (music_queued_us, bt_queued_us), so they show when heard.  On made-up music (unit test): a kick at
      120 bpm 8 beats in 4 s, its band 0.99 on the kick and 0.06 between, heard 210 ms after it was fed with 200 ms
      queued; through Home Assistant's play_media on the PC "Music pulse" went FD on each kick and 00 between, 5 in
      2.4 s.  Asked again (2026-11-12: "boring, they look odd; what does Music rainbow even do"), seen as pictures
      first this time (tools/ringviz: a row a frame, the ring cut open): the VU meter was full all the time (levels
      against their range sit at the top in music mastered loud), beats came only from jumps in the bass (rare where the
      bass never stops), no sense of the bar.  Second version: 12 bands, the level as punch against 1.5 s, drums from
      log-amplitude flux with level gates (on tools/ringmusic.py's track, 124 bpm, written down: kick F 0.46 -> 0.89,
      snare 0.28 -> 0.60, hi-hat 0.87 -> 0.91; the dB flux counted bass notes and chords out of silence as drums), tempo
      124.3 (autocorrelation), the grid on 73 of 73 beats where the kick plays (a circular mean of the kicks sets its
      phase: before, it kept the phase it started with, 150 ms off, and the 20 % window never pulled it in), the accent
      every 4 beats on bar or half bar (1 against 3 is not told apart: four on the floor has a kick on both, and the
      track's pads come in too softly to hear the chord change); effects Music beat, spectrum, VU meter (stereo), orbit,
      drums, aurora.  make unit-ringviz keeps those numbers.  Open: on the Dot 3 with real music.
      Found on the Dot 3 (2026-11-12, "Music spectrum" set through the API): "Light ring"'s state message was cut (48
      bytes, the longest effect names need 51), aioesphomeapi refused it ("Wire format was corrupt") and Home
      Assistant dropped the link and connected again, ~400 times in a minute, until the effect was set back.  pb.h
      dropped what did not fit and the message went out cut; now `struct pb` says `over`, send_to sends none such and
      logs it, the light's state has a buffer of its own, and tests/fake_ha_ring_live.py sets all 17 effects and wants
      each back whole (it failed on the build before with the same corrupt message).
      Review on the PR (2026-11-13): an inner message (an action's argument, a Bluetooth characteristic) cut short
      went out inside an outer one that looked whole: `pb_msg` carries `over` out, ble_db leaves out what does not fit
      whole (tests/run.py with send_to aborting on `over`: none).  A frame of ours could land after ledcontroller's for
      a pattern just set (ringlive_yield only poked the writer): led() and the mute now bracket ring_set with
      ringlive_yield/_yield_end, the writer's write is under write_lock and checked against yielding and yield_gen;
      SIGTERM's handler only where ours shows since our last write, in hassmic's own pid.  HA's media to the music
      analysis with the TTS stream's queue (modelled) instead of 0.
      The Dot 2 (biscuit, on USB, 2026-11-13, `scripts/led-probe.sh` read/stock/write; the write
      stage now has a measured case per model and sets brightness 100 itself): the same IS31FL3236 at 0-003f, the same
      `frame` text, the same `init.ledcontroller.rc` (its header says Donut_puffin); no mute PWM (the mute is the red ring
      in `frame`, 1C0000 at level 5).  One table, `default` (cap colour 0 only; radar's file is byte for byte the same):
      pwm 0.129 at 0 .. 0.875 at 100.  `frame` reads back what was written, no calibration: solid_blue at 100/50/25/10/1
      reads DF/C0/68/3C/22 = the table's pwm x 255, truncated; led_current 0 at 100, 2 at 50, 3 below.  Idle, a frame
      written by someone else stays (5 s); over a moving pattern (active-thinking) overwritten at once; over a static one
      (solid_blue) ledcontroller writes its own back after 410 ms (the Dot 3 never did: the safe way).  77 writes a
      second (13 ms each, cat or print alike).  /proc/<pid>/io is missing on its kernel (the probe's write counts read
      0).  So `ring_frame` and `LED_FRAME` for biscuit.
      Its table is ledcontroller's 0760 (in system.img too; the Dot 3's 0644): hassmic could not read it, "not here: no
      brightness table".  Root's main.sh `led_frame` copies it to /data/local/hassmic/led-table.json (root's folder,
      0644), ringlive_start reads that when /system/etc's is not readable.  Tried on the Dot 2 (signed push, ESPHome
      API from the PC with its key): LED 1 red on the driver's LED 11 at 2E0000 (level 5: pwm 0.184 x 255), "Light
      ring" blue under it, Comet moving, Identify taking the ring and giving it back, SIGTERM dark at once, SIGKILL
      left Fire frozen and the next start darkened it ("what the last run left"), mute pressed over Comet: stock's
      380000 ring 5.5 s, not one frame of ours in between, Comet back 0.9 s after the unmute's own animation.
      Found there: after a fade to dark whose last frames already read 00, the writer kept the ring as its own (the dark
      frame was what it wrote last, so no write and no hand-back) and would put dark back over any frame that came, until
      the mute's hold and resume.  Now nothing left of ours always hands it back (ringlive_test fails before).
      The Echo 2 (radar) from its firmware, against the Dot 2's: the same kernel (3.18.19 at ecb8cb4) with the same
      leds_is31fl3236 driver (its strings identical; no calibration attributes, which only the Dot 3's 4.4 has), the same
      device tree node (is31fl3236@3F, channel-offset 3), libacehal_led.so's scaleDutyCycle, setLedFrame, set/getBrightness
      the same instruction for instruction (another build, the same 50 symbols and sizes), libled_controller.so and
      libled_resources.so byte for byte, the table byte for byte and 0760, init.ledcontroller.rc and the patterns'
      names and LED order the same; ledcontroller itself differs by AIPC service names only.  So radar gets them too,
      matched by firmware, not probed on one.
      The Echo Dot 5 (cannoli, 2026-11-16, on the PC only, no Dot 5 at hand): no frame file there (the W4970 is the
      SCP's LED manager's, behind /dev/tinysys_ipc_2), so the frames go the way the light's do: one looped frame a
      picture into a slot of ours, `hassmic_live`, replaced in place by `aceLedMgr_updateAnimationData` through
      libhmled.so (one more animation: 184 with stock's, well under the ~400 the LED manager takes), set once and
      unset for the Echo's own patterns and the mute (the compositor would mix ours into their gaps, as the light's).
      Full duty: its ledcontroller hands the LED manager the brightness tables (libacehal_led_interface.so
      `prepare_brightness_tables_for_acs`, `mpcClient_setBrightness`), which scale every animation; the light's slots
      are written unscaled too.  Through ring.c's connection (the test's stand-in serves one client at a time).  Found on the way: after ledcontroller ended (root's ledc_watch starts it again) the
      light stayed dark until Home Assistant changed it; the connection's hang-up is now looked for every 200 ms
      (`shim_check`) and the light and the live frame are drawn into the new one.  tests/fake_ha_ring_live_acs.py.
      Reviews (2026-11-16): the shim dropped a client idle for 30 s, which read as ledcontroller gone: no idle
      timeout now (ledshim.c; the new set's digest has root restart ledcontroller with it).  The live frame's round
      trip goes under a lock of its own (`shim_lock`), not ring.c's nor write_lock, so a pattern of the Echo's own
      being set (maybe under core_lock) never waits for the LED manager; only -s/-u are queued under them.  A hangup
      counts as a connection (`shim_conns`), so a frame put into a ledcontroller that went away is put again.  What of
      ours shows as one frame is set again every 30 s (a set ledq lost); effects are not (a set may restart them).
      main() waits for ledq at its end, so the live slot's unset runs.
      On the Dot 5 (cannoli fc66a9, 2026-11-16, ota-push.sh, the ESPHome API from the PC; the LEDs read back through
      the shim's new "?leds": aceLedMgr_getLedState(led, out) = message 0x13 to the SCP, 5 bytes a LED: on, the
      ring's brightness, RGB as sent, so full duty is right; src/tools/ledstate.c):
      - An update stops the animation it replaces: a slot playing red read back dark after its update, green only
        after ledctrl -s (what PLAN's "became a 24-frame pulse in place" missed: a set followed).  Started again in
        the shim after each update (its wrappers of ledcontroller's start/stop, the config copied), every frame was
        dark for the ~30 ms a start takes: Fire blinked badly (seen).  Now `hassmic_live` and `hassmic_live_b` swap:
        the frame into the one not showing, started, the other stopped (one layer shows its first active one): Fire
        smooth (seen).  An update 13 ms, a swap ~47 ms: ~20 frames a second; CPU with Fire: ledcontroller +6 % of a
        core, hassmic +2 %.
      - Checked by readback: LED 1 on the ring's LED 11, a frame with a timeout dark after it, an animation twice and
        dark, Identify's rainbow and a volume step over it (gaps dark: the slot hidden first) and the ring back after,
        soft mute's red ring and back, ledcontroller killed: drawn again unasked 11 s later (now a retry every 2 s
        there), hassmic killed with an LED on: dark at the next start.  ledctrl -g kept listing patterns long unset.
      - Not about the Dot 5: Home Assistant's media (play_media) puts the core in SPEAKING, whose stock ring loops,
        so the live ring waits for the whole song and the music effects never show over HA's media (any model; the
        PC test's stand-in set has no looping speaking ring).  Sendspin and Bluetooth set no pattern.  Open.
      - Fire stood still between steps after days of uptime (issue #192, 2026-11-17): its noise took the monotonic clock
        in ms as a float (`t / 90.0f`, 24 bits): 64 ms steps from ~6 days on, 128 from ~12, 256 from ~25.  The picture
        then changed ~4 times a second, and the writer, which writes only a frame that changed, sent ~4 a second: so the
        reporter's 3.7 is most likely this (inferred: the arithmetic fits) (ring-live-acs wants 10; their uptime not
        known, the test's clock is CLOCK_MONOTONIC, a fresh CI runner passes).  `noise` takes a double now.
        `ringlive_test.c`: every non-music effect makes at least 3/4 of the new pictures in 2 s after 30 days' uptime
        that it makes after a minute (all but Sparkle, whose flares differ, the same number) (Fire on the old code: 4 in
        1 s against 30 after a minute; now 60 in 2 s either way).  Not seen on an Echo (none up that long here); the
        arithmetic is the same there.  The same test's fade was sampled once at 200 ms, which CI caught still at the
        light's FD under `make -j unit` (4 cores; the writer stalled 200 ms or more there, not explained; the same run's
        effect counted 15 frames in 1 s): it now watches the frames for a value in between and for dark no sooner than
        300 ms (a load only makes it later).
      - Home Assistant's flash of "Light ring" and its effect "Blink" stayed dark (2026-12-28): in the dark half nothing
        lit was the ring's end for the writer, which handed it back and slept 1 s, their whole period, so it woke in the
        dark half every time.  A light that flashes or runs an effect with something to show now counts as ours in its
        dark moments too (`light_moves`, as an animation's dark frames already did): no hand-back and no log line a
        blink, and SIGTERM and the Echo's own patterns find it as any light of ours.  An idle ring, a Blink at
        brightness 0 included, still has the writer look once a second.  `ringlive_test.c`: both lit, dark and lit
        again (never lit again on the old code, the writer slowed by 220 ms a frame too), and the idle looks counted.
        A change of the light also wakes the writer now (`light_set` in proto_esphome.c): asleep for its second, it lost
        up to half of what a 2 s flash has lit (`fake_ha_ring_live.py`: 0.99 s lit, 0.60 s without the wake).
        On the PC only, not tried on an Echo.
- [x] Light ring live, written over right after its write (2026-12-27): what is read back after a frame is what later looks
      are compared with, so a frame of ledcontroller's that landed between the two was taken for ours and stayed, for a
      picture that stands still.  What reads back is scaled by the unit's calibration, so it cannot be compared with
      what was written: the same frame is written once more at the next check (200 ms), until it reads the same twice.
      One write more per still picture.  `make unit-ringlive` lands a frame there every time.  Not seen on an Echo.
- [ ] Idea (the user, 2026-11-12): the Echo's own patterns overridden from Home Assistant, e.g. "Thinking" red when
      the speaker is recognised as one person, green as another.  The live ring would draw the slot itself (a design
      of the library, or stock's look in another colour), at once, mid-request.  An action `light_ring_override` (slot,
      design or colour, for this request only by default / for minutes, capped / until cleared), over the keyed link
      only, never kept over a restart, under the live ring's brightness cap.  Never for what tells about the
      microphones or privacy: listening, microphones off and on, Drop In's calling, ringing and call, page login,
      factory reset, not set up; only the cosmetic ones (thinking, speaking, not understood, timers, volume, do not
      disturb, identify).  Who spoke has to come from Home Assistant.  Not built yet.
      The update path on the Dot 3 (2026-11-12, ota-push.sh with the owner's key): the bundle installed, passed its
      self test and became the factory copy, hassmic ran with group 3991 (runas takes numbers) and the Wi-Fi module
      came along; but main.sh's grant failed: "chgrp: group '3991': No such file or directory" (toybox's chgrp takes
      names only), and live was off ("not here"), safely.  Now `otatool chgrp GID PATH` (a number only, never 0, a
      file only; tests/otatool_test.sh) does it.
      Open: biscuit and radar (`scripts/led-probe.sh read` finds the driver by itself; same 0-003f by PLAN's earlier
      reads, calibration per unit; then `ring_frame`/`LED_FRAME` for them); the band of the Shows and the Echo
      Input's one LED are not part of it; a theme pack applied from Home Assistant (root's install, as Apply) asked
      about, not built.
- [x] A ringing call answered by voice (issue #240, 2026-11-26): "<wake word>, answer" (and "pick up", "accept",
      "abnehmen", "décroche", "contesta", "rispondi", "opnemen", "răspunde", ...: main.c `core_transcript`'s
      `answers[]`, whole transcripts only, beside `hangups[]`) while `call_was` is ringing.  A phone's call (HFP)
      always: Home Assistant answers those anyway.  A Drop In ("ask") and a plugin's call only with setting
      `answer_by_voice` (Voice, page only, exported, off) and only in a run this Echo's own engine began (`run_source`
      PLUGIN_REQ_WAKE_WORD and `core_local_wake`, from idle or cutting a reply: barge_src): a follow-up
      (continue_conversation), start_conversation and -w remote's wake word are runs Home Assistant opens itself; the
      transcript is Home Assistant's in every run, and the engine also hears what Home Assistant plays on the Echo
      (docs/SECURITY.md: residual, the owner's choice).  A phone's in any run, a question back included.  Not
      answered: the words go on to Home Assistant, the log says why (also when the call stopped ringing meanwhile).  Tests: fake_plugins_call
      5b (off, a follow-up refused, answered), fake_ha_dropin (off, "Réponds !" on), fake_hfp ("Abnehmen." without the
      setting).  Not done (the issue's second half, declined: docs/plugins.md 1, "a plugin in Home Assistant's place"):
      spoken commands declared by plugins; Home Assistant's sentence triggers on a plugin's `ha.actions` do that.
      Open: arbitration does not favour the ringing Echo, so "<wake word>, answer" said where another Echo wins the
      round answers nothing; Wyoming never asks `core_transcript` (neither "hang up" nor "answer" there).
- [~] Phone calls over Bluetooth, the Echo as hands-free unit (HFP 1.7 HF, CVSD; issue #233, 2026-11-25): hfp.c,
      scoaudio.c, cvsd.c, setting `bluetooth_calls` (off).  docs/re-hfp.md has where each chip puts the audio and every
      measurement.  No chip moves SCO data over HCI; the audio goes as stock's HAL has it: cannoli DL6/UL5 through
      PCM1 (kernel DAPM routes), donut DL2 / DAI through the 2nd I2S (stock's mixer_paths "bt-sco"), checkers
      VOIP_Call_BT_*, donut and checkers with the MT7668's 0xfc72 03 10 00 4a (cannoli's newer driver sends it,
      theirs not), biscuit the air's CVSD on /dev/ebc, coded in cvsd.c.  Measured Echo to Echo with tones both ways
      (scoprobe for the link, tinyplay/tinycap, ebcprobe), every direction of every model.  hassmic's HFP on hardware
      against PipeWire 1.6's audio gateway: biscuit and cannoli, service level connection, the link accepted, audio in
      (biscuit 1752 packets in 6.6 s, 8 lost; cannoli 401 frames, 0 lost), the room's sound out from biscuit; a
      /dev/ebc teardown race rebooted biscuit once (fixed: the last thread closes it).  The Echo Dot 5's BR/EDR address
      was the chip's default 00:0c:43:29:50:01 on every unit: ble.c sets the idme's with 0xfc1a.  PC test
      tests/fake_hfp.py (SDP, RFCOMM, the AT exchange, ring/answer/end/dial/handset/take here/do not disturb, both
      directions' audio over HCI), unit-cvsd (with a real chip's CVSD in testdata/hfp).
      Then (2026-11-25, same day): remote volume (+VGS both ways, the phone's taken only while a call's audio is on
      the Echo: core_call_volume), a second call (AT+CHLD=?, AT+CCWA=1, +CLCC where the phone has enhanced call
      status; AT+CHLD=2 by the action button with a call waiting and HA's "Switch phone call", AT+CHLD=1 to end
      beside a held one; HA "Phone call waiting"), mSBC where the host codes the link (ebc, hci: sco_wideband();
      AT+BAC=1,2, +BCS answered, the link's air mode decides, "take it here" as AT+BCC; msbc.c's H2 framing with
      losses; sbc.c's msbc_* against libsbc: decoder 79 dB to sbcdec -m, encoder the same SNR as sbcenc -m, every
      flipped CRC-covered bit refused).  tests/fake_hfp.py: all of it, mSBC both ways through sbcenc/sbcdec -m.
      Wideband on hardware (same evening, docs/re-hfp.md "Wideband on the PCM paths"): cannoli's MT7663 codes mSBC
      from/to 16 kHz on its PCM pins, set up and accepted (Enhanced Setup/Accept, data path 1; 5 kHz 100 %, 6 kHz
      99 %): board `sco_msbc_chip`, scoaudio.c `sco_accept_params`, the PCM devices at 16 kHz.  biscuit's /dev/ebc
      carries hassmic-made mSBC out at the air's rate and hands in a chip's, both decoded (sbcenc/sbcdec -m); its
      whole stack against PipeWire's gateway: SLC, codec negotiation to mSBC, +VGS both ways.  donut's MT7668 takes
      Enhanced Setup/Accept and sets up no mSBC link on data path 1 with transport unit 0; with 16 it does, both ways,
      on donut and checkers (5 kHz 100 %, 6 kHz 100 %), and cannoli takes 16 too: one parameter set, board
      `sco_msbc_chip` on donut, cannoli, checkers.  (The MT7668 also passes transparent bytes, two 8-bit slots a frame,
      which the SoC's mono bus halves: no use.)  Stock never had wideband calls (static: docs/re-hfp.md).
      Open: a real phone (Android, iPhone) on each model; an mSBC call end to end through hassmic (the paths measured
      with the probes; PipeWire's gateway reports no call); cupcake, cronos, crown, athena wideband on by their chips' measured siblings, never run; the mSBC fallback's
      untested branches (fake_hfp.py: the once-per-answer bound of the re-armed window, an accept the command queue
      dropped, a CVSD link's failure not counted) and a chip refusing the CVSD accept (0x0429) or our setup (0x0428),
      which nothing turns into a link failure (the answer's window runs out);
      donut and checkers
      with hassmic's HFP (their paths measured only Echo to Echo); cannoli's microphone towards the phone unmuted (the
      trial's -67 dBFS: it was muted, zeros as meant); the phone's voice assistant (AT+BVRA: its audio link is refused
      without a call now, by design); radar (ebc), cronos, crown (pcm, checkers' links) set from their firmware,
      never run; athena: below; cupcake donut's path (its bootloader's GPIO table muxes
      the 2nd I2S, its device tree does not), never run; rejecting a waiting call from the Echo (AT+CHLD=0: none of
      its controls does it yet).
      athena (issue #476, 2026-12-31): on a user's unit calls rang and were rejected, an answered one was garbled noise:
      the HAL's VOIP_Call_BT_* drive the DAI BT / MRG interface, which no pin state of its device tree selects.  Now
      I2S3DL3_PLayback / I2S0VUL2_Capture with Audio_I2S0_I2S3_4pin, the pins its device tree does mux (docs/re-hfp.md
      "The Echo Show 8 2nd gen's pins"; from the firmware).  Open: never run; its /proc/asound/pcm to be added to
      testdata/hfp; the first of the user's two calls ended within a second of the answer, not explained.
      A real phone (2026-11-25/26, a user's Echo Dot 5 with a Redmi 12C, issue #233): SLC with features 0xf67, mSBC,
      downlink clean (e.g. 4831 frames in, 4827 played, 0 lost, 0 late); the uplink (micAsr, the call's gain and gate)
      heard but quiet from across the room, clearly better at 30 cm, WhatsApp worse than a cellular call; noise
      reduction made no difference (it is the pipeline's, not the call's).  Talker -50..-58 dBFS in micAsr at a
      normal distance, at NEAR_MIN_DB.  Then (2026-11-26): cannoli `call_mic` 2 (offered, micAsr by default: from
      the firmware only, stock's libpjmedia-audiodev.so plays Voip and records micHfp as on donut and biscuit, and
      its AFE.cfg "Voice" path is biscuit's: AEC, Frequency Masking RES, the same NR and CNG, FB AGC -23 dBFS, +20
      constant, +12 at most, 16 kHz mono); "Call microphone" moved to the Voice page's Calls card and shown with Drop
      In or HFP on (it was a child of Drop In: hidden without it); a `call: sent ...` line at every call's end
      (microphone, talk share, level in/out, gain, unducked share).  An Android TV box (Mi Box, Android 14) paired
      as a music source connected for calls first and kept the phone out: a phone (class of device major 0x02) now
      takes the place from a gateway that is no phone and has no call (fake_hfp.py "two gateways").  Seen in the same
      log: calls the user took for incoming came as callsetup 2/3 (the phone's own "outgoing"), no RING or +CLIP:
      asked.  The same user then built `call_mic = 1` on cannoli and measured it (HASSMIC_DROPIN_TRACE, WhatsApp and
      cellular): micHfp never stalled; speech -10..-30 dBFS (micAsr -50..-58), the room between words -88; a count at
      30 cm, 1.5 m, 3 m: -27, -28, -29 dBFS median, all past the gate after the first second; the far end "a huge
      difference".  cannoli `call_mic` 1 since.  Left: call.c's echo suppressor on micHfp.  The far end plays at
      -6..-10 dBFS, micHfp's AGC brings speech near that, so a reply's first DOUBLE_TALK_N frames were learnt as echo,
      `es_c` reached its 0 dB cap within seconds and no reply passed as double talk again; with the hold falling
      20 dB/s, speech within 1 s of the far end went out at full level 7..36 %, 1-2.5 s 68..86 %, later 96..100 %.  Now
      on micHfp where measured (`board.call_echo_cap_db` -30 on the Dots): `es_c` capped at -30 after 2 s, double talk after 2 frames, the hold falling 50 dB/s; unmeasured models keep micAsr's tuning.
      `make unit-call` H1 (the user's pattern: 0 of 154 reply frames at full level before, 144 after) and H2 (an echo
      28 dB under the playback left in micHfp stays ducked).  radar `call_mic` 2 (offered from its firmware: stock's
      pjmedia records micHfp, AFE.cfg's "Voice" path VAEC + Lite RES, AGC -26).  The Shows and the Echo Input the way
      their stock calls do it (static, docs/re-checkers.md "Calls"): MODE_IN_COMMUNICATION (media.audio_policy
      setPhoneState, 3 on Android 7, 4 on 9), the call on the music stream (stock's voice stream has another volume
      curve: speaker -24..0 dB against music's -58..0, Show 5), the recorder on VOICE_COMMUNICATION
      (the HAL's libasp "Voice" pipeline), board `call_mic` 2 on checkers, cronos, crown, athena, cupcake.  Beside
      the assistant's as stock's: Fire OS's policy lets a second recorder start only beside HOTWORD/2999/3000, so
      the assistant's records HOTWORD while Amazon's call processing is chosen (the firmware's android::AudioRecord
      by dlsym on SDK 25, OpenSL ES preset 6 on athena); where that fails, VOICE_RECOGNITION and the one recorder
      switched for the call.  On the user's Show 5 (2026-11-26, a Drop In to a Dot 3, nobody talking): HOTWORD
      capture 6 s in 6 s at the room's -62 dBFS (a read that does not wait answers WOULD_BLOCK: fixed after the first
      try took it for an error and fell back), setPhoneState status 0 both ways, the VOICE_COMMUNICATION recorder
      beside it carried 96 % of the call while the HOTWORD capture went on (5 s in 5 s), 0 frames missing.  Open: a
      talker's levels and the wake word on HOTWORD.  Then (same day, the maintainer: "no reason to ever disable
      it"): the setting `call_mic` removed (settings.c `retired`: an export's or config's line read without a word),
      Amazon's call processing on every model that has it, `board.call_mic` 1 on radar and the Android five.
      HOTWORD only for a call (`hot_for_call`, callmic_open to _close: a review's point, an Echo that makes no calls
      records as before); on the Show 5 the switch at a call's start ~80 ms, both recorders, back after.  Reviewed in
      22 rounds (code-review high); the last ones' findings were edge cases, most in the HTTPS client of #236.  Left
      open from them: http.c tries a name's addresses one after another with the whole connect_s each (libcurl's happy
      eyeballs tried IPv4 ~200 ms after IPv6), so a network with broken IPv6 waits or fails; the capture thread's
      fatal end waits in main()'s accept() until a client comes (before this work too).  Open: a talker's levels and the wake word during a
      call on a Show; radar, cronos, crown, athena, cupcake never run. (survey 2026-10-01): offline alarm clock and
      reminders (HA has timers only).
      Not worth mapping: Matter (`ace_chip_service`), Sidewalk/BLE mesh, calling outside the house (`commsd`), stereo pairs.
- [~] Calls with Amazon's call microphone (2026-11-13, Echo Dot 3): a user's calls from a Dot 3 sounded dull and full of
      the room next to a phone's, and worse than stock's Drop In had. micAsr is the ASR path (no NR, no AGC) under our
      +20..+30 dB gain.  AFE.cfg (`/system/vendor/etc/audio-algorithms/`) has a "Voice" path beside "ASR": VOIP
      MicPreProcess +6 dB, VAEC, Frequency Masking Lite RES, Recursive Magnitude Estimation NR, Random Filler CNG, FB AGC
      (target -22 dBFS, +20 dB constant), VOIP Tx Parametric IIR = VOIPTxParametricEQ.cfg (+6 dB peak at 1.9 kHz, -3 dB
      shelf over 3.5 kHz), Tx limiter; no beamformer.  Its output is **micHfp while a Voip stream is open** (logcat
      "VoIP mode 1"); without one micHfp is the bare mic (the Drop In entry below saw that case).  micPstn is the bare
      mic at 8 kHz.  One take on all four streams in call mode, listening mode on, a talker across a kitchen: speech /
      pauses micRaw -52/-65 dBFS, micAsr -48/-65, micHfp -20/-43, micPstn -52/-65; micHfp 15 dB less over 4 kHz than
      micAsr.  (An earlier reading of "muffled microphones" was a wrong reference: the bare mic at 30 cm has speech's
      usual tilt; across the room the room takes 5-8 dB over 4 kHz.)  Calls now send micHfp (`call.c`
      `callmic_thread`, setting `call_mic`), without micgain, the gate's duck -12 dB.  On the Dot 3 (a SIP call from a
      phone, a branch with a SIP client on this code): "exactly as I recall" stock's, in G.711 and in Opus.  First try
      refused the stream: its format getters answer -1.  `fake_ha_dropin.py` 7b: the hall's call microphone (a 700 Hz
      tone, `HASSMIC_CALL_CAP`) arrives at its own level (-21.8 for -20), switching mid-call goes back to micAsr.
      Dot 2 (biscuit, 2026-11-17): AFE.cfg's "Voice" path has AEC (not VAEC), Frequency Masking RES, the same NR and
      CNG, FB AGC target -23 dBFS, +20 constant, +12 at most (donut: +6 pre-gain, +15), no pre-process.  13 s of speech
      played on Voip (volume 50), micRaw and micHfp read beside it, no talker: 300-3400 Hz, the echo micRaw -50.6 /
      micHfp -67.5 dBFS (-14.6 dB; the front end logged ERLE 10 dB), the room without the far end -65.6 / -59.1 (+6.5,
      the AGC); micHfp dips to -80 under the echo (RES), its coherence with micRaw is ~0.  So micHfp is the call path
      here too, and the Drop In entry's "micHfp is the bare mic" (2026-10-08) was wrong.  Unlike donut, opening micHfp
      alone starts the call path ("AFE VoIP Diagnostics started"): on TTS the echo was 13 dB under micRaw's as well.  A
      talker's level from the AGC's figures: donut's -52 dBFS talker in micRaw + 32 dB = -20, so the gate's -45
      (`NEAR_MIN_HFP_DB`) and the far end's 25 dB over its floor (`FAR_OVER_DB`) hold with room to spare.
      Dot 2 with a talker (2026-11-17, the same Echo, call mode, a talker for 12 s then the Echo's speech on Voip;
      micRaw, micHfp and hassmic's micAsr dump side by side), 300-3400 Hz, voice median / p90, its quiet after, the echo
      alone: micRaw -51.7 / -48.4, -65.0, -63.2; micAsr -55.4 / -47.6, -66.7, -66.9; micHfp -30.4 / -22.0, -52.8,
      -64.0.  Voice over the room: micHfp 22 dB, micRaw 13, micAsr 11; the echo 11 dB under micHfp's room.  Full band
      micHfp -26 / -16 dBFS (AGC target -23).  The gate: 99 % of the voice frames over `NEAR_MIN_HFP_DB`, 91 % over the
      room + 9.  Over 4 kHz 6 dB less than micRaw.  Half of every stream's energy was a 120 Hz hum of the room (in
      micRaw too).  The front end's own "Near-End Active Speech SNR" said 1-2 dB for these takes: not to be trusted.
      Per model: `board.call_mic` (donut and biscuit 1); radar and cannoli have the path in AFE.cfg (radar VAEC + Lite
      RES as donut, cannoli AEC as biscuit) and keep micAsr until measured as above.
      A stall: the mixer's read waits up to 1.5 s for nothing (audio_mixer.c), callmic_thread gave up after three, and
      the capture thread stood aside all along: 4.5 s without audio, and the far end ends a call after 5 s (4 s in
      the test, where it did).  Now the capture thread sends micAsr once micHfp has been silent `HFP_STALE_MS` (250);
      micHfp takes over again when it is back, after three empty reads it is given up.  A Voip stream that fails also
      ends micHfp for the call (`voip_gen`: the bare mic again, without our gain).  Each swap of sources restarted
      the gate with listening mode's state, so a side that talked as micHfp stalled kept the front end listening (its
      canceller frozen) for the call: the state is kept across a swap now.  `fake_ha_dropin.py` 7c
      (`HASSMIC_CALL_CAP_STALL`): a short stall, micAsr meanwhile, listening mode off in its silence, micHfp back and
      heard; a long one, longest gap at the kitchen under 800 ms, the call goes on; 7d (`HASSMIC_VOIP_FAIL`).  After a
      failed Voip stream the playout went on telling the echo suppressor what it no longer played: the far end's voice
      ducked this side for the rest of the call; it counts as silence now (7d: the hall's trace).
      Open: Echo to Echo with micHfp on both ends, the -12 dB tuned on a trace, double talk, the Echo 2 and Echo Dot 5,
      a call while music plays.
- [x] Drop In between Echos (2026-10-08, asked by a user with ten Echos who used Alexa's as an intercom). `dropin.c`:
      calls signed on the arbitration network (new arb type `T_MSG`, `arb_tell`, broadcast like the rest, repeated:
      invite every 250 ms until answered), audio unicast UDP 28932 (`-i`), Opus 16 kHz 20 ms 24 kbit/s inband FEC (stock
      libopus has the encoder on donut, biscuit, radar; 4 symbols more in `stubs/libopus.syms`), XChaCha20-Poly1305
      under a per-call key (X25519 of ephemeral keys, BLAKE2b keyed with `arb_derive("hassmic drop in 1")`). HA: action
      `drop_in(target)` (keyed link only), text sensors "Drop In"/"Drop In with", button "End Drop In", listed while
      the setting `drop_in` is on; `drop_in_answer` auto/ask; page `POST /api/dropin` and a button per member.
      Blueprint `blueprints/automation/drop_in.yaml` (conversation trigger). The first version asked for
      manufacturer "Amazon", but HA takes manufacturer and model from `project_name` (`hassmic`, `echo-dot-2`) and
      ignores field 12, so it found none and HA said "Done" (#20; the reporter's real HA 2026.9.4, three biscuits,
      called fine with the manufacturer test gone). Then made robust against what HA lets people change and what HA
      does on errors (all read in HA 2026.10.1's source):
      - Echos: devices of ESPHome entities and of every `assist_satellite` (`integration_entities('esphome')` first
        takes the entities of a config entry *titled* "esphome", if any) with manufacturer `hassmic` or `Amazon`
        (`async_get_manufacturer_model`) or a known model. Their "Drop In" sensor: the sensor whose state is one of
        `dropin_states`, preferring icon `mdi:phone-in-talk` (kept in the state while unavailable: `entity.py`
        `__async_calculate_state`), then an id ending in `drop_in`; icon or id alone when the state cannot tell
        (unavailable, disabled). Others only with all three. Entity ids never needed.
      - The action: HA registers `esphome.<device_info.name with - as _>_<service>` (`build_service_name`); the device
        registry's `name` is `friendly_name` as reported, rewritten on every connection (`async_get_or_create` passes
        `name`), never `name_by_user`. So the slug of `name` (umlauts spelled out like `node_of`), else model + last 3
        MAC bytes from the `mac` connection (`format_mac`: lowercase). `tests/blueprint_dropin.py` holds every board's
        project to `hassmic.<slug of default_name>`. Target: the device's `name`, which `dropin_call` runs through
        `node_of` like the target did (every Drop In build has `name_make`, so name and node agree).
      - ServiceNotFound is a configuration error that `continue_on_error` does not catch (`script.py`
        `CONFIGURATION_ERRORS`), and a failed run gives the conversation `None` = "Done" (`conversation/trigger.py`).
        No template can test for an action (no `has_service`). So the call goes through `automation.trigger` on the
        automation itself with `variables: dropin_call`: that run makes only the call; `async_trigger` catches
        ServiceNotFound (and makes a repair naming the action) and HomeAssistantError, and the sentence's run goes on.
        Run variables beat the automation's `variables` (`ScriptVariables.async_render`), so the call run is told
        apart by them. Without `this` the action is called directly with `continue_on_error`.
      - Success: wait (4 s, `ANSWER_MS`) for the source's sensor in calling/ringing/connected, then (5 s) for it to
        leave calling or the target's to ring; idle again = refused. A refusal within milliseconds can reach HA
        without any "calling" (the loop thread reports the state it finds), so a refusal is told after 4 s.
      - Replies 9 per language (a list set by hand with fewer takes English for the rest); the target picked by area
        (HA's `area_id`: aliases, case, spaces; or slugs with and without umlauts spelled out), then name, floor, a
        word; the source matching first answers "This is the Echo in …"; of several Echos the idle one with Drop In.
        Waits read in their own sequence (HA before 2025.4 scoped variables per nested sequence).
      Checked: `tests/blueprint_dropin.py` (jinja2 sandbox + HA's extensions as stand-ins, HA's `_parse_result`, a
      runner for the actions incl. ServiceNotFound and state changes in order; 63 checks). And a real HA 2026.10.1
      (scratch venv, own network namespace) with three `build/hassmic-host` (`unshare -rm` + a bind-mounted
      `/sys/class/net/wlan0/address` for distinct MACs), one of them the released 2026.10.08.213741 build: by area
      with the sensor's entity id renamed and the device renamed, German, "this Echo", busy, no Echo, a name given in
      HA, the old build as caller and callee, do not disturb (refused: "did not go through" after 4.0 s), the callee
      stopped ("offline" after 4.0 s), and an Echo whose name slugs differently ("…Ł"): first name not found in its
      own run (repair created), second name called, "Calling Küche" after 4.0 s; no sentence run ended in an error.
      Calls that start answer in 10-20 ms.
      Then (same day) what came of a call, told by the Echo, for replies at once and with the reason:
      - `dropin.c` queues every state and result for the core in order (`ev_push`, drained by the loop's
        `tell_core`). With one flag and the state the loop found, a refusal within its 20 ms poll (do not disturb on
        loopback: 1 ms) went idle -> idle: HA never saw "calling" and `core_dropin` played nothing. Now the first
        invite goes out only after the core was told "calling" (`invited`; `ANSWER_MS` counts from it), so HA always
        has "calling" first, and calling -> idle plays `SND_CALL_OFF`. A call refused here (not a member, muted,
        busy) has a result too and plays the same sound (`core_dropin_result`, `here`).
      - Results (`dropin_results`, the event types): connected, ringing, busy, do_not_disturb, microphones_off,
        drop_in_off, declined, not_answered (from the callee's refusal words, the same in every build), no_answer
        (4 s), not_found, busy_here, microphones_off_here, cancelled, failed. HA: event entity "Drop In result"
        (`KEY_DROPIN_RESULT`, listed with the other Drop In entities). An event entity because its state is the
        event's time, forced past the last one (`event/__init__.py` `_trigger_event`): every call changes it, the
        same result twice included, and the blueprint tells this call's from older ones by the state alone; its
        `event_types` is a capability attribute, kept while unavailable (`entity.py`), so the blueprint finds it by
        its types whatever its id. Settings page: `result` and `attempt` in the status; a toast says why a call
        from the page did not connect.
      - ESPHome action responses, weighed and left out: HA registers `supports_response` (field 4 of
        ListEntitiesServicesResponse) since 2026.1 (core f306cde, 2025-12-06, aioesphomeapi 43.0.0; STATUS = 100
        maps to HA's NONE, OPTIONAL/ONLY to the same), and an older HA ignores the field (protobuf, `convert`
        returns None for unknown values), so registering would not break. But with anything but NONE HA waits for
        an ExecuteServiceResponse on every call (30 s, `DEFAULT_EXECUTE_SERVICE_TIMEOUT`) and raises when it says
        `success: false`: existing automations would block or fail where they now go on. And the blueprint's call
        runs in a run of its own (ServiceNotFound), which `automation.trigger` gives no response back from: the
        result has to come through an entity anyway, which every HA version has. The HelloRequest's API version would
        not tell either: aioesphomeapi sent 1.13 both before and with responses, 1.14 only from 2025-12-29.
      - Blueprint: with "Drop In result" on the source, the first wait (did the action reach the Echo) is 2 s instead
        of 4 where another action name is left to try ("calling" or a result arrives within moments), 6 s for the
        last (a slow Wi-Fi must not make a call that started "did not go through"), then up to 6 s for the result,
        which picks the reply: five more per language (do not disturb, microphones off there, here, not in the
        network, did not answer). Without it (released builds), the old waits. `tests/blueprint_dropin.py` 81 checks,
        incl. both kinds as caller and callee and the seconds the waits that run out cost.
      - `tests/ha_real_dropin.py`: the same in a real HA, reproducible (`--setup`: `build/ha-venv` with
        homeassistant 2026.10.1 + the requirements of the integrations it loads, from their manifests; run in
        `unshare -rn` with only `lo`, multicast on it for HA's zeroconf, which fails at start without; http on
        127.0.0.1 through `.storage/http`; onboarding and the ESPHome config flow through the API; four Echos, one
        the released 2026.10.08.213741 built from its tag). 26 checks, about 40 s: calls start in 0.01-0.05 s;
        do not disturb told in 0.03 s ("Hall has do not disturb on"; HA saw the caller's calling then idle), the
        released caller's the same refusal in 4.01 s as before; a released callee's refusal from this build in
        0.04 s; this Echo muted 0.02 s; the action under the second name 2.04 s (was 4.0); a stopped callee "offline"
        in 4.05 s; the only run with an error is the call run under the wrong name.
      Device (biscuit, PC host as the other end on the LAN, `HASSMIC_ARB_ADDR=192.168.103.255`):
      - Playback stream: `Voip` exists in the mixer (`PLAYBACK_MODE_VOIP`) and switches libasp to "VoIP mode 1" (call
        tuning, NDVC, normalisation off; logcat). Same speech, volume 50, micRaw -48: residual in micAsr -60..-66 dBFS
        on Voip against -45..-58 on TTS (floor -72). Voip follows MainVolume (+9 dB from 30 to 60). micHfp is the bare
        mic (floor -46), not a call Tx stream (wrong: it is the call path, 2026-11-17, "Calls with Amazon's call
        microphone").
      - Connect 4 ms after the invite (auto). Jitter: micAsr comes in 50 ms blocks, frames leave in bursts of 2-3; a
        3-frame prebuffer started level with the bursts and stayed a frame ahead: 639 of 802 frames came after their
        turn. Now 4 frames from the oldest and an underrun conceals without moving on: 0 of 805 missing, 9 waits at the
        start, longest gap 63-68 ms.
      - Listening mode on for the whole call froze the canceller before it knew the Voip path: residual -46..-62 in
        micAsr; off for the whole call -63..-69. Now only while this side talks (`core_dropin_listen`, 1.5 s hangover).
      - Echo back to the caller, natural speech (OmniVoice, German, 1.5 s pauses), 20 s: first try (80th percentile duck
        before the gain) sent -47..-55 back; the gain undid the duck (+24 dB at micAsr level), the echo estimate let the
        far end's onsets through, the room went out at -48 in its pauses (gain on the floor), and an echo tail 14 dB
        over the room 0.3-1 s after each sentence opened the gate. Now: gain first, then a gate (open only while this
        side talks, -25 dB else, own sounds -40), echo estimate peak-held 2 dB/s, far level held falling 20 dB/s,
        3 frames of double talk to pass: gate never opened by the echo, -64 dBFS mean back against -26 for speech.
        `HASSMIC_DROPIN_TRACE=<file>` writes the gate's inputs per frame.
      fake_ha_dropin: auto and ask, button / stop / "Auflegen" / HA / page, refusals (DND, off, outside the network, no
      such name), a vanished peer ends the call after 5 s; every state HA gets in order and each call's result
      (declined, cancelled, muted here, busy here, no answer after 4.1 s).
      Echo to Echo (same day, all three on the build): biscuit -> donut from the page, connected 8 ms after the invite,
      10 s, 509 frames played on each side, 0 missing, longest gap 44-48 ms.
      Open (device): a talker at the called Echo (does speech open the gate fast
      enough, is the ARA with listening mode toggled fine), the wake word in VoIP mode, call LED animations' look,
      the blueprint with real Echos (it ran in a real HA against PC Echos, above), and whether 2 s is enough over a
      busy Wi-Fi for "calling" to reach HA (the blueprint then tries the second action name only where it differs:
      never on an Echo with its own name).
- [x] Updates that installed and never ran (issues #251, #258, 2026-11-28; an Echo Dot 2): hassmic 2026.11.18.004106
      (d712099) ran under main.sh of the update 2026.11.26.214508, `== factory copy: the self test that passed was
      another build's than the installed update`, and an online update to the same beta again installed ("OK") and
      came back as 2026.11.18.  Cause: a test binary in `/data/local/hassmic/hassmic` (scripts/deploy.sh; the guided
      setup's network step, whose install step removes it: a setup left after that step, or deploy.sh run on an
      installed Echo), which main.sh runs in place of any installed copy, for good.  Now (main.sh "trial") an update's
      install removes it (ota_watch, `trial_drop`), and every start of either service removes it once the installed
      update is another than the one deploy.sh wrote into `hassmic.over` beside it (no clock: a Dot's is the PC's or
      a default until Home Assistant sets it; a review of 88818d2 found the first version, by change times alone,
      removing a fresh test build pushed before that); without the mark (the Echos left so) its change time against
      the VERSION of the copy that would run (adb push sets the modification time from the PC, never the change time;
      no stat or no VERSION: kept).  The satellite loop moves one that exits 5 times within 20 s each to `hassmic.failed`
      (the factory copy fallback ran it too) and falls back to the copy when an install took it away under it; the factory copy's
      messages name it while it runs; deploy.sh says it on an installed Echo, by adb's output (Fire OS 5's adbd
      answers 0 whatever the status; the first version also ended deploy.sh with 1 on an Echo not installed yet,
      which failed the setup's network step).  An Echo in that state heals at the first update that brings this: the
      old main.sh installs it, the new one's starts drop the binary.  `make unit-trial` (a stand-in stat); the block
      and deploy.sh's adb line on the Dot 2's own mksh, toybox and adbd.

- [~] Servers that stop listening (issue #241, 2026-11-26; an Echo Dot 2 on 2026.11.18): the satellite went
      unavailable ~7 times a day at the same wall-clock times (05:15, 14:21, 14:30 local: something on the network or
      Fire OS's side, not uptime), Home Assistant's reconnect refused (`[Errno 111]`) in the same millisecond, and
      sometimes for hours, while hassmic ran on: settings page answering, mDNS announced again, the wake word heard
      ("no Home Assistant link, nothing started").  Each time `client disconnected (0 left)`, then within ~15 ms
      `micAsr delivers nothing (status 112)` and a reopen.  Found in the code: every accept loop (ESPHome in main.c,
      web.c, sendspin.c, ota.c) ended at the first accept() error without a word; Linux hands a queued connection's
      own failure out through accept() (ECONNABORTED, EHOSTUNREACH, ...: accept(2) says to retry), and a listener shut
      down or destroyed answers EINVAL.  ESPHome's loop then ran main()'s end, whose `cap_close()` closes the capture
      while the capture thread still reads it (whether that is the reopen seen right after the link: not shown).  Now `netio.h` `net_accept_kept`: such errors are said (once in 10 s) and the loop goes
      on; EINVAL, EBADF, ENOTSOCK open a new listener on the port, also where the first listen at start failed (web,
      Sendspin, push port; ESPHome still ends then, root restarts it) (`make unit-netio`).
      Not shown: that this is #241.  main()'s end returns, and root's loop restarts hassmic 3 s later
      (`hassmic exited rc=1, restart in 3 s`, main.sh; no `== satellite start`, which only the service's start says).
      Hours of refusal by this path need main()'s end to hang as well (`cap_close()`'s `MixerClose` against the capture
      thread's own reopen of the same handle is the candidate) and the listener to have stopped listening (a refusal,
      not a timeout: a listener nobody accepts from fills its queue and drops SYNs).  Asked of the reporter: `hassmic
      exited` in boot.log, `/proc/net/tcp` for a LISTEN on :65C5 and the main thread's wchan in the dead state.  Not
      changed: `micAsr rate=4294967295` after a reopen is no sign of a dead stream (it shows on working starts, donut
      and cannoli above).  What closes the link at those times is not known.
- [~] A new IP address (2026-10-11, GitHub issue #17: new addresses from the router, Home Assistant lost the Echos
      until a power cycle, "sometimes it takes 2"). Home Assistant's ESPHome config flow moves an entry to the address
      in an mDNS announcement only while the entry is not connected (`config_flow.py`
      `_async_validate_mac_abort_configured`: "transient mDNS announcements (e.g., during WiFi mesh roaming)" must not
      move a working one), and aioesphomeapi drops a silent link only after 90 s (ping every 20 s,
      `KEEP_ALIVE_TIMEOUT_RATIO` 4.5). avahi announces a new address at once (netlink), inside those 90 s: ignored, and
      no record changes again, so Home Assistant dials the old address for ever. A power cycle announces again at
      boot, often still inside the 90 s: the second power cycle. On the Echo the old link stayed too: Linux keeps a TCP
      socket whose address is gone, nothing leaves it, keepalive probes only while nothing is unacknowledged
      (else ~15 min of retransmissions, `tcp_retries2`), and that link held the voice assistant (first subscriber
      wins), so Home Assistant back over the new address would have had no pipelines.
      Now `netaddr.c` (polls getifaddrs every 2 s): links whose local address is gone are shut down once there is
      another; on a new address and while the Echo is set up but has no client (100 s, then doubling to 30 min) it
      writes `state/mdns`, on which root's netwatch restarts avahi (`avahi_start`: goodbye, gone, 2 s, fresh probe and
      announcements: Home Assistant's zeroconf sees the service removed and added, its flow probes the new address
      and updates the entry). API links also get `TCP_USER_TIMEOUT` 60 s. Restart: page (System, signed
      `POST /api/reboot` with body "reboot") and an ESPHome restart button -> `state/reboot` -> root's ota_watch
      `setprop sys.powerctl reboot` (request removed first; the firewall start drops a stale one).
      fake_ha_esphome: a new address closes the link holding the voice assistant, `state/mdns` at once and again
      after the (test) wait, the voice assistant free for the next link, no announcements while connected. fake_web:
      reboot signed only, body checked, HA button. Open (device): avahi's goodbye and re-announcement as seen from
      Home Assistant on a real address change; `sys.powerctl` from the su domain on each model.
- [~] A link up that carries nothing back (2026-12-18, GitHub issue #367; two Dot 3s on one eero mesh node,
      2026-12-12 19:21Z, both within a minute): unreachable for 21 h, no ARP or ping answer from any host, while
      `wpa_state=COMPLETED`, the address kept, the node listing both at -57 dBm and broadcasts still arriving (other
      Echos' arbitration rounds in boot.log; hassmic's mDNS re-announcements every 30 min reached nobody). A reboot
      ended it at once. netwatch acted only without an address. The reporter's patch (scripts/device/hasslink.sh,
      run on 9 Dot 3s since 2026-12-13 over 2026.11.25.231912) taken into main.sh's `hass_link` (block `hasslink`)
      with changes: by `/proc/uptime`, not looks (a look is 10 s plus roaming scans, am); a look without the guards
      (no address, not associated, the rejoin's own gap) keeps the backoff and puts the next check 5 min after the
      link is back (the patch reset it there, so a rejoin that did not help came every 5 min); the rejoin only when
      nothing answers (gateway, Home Assistant's last address, then up to three other TCP links' hosts, from review:
      Music Assistant streaming while Home Assistant is away; any answering proves the Echo's link, which a new
      association cannot mend; an ESTABLISHED socket alone proves nothing, ~15 min of retransmissions); private addresses only (root's egress, lockdown.sh); 10, 20, 40, then 60 min.
      `wpa disconnect`, 2 s, `reconnect`: a fresh authentication and association, dhcpcd -K keeps the address;
      a mark (`wifi-rejoin`) from before the disconnect until a reconnect answered OK, sent again at every later look
      (a netwatch ended in the 2 s left wpa_supplicant's `disconnected` flag set: offline with the address kept, which
      no other look sees; RECONNECT is a no-op without that flag). hassmic's port from ARGS' `-p` besides the defaults.
      Models with `WIFI_SERVICE` only. `make unit-hasslink` (bash for mksh; the helpers checked under donut's mksh
      in qemu). Not issue #251 (an Echo 2 with pings answered seconds late, closed). Since 2026-12-27 (#460) a host that
      does not answer ping is asked by ARP (`otatool arp`: three times, a second each; only a reply sent to this Echo
      alone counts, as broadcasts still arrived on the stuck link): behind a router that ignores ping, with Home
      Assistant off, the Echo joined the Wi-Fi again up to once an hour. Checked between two network namespaces. Open
      (device): the stuck state itself on our side, a rejoin seen ending it in this build, and `otatool arp` on an
      Echo, behind such a router.
- [~] A lost link whose address stayed (2027-01-01, a user's Dot 5 on 2026.12.27.014509, a network with several access
      points, 2.4 and 5 GHz under one name): off the network for 23.5 h, until it was unplugged.
      boot.log: `improv: no network for a while` after 10 min (net_online: no carrier), mDNS announced again every 30 min,
      not one netwatch line. Both tries to join over Improv in that time ended `not on ... after 30 s (notfound)`, then
      `not back on the previous network either`, and wifi.sh said `from  (<its old address>)`: no SSID, the address still
      there (`dhcpcd -K`). The access point tried logged no frame of it; a PC joined there with the same name and
      password at the same time. After the restart it joined at once, and the same switch took 6 s. So netwatch took the
      address for a link: `miss` stayed 0, wifisvc was never started; psk_only had nothing to cut back, roam_look and
      hass_link leave a link that is not `COMPLETED` alone. Now `link_lost` (block `linklost`): with an address,
      six looks in a row without `wpa_state=COMPLETED` start wifisvc as no address does, and say the state; wifisvc is
      stopped only once the link is up, no longer on the address alone. Where wpa_supplicant does not answer, the
      interface's carrier tells. Not under wifi.sh's lock, `WIFI_SERVICE` models only. `make unit-linklost` (netwatch
      itself, look by look; bash for mksh). On the same Dot 5 (2027-01-01, this main.sh's change on 2026.12.27.014509,
      bound over the installed file; times from the access point's log and boot.log):

      | Version | Link taken away by | State | wifisvc started | Back on the access point |
      |---|---|---|---|---|
      | before | `wpa_cli disconnect` | DISCONNECTED | no, nothing logged | not in 150 s, then by hand |
      | this | `wpa_cli disconnect` | DISCONNECTED | after 55 s | 5 s later |
      | this | `ifconfig wlan0 down` | INTERFACE_DISABLED | by the sixth look | 6 s later |

      wifisvc was stopped 16 s after its start both times, the link being up, and nothing fired in the 25 min after.

      A second run on it the same day, with the carrier asked as well:

      | Done to it | What acted | Result |
      |---|---|---|
      | `wpa_cli` silent (a stub bound over it), wifisvc started, the link there | carrier 1 | wifisvc stopped 18 s after its start, still no answer |
      | `wpa_cli disconnect` | psk_only, 32 s later (wifisvc had just rewritten the entry) | back 36 s after it, before link_lost's turn |
      | `ifconfig wlan0 down` | link_lost at the sixth look (INTERFACE_DISABLED) | back 6 s after wifisvc's start, wifisvc stopped 16 s after it |

      Nothing fired in the 13 min after. Not tried on a device: no answer and no carrier together (the unit test only). Open
      (device): why wpa_supplicant or the driver found no network any more in the report (the state was not logged), and
      whether wifisvc's start ends that one too; if not, the next step would be a restart of wpa_supplicant or of the
      Echo.
- [~] IPv6 address stored as host after a reboot (2026-12-18, GitHub issue #386; Dot 5 x2, Dot 3, Show 8 2nd gen on a
      network with a SLAAC ULA): every model's stock `avahi-daemon.conf` (avahi 0.6.31, all eleven alike) has
      `use-ipv6=yes`; captures of the reporter's: avahi announced `_esphomelib` with the ULA as the only routable
      address 8 s before the Dot 3's first DHCP request, 16 s before the Dot 5's first IPv4 mDNS (a fixed IPv4 set on
      the Echo did not help); the Show 8's entry flipped on the FIN of its old IPv4 link. HA's zeroconf takes the first
      address that is neither link-local nor unspecified, and ESPHome's flow writes it into an entry that is not
      connected (as for issue #17). Nothing of ours listens on IPv6 (26053 on 0.0.0.0, ip6tables drops it), so the
      entry stayed unavailable. Now `main.sh` `avahi_conf`: `use-ipv6=no` (no announcement before IPv4) and
      `publish-aaaa-on-ipv4=no` (the reporter's Show still listed the ULA beside IPv4 without it); both keys checked
      in each model's binary (an unknown key stops avahi) and the made file parsed by the PC's avahi. The reporter's
      hand edit of the two files fixed all four Echos over several reboots. An entry already on IPv6 takes IPv4 at
      the next announcement (`netaddr.c`: avahi restarted 100 s after HA is missing). `make unit-avahi` (every
      unpacked firmware's file, hand edits, a last line without newline). Open (device): a reboot with the build.
- [~] Music Assistant lost after its restart (2026-10-13, GitHub issue #28; Echo 2 on an IoT VLAN, MA 2.10.6 as HAOS
      app): MA found the player at boot, after an HA/MA restart never again (2+ days), while the ESPHome link came back
      in a minute. MA 2.10.6 (`providers/sendspin/provider.py`) calls aiosendspin's `start_server(port=8927,
      host=streams.bind_ip, advertise_addresses=[publish_ip])`, discovery on: it browses `_sendspin._tcp` and dials
      what it finds; a link it loses while running it re-dials itself (backoff 1 s doubling to 300 s), but a restarted
      MA only browses. Its zeroconf takes `interfaces=[host]`, or `InterfaceChoice.Default` for 0.0.0.0, i.e. one
      socket on 0.0.0.0: queries leave by the default route's interface only. The reporter's Echo answers on its VLAN
      (UDP 5353 admitted by `lockdown.sh`), so the queries or the answers do not cross; avahi's unsolicited
      announcement at boot did reach MA. Not verified on that network. Fix: `netaddr.c` peers: besides Home Assistant
      (100 s), "Sendspin server" (30 s, then doubling to 30 min) while a server held the player role in this run or
      `sendspin.lastserver` exists and none is admitted -> `state/mdns` -> avahi restarted. Dialling the last server
      back is not allowed while advertising `_sendspin._tcp` (spec:179). Manual IPs in MA: a bare address becomes
      `ws://<ip>:8928/sendspin`, hence nothing for the reporter; `<ip>:28928` or the full URL works (retried for
      ever): in GUIDE and donut's README. fake_ma_sendspin: no announcement while a server is connected, server
      closed -> `state/mdns` "no Sendspin server for 4 s", again after a longer wait, the restarted server (same
      identity and pairing store) plays again paired, then no announcements (25/25). Open (device): the reporter's VLAN.
- [~] The Echo Show 5's Sendspin ~100 ms early since 0927fdc (2026-12-19, GitHub issue #396; two checkers on
      2026.12.16/18 grouped with a Dot 5 in MA 2.11.1, delays 0, Kiosk Satellite beside): in sync by ear with
      `HASSMIC_OUTPUT_LATENCY_MS=-62` (38 - 100); sync err 0.00 ms, ~0 ppm meanwhile.  AudioTrack's timestamp 255.7 and
      257.4 ms behind the slots (160.2-163.2 at the calibration, 2026-12-03), "taken at once" 0-7 ms (was 135-139);
      their dumpsys: the track on the normal mixer with fast slots free, fCount 4616 = 96 ms at 48 kHz.  0927fdc
      (2026-12-06, #264) set `SL_ANDROID_PERFORMANCE_NONE` on every OpenSL player for athena's 633 ms boost wait,
      taking older releases to ignore the key; every Android model runs 7.1.2 (API 25, which has it) or 9, so the
      other four Android models went to the normal mixer too (seen on checkers only, whose music_latency_ms was
      measured on the fast track; crown, cronos, cupcake unmeasured, 70 standing in).  Now `board.sl_perf_none`: athena alone
      (measured there; its policy's setsched rule only in installs from 2026-12-06, the fast track with it never
      measured; the maintainer: no policy changes by update), audio_android.c and slplay (linked with the board) by
      it.  Not explained: why the normal mixer's timestamp reads 96 ms more (the station on both paths on a Show 5);
      which path a player got is not logged (AudioFlinger may give a normal track where a fast one was asked for).
      Open: the reporter's check on the beta; athena's music_latency_ms (70 standing in) on its own path; crown,
      cronos, cupcake back on the fast track, never measured for a boost wait.
- [~] A crown's AudioTrack timestamp ran away within one stream (2026-12-20, GitHub issue #408; Show 8 1st gen,
      2026.12.08, MA 2.11.1, Sendspin flac, Kiosk Satellite beside): first timestamp -4.6 ms against the guess (256 ms
      behind the slots; that Show's streams 252-261 before, 238-270 after), then the resyncs' "queued"
      (music_ahead_us) 0.99 s within a second, ~2.9 s within seven, 36 s after 6 min, each a resync of -0.6 to -6.1 s:
      the music dropped every few seconds.  The server's queue 18 KB, the slots paced at 120 ms (at most 160): the
      timestamp alone fell behind the frames written.  Early on each resync's error was about the time since the one
      before (ratio 0.93-1.08): a timestamp with fresh times and a position nearly still would read so (a guess).  Its
      10 s mean, 1466 ms, was learnt as `behind_us`: the 19:25 stream (no timestamp in 1 s) ran on slots + 1466, the
      19:32 one started 1.2 s off.  Stop and play (a new AudioTrack) fixed it every time; seen once, the other crown
      never.  `sync err +0.00` in the stats line is the servo's smoothed error, zeroed by every snap
      (`rate_servo_snap`): it never shows a snap.  Only cronos and athena are known to give good timestamps
      (the maintainer, 2026-12-21); checkers', crown's, cupcake's may not be, and every healthy figure here is
      checkers' or crown's: none of cronos or athena is measured.  The reporter's build (2026.12.08) had crown's player
      on the normal mixer (0927fdc, every Android model until 86248f3 left it to athena on 12-19): the runaway was
      seen there; crown is on the fast track now, unmeasured.  Two reviews (2026-12-21, independent reads of code and
      log): a band on d alone flapped at its edge (each flip 200-300 ms), so the check is now the failure the log
      shows (`tsguard.h`, `t_queued_us`): d = consumed - presented stays put while the slots are taken at the rate;
      on a fresh timestamp (its time new) d may not move by more than `TS_STEP_US` (250 ms) against a fresh reading
      0.5-2 s older where the slots were taken for 80 % of that time (a stall really fills only AudioTrack's buffer,
      ~96-137 ms on checkers, then the slots stop), nor be `TS_BAND_US` (500 ms) from the stream's anchor (its first
      reading within -0.1..2 s); a wrong one ends the timestamp for the stream (sticky: the slots plus `tsg_steady`:
      the stream's mean where within 100 ms of its anchor, else the last clean stream's mean where the anchor is that
      plus that stream's wake, else the anchor).  Slots not taken for 300 ms (an underrun, a pause): the readings
      before forgotten, no step judged for 1 s.  Extrapolated readings (no new timestamp) are not judged.  A third
      review (2026-12-21) found: a refusal after the 10 s window left its drifted mean as the next stream's guess
      (now put back, `TSG_UNLEARNT`); the test's runaway began at the first resync, not at the first reading (from
      it: wrong at 0.50 s, 440 ms off at worst, so a skip and up to half a second of silence, not "one short skip");
      a refusal before the window timed by the anchor with checkers' wake in it (105 ms; now the last clean mean
      where the anchor is that plus its wake); a Bluetooth route mid-stream refused (now `tsg_rebase` on a change of
      `getOutput`/`getRoutedDeviceId`, looked at on every reading after getTimestamp: judged anew, not learnt);
      cronos and athena guarded on figures not theirs: `board.music_ts_trusted` (checkers: its latency measured with
      the timestamp; cronos, athena: known good) judges and logs only (`watch`), the timing and the learnt guess as
      before the guard, held to that by the test's own copy of the old learning.  `make unit-tsguard`, 29
      scenarios: good streams (crown, checkers' wake, a made-up athena with 96 ms pieces and a +150 ms ramp), run dry
      (paced, in pieces, with no new timestamp), a 4 s pause with the wake after it, a route holding 200 ms more:
      never refused; the issue's runaway from its first reading (above) and as a held timestamp then +610 ms (wrong
      at once, 16 ms off); +600 and -400 ms jumps, a 260 ms one; creeps of 50 ms/s (out at 500 ms) and 25 ms/s past
      the window (the mean taken back, the anchor's figure after); a jump at 3 s after checkers' wake (5 ms off with
      a clean stream before, 105 without); a 400 ms Bluetooth route seen (believed) and not seen (refused); first
      readings 2.5 s behind, none believable; watching: the same timing and mean as before in each.  The resync line
      gives `slots` beside `queued`.  Limits: a wrong step under 250 ms or a creep under 500 ms goes into the timing;
      a wrong first reading under 2 s is the anchor (held to the last guess it is not: a Bluetooth speaker between
      streams is a real change); a route change that `getOutput`/`getRoutedDeviceId` do not show and that holds over
      250 ms more ends the timestamp; the slots fallback may resync in small pairs (the reporter's ~98 of 20-90 ms in
      the stream timed by the slots at 19:25, on the normal mixer: a guess, their lines asked for); whole-chunk drops
      and underruns snap without counting as resyncs; on the trusted three nothing is caught.  Not known: why the
      timestamp ran away (no dumpsys).  For the next time: audio_android.c keeps a reading every 80 ms
      (getTimestamp's status and frames, the slots' counts, AudioTrack's getPosition and underruns, output, routed
      device: dlsym, all five models export them) and puts the last 5 s and the next 3 s into the log at a refusal or
      a doubt (watching too), then logcat's audio path by tag (AudioTrack, AudioFlinger, the policy's, MediaTek's
      AudioALSA* playback; private: kept from plugins, the policy's lines as words since they may name a Bluetooth
      speaker); readings and logcat once per 10 min each.  Android 7's AudioTrack says "retrograde timestamp
      position corrected" where it holds a position that went back, "dead IAudioTrack" where it makes the track anew.
      Never run on an Echo: that logcat reads as user system is a guess.  Open:
      the reporter on the beta (the fast track now); `log_music` lines from cronos and athena (cold, warm, after a
      pause, on a Bluetooth speaker) to put their figures in place of checkers'; a device run on crown.
- [~] Music Assistant's reconnect turned away after an idle drop (2026-12-18, GitHub issue #382; Echo Input, MA as HA
      app, Spotify Connect through it): after ~15 min idle MA logged `WebSocket closed, close_code=1006` and never
      dialled again; only an MA restart brought the player back; the ESPHome link stayed up throughout.  1006 on MA's
      side: no close frame (its aiohttp heartbeat gave up, or the link was cut) and no FIN reached the Echo, which
      notices only by its 75 s receive timeout.  MA redials 1 s later (no goodbye, idle: `should_retry_server_initiated
      _connection` true in 9.1.1, 10.2.1, 14.0.0), while the Echo still held the old session from the same server, the
      one that last played here.  `arbitrate()`: two idle sessions, the incoming one takes over only if it is the last
      player's server and the current one is not, so the redial was turned away with goodbye `concurrent_attempt`,
      which 10.2.1 and 14.0.0 take as "do not dial again" (`_AUTO_RECONNECT_GOODBYE_REASONS` restart/shutdown only;
      `_ended_without_redial` true for a client whose hello came, so `_block_mdns_redial`: mDNS updates do not dial it
      either; 9.1.1 still retried it).  Reproduced on the PC with real aiosendspin 10.2.1 and a relay that cuts the
      server's side silently: "second server turned away", "Not reconnecting ... (goodbye reason:
      concurrent_attempt)", nothing in 110 s.  Now a session from the same `server_id` (its static key, proven by the
      KK handshake) asks the admitted one (`answers()`: its time thread sends client/time at once, `probe`): nothing
      read on it within 1.5 s, the new one takes over at any rank and the old is shut down without a goodbye
      (`another_server` would block mDNS redials of the same URL); an answer, the old rules.  Not taken over
      unasked: two processes with one key (MA's data restored on a second host) then pushed each other off every 10 to
      30 s (a configured URL redials after `concurrent_attempt` too; a 10 s guard did not hold it, the test found that).
      Within one server aiosendspin closes the older connection itself when the new one's hello arrives
      (`client.py` `attach_connection`, `retry_connection=False`), before its server/activate, so that one never
      answers.  fake_ma_sendspin `stale_link` (all three versions): the redial taken, the old session asked and closed,
      plays again; it fails on the build before; `same_key`: two servers with one key, the first keeps the player, the
      second turned away each time, never a takeover in 20 s.  Why the link dies after ~15 min idle on the reporter's network is not known (Wi-Fi power save and
      Doze ruled out by the reporter).  Open (device): the reporter's Echo with the build.
- [~] Media from a Home Assistant on HTTPS (2026-10-13, GitHub issues #29, #30; HA with a Let's Encrypt
      certificate in `http: ssl_certificate`, external URL `https://<name>:8124` forwarded to 8123, no plain HTTP).
      HA 2026.10 `helpers/network.py` `get_url()`: with `api.use_ssl` it defaults to `prefer_external=True` and
      `allow_ip=False`, so TTS (`assist_satellite` -> `async_process_play_media_url` -> `get_url(hass)`),
      announcements and play_media all carry the external URL, never `http://<ip>:8123` (that fallback needs
      `use_ssl` off), and an internal URL by IP is never used (#29: HA's rule for every device, not ours; ESPHome's own
      satellites get the same URL). We refused every `https://` (`http_get`). Now `https.c`: `https://` through the
      firmware's libcurl 7.50.1 (BoringSSL, thread-safe; CA dir `/system/etc/security/cacerts` built in, 136 roots on
      donut), a detached thread writing the body into a socketpair whose other end the decoders read as before;
      `https_open` returns at the end of the first 2xx response's headers (failures before a socket, as plain), the
      media cancel's `shutdown()` makes the next `send` fail and the write callback stop curl; redirects followed (5),
      connect 10 s, < 1 B/s for 15 s ends it (plain: 15 s receive timeout), `.local` via `mdns_resolve4` +
      `CURLOPT_RESOLVE`. Setting `https_verify` (System, exported, default on): `SSL_VERIFYPEER`/`VERIFYHOST`; off
      takes self-signed. fake_ha_esphome (`HASSMIC_CA_FILE` = a test CA): WAV, MP3 and a redirect over HTTPS with a
      CA-signed certificate, self-signed refused, taken with the setting off (persisted), unreachable reports failure.
      Device (biscuit, 2026-10-13, announcements over its ESPHome API): raw.githubusercontent.com MP3 with checks on
      played; a self-signed server refused (curl 60), played with `https_verify=off`.  Open: a real HA over HTTPS.
      (Since issue #236, below: no longer libcurl, the same behaviour on http.c and tls.c.)
      Long addresses (issue #375, 2026-12-20; a client of the reporter's own on aioesphomeapi, play_media with signed
      and YouTube stream URLs of 1100-1600 bytes): `pbf_str` cut field 7 at 1023 bytes into `url[1024]`, and the cut
      URL was fetched (400 or another resource; `https_open`'s own length check never saw a long one).  Every media
      address now `HTTP_URL_MAX` 8192 with its NUL (http.h: aiohttp refuses a request line over 8190, nginx's 8 kB):
      MediaPlayerCommand 7, announce 1 and 3, an event's `url` (`tts_url`), `media_job`, https.c, http.c's `URL_MAX`
      (was 2048; redirects too).  Read by `pbf_str_whole` (pb.h: whole, no NUL inside, or refused): a refused
      play_media sends the idle state, a refused announcement ANNOUNCE_FINISHED success 0, a refused chime is left out
      (the message plays), a refused reply URL leaves none (RUN_END finishes the run); `url_refused` logs the length
      only.  Found on the way: `http_get_host`'s `req[1400]` was written with snprintf's would-be length (past the
      buffer once a path could pass ~1300 bytes: now sized to the request); its header lines cut at 1023 left their
      rest as a line of its own (a "\r" there ended the head inside it: now read to the line's end), a read that
      failed in the head passed for its end; a host or port too long was cut (another server), a space or control
      character in the path went into the request line, a URL with a query and no path asked for a port "<n>?q" (all
      refused or mended as http.c's `url_parse`); http.c's `location_cut = cut || snprintf(...)` left `location`
      empty when the header line was cut, and the 3xx was the final answer (rc 0, no body: a Location over 8 kB).
      Tests: `fake_ha_esphome.py` (1500/3000/8191 bytes over both, 9000 and 8192 refused, a chime, a NUL, a space, a
      1023-byte header line, a reply), `make unit-pb`, `unit-http` (a 3000-byte redirect followed, 9000 refused).
      Every address's failure (issue #378, 2026-12-20; Dot 3, HA serving HTTPS itself with a MyFRITZ external URL on
      :8443, the log `connect: No route to host` alone): http.c `conn_open` and net.c `net_connect` tried each address
      and said only the last one's error; now each, by `net_addr_kind` ("IPv4|IPv6, local|public": loopback, RFC 1918,
      link-local, fc00::/7 local, 100.64/10 public; IPv4-mapped by its IPv4), never the address (a home's public one in
      logs pasted into issues).  `net_connect`'s hint "(not a local address? see lockdown.sh)" dropped: hassmic's own
      sockets (`net_socket`, NET_GID) reach any address, and the egress lock's DROP would read EPERM.  HA 2026.12's
      `get_url()` hands out the external URL with `use_ssl` whatever `internal_url` says (prefer_external, allow_ip
      off): the wiki says what that needs (the port the router forwards, NAT loopback, the ways around).  `unit-http`:
      the kinds of 15 addresses, one refused, localhost's two.  Not done: reaching HA's own address when its external
      one fails (the port behind the router's is unknown).
      The next address after a quarter second (2026-12-26, PR #459): both loops gave each address its whole time to
      connect (4 to 30 s), so IPv6 announced by the router and leading nowhere held every connection up, once per
      IPv6 address.  net.c `net_first` for both now (RFC 8305): the next address 250 ms after the last one began, at
      once after a failure, IPv6 and IPv4 in turn, 6 under way at most, the first to connect wins.  `unit-http`
      (listeners on the loopback with a full queue): one dead address before a live one 0.27 s, two 0.52 s, four dead
      IPv6 ones before an IPv4 one 0.27 s.  Not tried on an Echo.
- [~] TLS 1.3 (issue #236, 2026-11-26; HA's SSL profile "Modern v6", TLS 1.3 alone: "SSL connect error" for every
      reply's audio, "Intermediate v6" worked).  Every firmware's libcurl runs on its Android's BoringSSL: libssl.so of
      donut, biscuit, radar, cannoli, checkers, cronos, crown, cupcake (Android 7, libcurl 7.50.1) has no TLS 1.3 code
      at all, athena's (Android 9, libcurl 7.58) only the drafts (`SSL_set_tls13_variant`, `SSL_is_draft_downgrade`).
      Every TLS user of hassmic's was exposed the same way where the server is the owner's: media (HA), online updates
      from an update server of the owner's and the plugin index's site (Sources, #175); GitHub, github.io and Amazon
      still offer 1.2.  Now hassmic's own: mbedTLS 3.6.8 LTS (`src/third_party/mbedtls`, `tools/mbedtls-vendor.sh`:
      55 library files and 131 headers of the release, unchanged; `hassmic_config.h`: a TLS 1.2/1.3 client, ECDHE,
      AES-GCM and ChaCha20-Poly1305, RSA (PKCS#1 v1.5 and PSS) and ECDSA, X25519/P-256/P-384/P-521, the kernel's
      randomness for TLS and PSA alike), `tls.c` (non-blocking under a lock per connection: ws.c's reader and writers
      share one; an address's certificate checked against its IP entries after the handshake, no SNI for it, RFC
      6066), `http.c` (one HTTP/1.1 client: GET/POST, the caller's headers, redirects HTTPS-only where asked and none of
      the caller's headers to another origin (7.50.1 sent Amazon's token along), Content-Length, chunks or the end,
      connect/total times and the low speed limit as a moving window, a stop within 250 ms, `.local` by our mDNS,
      `net_socket` or a plain socket), and https.c, update.c (with plugin_fetch.c), davs.c and mass.c on them;
      `fwcurl.c` gone, no libcurl loaded.  Music Assistant over `wss://`/`https://` while at it (a proxy in front of it;
      port 443 unless named; certificate as `https_verify`; the token pinned to the address, http:// and https:// two).
      Missed at first: without `MBEDTLS_X509_RSASSA_PSS_SUPPORT` the ClientHello offers no `rsa_pss_rsae_*`, which
      TLS 1.3 needs for RSA certificates: GitHub's release-assets CDN (RSA) answered with an unreadable record.
      CAs: the firmware's folder, as before (donut and athena: 136 and 135 roots, ISRG X1, USERTrust, DigiCert G2,
      Amazon's; parsed once at the first check, ~420 kB kept); a chain to a newer root fails as it did with
      BoringSSL (1.1.1.1's SSL.com ECC root).  Cost: hassmic for donut +336 kB stripped (2.52 -> 2.85 MB).
      Tests: `make unit-http` (58 cases under ASan/UBSan: TLS 1.3 and 1.2 alone with ECDSA and RSA, certificates for
      a name, an address, another name, run out, self-signed, bodies, redirects, headers to another origin, POST,
      the times, stops, refused addresses); fake_ha_esphome (HTTPS_PORT TLS 1.3 alone, a TLS 1.2-only server
      beside it); fake_ma_api (wss:// with TLS 1.3 alone: session, login and images over TLS, a self-signed proxy
      refused, back to ws://).  Against the real servers from the PC with the donut's and athena's CA folders:
      api.github.com, the release-assets CDN, gamer92000.github.io, api.amazon.com, letsencrypt.org; the ARM build
      under qemu-arm (TLS 1.3 and 1.2 against the PC's servers, ECDSA and RSA-PSS chains of GitHub's).
      A review (two rounds) found: a write cut by its timeout sent again from the start; the reader flushing a
      writer's pending record, which the writer then sent twice (and, after a failed write, credited to the next,
      shorter one: a heap read sent to the server); time in the reader's callback counted as the server's silence; a
      long Location followed cut; an address's certificate without serverAuth taken; a 307 taking Amazon's body to
      another server.  All fixed (tls.c `wpend`/`wptr`, ws.c ends a connection after a frame not sent whole), each with
      a case in `unit-http` (client-only certificates, a 3000-byte Location, a cross-origin 307, a reader that waits
      3 s, 3 MB POSTed to a server that reads late).
      Open: on an Echo, Amazon's login and download (davs.c) with the new client, an online update, a real HA on
      "Modern".
- [~] Local CA for Home Assistant media (#490). `media_ca.c` keeps one host, port and public CA in `state/media_ca`,
      outside settings exports. Any approved browser previews the fingerprint and saves or removes it (it can
      switch the check off altogether too). An import refuses a CA that is expired,
      too weak or has Name Constraints. `https.c` borrows one snapshot per transfer; `http.c` drops the CA on a
      change of origin and refuses a downgrade. No change to system trust or to mbedTLS's handling of critical extensions.
      PC: `unit-http` with separate local and system roots and two TLS versions, `fake_web.py` for the signed API,
      `fake_ha_esphome.py` for announcements.
      Open: run the import and playback on an Echo. The fixed local build in #490 predates the settings page change.
      Open: CAs with Name Constraints (the one in #490) are refused until mbedTLS enforces them:
      https://github.com/Mbed-TLS/mbedtls/pull/11027, not merged and not for 3.6 (2026-12-29). Then drop the refusal
      in `tls.c` (`ca_ext`, `tls_ca_parse`) and its words in the wiki.
- [x] Frozen at the first wake word after 18.6 h (2026-10-13, GitHub issue #31; Echo Dot 3 on 2026.10.12.210015, up
      ~24 h): wake word, wake sound, listening ring, then nothing; buttons dead (action logged, not acted on), no
      pipeline timeout, power cycle needed. HA ran a whole pipeline meanwhile. The log's last hassmic lines: `whisper:
      request from capture sample -904421120`, `mic gain: ...`. `cap_bytes` was an `atomic_long`: 32 bits on armv7,
      32 000 B/s, negative after 2^31 B = 67 108 s. `cap_clock()` casts it to `uint64_t`: ~9.2e18. e51cda3 (wake sound
      removal) had made it the stream's clock in the capture loop (`at`, was `ring_n`), so the wake word's
      `stream_ring(replay_from ~1.24e9, at)` replayed the 4 s ring for ever under `core_lock` (it clamped `from`, never
      `to`): HA's STT heard the replay ("I like stuff"). Fix: `atomic_llong`, `stream_ring` clamps `to` to `ring_n`.
      Not reproducible on the PC (64-bit `long`); fake_ha_esphome, fake_ha_wakesound, fake_ha_arbitration pass.
- [x] Arbitration counter back at 0 after a hard crash (2026-10-16, GitHub issue #36, PR #37; three Dot 2 on
      2026.10.13.214128): `state/arbitration` gone at 2 of the kitchen's 8 cold boots (`rename` without `fsync`), so
      its counter started at 0 and it took K again through its tag. The others keep a member's last counter until
      they restart (`fresh()`: only `seen` ages), so they dropped all of it as replays; it still counted them and
      yielded to their "answers": the living room answered for 25 h. Fix: `save()` fsyncs the file before the rename
      and the directory after; no `ctr` line in the file = a new `arb_key`, so a new id the others hold no counter
      of (K was lost with the file: the owner's word is needed again anyway, through the new key's tag or pairing).
      The old id ages out after PEER_TTL_MS; its `tag.hassmic_<old pub>` stays in HA. Forgetting a member's counter
      after PEER_TTL_MS instead would let anyone replay an Echo's packets (a Drop In invite) once it was off for
      5 min. PR #37's first version (a counter floored by the clock) left up to an hour of drops. fake_ha_arbitration:
      state file removed on a killed Echo, a new id, back in the network, its better claim counted (fails without
      the fix); fake_ha_dropin, fake_web, fake_web_artifacts pass.
- [x] Every other state file had #36's `rename` without `fsync` (2026-10-17, GitHub issue #46): `state/config`,
      `web_clients`, `web_key` (written in place, no temp file: a reset left it empty, every browser lost), the ESPHome
      key (adopted again), `davs` (0600 only after the write), BLE bonds, A2DP keys and speaker, Sendspin (no error
      checked at all), microWakeWord manifests and models (the folder swap: a model from another Echo came through
      artifacts.c's stage unsynced), `write_state()`, the avahi service file, `clock`/`timezone` and root's requests
      (ota, wifi, adbwifi, artifacts). Now all through `statefile.c`: a temp name per write (`PATH.tmp<0..99>`: one
      shared name let a second writer unlink the first's temp file, which then renamed the second's still empty one
      into place and reported success; `adbwifi_ask` has three unserialized callers), opened fresh (`O_EXCL|O_NOFOLLOW`,
      a stale one removed first), `fflush` + `fsync`, `rename`, `fsync` of the folder; `arb.c` and `arb_key` use it
      too. `tests/unit/statefile_test.c` (in `make unit`): order fsync/rename/folder fsync (`--wrap`), modes, abort,
      stale temp files, links as temp files, a failed rename, two threads writing one file (fails with one name).
      Open: `noauto_da_alloc` on `/data` not checked on any model yet (`adb shell grep /data /proc/mounts`; the fix
      holds either way); the fsync's time on the Echos not measured: `settings_save` pays it under `core_lock`, once
      per setting changed from HA or the page.
- [x] Root wrote through names in the daemon's folders (2026-11-12, GitHub issue #130, reported with Codex/ChatGPT's
      review of f8b875c): `main.sh` ota_watch `state/ota/result.tmp` (echo, then `chown $DAEMON_USER`: both follow a
      link; any request answers, a junk one too), `artifact-install.sh` `state/artifacts/result.tmp` the same, its
      `request` read by root and each word echoed back in "FAILED <id>: not an artifact" (a link to a root file showed
      it to the daemon), `migrate`'s `echo > state/wake_word`, and `/data/misc/avahi/services/hassmic.service`
      (folder the daemon's, written and chowned by root at every satellite start). With a link to `hassmic.conf`
      (main.sh chowns it back to root but sources what is in it) or `ota/current/main.sh` (boot.sh does not verify
      again) that was root for code running as the daemon; SELinux no wall (`su`, permissive). Now:
      - results made and chowned in root's `ota/` / DATA, renamed into state (a rename replaces a link);
      - every request root acts on is taken first (`main.sh` `take`: renamed into `/data/local/hassmic/taken.<name>`,
        then a plain file, not a link, link count 1: no model's init.rc sets `protected_hardlinks`, so a hard link to
        a file of root's on /data is possible): clock, timezone, mdns, reset (renamed back while hassmic will not
        stop), reboot, restart, leds-request; `wifi.sh take` the same into `wifi/request`, `lockdown.sh adb_gate` into
        `adb-request.taken` (the request now goes a few ms before the answer: hassmic looks every 2 s);
      - `state/ota` and `state/artifacts` themselves: `cd -P` into them, `pwd -P` must be the folder itself (state/'s
        parent is root's, so state/ cannot be swapped), names relative from then on; a link there removed (`rm -f`
        never follows one); the bundle and its signature renamed into `ota/in/` before `otatool` reads them (a FIFO
        held ota_watch, and with it reset and reboot);
      - the artifact request read through `READ_AS`; the service file and `wake_word` written through `runas` as the
        daemon (the service file keeps the label avahi reads);
      - `state/config` (and the old `state/settings`) read in place only when a plain file, else `/dev/null` (`cfg`;
        a swap to a FIFO in between can still hold a loop: denial of service only, values are on/off and numbers).
      Tests: fake_web_artifacts (request a link / a hard link to a root file, result.tmp and result links, the folder
      a link to a root folder), fake_ha_esphome_timers (adb refused on the keyed link, closing taken); `take` and the
      folder check tried under bash. ota_watch, adb_gate, wifi.sh take and the avahi file not run on a device yet
      (mksh, toybox `ls -ld`). Also: the ESPHome `KEY_ADB_WIFI` command, unlisted since debug access went to the
      page, still opened adb on the key alone; now close-only.
      adb itself: loopback is open (`-i lo`/`-o lo` ACCEPT) and adbd has no key check, so a daemon taken over could ask
      for adb (it is the one that does, for the page and the push port), connect to 127.0.0.1:5555 or its own address
      and be root. `lockdown.sh` `rules`: first in `hassmic_out`, `-p tcp --dport 5555 -m owner ! --uid-owner 0
      -j DROP` (iptables and ip6tables; every user but root, not only hassmic's: another user's service it can make
      connect counts too; the owner match on the user, not NET_GID, which hassmic sets itself); kiosk_test checks it.
      Dot 2 with adb open: puffin and shell refused, root in. Left: a daemon taken over can still
      open adb for someone else on the LAN; and not checked on a device: whether the daemon (uid puffin/system, domain
      `su`, permissive after the unlock) can `setprop service.adb.tcp.port`/`ctl.*` itself (property_service's checks
      are SELinux only from Android 7 on): then it would not need root's gate at all, and `ctl.start` would start any
      root service. The DROP holds for adb either way.
      Checked on a Dot 2 (biscuit, Fire OS 7.1.2, 2026-11-12): it could. As uid 5100 in `su`, `setprop
      service.adb.tcp.port` went through (init: `avc: denied { set } ... uid=5100 ... permissive=1`). So hassmic got a
      domain of its own: `scripts/system/sepolicy-hassmic.rules` (`type hassmic domain`, `allow hassmic * * *`, then
      `deny` of `property_service`, `process { transition dyntransition setcurrent setexec ptrace }`, SELinux's own
      switches) and `sepolicy-mirror.sh` (from the policy patched so far: su's attributes, every `allow X su` as
      `allow X hassmic`, su's exec transitions where the target is enforcing: amzn_dha on the Dots, crash_dump and
      netutils_wrapper on athena; magiskpolicy reads no "-" in a name, so neo-service-coordinator's read of /proc is
      left out), applied after the model's rules by install-system.sh and install-boot.sh. `runas -Z` enters it by
      writing its own context just before the exec: an exec into it from /data (updates) is refused, /data is nosuid
      and su does not bound hassmic (`op=security_bounded_transition seresult=denied`). A policy without the domain
      leaves hassmic in su ("runas: no SELinux domain", seen after a reboot). On the Dot 2: setprop (any, ctl.*,
      hassmic.adb.until), setcurrent, setexec and ptrace of a puffin process in su refused (`permissive=0`); hassmic
      runs in it from boot after install-system.sh, self test, HA, Sendspin, no denials; adb opened by root: hassmic
      refused on 127.0.0.1 and its own address, root and the PC in; a second push through the new ota_watch (cd -P,
      ota/in) and state/ota swapped for a link (refused, link removed, the root folder untouched). Offline (magiskpolicy
      under qemu) the rules load on biscuit, radar, donut, cupcake, checkers and athena's policies; crown and cronos
      have no firmware here. Not tried on a device but the Dot 2: the Shows (binder callbacks into hassmic come
      through the mirrored `allow domain su binder`), and a voice request, the light ring and Amazon downloads (DHA:
      amzn_dha) in the domain.
      Review (2026-11-12) added: no relabelling (`relabelfrom`/`relabelto` on file classes: Dot 2, chcon refused; denying
      `setfscreate` too broke btout.c, which labels its AIPC socket as btmanagerd's: "avc: denied { setfscreate }
      comm=hassmic" at start; labels it creates stay allowed, every mount it may write is nosuid), no `service_manager add` (Android 7's
      servicemanager replaces a name already registered), no `binder set_context_mgr`; `rm -rf` before results are
      renamed into state/ (a folder by that name); adb_gate's request with one name only; artifact-install.sh needs
      READ_AS set (empty only in the PC tests); install-boot.sh checks hassmic is not permissive. Left as they are:
      the reset request renamed back into state/ while hassmic does not stop (it is the daemon's own file, checked
      plain with one name); state/config read in place (a FIFO swapped in between the look and the read holds a
      loop: no more than that); `hassmic -G` parsing state/ring-applied as root (O_NOFOLLOW, plain file, 8 MB at
      most; a parser bug there would be root's, a copy would not change that: running -G as the daemon would).
      Echos that only take updates keep the old policy: hassmic stays in su there and can set properties until
      install-system.sh / install-boot.sh runs again. Tried and dropped (2026-11-12): `runas -N`, a mount namespace with
      /dev/socket/property_service bound to /dev/null for every process of the daemon's user. It worked on the Dot 2,
      but not on the Android models (the daemon's user is system there, as are dumpable processes outside it, whose
      /proc/<pid>/root shows the real socket), and one way for the Dots and another for the rest was not worth it.
- [~] From #33 (Echo Show 8), for every model (2026-10-17, GitHub issue #45):
      Restart lost: `stop hassmic; start hassmic` in main.sh's ota_watch. Both services are `disabled oneshot`; toolbox
      `stop`/`start` only set `ctl.stop`/`ctl.start` and return, and init (7.1) `Service::Start` returns early while
      `SVC_RUNNING` (the old process not reaped yet) after clearing `SVC_DISABLED`; the reap then marks a oneshot without
      `SVC_RESTART` disabled again: stopped. Seen on a Show 8 after a push during music (3 min down). Now `ctl.restart`
      (`svc_restart`: `StopOrReset(SVC_RESTART)`, started again at the reap, returns at once, ota_watch not held up);
      the factory reset and `fwcheck` (which need the old one gone first) `svc_stop`: `stop`, then wait while
      `init.svc.<name>` is running/stopping, 20 s at most. A reset whose hassmic is still there then waits for the next
      look (never empties state/ under it; reboot, restart and update requests still handled meanwhile); `fwcheck`
      loads the rules anyway beside a hung watcher (the lock matters more) and `ctl.restart`s it. #33's version polled
      20 s before every start. The Dot's toybox `head` has no `-c` ("head: not integer: c"): main.sh's `head -c 40`
      for the reason of a reset, reboot, restart and mDNS restart always came out empty there; `dd bs=N count=1` now.
      Setup with two USB devices: `adb -d` fails ("more than one device"), `adb_is` never true. `usb_serial` lists
      `adb devices -l` lines with ` usb:` (offline/unauthorized too: adb -d counts them), `waitfor` names them once and
      keeps waiting; devices over Wi-Fi do not count (USB_ONLY). Tried with a stand-in adb.
      Ping: `keep` admits `-s <range> -i wlan0 -p icmp -m icmp --icmp-type 8` for LOCAL4 without multicast and
      broadcast; the reply leaves through hassmic_out's local RETURN and stock's `-o wlan0 -j ACCEPT`.
      Dot 3 (2026-10-17, 7.1.2, iptables 1.4.20, 2026.10.13.214128 with the rules and functions tried by hand): the
      rule lists exactly as worded; new `lockdown.sh check` rc 0 with them, names the four without; ping 3/3 (~2 ms),
      none before. The race did not show on the Dot: 6 of 6 `stop; start` came back (its stop is quick; the Show's
      hassmic took longer to let go). `ctl.restart hassmic`: down ~3 s, new pids. `svc_stop hassmic` under mksh: rc 0
      within 0.1 s, "stopped". Not tried: a hung hassmic_fw, a reset whose hassmic does not stop.
- [~] Time zone from Home Assistant (2026-10-17, GitHub issue #45; #33 had `TIMEZONE` in hassmic.conf, asked in the
      setup, Android models only). aioesphomeapi answers GetTimeRequest with `timezone` (field 2): the POSIX TZ string
      of HA's zone (`iana_to_posix_tz`: the tzdata file's footer), `parsed_timezone` (3) beside it; the IANA name
      never leaves HA. bionic (7.1 localtime.c) takes either in `persist.sys.timezone` (tzload by name, else
      tzparse); Java's `TimeZone.getTimeZone` only names (else GMT), so `tz.c` maps the rule back to a name: bionic's
      tzdata (header "tzdataNNNNx\0" + index/data/zonetab offsets big-endian, 52-byte entries, TZif files whole as
      ZoneCompactor copies them; footer = text between the last two newlines). The zone set is kept when it has the
      rule, else zone.tab's names (the file's last part: the data holds old names as zones of their own, Australia/ACT,
      Asia/Calcutta) in area order Europe/ America/ Asia/ ... A rule the firmware's older data lacks: another zone
      with it, or the string itself. Python tzdata 2026e: 598 zones, 94 rules, each found back to a zone.tab zone with
      that rule; hand-made broken files (index, offsets, 40-byte names, long footers) refused; 32-bit UBSan clean.
      Root (`tz_set`, netwatch every 10 s): the file moved out of the daemon's state/ first (no link, FIFO or
      directory read as root, a newer one not deleted), at most 92 bytes read; a name or a rule, never a path (starts
      with a letter or "<"; no "..", "//", trailing "/"; a name has no ":<>.", a rule "/" only after its first ",";
      hassmic checks Home Assistant's string the same way). For names where `service check alarm` finds it `service
      call alarm 3 s16 <zone>` (setTimeZone, which sets the property itself; crown 2026-10-14: GMT -> America/Denver;
      5 s bounded: netwatch runs the firewall check next), never for a rule (Java would make it GMT); then `setprop
      persist.sys.timezone` where it is not set yet. A rule in the property: native code right, a Show's Java side GMT
      after a reboot. fake_ha_esphome: the keyed link writes `state/timezone` (the rule: no tzdata on the PC).
      Dot 3 (2026-10-17): `/system/usr/share/zoneinfo/tzdata` only (`/data/misc/zoneinfo` empty), "tzdata2025a",
      596 zones, all TZif 2+ with the footer, zone.tab 17 kB. HA's rules of Berlin, New York, Mexico City, Kolkata,
      Sydney, Sao Paulo, London -> Europe/Amsterdam, America/Detroit, America/Bahia_Banderas, Asia/Kolkata,
      Australia/Hobart, America/Araguaina, Europe/Guernsey; the zone set kept. No alarm service on the Dot (`pm`,
      `service` exist). `tz_set` under mksh: ":/data/x", "UTC:/etc/passwd", "/etc/passwd", "Europe/../x",
      "Europe//Berlin", "Europe/", "Europe/Berlin.x", "EST5/x,M3", "x;reboot", a directory, 20 MB without a newline,
      a link to /system/build.prop refused, nothing left behind; Etc/GMT+3, America/Argentina/Buenos_Aires, <+03>-3,
      IST-5:30, the CET rule, Europe/Berlin taken (`date` -03, -03, +03, IST, CEST, CEST); the same zone again a no-op.
      Open (device): hassmic's side (no NDK on this PC), the Shows' alarm call.
- [~] From #34 (athena) and #65 (cronos), for every model (2026-10-27, GitHub issue #45):
      Drop In: `NEAR_MIN_DB` -58 on the sending gate (an empty room's -65..-70 sounds passed NEAR_DB over its -74 floor
      and went out with the +24 dB speech gain: -40..-54 dBFS at the other end, which ignored its wake word; athena's
      trace of 2026-10-15) and `far_voice`: the far end talks over FAR_DB and 25 dB over the quietest it played
      lately (`far_floor`, per call, read under `dl`), for an older build that still sends its room.  Weak there:
      the silence before playout starts and every concealment gap drop the floor to -90, and it climbs 1.5 dB/s, so
      it bites only after ~25 s of that noise; the sending side's floor is the fix that counts.
      `tests/fake_ha_dropin.py` "Bedroom Echo": -74 dBFS noise with a -64 sound of 150 ms every 0.7 s; the kitchen
      plays -56.7 dBFS of it with the old gate (the trace's range), -73.1 with the new, and the bedroom's gate trace
      never says "talks" (56 frames over -70).  The `far_voice` half has no test: SIGUSR1 bypasses on_wake.
      Sendspin: switching unpaired access closes the sessions that are unpaired, not pairing and have no player role.
      Music Assistant waiting for a token is admitted (`arbitrate`: rank 0) with no role, so athena's `!admitted`
      closed nothing here; `fake_ma_sendspin.py` unpaired_switch (both dialects): switched on from the page, the
      session closes, the server redials and plays.  The blueprint's "drop into" / "drop it in": `ha_real_dropin.py`
      ("drop it in the hall" in a real HA).  alexa-off.sh: `pm list packages` once (all) beside `-d`, no call per
      package to ask whether it exists, and only when something is not disabled yet (a fake pm: 2 list calls, a
      disable only for what is there and enabled; 1 call when everything is disabled).
      wifi.sh's WifiService join: an add refused to root (-1: a network another uid saved) is done again as the system
      user for the whole switch, as wifi-join.sh does (`fake_web_wifi.py`, creator 1010; fails without).  The setup:
      `udev_rules` (all six models; checkers and crown get the step) and, over ssh, `52-echo-unlock-ssh.rules` for
      the first of plugdev/adbusers/sudo/wheel the user is in (OWNER= of a person's account: `udevadm verify` calls it
      deprecated); `qemu_arm` (the Shows): qemu-user from the package manager off x86_64, and where users may not make
      namespaces it asks for the sysctl qrun.sh names (`qrun.sh --userns`: AppArmor's, or Debian's
      unprivileged_userns_clone).  qrun.sh no longer runs without the namespace (the PR's low-PID snapshot: Ubuntu's
      pid_max is 4194304) but says why; install-boot.sh shows it.  Not tried: any of it on a device, the setup on a Pi.
- [~] Echo Show audio from #45 (2026-11-07, GitHub issue #75).  The cold output's lead-in is a board field,
      `board.cold_lead_ms` (0: 350 ms, not measured; -1: none), in place of `audio_android.c`'s `LEAD_MS`, not the
      `state/lead_ms` file #34 tried.  `tools/cold-lead.py` measures it: slplay plays silence of the lead-in, a 500 ms
      1 kHz tone, 300 ms of silence and the same tone after 4-30 s without audio, a PC microphone records it, and the
      first tone (cold) is held to the second (warm): length within 10 dB of its level in the tone's band (a biquad at
      1 kHz), 2 ms blocks; a B not ~490 ms long is a noise in the room, not counted.  The rise to -3 dB is shown only:
      the room's noise moved it 14 -> 26 ms on both tones.
      The Echo's own microphones cannot (no micRaw on the Shows, the processed stream cancels the playback), and the
      tone against its own copy needs no shared clock.  A cut of 100 ms put into a recording reads as 92 ms lost.
      checkers (2026-11-07, a Lewitt mic ~1 m away, 50 dB over the room, AudioFlinger in standby before each play):
      no lead-in, waits 4, 8, 10, 15, 30, 30 s: A 488 ms like B, -3 dB at 12-14 ms like B, lost 0; 350 ms the same; in
      the band, a noisier room: 5, 10, 20 s, lost 0, 2, 0 ms
      -> `cold_lead_ms = -1`: the wake blip 350 ms sooner after a pause.  earsup without the lead-in: the open's time
      is now in the echo delay it searches (up to `D_MAX` 400 ms); checkers' logcat: createTrack 2979.140, openPcmDriver
      .145-.191, first write .196: +56 ms, the echo ~140 ms after `audio_earcon_started`.  Open: crown (where the blip was not heard),
      athena (#34: 200 ms by ear sounded whole; its HAL pulls the first buffer ~575 ms after a cold open), cronos,
      cupcake (a line out, no amplifier) keep 350 until measured; not tried with hassmic's own player on the device
      (slplay is the same OpenSL ES music stream).  The wake sound of our own (#33's 0.5 s chime where the firmware
      has none): dropped.  The Sounds card plays any upload as the wake sound on every model since 2026-11-02 (#87),
      and a built-in chime would only change the default on the Show 8 1st gen, at 0.4 s more over the request's start.
- [x] Setup on Windows, what it found (2026-10-19, GitHub issue #49: a Dot 2 through `step_*` one at a time from
      Git Bash).  (1) The first `lockdown.sh` over adb after a boot ended with exit 255 and nothing loaded: stock sets
      `service.adb.tcp.port` 5555 at boot, `adb_gate` closed it and restarted adbd at once, which ended the adb shell
      running the script.  Now `apply` restarts adbd after the rules, in the background a second later (HUP ignored);
      should that restart be lost, `adb_gate` sees a 5555 listener (/proc/net/tcp, tcp6) with the port closed and
      restarts adbd (the rules drop 5555 meanwhile).  `network_lock` no longer counts lockdown.sh's exit status: it asks
      `lockdown.sh check` once a second, 30 s at most, until adb is back and it passes; refused over adb over Wi-Fi.  (2) `push_preset` removes an earlier `state/preset.applied` first: the wait passed on the old
      one.  (3) `.gitattributes`: LF for every text file (Windows' `core.autocrlf=true` gave CRLF scripts).
      `step_network` of every model = deploy + `network_lock` + `network_wifi` (scripts/lib/setup.sh), so a front end
      can call the lock and the Wi-Fi join without copying them.  Open (device): the delayed adbd restart on a Dot 2 and
      a Dot 3 (port 5555 at boot -> one lock-down run passes, adb back, `getprop service.adb.tcp.port` 0, nothing on
      5555).
      `setup.sh` under Git Bash (the issue's first ask), for an Echo that is unlocked already: everything after the
      unlock is adb (TWRP is on the recovery partition after every model's unlock), so the line is "on adb, Fire OS or
      TWRP", not "rooted".  `uname` MINGW/MSYS -> `WINDOWS`, `MSYS_NO_PATHCONV=1` (Git Bash rewrote /data/local/... for
      adb.exe; the preset's own path through `cygpath -m`), `python3` -> `python` where only the Store's stand-in is
      there (`_have python3` runs it now), no VM check (Windows 11 with memory integrity shows `hypervisor` in
      /proc/cpuinfo), udev marked done, the release build only (`build_mode` fails without one: the NDK and debugfs
      are Linux's), no unlock tool in tools/files, `step_unlock` -> `unlock_elsewhere` (biscuit: `WIN_UNLOCK` names
      firebreak), and at the start the Echo has to be on adb or nothing happens.  `sqlite3` out of the tools step
      (only artifacts.sh used it, and it checks itself).  Checked on Linux with a stand-in `uname`/`cygpath`
      (dry runs, the start without an Echo); the scripts after the unlock ran from Git Bash in the issue (Dot 2,
      v2026.10.17.151309).  Open (Windows): one whole run of `setup.sh` (tools, downloads from ~/Downloads, the
      unlock step's reboot into TWRP, the rest); firebreak's result (does it leave TWRP on recovery?).
      Windows unlock for biscuit (issue #60): firebreak 0.8.0's `unlock fireos6` (route.py: stock or any amonet ->
      amonet v2.0.1 + TWRP 3.7.0 -> Fire OS 6 8146, our `FIRMWARE_FILE`, in both slots + boot-root -> booted) is the
      Windows `step_unlock` (`unlock_firebreak`, `UNLOCK_WINDOWS=1` so setup.sh does not stop without an Echo on adb);
      `step_flash` there only checks rooted + `$FIRMWARE_ID`, root passes on root adb; no firmware download on Windows
      (firebreak fetches 8146 from Amazon's CDN itself).  Checked on Linux with a stand-in `uname` (dry run).  Open:
      one whole run on Windows from a stock Dot.  firebreak 0.8.0 also unlocks the June 2026 LK
      (`2c3569d-20260617`, issue #50) with amonet v2.0.1's own fastbrick payload.
- [x] amonet-biscuit v2.0.1 on Linux (issue #50, 2026-10-25): zip sha256 `ea9cada0...f3b5`, 73 550 504 bytes, = firebreak
      0.8.0's pin.  `profile.sh` maps `63cb91b-20221007_072309` -> `fastbrick-20221007.img`, `2c3569d-20260617_045829`
      -> `fastbrick-20260617.img`, else `fastbrick.img`.  The issue's Echo runs 8338 (software version 13323244164,
      NS6575, Amazon CDN, sha256 = firebreak's pin): its `lk.img` says `20260617_045829`, 8149's `20221007_072309`.
      Payload tails (last 137 684 bytes, distinct 16-byte windows found in each LK): 20260617 135 403/135 411 in 8338,
      122 746 in 8149; 20221007 135 408/135 416 in 8149, 122 746 in 8338; default 246/31 400.  Preloader unchanged
      (issue: `bd7ae89-20221003`).  kaeru boots the active slot (v2.0.0: boot_a): install-system.sh writes the active
      slot from TWRP and the running /system otherwise, so either fits.  Unpacked per version
      (`firmware/biscuit/amonet-biscuit-v2.0.1/`).  8338's LK unlocked on a real Dot 2026-10-26 (issue #50's reporter,
      Linux, amonet v2.0.1's `fastbrick-20260617.img`).  Open: 8146 flashed over 8338; an unlock from Windows (issue
      #74, 2026-10-27: one attempt through a wrapper around platform-tools 37.0.1's fastboot — refused, exit 1, no
      error line caught, the Echo unharmed; amonet's `fastbrick.bat` flashes with the zip's bundled `bin/fastboot.exe`,
      platform-tools 36.0.0, before any system fastboot, as v2.0.0's runner does — firebreak 0.8.0 stays the route).
      TWRP before the wipe (`twrp_check`, first in every model's `step_flash`): 3.7 or newer, else stop with nothing
      wiped (the issue: amonet v1's TWRP 3.2.3, on Dots EchoLocal sold unlocked, cannot install 6574.1).  Every unlock
      here brings 3.7.0_9-0: `ro.twrp.version` and the string next to it in the ramdisks of amonet-biscuit v2.0.0,
      amonet-radar v1.0.0, amonet-checkers v2.0.1 and kamakiri-donut v1.0.0 (v1.1.0: the same `twrp-donut.img`).
      Where the property is not set, the first "Starting TWRP <version>-<commit>" of /tmp/recovery.log (the same
      format string in all four); neither: asked.
      Version logic checked against stand-in answers (3.7.0_9-0, 3.2.3-0, 3.7.1_12-0, 3.10.0-0, 4.0.0_1-0, log only).
      Open (device): an old TWRP itself (does 3.2.3 set the property; the log's line).
- [x] The unlocks and boot-root by hand only (2026-11-09, GitHub issue #156: the setup's pin on
      kamakiri-donut-v1.0.0.zip, gone from the thread, refused v1.1.0).  kamakiri-donut v1.1.0 (files dated 2026-11-06; zip sha256
      `1d4eab37...056c`, 23 452 489 bytes): against v1.0.0 `bin/` (preloader, LK, TEE, tee payload, kaeru, GPT, TWRP),
      `brom-payload/` and `requirements.txt` byte for byte the same; every script and module gains a copyright header
      (+772 bytes each, nothing else changed in `device.py`, `functions.py`, `load_payload.py`, `common.py`,
      `check_sig.py`); `main.py` and `handshake2.py` print a credits banner, `logger.py` writes it at the top of a new
      `amonet.log`, `fastboot-step.sh` prints it before its two fastboot commands (unchanged).  Nothing the Echo
      receives changed, so issue #112 stands as it was.  New: LICENSE (all rights reserved; redistribution, also inside
      an installer, a GUI, a wrapper or a tool, needs the author's written permission), README.md and AGENTS.md, where
      R0rt1z2 asks that the unlock is only run by hand as the thread says: which revisions, the timing, the Echo's state
      before each step and what to do when one stalls are only there, kept current with its files; a wrapper freezes
      them and cuts the reporting path.  The other models' unlocks are his too (amonet "by k4y0z & r0rt1z2",
      kamakiri-cupcake, saiyaku-athena, each from his thread), so no setup runs one now: `unlock_thread`
      (scripts/lib/setup.sh) names the model's thread, says to stop once TWRP is up and to ask there when stuck, waits
      for Enter, then up to 60 s for the Echo on adb; `twrp_or_unlocked` takes TWRP, or Fire OS on adb (restarted into
      TWRP), as the result.  Gone with it: the unlock zips' pins and downloads, their unpacking, the bootrom and
      fastboot gestures, `fastbrick` and its YES and hands-off framing (issue #154), `unlock_wait_twrp` (issue #50's
      Echo stuck in fastboot), `show_wait_twrp` and `amazon_usb` (issue #132's Fire OS instead of TWRP), cronos'
      `lk_build_desc` age check, athena's serial port hint, the tools only the unlocks needed (pyusb, pyserial; fastboot
      on the Dots).  The READMEs and unlock.md files point to the thread instead of their copies of its steps.  Kept:
      the udev rules (PC side), donut's #112 warning before the thread, USB access, the firmware flash.  boot-root.zip
      (his too, from the same threads) the same way: `root_thread` (donut, biscuit, radar, cupcake with donut's thread,
      athena) waits in TWRP while the person installs it as the thread says, then up to 120 s for root adb in Fire OS;
      the files step still pins and checks the zip, since the setup takes `patch/magiskpolicy32` out of it (and the
      Shows `sbin/adbd`).  The Shows' root stays ours (install-boot.sh, our own boot image).  firebreak (bboe's, which
      fetches and runs amonet itself) is gone from biscuit's setup with `UNLOCK_WINDOWS`, `unlock_firebreak` and
      `fw_rooted`: on Windows every model needs an Echo unlocked already (`unlock_elsewhere`), docs/WINDOWS.md and its
      figures reworked (the fastboot-gesture figure removed).  The docs' copies of the threads' restore and by-hand root
      steps (cronos' "Back to Fire OS", crown's `boot-root.img` by fastboot) point to the threads too.  Then no file of
      the threads either: magiskpolicy from Magisk's release, `Magisk-v30.7.apk` (sha256 `e0d32d21...ebd5`), whose
      `lib/armeabi-v7a/libmagiskpolicy.so` is byte for byte boot-root's `patch/magiskpolicy32` (`e5fafc1f...0f3a`; v30.6
      and v31.1 differ), `magiskpolicy_get`, every model at `firmware/<codename>/magiskpolicy32` (athena's own zip not
      compared: not on this PC).  The Shows' adbd from Google's Android 7.1.1 emulator image
      (`system-images;android-25;google_apis;armeabi-v7a` r18, userdebug, NYC): static ARM, `ro.secure`/`ro.debuggable`
      /`root_seclabel`, FunctionFS and `/dev/android_adb` as CyanogenMod's had (which also had `cm.service.adb.root`),
      sha256 `cc017805...3c18`, 728 964 bytes; of the 953 MB zip only its ramdisk member (1.3 MB) through HTTP ranges
      (`scripts/zipmember.py`, CRC checked; `adbd_get`).  API 24's default armv7 image (7.0, r07) has one too
      (`9e35b456...`).  A checkers root image built with it on the PC (`mkbootroot.py`, `--check` still exact).  Open
      (device): root adb in `su` with Google's adbd on a Show.  `init.fosflags.sh` in our image: our own two lines now,
      not the XDA image's file byte for byte (the same two properties).  Dry run of every model.
- [x] Unlock, what an LK too new for it does (2026-10-25, GitHub issue #50: a Dot 2 with LK `2c3569d-20260617`,
      June 2026).  fastbrick sends the brick payload, fastboot answers "the command you input is restricted on
      locked hw", and fastbrick.sh's own timeout is exit 124 to it — "Exploit most likely successful!" — so it
      returns success with the Echo sitting in fastboot (solid red LED, getvar dead), TWRP never comes and adb
      never sees it; power-cycled, it boots stock again, unharmed.  amonet-biscuit v2.0.0's IMAGE_MAP knows
      `63cb91b-20221007` only, and `fastbrick-20221007.img` targets the even older 2022 LK — no help either way;
      the endless retry and the exit-124-as-success live in the pinned amonet zip, not this repo.  Repo side:
      `step_unlock` (biscuit, radar) waits for TWRP in `unlock_wait_twrp`: an Echo still listed by `fastboot devices`
      60 s on fails the step with "the unlock did not take" (`waitfor`'s `WAIT_ABORT`), before the "unplug the power"
      hint at 90 s (a power-cycled Echo boots stock and fastboot no longer tells); else it gives up after 300 s.
      Checked with stand-in adb/fastboot (stuck: 61 s, TWRP at 8 s, fastboot left at 20 s: hint then 300 s).  Open
      (device): that the hung LK still shows in `fastboot devices`, and that a good fastbrick leaves fastboot before it
      returns;
      biscuit's README names the LK build as a prerequisite.  Open: an amonet release that unlocks LK builds from
      June 2026 on (R0rt1z2's XDA thread).  The repo side is gone since 2026-11-09: the unlocks by hand only (above).
- [x] fastbrick's last words (2026-11-09, GitHub issue #154, an Echo Dot 2 from the guided setup).  After the
      payload fastbrick.sh prints "Please wait until the process finishes and DO NOT INTERRUPT IT." and then "Press
      any key to exit..."; the tester could not tell whether it was over or whether the key would stop it (the white
      ring said it had worked).  The script is over by then: the key only ends its last `read`, and what must not be
      interrupted is the Echo, which writes on by itself until TWRP.  The setup's box before it said "Do not interrupt
      it once it runs", and fastbrick's `clear` wiped that box off the screen.  Now `fastbrick` (scripts/lib/setup.sh,
      every amonet model: biscuit, radar, checkers, crown, cronos) says first what happens, how long, and what not to
      touch until the sign it is over (the white ring, TWRP on the screen), asks YES itself, hands fastbrick "YES" and
      the key on stdin, shows its output without its prompts and its clear ("Exploit most likely successful!" as
      "Sent."), and then says hands off until that sign; the wait for TWRP ends with "The unlock worked".  The Shows
      wait for `fastboot devices` before it now, as the Dots did: the question comes with the Echo in fastboot.  An
      Echo amonet finds unlocked already (it used to wait for a TWRP that never came): told before any warning
      or YES (`fastboot getvar unlock_status` first, fastbrick's own check the fallback); the Dots start TWRP with
      `fastboot oem reboot-recovery` in amonet's fastboot (the rainbow), as firebreak does, measured on Dots there (its
      LK has no `reboot-recovery`: `fastboot reboot recovery` would match `reboot` and boot Fire OS; the Echo 2's LK has
      the same commands, not tried on one); the Shows fail the step and say to power up with Volume up held.  Sent is fastbrick's "Exploit most likely successful!"
      whatever its exit status (`set -e` and its last `read`: no "stopped" while the Echo writes).  The Dots' "unplug
      the power" hint moved from 90 s to 3 min, three times the minute the Echo writes.  Checked against stand-in
      fastbrick.sh copies (sent, unlocked already, "yes"); the READMEs' "10 s grace period" is gone: v2.0.1's
      fastbrick.sh has none.  Gone again the same day: the setup no longer runs fastbrick (the unlocks by hand only).
- [x] A login left waiting, a page reloaded into a restart (2026-10-25, a tester's Echo 2, radar, v2026.10.21.213542).
      Ring: `web: login waits for the action button (iPhone)` at 00:43:12Z, then neither "approved" nor "ran out"; the
      ring pulsed until the next day.  `login_expire` (web.c) ran only on a login or adb ask and on the button, so a
      page closed inside the minute left `authenticated_setup_mode` on; two hassmic restarts (artifact installs,
      13:18:44Z and 13:20:27Z) forgot the login, and nothing at start unset the pattern (ledcontroller keeps a lit
      loop until `-u`).  Now a thread runs `login_expire` every second (`HASSMIC_LOGIN_MS` for the tests), main()
      unsets `authenticated_setup_mode` at start beside `scone-setup`/`factory-reset`, and `ring_unset` of a pattern
      this run never set also unsets a design's copy of it (`actual_for`), which the stock name does not reach.
      What took the ring off at ~13:25Z is still open (the tester set LED brightness then; `-a off -b N` unsets
      nothing).  Download: both runs worked (`== artifacts installed, restarting hassmic: OK wake:echo-de-DE OK
      whisper`); install handed over at 13:18:41.6Z, root's restart 2.4 s later (ota_watch looks every 2 s and
      installs first).  The page's `waitBack` waited a fixed 3 s and took the first `/api/hello`, the old process's;
      the reload's `/api/state` then reached it on its way out: `net::ERR_EMPTY_RESPONSE`, "Error: Failed to fetch".
      Now `/api/hello` carries `start` (8 random bytes per start) and `waitBack` waits up to 90 s for another one (a
      build without it: 3 s as before); `false` is reported ("did not restart"), and `start()` retries a load that
      got no answer for 15 s.  tests/fake_web.py: a second Echo with a 1.5 s login, nothing asking: the ring's `-u`
      and "ran out"; the unset at start; a new `start` after a restart.  Seen on the way, not changed: the page's
      server takes 8 connections and closes the ninth without an answer (`MAX_CONN`; reproduced with 8 idle ones).
- [x] "<wake word>, stop" to music (2026-10-19, GitHub issue #51: Dot 2 on Fire OS 8146, three tries in a row over
      Sendspin ended in `stt-no-text-recognized` and the music played on; Pryon's "stop" was heard each time).
      `stop_word` pauses music when nothing else ended (Drop In, ring, a reply, the pipeline its wake word cut): Sendspin's
      controller `pause` (`stop` where not offered; `sendspin_stop`) and AVRCP pause (`a2dp_stop`; without AVRCP silent
      until the phone starts again), both marked as the button's so the action button resumes them (30 min).  The
      wake word's pipeline goes on: "stop the timer" reaches HA, nothing said ends quietly (#48), and `core_transcript`
      cancels a bare stop word within 10 s of the keyword's pause (else HA answers it: nothing plays any more, or it
      pauses another player).  Without the keyword (microWakeWord, -w remote) the bare stop word pauses and cancels
      the same way when something played; so does any run whose transcript is a bare stop word (the button, a "stop"
      Pryon missed).  Not handled: "<wake word>, stop the music" pauses here and HA gets "stop the music" too (it
      may answer that nothing plays; transcripts that only start with a stop word cannot be told from "stop the
      timer" in every language).  A fresh "<wake word>, stop" within 4 s of an earlier cut drops its pipeline instead
      of pausing (`wake_cut_ms`, as before for rings).  A reply cut by "<wake word>, stop" over music leaves the music playing (the
      reply was the newest).  Lock order core_lock -> Sendspin's adm_lock, as for the volume.  Tests:
      fake_ma_sendspin.py part `stop_music` (keyword over music: pause, pipeline open; "Stop." cancelled; button
      resumes; "stop the timer" to HA; "Stop!" without the keyword pauses).  Open (device): Pryon's "stop" over loud
      music on a Dot 2/3 (the issue says it hears it), A2DP with a phone.  Wyoming has no `core_transcript`.
- [x] The keyword's pause of music waits for its run (2026-12-19, reverted 2026-12-20 for the check in the next
      entry: a commenter on the issue, whose speech to text is poor, pointed out that it brought back issue #51; the
      maintainer agreed that no stop may rest on speech to text) (GitHub issue #395: Dot 5, alexa-de-DE, "Alexa,
      lauter" over Sendspin paused it 4 times in 9 short commands, 1 in 29 wake words over three days; the log had
      `wake: STOP` 0.6 s after `wake: ALEXA`, and the transcript "Lauter.").  The speech corpus, stock Pryon under qemu
      without music (build/corpus-eval/pryon, corpus_eval.py's cached runs): alexa-de-DE's STOP after 58 of 226
      German requests without "stop" (47 of 157 commands, 11 of 69 joined), 34 of 81 Spanish, 3 of 87 French; the
      firmware's en-US model after 3 of 327.  False ones scored 0.40-0.83 (kwClassificationScore; kwActiveThreshold
      0.4), the 10 German "Alexa, stopp" 0.49-0.99.  The result's begin and end are the wake word's in front of it
      (kwSampleStartIndex/kwSampleEndIndex; only the detection index is the keyword's): STOP began 90-690 ms before
      ALEXA's end in 9 of the 10 real German ones too, so the issue's rule (drop a STOP that begins before the wake
      word ends) would have dropped them.  In the field a false STOP shows only with music (without it nothing ends),
      and Pryon's thresholds are lower while music plays (AudioPlayerState).  Now `stop_word` holds the pause
      (`stop_held`) where its wake word's run listens or its round runs here (`word_round`, set in `wake_heard`,
      cleared by `trigger` and a lost round; also set in `on_wake`, since the STOP may come before the capture thread
      takes `det_pending`), ESPHome only (Wyoming has no `core_transcript`): `core_transcript` pauses where a stop
      word stands anywhere in the text (`said_any`, `stops_within`: not "para", "halt", "basta", which only count as
      the whole text) or as the first word after the wake phrase (`first_word`: `stops` and `stops_first`, "para la
      música", "stoppe die Musik", "pause"; paused there itself, since the bare stop's path skips `music_stop` after a
      cut within 10 s),
      lets go without one ("Home Assistant heard a request without a stop word: the music plays on"); the run's end
      without a text (none, an error, the wake word alone) pauses ("nothing else heard after it": issue #51's case),
      so does `STOP_HOLD_MS` 5 s after the keyword (a run the music keeps open: HA's VAD waits 15 s); a round lost, or
      won with nothing started, pauses then, and so does a run another satellite took (duplicate_wake_up_detected, as
      a lost round); Home Assistant's check refusing the word drops the hold (`core_stop_drop`).  Rings, Drop In, replies, THINKING runs and stop_ends_listening act at
      once as before.  The cost: a real "Alexa, stop" pauses ~2 s later (the music ducked meanwhile), a garbled
      transcript ("Top.", a line of the song) leaves it playing (no rule tells it from "Lauter."), and an Echo that
      lost the round still pauses on a false STOP (no transcript there; its Sendspin pause is the group's, as before).
      Reviewed twice (/code-review high): the bound, the race, the cut, "stop, stop", the first word and the refused
      word came from it.
      Tests: fake_ma_sendspin.py `stop_music` (waits, "Stop." pauses and is cancelled, "Lauter." plays on, "stop the
      timer", "Stop, stop." and "Para la música." pause and go to HA, "Mach das Licht aus." plays on, a refused wake
      word plays on, none in 5 s pauses, no text pauses), fake_ha_stop_word.py (two
      Echos with HASSMIC_FAKE_SOURCE: the loser pauses, the winner waits, no transcript pauses, "Lauter." plays on),
      fake_plugins_music.py.  Not tested: the cut within 10 s.  Open (device): the reporter's Dot 5.
- [x] "<wake word>, stop" checked on the Echo before it is acted on (2026-12-20, issue #395; in place of the hold
      above).  Pryon's own signals, on the corpus (build/corpus-eval/pryon's runs; kwClassificationScore and
      kwSampleDetectionIndex from the result JSON; the callback's `end` is that detection index, `begin` the wake
      word's): every one of the 86 real stops (alexa-de-DE 11, en-US firmware 12, amazon/computer/echo/ziggy ~63) has
      its last word end within 603 ms of the detection (alexa-de-DE detects before the word's end; the others by 350
      ms); of alexa-de-DE's 57 false ones in 226 German requests 27 do not (MFA's word times).  Scores: false
      0.40-0.83, real 0.42 ("Pause"), 0.49, 0.53, 0.71-0.99.  With music (tools/ringmusic.py's drop mixed 10 and 20 dB
      under the speech, not echo-cancelled: worse than the Echo's own music; pryon_test under qemu): every German real
      stop still fires (10/10), false ones after 36 and 40 of 236; English 12/12, no false.  Rule in `stopcheck.c`:
      score >= 0.70 for alexa-de-DE (`stopcheck_floor`; no other model measured to need one), and the voice (20 ms
      frames within 12 dB of the wake word's rms and 6 dB over the room's half second before it, not vetoed by the DNN
      VAD) ended by 750 ms after the detection and quiet 300 ms.  Simulated by level alone on the corpus audio (no VAD
      on the PC; scratch scripts of the issue): quiet, alexa-de-DE acts on 8/15 real (the 7 under the floor go to the
      transcript) and 3 of 94 false (one German, "spiel Musik"; two Spanish through the German model); en-US 12/12
      real, 1 of 3 false ("set a timer for five minutes"); the other models all real ones.  Music -10/-20 dB: German
      real over the floor 7/7 both, false acted 3 of 236 each (aus, wie spät ist es, spiel Musik, Rollläden runter);
      English 12/12.  Without the room's term music 10 dB under the voice held 5 of 10 German real ones for a request
      going on.  main.c: `on_wake` -> `stop_keyword` (score from `wake_kw_score`, wake_pryon.c `pryon_score`), the check
      in the capture thread after `ring_put` (`stop_check_feed`), `stop_word` on yes; a ring here, `-w remote` (no
      ring) and the setting `stop_check` off act at once.  The cost: a real stop acts 0.3 to 1 s after the detection
      (music ducked meanwhile, a reply already cut); "<wake word>, stop the timer" without a ring is a request (no
      pause); alexa-de-DE's unsure real stops (3 of 10) rest on the transcript as before #51's fix.  Tests: `make
      unit-stopcheck`; fake_ma_sendspin.py `stop_checked` (a talker going on, placed by the capture file's offset
      from /proc fdinfo: not paused, run on; `stop_check=off`: paused at once; `HASSMIC_FAKE_STOP="0.5 alexa-de-DE"`:
      not acted on, "Stop." pauses), `stop_music` and every SIGHUP test (silence: said).  Reviewed (fresh agent):
      the verdict now comes after Home Assistant's VAD may have ended the run, so (1) a verdict whose wake word or
      "stop" the transcript already acted on is dropped (`stopchk_gen`: bumped by `on_wake` and `core_transcript`'s
      stops and hang-ups; else a "stop" that cut a reply, cancelled by its transcript, paused the music after it on an
      IDLE Echo), (2) `stop_word` drops a THINKING run its own wake word opened (`own`: run_began >= heard_ms) as it
      drops a listening one.  Second review: `own` also for stop_ends_listening's quiet end and for telling another
      Echo's ring (`stop_is_here(own)`: its THINKING is no reason to keep the "stop" here), the generation bumped in
      `on_wake`'s locked block and compared under core_lock before and after the hang-up (`stop_stale`), a ringing
      call (Drop In, phone, plugin) declined at once as before (`call_was == CALL_RINGING`).  Test:
      fake_ma_sendspin.py's quiet part, the run THINKING before the verdict (fails without `own`).  Not changed: `stop_word` runs on the capture thread there (as `trigger` does in
      rounds; a slow `music_stop` or hang-up can cost micAsr blocks), and the PC's tests reach the verdict within
      the round (talker unknown: 300 ms) where a device comes after it.  Open (device): the reporter's Dot 5 with
      music; the DNN VAD's veto over the Echo's own music, not measured with this rule; loud music before the wake
      word lifts the room's level and the check passes a "lauter" by level (fails open: only the score floor left).
- [x] A muted Echo is not waited for (2026-12-27, PR #457).  It claims nothing, but its beacon said that it takes
      part, so the others waited the whole window (500 ms until learned).  Muted, the beacon has F_QUIET, as with
      arbitration off, plus F_MUTED (8: the page's "Muted" badge, not "Arbitration off"; `muted` in the members'
      JSON) and keeps F_KIOSK (web.c `sync_judge` goes by the mode); older builds ignore the new bit.  A change of
      the flags goes out three times (`NEWS_MS` 0/100/300 ms): a lost "microphones on" left the member uncounted
      until the next beacon (20-40 s), and both would answer.  Ring stop and duck messages ask `arb_heard` (every
      member) in place of `arb_peers` (those in rounds): with two Echos, a "stop" said to one no longer reached a
      muted one that rang.  Muted in software an Echo still hears the wake word while a timer rings and claims it
      with priority: it says "muted" then only with the hardware latch on (main.c `arb_mute_tell`, also from
      `alarm_set`), or the others would answer the "stop" meant for its ring (found by the review).  Tests: arb-rounds, arb-ringstop, arb-kiosk.  PC only, not tried on Echos.
- [x] An Echo's own sound taken out of its arbitration score (2026-12-19, issue #395, the maintainer's wish: no
      priority, no per-unit measuring).  The Echo that plays music often lost the round (its echo canceller's residue
      is most of a quiet room's "ambient"), and only it can tell the keyword's false "stop" from its transcript.
      `scorebias.c`: per source (front end energies, the mic stream's levels) the quiet room learnt from wake words
      with none of our sound on (`own_playing`: music, a reply, a ring, or one stopped within 1.5 s; `afe_playing`
      as at the word, not at the reading), 3 before use, down 0.3 (3 dB at most a word) / up 0.05 per word, an
      ambient of 0 not learnt, `state/score_quiet` written by a thread of its own at most once a minute, again while it
      changed or failed (the capture thread scores the mic stream; `HASSMIC_SCOREBIAS_SAVE_MS` for tests); over our sound, only where the voice stood 3 dB over it as heard
      (`SB_MIN_HEARD`): excess = ambient - quiet, score = (voice - 1.5 x excess) / quiet (`SB_MARGIN`: the music's
      ups and downs in the short voice window), never under as heard, at most +6 dB (`SB_CAP`, lowered from 10 by
      the review).  A barely heard voice is mostly the music: nothing back.  Open, not measured on a device: how much
      music lowers the score at which volume, how stable the quiet room is; a TV in the playing Echo's room passes
      for its music (up to 6 dB more), and a second Echo in the same room hears that music without cancelling it
      (its score falls, the playing one's rises: wanted when the talker is nearer the playing one, wrong when nearer
      the other).  Two Echos in one room with music, before widening the cap.  Kiosk mode keeps its loudness score.
      Tests: `make unit-scorebias`, fake_ha_arbitration_afe.py (music: 1637 from 1037, the cap, beats 1500; none:
      loses).
- [x] "<wake word>, stop" drops the run its wake word opened by cancelling it (2026-10-20).  `stop_word`'s
      `stop: pipeline dropped` (a "stop" within 4 s of `wake_cut_ms`: the wake word cut a reply, a ring or a THINKING
      run and listened anew) ended that run with `core_pipeline_finish`: end of audio, then start=false.  Nothing marked
      the run cancelled (after a THINKING cancel `cancelled` is 2, and the new run's RUN_START clears it), so its events
      kept coming: HA's STT_START a moment later set LISTENING with the mic closed.  Seen once on a device (a fork
      build), the "stop" it had been sent was also carried out (a media player elsewhere paused): HA's
      `handle_stop(False)` (`_stop_pipeline`, STT finishes on what it has) comes before `handle_stop(True)` (the abort).
      Now `quiet_cancel` (also the button's and the wake word's cancel in
      `trigger`): start=false alone, `proto_esphome.c` drops the run's events until the next RUN_START, `quiet_abort`.
      Wyoming has no `cancel`: ended there as before.  Tests: fake_ha_esphome_timers.py (ring + wake word + stop: one
      abort, a late STT_START leaves the Echo idle, the next wake word starts a run; red before), fake_ha_esphome.py
      (reply cut + stop: one abort).
- [x] "<wake word>, stop" ends listening (2026-10-20; setting `stop_ends_listening`, Voice, page only, exported, off
      by default).  The case: an Echo that woke wrongly (TV, talk in the room) listens up to 15 s (HA's VAD limit,
      `assist_pipeline/vad.py`) and HA carries out what STT made of it; the only quiet way out was the action button.
      In `stop_word`, after #51's stop (Drop In, ring, reply, the Echo's own music; `ended`), a "stop" after the last
      detection (`heard_ms`, set in `on_wake` and for SIGUSR1; `stop_ms`; `stopped_now`: within 4 s) cancels a
      LISTENING run as the button does (`quiet_cancel`; `stop: listening ended`), also one that listened before this
      wake word (in LISTENING `trigger` has no branch for the wake word, so that run goes on otherwise), and `trigger`
      starts nothing when the "stop" came during the round (`stop: came during the round, nothing started`), nor
      listens anew after cancelling a THINKING run.  The run the wake word opened by cutting a reply or ring keeps the
      `pipeline dropped` branch (cancelled since the entry above).  Pryon's STOP threshold is the model's (`alexa-de-DE`
      kw.cfg.json: 0.4), not settable at run time.  One Echo's log over 7 days: STOP in 24 of 700 wake words, 2 of them
      false in 354 requests that Echo answered (a short command heard as "stop": lost, said again).  Off: the wake word's own run as before (the round entry below
      applies either way).
      ESPHome only (Wyoming has no cancel).  Tests: `fake_ha_stop_word.py` (stop-word; off: a run goes on, the
      THINKING drop cancelled; on: out of silence, during the round, both Echos, listening + wake word + stop, thinking
      + wake word + stop with and without the new run started, stop after 4.5 s), `fake_ma_sendspin.py` (#51's part
      off, and on: music paused and the run cancelled).  `tests/arbecho.py` sends RUN_START as HA does (after a cancel
      the Echo waits for it).  This build not on an Echo yet; the same stop logic (in a fork, beside other changes) ran on
      three Echo Dot 2s: listening ended 5-7 ms after Pryon's STOP (which comes ~0.12-0.14 s after the word's end),
      no sound, no run left.
- [x] "<wake word>, stop" during the arbitration round drops what its wake word would open (2026-10-21, always, not
      the setting).  The "pipeline dropped" rule (a "stop" within 4 s of the wake word cutting a reply, a ring or a
      THINKING run cancels the run it opened) only saw runs that had started: a "stop" that came while the round still
      ran (window 150-1000 ms, all of it when no other member heard the wake word; STOP ~0.4-0.6 s after the
      detection) found the Echo IDLE (or THINKING), and the winner opened a run afterwards.  PC test, setting off: a
      ring, wake word, "stop" 50 ms later: `alarm: off (stop)`, `this Echo answers`, `idle -> listening`, a run that
      sent the replayed "stop" to HA and listened up to 15 s.  Now `stop_word` notes `stop_cut` (it ended a ring or a
      call, cut a reply, or found THINKING) and `trigger` starts nothing for that wake word (`stopped_now`: its "stop"
      came, and `stop_cut` or `stop_ends_listening`), nor listens anew after cancelling THINKING; when that THINKING
      run's reply began before the round ended, `trigger` cuts it and opens none (`stop: came during the round, reply
      cut`; it barged in before, and listened anew).  A "stop" that drops a listening run (`pipeline dropped`) sets
      `stop_cut` too: a wake word heard while that run listened opens none either.  Music paused by the
      "stop" does not count: its run goes on as #51 has it.  Drop In had the same gap after the round: `trigger` set
      `wake_cut_ms` for a ring only, so "<wake word>, stop" in a call hung up and its run listened on; now for a call
      too (`dropin_was`, the core's copy under the lock).  Tests: `fake_ha_stop_word.py` (off: ring + stop in the
      round, THINKING + stop in the round), `fake_ha_dropin.py` (wake word, stop after the round in a call: hung up,
      one abort); red before.
- [x] Request and reply text (2026-10-25, GitHub issue #53): text sensors "Last heard" (`last_heard`, KEY_LAST_HEARD,
      STT_END's `text`) and "Last reply" (`last_reply`, KEY_LAST_REPLY, TTS_START's `text`), feature setting
      `request_text` (off by default, exported).  RUN_START sends both empty, so a request said twice is two changes
      (HA drops a state equal to the last; the issue's point 1).  HA refuses a state over 255 characters
      (MAX_LENGTH_STATE_STATE, any integration, not ESPHome's protocol): `state_text` keeps 254 code points and adds
      "…", drops a UTF-8 sequence cut by the 1024-byte field buffer.  Set only while listed, so a switch on shows nothing
      from before.  ESPHome only (Wyoming has no entities).  Not done: the full text past 255 (an `esphome.*` event
      with it in its data would carry it; a template sensor could keep it in attributes).  Tests:
      fake_ha_esphome_buttons.py (off by default, listed when on, cleared per run, a 300-character reply cut on a
      character).
- [~] Audio lost right after the wake word (2026-10-28, GitHub issue #77; reported as "Echo Dot 3 (checkers)" on
      2026.10.27.202406, arbitration with 2 peers, Wyoming STT).  `afe_score` ran on the capture thread: two blocking
      `service call audiosignalprocessor` (114, 23) took 240 and 380 ms there (the comment said 150 ms: the Dots' lipc),
      `audio_android.c` had `CAP_NBUF` 8 x 20 ms = 160 ms queued, OpenSL dropped the rest.  The reporter's evidence:
      the capture clock fell 218 and 188 ms behind the wall clock across one wake word each; a splice (sign flip at the
      same level) 270-420 ms into the stream in 3 of 5 recordings; none in 5 with Kiosk Satellite mode (no
      `afe_score`).  Arbitration off did not help: `wake_score` ran before `arb_claim` looked at `arbitrate`.
      Now: `afe_thread` reads it (times from `wake_afe_times` on the capture thread first), the capture goes on into
      the ring, `score_wait` claims once it is in (claim as late as before, the same windows learn) or after
      `AFE_WAIT_MS` 500 (the others' window until learned) with the mic stream's score; a reading left behind sets
      `afe_asked` after the round, so `afe_late_check` runs `afe_done` once it ends unless a round or a command still
      runs.  One reading at a time (a hung service call costs scores, no longer the capture).  `arb_rounds()`: no
      reading unless a round of ours runs (on, in a network, a member counted, not kiosk).  `CAP_NBUF` 32 (640 ms,
      20 KB) for any other stall; `cap_read` logs one ("all 32 blocks full: up to N ms lost", time since the last free
      block filled, summed, a line a second at most; AudioRecord's own buffer may have kept some: "up to").  PC: `HASSMIC_FAKE_AFE=<ms>:<voice>:<ambient>`
      (audio_file.c; wake_none.c then gives SIGUSR1's wake word a place).  Test fake_ha_arbitration_afe.py: 250 ms
      reading, its 2000 beats 900; the winner's ring replay is 15296 bytes ahead (300 ms reading) of the live stream (4096 with the
      reading inline on the capture thread: the test fails there); 900 ms: claim with 500 after 500 ms, the late
      reading's `stream stopped` after the lost round; arbitration off: no reading.  Open (device): the log on a Show
      (no "capture held up" line, the front end's ms); which model the reporter has (the code path cited is the
      Shows'); the Dots' mixer queue depth behind `MixerGetBufRec` is unknown, their 150 ms read may have lost audio
      too.
- [~] Noise reduction lost audio after the wake word (2026-11-29, GitHub issue #261; Echo Dot 2 on a build of
      2026.11.24 with a recorder of micRaw beside micAsr, microWakeWord, "Wake word in the request" on).  micRaw minus
      micAsr over one request: 0, -256, 0 samples with noise reduction off, 2048, 3072, 1792 (128, 192, 112 ms) with
      High; the envelopes line up until ~0.4 s after the word's end, then micAsr jumps ahead by 100-140 ms; follow-ups
      (no replay) lost nothing.  The capture thread did RNNoise's warm-up (1 s of the ring) and the replay (from 100 ms
      ahead of the word: mww's begin = end - 1 s, plus the tail) in one block: ~2.1-2.6 s of audio at 1.8 ms a 10 ms
      frame (the Dot's 2755 ms for 15.1 s) = ~0.4 s, past what the mixer queues behind `MixerGetBufRec` (unknown, issue
      #77 said so: by this ~0.25-0.3 s), which drops the rest.  Now (`tx_pump`): with a local wake word every sample
      for the pipeline goes from the ring through one cursor (`tx_pos`; the warm-up `warm_pos`/`warm_end` first,
      `mic_begin` sets it), as far as a token bucket of the capture thread's time allows (half of each block's time,
      `TX_BURST_NS` 50 ms banked, measured by the monotonic clock: the mixer drains by it); the rest in the next blocks,
      the live stream behind it in the ring (4 s).  On the Dot 2 that is 2.75 times real time, ~1.5 s to catch up
      ("mic: the ring's audio caught up with the live stream after N ms"); pieces of 1024 from the stream's start as
      before (the share stops between pieces only), so a PC sends what it did; without noise reduction no share (cheap,
      all at once as before: a held-up CI runner split no replay); the debt no deeper than a burst (a blocking TCP
      write is no work to pay back); past `TX_FAR` 3 s behind (a request starts up to ~2.6 s behind) the whole
      block's time, said once a run; the pump stops at micend's end.  -w remote (no ring) as before.  Any
      block the capture thread took 100 ms or more for is said (`CAP_HELD_MS`, a line a second: "capture: a block took
      N ms to handle"); the mixer says nothing when it drops.  Test: fake_ha_esphome_timers.py with
      `HASSMIC_FAKE_DENOISE_US=1800` (the Dot 2's cost slept per frame) and the wake word in the request: 326 ms in
      one block before, under 150 after.  Open (device): the line on the reporter's Dot 2 and micRaw - micAsr again;
      how long the catch-up takes there; the mixer's queue depth.
- [x] Wake word turns that hear nothing (2026-10-19, GitHub issue #48; two Dot 2 on 2026.10.17.151309: 4
      `stt-no-text-recognized` in 5 days, each with `anim_start_error_short`).  That code (HA's STT returned no text)
      now goes to `core_no_speech`: the run ends as after RUN_END, no error ring, whoever started it (wake word,
      button, follow-up); ESPHome and Wyoming (its `error` event's `code`).  Other errors keep `core_error`.
      Event entity "Wake word" (`wake_word`, KEY_WAKE, feature setting `wake_events`, off by default, exported), types
      `detected` (on_wake past the keyword filter, the Drop In check and "stop"; core_remote_wake for -w remote),
      `near_miss` (Pryon's detectionType 0 through `wake_near_miss` -> main.c `on_near_miss`, same keyword filter;
      microWakeWord has none), `answered_elsewhere` (local round lost in arb_decide, or HA's
      `duplicate_wake_up_detected`), `no_speech` (run_wake: the run started from a wake word, set in pipeline_start
      for `from != 0` and in core_remote_wake).  None while muted.  ESPHome events carry no attributes, so no keyword
      or score (the issue asked for them; a sensor for the score was declined).  PC: SIGTTOU stands in for a near
      miss.  Tests: fake_ha_esphome_buttons.py (no error ring on no text, the ring on another error; the entity
      listed only when on; detected + no_speech, detected + answered_elsewhere, near_miss; no event after the button
      or a follow-up).  Open (device): near misses per day on a Dot with TV and music (how noisy the event is); the
      false-wake count for the microWakeWord comparison above can come from these events.  Not done: the issue's
      "keep wake clips" (audio around each wake for download).
- [x] Wake word or button without Home Assistant (2026-11-01; during an HA restart or a lost link the Echo cannot be
      told from a deaf one, and boot.log has nothing to say why).  `trigger` did nothing when
      `!connected || !satellite_running`: no sound, no ring, no line.  Now, when not muted, set up (`oobe` 0), IDLE, no
      ringing timer and no Drop In (`error_shows`): the error ring
      (`anim_start_error_short`, as `core_error`) and `wake word|button: no Home Assistant link, nothing started`
      (a client linked, no voice assistant running: says so; it need not be HA).  Unlike #48's no-speech case something failed that
      the ring helps with.  With arbitration an Echo that cannot answer does not claim (`wake_heard`'s `can`) and
      triggers at once, so the Echo without HA shows the ring while another one answers: wanted, it is the broken
      one.  Tests: fake_ha_esphome_buttons.py (HA gone: ring + line for wake word and button; HA back: a run, no
      ring).  PC by hand: hassmic-host without a client, SIGUSR1 + KEY_HELP: two rings, two lines; not set up: none.
      Wyoming: HA's mute switch sends `pause-satellite` and keeps the link: linked and not running as before
      `run-satellite`, so `core_link_pause` marks it and no ring shows (`fake_ha.py`).  HA started with the switch on
      does not connect at all, which here reads as no link: the ring shows.
      Open: a sound as well; left out until someone asks.
- [x] Volume button step (2026-12-25, issue #425; setting `volume_button_step`, 1 to 20, default 10, exported).
      `stepped_volume` (main.c) takes the volume to the nearest multiple of the step, then one step on: with 10 what
      it did before.  For `core_volume` and, with separate volumes, a kind's own level.  Test: `part_step` in
      fake_ha_volumes.py.  Open (device): how a step under 3 points looks on a ring of 30 steps.
- [x] Even volume steps (2026-11-02, asked on an Echo Show 5: "why does the volume sound so non linear"; setting
      `even_volume`, on by default, exported).  The Show's music stream index is Android's DEFAULT_MEDIA_VOLUME_CURVE
      (dumpsys media.audio_policy: (1,-58 dB) (20,-40) (60,-17) (100,0), applied in AudioFlinger in float) over 31
      indices: hassmic's (30 v + 50) / 100 put 3-4 points on one index (45, 46, 47 -> 14), and the measured curve
      (board.c) has 46 dB under 50 and 20 above.  Now want_db(v) = -50 dB * (100 - v) / 99 (0 silent), the
      stream at board_vol_at(): the lowest point of the measured curve at least that loud (the Show's points are
      the indices played, so exact), our PCM gain for the rest (mix_gain; <= 8.8 dB on the Show, 10 on the Dot 2's
      curve at the top).  No cost: the Show's primary output is AUDIO_FORMAT_PCM_16_BIT 48 kHz stereo
      (audio_policy_configuration.xml mixPort "primary output"; dumpsys media.audio_flinger: HAL format pcm16,
      processing pcmfloat), so attenuating 16-bit before it rounds at the same floor.  For the same reason 24-bit
      Sendspin was not taken up: the output is 16-bit, MA's 24 -> 16 would only move to the Echo.  MainVolume is
      then not the volume (as with separate volumes): state/volume.music keeps it, written at the first start
      straight from MainVolume (an update keeps the number).  Echo Show 5 (2026-11-02, the update pushed): 45 kept,
      index 14 -> 11; keys 0..100 gave indices 0, 5, 8, 8, 11, 12, 15, 20, 23, 26, 30 as the curve says.  Not
      measured by ear or mic (no Dot beside it for tools/vol-curve.py).  The Dot 3's curve is still the Dot 2's.
- [ ] A volume curve of its own for every model (2026-11-06; even volume steps lean on it as separate volumes do).
      `board.volume_curve` is required now: each board.c names one, `board_vol_dot2` (volcurve.c, measured on the Dot 2)
      standing in where none is measured, and `make unit-volcurve` prints a `todo` line per such model;
      devices/README.md "Volume curve" makes it part of porting.  Measured: biscuit (2026-10-17), checkers (2026-10-27),
      laser (2026-11-28), brownie (2026-12-18, one TAS5805M unit, a PC's microphone: volcurve.c; the
      first, 2026-12-06 in its own micRaw, flattened above 50 and put even steps' 90 at mixer 50, 20 dB down, issue
      #388).
      Still the stand-in: donut, radar (mixer: a tone in micRaw per volume), crown, cronos, athena,
      cupcake (tools/vol-curve.py; cupcake through a speaker on its line out), cannoli, cheesecake.
      Laser needed a path of its own: its own micRaw is not free to mixcap and a bare mixplay never drives its speaker
      (the mixer only runs the output while hassmic itself plays), so a dev-build tone hook played a multitone on
      hassmic's TTS/Music stream and an Echo Dot 2 ~10 cm away recorded it (micRaw), volume stepped with the keypad.
      Its output plateaus from ~80 up (within ~3 dB, peaking near 90 with libasp's top-end boost), flattened to
      monotonic in board_vol_laser.
- [x] Volumes per kind of audio (GitHub issue #32: several Dot 3 and a Dot 2; one volume for media and one for the
      assistant, the wake sound on a slider of its own).  Built 2026-10-17, after two tries the owner rejected.
      First: categories linked to the main volume with offsets (replies in volume points, sounds in dB under it,
      timers with a floor on the Alarm stream), in a Features card of rows: "a wall of text", units +15 / -12 dB / 60 %
      side by side, sounds that could only be quieter than music, music not settable from the page, timers never
      under it.  Now: setting `separate_volumes`; off, one volume, as stock; on, four of their own, 0..100 each:
      music (`volume`, a setting now: the page sets the Echo's volume; the media player, Sendspin and the keys show
      it), `assistant_volume`, `sounds_volume`, `timer_volume`; HA numbers "Assistant volume", "Sounds volume",
      "Timer volume" while on.  Page: a Volume card in Sound (app.js buildVolumes): one or separate, then a slider
      per kind.  Then, asked for: each of replies, sounds and timers either its own volume or following the
      music's, some points above or below it (`<kind>_linked`, `<kind>_offset` -100..+100: music + offset, clamped
      0..100, a volume like the others; points rather than dB so the page can say what it plays at in the numbers it
      shows everywhere).  Switching keeps it where it played (linked: offset = own - music, the range reaches any
      level from any music volume; apart: own = where it played).  Exports carry the switches and offsets, not the
      own volumes (as `volume`: the room's).  Linked on the Dot 2 (2026-10-17, music 50, replies and sounds -30,
      timers own 80) against stock at that number in the same hour: replies +0.1 / -0.8 dB (two runs), media +0.1 /
      -0.4, Identify +0.4, timer blips -0.6 / -0.8; volume up during a linked reply: music 50 -> 60, white ring.
      Second review: linking on a Bluetooth speaker based on the Echo's own volume, volume.music written from
      volume_sync's tick outside the lock (fsyncs), switches applied before the rest of any file (settings.c).  Linked: its HA number is not listed (a feature setting: HA re-lists), the media player's volume and
      the keys move it with the music.  Page: per row "Own volume | Follow music", the slider then the offset, the
      line under the name "10 below the music volume: now 30 %".
      How (main.c, measured on the Dot 2, docs/re-platform.md): the mixer has MainVolume (Music, Earcon, Voip),
      TTSVolume (TTS) and AlarmVolume (Alarm); Notification, System, Ring, Telephony, Accessibility, Navigation do
      not exist there.  The curve is the same for Music, Earcon and TTS (-30 dBFS tone, within 0.5 dB), and its top
      is libasp's: its own volume (`CurrentVolume`) adds +7.6 dB at 90 and +14.5 dB at 100 to the whole output and
      follows whichever of MainVolume and TTSVolume was set last (AlarmVolume never: the Alarm stream's top end 12 dB
      under the others, which ruled it out for timers).  So both stay at the loudest of the four (`mix_target`), and
      each kind is turned down in its PCM by the curve between its volume and that one (`vol_db`, `mix_gain`):
      music, phones over Bluetooth and Drop In in the backend (`audio_music_gain`), replies too (`audio_tts_gain`),
      sounds and timers in the earcon thread.  HA's `play_media` plays on the TTS stream like announcements
      (proto_esphome.c media_start), so each start of that stream says what it carries (`core_tts_begin(...,
      media)`, `tts_kind`).  The music volume is kept in state/volume.music while separate (MainVolume is the
      loudest then); a MainVolume or TTSVolume moved by someone else is put back.  Keys: what plays, a reply (not
      media; the ring in cyan: `hassmic_assist_NN`, stock's `volume_step-NN` recoloured by ring.c, FORMAT "hassmic
      ring 3"), a ringing timer, else the music.  Bluetooth speaker with absolute volume: one volume.
      On the Dot 2 (2026-10-17), hassmic's own ESPHome client with the device key beside Home Assistant, micRaw:
      separate (music 50, replies 20, sounds 20, timers 80) against the same sounds with one volume at that number:
      replies -0.2 dB, media -0.2, Identify sound -0.1, timer ring +0.3.  The first try's mistake, measured on the
      way: with TTSVolume set last at 20 and MainVolume at 80, libasp ran at 20 and everything was 3.4 dB off.
      Volume up during an announcement: replies up, the ring cyan (003737 in i2c 0-003f/frame); idle: the music,
      white.  Tests: `tests/fake_ha_volumes.py` (HASSMIC_FAKE_MIXER: the mixer's volumes as files; the PC's backend
      logs its gains and earcons their peak).  Then Drop In calls as a fifth kind (`call_volume`, `_linked`,
      `_offset`; following the music by default, as before; `audio_call_gain` on the Voip stream; HA "Call volume"
      only with Drop In on; keys during a call move it; page row only while Drop In is on).  Voip's curve measured
      with speech instead of tones (re-platform.md): Music's shape, 6.5 dB under it at every volume (call mode, stock
      too), so `vol_db` holds for calls.  An audit of every playback path for anything still on the music volume
      found one: the media player's `announcement` flag (MediaPlayerCommandRequest field 9; HA's `tts.speak` sets it,
      API 1.10 lists MEDIA_ANNOUNCE) was ignored, so speech there played as music; now the replies' volume.  Open:
      the Dot 3's and Echo 2's curves (they use the Dot 2's).  A Bluetooth speaker with absolute volume used to
      play everything at one volume; now it is set to the loudest kind (`loudest`, `a2dp_speaker_volume`, apart from
      the phone sink's `echo_volume`), the mixer stays at full scale, the rest is turned down by the Echo's curve
      (the speaker's own is unmeasured and differs per speaker), and its own buttons move the music by as much
      (`core_speaker_volume`).  Test: HASSMIC_FAKE_SPEAKER, another "absolute <pct>" = its buttons.
      state/volume.music is read at start only while state/config says separate_volumes=on (`settings_peek`, now the
      last line of a name as loading takes it), else deleted: a hand edit or an older build after a fallback left it
      behind and the volume came back from it.
- [ ] Echo Show 5 1st gen (`checkers`, 2026-10-07; on a tester's device from 2026-10-10, installed with the guided
      setup; `docs/re-checkers.md`). Same Fire OS 6574.1 as donut,
      but a full Android device: no `mixer`, the front end (libasp) inside the audio HAL, Alexa as apps. Checked:
      `libpryon.so`/`libopus.so`/`libz.so` byte-identical to donut's; donut's `pryon_test` under qemu detects ALEXA on
      checkers' `en-US/ALEXA` (newer model layout) and `world/ALEXA`; the binder service `audiosignalprocessor` takes
      donut's LASP command numbers (`SET_LISTENING_MODE` 0x92, `REQUEST_ARBITRATION_JSON` 0x17). Built:
      `devices/checkers/` and `audio_android.c` (OpenSL ES: VOICE_RECOGNITION capture, which the HAL routes into the ASR
      pipeline, one player per stream; `make DEVICE=checkers` and `STUBS=1` byte-identical, `mkstubs.sh`). Shared:
      SYSLIBS (NDK libraries beside the stock ones), `ble.c` takes a model without a stock Bluetooth service.
      Unlock: amonet-checkers v2.0.1 (XDA; fastboot exploit over micro-USB, or the bootrom through TP30 on 2019
      units), ends in TWRP; its lk/tz are 8149's own. The thread's root `boot-root.img` is 6570's kernel and ramdisk
      (adb root, insecure props): mixed with 8149's /system, untried. Built: the same changes in 8149's own boot.img
      (`scripts/mkbootroot.py`, the XDA ramdisk edits only; PC-checked — the stock image reassembles byte for byte
      but for the header ID, which lk does not check, the XDA image boots with a foreign one; Amazon's kernel-signing
      cert page after the stock image copied over; 8149's ramdisk is a bare gzip stream, only the kernel carries
      MTK's 512-byte header — untried on a device).
      That image alone would leave adb dead (2026-10-07): with ro.secure=0 adbd setcon()s to its --root_seclabel
      u:r:su:s0 (init.usb.rc) and AOSP 7 adbd LOG(FATAL)s when refused; 8149's policy has `permissive su` but no
      `adbd su process dyntransition` (magiskpolicy --print-rules of both under qemu: 13903 rules; the XDA 6570 policy
      has `permissive adbd` and `permissive untrusted_app`). Install written (INSTALL=boot, `scripts/install-boot.sh`,
      install-system.sh hands over): boot image = 8149's + `--sepolicy` (stock policy + `sepolicy.rules`: donut
      boot-root's adb rules and our init->su rules, applied by donut's magiskpolicy32 under qemu-arm; the diff against
      stock is exactly those 13 rules) + `--no-verity` (`verify` out of fstab.mt8163); reproducible, sha256 5518117....
      Flashed in hacked fastboot after checking the system build (incremental 0013222532484) from TWRP or the OS; the
      boot partition compared first (md5: no sha256sum in toybox). Then sysinstall.sh as on donut; `otatool remount`
      clears BLKROSET when the kernel refuses (/system is its own block device here). `hassmic.rc`: firewall `on boot`,
      satellite at sys.boot_completed. `alexa-off.sh` disables ALEXA/SETUP/UPDATE_PACKAGES with pm (only what is not
      disabled; noted in alexa-disabled, which alexa-on.sh and, without hassmic.conf, boot.sh undo; stock-online keeps
      the updater off: `keep-updates`); checked against a fake pm. `lockdown.sh`: `FW_KEEP` (DHCP answers: no stock
      firewall.sh), the updater's uid from packages.list for ota-only. Recording rights settled from the firmware:
      libserviceutility.so recordingAllowed lets uid 0 through after RECORD_AUDIO and looks up a package for any other
      uid (system: "android"). `tools/sdat2img.py` (reproduces the system image, md5-checked); `mkbootroot.py --extract`,
      `--cpio`. PC-checked: the boot image build end to end with adb stubbed out (a biscuit was on adb here: the model
      guard refused it), otatool_test.sh, fake_ha_esphome.py.  Wi-Fi without the touchscreen (2026-10-10):
      `scripts/device/wifictl.dex` (tools/mkwifictl.py; reflection-only, wpa_cli-shaped answers) puts a
      WifiConfiguration in through the IWifiManager binder as root — wifi.sh's switch and wifi-join.sh's setup join
      both use it, checked end to end against a fake framework (fake_web_wifi.py, both worlds).  The first dex passed
      the firmware's dexdump but would not have loaded (dexdump checks structure, not types: int aget/sget opcodes,
      parameters read from the low registers, lit8 opcodes off by 8, java/lang/List and java/lang/io/PrintStream,
      Class.forName("int"), KeyMgmt bit 0 = NONE, the page's PSK quoted as a passphrase).  Now: a type-flow check of
      every method in mkwifictl.py, `--framework` against 8149's boot*.oat dex files (every reference and reflected
      call, KeyMgmt.WPA_PSK = 1), tests/unit/wifictl_run.py interpreting the dex against a fake WifiService (make
      unit); qemu-user cannot run the firmware's ART (dalvikvm32 dies in its start-up), so a device is the rest.
      `devices/checkers/setup.sh`: every step walks in a dry run.  Earcons (2026-10-10): sounds.c reads stock's
      sounds straight out of the apps (`board.earcon_zip`; aapt stores audio uncompressed), 12 of 13 found
      (SpeechInteractionManager's shrunk names mapped through its resources.arsc), all decoding at 48 kHz from the
      unpacked firmware in make unit; no setup beacon anywhere.  First device (a tester's, 2026-10-10): 8149's boot
      image with our ramdisk changes boots, but 8149's adbd is a user build and never stays root (ro.secure=0,
      service.adb.root=1, oem flags 61 all tried); with the XDA image's adbd (mkbootroot.py --adbd) adb is root in
      u:r:su:s0.  kaeru 2.0.0 leaves the RTC fastboot flag set: fastboot continue, not reboot.  Rebased on main
      (2026-10-13), its per-model additions brought over: speaker gain on the RT5616's line out (`OUT Playback
      Volume` 0..39, 1.5 dB a step, stock 29 = -3 dB; read from the kernel's soc_mixer_control and TLV and the HAL's
      audio_device.xml; `speaker_gain_db` for steps that are not a whole dB, spkgain_test +8), the wake sound
      removal's start signal from the OpenSL ES earcon player (`audio_earcon_started` after the first Enqueue), the
      volume-key chord under main's buttons (steps on release, a pair no step and no event; buttons_test updated),
      no light ring animations without `/system/etc/led-resources`.  Bluetooth speaker (2026-10-13, on the tester's Echo
      with a PC as the speaker): the firmware's own A2DP HAL behind AudioPolicy (`media.audio_policy` 1/2,
      setDeviceConnectionState through `service call` with C strings), btout.c serving the HAL's sockets as on the Dots;
      the route moves in 410–520 ms, comes back 1.6 s after audioserver is killed, players wait while it moves (a pop
      otherwise).  Light band (2026-10-13): the ring on the screen's bottom 10 px (`ring_band.c`, `ringbar.dex`: overscan + a
      SurfaceFlinger layer, both seen working), the Dots' patterns unrolled; turning it towards the talker tried and
      left out (the front end's beam events arrive through an IAudioEventListener, but only 4 of 7 beams, switching
      several times a second wherever the talker stands: docs/re-checkers.md).  Light sensor and Wi-Fi motion
      (2026-10-13): Amazon's stk3x1x driver's `als_ps/lux` (a live I2C read, the factory calibration applied; 93-94 lux
      as Android's sensor), no LED auto brightness on the band (`core_led_has_auto`); `hassmic_rcpi4m` for 32-bit ARM
      (SW_RFB_T +16/+32, `patch_text`, kernel.org 4.9.77 + IKCONFIG, arm-eabi-4.8: Amazon's Linaro GCC 6.3 is no longer
      published), hooked on the Echo, motion seen in HA.  Reading the driver's `cali_Light` or `ir` attributes changes
      the sensor (docs/re-checkers.md).  `alexa-off.sh`'s p2p wpa_cli bounded (once hung the satellite's start).
      Amazon downloads (2026-10-13): the attestation key behind the binder service `amazon.security.dha` (version 1,
      RSA-2048, PSS over the given digest, as the Dots' HAL; asked as system through `service call`), the token as
      checkers' Java MAP (com.amazon.imp, decompiled) builds its drvV1: padded n/mac, its key order, cpuid from
      /proc/cpuinfo, UTC (dha.c, `dha_jwt_test --service`).  On the Echo against amazon.de: registered, echo de-DE
      and aed de-DE downloaded and installed; whisper-static 403 "not allowlisted for device Type A4ZP7ZC4PI6TO".
      Volume curve (2026-10-27, `tools/vol-curve.py` + `slplay`, an Echo Dot 2's micRaw beside it, a loud room):
      dB under index 30: 27 -4.0, 21 -12.3, 15 -19.7, 9 -31.8, 6 -41.0, 3 -51.2, 2 -60.0; three tones within 0.5 dB,
      down and up alike, index 21 nine times within 1.8 dB; 3770 Hz wandered (11.6 dB) and is left out.  Now
      `board.volume_curve` (`volcurve.c`, unit-tested per model; NULL elsewhere = the Dot 2's).  Light ring designs on the band
      (2026-10-27): ring.c's slots on `ring_band.c`, drawn live and flattened (position p = LED p + 5, the talker's
      pair in the middle, never turned), Apply without root (`ring_designs_live`), the band's patterns as files for
      the page (`ring_stock`), the page's band drawing and designer; `hassmic_assist_NN` in cyan on the band.
      `ring_band_test.c` (with ringdesign.c), the page checked in headless Chromium on the PC build, the build on the
      tester's Show (self test, factory copy).  Smooth band (2026-11-18, an Echo Show 8 1st gen): the slots' blend is a
      smoothstep over the whole gap (was the middle 40 %, which read as twelve blocks), the patterns that are not one
      colour everywhere are drawn per pixel (`render_px`: listening's core follows the talker's level, thinking is two
      glows at 1.7 s and 2.3 s, the volume bar has a soft end), every pixel eases over 40 ms (`SMOOTH_MS`), and
      frames go out on a 60 Hz grid (was a 33 ms wait after each frame: ~30 and uneven).  Stock draws only listening,
      thinking, mic off and calls on the band (Lottie, docs/re-checkers.md): its shapes were not read, so these are
      our own; speeds, widths and the 40 ms are guesses.  `ring_band_test.c` waits for the fade (250 ms), the
      page's band drawing still matches pixel for pixel (`band_map_test.py`).  Looks right on the Show 8 (owner).
      Merged (2026-11-28) with three fixes: thinking's bright glow vanished after 4 to 6 s (`glow`'s wrap by
      `fmodf`, negative once its centre passed u + 2.5; `ring_band_test.c` now checks it after 6 s), a plugin's
      "wait" (main's, after the PR's base) drawn per pixel too (`seg_px`), and a frame woken early eases by the
      time it was, not a whole frame.  After review: the easing and the talker's loudness in time, not per frame
      (a moving band's frame counts the time it took, up to 100 ms: a Show that cannot keep 60 fades as fast; the
      loudness was tuned per frame at 30 and rose twice as fast at 60), listening's intro shows the loop's own
      picture (no step at 500 ms) and its core starts from quiet at each request, the end dark at 600 ms, the
      timer a standing wave in draw()'s phase and colours, the incoming call's pairs as draw()'s, `eased` from the
      wanted picture when a renderer starts, still patterns (mute, the volume bar) no longer drawn 60 times a
      second (and a change that comes while a still band draws is not lost: `changes`); the played-once design's
      check takes white within 0xf0 (exact white lands at ~250 ms of its 300).  Open: the 60 fps on the Show 5s
      (checkers, cronos) and the Show 8 2nd gen (athena), the CPU and the screen UI's load at twice the frames
      while listening and thinking; not measured.
      Screen UI (2026-10-14): not one frontend for everyone, a small fallback of our own and any app beside it.
      `src/ui/` (scene.c: face, music, switcher as a display list diffed per frame into one dirty rectangle; gfx.c:
      anti-aliased boxes and polygons by distance, fills inside; android.c: JNI) as libhmui.so, loaded by
      `scripts/device/screen.dex` (tools/mkscreen.py: System.load + Thread.join, 664 bytes) in one app_process that
      hassmic starts (screen.c: state kept by generation, written by one thread, so no caller ever waits on the UI).
      Probe on the Echo first: SurfaceControl by JNI 2.5 ms, a 200x200 dirty rectangle 0.48 ms drawn + 0.47 ms posted
      (ANativeWindow_lock keeps the rest of the buffer), a whole frame 3.8 ms, IActivityManager.getTasks 0.85 ms.
      Running (hassmic's child, uid system): the talking face 6 % of a core at 30 fps, the idle face 1.3 % (blinks and
      glances), the muted face 0.1 %; PSS 33 MB.  The band moved into the same process (one row a frame over the pipe,
      its own layer and the overscan): ringbar.dex's VM was 16 MB PSS more, both now 31.8 MB.  Text and images by Skia
      through JNI (TextPaint + TextUtils.ellipsize onto ALPHA_8, BitmapFactory for the artwork), apps from
      IPackageManager with labels and icons from each APK's own Resources (4 in 146 ms on the Echo), launch through
      IActivityManager.startActivityAsUser as `am start`; all 64 methods and 21 fields checked against 8149's boot
      class path (mkscreen.py --framework).  Touch read from goodix-ts beside Android (not grabbed) and turned as
      InputReader does; the layer shows only while hassmic's codeless home activity is in front, so touches land on
      it.  Seen on the Echo: face states, real Music Assistant metadata and cover, the switcher opened by an edge swipe
      (sendevent on the evdev node) and the music tile tapped; tz from HA's GetTimeResponse (field 2, POSIX) for the
      clock.  Sendspin: metadata@v1 (changes only: aiosendspin's diff_update) and artwork@v1 (one channel, album, 400
      px JPEG; fragments put together); tests/fake_screen.py against aiosendspin, tests/unit/ui_test.c (every
      incremental frame byte for byte the whole one, gestures, timings).  dexasm fix: an empty id section has offset
      0 (ART refused screen.dex, no fields).  AmazonWebView kept on the partition (the only provider in
      config_webview_packages, Chromium 118): installed and selected after a reboot; its RELRO preparation fails as
      in stock (the manifest names libwebviewchromium.so, the firmware ships libwebviewextchromium.so).  Not yet:
      a WebView app run; Back injection and the home-app relaunch on the device; a finger instead of sendevent.
      Screen UI, second round (2026-11-02, on the PC only: the tester's Show runs the Kiosk Satellite branch, not
      this): the switcher (swipe up from the band) replaced by a drawer pulled from the top edge, as Amazon's own (over
      an app: SurfaceControl.screenshot(II) of the panel as mounted, turned as touch_map turns touches, under the
      drawer; hassmic's home activity started at the pull so the next touches are ours; nothing chosen = the app
      relaunched).  The music view became Music Assistant's: Playing (Sendspin, as before, plus seek, shuffle,
      repeat), Queue, Library, Search, Speakers through MA's own API (mass.c, ws :8095, schema >= 28 token auth; MA
      2.10.8's sources read: player_id = Sendspin client id, events only after auth, imageproxy sizes 0/80/160/256/
      512/1024 and `/imageproxy/<proxy_id>`, set_members since 2.4).  src/ui split into scene/widgets/face/drawer/music
      (ui.h); the display list got a clip per item, scrollers (flings: e^(-t/325 ms), a third of the finger past the
      ends), an image cache by key and size, outlines, arcs, gradients, premultiplied icons scaled.  ui_test.c: every
      incremental frame byte for byte the full one through all views and gestures (it caught two: the picture under the
      drawer freed after its item was in the list, a scroller of a freed list); ASan/UBSan.  tools/uishot.c draws every
      view with the firmware's Roboto.  Kiosk Satellite (PR #76) and the UI: the UI's home app defaults to it, and
      kiosk_tick leaves opening it to the UI while state/screen-ui names a live pid (kiosk_test.py).  Sendspin 1.0
      metadata is a snapshot (aiosendspin 10 snapshot_update: a field left out is None), so left out = empty there,
      unchanged only in the 9.1.1 dialect; MA 2.10.8 offers the controller's volume only where the group's players
      declare it, so the Playing page's volume falls back to the API's group_volume.  On the tester's Show
      (2026-11-02, flashed): the drawer listed every launcher app (AOSP Music, two Downloads: DocumentsUI and
      FireOSDownloadProviderUi, Simple Keyboard's settings), so the drawer has no apps now and the home app is the
      page's (Screen page); a pull from Kiosk Satellite's top also refreshed it (it got the touch), so 16 rows along the
      top are overscan too (the grip) and only a pull from there opens the drawer over an app; closing it back to the
      app showed the face for up to a second (the picture freed in the frame that relaunched the app, the layer hidden
      only at the next getTasks poll), so the last frame now stays until the app is in front.  Not yet on the device:
      the rest of this round (the drawer over an app, the screenshot's orientation, a fling with a real finger, image decoding
      off the UI thread, goToSleep/wakeUp, a real MA token).
      Party tab (2026-11-29, PC only): Music Assistant's Party plugin (stable's `providers/party`, read: `party/url`
      registered with scope providers read, null while guest access is off; `party/config` its party_name, qr_text,
      anti_burn_in; the join URL `<external url|base url>/?join=<code>`, or app.music-assistant.io's with remote access;
      no event for either, so asked: at login, as the music pages open and once a minute there, every 10 s on the tab,
      at once on `providers_updated`, at most every 10 min where the command is unknown).  A sixth rail tab only while
      there is an address; the code by Nayuki's qrcodegen 1.8.0 (MIT, vendored unchanged; NOTICE's part for the Shows),
      low error correction boosted, whole pixels a module (the Show 5, 470 rows: 11 px, version 3 for a 40-byte address); "keep 1"
      holds the screen on as timers do (ring_band.c's HOLD_MS).  ui_test.c: the image module for module against
      qrcodegen and in the frame; fake_ma_api.py: the lines, nothing logged of the code, no plugin, too long;
      uishot's music_party decoded by zxing-cpp.  Not yet: a real Music Assistant with the plugin, a phone scanning
      the Show's screen.
      Music Assistant 2.11 (2026-12-18, issues #385, #387; PC only): read in its sources (server 2.11.0, models
      1.1.264): one player a device with an id of its own (`pl` + 12 hex, controllers/players/protocol_linking.py
      `_mint_player`), the Sendspin client its native protocol (tests/providers/sendspin/test_identity.py), whose
      output is `"native"` in `output_protocols`; the client id only in the new `protocols[].protocol_id`
      (`Player._protocol_infos`; a SendspinPlayer's protocol_id is its client id).  mass.c matched neither and the
      Shows had no queue ("not one of its players yet").  `outs_of` adds `protocols[]` to what `self_rank` and
      `player_put` look in; fake_ma_api.py has 2.11's layout.  On the Show 5 with Music Assistant 2.11.0 (schema
      133): its queue found (a player id 2.10 had, migrated).
      2.11's multi-channel sets (2026-12-18; providers/sendspin/multi_channel.py, aiosendspin 14.0.0, which 2.11.0
      pins): a speaker of a set has no player or protocol of its own; the set's protocol is `sendspin_mc_` + the
      group's id (43 base64url characters), and the server stores the group on each speaker with the player command
      `set_multichannel_group` where the speaker offers it, which reports it back in client/state
      (`multichannel_group`).  sendspin.c offers it on spec 1.0 sessions as aiosendspin 14's client does: paired
      ones, or any while no pairing record is held (`keeps_offered`, as `set_output_delay` now: 14's
      `_PAIRED_ONLY_PLAYER_COMMANDS`), takes a group within the spec's limits (`mc_parse`: one speaker, or as many as
      a supported format has channels), keeps it in `state/sendspin.mcgroup` and reports it to every server; mass.c's
      `is_me` takes a player whose protocols end in that id, `mass_self_changed` picks again as it comes and goes.
      aiosendspin 10.2.1 (Music Assistant 2.10.7, 2.10.8) does not know the command: one warning per player in Music
      Assistant (lenient), a strict server closes; nothing on the wire tells 2.11 from 2.10 (server/hello and
      server/activate alike), so offered always (the owner's decision); tests/sendspin_compat.py lets exactly that
      deviation through the tests' strict 10.2.1 servers.  Tests: fake_ma_sendspin.py --v14 (run.py `sendspin-14`:
      offered, stored, kept over a restart, reported to an unpaired server beside a record without the offer, both refused when it sends them all
      the same, taken away), fake_ma_api.py (the set's player this Echo's once the group came, not after).  The
      owner's set of two Dots in Music Assistant 2.11.0 (2026-12-18, the Dot 2 on this build, nothing played): the
      group written as the Dot connected again ("a speaker of the set ... now, front_right"), kept, the session up.
      Not yet: an Echo Show in a set (the Shows run mass.c; PC only).
      Open items, one list: docs/re-checkers.md "What a port needs".
- [~] Echo Show 8 1st gen (`crown`, 2026-10-13; `docs/re-crown.md`). Same platform as checkers: MT8163, Android 7.1.2,
      kernel 4.9.77, RT5616, gating latch, MT7668; Fire OS 6.5.7.0 NS6570 (6074). `libpryon.so` 2.41 (newer than the
      Show 5's; `pryon_test` loads the ALEXA model), `libasp.so` differs, `libopus`/`libz` as donut's. `devices/crown/`
      copied from checkers and adapted (speaker gain stock 30 of 0..39, no `ui_wakesound` entries, `NS6570` pins,
      absent stock apps out of `STOCK_APPS_OUT`, own kconfig; stubs byte-identical, `scripts/setup.sh crown --dry-run`
      walks every step).  Trial run from the PC on a rooted Echo (nothing installed, 2026-10-13): OpenSL ES capture,
      wake word "alexa" detected, volume keys, mic mute latch, band 1280 x 10, speaker gain read.  The install (`INSTALL=boot`, boot image from
      the NS6570 `boot.img`; the unlock's `boot-root.img` is NS6571's): done since (below).  The guided setup on a real
      Echo Show 8: tried by the port's author.
      Closed (2026-10-14, docs/re-crown.md "Bluetooth, wake sound, extra apps"): Bluetooth works after the install (proxy,
      GATT, A2DP ready); the wake sound is not in this firmware (`ban_ui_wakesound`, `ban_ui_endpointing` are empty files),
      the built-in tone stays; MODEL_NUMBER C7H6N3; crown's extra apps classified (none runs or crashes: left as they are).
      DHA version 2 (2026-10-14): the service's drvV3 (Java MAP, `dha.c` `jwt_java_v3`) works against the real Amazon: models downloaded and installed on a Show 8. Wi-Fi motion (2026-10-14): seen in HA's sensor after a warm-up of the per-kind levels (the first readings only set them); checkers' driver layout byte for byte (hook +0x64, SW_RFB_T +16/+32), so `hassmic_rcpi4m`
      builds unchanged (`make kernel-tools DEVICE=crown`); loaded by hand on the Show 8: hooked, frames counted (KIND 0x14009).
      Not yet seen through `main.sh` and HA's sensor.
      Boot time (2026-10-14, Show 8): hassmic up 64 s after the kernel started, 90-120 s from the plug. `alexa-off.sh` took
      36 s of it (a `pm list packages <name>` per absent package, 1.4 s each under the boot load); one listing makes it
      17 s, hassmic up at 40 s (tried on the Show 8; not in this port, its own change). The 22 s of Android's own boot and
      the bootloader remain.
      Installed and verified on a real Show 8 (2026-10-14): voice question answered, buttons, ESPHome entities, volume
      and mute keys, the band during a command and a reply. Found: the mute latch comes up on after power-on and lets go
      by itself 20-80 s later (12 s 0, 16 s 2, 17 s 1, released 36 s in one boot, 50 s and 83 s in two): hassmic up
      at 40-64 s caught it and played "mics off" -> `mute_latch(1, 0)` shows it quietly.  No wake sound was heard: the
      output's open takes ~170 ms plus the amplifier (logcat, AudioALSAPlaybackHandlerNormal), the blip is 120 ms ->
      `audio_android.c` lead-in of 350 ms after 2.5 s without audio (`COLD_MS`, now `board.cold_lead_ms`); the blip after it to be
      confirmed by ear (a longer sound of our own was heard after it, 2026-10-15).  2026-10-17: the lead-in
      reached earsup as part of the echo delay (85 ms + 350 > `D_MAX` 400 ms): `audio_earcon_started(lead_ms)` moves its
      start past it.
      Screen UI (2026-11-03, PC only): `SCREEN` in device.mk; the JNI table found on NS6570's boot class path as is;
      1280 x 800 at rotation 1 (`user_rotation`; `ro.sf.hwrotation` 90 only MediaTek's hwcomposer and magd read, below
      Android: the band laid out by DisplayInfo was right), FocalTech touch; the layout
      drawn at 1280 x 774 by uishot (docs/re-crown.md "Screen UI").  Not yet on the Echo.
- [~] Echo Show: speech on screen (2026-11-03, PR #104 by taucher4000).  What was said, the reply and the timers, as
      stock's Alexa screens and Kiosk Satellite show them.  The PR's first form drew with stb_truetype in hassmic and
      showed it through a second ringbar.dex in a text mode, one layer over the screen UI's (drawer and music under the
      shade), whole frames through the pipe (1.8 MB on the Show 5, 20 a second while a ringing timer pulsed, about
      36 MB/s).  Moved into the screen UI (2026-11-08): `src/ui/words.c` on a fourth layer of the UI process
      (`hassmic-words`, TRANSLUCENT, between the UI's and the band's, hidden while the drawer is out), the platform's
      text (Skia, the system font, every script it covers), drawn on a change only (a running timer once a second),
      fades and the pulse by `SurfaceControl.setAlpha` (on every Show's boot class path, `make unit-screen`); hassmic
      tells it lines (`wo`, `wh`, `wr`, `ws`, `tl`); the timers are the core's own list.  Seen by the PR on the first
      cronos (2026-11-03): a strip of 55 % at the bottom with the reply at 15 % of it was small and cut short with the
      screen black above it -> the whole layer, the reply 14 % of its height down to 7.5 %, as many lines as fit, in
      the middle; "stop" showed after stop_ends_listening had ended the run -> the transcript goes to the screen only
      after `core_transcript`, and `stop_word` clears what it ended.  Checked on the PC: `ui_test` (fades, hold, the
      drawer, timers by the second, the pulse by alpha only, a reply too long, broken UTF-8, under ASan/UBSan),
      `tests/fake_screen_words.py`, `build/uishot`.  Open: the moved form not yet on an Echo.
- [~] Echo Show: clock when idle, and the screen's timeout (2026-11-11).  Asked for: the time across the whole screen
      where it went dark, the face as before until then.  A first form (the clock in place of the idle face at once)
      was not that.  Setting `screen_sleep_minutes` ("Screen sleeps after", 5, 0 never): the timeout in place of
      `TIMEOUT_MS`, mic off and Do not disturb at most stock's minute.  Setting `screen_clock` ("Clock when idle",
      off): with it on and our own face in front (the UI's `front 1`, `scene.c` `front_tell`: no music page, drawer
      or setup screen, each of which would otherwise never go dark; a request, a call, a ringing timer keep it, or
      each would flip the timeout, a `settings put` VM each way), `ring_band.c` holds the screen on (`INT_MAX`, AOSP
      Settings' never; when it lets go, a userActivity if `isInteractive`: PowerManager counted from the last one,
      maybe an hour back; the UI's count restarts as it takes over: no frames behind an app counted it) and the UI counts the same timeout itself (`scene_active`: a touch,
      a pattern coming on, the volume, mute, Do not disturb, music starting (not its stop: a new Sendspin session says "stopped" again), the music view, the drawer, an app in front;
      the face while it is not waiting), then `face.c` `big_clock`: the digits at 0.56 of the height (0.48 with the
      music's bar), sized on "88:88", the date under them, mic off and Do not disturb on a line, one hit over all of
      it (`A_WAKE`: the waking touch does nothing else).  An app or the music page in front: dark after the timeout as
      before (the clock is the face's).  Told as `ck <on> <min>` beside `wo`.  Cost: `ui_test` counts 0 frames in 20 s on the clock
      against 117 for the idle face.  Checked on the PC: `ui_test` under ASan/UBSan (the face at half the timeout, the
      clock after it, no frames between minutes, a touch wakes and sends nothing, a request, mic off, a ringing timer
      with its Stop, 0 minutes, off again), `fake_screen_words.py` (`ck`, held on only with `front 1`, an app: as
      before, 0: never), `fake_screen.py`, `fake_web.py`, `build/uishot`.  Seen on an Echo Show 5 (checkers, 2026-11-12, 1 min, mic
      off): held on with the face, the clock a minute later (time, date, "Microphone off"), a touch on it the face; Kiosk
      Satellite over it: said in the log, 60 s, userActivity then (`mLastUserActivityTime` 5 s ago); back on the face
      the clock 59.3 s later, not at once; the drawer 60 s while out, held again closed; a paused music page dark 60 s
      after the last touch.  `service call power 12` answers `00000000 00000001` / `00000000` there, and a
      userActivity leaves a dark screen asleep.
- [~] Echo Show: the date's language apart from the one spoken (2026-12-30, issue #496, PR #501).  Setting
      `date_language` ("Date language", Screen > When idle; auto = as `speech_language`): screen.c's `lg` takes it
      before `core_speech_language`; the aligner never reads it.  Its choices are lang.c's languages: no Japanese (no
      kanji in Roboto).  Why: Portuguese has no aligner sounds (build.sh: MFA's model is a 2.0 one), and the reporter's
      "Alexa" is found with Spanish ones (3 recordings: -90 to +100 ms of Pryon's end, with English ones about
      -1170 ms), so "Language you speak" stood on Spanish and the date with it.  Checked on the PC:
      `fake_screen_words.py`.  Open: seen on an Echo; whether Spanish sounds should be Portuguese's default (more
      voices needed).
- [~] Echo Show: the idle screen by Wi-Fi motion (2026-11-15, asked for: idle only after X minutes without motion,
      the screen on again when someone moves).  Settings `screen_motion_keep` ("Motion keeps the screen on") and
      `screen_motion_wake` ("Motion wakes the screen"), both off, in screen.c, listed where `wifimotion_present`, the
      page's rows only while `wifi_motion` is on (HELP `when` on plain rows now: `settingRow`).  `ring_band.c` reads
      `screen_motion()` once a second (Wi-Fi motion on and moving; a change goes to the UI as `mo <moving> <keep>
      <wake>`, its own generation: a `ck` would count as the settings changing and end the clock): motion starting
      wakes a screen that is not on (`isInteractive` != 1, `screen_wake`); while it lasts a userActivity every 10 s
      and one as it ends, so PowerManager's timeout counts from the sensor's end (30 s after the last movement); not
      while the timeout is the UI's (the clock), nor in Do not disturb.  The UI (`scene.c` `mo`, `face.c`
      `motion_holds`): with "keeps" no clock while it moves and the count from its end; motion starting under the
      clock ends it only with "wakes" (else `mo_skip`: that motion holds nothing until it stops or anything else
      happens, `scene_active`: a touch, the drawer, a request, an app; "under the clock" only where the clock shows,
      not under an app past the timeout); neither in Do not disturb (`s->dnd`, also with the mic off, where
      `face_mode` says M_MUTE).  The band's checks go on once a second while no renderer comes up (that wait was 30 s
      at a time: a motion wake that late), and the old height back after a failed one starts its renderer anew (it
      was left without one).  Checked on the PC: `ui_test` (keeps without wakes under the clock, wakes, held past
      twice the timeout, the count from the end, wakes alone, Do not disturb, a touch on the clock under such motion,
      motion under an app past the timeout, mic off with Do not disturb), `unit-ring_band` (wake, hold, the end's activity, Do not disturb, keeps alone, no
      renderer), `fake_screen_words.py` (off by default, `mo` told, the band's wake and hold from a wobbling fake
      RX_STAT, the timeout from its end, Do not disturb, Wi-Fi motion off), `fake_screen.py`, `fake_web.py`,
      `fake_ha_esphome_features.py`.  Seen on the contributor's Echo Show 5 2nd gen (PR #190, 2026-11-15): on about
      a second after walking in, held while moving, dark about a minute after leaving ("Screen sleeps after" not
      stated).  Open: our own Shows.
      Follow-ups (2026-11-25, review of the merged PR): the poller started only with Home Assistant's first ESPHome
      link (`proto_esphome.c` `serve`), so under Wyoming the switches did nothing and the UI heard motion only at the
      band's next look; `wifimotion_start` now takes up to 4 listeners and `main.c` starts it with the screen's
      (`motion_screen` -> `screen_motion`) wherever there is a screen, whatever the protocol.  The drawer's Screen
      off wins over "wakes": the UI says `slept 1` with it and `slept 0` once the screen is on again however it came on
      (`scene_screen`), screen.c's `screen_slept` (forgotten with a new UI, nothing once the UI was given up), the
      band leaves such a screen dark.  The page: a `when` row changed while its page is hidden marks that page's flow
      to be placed anew when it shows (`reflow` places cards once per column count).  Checked: `ui_test` (`slept`
      both ways, nothing for a screen out otherwise), `unit-ring_band` (slept: no wake; after: the wake),
      `fake_screen_words.py` (the UI's `slept` end to end; an Echo under Wyoming whose UI hears the motion; that check
      fails with main.c's start taken out: the harness's own probe of the ESPHome port started the poller).
- [~] The Echo's own words in more languages, Romanian first (2026-11-11).  `speech_language` lists every language of
      `bt_langs` (it, pt, nl, sv, da, nb, fi, pl) and ro, stored by name; `speech_locale` maps them and their zones
      (Brazil's before "America/"); the aligner (no MFA model for them in build.sh) skips them, the page's as the
      zone's (`speech_locale` `aligner`, `align_lang`), and goes on as before they were listed: issue #176, Brazil's
      zones had lost "America/"'s en-US, and alexa-pt-BR (own locale pt-BR, no `.wa` either) was left with no
      aligner.  Zones match by whole name or folder, not prefix: "America/Bahia" caught America/Bahia_Banderas,
      `tz_lookup`'s pick for CST6 (Mexico, Central America, Saskatchewan).  The zone's name from HA's POSIX rule alone was
      `tz_lookup`'s first of that rule unless the set one had it (CET: Europe/Amsterdam, EET: Europe/Athens,
      GMT/BST: Europe/Guernsey, `<-03>3`: America/Araguaina for Argentina, Uruguay, Paraguay, the Guianas; `<-04>4`:
      America/Boa_Vista for Venezuela, Bolivia, Guyana; WET: Europe/Lisbon for the Canaries): a Dutch date in Germany.
      And `speech_locale` read `state/timezone`, which root's `tz_set` takes away within 10 s: on an Echo the zone
      reached the language only in that window (Dot 2, 2026-11-18: no `state/timezone`, `persist.sys.timezone`
      Europe/Amsterdam, `persist.puffin.locale` de-DE).  Now: the country of Home Assistant's home location
      (`zone.home` latitude/longitude, readable by any device; `geo.c` on Natural Earth's 1:10m borders cut to 363 kB by
      `tools/geo/build.py`: land borders and enclaves ~500 m, remote coasts ~10 km; self-check against the full
      borders: 1500/1500 random European points, of 1500 points 0.5-6 km from a land border 1481 right, 19 with the
      right one named within 3 km, 0 wrong; ~10 ms on a Dot 2), within 3 km of a border or without a location the Wi-Fi's country
      (`apcountry.c`, nl80211 GET_SCAN dump as the daemon's user: the Dot 2's AP "DE" in 0.6 ms), picks the zone of
      that country in zone.tab, and `state/zone` keeps how it was found; the language takes only a country's or a kept
      zone, never a guess (nor the guess's own zone set by an older hassmic).  `tests/unit/tz_ref.py` (every zone.tab
      country and rule), `geo_ref.py` (geo.c = geo.py, 66 places), `apcountry_test.c` (ASan/UBSan),
      `fake_ha_esphome_timers.py` (Cologne + Wi-Fi NL: Europe/Berlin; Herzogenrath: NL's; none: kept; the page).
      Open: the other models' Wi-Fi drivers not tried for IEs in cfg80211's scan results (only matters near borders
      or without a location).  `core_speech_language` -> screen.c `lg` -> `src/ui/lang.c`
      `ui_date`: day and month names per language (bionic's strftime is C locale only), English for none or one not
      known, Japanese left out (no kanji in Roboto).  `bt_langs` has ro.  `core_transcript` compares folded (`fold`:
      U+00C0..U+017F and ș ț without marks, lower case, no hyphens): "Închide" was never lower-cased, and the old
      byte-wise strip of ¡ ¿ cut á (C3 A1) in two; stops + "oprește", hang-ups + "închide (apelul|Drop In)", "termină
      apelul", "încheie apelul".  Blueprint: ro sentences and replies.  Checked on the PC: `ui_test` (each language's
      date, cut at the end, `lg`), `fake_screen_words.py` (`lg`), `fake_ha_dropin.py` ("Închide apelul!"),
      `blueprint_dropin.py` (ro-RO).  Open: seen on an Echo; the page and the screen's other words stay English.
      Spanish-speaking America (2026-11-21): once the country came from HA's home location, an Echo in Buenos Aires
      had its real zone, America/Argentina/Buenos_Aires, and that fell into "America/": an "Alexa" said in Spanish
      aligned with English sounds (before, America/Araguaina had given pt-BR, skipped, and the word's own es-MX by
      luck; a Dot 3 there, 2026-11-20: `alexa-es-MX aligned by .../alexa-es-MX.wa`).  `speech_locale` now names
      Argentina (its folder), Bolivia, Chile, Colombia, Costa Rica, Cuba, the Dominican Republic, Ecuador, El
      Salvador, Guatemala, Honduras, Nicaragua, Panama, Paraguay, Peru, Uruguay and Venezuela: es-MX, Latin American
      Spanish (seseo; the aligner has only es-MX and es-ES).  Over every zone of tzdata 35 change, all of these (13
      Argentina's); Spanish picked on the page there takes es-MX too (the zone's variety).  `fake_ha_wakealign.py`
      (Buenos Aires on Automatic, Madrid and Bogota with es picked) and `fake_screen_words.py` (Buenos Aires: lg es)
      fail on the code before.  The review (2026-11-29) added what still fell into "America/" or nowhere: every
      other zone.tab line of those countries and Mexico (Mazatlan, Hermosillo, Bahia_Banderas, Matamoros, Ojinaga,
      Ciudad_Juarez; Chile's Coyhaique, tzdata 2025b), Puerto Rico (Spanish at home for most), the old names linked to
      them (America/Buenos_Aires, Cordoba, ..., Ensenada, Santa_Isabel, Mexico/: a zone set on the Echo is kept by
      its name), and Spain's Africa/Ceuta (es-ES, missing since the table began).  `fake_screen_words.py`:
      Bahia_Banderas is now Mexico's es (still never Brazil's pt by prefix), America/Chicago the "America/" case.
- [~] Echo Show 5 2nd gen (`cronos`, 2026-10-26; `docs/re-cronos.md`).  checkers' platform and its pinned build: Fire OS
      6574.1 NS65741/8149 (same `ro.build.version.incremental`, cronos' own image), kernel 4.9.77 (20 config lines from
      checkers', 74 from crown's), `libpryon.so` byte-identical to checkers', stubs identical in symbols and order,
      `STOCK_APPS_OUT` all present but two.  Differs: mute button `gpio-privacy` (athena's driver, toggle 1000 ms), and
      the speaker amplifier by board revision (RT5616E / RT5616 `OUT Playback Volume` 29, TAS5805M `Master TAS5805m
      Playback Volume A` 110, MAX98396): `board.speaker_gain_alt`, `spkgain.c` takes the first control on the card;
      MAX98396: `Speaker Volume A` 0..17 = +4..+21 dB (the kernel's TLV), stock 8, capped at +6 dB.  Checked on the PC: `sounds_test` decodes all twelve earcons from its APKs,
      `mkbootroot.py --check` and the patched image (adb tcp line, chime, verify out), the Wi-Fi driver's hook site
      (+0x64).  The XDA zips are pinned since (amonet's lk/tz are 8149's;
      the boot-root zip's adbd is checkers'), and the device answered the rest:
      Installed on a real cronos with the guided setup from a Raspberry Pi 4 (2026-10-26): amonet v2.0.1 (its x86_64
      fastboot under qemu-user), system 8149 written, root boot image, build, lockdown, Wi-Fi, install; hassmic up, IP by
      DHCP.  Seen: `gpio-privacy-state`/`-button` (mute pressed and released), volume keys, the band 960 x 10, `als_ps/lux`
      (250 lux), wake word engine loaded; the XDA boot-root's adbd is checkers'.  Fixed on the way: `wifi-join.sh` as
      root could not update a network the stock update had saved (as system now), the speaker amp is a MAX98396
      (added), the udev rules lacked the Shows' fastboot id.  Found, fixed for every model since (issue #45): Ubuntu 26.04
      refuses `unshare --user` (qrun.sh), qemu-arm on a non-x86_64 PC, the udev rules over ssh.  The lk (`20240709`) is 8149's and does not change with stock updates.
      Home Assistant adopted it and works (the tester).  Screen UI (2026-11-03): `SCREEN` in device.mk, libhmui.so in its
      build and bundle; the JNI table found on cronos' own boot class path (`make unit-screen` checks every model with
      `SCREEN` against its unpacked firmware; framework.jar is checkers' byte for byte), display and touch as checkers'
      (960 x 480, rotation 1, goodix-ts).  On the Echo (2026-11-04, issue #122 below): the face, the clock and the
      drawer handle, once its library loaded.  Not yet: the speaker gain by ear, Wi-Fi motion, DHA version / Download
      from Amazon, Bluetooth, the rest of the screen UI (touches, drawer, music).
- [~] Echo Show 8 2nd gen (`athena`, 2026-10-14; `docs/re-athena.md`).  A different platform from crown: MT8183, Android 9
      (Treble, enforcing SELinux, policy in `/vendor/etc/selinux/precompiled_sepolicy`), kernel 4.4.146, Fire OS 7574.1
      (PS75741.7080N; build 7077's probe libraries are byte-identical).  Rooted by saiyaku-athena's zip (system and vendor
      patched in place, dm-verity off), so `INSTALL=running`: `install-system.sh` writes `/system/hassmic`, the rc, the home
      APK, moves `STOCK_APPS_OUT` aside, and patches the vendor policy with `sepolicy.rules` (the unlock's `magiskpolicy32`
      on the Echo; `sysinstall.sh` `SEPOLICY_FILE`, `/vendor` remounted by `otatool` only when the policy is written).
      `devices/athena/` from crown's; stubs byte-identical, `scripts/setup.sh athena --dry-run` walks the steps,
      `sounds_athena` decodes every earcon (athena has the wake sound, `res/7E.mp3`, crown does not).  Installed on a real
      Echo: boot_completed ~17 s, hassmic up at 22 s, self test passed, "Alexa" detected, volume keys and the mute latch
      grabbed, Bluetooth up once `bluetooth-1-0` is stopped (`/dev/stpbt` is single-open: "mode is 3"), the band drawn.
      Found and fixed: Android 9 has no `SurfaceControl` constructor (`ringbar.dex` takes `builder` from `ring_band.c` when
      SDK >= 26, one dex for every model) and the Java `SurfaceControl` must stay reachable (its finalizer released the
      layer every ~55 s).  On checkers and crown the new `ringbar.dex` and `wifictl.dex` have passed the PC runs
      (`ringbar_run.py`, `wifictl_run.py`) and `--framework` on checkers 8149 only, not yet a device.
      The libc's `accept()`, `accept4()` and `connect()` failed with EBADF (a bare `socket/bind/listen/accept` program shows
      it; the raw system call works): every listener ended and Home Assistant could not connect.  Cause (2026-10-15): netd's
      fwmarkd, which the libc asks to mark the socket, was denied `read write` on sockets of the `su` domain; `sepolicy.rules`
      allows it.  (The first builds made the system calls themselves, `netio.h`; taken out, the rule is the fix: not run on the Echo yet.)
      Home Assistant adopts it and a voice round trip works (wake, transcript, spoken reply).  `ota-push.sh` works (pushed,
      self test, factory copy; `sysinstall.sh factory` skips the `oat/` directory ART leaves beside a dex).
      Wi-Fi: `wifictl.dex` knows Android 9's `IWifiManager` (package name argument, `ParceledListSlice`), run as uid
      system by `wifi.sh` (`WIFICTL_USER`): status, scan, join of the current network and of a made-up one, and the settings
      page's switch tested on the Echo (`docs/re-athena.md` "Wi-Fi").  "Download from Amazon" works (`fireosdhaservice`
      answers as crown's DHA v2, `dha.c` tries both names; the Echo's network must let it reach api.amazon.<site>,
      api.amazonalexa.com and CloudFront).  Phone Bluetooth audio works (the spoken "Connected to X" needs the ESPHome option
      "Allow the device to perform Home Assistant actions").
      Sendspin works: Music Assistant 2.10.6 plays an Icecast stream (FLAC, sync within +-4 ms of the server's clock, 3.7 MB
      queued); its OpenSubsonic provider fails with `'albumInfo'` before it sends anything (Music Assistant's, not ours).
      Volume: `IAudioService`'s transaction numbers are 7 (setStreamVolume) and 14 (getStreamMaxVolume) on Android 9
      (`audio_android.c` by `ro.build.version.sdk`).
      Lux: raw channels converted as stock's virtual_als (`lux.h`, within ~10 % in steady light; a lamp held close jumped
      100 - 66000 - 7000 - 2000 lx: gain/integration change between reads or saturation, to look into).
      Speaker: the TAS5805m's digital volume (control 84, 0..158, 100 at boot, no dB table).  Listened to with music at full
      volume: 115, 120 and 122 clean on a radio stream, 130 distorted, a rap track's bass clipped at 122, so
      `speaker_gain_limit` 118 and `speaker_gain_steps` 2 (0.5 dB assumed) = up to +9 dB.  The audio HAL did not rewrite it
      after a voice reply or at a change of the setting.  Sounds (updated 2026-11-29): the ~575-635 ms delay before the
      first callback was not the TAS5805m unmute (which wakes from deep sleep in ~60 ms and unmutes in ~78 ms;
      `AudioALSAStreamOut::open()` finishes at ~103 ms), but OpenSL ES defaulting to `AUDIO_OUTPUT_FLAG_FAST` and
      `AudioTrack` blocking ~633 ms waiting for `SchedulingPolicyService` priority boost (`avc: denied { setsched }`
      from `system_server` to `su`) on every `s_open()` (cold or warm).  `SL_ANDROID_PERFORMANCE_NONE` in
      `audio_android.c` and `slplay.c` drops first-callback latency to 4 ms cold / 13 ms warm (and works over OTA);
      `devices/athena/sepolicy.rules` also grants `setsched`.  Measured acoustically with `tools/cold-lead.py`
      (2026-12-04, USB mic, 4/8/15/30 s waits after TAS5805m deep sleep): 0 ms lead-in lost 4/2/0/0 ms (`dmesg`:
      TAS5805m unmutes ~89 ms before `mtk_pcm_I2S0dl1_start`), and cold HAL open takes 93-110 ms (+ 85 ms = ~195 ms,
      under `earsup.c`'s 400 ms `D_MAX`), so `board.cold_lead_ms = -1` drops the 350 ms silence lead-in too.
      Mute button: `gpio-privacy` reports the latch 1.23/1.29 s after a press that mutes, 0.28 s unmuting
      (`enable-gpio-toggle-duration` 1000 ms); `board.privacy_button` (`gpio-privacy-button`, not grabbed) shows the press at
      once, the latch confirms it within `privacy_settle_ms` (2000) or it is taken back (`buttons_privacy_test`).
      Wi-Fi motion (2026-10-16): `wlan_mt76x3_sdio.ko` has gen4m's RX path, so `hassmic_rcpi4m` with its 32-bit defaults
      (hook +0x68); no `patch_text` and read-only module text: `set_memory_rw` + `stop_machine`; `devices/athena/Module.symvers`
      for `CONFIG_MODVERSIONS`.  RCPI 120 unicast (0x14009), 129 broadcasts; the sensor switched on as someone walked past.
      **Open:** lux flicker under a close lamp; not confirmed on the Echo: Improv, factory reset, `--uninstall`, the
      update check, the build without the `netio.h` system calls (the rule alone), the screen UI.
      Screen UI (2026-11-03, PC only): `SCREEN` in device.mk, libhmui.so and screen.dex in `install-system.sh` too.
      `tools/dexasm.py` reads Android 9's boot classes (compact dex in vdex 019, the shared data section, hidden API bits
      off the access flags), so `--framework` works on athena: wifictl.dex and ringbar.dex resolve there (was checked by
      hand once, 2026-10-20), and `make unit` checks every dex against every model's unpacked firmware that runs it.
      android.c's JNI table differs in two: `SurfaceControl.Builder` for the constructor (SDK 26 on), `getTasks(int)`
      (28 on), as `JV`/`CV` entries resolved by `ro.build.version.sdk` (mkscreen.py checks each firmware for what its SDK
      resolves).  Display and touch go by DisplayInfo (`ro.sf.hwrotation` 90 read only by a capture tool; the
      hwcomposer reads `ro.vendor.sf.hwrotation`, unset).  Not yet on the Echo.
      Other builds (PR #98, 2026-11-03): PS75741.7082N (build 0036274154116) has 7080's six `PROBE_FILES` byte for
      byte; PS75751.7806N (a new line, still Android 9) differs in `libpryon.so` and `libaudioflinger.so` by build id
      only (exported symbols the same, `codebuild` paths of a rebuild); on it boot, wake word, voice assistant start
      and Kiosk Satellite worked (baudneo, 2026-11-01).  So `firmware_ok` (`scripts/lib/device.sh`) takes the probe's
      verdict instead of the build id, wherever the install flashes nothing build-bound (`INSTALL` twrp-ab, running;
      `boot` keeps the pinned build, its boot.img is that build's); athena, with no firmware step, asks where it
      differs (`device_check_firmware`; the setup asks itself in `firmware_accept`: under `task` a question on
      `/dev/tty` waited unseen).  `tests/unit/firmware_test.sh` runs the real probe.sh against a stand-in adb.
- [x] Echo Input (`cupcake`, 2026-10-28; `docs/re-cupcake.md`), worked out from the firmware (NS6575/8338), installed
      and running on one Echo Input (2026-10-29).  donut's platform
      (MT8516, arm64 kernel 4.4.22+, A/B, `/sepolicy` on system, kamakiri + TWRP in swdl) with checkers' software
      (framework, Alexa as apps, WifiService, the front end in the audio HAL: `audio_android.c`; the HAL's source ->
      pipeline map is checkers', VOICE_RECOGNITION = ASR).  `INSTALL=twrp-ab` with the new `ANDROID=1` (was implied by
      `INSTALL=boot|running` in wifi.sh, wifi-join.sh, deploy.sh, bundle.sh, install-system.sh; the Shows set it now).
      Checked on the PC: libpryon (own build, same symbols) detects ALEXA on its en-US model under qemu as checkers'
      does; wifictl.dex resolves against its framework; IAudioService/IPowerManager codes as checkers'; the Wi-Fi
      driver's hook (+0x50) and module ABI as donut's (`hassmic_rcpi4m` builds with donut's fragment); donut's
      boot-root finds what it patches (cmdline `veritykeyid`, adbd's autoroot site at 0x19bf4); stubs byte-identical;
      `scripts/setup.sh cupcake --dry-run`.  One LP5562 LED for the 12-LED animations: `board.ring_leds` 1 (no turned
      copies, no LED layers: 622 files), and ring.c puts listening's names into the layer that lists `active-start`
      (layer 3 here; 4 on the Dots, their set byte-identical).  No speaker: no `speaker_gain`, the Dot 2's volume curve.
      Tried on the device (2026-10-29), all as expected: unlock, root, install, audio level, buttons, the LED, DHA,
      Bluetooth, the wake lock.  kamakiri-cupcake v1.0.0 pinned (its lk and tee are 8338's).
- [~] Kiosk Satellite next to hassmic on the screen models (crown, athena; 2026-10-14, `docs/kiosk-satellite.md`).  The app
      (me.jxl.kiosk_satellite, the user's choice) shows dashboards; hassmic stays the voice satellite.  `main.sh`:
      `kiosk_tick` opens the app whenever hassmic's home shows and keeps its update helper running as the shell user (never root),
      `kiosk_grants` gives it the permissions it would ask a person for (microphone and camera by their settings).  `lockdown.sh`: setting
      `kiosk_internet` (default on) lets that uid out to the internet with one rule, INPUT TCP 2324 (its web page) and 6053
      (its ESPHome API) from private addresses only; `kiosk_dlna` (off) its DLNA renderer (issue #109, below).  `install_screen_apps` in the guided setup offers Simple Keyboard (the
      image has no input method).  Lux readings agree with the app's within ~1 lx in dim light.
- [x] Kiosk Satellite microphone for a plugin (2026-10-26, athena, Show 8 2nd gen, Android 9; user's doorbell plugin
      `reolink-doorbell` 1.1.1 inside KS 2026.10.40, a Reolink doorbell on the LAN, talk over Baichuan/ONVIF, no Home
      Assistant).  Question: can the app record while hassmic holds the mic?  `dumpsys audio` (recording activity)
      watched through three calls: hassmic uid 1000, session 41, VOICE_RECOGNITION, started 09:19:47, no stop or restart
      in the whole run; the app (uid 10183) opened VOICE_COMMUNICATION (32.9 s), VOICE_RECOGNITION (19.1 s) and
      CAMCORDER (17.7 s) one after the other.  boot.log: no "capture delivers nothing, reopening", the wake word fired
      during the calls (score 2206 from the front end, level -49 dBFS over noise -73) and answered.  The user: only
      VOICE_COMMUNICATION reached the doorbell, without echo; the other two gave nothing and echoed; sound at the
      doorbell poor (cause unmeasured: G.711 talk channel, the doorbell's speaker, or the Voice pipeline's level).
      The plugin's default "Automatic" tries CAMCORDER first and keeps what opens, so it fails here.  Done: setting
      `kiosk_mic` (settings.c, off by default, page only, not exported); main.sh `kiosk_perm`/`kiosk_perm_sync`
      grant or revoke RECORD_AUDIO from state/config (revoking ends the app).  Not done: the mechanism behind the
      silent sources; the same on crown, cronos and checkers (Android 7.1.2: next entry); the Voice
      pipeline's level and noise (a recording from VOICE_COMMUNICATION next to hassmic's).
- [~] Kiosk Satellite's microphone on Android 7.1 (2026-12-30, issue #492, PR #504): on cronos a doorbell plugin's
      VOICE_COMMUNICATION recorder never started (`AudioRecord: start() status -38`), refused by Fire OS's policy beside
      hassmic's VOICE_RECOGNITION (startInput_fosExt_allowMultipleInputStreams, read in checkers' library; cronos' is
      the same file, crown's differs in 16 bytes).  hassmic records on HOTWORD while `kiosk_mic` is on
      (audio_android.c `hot_wanted`), not on athena, where the app records beside VOICE_RECOGNITION (above).  From the
      firmware only: open, on a cronos, the plugin's talk with the wake word beside it, and the wake word on HOTWORD
      over days.  A call of hassmic's own while the app records takes the assistant's microphone (`callmic_open`).
      Where HOTWORD fails for the moment it is never given up while `kiosk_mic` is on: again after 10 s, from the third
      failure in a row on after 20 s doubling to 10 min, at once where VOICE_RECOGNITION delivers nothing (the app records).
- [x] Kiosk Satellite review fixes (2026-11-01, PR #76): `app/AmazonWebView` stays on checkers and cronos (the only provider;
      checkers had none); `kiosk_tick` replaces once-per-boot: install, reinstall and an ended app handled within 10 s
      (`mResumedActivity` is hassmic-home), one open a minute; `kiosk_camera` (off); `board.kiosk` instead of the band for the
      settings; the page shows the rows once root's `kiosk-app` exists; `tests/unit/kiosk_test.py`.  `install_screen_apps` in setup and `scripts/kiosk-install.sh`: newest release, sha256 from GitHub, signer pinned on the PC (`apkcert.py`).
- [~] Kiosk Satellite uninstall (2026-11-03, PR #76): `kiosk_grants` makes it a device admin, so `pm uninstall` fails with
      `DELETE_FAILED_DEVICE_POLICY_MANAGER`, and `dpm remove-active-admin` (`forceRemoveActiveAdmin`) refuses non-testOnly
      admins, root included; the way found on athena (2026-11-01) was editing `device_policies.xml` and a reboot.
      `scripts/kiosk-install.sh --uninstall` (`kiosk_remove`): `pm disable` of each admin receiver dumpsys lists, wait
      until dumpsys drops it (15 s, else enabled again), `pm uninstall`.  Why that works, from checkers' and crown's
      `services.jar` (androguard; cronos' dex is checkers'): `DevicePolicyManagerService$4.onReceive` hands
      `PACKAGE_CHANGED` to `handlePackagesChanged`, which drops an admin whose `getReceiverInfo(.., 0xC0000)` is null
      (direct boot flags only, so a disabled receiver does not resolve) and saves; `findAdmin` asks with 0xC8080
      (`MATCH_DISABLED_UNTIL_USED_COMPONENTS`, not disabled), so `set-active-admin` throws "Unknown admin" meanwhile.
      Amazon added `VendorDevicePolicyManagerCallback.callIsDeactivationBlocked` to `removeActiveAdmin`, not to that path.
      athena's services are compact dex (`cdex001` in the vdex), not read.  `kiosk_tick` now ends `ks-update-helper-*`
      when the app goes (`kiosk_helper_end`, by `/proc/*/cmdline`: toybox pkill on Android 7 has no -f).
      `tests/unit/kiosk_test.py` with a stand-in adb.  Run on the user's Show 5 (checkers, 7.1.2, KS 2026.10.45,
      2026-11-03, over adb-wifi.sh): admin gone at the first dumpsys after `pm disable`, `pm uninstall` Success, 5.2 s;
      package, data, doze entry, 2324/6053 and the uid rule gone.  The helper `ks-update-helper-10002` (uid 2000)
      survived on that Echo's older main.sh; the branch's `kiosk_helper_end`, pushed and run there, ended it.  Its
      `/data/local/tmp/ks-update-helper-<uid>` folder and log (empty) stayed: removed by `kiosk_helper_end` now.
      Put back: same APK by `pm install -r`, uid 10154 (was 10002), data restored (tar, chown, chcon to
      `app_data_file:s0:c512,c768`) with hassmic stopped; dashboard back, logged in, 48 of 49 prefs keys the same
      (`boot_pending_since` cleared by the app), grants, admin, uid rule and helper back within 42 s.  Open: athena.
- [~] Kiosk Satellite's DLNA renderer through the firewall (issue #109, 2026-11-11).  rmaffeo (athena, KS 2026.10.45):
      the renderer on TCP 2326, discovery SSDP on UDP 1900; with INPUT rules for both by hand, `/device.xml`, SOAP,
      multicast discovery and playback worked.  The app's source (jxlarrea/kiosk-satellite, 2026-11): renderer on
      0.0.0.0 at its "Server port" setting (2325 empty) + up to 3, the port it got written back to
      `flutter.ks.dlna.port`; the secure-context proxy on 127.0.0.1:2325; SSDP 0.0.0.0:1900 reuseAddress/reusePort; the
      voice chime on 0.0.0.0:2329 and the intercom on an ephemeral port, so a range of the app's listeners would have
      opened those (the first version did, 2325-2339).  Done: setting `kiosk_dlna` (settings.c, off, page only, not
      exported); `lockdown.sh` `kiosk_dlna`: the setting's port, read through `runas u0_a<n>` (a link not followed),
      while the app's uid listens there beyond loopback (`/proc/net/tcp*`); unreadable: its listeners in 2325-2328;
      UDP 1900 to 239.255.255.250/32 only while the app's uid alone holds it; both from `LOCAL4`'s private and
      link-local ranges.  `kiosk_stale` (no fork per rule) takes out any rule of that shape not wanted now (screen models: no
      stock firewall.sh, `FW_KEEP` DHCP's only), `wrong()` names the ports.  Under athena's mksh (qemu): `local`,
      `$((0x..))`, the loopback patterns, stale selection.  `tests/unit/kiosk_test.py`: the setting's port and not 2329,
      an owner's port, links, junk, a shared 1900, moves, setting off, uninstall, through load_once and load_each.  Not
      measured on a Show: what else listens on 1900, the four /proc reads and a runas every 5 s (only with it on).
      On a Show 5 (checkers, 2026-11-11; docs/kiosk-satellite.md): 2326 then a set 2340 then 2325 (the renderer
      once ahead of the proxy) followed, `/device.xml`, SOAP control, an image played, GENA events, all from another
      subnet; stale rules out on each move and with the renderer off; check 0.33 s (release 0.32), 0.5 s with it up.
      Multicast discovery not tried there (no controller on that subnet).  Independent review (2026-11-11) fixed: a prefs port the app does not listen on falls back to 2325-2328, at most
      5 digits read, fork-free `kiosk_stale`, locals; documented: the 5 s window for 1900, no login, the app's choice of
      port.
- [~] WPA2/WPA3 mixed Wi-Fi (issue #90, 2026-11-01; reported and tried on an Echo 2 by its reporter; this form on the PC,
      and on a Dot 2 with its writes stubbed).  wifisvc's `libacehal_network_all.so` (biscuit, radar, donut) rewrites entries to `WPA-PSK
      WPA-PSK-SHA256` at each start; on an AP with `[WPA2-PSK+SAE+PSK-SHA256-CCMP]` radar's driver refuses that AKM
      (`err=22`), plain `WPA-PSK` associates at once.  The Dots' drivers unknown.  The issue's patch asked
      `get_capability key_mgmt` first; useless: wpa_supplicant 2.6 prints only NONE, IEEE8021X, WPA-EAP, WPA-PSK, WPA-NONE
      there (no ` WPA-PSK-SHA256` string in any of the three binaries), so its "no-op elsewhere" was never one.
      Dot 2 on adb, 2026-11-01: capability `NONE IEEE8021X WPA-EAP WPA-PSK`, its entry `WPA-PSK WPA-PSK-SHA256`.
      `psk_only` (main.sh netwatch, every look): 30 s without `wpa_state=COMPLETED` (not the address: `dhcpcd -K` keeps
      it over a lost link, and a restarted wpa_supplicant reads SHA256 back), wifisvc models, not under wifi.sh's lock,
      in memory, by the interface's socket or the global one.  Accepted loss: a network Amazon's setup saved on a
      PSK-SHA256-only AP, if a driver takes that AKM at all, stays off after such a cut until a reboot.  What setup and
      wifi.sh saved is WPA-PSK, so such an AP never joined those.  An Echo offline by this takes no update: USB.
      `wifi-join.sh` (Dots, Echo 2) names a WPA3-only network (`[WPA2-SAE-CCMP]`) from the scan flags: it saves
      `key_mgmt WPA-PSK`, as wifi.sh does, so neither joins one.  Whether a model could: unknown.  ` SAE` is in none of
      the three binaries, so `get_capability` cannot print it, whatever the driver (the issue's "no SAE" proves nothing);
      donut's has SAE code (`SAE: own commit-scalar`), no such strings on biscuit or radar.  `tests/fake_web_wifi.py`.
- [x] amonet-radar v1.0.1 (issue #88, 2026-11-01): zip sha256 `22809bc4...88a9`, 94 789 047 bytes.  Against v1.0.0: LK
      payloads for `63cb91b-20221007_073612` and `2c3569d-20260617_051433` beside `59779ca-20220524_183401` (`profile.sh`;
      the pinned 6436's `lk.img` carries `20221007_073612`), the default and 20220524 payloads and `radar-kaeru.bin`
      rebuilt, a macOS fastboot, `fastbrick.sh` without bash 4 arrays and `timeout`.  `twrp.img`, `lk.bin`, `preloader.img`,
      `tz.img`, `tee-payload.bin`, `gpt-radar.bin` unchanged, so the flash steps stand.  A folder per version as on
      biscuit (`firmware/radar/amonet-radar-v1.0.1/`).  Checked: `scripts/setup.sh radar --dry-run`.  Open: an unlock with it.
- [~] Echo Shows' setup wipes `/data` with the old system (PR #92, TRusselo, 2026-11-01): crown from build 0013222532996
      kept 16 app updates in `/data/app` over NS6570's `/system`; Spotlight's (system copy off the partition, account
      libraries gone) crashed every 1-4 min, `ClassNotFoundException: com.amazon.neo.service.api.sdk.PackageManagerUtils`.
      By hand afterwards (`pm uninstall` of the leftovers, webview kept): no crash in 4 min.  One `pm uninstall` of an
      updated app whose system copy is in `/system/hassmic-removed` crashed system_server once (NullPointerException in
      `deleteSystemPackageLIF`), which came back by itself.  `wipe_data` (`scripts/lib/setup.sh`, crown, checkers, cronos)
      runs before the write, a run cut off after it would find the right system and skip the step.  Differences from the
      Dots' wipe: Enter on TWRP's main menu first (their TWRP has no screen; answering "Keep System Read only?" restarts
      USB), and `/data/app` read back with `/data` known mounted, since what `twrp` exits with on a failed wipe was never
      seen.  The read-back decides, not adb's exit (a USB restart ends the adb shell while TWRP wipes on: 30 s of tries).
      Once per run (`WIPED`: a retried write), not by the progress file (a later run may find the old system booted
      since).  "Start from scratch" keeps its word on the right firmware too (`wipe` / `wiped` in the progress file, set
      after the warning: a non-empty progress file skips it); athena has no firmware step and no wipe, so its menu and
      `ROOTED_NOTE` say so.  `/data` unencrypted: `ro.crypto.state` on crown, fstab `encryptable=` on checkers.  Checked:
      `tests/unit/setup_wipe_test.sh` (stand-ins of adb and the UI around the real functions and menu block), `--dry-run`.  Open: a wipe on a real Show, whether
      `twrp wipe` runs under the "Keep System Read only?" screen, "Download from Amazon" after a wipe (the Dots' DHA
      certificate is on `/persist`; the Shows' place not confirmed).
- [~] Echo Show 5: the firewall loaded again every 5 s, the service restarted every 20 s (issue #100, 2026-11-03,
      d1nd141's Echo; `ip6tables: hassmic_out is not as loaded`).  The tester's Show held its rules for hours
      (2026-10-13), so the network's: Android 7.1's ConnectivityService writes `net.dnsN` with `getHostAddress`, which
      names the interface of a link-local IPv6 resolver ("fe80::1%wlan0"; `net.dns` in 8149's services.odex), and a
      router announcing its own link-local address as DNS (RDNSS) is common.  ip6tables lists no scope (it refuses such
      a rule, or loads it without), so `wrong()` never matched `rules`.  `resolvers()` drops the scope; the expression
      checked with checkers', donut's and biscuit's toybox sed under qemu.  Not confirmed on that Echo: the reporter's
      `getprop | grep dns` and `ip6tables -S hassmic_out` would say.
      Whisper there: Amazon's 403 "Request not allowlisted for device Type A4ZP7ZC4PI6TO ... whisper-static" (expected,
      see 2026-10-13 above) was worded as a lost registration ("log in again").  davs.c now says Amazon does not hand it
      to this model, keeps the refused ids with the tokens (`refused` line in `state/davs`, `"refused"` in
      `/api/davs`), forgets one that arrives after all; the Models warning and the download row point at Copy models
      instead.  `tests/fake_web_davs.py`.  Open: whether the Dots' whisper model runs on a Show (same libpryon).
- [~] Setup on Windows, one whole run from a stock Dot 2 (issue #106, 2026-11-02, hannes813's Echo: Windows 11, Git
      Bash, firebreak, LK `63cb91b-20221007_072309`, v2026.11.02.000053-beta): unlock, flash, root, lock-down, Wi-Fi
      and install went through (the "Open: one whole run on Windows" of #49 and #60 above).  Two snags.  (1) The tip of
      main was a README commit: CI publishes no beta of a commit whose bundles hold nothing new (content-id.sh), and
      `prebuilt_tag` wanted a tag on HEAD itself, so Windows, which builds nothing, stopped at the tools step.  It now
      also takes the newest release tag before HEAD (`git describe`, GitHub's tag on the same commit) when every path
      changed since is `_bundle_free` (docs, tests, `.github`, the PC's scripts; `scripts/device`, `system`,
      `bundle.sh`, `content-id.sh`, `otatool.py`, `lib/device.sh`, `kernel-tools.sh` and everything unnamed count as
      the Echo's).  Checked: 71d099b -> v2026.11.02.000053-beta (README after it), f95d9f9 -> its own tag, 8977ebc ->
      none (d9f8f62's src between).  docs/WINDOWS.md stays on main now (it checked out the newest tag, which left out
      every later fix to the PC's scripts, #103's among them).  (2) Prompts that read /dev/tty took no keys and
      ignored Ctrl-C, mintty and Windows Terminal both, until the window was closed: the drivers question and the
      Wi-Fi name and password, not "Type yes"; a fresh window went on.  Both followed adb shell calls with the terminal as stdin (`fw_rooted`'s
      ashell, the scan in `wifi_conf`), and the adb server, a native program started by whichever adb call comes
      first, keeps the handles it was given.  Not reproduced (no Windows here): setup.sh now runs with stdin from
      /dev/null (every prompt reads /dev/tty, `live` hands it to the tools that ask), and on Windows `live` kills
      adb's server after its command (firebreak runs adb).  Open: the reporter's next run.
- [x] Echo Shows' uninstall wipes cache and data (2026-11-03, a cronos uninstalled the day after its install): after
      `--uninstall` Fire OS came up at Amazon's setup with "OOBE has stopped" and "SpeechUI has stopped" for good.  No
      package disabled (`pm list packages -d` empty, though `alexa-disabled` still listed all 17: `alexa-on.sh` ran
      before the apps were back on `/system`).  Crash buffer: `com.amazon.kindle.otter.oobe` 183 times, every 2-3 s,
      NullPointerException in `ConfigBundleProvider.setUnZippedLocationOfDeviceConfigBundle` (no unzipped device config
      bundle: its data went with the APK); `amazon.speech.sim` on RECORD_AUDIO (default grants come at the first boot
      after a wipe only).  `twrp wipe cache && twrp wipe data` (TWRP 3.7.0_9-0, run after "Keep Read Only" was tapped:
      the USB restart showed as a new adb transport) left `/data` with `media`, `misc`, `lost+found`; first boot then:
      the wizard (`com.amazon.ds2.oobe.efd`) in front, RECORD_AUDIO `granted=true` (SYSTEM_FIXED GRANTED_BY_DEFAULT),
      crash buffer empty.  `install-boot.sh --uninstall` now does it (asks, `--yes` without; setup.sh's `wipe_twrp`,
      now `scripts/lib/twrp.sh` for both; a run on an Echo without hassmic on `/system` only wipes).  In TWRP it reads
      the partition first (mounted read-only, or where TWRP has it): an Echo still installed would have been wiped with
      hassmic left on `/system` and Amazon's apps off it, so it is sent back to Fire OS; no answer stops too.  The wipe
      runs in the background, 5 min at most (status in a file: dash keeps a finished job's zombie until `wait`), since
      with `--yes` and no terminal nobody confirms TWRP's menu, and whether `twrp` answers under "Keep System Read
      only?" is still open; not coreutils' `timeout`, which would run adb from PATH past the tests' adb function.
      Found with it: `t "[ -f … ]"` never failed (the status is `tr`'s), so neither did the install's check of
      `$STAGE/ok`: `on_echo` reads an answer.  `tests/unit/uninstall_boot_test.sh` (14 cases; the TWRP probe and the
      5 min bound each fail it when broken).  Open: athena and cupcake (`install-system.sh`, STOCK_APPS_OUT too) only
      print that a wipe is needed; whether their uninstall shows the same crashes is not seen.
- [x] The Dots' uninstall from a folder that has built nothing (2026-12-27): `install-system.sh --uninstall` pushed
      `$OUT/otatool`, and adb ends at a file that is not there.  Now the Echo's own from `/system/hassmic` first, as
      `install-boot.sh` takes it, and the folder's over it where there is one (`make unit-uninstall_boot`).  Open: not
      run on a Dot.
- [x] The guided setup in a path with a space (2026-12-27): it stopped before its first step, for make's sake, also with
      the release build, which compiles nothing. Now only a build here stops (`build_path_ok`, asked by
      `build_mode_set`, by `build_binaries` before make and by setup.sh where the tools step was passed over), a build
      chosen on Linux does not count on Windows, and the progress file is quoted where setup.sh uses it. `make
      unit-setup_space`: a dry run to the last step, the progress file, the release fetched, checked and packed for an
      update, a build refused, however it was chosen. Open: not run with an Echo.
- [x] Echo Shows' screen UI from the system partition (issue #122, PR #123, 2026-11-04, M0ebiu5's cronos, main at
      5fb7c70): installed by the guided setup, the UI's app_process died at every start and hassmic started it again;
      only the band showed.  logcat: `UnsatisfiedLinkError: dlopen failed: library "/system/hassmic/libhmui.so" needed
      or dlopened by "/system/lib/libnativeloader.so" is not accessible for the namespace "classloader-namespace"`.
      app_process's system class loader is not one ApplicationLoaders made, so libnativeloader gives it an isolated
      namespace whose permitted paths are `java.library.path` (ART takes it from `LD_LIBRARY_PATH`) plus `/data` and
      `/mnt/expand`; screen.dex's `System.load` of `/system/hassmic/libhmui.so` is outside them.  Unseen until now
      because every copy that runs from `/data` loads it: deploy.sh's `/data/local/hassmic`, and every pushed or
      online update (`ota/current`, boot.sh); a Show is black from its install until its first update.  `ui_start`
      now puts libhmui.so's folder on `LD_LIBRARY_PATH` (replacing an inherited one: nothing of ours sets it), as it
      sets `CLASSPATH` and `HMUI_BAND`; `/system/hassmic` holds no other library, so app_process's own resolve as
      before.  Checked on the cronos as root with the installed files: `CLASSPATH=/system/hassmic/screen.dex
      HMUI_BAND=10 app_process / Screen /system/hassmic/libhmui.so` fails so, and loads (exit 0 at EOF) with
      `LD_LIBRARY_PATH=/system/hassmic`.  The fixed build pushed (`ota-push.sh`, self test passed): face, clock,
      drawer handle, no linker errors; that copy runs from `ota/current`, so it shows the UI working on cronos, not
      the fix itself.  Build for cronos clean (`-Wall -Wextra`), `tests/fake_screen.py` 51 ok (the reporter).
      Not enough on its own (checkers, 2026-11-04, the factory copy of 89a0a21 run with `ota/current` moved aside):
      the same error, `ld_library_paths=""`, though the UI's `/proc/<pid>/environ` had `LD_LIBRARY_PATH=/system/hassmic`.
      hassmic runs with real group 3990 and effective system (`runas -r 3990`, main.sh: its own sockets' group for
      the egress lock), the kernel makes an exec with the two apart AT_SECURE (`cap_bprm_secureexec`: egid != gid;
      the UI's auxv: AT_SECURE 1), and bionic's linker drops `LD_LIBRARY_PATH` under it.  The hand check on cronos ran
      as root, ids equal.  main.c's `child_ids` (setregid(egid, egid)) was done for the programs main.c and ledq.c run, not
      for the UI (nor ringbar.dex, which loads no library of ours); `ui_start`'s child now does it before `execve`.  Then from `/system` (276c0c2 as the factory copy,
      `ota/current` aside, hassmic restarted): `screen: up`, no linker error in logcat, the UI at gid 1000/1000;
      `ota/current` put back.  `tests/fake_screen.py` (and `--legacy`) ok.  Open: crown and athena (Android 9: AOSP's
      libnativeloader does the same for class loaders it did not make; athena's runas the same).
      Seen there too: Android's auto brightness with `als_ps/lux` at 4-6 held the backlight at 5/255, the screen as
      good as off until `screen_brightness_mode 0`.  checkers and cronos now set manual 120 in `ANDROID_SETTINGS`, as
      athena and crown did.  Fire OS maps the setting to the backlight on a curve of its own (checkers, `dumpsys power`
      mScreenBrightnessSetting = `lcd-backlight/brightness`): 10 -> 5, 30 -> 7, 120 -> 33, 130 -> 39, 144 -> 49,
      155 -> 59, 240 -> 210, 255 -> 255; Android's default setting is 90.  Kiosk Satellite's adaptive brightness
      (`flutter.ks.screen.adaptive_brightness`, on by default, WRITE_SETTINGS) writes the setting from the light
      sensor while the mode is manual (120 to 155 at 20 to 45 lux within seconds), or a level of its own with that
      off; ours at each satellite start only fought it, so `alexa-off.sh` leaves the level alone while the app's
      folder is in `/data/app` (the mode stays manual: its adaptive brightness runs under it).  Open: 120 by eye in
      daylight (33/255; stock ran at 238).  Since issue #126 a setting (below).
      Boot time (2026-11-02, Show 5, PR #114): `alexa-off.sh` took 16 s of a 41 s boot at a start with nothing left to
      do, all of it Java: `pm list packages -d` and `pm list packages` ~2 s each, a `settings get` ~2 s per
      `ANDROID_SETTINGS` entry, `wpa_cli p2p_group_remove` 7 s with no group up.  Now the package manager's and
      SettingsProvider's own XML first (`packages.xml` trusted only when it ends in `</packages>`: it is written again
      in place, and "android" is at line 1381 of 3339 with Alexa's `/data/app` updates after it), `wpa_cli` only when
      `/sys/class/net/p2p-p2p0-0` exists; anything not shown done goes to pm/settings as before.  `pm_done` checked
      against fake files (whole, cut off, enabled, no restriction entry, component not noted, state 4).
- [x] Echo Shows: a key held while hassmic starts was repeated by Android for good (issue #140, 2026-11-07, malammar's
      Echo Show 5: volume down held during boot, the volume went to 0 and every attempt to raise it was undone at once,
      until hassmic restarted).  `board.grab_keys` took EVIOCGRAB at once: Android had read the key-down, the key-up
      reached hassmic alone, and InputDispatcher repeats the key it thinks held every 50 ms.  The kernel sends no
      key-ups to the other readers on a grab, and none can be given to Android afterwards (a uinput key-up would be
      another device's), so the grab waits for every key to be up (`EVIOCGKEY`), in each reader's thread (startup goes
      on; keypad and privacy device each), with no time limit: a limit only brings the endless repeat back for a key held
      longer, and until the grab the keys are Android's as on stock.  Events read before the grab are dropped (Android
      had them).  Looked at again right after the grab: a key that went down between look and grab reached Android
      too, so the grab is let go until it is up.  `tests/unit/buttons_grab_test.c` (EVIOCGKEY/EVIOCGRAB faked per
      FIFO with `--wrap=ioctl`: keypad and privacy device, the race, a device without EVIOCGKEY grabbed at once; on the
      old code 6 of its 7 checks fail).  The log says how long the grab waited, so a stuck key shows there.  On the
      Echo Show 5 (checkers, 2026-11-07): holding a key through boot cannot test it, since MediaTek's kernel
      long-press reset (`long_press_restart`, PMIC LPRST; `reboot: Restarting system with command 'enter_kpoc'`, boot
      reason `wdt`) restarts the Show at ~17 s of a held key, before hassmic starts (~27 s).  Instead hassmic stopped,
      volume down held by `sendevent` on gpio-keys (event6; the PMIC never sees it), hassmic started: Android drove the
      speaker index 12 -> 0, the log said "key 114 is down", the key let go 3.5 s later "grabbed after 3533 ms";
      the index set back to 12 stayed there (no repeat).  Muted (`amazon-gating/state` 1),
      hassmic restarted: `gating` grabbed at once, so the gating driver does not hold KEY_POWER down while muted.
- [~] Echo Shows' screen brightness as stock's (issue #126, 2026-11-07, MWolf1911's cronos: hourly medians of
      `als_ps/lux` 1-19 lux over a day, median 3, never 30; the face's own dimming, 0.35 at 0 lux to 1 from 30 lux, at
      48-61 % mornings and evenings, on a backlight at 33/255).  Stock has no brightness code of its own: KnightSettings'
      "Adaptive brightness" writes `screen_brightness_mode`, its slider `screen_brightness`, or with adaptive on
      `screen_auto_brightness_adj` (strings in its dex, as SystemUI's BrightnessController); Android's
      AutomaticBrightnessController does the rest on framework-res's curve (cronos, checkers alike from 25 lux;
      `config_autoBrightnessLevels` 1..20, 25, 30, 40 .. 650 lux, `config_autoBrightnessLcdBacklightValues` cronos 4 4
      4 4 4 5 6 7 8 11 13 17 20 24 30 35 42 48 55 63 74 117 155 184 204 216 222 226 230 ... 250, checkers 1 1 1 1 1 2
      3 ... 63 93 117 ...; `config_autoBrightnessAdjustmentMaxGamma` 7.0, so +1 makes setting 4 = 141 by Android 7's (v/255)^(7^-adj), what
      manual 55 % gives (computed, not measured); debounce 4 s
      up, 5 s down).  The reporter's 1-3 lux would get setting 4 on stock too: darker than our 120, hence manual stays
      the default.  Now: settings `screen_brightness_auto` (off), `screen_brightness` (47 % = 120),
      `screen_brightness_adjust` (-100..100 = -1..1), `board.backlight` and device.conf `BACKLIGHT` on the four Shows
      (`backlight_test.py` holds them to each other and to `SCREEN`), HA's "Adaptive brightness", "Screen brightness",
      "Adaptive brightness adjustment" (config); root's `main.sh backlight` reads `state/config` every 2 s and sets
      Android's settings (only what differs: SettingsProvider's XML first; stock's values into `alexa-settings` for
      `alexa-on.sh`; values not a short whole number taken as the default); `ANDROID_SETTINGS` no longer has the
      brightness.  Kiosk Satellite (checkers, 2026-11-07, this build pushed): its adaptive brightness
      (`flutter.ks.screen.adaptive_brightness`, true) set `screen_brightness_mode` back to 0 three seconds after root set
      1 (SettingsProvider's file names the writer: `package="me.jxl.kiosk_satellite"`) and kept writing the level (107 to
      137 at 43 lux).  So root switches it off: `main.sh kiosk_brightness`, each kiosk tick a grep as the app's user
      (runas `u0_a154`: the file and its folder are the app's, a link or FIFO there reaches nothing more), when on or
      missing `am force-stop`, the key written in place (label kept), the app opened again as ever.  By hand first: the
      app came back with it off and wrote no level in a minute (its `default_brightness` 0.9 never), adaptive then held
      (mode 1 for 46 s, `dumpsys display` mAmbientLux 44 -> mScreenAutoBrightness 193 = lcd-backlight 193, the spline as
      framework-res).  With that, no exception for the app in `backlight`; anything else that changes the brightness is
      set back three times at most until the setting changes (never a fight).  Lights off with adaptive on (checkers, 19:41): lux 44 -> 3,
      `mScreenAutoBrightness` 4 then 1, lcd-backlight 203 held 5 s (darkening debounce) then down ~10 a second (62 after
      14 s): Android's own ramp, as stock.  The face's `night()` is gone, and with it the `lux` line to the UI.  Tests: `tests/unit/backlight_test.py`
      (the block in `sh` with a stand-in `settings`), `fake_ha_esphome_timers.py` (`HASSMIC_FAKE_BACKLIGHT`: entities,
      commands, page), `fake_ha_esphome.py` (none on a Dot).  **Open:** Android 9's (athena, crown) curve not read, nor
      tried there; the adjustment's effect on the backlight not measured; Kiosk Satellite's switch on cronos/crown/athena.
- [x] Echo Show 5: Amazon's network bounce (2026-11-11).  The links to HA, Sendspin and the arbitration network all
      dropped for ~5 s every few minutes (14:37, 15:11, 15:14), signal -36 dBm.  logcat: `WifiDiagsUtil` (fosservices,
      in system_server) pings the gateway and DNS and fetches `generate_204` from mmechocaptiveportal.com and
      fireoscaptiveportal.com; behind the egress lock the fetch times out -> `BAD_CONNECTION` -> `wifidiags-bounce` ->
      wpa_supplicant `CTRL-EVENT-DISCONNECTED reason=3 locally_generated=1`, joined again 4.1 s later
      (`wifi-disconnect-duration`).  Its `WifiDiagsConfigReceiver` (registered without a permission) takes a boolean
      `val` for SET_ENABLENETBOUNCE and SET_ENABLEWIFIDIAGS (`receivedIntentSetEnableNetBounce, val=false` logged);
      kept in memory only.  device.conf `ANDROID_BROADCASTS`, main.sh `android_tell` in netwatch: sent once per
      system_server pid after boot, 3 netwatch rounds (>= 30 s) after a new pid is first seen: sys.boot_completed
      stays 1 over a framework restart and am reports "Broadcast completed" with no receiver registered yet; am under
      `timeout 10`, the first failure ends the attempt (netwatch held 10 s at worst), retried 6 rounds later and logged
      once per pid; the 30 s are a margin, not timed.  alexa-on.sh sends each back as true (stock's).  TRIGGERNETRECOVERY in the same receiver calls System.exit: never sent.
      Then (13:33 UTC, 12 min on) `NetWatchDog` (same class family): its timer is reset only by a passing test of
      Amazon's, so it fired (`network-watchdog`), `setWifiEnabled(false)` then `true`, wpa_supplicant restarted, ~8 s
      off.  It skips while Wi-Fi is off, setup is not complete, a MIRRORING_ON / OOBE_STARTED broadcast came, or
      `Settings.System smartconn_status` contains "enabled"; `WifiDiagsHandler.shouldResetConnection` skips the bounce
      for that too, and nothing else reads it.  So `system/smartconn_status=enabled` in ANDROID_SETTINGS (persistent,
      alexa-on.sh deletes it again), the broadcasts kept beside it: SET_ENABLEWIFIDIAGS false stops the tests
      themselves (`WifiDiagsHandler.handleMessage`: RUN_TEST_CONTINUOUSLY "doNothing, reason=wifidiagsDisabled", the
      next one not scheduled).  The other Android models from their firmware's code (2026-11-12, the dex in
      fosservices.odex, athena's compact dex in fosservices.vdex, disassembled): `onNetworkRestartTimeout` and
      `shouldResetConnection` are instruction for instruction checkers' on cronos, crown and cupcake, athena's the same
      checks in the same order; the only readers of smartconn_status, and nothing writes it (every APK's and jar's
      dex looked through too).  cronos, crown, cupcake: setting and both broadcasts; athena's receiver has no
      SET_ENABLENETBOUNCE (mEnableNetBounce only from its config): setting and SET_ENABLEWIFIDIAGS.  **Open:** a day's
      run on each of them.
- [x] Echo Input: Amazon's memory guardrail killed system_server every ~32 min (2026-12-02, issue #251, found by a
      user from logcat on two Echo Inputs).  `perfrecoveryd`'s `perfrecoveryd_memory_guardrail.json`: system_server
      soft limit 75000 kB (hard 128000); their system_server at 79600-81900 kB PSS (am_pss and the daemon's own
      readings, ~4 h) from ~5 min after its start, level within a cycle.  The guardrail check (1800 s) queues it "to
      kill on device idle"; Perfrecoveryd Helper then logs "No user activity for at least 15 mins" (Last User Activity
      Elapsed Time ~1920000 ms, the time since system_server started: without Alexa nothing is user activity) and
      SIGTERM follows within a second.  WifiService is in system_server: ~13 s from the kill to Wi-Fi connected, every
      cycle.  `stop perfrecoveryd` by hand: no drops since (theirs).  Fix: device.conf `MEMGUARD_SERVICES=perfrecoveryd`
      on every Android model, stopped by `lockdown.sh` with the cloud daemons (init's `class main`, never restarted
      after a `stop`).  The Shows' lists (from their firmware) hold system_server too, 115000 kB on checkers and
      cronos, 200000 kB on crown and athena, and `ndroid.systemui` (40000-54000), checkers' and cronos' `keystore`
      (22000): what is left of each list once Alexa's apps are gone is what a satellite needs, and always idle, so
      whether a Show is over today (not read on one) only decides when.  Lost: its reboot on critical memory pressure
      (>= 7 days up, 15 min idle); lmkd stays.  The Dots' lists name only Alexa's daemons and wifisvc, which we
      stop: they keep it.  **Open:** a day's run on a Show and an Echo Input with it stopped.
- [x] Android models: captive portal DNS lookups (2026-11-17, issue #189).  A Show's owner saw DNS queries for
      mmechocaptiveportal.com and fireoscaptiveportal.com reach 8.8.8.8 (a resolver DHCP named, so the lock admits port
      53 to it) over and over, with no TCP after them.  Source from the firmware: boot-fosframework's
      `AmazonCaptivePortalSettingsProviderCallback` (`insertGlobalCaptivePortalSettings`) writes fireos-res's
      `amz_captiveportal_*_url` into Settings.Global `captive_portal_http(s)_url`/`_fallback_url` (checkers, cronos,
      crown, athena: mmechocaptiveportal.com + fireoscaptiveportal.com; cupcake: fos6echocaptiveportal.com +
      fireoscaptiveportal.com); AOSP's `NetworkMonitor` (services) probes them, the fetch never answers behind the lock,
      the network never validates, and it evaluates again with a growing delay, resolving the name each time.
      WifiDiagsUtil (the entry above) fetches both URLs too, every ~2.2 min while it runs (logcat's
      runHttpConnectionTestAttempt on the Show 5 below: 2:13, 2:14, 2:13, 2:13 apart).  Fix:
      `global/captive_portal_mode=0` (IGNORE = 0: `Settings$Global` in checkers' boot-framework) in ANDROID_SETTINGS of
      the five: NetworkMonitor logs "Validation disabled." and takes the network as validated without a probe (that
      string is in each model's services); AOSP reads the mode when a network connects (not checked in the bytecode; the
      run below agrees: set with `captive_portal_detection_enabled` unset, "Validation disabled." after the next join),
      so it takes the next Wi-Fi join.  The setting persists in SettingsProvider: alexa-off.sh sets it (a failed read:
      at the next run) at the satellite's start (after an update, or at boot after boot_completed, the network then up
      already), so the network up at that moment keeps probing and every later join reads 0.  athena's fireos-res also
      has `amz_captiveportal_mode` = 1 (PROMPT, in resources.arsc), and only athena's boot-fosframework names both it
      and `captive_portal_mode`: its callback presumably writes the mode too, not checked (should it at every boot
      before the join, ours would not hold there); alexa-off.sh saves whatever stock had and alexa-on.sh puts it back
      ("null": deleted).  On checkers the callback does not run at every boot: a marker `captive_portal_use_https` 1
      outlived a reboot, where the callback would have written its `amz_captiveportal_use_https` 0 (resources.arsc);
      athena's not checked.  alexa-off.sh no longer notes a failed `settings get` (empty: Java under load) as "null",
      which alexa-on.sh would have turned into deleting stock's value: three calls at most, one only once a key failed
      all three in that run (Java down: ~6 keys x 3 calls of ~2 s otherwise); then the setup flags are set without
      stock's value noted (they must not wait; alexa-on.sh leaves them), any other key is left for the next run, so
      stock's value is always noted before ours.  `tests/unit/alexaoff_test.py` (`make unit-alexaoff`, a stand-in
      `settings`; also every ANDROID=1 device.conf has the key) fails on the old loop.
      Echo Show 5 (checkers, 2026-11-17, its 2026.11.12 build had neither the WifiDiags broadcasts nor smartconn_status;
      count-only OUTPUT rules on UDP 53 after hassmic_out, one with `-m string` "captiveportal"): 13 of 15 queries in 10
      min were the names (WifiDiagsUtil + NetworkMonitor); WifiDiags stopped by hand, 2 of 2 in 10 min, both
      NetworkMonitor's `PROBE_DNS` (`dumpsys connectivity` mValidationLogs from the join on: 1.4, 1.4, 1.5, 1.6, 1.9,
      2.4, 3.5, 5.6 min apart; the window, 12-22 min after boot, held the last two).
      This build pushed: alexa-off.sh set the mode at the satellite's start (stock "null" saved); after a reboot
      mValidationLogs "Validation disabled.", the network VALIDATED, 0 of 5 and 0 of 2 queries the names in two 10 min
      runs; then 20 min of every name (the Show's UDP 53 DNAT'd to a logging forwarder on the PC): ntp-g7g.amazon.com,
      kindle-time.amazon.com, 2.android.pool.ntp.org, nothing else.  Those are time: Android's NetworkTimeUpdateService
      and fosservices' time update, which schedules itself whether or not the network is a captive portal ("Captive
      Portal Network, Scheduling Untrusted Update" / "Captive portal authenticated, Scheduling Trusted Update"), so not
      brought on by the mode as far as its code says; not compared with a run without it.
      Not covered: WifiDiagsUtil's runs before android_tell reaches it (one in the first minute after the reboot there),
      and other daemons' lookups.  Blocking port 53 per uid cannot work (netd resolves for every app, hassmic included,
      which needs public names: GitHub, HA's external URL); a hosts file entry would, but changes a stock file for two
      names.
      Dots (no Android framework, no NetworkMonitor; their libace_netsvc_core / libace_connectivity_manager name
      acsechocaptiveportal.com (biscuit's and radar's fireoscaptiveportal.com too, cannoli's luma_svc that one):
      wifisvc's tests, which main.sh stops once there is an address): no DNS query at all in 10 min on a Dot 3
      (2026.11.13) and a Dot 5 (2026.11.16), DHCP naming 8.8.8.8 as dns2 there too (the same rules; a ping of
      fireoscaptiveportal.com counted, so they see one).  **Open:** the time lookups (auto_time 0 would end Android's;
      fosservices' not looked at); what a validated network sets off over a day; athena's callback and stock mode on a
      device; cronos, crown, cupcake, athena not run.
- [x] Echo Show 8 2nd gen adaptive colour (2026-11-10, issue #162): `screen_adaptive_colour` on the settings page's
      Screen page, off by default. `board.adaptive_colour` and device.conf `ADAPTIVE_COLOUR` enable it on athena.
      Of the four supported Shows' extracted firmware images checked here, only athena declares
      `com.amazon.feature.adaptive_color` (`system/etc/permissions/athena_features.xml`) and contains the
      `ambientdisplayinfo` service/interface in its framework. Checkers, cronos and crown lack both; shared
      KnightSettings UI strings are not proof of support. This is not an exclusivity claim for all Echo devices:
      [Amazon lists Adaptive Color on other Show models too](https://digprjsurvey.amazon.com/csad/help/node/GK77UBXXN7X3DBK8).
      Root's `main.sh backlight` reads `ambientdisplayinfo` transaction 2 and sets transaction 1 with `i32 0|1`, then
      reads back. The reporter confirmed these transactions and persistence across reboot. The existing partial
      implementation defaulted to on and showed the requested value even if the service failed; the finished version
      saves the preference separately and publishes confirmed state in root-owned `/data/local/hassmic/adaptive-colour`.
      This transient file also gates visibility, including when the service appears after hassmic has started. Failed
      sets get five attempts per preference change, explicit retry, or service recovery, then a single log message.
      Explicit page writes create `state/adaptive-colour-request`, consumed by root even for the same preference.
      Readback continues
      every backlight round; external changes are shown without fighting Amazon's temporary video override. The
      original value is kept in `alexa-settings` and restored by `alexa-on.sh`. PC regression coverage: default off,
      existing off, on/off, failed writes, late/lost service, readback, restore, and the signed settings API's visibility,
      persistence across restart, and exports. Presets accept the preference before root publishes readback, without
      exposing an unavailable switch on the page. Physical-device validation of this implementation remains open.
- [~] Music page in place of the face, or of the home app, while a track plays (2026-11-10, PR #163, asked by a cronos
      owner: "a big cover as default"; reworked in review 2026-11-11).  Setting `music_on_screen` off / face / home
      (Screen page, off by default; `settings.c` -> `screen_music_page` -> `mpage 0|1|2` to the UI, `MP_*` in `ui.h`).
      `scene.c` `music_page_tick`: a track playing (Sendspin state 1), the face calm (`face_calm`: idle, mic off, DND), no
      drawer, nothing on its way (`scene_waiting`).  `face`: only with the face as home and our screen in front; with an
      app as home our screen in front means that app is away (crashed, retried, not up yet at start) and is left to come
      back: the first version took `own_asked` there (`music_show`) and the app's retries stopped for good.  `home`:
      also over the home app in front (only that app: another one is left alone), as words.c brings our screen up for a
      ring: `own_asked` set and the old value kept (`mp_own_was`), `mp_app`; at the stop that app is launched again with
      the page's frame held, the face under it once it is in front (`mp_gave`).  An app that takes the screen back
      (Back, Home in the drawer, the app by itself, our home never coming) holds the page off until the stop
      (`music_page_hold`): no tug of war.  A request, call or timer bring the face (`face_pattern`, unchanged) and the
      page returns when they end.  Left when Sendspin says stopped (state 0) or the music is gone for 5 s
      (`MP_STOP_MS`: a gap between two tracks reports 0 for a moment); a pause (2) keeps it.  Left by itself only as it
      came, the Playing tab with no sheet (`music_page_as_opened`): the queue ending while someone searches the library
      leaves them there.  Switched off (or from home to face while over the app): what came by itself goes at once.
      The drawer's Face / Home and the music rail's face button hold it off until the stop; a page opened by hand
      (`music_show`) is never left by itself.  `ui_test.c`: every one of these, the app as home in both modes.
      Open: on a real Show (cronos 192.168.4.246): whether Sendspin's state 0 between tracks is shorter than 5 s there, the
      page after a wake word on a long track, the screen waking for the first track, Kiosk Satellite given back.
- [x] Duplex over Wyoming for a realtime client (`-D`, 2026-11-12): hermes-talk's Echo surface (`hermes talk echo`) talks
      to a realtime voice model and cuts replies itself on barge-in, so it needs the microphone through a reply. Without
      `-D` `core_tts_begin` stops the stream (unchanged); with it the stream stays open, a wake word during SPEAKING is
      left to the client (no second run), and `mic_gain.hold` also holds while `tts_on`. Why the hold: on radar the
      first live run looped, the model answering its own reply ("I'll stay quiet" three times in a row, no one
      speaking): the gain control raised the echo canceller's leftover between words until it read as speech. With the
      hold and the client's own gate (it zeroes chunks under 0.02 RMS while the Echo plays), radar
      2026.11.12.014742+8dd9dfe over three sessions: microphone RMS while the Echo spoke median 0.004-0.005, p95
      0.011-0.032, peaks 0.07-0.33 (barge-in), 94-99 % of chunks gated; no loop since, and barge-in by voice still cuts
      the reply.  Tests: `tests/fake_talk_duplex.py` (host build, both modes: the stream during a reply, the mid-reply
      wake word, the run ending at audio-stop; the action button still cuts the reply and a new run begins; `-D` under
      ESPHome is ignored with a log line).  The front end's listening flag stays set through the reply (the stream
      never stopped), so its cancellers do not adapt while it plays: what the radar figures above were taken with;
      `listening(0)` for the reply, as `-w remote` has it, not tried.  Open: ESPHome (`-D` is Wyoming only).
      2026-12-31: left to the client only while it has the microphone. Home Assistant sends `transcript` before each reply,
      which closes it, so the wake word during an answer was left to a client that heard nothing. Such a reply is now cut
      as without `-D` (`trigger`; `closed()` in the test). PC only, not on an Echo yet.
- [x] `-D`: the talker's gain held only while the reply is heard (2026-12-26).  `mic_gain.hold` went by `tts_on`, which
      lasts from audio-start to audio-stop, and audio-stop ends the run: a client with several replies in one
      conversation keeps the stream open through all of them, so the hold never ended.  micgain.h's `limit_stays` counts
      on it ending (what the peak limit took is forgotten then): one loud moment stayed off for the rest of the
      conversation, and the gain followed nobody in the pauses.  Now the playback thread keeps the time until which the
      reply is heard (`tts_heard_until`: the chunk being written, the stream's queue, `play_queued_ms`, and 300 ms for the
      output's latency and the room; a Bluetooth speaker plays later than that), and the gain is held up to it, by when
      the audio was captured: a stream behind the ring (noise reduction catching up) sends a reply's end after it was
      heard (`trace()` in the same test, 2.5 s behind by `HASSMIC_FAKE_TX_LAG`; on a PC only).  The end
      of the request and the Automatic wake sound go by `tts_on` as before.
      `tests/fake_talk_duplex.py` `gain()`: a talker of -27.1 dBFS is at -39 after a reply with one loud moment on
      98bcdb39, at -27.1 with the change.  On a Dot 3 (2026-12-23, release 2026.12.08.160405 against the same release
      with this and the fix for the stop, and opt-in measuring code that was off; blocks A B B A; four recorded voices
      from a phone 6-7 m away, one stream open per block, 12 replies of 6 s): the same voice after replies at 70 and
      90 % volume against its first sentence at 50 %, 16 pairs each: median -6.4 dB without (-9.3..-3.4, quieter in all 16),
      -1.0 dB with it (-5.2..+2.4).  The room's noise goes down with the voice, so this is the level alone: speech to
      text (Whisper) got no better from it at that distance.
- [x] `-D`: a "stop" or the button ends the reply for the client too (2026-12-26).  Both set `flush_playback`, which drops
      the reply up to its audio-stop (Q_STOP): without `-D` that comes with the reply's end, but it ends the run, so a
      client with several replies in one conversation sends none between them, and nothing told it of the cut.  All it
      sent was dropped up to that audio-stop, and the button's run, which waits for the Q_STOP, never began (a
      second press found the reply "already being cut").  Now `tts_cut` queues the Q_STOP itself: `played` goes out, the
      run is over, the button's begins.  The client's own audio-stop for that reply, crossing the played, is dropped
      once, or it would end the button's run.  `tests/fake_talk_duplex.py` `stopped()`, both ways: on 98bcdb39 no `played`
      within 1.5 s; with the change it comes, the next reply plays its 1000 ms, the late audio-stop ends nothing.  Under
      `-w remote` too, where a `wake_cut` left by a wake word in an earlier reply would have swallowed the Q_STOP.
      On a Dot 3 (2026-12-26, release 2026.12.08.160405 against the same release with this change alone, blocks A B B A,
      volume 70 %; a client with one open stream, a second reply of 7 s after each cut): the button (4 each, sent over
      adb) and "Ziggy, stop" said in the room (4 each).  Without: no `played`, no run at another press, the second reply
      silent, 8 of 8.  With: `played` and, for the button, the new run 0.34-0.38 s after the PC's command, the second
      reply heard, 8 of 8.  Heard: the reply found in the Echo's own microphone by cross-correlation, 0.12-0.15 s after
      it was sent in all 8; without the change nothing over chance.
      Two more of the same kind, found in review (2026-12-29, PC tests only, the same file's `ahead()`, `earlier()`, `restarted()`):
      with one reply ended and the next already sent, the cut stopped at the first's Q_STOP, the next played over the
      button's run and its Q_STOP ended that run; the cut now covers every Q_STOP queued (`cut_stops`), with a `played`
      each.  And under `-w remote` a `wake_cut` from a reply that got no audio-stop kept the next reply's from ending the
      run, cut or not: `core_tts_begin` clears it when no Q_STOP is queued.  Open, as before: when the first of two replies
      sent ahead plays out uncut, its Q_STOP ends the run while the second plays, and the button or a "stop" then finds
      the Echo idle and does not cut it.
- [x] CI's flaky PC tests (2026-11-29).  A pull request's run (46203898067) had five fail at once (wifi, radio,
      arb-duck, screen-9, improv), more than `tests/run.py` runs again (`RETRY_MAX` 4), so none did; in 40 runs before
      it 18 tests had been flaky at least once (zigbee, sendspin-9 4; sendspin, improv, dropin 3).  The load: all 69 at
      once on CI's four cores, `unit`'s compiles among them (228 s of the run's 278).  Now `unit` has a runner of its
      own (the `test` job's matrix `part: [tests, unit]`, `tests/run.py --skip unit`).  Each failure's cause:
      `fake_web_wifi.py` polled root's switch 200 times (~10 s; root's stand-ins are programs of their own, still
      "applying" there in all three CI failures) and root then looked for the connection 8 times while the test saw
      "waiting" only through the page (by the clock now, 120 s, and `WIFI_REACH_SECS` 600 where it is meant to
      connect); `fake_radio.py` blocked its own event loop with the page's calls while zbair, zigbeed's RCP, runs on
      it: zigbeed waited for spinel answers, radio.c's 3 s on its control socket said `up: false` (the calls in
      threads now; reproduced with zbair slowed 0.15 s a read); `fake_ha_arbitration_duck.py` counted playback over a
      fixed 4 s from the command while the media began 1.06 s late (waits for 3 s played now); `fake_improv.py` read
      the log before clock.c's reader had written the line (waits 3 s for it), and its controller's one queue of
      replies for every link let a leftover pass as a new phone's answer (a handle per link, replies matched by
      opcode); screen-9 was hassmic's own: a "ready" read while the writer waited on a full pipe (the setup band fills
      64 kB in ~0.3 s) left `ready_at` 0, so its hang counted as a start that failed: given up after 8, not 3
      (screen.c takes it after the write; `fake_screen.py`'s hung UI says "ready" a second late at its second start,
      8 hung on the old code).  Locally: the seven touched tests, `tests/run.py --skip unit` 68 of 68, `make unit`.
- [x] CI's tests sharded, no reruns (2026-12-08).  The last 100 runs (re-runs included) all had tests fail under the
      load of 70 at once on four cores, hidden as "flaky" by the rerun alone.  Read failure by failure: three were
      hassmic's own races (microWakeWord's delete against its load, `mww_settle`; ring live's SIGTERM between a lit
      frame and its mark; the Show's pattern age negative from a clock read outside the lock: commit a7a85a92), the
      rest checks that ran ahead of what they checked, mostly a log line read before clock.c's reader wrote it
      (8af9e966); left as load only: the Drop In window, plugins-call's 777 Hz, timer-sound, wakealign, arb-rounds,
      sendspin's drift sign, which pass at two at a time.  Now `prepare` builds once and hands `build/` and the
      packages on, eight shards run `tests/run.py -j 2 --strict --shard K/8` packed by `DURATIONS` (alone: 3298 s in
      all, the longest shard 216 s), `unit` in two halves.  Locally `tests/run.py -j 8 --strict`: 75 of 75.
      Then the path to the shards: the PC builds as one object per file in `build/host/`, shared by `hassmic-host`
      and `hassmic-host-screen` (one cc over ~100 files was 42 s each, one file after another; `make -j4 host-tests`
      22.6 s, binaries byte for byte the old ones), and `ci-root/` in the Actions cache per runner image (apt 15 s at
      the median, 242 s at worst).  act: both the miss and the hit (no apt, the build against `ci-root/` alone).

- [x] CI's reruns (2026-12-30).  27 failed jobs in the runs of 2026-12-25 to 30, read one by one; the tests, not
      hassmic, but for `bt-reconnect` below.  Fixed on main before: wake-sound-auto (3), plugin_broker's worker, plugins-community's login, two of
      unit-ringlive's.  Pull requests' own, fixed there or not seen on main: setup_firebreak (2), plugins-sync (2),
      dropin, esphome-timers.  The rest, each fixed in its check: `ring-live` counted kicks at 80
      where their tops, by the frames' phase against the beat, begin just under it (twice; now a rise over 60 after a
      fall under 30); `ring-live-acs` asked for the light's colour where the design's was meant (FF3700, not FF3800:
      it passed on the picture before and failed when the design was quick); `plugins-net` wrote twelve values while
      its bucket got one back a second (now until one is refused); `hfp` connected before the port was open;
      `zigbee` took the last run's socket for the new one's, and its failure then hung for 300 s on zigpy's database
      thread; `arbitration` read a log line that came after what it waited for; `web`'s press came at the very end of
      the quiet time it was to extend; `arb-ringstop`'s limits had no room for a late datagram; unit-display looked
      right after a minute changed or before the dot; unit-ringlive's fade and unit-ring_band's second frame had fixed
      times.  unit-http's `localhost.` is the system resolver's to
      answer, and once it did not (asked again now).  Common to several: CI's `/tmp` is a disk, a PC's often a tmpfs, so files synced one after another cost
      seconds there only: a tmpfs in CI too now.  unit's timed tests run after the compiling ones.  One 503 from
      GitHub as setup-uv read its versions: `.github/actions/uv` asks up to three times.  Not explained: sendspin-9's
      drift +72.7 ppm where -15 is usual (once, 2026-12-25), and unit-ring_band's failure did not come back with
      syncs slowed to 0.6 s; if it does with the 20 s frame, look at `rd_apply`.
      `bt-reconnect` failed once here with twelve tests at a time, and that was hassmic's own (`a2dp.c`): `src_paging`
      was set after `hci_cmd` had returned, which handles what arrives with the command's status, so a page's end read
      in the same go was missed and nothing was paged for `PAGE_MS` (15 s).  The speaker's `out.paging` was the same
      with no time limit at all, the cancel's `src_cancelled` too; all three are set before the command now.  The test
      sends status and end in one write (failed every time before), for the speaker and the cancel too.  Review found two things
      that order brought: a page that had ended by itself as the cancel went out passed for a cancelled one (now by its
      status, 0x02), and a speaker connecting by itself as it was paged was secured at once in place of after 1.5 s.

## Cannoli local port — 2026-11-13

See `devices/cannoli/README.md`.
Cross-build, stock Pryon emulation, ARM Wyoming and host ESPHome tests pass.
Rooted stock A now boots with headless TWRP B retained. Host-backed UBI writes,
overlay startup, root USB ADB, Wi-Fi, encrypted Home Assistant adoption, Music
Assistant pairing and microphone capture under enforcing SELinux are verified.
Since then (entries below): the light ring, the light sensor, the buttons, the wake
word and echo cancellation in a room, all checked on our unit (2026-11-15).

- [ ] **Stock LED animations (ledcontroller) on our unit, 2026-11-14.**  ledcontroller now runs (it was stopped at
      post-fs-data), but its LED HAL never comes up: `aceLedMgr_init: mpcClient_init failed: -2` after 5 s, `openHal
      ... result is -10006`.  The ring's animations are played by the LED manager in the SCP firmware (`scp_a`, loaded
      by BL2 = `brhgptlk`, not by the kernel: remoteproc's own `scp.img` request fails on stock too), reached through
      `/dev/tinysys_ipc_2`.  The SCP does not run here: no `SCP is ready`, every SCP mailbox interrupt at 0 in
      `/proc/interrupts`, and the IPI ledcontroller sends is never acked (`tinysys_ipc_tx_timeout_timer_callback ...
      Aborting Head=0 from 5016 msecs ago`).  `scp_a`/`scp_b` are 8349's byte for byte; BL2 is not: this unit keeps
      its launch BL2 (README "Arrival day" 1a), and 8349's BL2 has more around it (`enable all memory size emimpu`,
      `amzn_cpld_reset_reg_i2c`, FIT range and integrity checks).  The 8349 SCP is an SRAM part (0x280000) plus a DRAM
      part (0x48000000, `tinysys_mem_region`); likely the launch BL2's EMI MPU leaves the SCP out of that DRAM and it
      faults before its ready message.  Not proven (no `/dev/mem`).  The fix would be 8349's `brhgptlk`, which needs
      the shadowed U-Boot to pass that BL2's added FIT checks (the first unit came on 8349 and boots).
      Meanwhile: the boot swirl is the kernel's LED trigger `boot-anim` on each LP5036 module, which the HAL would
      take off; main.sh `leds()` takes it off at the satellite's start.  ledcontroller sets `PUFFIN_START` after its
      HAL gives up, after the satellite started: netwatch's `alexa_back` stops Alexa and the cloud daemons again.

- [x] **8349's BL2 flashed, the SCP runs, 2026-11-15.**  The fix the entry above points at, applied and verified.
      `brhgptlk_0..3` are raw MTD partitions (mtd0/2/4/6, 0x40000 each, interleaved with `reserve_0..2`; everything
      else is the one big `ubi0` MTD) — not UBI volumes, and invisible from the running OS (`/proc/mtd` empty there):
      TWRP is the only write path.  From TWRP: `dump_image brhgptlk_N` (the four launch copies byte-identical,
      38ffa88a…, kept at `firmware/cannoli/lk-launch-backup/` for rollback), then `flash_image brhgptlk_N` with the
      8349 image (86e7da89…), readback-verified per copy before the next.  First boot after: the shadowed U-Boot
      passes 8349 BL2's FIT checks as on the first unit, and `dmesg` has `mtk-scp 280000.scp:
      [scp_A_ready_ipi_handler] SCP id: 0` — the first `SCP is ready` on this unit — with tinysys-ipc probed and
      buffers registered.  `ledctrl -s setup-mode` is accepted with the HAL answering.  Custom LED designs stay
      unported (the ACS `.animation_bin` format); stock animations are ledcontroller's again.

- [x] **Installs by others, 2026-11-20/21 (issues #213, #216), and the README after them (PR #212, issue #221).**
      #213: a factory-new 2022 unit (antirback tee 2, lk 1) stopped at `mcupm_a` as the README says, with
      `scp_a` != `scp_b` and `mcupm_a` != `mcupm_b` (slots of different eras, unlike #200's identical pairs);
      `cannoli-upgrade`, then the BL2 step (the zero-padded readback hash matched on all four), then the install.
      #216: a Dot on NS6573/7577N (built 2026-06-12, U-Boot 2019.04-ge2847f4130) stopped at `tee1`: both TEEs
      differed from 8349's, `mcupm_a` and `scp_a` matched; `cannoli-upgrade` and the install, and the ring worked
      without the BL2 step.  So the upgrade is for any build before 8349, not the launch firmware only, and a TEE
      that differs says nothing about BL2: the README now words both so.  #221 (and #213's "`--ota-parts` needs
      assembling"): the README ran `payload_dump.py` on the OTA download, a zip around `payload.bin` (stored, not
      compressed), which fails the `CrAU` check; `payload_dump.py` now reads the payload inside the zip in place
      (same images as from the bare `payload.bin`, compared on 8349), and the README unpacks the builder's
      `work/inputs/stock.zip` into `firmware/cannoli/unpack/parts`, which `--ota-parts` takes whole.  PR #212's
      point, kept: every block of the README says which checkout it runs in (`cd ../<checkout>` first).

- [x] **Setup from a phone (Improv) on cannoli, 2026-11-15, after a reset, the HA app on Android.**  Three faults, the
      BLE side fine throughout (phone connected, credentials taken, the trailing space a phone keyboard adds dropped).
      1. `wifi.sh lease()` went by `init.svc.dhcpcd-wlan0`, which init sets only at a service's first start: none on
      an Echo with no network since boot (wifisvc starts dhcpcd once it has one, wifi.sh stops wifisvc), so the switch
      took it for a model without dhcpcd, never asked for a lease and gave up after 30 s (`noaddress`).  Now started,
      and the property only tells whether init has the service.  2. `dhcpcd -n wlan0` to a running dhcpcd (init's
      `-AdLK`) answered `wlan0: waiting for carrier` for good: a control command's arguments replace the daemon's, so
      link checks were on, against the carrier read at its start (no network) and never again (`-K`).  `dhcpcd -n -K`
      sent one DISCOVER, the next 64 s later (backoff since its start) and without `-L` took an IPv4LL address.  Now
      `stop`/`start dhcpcd-wlan0` for every lease: init's arguments, the carrier read anew, backoff from 4 s (and the
      addresses dropped between: init stops with SIGKILL, the old address stayed beside the new lease, a stale
      10.99.0.5 first in ifconfig in a test on the Echo, so a switch between networks would never have matched); the join
      took 9 s (DISCOVER to ACK from 192.168.100.1).  Every model's switch goes this way now; the Dot 2's RENEW in 1 s
      by `-n` is not measured again with the restart.  3. After a failed switch the error characteristic kept
      UNABLE_TO_CONNECT until the next command; the HA app said "unable to connect" at once, with no command reaching
      the Echo, then once more on a switch the Echo finished (provisioned, result sent).  improv.c clears the error on
      each connection.  That the app reads the error as it connects is inferred from those two, not from its code.
      Tests: fake_wifi_tools.py has init's service states (`svc`: none until started) and the stale carrier (`-n` from
      a dhcpcd started off a network gets no lease); fake_improv.py starts with no dhcpcd, reboots while the network
      is away, and reconnects after the wrong password (error 0, authorized).

- [x] **PowerDaemon crashed every 25 s on cannoli, 2026-11-15.**  SIGSEGV, fault addr 0x30, in its night mode
      (`libPowerZTSPowerSavingService.so`, ZTSPwrSavingSubservice::work): `TimeServiceClient::create` connects by AIPC
      to `com.amazon.puffin` (PuffinApp, stopped by the satellite), logs "Failed to connect to uuid com.amazon.puffin",
      and work() goes on with the null client.  Each life: ~4 s waiting for `lab126.service.shm`, Arcus remote config
      and Minerva metrics set up, crash ~20 s in.  sntpd running does not help (it was tried).  Only cannoli has
      PowerDaemon.  Now in cannoli's `CLOUD_SERVICES` (stopped by lockdown.sh); pwrsvcd stays.  Checked with it
      stopped: hassmic restarted, mic audio and the self test 1.5 s after its start, HA linked again (nothing waits on
      it, unlike perfmonitord for the mixer).  Lost: Amazon's night mode power saving.

- [ ] **Cannoli port review on the device, 2026-11-15** (the log, logcat, sysfs; nothing needing hands on the Echo).
      Fixed: the mute latch's input is `gpio-privacy-state` (SW_MUTE_DEVICE, event1; the button `gpio-privacy-button`,
      KEY_MUTE, event2), not `gpio-privacy`, so only the state file's once-a-second look saw the button;
      `enable-gpio-toggle-duration` is 0x32 = 50 ms in the device tree (athena's 1000), no `privacy_button` needed.
      The thermal zone is `soc_max` (no `mtktscpu` on 5.4; zones soc_max, cpu_little0, cpu_virtual, wifi_temp,
      amp_temp, ap_ntc0..4; display_virtual and cpufilter_virtual unreadable).  The attestation module's idme noise
      comes without its eMMC line here (NAND), two lines, which the log filter now drops too.  Benign: `micAsr rate=-1`
      (as on donut), mesh_btal/halo_regiond/ace_net_mgr/MinervaShim errors (the cloud daemons stopped), the thermal
      HAL failing on the two virtual zones.
      Done since (2026-11-15, same day):
      - light sensor: the ams TSL2540 (`iio:device0` of i2c 4-0039, `in_intensity0_raw` visible, `in_intensity1_raw`
        IR) as stock's `libacehal_ambientLightSensor.so` makes lux (calc 0x4318, getLux 0x4430): a row of 8
        coefficients picked by idme alsparams' `capcolor` (4 here), two linear forms of the channels blended by
        smootherstep on IR/visible, over real gain (calibscale 256 -> 128) x integration time in ms; then a line through
        the unit's factory points in idme `alscal` (counts at 20 and 400 lx, hex, at alsparams' gain and time).  No
        alscal: stock answers 0 for good, here no reading.  Stock's `alsctrl` reads idme only with -P/-C; without them
        it takes row 0 and no calibration (its 278 for a room where the HAL says 53).  Checked on the Echo, as puffin:
        2462/331 -> 66.2 lx, alsctrl with idme's data 66; lux.h, `tsl2540:` in `board.light_sensor`, lux_test.c.
      - speaker gain: `Speaker Volume A` of the MAX98396 (i2c 3-0038), the kernel's TLV read on the Echo: DB_RANGE
        0..17, DB_SCALE 400/100 = +4..+21 dB, 1 dB a step; vendor mixer_paths.xml sets 10 (+14 dB); `Digital Volume
        A` 126 = 0 dB.  No stock library names the control (libasp and libaudioCtrl only print a volume): nothing moves
        it with the volume.  Offered up to 16 (+6 dB), cronos' rule, until someone has listened at full volume.
      - Wi-Fi power save: the driver's default is power save (`iwpriv wlan0 driver get_power_mode`: enforce 3 = none
        enforced, system mode 2); stock's wifisvc sends `DRIVER ENFORCE_POWER_MODE 0` (CAM) while pwrsvcd holds a
        perflock and 3 after (libacehal_network_all.so applyPowerSaveMode), and with wifisvc stopped every request
        failed (-8).  100 UDP round trips from the LAN (a datagram echo on the Echo): power save median 4 ms, p90 26,
        p99 115; CAM 3, 6, 14; pings 1.1 s apart max 23.6 / 5.6 ms.  Broadcasts were not measurable from the PC (another
        subnet); in power save they wait for the DTIM beacon.  device.conf `WIFI_AWAKE`, sent by netwatch whenever the
        driver does not report it; it held over a reassociation.  Other models' drivers not looked at (biscuit: CAM
        from boot, 2026-10).
      Checked by hand on the Echo (2026-11-15): the buttons (action, volume up/down: KEY_HELP/VOLUMEUP/VOLUMEDOWN on
      `gpio-keys`; mute), the wake word and echo cancellation in a room, the light ring (HA's light and effects, the
      turned listening ring, designs from the settings page).
      Open:
      - the volume curve (the Dot 2's stands in): needs a measurement with a microphone beside it; ADC TLV320ADC5140
        (4-004c).
      - Bluetooth audio both ways.  From a phone: works (2026-12-05, a user's Dot 5, issue #309, on
        2026.11.19.221549: an iPhone over AAC, delay reporting and AVRCP; 19 minutes in two stretches with a pause
        from the phone, 20 one-minute reports all "ran dry 0 times", longest packet gap 71 ms, buffer 142-169 ms,
        source clock -32/+52 ppm; nothing heard).  To a speaker (`btout.c`, the mixer's `A2DPSourceConnect`): untried.
      - Wi-Fi motion: done (entry below), a walk past it and a night still to watch.

- [x] **Cannoli's light ring: our animations and Home Assistant's light, 2026-11-15.**  The format (a background
      agent from libace_ledmgr.so, libacehal_led_interface.so, ledcontroller and the SCP image; every stock file
      round-tripped): `<i>.<name>.animation_bin`, big-endian "animagic" "totl" <frames>, per frame an optional "loop"
      and "fram" <ms> + 12 x RGB, donut's text byte for byte (25 of stock's identical to donut's); index files
      acs_animation_list/count/name_list (the SCP's slot i = line i; names = what is playable), acs_auto_stop_conf (1
      exactly for stock's whose loop is black, all 115) and layer_config_common.txt (the JSON flattened, byte for
      byte); all sent once at ledcontroller's start (HAL `led_initAnimation`, AMF over /dev/tinysys_ipc_2).
      Limits, on the Echo (a test set swapped in, ledcontroller restarted, "openHal ... result is 0" or -10006):
      hassmic's donut-like set (772 animations, ~530 kB on the SCP) refused; 400 tiny ones loaded, 440 not, so a
      count limit near 400 (the 800 kB heap aside); a refused init leaves the LED manager refusing stock's set too until
      a reboot.  Way round: `aceLedMgr_updateAnimationData(name, data)` replaces a loaded animation's frames, any length,
      while it plays (seen: a 1-frame animation became a 24-frame green pulse in place), but only from the process
      holding the session: ledcontroller.  So `libhmled.so` (src/ledshim/) preloaded into it, serving
      "@hassmic-led" ("<name>\0<data>", the daemon's uid, hassmic_ names, frames checked).  LD_PRELOAD was ignored
      for init's ledcontroller: its file capability (CAP_WAKE_ALARM, CapEff 0x800000000) makes the exec secure; root
      runs a copy without it (main.sh ledc_start), the capability given as an ambient one (`runas -C WAKE_ALARM`,
      which leaves the exec as it is: pull request #272, 2026-11-30).  Without it the HAL came up and played as stock's
      here (2026-11-15), but on three units of a contributor's (their SCP put on 8349's image by hand, issue #271)
      every pattern logged "PowerServiceTimer: Error while creating alarm timer" and the ring kept one frame of the
      first pattern for good, patterns piling up as active; with it all three animate.  Not read back on an Echo yet:
      the capability in the process's status and the log line gone.  Our set: the listening ring turned 12 ways, the Assistant's volume steps, designs, and two light slots
      (hassmic_light_a/b, auto-stop 0), 183 animations with stock's, ~43 kB; the light drawn as one animation (effect,
      fill, LED by LED) into the slot not shown, then shown, the old one unset.  On the Echo: shim guards (root: no
      answer; a stock name: -1001; ours: 0), and Home Assistant's light, effects, fill and the wake word's hand-off
      checked by eye.  tests/fake_ha_ring_acs.py.  Designs from the settings page checked on the Echo too
      (2026-11-15).

- [~] **Cannoli's ring dark after a power-up, issue #424, 2026-12-24.**  One of a reporter's five Dot 5s, once:
      ledcontroller-hm ran, `led_interface_hal_initialized = 0. Bailing out`, every update answered -25; a reboot
      cured it.  From the 8349 libraries, disassembled: -25 is "not initialised" (`aceLedMgr_updateAnimationData`,
      `_getLedState`), the flag set only by an `aceLedMgr_init` whose `mpcClient_init` worked; the HAL's
      `led_initAnimation` calls init again after a -1, five times 2 s apart, and gives up at any other error; nothing
      tries again after that, and ledc_watch only looked whether the process was there.  Now libhmled.so wraps
      `aceLedMgr_init` and ends the process once it failed for good (the HAL's own tries left alone); ledc_watch logs
      the shim's line from logcat and starts it again, init's at the third death as before.  `ledc_start` waits until
      the ledcontroller before is gone and is under a lock (satellite start and netwatch are two processes): an
      overlap of two clients of the SCP, or one killed in its init, is the suspected cause, not proven.  And
      ring.c `level_check`: a ledcontroller started again has auto brightness on, so a fixed level is set again once
      its LED manager answers ("?up"), and 10 s later once more.  `make unit-ledc`, `tests/fake_ha_ring_acs.py`; the
      lock also under the firmware's own mksh and toybox flock in qemu.  No reboot by itself (the reporter's patch had
      one).  Not covered: a HAL that gives up before it calls init (its animation files, memory), an init that never
      returns, and the fixed level once init's own ledcontroller runs (no shim to ask).  Open: nothing of this ran on an Echo; whether a new process cures the real failure is not known (the
      reporter faked theirs); a set refused for its size needed a reboot (entry above).

- [x] **Wi-Fi motion on cannoli, 2026-11-15.**  The driver, `wlan_mt76x3_sdio.ko` (MT7653; MediaTek's gen4m code with
      a mac80211 side for eero's mesh), has athena's RX path byte for byte where it counts: `nicRxProcessDataPacket` calls
      `nicRxFillRFB` once (+0xa0), the RFB's group-valid byte at +16 and group 3 at +32, `nicRxGetRcpiValueFromRxv` reads
      RX vector word 3.  So `hassmic_rcpi4m.c` with its 32-bit defaults; four things in the way, each found on the Echo:
      1. The kernel (5.4.86, 32-bit ARM, Linaro GCC 4.9; Android's common kernel) exports no `kallsyms_lookup_name`, has
      no `patch_text` (no JUMP_LABEL, KPROBES, KGDB) and read-only module text (STRICT_MODULE_RWX), `set_memory_rw` not
      exported.  `HM_DRIVER_SYMS` (device.mk `KCFLAGS`): the two functions from the driver's own symbol table
      (`find_module`, its `mod_kallsyms`, all read through `probe_kernel_read`), each taken only if `sprint_symbol` names
      it at +0; the `bl` written through a `vmap`'d alias of its page under `stop_machine`, the driver's text left
      read-only.  2. Its `struct module` is Android's: `init` at 0xfc in every stock module (14 of them), kernel.org's
      with the same config at 0xd8; name (12), exit (0x208) and size (0x240) agree, the 36 bytes come before `init`
      where ours has padding before the cacheline-aligned `core_layout`.  `tools/kmod-init.py` moves the one relocation
      after the build (device.mk `KMOD_INIT`).  The other structs the module hands the kernel compare equal with stock
      modules' (`file_operations`' fields, `kernel_param`'s 20 bytes).  3. CONFIG_MODVERSIONS: `tools/kcrc.py` reads
      the CRCs out of boot.img (`__ksymtab`/`_gpl` found by their shape, 12-byte entries with 5.4's namespace, each run's
      `__kcrctab` where the 745 CRCs the stock modules carry all sit at their index; 4740 + 4984 exports) into
      `devices/cannoli/Module.symvers`; on athena's boot image it gives that hand-made file's CRCs exactly.
      4. RCPI0 is 255 in every frame: of the two antennas the second one receives (a probe on `nicRxProcessRXV`: word 3
      `0xffff66ff`, RCPI1 101-108 over 20 frames).  The driver itself takes RCPI1 then (word 0 bits 22-23 = 0), and so
      does the module now; the other models' RCPI1 is 255, nothing changes for them.
      Config: boot.img's IKCONFIG, stack protector off (arm-eabi-4.8), the system keyring off (`extract-cert` does not
      link against an OpenSSL without ENGINE; nothing of it reaches a module), LOCALVERSION `-ab0013323246848`: the
      vermagic is stock's.  On the Echo: loaded by hand, then by a push update with `wifi_motion=on`: unicast frames
      RCPI 68-72 (`KIND` 0x14003-0x14006), broadcasts 72 (0x100b); hassmic said
      "available (through the kernel module)", then "still", then "moving".  Not yet: a walk past it on purpose, a night.

- [x] **Cannoli's prepare.sh comes with updates, 2026-11-15.**  init runs `/system/hassmic/prepare.sh` at
      post-fs-data, before it mounts the overlay, so it is the SquashFS copy, and updates put theirs into the overlay's
      upper folder, where init never runs it.  Our unit had the first one flashed (md5 2de1e837..., `set -e`, read
      through a bind mount of `/`) and was reflashed with this one the same day.  Writing
      the SquashFS from the running OS (`system_a` = `/dev/ubi0_9`, the mounted root; no dm-verity) was not tried: a
      failed write leaves slot A unbootable, and the image needs the offline builder.  Made for the Echos flashed from
      now on (ours is the only one and gets reflashed): the flashed copy is a starter.  It runs the update's copy
      straight from `/data/hassmic-system/upper/hassmic/prepare.sh` (written by sysinstall.sh from a verified bundle at
      promotion) with `steps`, before the overlay is up, under `timeout -k 5 90` (init waits for it), so every step is
      updatable, the mount too (made anew each boot by the update's copy).  Taken only when it can be trusted:
      `/data/hassmic-system` a real folder, root's, 0700 (`ls -ldn`; /data is system's 0771, so a system process could
      have put another there), no link on the way, the file root's and writable by root only, the line
      `# hassmic-prepare-api 1`, `sh -n` clean, and toybox's timeout there (else nothing would bound it).  Its own steps
      are the fallback: no update's copy, no `hassmic.conf` (opted out: the update's copy is not run, the overlay still
      mounted as always), not trusted, exit status not 0 (`try` counts every failed step), or no overlay on `/system`
      after it.  `hassmic.storage.ready` is set whatever happened (the first copy, under `set -e`, left it unset on any
      failure: no firewall service, no satellite, USB adb only).  lockdown.sh runs under `timeout -k 5 60` in the steps.
      The interface every later version keeps: the api line, `steps` doing the steps only (definitions only above the
      dispatch), exit 0 only when all did their job, the overlay mounted; steps that can run twice (the fallback runs
      after a copy that failed half way).  Limits: the fallback's lockdown.sh is the update's (the SquashFS copy lies
      under the overlay once it is mounted; as the firewall service's); a time limit kills only the shell it started
      (measured: a background child of it lived on), so a leftover lockdown may run beside the fallback's until the
      firewall service loads the chain anew; an update's steps first run at the boot after its promotion (the self
      test is hassmic's).  On the Echo with stand-ins (paths, lockdown.sh, setprop and
      the mount through a file replaced): no update's copy, a good one (its steps alone), one that does not mount, one
      with a failing step (logged with its real status), a syntax error, a hang ignoring TERM (killed by -k), no api
      line, a link, the folder 0755, the file group-writable, no timeout, no `hassmic.conf` (the update's ignored, no
      lockdown), a first boot (`hassmic.conf` and the mark made): each reached the property, the fallback where it
      should.  The real file run by hand on the Echo as the starter: the upper
      folder's copy ran, lockdown applied, no fallback.  Reflashed (the SquashFS's prepare.sh and /init.hassmic.rc
      byte for byte HEAD's, read through a bind mount), three real boots: the update's copy with a line of its own
      added (the line at boot+18.3: init's run took it, timeout found on init's PATH); one whose mount is gone (its
      line, then "left /system without the overlay", the flashed steps mounted it, storage ready, the firewall
      service and hassmic running); the real copy back (clean).  A first attempt
      for the unit as it is (lockdown.sh, which the flashed copy calls after the mount, running the overlay's
      prepare.sh) was dropped for this.  `/init.hassmic.rc` stays as flashed: Android 7.1.2's init (SDK 25) reads
      every rc once from the SquashFS before `/data` is mounted and has nothing to load one later (no
      `perform_apex_config`, `ctl.apex_load`).  It only runs prepare.sh and starts `boot.sh firewall` / `boot.sh
      satellite` as root in su, all updatable: another user or domain is `runas`, another trigger a script waiting on
      the property, its `on boot` adb properties can be set again later.  A reflash only when those entry points
      change.

- [x] **Cannoli's rollback after a bad promotion, 2026-11-15.**  Every promotion (`sysinstall.sh factory`) overwrites
      the factory copy in the overlay, and boot.sh's fall back (`ota/tries`) only covers an update that never ran a
      minute (main.sh puts tries to 0 once hassmic ran 60 s, healthy or not): one that runs and still cuts the Echo off
      (lockdown.sh, boot.sh or main.sh closing the network) left only the USB cable, i.e. opening the Echo.  Now:
      device.conf `ROLLBACK=/data/hassmic-system`; main.sh `reach_check` (netwatch, every 10 s until it sees one): an
      ESTABLISHED connection in /proc/net/tcp on 26053, 16700, 28928, 28929 or 28931 (listeners are IPv4 only) from an
      address other than 127.0.0.1 puts `boots` to 0 and the running version into `reached` (last 8); first in
      netwatch's round.  A boot before set-up (no state/adopted) or without an address in its first 5 minutes
      (watched a minute at least: a satellite restarted late in a boot excused it at once, seen on the Echo) is excused
      (`boots` one down), only for a version in `reached` (an update that loses Wi-Fi or the address itself counts),
      three in a row at most (`excused`, cleared when reached: one reached once that loses the network later steps
      back after them), and only by a working main.sh.  `sysinstall.sh factory` keeps the copy it replaces as `previous` (cp -a of
      /system/hassmic without the staged .new files; previous.new synced, the old to previous.old, the new into place,
      a cut between the renames finished by the starter) only when its version is in `reached`.  The
      flashed prepare.sh counts boots (init's run only: no overlay yet, /system is the SquashFS) and with `boots` >= 2
      takes one step: (1) `ota/current` not the factory copy's version: dropped; (2) `previous` there: the factory
      copy to `rolled-back`, previous (relabelled system_file first) in its place; (3) else the factory copy aside, the
      SquashFS's shows through; each version taken out into `ota/refused` (main.sh rejects it as a bundle), the refusal
      and `ota/current` before the moves, a swap a power cut left half done finished at the next start, `boots` last.
      Costs: everyone away from the Echo for two counted boots steps back too and refuses a good version (e.g. a
      fresh update, not reached yet, and two power cuts in a row with a router slower than 5 minutes; a newer one
      installs; refused is by the exact version string); `reached` is one connection in a boot, not proof for the next;
      step 3's SquashFS copy runs on the state/ and LED files newer versions left (checked only with a same-day
      flash); the moves and syncs of a step run outside the time limits (local renames, a 5 MB relabel).  On the Echo, stand-ins (paths, the
      SquashFS copy and the mount through files): a walk down over nine boots (unpromoted v3 dropped, v2 to v1, v1 to
      the flashed copy, then "nothing left"), a swap cut short finished, a promoted copy with no previous to the flashed
      one, the overlay mounted already (nothing), a garbage count, opted out; reach_check's excuses and connections
      (not set up, no address at 100 s and 400 s, nobody, HA connected, loopback, listening only, an outgoing one).  The
      real main.sh/sysinstall.sh by pushes: "reached from the network, boot count 0" within seconds of each restart, the
      first promotion keeping nothing (the copy it replaced was never reached), the second keeping the first (4.8 MB).
      Reflashed with 0d8c74a (prepare.sh and /init.hassmic.rc byte for byte), USB cable off, and on real boots over
      Wi-Fi: `boots` set to 2, reboot: "rolled back from 145547 to 145133" (the restored copy from /system/hassmic,
      labelled system_file, ota/current gone, 145547 refused, the firewall check clean, reached at boot+63); again with
      no previous: "145133 moved aside, the flashed copy runs" ("factory from /system/hassmic", Home Assistant at
      boot+63, reached, firewall clean); a push of a newer build brought the newest back.  The SquashFS copy the
      builder made then had no VERSION, libhmled.so, hassmic_rcpi4m.ko or latency (an update's files): on it the light
      ring has no Home Assistant light, no Wi-Fi motion, and the logs say "factory".  The builder's `--port` takes a
      bundle's files whole now, VERSION and update.pub included; this unit keeps the old copy until a reflash.
- [x] Bluetooth chime apart from the words (2026-11-29): `core_bt_device` gated chime and words on "Bluetooth announcements"
      though the chimes have switches of their own (`sound_bluetooth_on/off`, the Sounds card): the chime now always asks
      `sound_request` (its switch decides), only the words follow the announcements setting.  An Echo that had the
      announcements off for silence now chimes until its two sounds are off too (CHANGELOG says so; no migration:
      the switches already say "on").  Test: `tests/fake_ha_bt_chime.py` (`HASSMIC_FAKE_PHONE` plays a2dp.c's report:
      both on, announcements off, a sound off, the words alone).
- [ ] **No USB serial at the install, 2026-11-30** (asked of the firebreak fork upstream, bboe/firebreak#202: no bundle built
      for one unit, no serial typed at the install).  Only one line of one image ever carried a serial, the recovery's USB gadget
      in `init.recovery.usb.rc`; it reports `ro.serialno` now.  `cannoli_twrp.pack`, `cannoli_os.build` and `laser_os.build` take
      no `--serial` and their manifests carry none; gamer-firebreak reads the serial from the loader it starts in RAM (on Laser it also
      finds the Echo by it over adb after the boot, as the one serial given on 2026-11-26 served both), records it in the Cannoli
      backup and takes a bundle made for any serial.  Both device READMEs lose their "find the USB serial" step.  Tests and lint
      pass in the four repositories (gamer-firebreak: 1758 on Python 3.12 and 3.14); nothing pushed.  Open: none of it has run on an
      Echo — that the recovery's `ro.serialno` holds the Dot's serial is to be read at the next recovery build, and an install
      with no serial given on each model.
- [ ] **gamer-firebreak builds nothing from the user, 2026-11-30** (the rest of bboe/firebreak#202: nothing to build, the pieces downloaded and
      pinned as boot-root.zip is).  Measured, all on this machine: the TWRP tree builds end to end on Arch from an empty `work/` (26 GB
      synced, recovery compiled in 1 min 43 s); the publishable recovery is its ramdisk and headless graphics library, which contain
      nothing of Amazon's, as `cannoli_twrp.prebuilt` packs them (`twrp-cannoli-3.7.0_9-0-2026-11-30.zip`, 11,723,559 bytes,
      `124f8820…579c`, the same from a second run); `boot_b.img` keeps Amazon's kernel and is never published.  gamer-firebreak now makes the
      five loaders and packs the recovery itself (`firebreak/cannoli_build.py`) and, given the 2026-11-20 bundle's own inputs, makes all
      eight of its images byte for byte; `cannoli-upgrade` downloads the pinned 8349 OTA and reads the nine images out of it with
      gamer-firebreak's own reader, the same bytes `payload_dump.py` writes.  `ubivol` rebuilt from its source with NDK r21e is the bundle's,
      byte for byte.  The ramdisk differs from the 2026-11-14 build only in the build's date and the account and machine it names
      (`ro.build.user`, `ro.build.host`); it has not run on a Dot.  Decided the same day (Julian): today's ramdisk is taken as working,
      since nothing else differs; a published one names neither an account nor a machine; keyless adb stays.  So the TWRP tree's
      `build.sh` tells the make a fixed pair, `firebreak` on `buildhost` (upstream's published recovery names `bboe` on `github`), and
      the staged archive is that clean rebuild: `41316623…d55f`, 11,723,898 bytes, neither name anywhere in the ramdisk.  A rerun of
      the build after a new commit in the tree had failed in `repo sync` (the shallow manifest checkout); `build.sh` takes that one
      checkout whole now.  Open: where the keyless `adbd` comes from when no bundle is built, and `system_a`, which is to be repacked
      on the Dot in TWRP from `/data` with a static `mksquashfs` and `magiskpolicy` and has not been tried.  The remaining route work
      (the recovery and `ubivol` pins in gamer-firebreak, the repack, the device plugin with its Unlock plan, the upgrade state, the
      `brhgptlk` step) waits on those.
- [ ] **The keyless `adbd` is ours to publish, 2026-11-30** (asked: may Google's emulator daemon be published, and if not, build it).  Google's SDK
      terms pass a component under an open-source licence on under that licence, and Google's own notices name the daemon Apache-2.0.  Built here from
      the public tag (`android-7.1.1_r58`, 29 commit-pinned projects, 3.6 GB), it differs from Google's in 32 bytes (the build ID and the commit hash in
      its version string), so Google's is the public tag's code.  But Android 7.1.1's `adbd` statically links `external/fec`, Phil Karn's Reed-Solomon
      code under the LGPL, through its verity services, and of Google's build there are neither the objects to relink nor the exact sources.  So
      `cannoli-os-builder`'s `adbd/build.sh` builds it without the remount and verity services, and so without that library: 679,524 bytes,
      `8c38b2eb…47e4`, the same from a clean rebuild and from a tree the committed script built from empty; the binary names no account or machine.
      `cannoli_os.adbd_prebuilt` packs it with the notice file of every project linked in (`adbd-8c38b2eb.zip`, 423,866 bytes, `d1cf42b1…`, staged
      beside the other two).  Found on the way: a rerun of the TWRP build in place left `{themeversion}` in the recovery's theme (TWRP finishes it in
      the install step of a module a rerun does not reinstall), which the recovery reads as theme version 0; `build.sh` makes that step run again now,
      pack and prebuilt refuse such a ramdisk, and the rerun then packs to the staged archive byte for byte.  The recovery archive carries GPL and
      LGPL code of the TWRP tree's own build (bash, nano, e2fsprogs, the same Reed-Solomon library in its `adbd`); its release notes are to name the
      tag as the source.  Tests and lint pass (OS builder 78, TWRP tree 53); nothing pushed, nothing published.  Open: this `adbd` has not run on a
      Dot (what has is Google's, the same code with two services fewer); then the `system_a` repack and the rest of the route.
- [ ] **The route without a bundle is written, 2026-11-30** (`system_a` and the rest; nothing pushed, nothing published).  The tools the Dot
      repacks with are squashfs-tools 4.7.5 and zstd 1.6.0, cross-built static for ARM32 with NDK r21e (`cannoli-os-builder`,
      `repack-tools/`), with a stand-in for `pthread_cancel`, which static bionic lacks (it returns ESRCH; mksquashfs cancels its writer
      thread after the last block and never joins it); `unsquashfs -mem 32M` and `mksquashfs -mem 64M` change no byte of the output.  The
      repack, proved without a Dot: TWRP extracts the stock image as root, so owners, modes and `security.selinux` labels survive (as a
      user, unsquashfs applies the umask); the seven edited files are rewritten in place, which keeps each inode's attributes, and equal
      `cannoli_os.system`'s byte for byte; `magiskpolicy` under qemu gives the builder's `sepolicy` byte for byte; the ARM `mksquashfs`
      and the PC's build the same 119,918,592 bytes.  mksquashfs's append mode is no use (it leaves duplicate directory entries, the old
      file first), so the image is built whole.  gamer-firebreak: Cannoli is a device plugin now (`firebreak/devices/cannoli.py`) with a declared
      plan (loader, TWRP to slot B, loader, reboot, the upgrade, the backup, the repack, three writes to slot A, loader, reboot), and
      `unlock --device cannoli` and `stock --device cannoli` are its two targets; `--bundle`, `--serial`, `--check`, `--backup` and
      `cannoli-upgrade` are gone for it (Laser keeps its options).  Found on the way: `brhgptlk_0..3` are raw MTD partitions, not UBI
      volumes, so they are written with recovery's `flash_image` and read with `dump_image`, and only those that differ from 8349's.
      Tests and lint pass (gamer-firebreak 1800 on Python 3.12 and 3.14, OS builder 86).  Open: none of it has run on a Dot (the published
      recovery archive, the daemon built for publishing, the recovery without a serial, the repack on the Dot, the upgrade and the
      bootloader step inside the install, `stock`), and the four releases gamer-firebreak's pins name are staged, not published.  And the port:
      nothing puts it on a Dot rooted this way.  It went on only baked into the OS builder's bundle, `scripts/install-system.sh` refuses
      `cannoli-ubi`, and bboe/firebreak#202 asks for nothing of this port in `/system`.  Two ways, not decided (Julian's call): a
      separate, optional gamer-firebreak step that repacks this port's update bundle in as the builder did, which needs this checkout for its
      policy rules; or a small hook in the rooted stock that starts the port from `/data` after boot, its policy rules baked in.  The
      device page says so up front and keeps the old route's steps folded away.
      Run afterwards against the real cached inputs, with no Dot: gamer-firebreak's own check stopped on `brhgptlk_0`, whose image starts with
      MediaTek's `NANDCFG!` header and not with Android's boot image magic, as the check assumed (the test fixtures carried the same wrong
      guess).  Every image the route writes is pinned by size and SHA-256 now (`STOCK` in `firebreak/cannoli.py`); the bootloader's is
      `86e7da89…`, the one written by hand, and the others equal what `payload_dump.py` read out of the OTA.  From the published recovery's
      ramdisk: it carries `flash_image`, `dump_image`, `sha256sum`, `stat`, `chcon`, `df` and `awk`, its own linker and Android 9's bionic,
      which define all 75 symbols `magiskpolicy` imports; run under qemu against those libraries, the published `magiskpolicy` gives the
      builder's `sepolicy` (`314d75e5…`) byte for byte.  The stock image's labels, read from its xattrs: the root files, `/sbin/adbd` and
      `/sepolicy` included, `u:object_r:rootfs:s0`; `/system/etc/hosts` `u:object_r:system_file:s0`.  The repack insists on both now, so a
      `/data` mounted with one label for all cannot pass; it drops the stock image once its tree is out (253 MB unpacked, so `/data` holds
      about 385 MB at the peak); and `unsquashfs` and `mksquashfs` get half an hour where other recovery commands get three minutes, and
      say what failed when they do.  The four staged files sit in gamer-firebreak's cache under their pinned names, hashes checked, so a Dot can
      be tested before anything is published.  Then the data partition: recovery mounts none, since its mount table names
      `/dev/storage/by-name/userdata`, a link only Amazon's own `init.nand.ubi.rc` makes (`ubi0_12`, per that script: `uboot_a` 0,
      `uboot_b` 1, `tee1` 2, `tee2` 3, `idme_nand` 4, `persist` 5, `misc` 6, `boot_a` 7, `boot_b` 8, `system_a` 9, `system_b` 10,
      `cache` 11, `userdata` 12, `mcupm_a` 13, `mcupm_b` 14, `scp_a` 15, `scp_b` 16).  gamer-firebreak mounts it now, `ubifs` with stock's
      `noatime,nosuid,nodev`, and asks for room from the stock image's own numbers: 131 MB beside the 253 MB tree unpacked from it, then
      the tree beside the 120 MB image, a tenth for UBIFS: 415 MiB, where 800 MB was asked for before, which no Dot has.  That no volume
      is larger than 512 MiB follows from the inventory gamer-firebreak ran on the unit on 2026-11-20 (`backups/cannoli-keyless-20261120`,
      made through `Recovery.volumes()`), which refuses any volume above that and passed.  The check runs before the upgrade asks about
      the eFuse.  **Read on the unit over adb (2026-11-30, `scripts/adb-wifi.sh`; the Echo Show's `/api/hello` lists the household's
      Echos, the Dot at `192.168.103.82`; `secrets/ota.host` is the Show's): `/data` is `/dev/ubi0_12`, `ubifs
      rw,seclabel,nosuid,nodev,noatime`, 183,688 KiB, 126,104 used, 57,584 free — 179 MiB as a filesystem.**  The volume is 791 erase
      blocks of 252 KiB (194.7 MiB raw); the NAND is 2024 erase blocks, under 500 MB; 467 MiB of RAM.  The table is Amazon's own
      (`ubi0_12` is `userdata`, as `init.nand.ubi.rc` says; `cache` and `persist` 20 blocks each, `system_a` and `system_b` 508,
      `boot_a` and `boot_b` 53, `uboot_*` 4), and on this unit `system_b` is the 2022 launch image (2,834 inodes, made 2022-11-03),
      not 8349's.  The data partition holds 83 MB of this port (`/data/local` 64 MB, `/data/hassmic-system` 19 MB) and 69 MB of `davs`.
      So the repack on the Echo, as designed, cannot run on any Dot: the tree alone (253 MB) is larger than the data partition, and a
      fresh Dot has no more of it.  gamer-firebreak stops there before anything one-way and says so.  The ask of bboe/firebreak#202 (nothing
      to build, no builder) still stands, so the image is to be made another way, not decided (Julian's call): on the PC, by gamer-firebreak
      itself, in Python — the stock image's blocks copied as they are, only the metadata and the nine changed files written anew, the
      one policy patch still run by `magiskpolicy` in recovery's RAM, the result pushed to `/tmp` and written as the old route wrote
      its image — which needs no tool, no privilege and no room on the Dot, and runs on Windows too; or on the Echo, by a new static
      binary that does the same from a stream of the stock image, which keeps to the letter of the ask at the price of a component
      to publish.
- [ ] **The image is built on the computer, and the port goes on as a layer, 2026-12-01** (decided, Julian's call: the best answer for gamer-firebreak and
      for this port alike, complexity no object; nothing pushed, nothing published).  gamer-firebreak reads the stock SquashFS image and writes the
      rooted one in Python, on the PC (`firebreak/squashfs.py`: the layout of `mksquashfs`, checked against the reference tools on Amazon's
      image and on one they made, `unsquashfs -pf` descriptions alike), with the seven edits the OS builder made; the one policy patch is still
      `magiskpolicy`'s, run in recovery's RAM on the stock policy and then each step's rules; and before a byte goes to flash, recovery
      loop-mounts the image it holds and the Dot's kernel reads the changed files back.  A port is an optional layer
      (`unlock --overlay LAYER.zip`): a ZIP with `overlay.json` naming files (each taking the owner and label of a node the image holds), init
      files to import and policy steps — rules for `magiskpolicy`, or a mirror script that is given the printed rules and runs on the computer
      gamer-firebreak runs on.  This port ships one made from its own release bundle (`scripts/overlay.py pack`): `hassmic-cannoli-overlay.zip`
      beside the bundle in every release, packed in CI's build job and held by the release job to that one's bytes; it holds what the OS
      builder baked in — the bundle's files under `/system/hassmic`, `update.pub`, the key the bundle is signed with (the
      release key's public half for a released one, which CI names; an owner's `secrets/update.pub` for one of their own, taken by
      itself when it verifies the bundle's signature), `VERSION`, `/init.hassmic.rc`, and install-system.sh's chain for the Dot with the mirror script
      after each rule file.  `scripts/content-id.sh` hashes that layer for cannoli, so a rule changed publishes too.  Without a layer the
      Dot is plain rooted stock, as bboe/firebreak#202 asks.  Checked without a Dot (2026-12-01): the real stock image, the published `adbd`
      and `magiskpolicy` under qemu-arm, and the layer of `build/cannoli/hassmic.bundle` (2026.11.26.115857) give 125,034,496 bytes in
      7 s, under the 131,088,384 of the volume; with the rule files the OS builder's image of 2026-11-20 was built from, the chain gives
      that image's policy rule for rule (27,881 printed lines alike once sorted; the binary differs in 1,158 bytes, the order of
      entries: another build of `magiskpolicy`, NDK r29 against r21e); the port's files have the builder's modes and labels and
      `system/bin`'s owner, root:shell, as `sysinstall.sh` writes them (the builder wrote root:root), and `/system/hassmic` carries
      `system_file`'s label, which the builder's directory lacked; gamer-firebreak's `init.firebreak.rc` is imported before `/init.hassmic.rc`
      and the builder's after it (both set the same three properties on boot).  Tests and lint pass on both sides (`tests/overlay_test.py`
      here; gamer-firebreak's on 3.12 and 3.14).
      Corrected the same day, on Julian's word: no personal key of his in git or in a public layer.  `keys/update.pub` is out of the
      tree; a layer's `update.pub` is the key its bundle was signed with — the release key's public half in a released layer (CI names
      `RELEASE_PUB`), the owner's `secrets/update.pub` in one packed from a bundle of their own, which `scripts/overlay.py` takes by
      itself when it verifies the bundle's signature.  And the Dot runs nothing of the SquashFS tools now: they left the tools archive
      with their build (`cannoli-os-builder`, `repack-tools/` gone), which holds `magiskpolicy` alone, the same bytes as before:
      `cannoli-tools-0ff82b74.zip`, 163,912 bytes, `7a637662…`, staged and pinned in gamer-firebreak (`tools-0ff82b74`, unpublished).
      Then, on Julian's word that only gamer-firebreak, this port and the TWRP tree's prebuilt archive are left: cannoli-os-builder is
      retired.  Its three publishable artifacts moved to `twrp_device_amazon_cannoli` with their scripts — `adbd/`, the daemon's
      manifest, patch and build, and `cannoli_twrp.adbd_prebuilt`; `cannoli_twrp.tools_prebuilt`, with the Magisk download it lacked
      (`--fetch`); `ubivol/`, whose `build.sh` gives the staged `ubivol.img` byte for byte with echo-dot-assist's NDK — and gamer-firebreak's
      pins name that tree's releases for all four files.  The hook's assembly (`uboot_buttons.S`) went to gamer-firebreak's assets, beside
      the patch tables it explains.  The daemon's archive was not rebuilt: its notice still names cannoli-os-builder, whose script
      built it, and the packer keeps that text so a rebuild gives the same bytes.  Open: none of it has run on a Dot — the image
      built here, read back by recovery's kernel, the layer with it — and the four staged releases are still unpublished, now from
      the TWRP tree's repository.  `stock` writes both slots from the OTA since the same day, slot A first: TWRP and the rooted
      bootloaders gone, userdata kept, as the other devices' `stock` means it (Julian's ask).

- [ ] **First run on a Dot, 2026-12-01.** Julian's Dot, in recovery over the soldered wires; nothing pushed, nothing published.  `stock` wrote
      Amazon's 8349 to slot A, and slot A held the OTA's system, boot image and bootloader afterwards, by hash; the Dot came up in stock
      Fire OS with adb off.  `unlock --device cannoli --overlay` then took gamer-firebreak's own loaders through the bootloader's USB loader
      (the prompt had been hidden under a progress line, and `--device cannoli` had not named the route: both fixed that day), booted the
      published recovery, which names no builder, backed up slot A, slot B and `misc`, patched the policy in recovery's memory with the
      published `magiskpolicy`, built the image on the computer and pushed it — and stopped at the readback, twice, on things only a Dot
      could show.  (1) The writer padded nothing: an image of 125,032,367 bytes is cut to 125,031,936 by a block device, which holds
      whole 512-byte sectors, and the kernel refuses a filesystem whose `bytes_used` lies beyond its device.  `unsquashfs` reads files,
      not block devices, so every check without a Dot had passed.  The writer pads to 4 KiB now, as mksquashfs does; the image is
      125,034,496 bytes, and four small images by the reference tool and gamer-firebreak's, mounted through a loop device on the Dot, showed
      which was which.  (2) This recovery's toybox 0.7.6 gives a loop device only to `losetup -fs` with the file in the same call; `-f`
      alone fails on every free device, and says so on stderr, which the shell never brought back: it does now, with its last line.
      With both fixed, gamer-firebreak's own readback read every changed file of the real image back through the Dot's kernel, alike, in 5 s.
      The run again: slot A got the rooted image, the stock boot image and the rooted bootloader, read back and compared; select-a, and
      the reboot; the new system started (logd's file of that boot is on /data, 14 s after the reboot).  Then the route, seeing
      nothing on USB and the RAM loader's fastboot for a moment, went straight back into the bootloader stage 20 s into that first
      boot, asked for a power cycle, and wrote TWRP to slot B again; in recovery it then had nothing left to do in that run and
      waited its ten minutes in silence.  Slot A still holds the written image (the system and the bootloader not the OTA's, the
      boot image its).  The route waits for the new system's adb now, for up to ten minutes, before it says so and stops.  Not yet:
      the first boot seen through to its adb, and this port started from the new image.
      Fourth run, 16:07: through.  Root adb over USB with no key, SELinux enforcing, slot A, `/system/hassmic` at
      2026.11.26.115857 with 75 files, `init.rc` importing `/init.firebreak.rc` and `/init.hassmic.rc`, and the port answering a
      voice request ten minutes after the boot.  The route has run on one Dot from end to end; the other Dots, an older unit's
      firmware upgrade and bootloader step, and `stock`'s slot B have not been seen.

- [ ] **A guided setup (PR #431, 2026-12-25).**  `devices/cannoli/setup.sh`: gamer-firebreak's checkout and udev rules, the
      newest release's layer (held to the SHA-256 GitHub lists), the wiring, `firebreak unlock --overlay` on the person's own
      terminal, then the satellite, the Wi-Fi, preset and fixed address.  Asked: the release's layer or one built here
      (`port-bundle.sh` with `STUBS=1`, `overlay.py pack`, the owner's key in it); the Wi-Fi typed on the PC (root's
      `wifi.sh join` by the settings page's request, over adb) or from a phone.  No `ROOTED_SKIP`: root alone does not
      say the port is there (`port_there`: the model and `/system/hassmic/VERSION`), and a Dot rooted without the layer goes through
      gamer-firebreak again.  Checked with stand-ins only (`make unit-setup_firebreak`).  Not yet: any run on a Dot.

## Plugins — 2026-11-18

Design, decisions and state: `docs/plugins.md` (section 13: what is built, what differs, what is left).

Built and passing on the PC: the launcher (`plugrun`), the filter from `sdk/filter.def`, the broker, packages with
the action button, the Plugins page, `files` and `wake`, the seam in the wake word's start-up, the microWakeWord
plugin from the engine's own sources, the SDK's protocol document and C client.  `tests/fake_plugins.py`: 101 checks
then, 133 since 2026-11-19 (the lines below marked with that date).

Plugins are not in this tree, the project's own neither (decided 2026-11-18): two repositories beside this one,
neither on GitHub yet, no workflow of theirs run.
- `hassmic-plugin-microwakeword`: the plugin, the SDK and the engine's sources copied in, its own author key and
  CI.  `make test HASSMIC=<this tree>`: 16 checks, a real "Alexa" in `testdata/alexa_espeak.raw` heard by the plugin
  through hassmic's checks (in time, a second long) and a run started in the stand-in Home Assistant; the package as
  released there installs as a sideload, with the index's listing as official (until 2026-11-20: the release key's).
- `hassmic-plugins`: the index.  Entries, `tools/index.py`, its own key; official plugins only.  `make check`: 46
  checks; the real (empty) site built, signed and verified.
- ~~Official = the release key's listing over a manifest digest this tree names~~ (until 2026-11-20).  Official =
  the index key's listing, made by the index's build for the package the plugin's own release published
  (docs/plugins.md 5.2, 13 "The index is the one place for plugins").

**The index is the one place for plugins, 2026-11-20 (PC only).**  The maintainer: "why would we have an index
repo if it's not used? This does not belong in the eda repo".  The Echo reads the index's site (`plugin_index.c`,
`plugin_fetch.c`: four files, both signatures by `keys/plugins.pub`, serials that only grow, the list strict and
bounded at 1 MB / 4096 plugins / 16 versions each with what was left out counted), installs a plugin's version for
this build's API from `<site>/packages/<id>-<version>.hmp` by the list's size and SHA-256, and takes the revocation
list with every look (what is not official: refused at install, an installed one stopped, kept, its card saying
why).  The index's build adds each listing (`hassmic plugin listing 2`, with the tier and its serial) to the
package the plugin's own release published.  Gone from this tree: `keys/official.conf`,
`scripts/plugin-official.sh`, the release job's plugin step, `plugin_assets.c`.  The settings page: the Plugins
page with the cards installed first ("Update" where the index has a newer version), "Browse plugins" a sub page
(`#/plugins/browse`: search, "Only what runs on this Echo", tier, one list of rows all alike).  Measured:
`make unit-plugin_index` 19,341 checks; `tests/fake_plugins_fetch.py` 79 checks (a stand-in site built by the
index's own `tools/index.py`, 64 plugins); `fake_plugins_race.py` 66; `tests/unit/web_browse_test.py` 12; the
index's `make check` with its listing tests; the microWakeWord plugin's ARM package (zig 0.17.1 from PyPI's
`ziglang`) through the index's build, listed official, verified.  Seen in a browser (brave, 1280 and 390 px):
both pages with an index of 49 plugins.  Open: 5.5's least serials, 5.6's daily fetch and passing on (built
2026-11-21, below), community builds in the index, nothing published yet.

**Withdrawals reach every Echo, 2026-11-21 (PC only).**  A review of the three commits of 2026-11-20 reproduced
eleven findings on the PC build (scripts against `build/hassmic-host`); each is fixed with a check that failed
before (docs/plugins.md 13 "Withdrawals reach every Echo" has the table).  The index and its revocation list are of
one time (`revoked_serial`; the index leaves out what its list withdraws); every bound in one place per repository,
held to each other, a revocation list past one refused whole; the index may withdraw official plugins and the Echo
applies the list to every tier, a lower tier than the version installed is wider (the button); serials are times,
bounded by the clock (a day ahead at most) or without a set clock by the build's time + a day, the floor kept as
made; a withdrawn wake word engine says what to do; `.listed` by this build's API only; the kept list in one file;
a plugin started again when a list names it no more; redirects to HTTPS only and `User-Agent: hassmic` for the
index; the parsed index compact.  Built of 5.5/5.6: the least serials (`keys/plugins.conf`, set by hand with
`scripts/plugins-least.sh`, 0 while nothing is published; a listing under the index's least counts as a file's at
install), the daily look at the revocation list (random time, plugins on and one installed), the list from Echo
to Echo (arb `T_MSG` 0x43 + `GET /api/plugins/revoked`), "run it anyway" (W_ANYWAY, per list), the week's warning
(Plugins page, Overview; no Home Assistant entity fits).  The index publishes when a release is gone (the published
site's packages reused, a version not had left out); actions pinned by commit in all three repositories.
Measured: a look at a 1 MB index at the bounds holds 4.2 to 4.4 MB at its peak and ~0.4 MB after (it held 10 MB of
fixed arrays for 4096 plugins).  Index key rotation: written (5.2), not built.  Tests: `make unit-plugin_index`
19,215 checks, `unit-plugin_store` (a lower tier, a listing under the least, official withdrawn),
`tests/fake_plugins_fetch.py` 110 checks (39 of them fail against a354dc2's build), `fake_plugins_sync.py` 167
(the list from Src to Tgt), `fake_plugins.py` 141; the index's `make check` (`BOUNDS` against `plugin_index.h`).

**Withdrawals that never go back, 2026-11-21, a second review (PC only).**  A review of 713c997 reproduced ten
findings with scripts against the PC build; each is fixed with a check that fails against that build (docs/plugins.md
13 "Withdrawals that never go back" has the table, 5.5 the rule).  The revocation list never older than the one kept
(`pi_held`; the floor line raised to the kept serial once the clock vouches for it, on the flash; a kept serial the
clock shows to be from the future yields to its line; without a clock the kept list is the floor, a far serial held
until the clock is set); the index the same with the clock set (`.serial` "index <floor> <serial>").  A kept list
under a raised least withdraws on.  The members' handover: for members only (MAC), no redirect, 5 s, one fetch per
member in 10 min, a place per member (16), a member's same list no word, `.revoked-at` hourly ("word <wall> <age>",
over restarts, never fresh from a clock behind, no word known warned of).  A site list older than the kept one: the
look goes on.  A package not the kept list's: one more look.  The index's `verify` takes an older previous site.
The reviewer's scripts against the new build: every finding "no".  Tests: `make unit-plugin_index` 19,239 checks,
`tests/fake_plugins_fetch.py` 123 (39 fail against 387b298's build; the cancel's own check there with the publish's
line left out), `fake_plugins_sync.py` 176 (8 of the new ones fail against it), the index's `make check` (its new
check fails against the tool before).  Open: the hourly
announcement still shows the LAN that an Echo has plugins; not seen on an Echo.

**Phase 2 on hassmic's side (3a), 2026-11-21 (PC only).**  docs/plugins.md 8's phase 2 as far as hassmic goes
(13 "Phase 2 on hassmic's side" has the table and every decision): plugin API 0.2 with `storage`, `log.read` and
`net.server` (`CONNECT` for TCP and UDP), `logread.c` (the page's log and the plugins' filter: private marks at
the writers of what was said and of names, root's lines by event words, addresses blanked, a cursor that survives
rotation), `plugin_net.c` (two workers; only the owner's host; never loopback, the Echo's own, 5555), the firewall's
drop for users 6900–6907 (`lockdown.sh`, eight rules), the SDK's storage, log and socket calls, the development flag
(launcher version 3, SIGSYS, the SDK names the call; `plugrun -T -D`), the page (its data, the log, its server, the
flag; "What it keeps" in Copy plugins).  The microWakeWord plugin's version 2 (API 0.2) in its repository; the index
learns each API's capabilities (`CAPS_BY_API`) and net.server's rules.  Tests: `tests/fake_plugins_net.py`,
`make unit-plugin_store`, `unit-plugin_broker`, `unit-plugmsg`, `unit-plugrun` (the flag, -T -D), `kiosk_test.py`
(the plugin users' rules), the index's `make check` (4,000 random manifests against this tree's parser).
Not seen on an Echo: the trap filter on ARM, the eight owner rules under `xt_qtaguid`, a plugin's socket through the
egress lock, the bucket on the real flash.

**A review of 08399dc (phase 2), 2026-11-21 (PC only).**  Fifteen findings and four of the syslog forwarder's work
(docs/plugins.md 13 has the table, each with its test): no default in a server's rows and only what the owner stored
connected to (N1; the index refuses it too); a change of the server restarts the plugin (N2); the dialog's lines
whole (N3, `PS_CAP_LINE`); no CONNECT before READY, 10 s a request in all, a dead start's requests dropped (N4); an
address routed local or out of lo refused (N5, `RTM_GETROUTE`), the tests' other hosts behind a veth pair
(`tests/peerhost.py`); a moving window of thirty connects (N6); `log_private`/`log_sealed` one line in one write, the
reader's mark on a cut line's next piece, a mark anywhere drops the line (S1), every `%s` into the log audited and the
media addresses, a ring's timer name, Amazon's code and device name, the home's country and the error texts marked
(S2), a wake plugin's lines sealed where written (S3), storage copied sealed and never from a wake plugin into one
without (S4), the storage swap settled after a cut, no cursor into a young text, `LOG_FOLLOW`'s generation (S5); the
SDK keeps what comes during a request up to 2 MB and then ends saying so, no LOG while a CONNECT waits (P1),
`hm_store_put` -1 BUSY when it cannot keep (P2), a slow tick no longer starves PINGs (P4), the flag under an older
launcher (P5), `ps_caps_built` per API decided as built (P6); STORE_PUT/DEL answered after STOP (F1), `hm_log_follow`
drops the old place's LOG (F2), the test vectors `sdk/vectors/` (F4).  Measured: `make unit-hmplugin` (10 checks, 6
fail against 08399dc's client), `unit-logread` with `logwriters_test.c` (the real writers and clock.c's reader:
sentinels), `tests/fake_plugins_net.py` (hassmic driven by a stand-in Home Assistant: no sentinel reaches the
plugin's server; a server that never answers given up in 10.3 s), `unit-plugin_store`, `unit-plugin_broker`,
`unit-plugmsg` (the vectors both ways).  A plugin's tests that need other hosts make them through `tests/run.py`
`netns(..., peer=True)` and `other_socket`: the old OTHER_HOSTS local routes are what hassmic refuses.

**A review of 0dabfa6 (phase 2, second round), 2026-11-21 (PC only).**  Nine findings of the network and SDK, seven
of the log's privacy, and the gaps (docs/plugins.md 13 has the table): a process's storage and files only for its
package as installed, none once removed, and the seal's wipe once no process of the old package runs, before the new
one starts (R1: `unit-plugin_broker` fails at 0dabfa6's rules); every request of a stopping process answered FAILED,
the client's wait ended by STOP and its stop run (R2); what a request kept handed on first (R3); writes at once after
STOP and the kept ones as hm_run ends (R4); refusals said once in 10 s (R5: 199 refused CONNECTs, two lines); one
generation over all processes (R6); the lookup within the 10 s (R7: a resolver of 3 s against a deadline of 1 s,
FAILED within it); a refused follow hands the old place's LOG on (R8); LOG flow control by the client's OK (R9);
vectors with `case empty|long|full` and `refuse` lines (every message: short, truncated, each string, bytes field
and list one over its bound, a NUL in each string; `unit-plugmsg` holds plugmsg.h to every one, the program at -O0:
-O1 took 2 min 50 s); cursors only at a line's start, no MAC (Q1); a nonce of the Echo's in every sealed answer, the
storage GET taken once over restarts, the browser's counter's last digits random (Q2: a replay after a restart 401);
a mark cut by the reader's 2048 bytes held over (Q3: fails on 0dabfa6's clock.c); a real wake plugin's lines sealed
(fails without `seal_note`), read again from the log's start after its removal, a control line after every set of
sentinels, Wyoming's writers (Q4); `log_marked`'s cut on a character (Q5); microWakeWord's names, hosts, Home
Assistant's unknown wake word, a ring design named by an action, the Music Assistant address, a Sendspin server's
reason, Kiosk Satellite's phrase marked (Q6); `wake=1` while a wipe is due, "from-wake" only where it is said (Q7).
The covert channel of a detection's place in the core's own lines (about 12 bits a detection) named in SECURITY.md.

**A review of 7144548 and ca3a3b4 (phase 2, third round), 2026-11-21 (PC only).**  With what building the template
repository found (docs/plugins.md 13 has the table): `store_mine` refuses only a removed plugin's process (`revoked`,
read under the store's lock), so an ordinary update keeps the cursor its old version writes at stop and the seal's
deferred wipe still covers an update without `wake` (`unit-plugin_broker`: both); a `LOG` with no `OK` for 10 s said
once in the log and on the card, API 0.2 kept as it was never released (`unit-plugin_broker`: 9 s nothing, 10 s
once); `/api/plugins` `wake` from `ps_sealed`, so file copies say "from-wake" while a wipe is due (`unit-plugin_broker`);
two wake word lines marked (`wake_mark`); the storage GET's route by `sscanf` (`fake_plugins_net.py`: `storagebox`,
401 after a restart); on `SIGTERM` and at `main()`'s end STOP to every plugin and 2 s at most for them
(`plugin_shutdown`; `fake_plugins_net.py`: the stop callback's `STORE_PUT` lands), and root's `main.sh` sends
`SIGTERM` before its own restarts and reboot (`hm_term`, 3 s at most): init's `stop` and `ctl.restart` kill the
service's process group with `SIGKILL` (Android 7.1 and 9; "Sending SIGTERM to service" in their `/init` is the
reboot's), and the launcher (`setsid`) outlives hassmic and kills the plugins as its socket closes.  The docs no longer
have a forwarder of hassmic's own: API 1.0 when a second plugin, by anyone, has shipped and been used.

**What 3b needs from this side** (decided 2026-11-21: hassmic ships and maintains no log forwarder; #193's is left to a
community author on API 0.2 as built):
- the template repository `hassmic-plugin-template` (`../hassmic-plugin-template`, built 2026-11-21, not on GitHub
  yet): where plugin authors start, with the example in C (on `sdk/`, copied in by `make sync`, `make drift`) and in
  Rust (on a client written from `sdk/PROTOCOL.md` alone, held to `sdk/vectors/`, the edges and refusals included);
  `make test` in this tree's PC build, `make arm-smoke` under qemu-arm, `make index-check`, CI with reproducible
  builds and a release job.  Its plugins are sideloads until the index's community tier opens (built 2026-11-22;
  since 2026-11-23 the template's own release workflow builds and attests them and the index lists them, below;
  nothing published).  What a forwarder
  needs to know is in the protocol (storage writes answered after STOP, also an updated plugin's old process's;
  STOP when hassmic ends in order and none at a SIGKILL, a crash or a power cut; `LOG` flow control by the client's
  required OK, no `LOG` while a `CONNECT` waits, its own lines come back to it, a cursor kept at most once a minute);
- on an Echo: `scripts/plugin-probe.sh` with `plugrun -T -D`, the eight firewall rules loaded and `wrong()` quiet,
  a plugin with `net.server` sending to a server on the LAN and to one outside it (the template's example or
  hassmic's own `testnet` stand-in), `hm_term` before a restart (the plugin's stop seen in the log);
- then API 1.0 (8: when a second plugin, by anyone, has shipped and been used).

**Phase 4 on hassmic's side: music (API 0.3), 2026-11-21 (PC only).**  docs/plugins.md 8's phase 4 as far as hassmic
goes (13 "Phase 4 on hassmic's side" has the table and every decision).  First, in a commit of its own, `struct
music_source` (`core.h`): Sendspin and a phone over Bluetooth behind one table, "the newest source wins" kept in
`main.c` for the nine places that called each source by hand; Sendspin's, Drop In's, the stop word's and the
volumes' tests unchanged and passing.  Then plugin API 0.3: `audio.music` (MUSIC_OPEN/STATE/CLOSE/POS/CMD; four
lanes in the table, a stream thread per stream onto a backend stream of its own, `plug_*` in `audio.h`, ducked and
in the music's volume; the button, the stop word, another source, a Drop In call and Home Assistant's media player,
which gets pause and play while a music plugin is listed), `audio.volume`, `state`, `net.udp` (ports 28940-28999 kept
per plugin, a socket filter that drops non-private senders, `lockdown.sh`'s `hassmic_in` chain jumped to first in
INPUT and checked by `wrong()`), `net.discover` (each network's broadcast or a group, once a second), proposals (the
card's "Use it?", only a private address, only for a row its net.server names), `ha.entities` and `ha.actions`
(`proto_esphome.c`: listed while the plugin is switched on, keys by a hash of the object id, states unavailable
while it does not run, commands and actions over the keyed link).  The SDK's calls (`hm_music_*`, `hm_volume_set`,
`hm_udp_*`, `hm_broadcast`, `hm_propose`, `hm_entity_state`, `hm_event`, `hm_watch`), 19 message types, their
vectors.  API 0.3, not 0.2 kept: the index keys what a hassmic has by its API (`CAPS_BY_API`), and a 0.2 build on
an Echo would be offered a music plugin it cannot run.  The microWakeWord plugin's version 3 is version 2 built for
it.  Measured: `tests/fake_plugins_music.py` (74 checks: a stand-in player under the launcher, Home Assistant keyed,
Music Assistant's Sendspin, a stand-in second source, devices on the network and outside it), `make unit-plugin_broker`
(every new check both ways), `unit-plugin_store` (each capability's rules, lines, the ports), `unit-plugmsg` (49
types), `unit-hmplugin` (the stream and the UDP socket through the client), `kiosk_test.py` (the new chain, its
check and its load), `unit-plugfuzz` (a music player's messages seeded), the index's `make check` (its rules mirror
the parser: 4,000 random manifests, none refused by the Echo only).  The template's "Tone" example, C and Rust.
Not seen on an Echo: the plugin stream on a Dot's mixer and on a Show's AudioTrack (a third music-type stream beside
Sendspin's and the phone's, rates other than 48 kHz), the `hassmic_in` chain and the socket filter under the Echos'
kernels (`SO_ATTACH_FILTER` with `SKF_NET_OFF`, `SO_LOCK_FILTER`), a directed broadcast on wlan0 and its answer, Home
Assistant's real UI for a plugin's entities.

**Phase 4, a review's fixes, 2026-11-21 (PC only).**  A review of 8d4bdc9 and efde36e (three reviewers: Home
Assistant's side, the network, the music path) found, and this fixes, each with a test that fails on efde36e:
H1 (high) a plugin's text sensor state with bad UTF-8 in a form a lead-byte check passes (C0 80, E0 80 80, ED A0
80, F4 90 80 80) reached Home Assistant, whose link dropped on it and on every reconnect (the state is sent again):
`ps_utf8_char` strict, for every text of a plugin's that reaches Home Assistant, the page or the log (states
refused, titles cut, stderr lines and reasons mended, field values refused); H2 keys by a 30-bit FNV-1a collided
(a pair in three minutes): given from a rising counter and kept, `state/plugins/.hakeys`; H3 Home Assistant keeps an
entity by type and name (aioesphomeapi `build_unique_id` v3), and "<plugin's name> <label>" could be one of
hassmic's own (switched-off feature entities included) or another plugin's: "<plugin's name> · <label>" (no own
name has "·": `tests/unit/ha_names_test.py`), labels unique per plugin, the later of two plugins' alike unlisted,
object ids `p<len(id)>_...` (the old form made one service of two); H4 an update dropping `ha.entities`, a
revocation, no launcher or sandbox left entities listed and frozen: `ha_relist` (a digest of the list); H5 a number
slider's limit as float32 was refused; H6 an empty string argument reached the plugin as "0"; plugin commands and
actions over the keyed link only (as Drop In's).  A1 a search's broadcast (and multicast) came back to the Echo's
own sockets, Kiosk Satellite's 2330 and arbitration's 28930 among them: `IP_MULTICAST_LOOP` 0, the search's port
never hassmic's own, `lockdown.sh` chain `hassmic_self` (UDP from a plugin's port and the Echo's own address,
dropped first in INPUT; the address by `ifconfig` at every look); A2 `UDP_PEER` unbounded (a port scan): one a
second; A3 `udp_dest_ok` lacked `route_out`; A4 the search's open port named in its install line.  M1 a paused
stream was read unpaced (two thirds of a core, `bl` 340k times a second): dropped at the stream's rate; M2 a
process that ended between a stream's end and the core's word left the core's music bit on for good: told while
the entry holds the stream (`HASSMIC_PLUGIN_MSTREAM_GAP_MS` widens the gap for the test); M3 the second music
plugin's stream untested: tested; M4 a vacuous check (here and in the template): the stream's end; M5
`VOLUME_SET` five a second for ever (a log line, the ring, a flash write each): twenty a minute, applied from the
latest every 500 ms; M6 a pause was only a word to the plugin: every pause hassmic sends holds whether it obeys
(`MY_HELD`, `MY_OTHER`), the core and Home Assistant told on every change (`music_due`).  The index's
`manifest_check` mirrors the two new manifest rules (labels, the search's port).  Measured: `make unit-plugin_broker`
(each finding both ways; M1, M2 and M6 shown to fail with their fix taken out), `unit-plugin_store`, `unit-ha_names`,
`kiosk_test.py`, `tests/fake_plugins_music.py` (a real aioesphomeapi link that holds through every bad form; the
second plugin's stream; an update that drops its entities; a local route), the index's `make check`.  Not seen on an
Echo: `hassmic_self` with toybox's `ifconfig`, a broadcast's loopback under the Echos' kernels.

**Phase 4, a second review's fixes, 2026-11-21 (PC only).**  A review of 92ac2e1 and 719968c (two reviewers: Home
Assistant's side, the network and the music path) found, and this fixes, each with a test that fails without it:
K1 (medium) Home Assistant makes an entity id of `slugify("<device> <name>")`, which drops the "·": "<plugin's name> ·
<label>" was `sensor.<node>_last_heard` for a plugin "Last" with "heard", and Home Assistant 2026.10.1 removes the
registry entry of an entity no longer listed (`entry_data.async_remove_entities`; the docs had it kept), so the
plugin took the id of hassmic's switched-off "Last heard" and that one came back as `_2` (`reg_h3.py` on HA's own
registry).  Now "Plugin <len(id)> <id>: <label>": its slug begins `plugin_<digits>_`, which no name of hassmic's own
makes, and the id's length before it says where the id ends, so two plugins never make one entity id ("weather" +
"x temp", "weather-x" + "temp"; the id alone or a length after it does not do that).  `tests/unit/ha_names_test.py`
now slugifies every name of `proto_esphome.c` (field 3 of what it lists, the arrays it names, "Light ring LED %d"
for 0..99) with Home Assistant's own `slugify` (`build/ha-venv`, else a copy held to it), and 3,000 random plugin
names against them and each other.  K2 the dedupe between plugins counted listed ones only (one switched off left
its name to the other): gone, names with the id in them are never alike.  K3 `.hakeys` missing (a factory reset):
the counter starts at a random place in the plugins' first quarter, not at their first key, which Home Assistant
took for a rename.  K4 the card says when Home Assistant has not set the key yet (`ha_key` in `/api/plugins`,
`proto->keyed`), as plugin commands are refused then.  K5 a comment.  L1 (medium) the paused stream's pace summed
each read's share rounded to whole ms (0 under one): 8 bytes a write into a minimal socket were read unpaced, 57 %
of a core; now a running total, and a read under 5 ms of audio has the next wait 5 ms, playing or not (8 bytes a
write while playing: 24,000 loops a second before; the test's CPU besides the writer's 650 ms -> under 150 ms of a
second).  L2 `hassmic_self` named `ifconfig`'s one address; a second one's broadcast came back past it: every local
address from `/proc/net/fib_trie` ("/32 host LOCAL" but loopback), which every model's kernel has (`ip` is not on
biscuit, donut, radar, cannoli; `xt_addrtype` is in none of the kernel configs in `devices/*/kconfig`).  L3 a plugin
removed while its stream ended: its entry freed, another start took it, the thread's word to the core found no lane:
the stream tells the core by its own lane's `src`, and `start()` takes no free entry with a stream.  L4 a plugin's
waiting `VOLUME_SET` was applied after Home Assistant's newer volume: dropped (`vol_own` keeps the plugin's own
echo apart).  L5 a test that passed by accident.  And `fake_screen.py`'s flake under `-j 8`: the shuffle command,
said last, was not waited for.  Not seen on an Echo: `own4` on the Echos' kernels' `/proc/net/fib_trie` (its format
is the same from 3.x on; the PC's 6.x read in the test's shape).

**Phase 6 on hassmic's side: a copy of each request (API 0.5), 2026-11-22 (PC only).**  docs/plugins.md 8's phase 6
(13 "Phase 6 on hassmic's side" has the table and every decision).  `main.c` `mic_out` in `lead_in` and `send_out`:
the blocks Home Assistant gets, after it has them, to every plugin with `request.audio` that ran when the request
began, one MSG_DONTWAIT send each on a socket of its own per request (64 kB, dropped and counted), from where
listening mode opens for a request (wake word, button, follow-up; with `-w remote` Home Assistant's wake word) to the
microphone off; `REQ_START`, `REQ_END` (its reason: Home Assistant, heard here, cancelled, timeout, error, link lost,
muted) and `REQ_TEXT` (`request.text`: heard after `core_transcript`, the reply; Wyoming's transcript) queued for the
broker.  The second press for `request.audio` with any `net.*` (the store's: `PS_PRESSED2`, `PS_VOUCHED_PRESSED`; the
page's screen of its own, which arms it), the partner rule (no listener beside a wake engine that is not official: at
install, at the engine's choice, at start), a listener's log lines private, the cards' rows and the page's top.  The
SDK's four callbacks (SDK version 7), 3 message types (59), their vectors; the index's `CAPS_BY_API` 0.5 and its rule
48 (no community listing with `request.audio` and `net.internet`; flagged on its page with any `net.*`).  Measured:
`tests/fake_plugins_request.py` (byte for byte against the fake HA by CRC-32 in nine runs, lead-in included; a slow
reader: 24 000 of 85 248 samples dropped, HA's 170 496 bytes whole in 4.5 s; every end reason; -w remote; Wyoming; the
second press; the partner four ways), `fake_plugins_sync.py` (a voucher stands for the first press, Tgt's own press
for the second), `unit-plugin_broker` (the copy, texts, drops, a stopped plugin, refusals, the partner),
`unit-plugin_store` (both presses, the voucher's, wider), `unit-hmplugin`, `unit-plugmsg` (59), `unit-plugfuzz` (a
listener with a request around its packets), the second press's page in a real browser (Brave, 1280 and 390 px).  The
microWakeWord plugin's version 5 is version 4 built for API 0.5; the template's examples are for 0.5 and it has no
listener example (its README says why).  Not built: the two-Echo "only the winner's plugin" check and the
all-other-capabilities check of docs/plugins.md 6.  Not seen on an Echo: the copy against a Dot's mixer and a Show's
AudioRecord, `-w remote` against a real Home Assistant, the capture loop's worst gap with a listener that does not
read.

**A review of phase 6 (b294fa0), 2026-11-22 (PC only).**  C1: muted, a run asked for before the mute still started
(`barge_in`: `continue_conversation`, an announcement's `start_conversation`, a wake word or the button that cut a
reply), listened, and sent the room to Home Assistant and every `request.audio` plugin; Home Assistant could have it at
will with `start_conversation` on a muted Echo.  A hole for Home Assistant in every released build, not only phase 6's.
Now `mute_update`'s `mics_off` drops it, `core_restart_after` and `core_pipeline_finish` start none while muted, and
`pipeline_start`/`req_begin` refuse whatever a caller missed.  C2: `-w remote` streamed through the soft mute (the
latch's zeros through the latch) and Home Assistant's wake word began a copy; now the stream stops while muted (its
run cancelled quietly, as the button's cancel; the run beside a reply and `-D`'s microphone too) and `mics_on` starts
it again, `core_remote_wake` and `wake_listen` act on nothing while muted.  C3: the broker's lines about a listener
private (`SEAL_PRIVATE` beside `SEAL_WAKE`).  C4: a withdrawn engine counts as unvouched (`vouched`), and a new
revocation list asks the partner rule again.  M1: the request socket's buffer 212992 (98 packets, 6.3 s; the burst
at a request's start is the lead-in and the ring's replay, 4.8 s at most), measured on the PC: 31 packets in the 65536
before.  `tests/fake_plugins_request.py` 4b: the word sent too, the aligner waited for past its window (a ~2.2 s
replay), a listener that begins reading 3 s after `REQ_START` (`testreq`'s `late`, as an Echo's plugin that gets it
late): 77 600 samples, none lost; with 64 kB 40 768 of them (2.5 s).  On the PC a listener that reads at once keeps up
with the replay as it is sent (another core), so the start is lost only where `REQ_START` comes late.  M2: `pl.first` cleared where the voucher no
longer holds (`PS_NEEDS_BUTTON`), so both presses come again on the Echo.  M3: Wyoming's `detection` is
`core_remote_wake` under `-w remote` (the sound, the ring, the copy), and a run that is no request yet (`-w remote`'s
stream) clears `req_texts`: no `REQ_TEXT` under the last request's number.  `pl.second` set with `PL_SECOND`.  Found
by the new tests: `settings_save` wrote `wake_engine=homeassistant` whenever any setting was saved while `-w remote`
was in `ARGS` (`core_wake_engine(-1)` reads Home Assistant's then), so the owner's engine was gone once `ARGS` lost
it; now the file's own value stays (`core_wake_engine_forced`).  Tests,
each failing without its fix: `fake_plugins_request.py` (6b-6d, `-w remote` muted, Wyoming `-w remote`, 4b, the
broker's private lines; and the three of docs/plugins.md 6 that were not built: no link, every other capability, two
Echos of one network), `fake_plugins_sync.py` (a voucher gone stale between the presses), `unit-plugin_broker` (the
withdrawn engine).  `testreq`'s deaf wait 12 s (the socket holds 6 s of 1024-sample packets now, ~8 s of the PC's live 800-sample ones).  Not seen on an Echo: the buffer against a
Dot's `wmem_max` (a 32-bit kernel's default 163840 gives 76 packets, 4.9 s: still the burst), the mute against a real
Home Assistant's `start_conversation`.

**A second review of phase 6's fixes (c4ace24), 2026-11-22 (PC only).**  F1: `plugin_withdrawn_changed`'s
`partner_due` (a new revocation list asks the partner rule again) had no test; `unit-plugin_broker` now signs the
engine's listing and a revocation list with a test index key, runs the engine anyway, and the listener beside it is
stopped (fails without the line).  F2: `seal_note` kept the sealed/private marks in a table by id that nothing
emptied: 16 wake or listener plugins started in one run and the next listener's broker lines were public.  Now one
place per entry of `plugs[]`, set by the start that spawns there (an entry is another plugin's only once free, its
process and pipe gone); `unit-plugin_broker`: 21 listeners installed, started and removed, the last one's lines
private (fails with the old table).  F3: under `-D` with `-w remote` over Wyoming, Home Assistant's `detection`
during a reply took `core_remote_wake`'s cut (flushed the client's reply); now as the Echo's own wake word under
`-D`: the reply left to the client, no wake sound over it, but the request begins (the ring, listening mode, the
copy) and the reply's audio-stop ends nothing of it (`wake_cut`).  `fake_plugins_request.py`'s `-D` block (the reply
plays on, the stream too, the first copy cancelled and a new one begun, the audio-stop ends nothing, the transcript
is the new request's; fails without the fix).

**Phase 3's leftovers on hassmic's side: the community switch and the plugins' domain, 2026-11-22 (PC only).**
docs/plugins.md 2.7 "As built" and 13 "The community switch and the plugins' domain".  The `hassmic_plugin` domain in
`scripts/system/sepolicy-hassmic.rules` (two types of an attribute of their own, not `domain`: seventeen rules, its
program's own type `hassmic_plugin_file`, which hassmic labels before each start, `plugin.c` `program_label`; the
install's checks want it).  `tools/sepolicy-check.sh` compiles the rules into each model's policy as the install does
(magiskpolicy v30.7 under qemu) and reads back what the domain may do: exactly its seventeen rules, nothing through an
attribute, nobody but su and hassmic reaching it, hassmic neither entering nor ptracing it, the one relabel pair.
Passing on athena, biscuit, cannoli, checkers, cupcake, donut, radar (cronos and crown: boot images not unpacked
here); broken three ways (the domain given `domain`, a rule more, a wider relabel), it fails each.  **Not tried on an
Echo**: the first thing to do there is a plugin started in it, `dmesg` for denials.  The community switch (setting
`plugins_community`, on only with the action button, `web.c` `W_COMMUNITY`): off by default, refusing and stopping
whatever is not official, its warning in full where the domain is missing, per `INSTALL`; an Echo with plugins from
files running when this build first starts keeps them (the switch starts on there).  (The button and that first
start's rule were dropped the same day, before any release: "The community switch without the button" below.)  Tests: `make unit-plugin_store`
(10 new checks), `unit-plugin_broker` (5), `tests/unit/web_browse_test.py` (1), `tests/fake_plugins_community.py`
(new; 52 checks), the page in Brave through puppeteer-core (1280 and 390 px, three domains, three install methods:
29 checks); the other plugin tests write `plugins_community=on` into their `state/config` where they install files.
Each key check proven by breaking its code: the store's refusal, its scan's mark, the settings guard, the press's
setting, the browse filter, the policy (each failing as it should).

**A review of phase 3's leftovers (3326cd4), 2026-11-22 (PC only).**  S1: a plugin could not use a pipe it made
itself (`pipe2`, allowed by the filter: a self-pipe for its poll, Go's netpoll break): pipefs labels a pipe with its
maker's domain (donut, checkers, athena, cannoli), and the domain had no `fifo_file` rule for its own type.  Now
`allow hassmic_plugin hassmic_plugin fifo_file { read write getattr }`, eighteen rules; `tools/sepolicy-check.sh`
wants it (fails without it: "less than its list") and passes on the seven models.  S2: `main.c` read the switch with
`settings_peek`, which takes a preset not applied yet over `state/config`: a preset saying `plugins_community=on`
on a config without the line had the store take community plugins for that run (`settings_preset` refused the line
only later), a plugin from a file installed with its own press, and the next start's first-start rule found it and
switched them on for good.  Now `settings_peek_config` (state/config alone), and the first start's decision is saved
either way (an "off" was decided anew at every start).  `tests/fake_plugins_community.py`: a preset saying on (off,
a file refused, still off after a restart; fails with `settings_peek`) and the saved decision (written as "off", and
a plugin from a file put back beside it switches nothing on; fails without the save).  S3: the check's "hassmic may
enter it or ptrace it" and "other domains reach it" looked for `hassmic_plugin` alone, but magiskpolicy prints
hassmic's `*` against the attribute: neither could fail.  Both now match `hassmic_plugin`, `hassmic_plugin_type`,
`hassmic_plugin_file`; seen failing with `dyntransition` and `ptrace` out of hassmic's deny, and with `allow kernel
hassmic_plugin_type fd use` added.  S4: "signals to itself" was every plugin's (one type): reworded in the rules,
docs/SECURITY.md and docs/plugins.md 2.7; what separates plugins is each slot's user and the filter (`tgkill` to its
own pid only).  A category per slot (MCS) is not built.

**Places and the last capabilities: API 0.6, 2026-11-22 (PC only).**  docs/plugins.md 8's item 7 (13 "Places and
the last capabilities" has the table and every decision).  Places: the launcher's 8 slots (`RUN_MAX` =
`PLUGRUN_SLOTS`; `lockdown.sh`'s 8 DROP rules unchanged), and the running plugins' `memory_mb` within 128 MB
(`run_mem`, a quarter of `/proc/meminfo` below 512 MB): memory with real plugins is still unmeasured, and the
launcher's `RLIMIT_AS` per plugin makes the sum of limits a bound that needs no measurement (8 of 16 MB, 4 that leave
`memory_mb` out at 32, one of 96 beside two of 16).  A plugin without a place waits ("Waits for a place" on its card,
why, said once in the log) and is started by the broker's clockwork when one is free, the oldest that fits first; the
spawn asks the places again (two starts at once both saw the last one free); the wake engine's plugin evicts the
newest others one at a time until it fits, and they wait instead of staying off.  `LANES` 8 (`MUSIC_SOURCES` 12; 10 and 14 since the review below),
`RQ_MAX` 64, `plugin_net.c` `QUEUE` 16.  `net.lan` and `net.internet`: entries `{ proto, ports | "any" }` (net.server's
form, not 4.6's `"to"`), lines with every entry's ports, `CONNECT` by kind: `net.lan` an address `a.b.c.d` the plugin
names, private or link-local, never a name (no lookup); `net.internet` a name or address; every address held to
`pnet_address_ok` by the worker whatever the kind; a listener's connect lines private.  `log.read.full`: the page's
view without sealed lines or a wake plugin's (`logread_full`), official only at install and every start.  API 0.6
though the wire did not change (5.7: what a build has behind a capability is keyed by its API); the SDK's
`hm_connect_lan`/`hm_connect_internet` (SDK 8); `messages.def`'s capability column `a|b` (`pm_caps`);
`HASSMIC_PLUGIN_UNBUILT` for a build without some (the PC's tests, the index's C cross-check).  Tests: `make
unit-plugin_store` (the two entries' forms, 16 refusals in words, the lines, the second press naming both, a build
without them), `unit-plugin_broker` (eight at once, the ninth waits and starts, the engine's place, 96 MB plugins
against 128, 16 `CONNECT` refusals before any socket, the worker's line private, `log.read.full`'s `LOG`, `LOG_FOLLOW`
without either refused), `unit-logread` (4 for `logread_full`), `unit-hmplugin` (the two calls on the wire),
`tests/fake_plugins_lan.py` (new, PEER: 49 checks), and every other plugin test moved to API 0.6 (the "future" APIs
one up).  The template's and microWakeWord's `test.py` switch community plugins on (they failed since 3326cd4: a
plugin from a file is not official).  **Not tried on an Echo**: eight plugins at once and what they keep resident,
which is what the 128 MB should become once measured.

*A review of 7be9343, fixed the same day (docs/plugins.md 13 has each with its break):* `net.lan` reached the
internet through the router's DNS forwarder (ports 53, 853 refused for `net.lan`, `net.udp`, `net.discover`:
`PS_PORT_RELAY`, the index's `DNS_PORTS`; relays by other means are named in SECURITY.md and on the second press's
screen, not closed); one plugin's names that never answer failed every plugin's lookups (four for all: now 2 per
plugin, 16 for names plugins choose, 4 more kept for owners' servers, `BUSY` with the bound said) and its slow
connects held every plugin's requests (2 workers in turn: now one per place, each plugin's one at a time);
`net.internet` reached the home network (public addresses only, after the lookup too); `log.read.full` under the
build's least index serial held at every scan; a plugin with `call` has private lines.  Places: a stop for the
engine's place counted as a crash (five switched a healthy plugin off); the engine's place free while it was down
between restarts (taken, and the taker stopped again) and, timing forced, the engine left with no launcher slot for
good; the engine's choice right after an install refused 3 times in 42 under load (the review's race script: a
wake plugin sideloaded beside two listeners and chosen the moment it shows accepted; 0 in 60 after, two copies of 30
beside `tests/run.py -j 8`); a Dot 2's `MemTotal` (~470 MB) gave 117 MB, rounded up to 512 now; two lanes more than
places.  Tests: `unit-plugin_broker` (+27 checks), `unit-plugin_store` (+4), `fake_plugins_lan.py` (+13), the
index's `make check`.

*A review of 5aa32ee, fixed the same day (docs/plugins.md 13):* a wanted plugin whose start failed before the
launcher had it (program not opened, no socket or pipe) stayed down for good, the engine's entry holding its place
from the plugins that wait: now tried again after 1, 5, 30 s, then every 5 min.  `net.internet`'s words: never an
address of the home network, the router's public address answers like any server (its admin page, hairpin NAT).
`fake_plugins_update.py`'s push check, failed once under `-j 8`: the code's (a wake plugin started again after a
push's forget wrote its self-test mark back; the next hassmic would have waited for it and fallen back), not the
prep's 30 s, which held (31 s answers).  The forgotten mark held until the handoff fails or hassmic ends.  Tests:
`unit-plugin_broker` (+4), `fake_plugins_update.py` (+2, the start again forced).

**The index's community build, and a second index key, 2026-11-22.**  docs/plugins.md 5.3 "As built", 5.2 and 13
("The index builds community plugins", "A second index key").  (The community build was replaced the next day:
"Community plugins built in their own CI", below.)  In `hassmic-plugins` (1e98a25 .. 645ca61): a
community entry pins commit, manifest digest, signature, the LICENSE's SHA-256, capabilities and build; the index
builds it twice in bubblewrap with zig 0.13.0 (pinned by hash in CI) on two runners that must agree byte for byte,
holds it to the entry, runs it 3 s in the harness (a smoke test: the Echo's seccomp filter is the boundary), flags
broad capabilities (`broad` per community version), and publishing never waits on it.  Not built there: Rust and Go
toolchains, an update merging itself, a pinned container; not run on GitHub, nothing published.  Here: the Echo
reads `broad` (`plugin_index.c`, at most `PI_BROAD_MAX` 32 names, the index's `BOUNDS["BROAD_MAX"]`), `pf_json`
hands it on, "Browse plugins" says it in words with the second press where it applies (`hmbrowse.broad`); the
template's `make index-check` prints the new entry form.  The second key (5.2's step 1): `keys/plugins.conf`
`PLUGINS_PUB2` (empty), `-DPLUGINS_PUB2`, `pi_keys`/`pi_signed` take either for the index, the revocation list (site,
members, kept) and listings; a fork's own first key never with this project's second; `HASSMIC_PLUGINS_PUB2` for
tests.  Tests: `unit-plugin_index` (+19 checks, and a second build with a key built in: 4), `unit-plugin_store` (+5),
`unit-fork_release` (+7), `web_browse_test.py` (+1), `fake_plugins_fetch.py` (+6: a site signed by a new key alone,
refused, taken with both keys, an update installed official, a file's again under the first key alone; `pf_json`'s
empty `broad` for an official version), each key
check proven by breaking it.

**A review of a30d6ed (the second index key), 2026-11-22.**  docs/plugins.md 5.2 "The steps, as built" and 13 "The
steps of a new key, keys of small order".  K1: step (2) stopped the index publishing; its tool now reads the published
site with `keys/index-previous.pub` beside `keys/index.pub` (one site, one key), signs with the new alone, and its
README and 5.2 say each step (the CI secret, both key files, each hassmic release, when the previous key goes).  K2: an
Echo takes the index's listing of the very version installed (same manifest, tier not lower; by the other key, a higher
tier, or under the least) after each look, no button and no install (`ps_relist`, `relist_due`, the browse row's
"Take its listing"); the engine's words say "from a file" for a file's.  K3: keys of small order (the null signature
verifies under them for every text: Monocypher's check is cofactored) refused everywhere a key is taken
(`edkey.h`, `pi_keys`, the author's at install, `ota.c`, both otatools, `plugcheck.py` through `otatool.check`, the
Makefile, the index's tool).  K4: `fork-release.sh ci` writes a fork's index from `PLUGIN_INDEX_URL`,
`PLUGINS_PUBLIC_KEY`, `PLUGINS_PUBLIC_KEY2`.  K5: `PLUGINS_PUB2_WITH`, the first key's hex, decides by content.  K6: a
kept list of the other key is no word (the warning at once, saying why).  K7: the browse row's second press only where
the update can ask for it, the template's `index-check` asks the compiler that built it (`PLUGIN_CC`), counts files
git does not have and says "not a git checkout" (`tools/indexcheck_test.py`), the index's `BOUNDS["CAP_NAME_MAX"]` 31
held to `PI_CAP_NAME_MAX` (the broad name's length check is the one that refuses a long name: `json_str` cuts short
without a word), SECURITY.md's sandbox sentence whole.  Flakes: `unit-hmplugin` R2 (an ASan plugin's exit after its
stop callback took over 1.5 s under `make -j16 unit`; `stop_and_wait` by the clock, 5 s), `fake_improv.py` (the drop's
log line read before hassmic's log reader had written it: waited for), screen-9 (the stand-in UI reopened its fifo at
each writer's end and lost a line written in between: `repeat_all` never sent; it holds the fifo open read-write).
Tests: `unit-plugin_index` (+5 checks), `unit-plugin_store` (+15), `otatool_test.sh` (+3), `ota_push_test.sh` (+1),
`unit-fork_release` (+15), `web_browse_test.py` (+3 cases), `fake_plugins_fetch.py` (+5), the index's
`test_community.py` (+12) and `test_index.py` (+2), the template's `indexcheck_test.py` (7); each fix proven by
breaking it.

**A review of 3c5d7ff (the steps of a new index key), 2026-11-22.**  docs/plugins.md 5.2 and 13 "A review of
3c5d7ff".  R1: an Echo of both keys took the index's step-(2) revocation list (the same, signed by the new key) as
"the same" and kept the old key's signature; the step-(3) build read the file as no list and ran what it withdrew
until its next look (the reviewer's repro: "serial -1, badplug withdrawn 0, unread 1").  Now the kept list remembers
its signer and a list of the same serial by the other key is kept as it came (floor line kept), and the index's tool
publishes an unchanged list under the published serial + 1 at the switch (later builds keep the published serial for
the same list).  R2: only the page's look relisted; an owner who never opened the Plugins page between (2) and (3)
had the official wake word engine stop as "a file's" under (3), and the self test excused it as community off.  Now
the daily look (its first 5 to 65 min after a start) reads the index too and relists wherever a listing installed
may be relisted (`ps_relist_reason`: not holding, the first of two keys', under the least) or one failed; the self
test fails for an update whose wake plugin is stopped by an unreadable listing (which only keeps it from becoming the
factory copy: the review of 3fcd319 corrected what was said of it).  R3: `fork-release.sh` deletes the
variables fork.conf no longer names, and reads it a line each.  R4: `weak()` refuses what `decode()` does not read
(six encodings Monocypher takes as small order passed the Makefile and the index's tool), `key_bad` fails closed
without python3.  R5: `PLUGINS_PUB2_WITH` lower-cased, 64 hex digits, and another key than keys/plugins.conf's own
first key stops the build (a fork's own first key still drops it quietly; keys/plugins.pub replaced in place stops
too).  R6: `ps_relist` -2 for memory and the flash, `R_FAILED`, asked again.  R7: "says why" for the unread kept
list's warning.  R8: `edkey.h` names its tests; one `<time.h>`.  R9: the browse row says the second press wherever the
button may be asked ("may" on an update of a plugin accepted with both).  Notes: the index README's steps numbered as
5.2's three; the template's `indexcheck_test.py` removes the folder it made.  Tests: `unit-plugin_index` (+6),
`unit-plugin_store` (+6), `unit-fork_release` (+15), `otatool_test.sh` (+6), `web_browse_test.py` (+1 case),
`fake_plugins_fetch.py` (+2), `fake_plugins_update.py` (+2), the index's `test_community.py` (+3) and
`test_index.py` (+2); each fix proven by breaking it.

**A review of 3fcd319 (the steps of a new index key, once more), 2026-11-22.**  docs/plugins.md 5.2 and 13 "A review
of 3fcd319".  S1: the docs said an update whose self test found the wake plugin stopped by an unreadable listing was
"not kept" and went back; a failed self test only keeps a build from becoming the factory copy (no `ota_healthy`),
nothing goes back (`boot.sh` after failed starts, `main.sh` after a satellite that keeps ending), the build runs on.
Words fixed everywhere (CHANGELOG, GUIDE, SECURITY.md, 5.2, the comment, the index's README).  S2: the daily look was
the only repair, its first 5 to 65 min after a start and the next a day after one that failed (the wake word down so
long); now `relist_tick` on the daily thread reads the index where a listing installed does not hold
(`ps_relist_reason` 2) a minute after the start, at once when the network is back (`net_online`, moved to net.c from
improv.c), and hourly while it stands (at most one look per 5 min), nothing without a network or with plugins off;
`pf_shutdown` cancels at SIGTERM.  S3: the kept revocation list rewritten only towards the second key.  S4:
`unlisted[]` (versions the last look found not listed) left out of the reason, relist failures for versions no longer
installed forgotten (`relist_upkeep`).  S5: `PF_DAILY`, the Echo's own looks: one that fails leaves the page's list.
S6: `override PLUGINS_PUB2_WITH`.  S7: the browse row's "may" for a plugin installed for another API only.  S8: the
`ready` mark says `listed 0|1`; the self test holds for an unreadable listing only where the plugin ran as listed.
Note: 5.2 and the index's README say (3) waits until the index lists every version still installed, and that a
version no longer listed stays a file's.  Tests: `unit-plugin_index` (+1), `unit-plugin_store` (+1, one changed),
`unit-fork_release` (+1), `web_browse_test.py` (+1 case, one changed), `fake_plugins_fetch.py` (+7),
`fake_plugins_update.py` (+1 case, one changed); each fix proven by breaking it (S1 and the note: words).

**A review of 9cd7a77 (the self test held by the wake word plugin, the relisting's schedule), 2026-11-22.**
docs/plugins.md 13 "A review of 9cd7a77".  T1: a self test held only by the wake word plugin ended at 30 s, and
`plugin_go` with it: on a step-(3) Echo every other plugin stayed stopped for the whole run (weeks), and the build,
whose own look brought the plugin back a minute later, was not the factory copy until a restart.  Now
`selftest_thread` asks again every 10 s for as long as hassmic runs (late: a mark gone since, the next hassmic's
handoff, is no pass), and passes then: `ota_healthy` (root's `ota_watch` polls `healthy` every 2 s whenever it
comes; `factory()` checks only that the installed update's binary runs), `plugin_go`.  CLAUDE.md said the others
start "once the self test passed or 10 s after start", plugins.md 2.6 "with no update on trial, 10 s": the 10 s is
only without the push port (`-o 0`); on an Echo the self test runs at every start and the others wait for it (no
audio within the 30 s: not in that run, as before, now said).  T2: the network back within the 5-min gap: the look
when the gap is over.  T3: a version whose index listing this Echo cannot take (`R_NOTHING`) is no reason for the
hourly look.  T4: the daily look reads the index wherever a listing does not hold, whatever the last look skipped.
T5: `listed 1` only for an official listing.  T6: the card names the Echo's own look within a minute.  Tests:
`unit-plugin_store` (one changed), `fake_plugins_fetch.py` (+3), `fake_plugins_update.py` (+4); each fix proven by
breaking it.

**A review of 1d704e9 (the factory copy's promotion, an unread community listing), 2026-11-22.**  docs/plugins.md 13
"A review of 1d704e9".  U1: `state/ota/healthy` said "1", and root promoted whichever update was installed when it
looked.  A build held by its wake word plugin (asking every 10 s since T1) could pass in the seconds between root's
install of the next and `hm_term`; the new `ota_watch` (after `exec boot.sh firewall`) found `healthy`, the new
update installed and its hassmic running, and made that untested build the factory copy.  Now `ota_healthy` writes
`VERSION_NAME` (core.h, the bundle's VERSION: `make version`, `build_version`, CI's), and `main.sh` `healthy`
promotes only where it is `$cur/VERSION`, drops anything else (a "1" from a build before this one: hassmic and
main.sh come in one bundle, so a new main.sh meets an old "1" only from the build before, which it must not take);
the install branch takes it before it installs (the build that runs passed: it becomes the factory copy, as it
would have one look earlier).  Every path that promoted still does: an update's own hassmic writes its own version,
which is its directory's VERSION; the factory copy, `boot.sh`'s fallback to it and a test binary in /data never
promoted (factory() asks that `$cur/hassmic` runs), and a cannoli step back (`prepare.sh`) removes `current`:
nothing to promote, as before.  And `ota.c` keeps the build from saying it at all while a bundle is
with root (`handed`, set by `stage()` before the request, cleared by root's "no"; `selftest_try` asks nothing then,
on again after a "no").  Seen in the tests: `fake_plugins_update.py` handed an online update to root 1 s after the
start, before the self test's second of audio, and the build never passed (the test waits for the pass first now;
on an Echo root restarts hassmic on its OK).  Left: two dirty builds of one commit share a version (`+<id>-dirty`,
not on cannoli, whose BUILD hashes the sources): between them the version cannot tell.  U2: an unread listing's own
tier line (`listing_said`) `community` is the owner's choice for the self test whatever the mark.  U3: a test.
Drop In's 700 Hz check (`fake_ha_dropin.py` `tone()`) measures each 20 ms frame's tone and averages the powers: a
frame lost or concealed under `run.py -j 8` moved the tone's phase, and the sum over 2 s fell 1.3 dB under the
level (3 such frames: 6.6 dB in a simulation, per frame: none; a gain or noise beside it still fails).  Tests:
`ota_push_test.sh` (+8), `fake_plugins_update.py` (+2 cases, +4 checks; its self test's window and asks at 6 s and 2 s,
`HASSMIC_SELFTEST`: with the new start it ran past `run.py`'s 300 s, now 156 s); each fix proven by breaking it.

**A review of 0119caf (a forgotten mark, root's late answer), 2026-11-22.**  docs/plugins.md 13 "A review of
0119caf".  V1: `plugin_selftest_forget` (update_anyway, a push of another plugin API) runs before `stage()` sets
`handed`; in that gap (the release key's check, 100-200 ms on an Echo; a push waiting up to a minute for another's
handoff) a self test within its 30 s found no mark, passed with its wake word plugin down, and root's install took
that `healthy` (the build that ran, installed until then) and promoted it.  Now the forgotten id counts as a mark
for this hassmic (`plugin_selftest_ok`, under `rmu`).  V2: a handoff root answered after `answer()`'s minute kept
`handed` for the run: a late "no" never read, no pass, the other plugins stopped, no week for the older API's
packages.  Now `ota_handed` reads `state/ota/result` once root took the request (`request` gone: root deletes it
and the old `result` as it takes one); "OK" keeps it, anything else clears it and gives the forgotten mark back.
V3: the hall's tone again in `fake_ha_dropin.py` gets the level guard the first check has.  And the install branch
calls `healthy` from / in a subshell: since 0119caf `factory()` and `sysinstall.sh factory` ran in the daemon's
folder.  Tests: `fake_plugins_update.py` (V1 +3 checks, V2 +6; `HASSMIC_OTA_ANSWER_S`, `HASSMIC_OTA_STAGE_DELAY`; 191 s of `run.py`'s 300 under `-j 8`),
`ota_push_test.sh` (+1); each fix proven by breaking it.

**A review of 9bbfd66 (root's late answer, the mark given back, the answer's nonce), 2026-11-22.**  docs/plugins.md 13
"A review of 9bbfd66".  W1: root's late answer was read only by the self test, whose thread ends once it passed; a
push forgetting the wake word plugin's mark, refused after the minute, left it forgotten for the run.  Now
`handed_late` starts `late_thread`, `ota_handed` every 2 s until the answer came or another handoff began.  W2: the
mark given back was the refused handoff's own, overwritten by a later `stage()`; now whatever `plugin.c`'s `forgot`
holds goes back whenever nothing is with root and no forget waits for its handoff (`give_back`, `pending`,
`ota_forget`).  W3: `result` was not tied to its request: root's answer to a request it took after `answer()` gave
up was the next handoff's.  Now `request` carries a nonce, `main.sh` `ota_nonce` echoes it under the answer, and
`result_read` takes only its own (or a result without the line: an older `main.sh`, which `boot.sh`'s per-service
choice of copy can run beside this hassmic).  The pusher's line is root's first line as before.  Tests:
`fake_plugins_update.py` (W1 +2 checks, W2 +3; its stand-in root echoes the nonce), `ota_push_test.sh` (+11:
`ota_nonce` cut out of main.sh, the C otatool's push, another nonce first, an older `main.sh`'s answer, a late answer
after another's; `HASSMIC_OTA_ANSWER_S` 5 there); each fix proven by breaking it.

**A review of 06683b6 (the handoff taken once stored, the request root deletes, a long answer), 2026-11-22.**
docs/plugins.md 13 "A review of 06683b6".  X1: `stage()` took the handoff before it stored anything and a failed store
cleared it: an earlier push, unanswered and taken by root, lost its handoff (the mark it forgot given back for a hassmic
root then installed, its late answer no longer read).  Now the handoff changes hands only once bundle and signature
are stored, an earlier one's late answer read first, and goes back where the request is not stored (`handed_late`
again); the callers' forget bookkeeping is `unforgot`.  X2: `ota_watch` deleted `request` again after `ota_nonce` took
it, so a request hassmic wrote in that gap was lost and its handoff never answered; `ota_nonce` alone deletes it now.
X3: `result_read` skips the rest of an over-long first line.  Tests: `fake_plugins_update.py` (X1 +4 checks; 207 s
of `run.py`'s 300 under `-j 8`),
`ota_push_test.sh` (+3: X2's lines cut out of `ota_watch`, a request that cannot be taken, X3); each fix proven by
breaking it.

**A review of 6631974 (with the index at 9b02fdb, the template at 865bacf), 2026-11-23 (PC only).**  docs/plugins.md
13 "A review of 6631974" has the table.  `tkill` allowed (musl's `raise()`, `abort()`, `pthread_kill()`; the slot's
user confines it; `unit-plugrun` starts a zig-built musl program with and without the development flag); a write
counts as a piece of an upload only by its whole route, and no plugin is called after a route word (Echo and index
alike); the C client answers FILE_OK at its bound (its buffer `PM_MAX_PACKET`), FILE_BAD with why where `put()`
refuses one, and `ERR_UNKNOWN` to an unknown type with an id; the wake stream at most `WAKE_SAMPLES_MAX` (4096)
samples a packet (wake 1 recorded anew); a member's word only from the local network, its list over a plain socket;
sizes and offsets of at most 9 digits; HELLO's answer held to the process's generation.  The index: images of a
workflow that are no mapping refused; a package's name, author and description the entry's; attestations six at a
time, the publish job 30 minutes.  The template: hassmic's PC build by one sub-make.  `drop` refused on a plugin's
own message.  Each fix proven by breaking it (the member's plain socket only by reading: on the PC `net_socket` is
`socket`).

**The buttons and rows of a plugin's own: API 0.7, 2026-11-22 (PC only).**  docs/plugins.md 3.3 "As built, API 0.7"
(and 13 "The buttons and rows of a plugin's own" with the table and the proofs): the two pieces 3.3 had left "for a
later minor".  `button`: parameterless, its line "Hears presses of this Echo's buttons, as Home Assistant's "Button"
does"; `BUTTON { key, how }` (message 120) from `main.c` `button_event`, the one place Home Assistant's "Button" event
is told, right after it (`plugin_button`): a press that served a wait for the button and a hold that served a note
reach neither, by construction; five a second per plugin (`BUTTON_PER_SEC`), not with `wake` (the seal's list,
unchanged).  Rows: an entity marked `"page": true` (any kind with a state; not a button or an event; a key of API 0.7,
refused in a manifest for an older one, the only rule held to a manifest's `api`) is a read-only row on the card,
`/api/plugins` `rows` while the plugin runs and Home Assistant lists it, the value there and not again among the
entities; `page` alone is not wider (`wider`'s `X_ENT`).  SDK 9 (`button` callback, `HM_CAP_BUTTON`, `HM_BUTTON_*`);
the template (both examples greet when the action button is held, the Rust client reads `BUTTON`), mww version 7,
the index's `CAPS_BY_API` 0.7 and `page`.  Tests: `make unit-plugin_store`, `unit-plugin_broker`, `unit-hmplugin`,
`unit-plugmsg` (60 types), `unit-web_rows` (new) and `unit-web_browse` (now in `make unit`; it was left out),
`tests/fake_plugins_button.py` (new) and `fake_plugins_sync.py` (the hold that dismisses a note reaches no plugin);
every plugin test moved to API 0.7.  Not tried on an Echo: the buttons' events there are buttons.c's, unchanged.
A review of 541f0a8: a row now only for an entity Home Assistant has (`ha_entity_out`: its key kept), so one whose
key could not be written down keeps its "nokey" notice and shows no state Home Assistant lacks (`hmrows.listed`
lists it whatever the rows say); presses past `BUTTON_PER_SEC` counted apart (`button_n`, a line once in
`REFUSAL_MS`), no longer through `refusal()`, so not in the plugin's `dropped` and never folding its own refusals
into "and N more"; `fake_plugins_button.py` with a stand-in Home Assistant subscribed to "Button" (its events and the
plugin's the same list; it showed that switching plugins on closes Home Assistant's links, so the stand-in connects
again as Home Assistant does); `web_rows_test.py` claims only the text it checks.

**The community switch without the button, and no first start's rule, 2026-11-22 (PC only).**  The maintainer's
decisions (docs/plugins.md 12, the eighth round; 2.7 "As built"): switching community plugins on takes no press,
since each community plugin is installed with the action button anyway; `plugins_community` is an ordinary setting
of the page, on and off by `POST /api/set` from an approved browser, exported (Compare & copy, "make like this Echo",
imports, presets), no Home Assistant entity, off by default.  Gone: `web.c` `W_COMMUNITY`, `community_ask`,
`community_withdraw` and `POST /api/plugins/community`; `settings.c`'s refusal of "on" and `settings_community_on`;
the page's press dialog (its warning in full where the sandbox misses its SELinux wall stays, before "on"); and the
first start's rule (`main.c`: on at a first start where a plugin not listed as official was installed and on, the
decision saved), with `settings_peek_config` and `ps_community_installed`: nothing was released with plugins, so
nothing ran to be kept.  The store's switch is set before the first scan from `settings_peek` (a preset's too, as
for `plugins`).  `sdk/messages.def`'s `BUTTON` no longer names the community switch among the presses no plugin
hears (the template and microWakeWord synced).  Still the same: every refusal while off, installed ones stopped and
kept, a community wake engine down with words naming the switch.  Tests: `tests/fake_plugins_community.py` reworked
(47 checks: on and off from an approved browser without a press, nothing armed and the ring dark; refused from a
browser not let in and unsigned; the old path gone; exported, an import each way, a preset each way; off by default
with no line and a plugin from a file installed; every refusal while off; the community wake engine), and the
page in Brave through puppeteer-core (three sandbox states and install methods: the dialog's warning, "Switch on"
asking for no press, on at once with nothing waiting for the button, off; 390 px).  Each part proven by breaking
it: the export flag (2 checks fail), off by default (8), `/api/set`'s signature (4), the store's check (4), its
scan's mark (11), main.c's words for a community wake engine (1), a refusal of "on" back in `settings_set` (24), a
refusal from a preset alone (1), the setting not reaching the store (22), the page posting to the old path (6 in
the browser).  make host, make unit, tests/run.py (63 of 63, no rerun), make DEVICE=donut STUBS=1.

**The community switch, a review of 00d492a, 2026-11-23 (PC only).**  1: one request (an import, "make like this
Echo", Compare & copy, a preset) that switched community plugins on and chose a community plugin as the wake word
engine had the engine refused: an export lists `wake_engine` before `plugins_community`, and `ps_engine_refused` read
the scan's mark `community_off`, which lags the switch until the broker rescans.  Now `settings.c` applies the switch
before the other lines (`switches()`), and the engine's refusal and main.c's words for a down engine ask the switch as
it is (`ps_community_keeps_off`: not official, the switch off, nothing else refused first); one that switches them
off with such an engine refuses the engine in either order.  2: the warning in full where the sandbox misses its
SELinux wall was only in the switch's dialog, which an import, a preset or a copy skips; it is now also in the install
dialog of every plugin that is not official (`web/plugins.js` `hmwall.of`; the installing Echo's check carries
`sandbox` and `install_method`, `web.c` `check_json`, `plugin.c` `plugin_sandbox`); GUIDE, SECURITY, plugins.md 2.7 and
the setting's help say both places.  3: the store's switch set before the first scan (main.c) is held by a test now.
4: a preset that says otherwise than `state/config` turned the switch to the config's and back at the start
(`settings_load` told the store, `settings_preset` again); `settings_load` only notes `plugins` and
`plugins_community` (`loading`), `settings_preset` tells both once at its end (also where the preset cannot be
applied: the config's value stands, told then).  5: the sibling repositories' READMEs had been reworded by their
later commits already; the comments in the template's and microWakeWord's `test.py` that said the owner's action
button leaves the switch on are reworded.  Tests: `tests/fake_plugins_community.py` (an export's lines both ways, off
with such an engine in either order, the check's fields per sandbox, a restart with a community engine, a preset off
over the config's on, a preset too long to apply), `tests/unit/web_wall_test.py` (`make unit-web_wall`), and the page
in Chromium through puppeteer-core (an import switches community plugins on, no switch dialog: the install dialog of
a file's plugin has the warning in full with the boot image's words for "hassmic" and "su", none for "complete", none
for an official plugin; 390 px, no overflow).  Each proven by breaking it: the engine judged by the scan's mark (1
check fails: off with the engine, the switch's line first; the "on" case then passes or fails by the broker's race),
the switch not applied first (2), the check without the fields (4), the dialog without the warning (the browser),
hmwall ignoring the tier (3 cases), main.c's `ps_community(0)` before the first scan (1), `settings_load` telling the
store (1), no settling at `settings_preset`'s end (1).  Not held by a test: main.c's words for a down engine asking the
switch as it is (`plugin_community_off_now`; with the scan's mark they are wrong only until the rescan, milliseconds).

**Community plugins built in their own CI, attested, 2026-11-23 (PC only).** The owner's decision (2026-11-22):
"community plugins build in their own CI, just make sure it was published by the CI and not user-uploaded". The index
lists, it builds nothing (docs/plugins.md 5.3 "As built", 13 "Community plugins built in their own CI"): every
package, community and official, is its repository's release asset, built by that repository's GitHub Actions and
attested (`actions/attest-build-provenance`); `hassmic-plugins`' `tools/attest.py` asks `gh attestation verify` with
every rule as a flag and reads its JSON again (subject = the package's SHA-256, source = the entry's repository and
commit, a GitHub-hosted runner, the signing workflow that repository's own at that commit), the bundles that held
published beside the package and named in `index.json` (`release`, `release_sha256`, `attestation`,
`attestation_sha256`, read by no Echo). Gone: `tools/community.py`'s build (bubblewrap, the pinned zig, two runners,
`index.py community`/`agree`, the jobs `community` a/b, `community-check`, `head`, `publish-community`), the entry's
`build`, `index.json`'s `build` and `harness`; the harness stays as a pull request's smoke test (`index.py smoke`, job
`smoke`, `tools/sandbox.py`: it runs the release's program, nothing built, no secret). The template got
`.github/workflows/release.yml` (CI called, the program built again and held to the build job's, `tools/release.sh`,
the attestation, the release) and `make index-check RELEASED=<asset>`; microWakeWord's release job attests too. Here:
`TIER.community`'s and the browse row's words, `plugin_index.c`'s note, `tests/plugsite.py` (the tool with the index's
stand-in gh, and its own builder of the same bytes, bundles included). Tests: the index's `test_attest.py` (71 checks:
a real answer of gh 2.105.0 for cli/cli's own release asset, and through a stand-in gh every refusal both where gh
refuses and where a gh that lies is caught: no attestation, another repository, commit, file, runner, signing
workflow's repository or commit, issuer, predicate, gh failing or missing, an answer that is no JSON or not the list),
`test_index.py` (780), `test_community.py` (136: the template built as its release builds it, fetched, attested,
listed, verified, refused four ways, smoke-tested; the harness now reads qemu 11's `MSG_*` names), `test_workflow.py`
(31); the template's `release_test.py` (12), `workflow_test.py` (13), `indexcheck_test.py` (10). Each check proven by
breaking it (the index 32, the template 12, plugsite's cross-check 2; the one first not caught, the source repository,
was masked by the signing workflow's check: the tests now name which refused). make host, make unit, make DEVICE=donut
STUBS=1, tests/run.py (63 of 63, no rerun); the template's make test, rust-unit, release-test, drift; microWakeWord's
make test, drift; the index's make check, drift. Not tried without GitHub: an attestation made in a run, gh against
GitHub's API for a package of ours, the workflows run (parsed by `act -l`).

**The attestation's check, a review of it, 2026-11-23 (PC only).**  Four findings, each fixed in its repository
(docs/plugins.md 5.3 "As built", 13).  (1) The check bound the bytes to repository and commit, not to which workflow,
trigger or tag: any workflow of the repository, run by hand at any ref, could attest a package it downloaded.  Now
each entry's version names its release `workflow`, and `tools/attest.py` takes only that file's own run for the
push of the tag in the release asset's address: `buildSignerURI` and `buildConfigURI` both
`https://github.com/<repo>/<workflow>@refs/tags/<tag>` at the commit, `buildTrigger`/`githubWorkflowTrigger` `push`,
`sourceRepositoryRef`/`githubWorkflowRef` the tag; gh asked with `--source-ref` and `--cert-identity-regex` (the URI
exactly, the repository's name in any case; `--signer-repo`/`--signer-workflow` cannot go with it), the rest read in
its JSON.  The recorded real answer (cli/cli, a run by hand from `refs/heads/trunk`) is refused now; the template's
and microWakeWord's `release.yml` run for a tag's push alone and attest in their own job (microWakeWord's release job
moved out of `build.yml`, which a run by hand at a tag also ran).  (2) Any gh failure in a publish dropped every
listed version (rc 0, an empty index ready to sign): gh's verdicts (`Refused`, `VERDICTS`: gh 2.105.0's words) are
now told from its failures (`Unavailable`: missing, slow, the network, Sigstore's trust root, GitHub's API's other
errors, an answer gh does not print); a version the published site lists fails the build without a verdict, a new
one fails a pull request's check and is left out of a publish, said as no verdict.  (3) Kept bundles were unbounded
at build and refused past 4 MB at signing: one bundle kept (the first that held within 4 MB), none fits = refused.
(4) fetch reused the site's bundle whatever commit the entry named: only for the commit and workflow the site listed
(else GitHub's API again).  (5) The page shows the whole command the index runs (`attest.command`).  Here:
`tests/plugsite.py` writes `workflow` and the stand-in's bundle of a tag's push; `plugin_index.c`'s note.  Tests: the
index's `test_attest.py` 127 checks, `test_index.py` 805 (an old test wrote its bundle after opening the file to
write, so read an empty one and passed for the wrong reason: fixed), `test_community.py` 136, `test_workflow.py` 31;
the template's `indexcheck_test.py` 11, `workflow_test.py` 15, `release_test.py` 12.  Proven by breaking (22: the
index 15, the template 5, plugsite's cross-check 2; one break's first run showed a check's message crashing on an
empty answer, fixed), and against the real
gh 2.105.0 with the recorded bundle (the flags as given pass where they hold, the dispatch refused by the reading,
Sigstore out of reach no verdict).  Not tried without GitHub: the certificate a tag's push of `release.yml` really
makes, gh against GitHub's API for a package of ours, the workflows run (parsed by `act -l`).

**Phase 5 on hassmic's side: calls (API 0.4), 2026-11-21 (PC only).**  docs/plugins.md 8's phase 5 as far as hassmic
goes (13 "Phase 5 on hassmic's side" has the table and every decision).  First, in a commit of its own, `call.c`'s
claim (`call_claim`/`call_release`/`call_claimed`: one call on the Echo at a time, Drop In refusing "busy" in its old
words while another has it) and `core_dropin` made `core_call(who, ...)` with Drop In as one caller; Drop In's tests
(`fake_ha_dropin.py`, `blueprint_dropin.py`, `ha_real_dropin.py`) unchanged and passing.  Then plugin API 0.4:
`call.c`'s media without a codec (`CALL_CODEC_PCM`: the gated, gain-corrected 20 ms frames to `send` as s16le, PCM in
by number into the same jitter buffer, a missing frame the last one faded by 6 dB a frame, five at most), the
capability `call` (`CALL_INCOMING`, `CALL_ANSWER`, `CALL_HANGUP`, `CALL_OUT`, `CALL_RINGING_THERE`, `CALL_LIVE` with
the call's audio socket, `CALL_END`; `ACTION` gains a call token for actions marked `"calls"`), the broker's state
machine (`plugin.c` "calls": a teller thread tells the core in order, the claim goes once the core said idle; the
media's reader thread; ring 30 s, the far side's answer 10 s after a person's, a call out taken within 2 min; three
unanswered rings in 10 min, then `LIMIT`), the button, the screen's Answer/End, "stop" and "hang up" dispatched to
whoever has the call, the screen's call view naming the plugin beside the caller, the card's "Calls" row.  The SDK's
calls (`hm_call_*`, `hm_action_token`, the `call_answer`, `call_hangup`, `call_audio` callbacks; SDK version 6), 7
message types (56), their vectors.  Measured: `tests/fake_plugins_call.py` (72 checks: a stand-in phone under the
launcher, the Show's build with a stand-in UI, Home Assistant keyed, a second Echo for Drop In both ways, the call
microphone's tone as the room both ways, every refusal, a crash mid-call), `make unit-call` (the claim, PCM out and in,
the faded frame), `unit-plugin_broker` (every call check both ways: form, state, capability, rate, tokens, rings,
the plugin gone or stopped mid-call), `unit-plugin_store` (`calls` only with `call`, wake and call sealed apart, the
wider rules), `unit-hmplugin` (a call out and its audio through the client), `unit-plugmsg` (56 types),
`unit-plugfuzz` (a phone seeded, every input's call ended and checked).  The microWakeWord plugin's version 4 is
version 3 built for API 0.4; the template's examples are for 0.4 too.  Not seen on an Echo: a plugin's call on a
Dot's mixer and a Show's AudioTrack (the Voip stream and micHfp as Drop In has them, untouched), a real SIP plugin
(#186's author's to port), the ring's call patterns from a plugin's call on a Dot.

**Versioned scopes, in all four repositories, 2026-11-23 (PC only).**  The maintainer's decision (2026-11-22):
"versioned scopes and strict backwards compatibility, so plugins can define their min requirement for each scope they
need", in place of 0.x's exact minor (docs/plugins.md 3.1, 5.9, 13 "Versioned scopes").  `core` and one scope per
capability, all at version 1; a version only adds (`tools/mkplugmsg.py`'s rules, `sdk/scopes.lock`, which `make
unit-plugmsg` holds every recorded version to); a manifest's `requires` names exactly core and each capability's
scope; hassmic speaks the plugin exactly those versions both ways (WELCOME names them, `psend` and `message()` hold
to them, HELLO carries the client's whole table: `REFUSED_SCOPES`); decoders strict (bytes after the last field
malformed).  "Needs a newer hassmic: <scope> <n>" at install, at scan (`m.newer`: the card, never started, the self
test not waiting) and in the index's choice (`pf_best` by requires met; the browse row names the newer version's
needs).  Removed, never released: `pkg/<api>/` and packages beside (`PS_BESIDE`, `/drop`), the fetch before an
update (`web_plugins_prepare`, `keep_beside`, `pf_for_api`, the bundle's `plugin-api`, `PREP_S`), held updates and
"Install it all the same" (`/api/update/anyway`, `ota_forget`, the self test's forgotten mark), the week's sweep
(`ps_obsolete_sweep`, `.api-since`, `obsolete_thread`), `web_plugin_auto`, `ps_caps_built` and
`HASSMIC_PLUGIN_UNBUILT` (now `HASSMIC_PLUGIN_SCOPES=<scope>:<v>`, lower only), `tests/fake_plugins_update.py`
(`tests/fake_plugins_selftest.py` keeps its self test half and checks that nothing is held or fetched).  The
index: `SCOPES` for `CAPS_BY_API`, `requires` per version, its C cross-check with `HASSMIC_PLUGIN_SCOPES`.  The
template and microWakeWord (version 8): manifests with `requires`, SDK 10 synced, the Rust client's HELLO/WELCOME
with scopes and strict decoding.  Tests: `make unit-plugmsg` (the rules each broken,
`tests/unit/plugmsg_scopes/`), `unit-plugin_store`, `unit-plugin_broker`, `unit-hmplugin`, `unit-plugin_index`, every
PC test (`tests/fake_plugins_selftest.py` new), the index's `make check`, the template's and microWakeWord's tests;
22 rules proven by breaking them in this tree (two first missed or caught by chance: a check added for each), 17 in
the index (one first missed: a case added).  Not tried on an Echo.

**Versioned scopes: a review of 4e0a202, 2026-11-23 (PC only).**  Eight findings, each fixed in the repositories
it touched, the wire format changed where it had to (nothing of the plugin system is released: `sdk/scopes.lock`
recorded anew once, and says so).  1: the lock tied to the releases: every line the newest tag `v*` (betas too) had
must still be in it (`mkplugmsg.py` `released_lock`, `released_why`; `make unit-plugmsg` asks where git and such a
tag are and says so otherwise; CI runs `--released`, which fails without tags; a plain run never records anew a
version a release's lock had).  2: Browse after a fall back: "Installed, needs a newer hassmic" where the index has
nothing newer for this hassmic (`hmbrowse.offer`/`broad` share `offered`).  3: versions for enum values, constants
and manifest keys: a field's `enum:E` in `messages.def`, `pm_<enum>_ok` in `pm_check`, every packet held to
`pm_check` before it goes (`psend`, the C client's `put`; the Rust client's readers and writers), `CAP_*` any of
this build's (DENIED stays DENIED), `PM_CONST_SPOKEN`; `keys` lines and `pm_key`, `plugin_store.c` `keys_versioned`
in every object the manifest reader walks, the index's `KEYS` and `manifest_check` the same, held to each other by
the index's `make check` on hassmic's code built as a later hassmic's (`tests/unit/scopes_demo.py`: net.lan 2
widens, ha.entities 2 within), which `make unit-plugin_store` also builds its test against (`-DSCOPES_DEMO`).  4:
each version above 1 marked `widens` or `within` (required, recorded); `requires_wider`: a raise into a widening
version `PS_MORE` (the button), within `PS_SPEAKS` (shown), every raise listed, an unreadable installed manifest held
against version 1.  5: the greeting's lists of scopes 255 for good (`PM_SCOPES_MAX`), WELCOME without its 32-bit
capability set (what was granted is the scopes spoken; `hm_granted`, `Info::granted`), `pm_caps_t` 64 bits inside
(`PM_CAPBIT`, `CAPS_MAX` the generator's guard), the buffers sized by static asserts; CAP values each its own
scope's.  6: `pi_version.req` u16 as written.  7: `ps_sealed` counts an unread, newer or package-less plugin as
sealed; the newer card keeps `requires`.  8: stale words (`plugin_fetch.h`'s pf_json, `hmplugin.c`, the removed
machinery's rows in docs/plugins.md 13).  Also: `tests/unit/plugfuzz.c`'s seeds were of the old HELLO and did not
build.  Proofs: 32 breaks on copies, each caught by the test named (31 in this tree, the index and the template's Rust client, and the index harness's WELCOME by the index's smoke of the template's program); two were first missed and got a test: a value of a later version in a vector of a message whose layout also changed (refused either way: `PICK`, a message of one layout, in `tests/unit/plugmsg_scopes/demo.def`), and `ps_sealed` under a mark an earlier test had left.  Gates: `make host`, `make -j8 unit`, `make DEVICE=donut STUBS=1`, `tests/run.py -j 8` (63 of 63); the index's `make check` and `make drift`; the template's `make test`, `rust-unit`, `release-test`, `drift`; microWakeWord's `make test` (in a network namespace of its own, as `tests/run.py` runs every test: on this PC's own network it fails at HEAD before these changes too, hassmic closing its 127.0.0.1 link as one it no longer has, `netaddr.c`), `drift`, `release-test`.  Not tried on an Echo.

**Versioned scopes: a review of 61e3d8e, 2026-11-23 (PC only).**  Five findings, each fixed.  1: `>-` passed on any
enum, and an `ERR` (both clients waited for it, only PINGs answering), a `CALL_END`/`CALL_HANGUP` (the claim held),
an `ACTION` for its `from` (`action_send` told Home Assistant it went) or a `STATE` (the last one told stood) could
have been left unsent.  `messages.def` marks a message `drop` (`msg ... SCOPE drop "..."`, recorded in the lock with
it, `pm_droppable`; never the greeting, OK or ERR); `mkplugmsg.py` refuses `>-` on an enum that a message not so
marked holds, and ERR's 65535; the rule in `messages.def`'s head and PROTOCOL.md: `>-` only where the enum is what the
message is about, never on an answer, an end, a state, a reason or a qualifier.  Of the messages, only `BUTTON` is
marked: an event whose whole point is its key and how (a key a plugin does not have is a press that never
happened).  Considered and not marked: `ERR` (an answer), `REFUSED` (the greeting's reason), `CALL_HANGUP`,
`CALL_END`, `REQ_END` (ends), `STATE`, `MUSIC_STATE` (states), `MUSIC_CMD` (a command and its reason: a new command
is a new message), `ACTION` (`from`), `REQ_START` (`source`), `REQ_TEXT` (its `kind` qualifies the text, which is its
point: a new kind of text is a new message), `WAKE_FAILED`, `FILE_BAD` (answers), `CONNECT`, `UDP_OPEN` (`CAP`, never
a later value).  `psend`'s 0 for a packet left unsent is `BUTTON`'s alone; any other is hassmic's error, -1, so
`action_send`, `entity_set` and the `told_*` never take it for sent (the broker test reaches that branch through
`h_nodrop`, `tests/unit/plugin_harness.h`); `plugin_button` asks a copy (`pnot_for`) before `bucket_take`, and takes
any key this build has (`pm_button_key_ok`).  The demo's `MUSIC_BUFFERING` now falls back to `PLAYING`;
`BUTTON_KEY_MIC>-` stays.  The C client's `put()` says why it did not send (`put_why`): `HM_ERR_NOT_SPOKEN` (65535,
the client's own) for a message or value not of what is spoken, `HM_ERR_BAD` else, through `ask()` and the store's
and connect's `*why`; the Rust client the same (`ERR_NOT_SPOKEN`, `scopes_out`/`Info::sends`), its `*_LATER` tables
without `Option` (no message it writes is ever left unsent; an `unsent` line of one fails its test).  2: the
template's sub-make of hassmic took `HASSMIC=<tree>` from the command line as hassmic's own list of sources: the
target clears `MAKEOVERRIDES` and runs it under `env -u` of every command-line variable (`tools/makefile_test.py`,
in `make test`; a clean worktree of this tree builds from nothing under `make test HASSMIC=<it>`).  microWakeWord's
Makefile makes no sub-make.  3: `requires_wider` runs last, after the settings' rows; `struct ps_changes` counts
what has no place (`more`, `more_shown`), the check says `changes_more`/`shown_more` as numbers, the page "And N
more." (`hmbrowse.changes`).  4: `released_locks` reads each tag's `sdk` tree and the lock's entry by its mode (a
symbolic link, a submodule, a directory: no file), then the blobs; a lock with a line that is no lock's is named, and
fails `--released`.  5: the release job's fetch is `--prune --prune-tags`; the test runs that line in a clone whose
origin deleted a tag.  Proofs: 18 breaks on copies in this tree, each caught by the test named (the drop rule, the
mark in the lock, the greeting/OK/ERR unmarked, ERR 65535, the mark's word, `pm_droppable`, `psend`'s guard,
`plugin_button`'s order, `put_why` and `ask()`, the demo's state back to `>-`, `requires_wider`'s place, the count,
the check's JSON, the page's words, a symbolic link's lock, a lock of other lines, the fetch's pruning); `psend`'s
guard first had no test that could reach it (no header mkplugmsg makes can) and got one (`h_nodrop`), and the
check's JSON one in `fake_plugins_ha.py` (29 rows more, 5 counted).  The template: its Makefile without either half
of the fix caught by `tools/makefile_test.py`, and the Rust client's three by its own tests.  Gates: `make host`,
`make -j8 unit`, `make DEVICE=donut STUBS=1`, `tests/run.py -j 8` (63 of 63); the index's `make check`, `make
drift`; the template's `make test` (also against a clean worktree of this tree), `rust-unit`, `release-test`,
`drift`; microWakeWord's `make test`, `drift`, `release-test`.  Not tried on an Echo.

**Versioned scopes: a review of 4c55b54, 2026-11-23 (PC only).**  Seven findings, each fixed.  1: a shallow clone
holds nothing (`git merge-base --is-ancestor` answers "not an ancestor" for a tag past its boundary, and a version
an ancestor beta carried went without a word): `released_locks` asks `git rev-parse --is-shallow-repository`;
`--released` fails, any other run says it skipped, "a shallow clone"; the test clones its repository `--depth 1` with every
tag.  2: `git cat-file --batch`'s answers each passed over whole, whatever the object's type; a tag whose lock is
no file fails `--released` and is named by any other run, which holds every later tag all the same (the test: a
tag whose `sdk/scopes.lock` is a directory, before every other).  3: a value of a later version may name no
fallback, `X=9@2>-`: no earlier value is right, the packet is not sent to an older peer at all (`pm_<enum>_for`
`PM_NOT_SENT`, `pm_fit` 1; `psend` returns 0, counts it, says it once a start, not as hassmic's error; the C
client's `put()` -1, not sent; the Rust client's tables `Option`, `fit` `None`); recorded in the
lock (`D=4>-`), the vectors' `unsent` lines (the C vectors test and the Rust client held to them); the authoring
rule in `messages.def`'s head and PROTOCOL.md (the fallback is what an older peer should act on; never a failure or
refusal to a success, a command to another command, an event to one that did not happen); `demo.def`'s `D=4@2>-`,
`scopes_demo.py`'s button 2 (`BUTTON_KEY_MIC`, hassmic to the plugin) and audio.music 2 (`MUSIC_BUFFERING`, the
plugin to hassmic).  4: an update's lines: the capabilities first, then the versions (`requires_wider` after the
capabilities' loop), versions within one after another folded into one line, and the last `PS_CHANGES_ASK` 8 of
the 24 places only for lines that ask; `scopes_demo.py`'s state to 35 (2 to 4 within, then by turns).  5: the
lock's head is `LOCK_HEAD` word for word (`--check` fails, a plain run writes it; its own note below a blank
line).  6: the release job fetches the tags anew and runs `--released` right before `gh release create`; the way
out of two releases that carried a version otherwise in DEVELOPMENT.md "CI and releases" (a job-wide concurrency
group across branches was not taken: GitHub cancels a pending run of a group when another queues, and a release
could be skipped without a word).  7: `psend` and `put()` take a `struct pm_w` they mark `fitted` and refuse a
second time (one encoded buffer, one peer); the HELLO refusal's list of scopes says "and more" when cut.
The C client's `put()` is tested itself (`tests/unit/hmplugin_put_test.c`, the client
included: a buffer sent once refused, a `>-` value not sent).  Proofs: 26 breaks on copies, 25 caught by the test
named; the 26th (put() without its own "not sent" line) changes nothing a caller can see, since `pm_check` refuses
the same packet the same way.  Three were missed at first and got a test (the demo vectors' `unsent` lines, the CI
check robust to a missing line, put() itself); three breaks were too wide and were narrowed.  Gates: `make host`,
`make -j8 unit`, `make DEVICE=donut STUBS=1`, `tests/run.py -j 8` (63 of 63); the index's `make check` (its demo
cross-check now on state 35, button 2, audio.music 2 too) and `make drift`; the template's `make test`,
`rust-unit`, `release-test`, `drift`; microWakeWord's `make test`, `drift`, `release-test`.  Not tried on an Echo.

**Versioned scopes: a review of 60a8589, 2026-11-23 (PC only).**  Seven findings, each fixed.  1+2: the lock tied
to every release, not the newest by its date: `mkplugmsg.py` `released_locks` reads each tag `v*`'s lock (one `git
cat-file --batch`; `main`'s betas and `release`'s releases, which each lack what the other has) and whether HEAD
descends from it (`git merge-base --is-ancestor`); `released_why` holds the lock and `messages.def` (its snapshot)
to each (scope, version) a release carried by set equality (a line added to a released version, as the review's
`STATE_MORE` in state 1 with its lock lines by hand, is refused), a version missing altogether only where an
ancestor tag carried it (a push to `release` without `main`'s newest beta passes; `main` cannot change a version a
release-branch tag carried), and two tags that disagree fail; `--released-from` gone, the tests make a repository of
their own with both branches tagged in turn (`tests/unit/plugmsg_scopes_test.py`); lock header, PROTOCOL.md,
SECURITY.md say what holds and what not.  3: a multi-scope message holds core's enums and `CAP` only.  4: every value
of a version above 1 names its fallback (`X=9@2>FAILED`, a value of an earlier version, recorded in the lock, refused
without); `pm_<enum>_for`, `pm_fit` (in place, every enum field of a packet, lists too), run by `psend` and the C
client's `put()` on every packet; the vectors' `fit` lines (the C vectors test holds `pm_fit` to them), the Rust
client's `fit` and `ERR_LATER`/`MUSIC_LATER` tables held to them (client version 10); `scopes_demo.py`'s call 2
(`HANGUP_ELSEWHERE=7@2>STOPPED`, `RESULT_ELSEWHERE=6@2>FAILED`) proves both ways, `make unit-plugin_broker` and
`unit-hmplugin` built against it a second time (`build/scopes_demo/plugmsg.h`, one rule for the three).  5: a raise
lists every version between, each in its words; a capability asked for anew (`widening_lines`) and a first install
(`ps_widens_json`, the check's and the card's `"widens"`, `plgCapList`) every widening version's words up to the one
required; a version's words 300 bytes at most (`PM_VERSION_DOC_MAX`, `PM_WIDENING`); `scopes_demo.py` net.lan to 4
(2 widens, 3 within, 4 widens).  6: the C client's `answer()` holds every packet to `pm_check` before it takes it
as an answer.  7: a plugin with an unread manifest shows the version its listing names (`ps_scan` by
`pkg_version`); Browse "unread" where the index's is not newer.  Also `plugin.c`'s HELLO refusal sized to the card's
200 bytes (`-Wformat-truncation`); a demo test that passed by its layout, not its value (`plugmsg_scopes_test.c`).
Proofs: 26 breaks on copies, each caught by the test named (fix60/proofs.txt: 21 in this tree, 4 in the template's
Rust client, and the reviewer's tagsim run with the fixed tool: its release branch passes, its main with
`STATE_MORE` refused).  Four were first missed or caught by chance and got a test: the check's and the card's
`"widens"` (`tests/fake_plugins.py`), the Rust client's mapping in `music_state` (`music_state_packet`, held with a
table of its own), a fallback changed to another value of version 1 (demo.def's `C=3`), and a demo check that passed
by its layout, not its value.  Gates: `make host`, `make -j8 unit`, `make DEVICE=donut STUBS=1`, `tests/run.py -j 8`
(63 of 63); the index's `make check` (its demo cross-check on net.lan 4, call 2) and `make drift` (nothing of it
changed); the template's `make test`, `rust-unit`, `release-test`, `drift`; microWakeWord's `make test` (in a
network namespace of its own), `drift`, `release-test`.  Not tried on an Echo.

**Calls: a review of fc43c40, 2026-11-22 (PC only).**  C1 (high): Drop In let go of the call's claim in `end_call`,
up to 20 ms before its loop told the core "idle"; a plugin's ring or call out in between took the line, and Drop In's
late "idle" then took the ringtone, the light, the screen's peer, listening mode and the music's pause from it (a
silent, invisible ring the next press answered; the room sent while the Echo showed no call).  Now Drop In lets go
only after the core heard its "idle" and only while no call of its own began meanwhile, and `core_call` shows only
the `who` that has the claim.  W1: a ring refused busy costs a look of its own (one a second, two at once).  C3, the
coordinator's decision (the safer default; the maintainer may reverse it): a call coming in is answered only by a
person at the Echo (button, screen); a token (an action marked `calls`) places a call going out and nothing else,
and `CALL_LIVE`'s token is not looked at; page, GUIDE, plugins.md 3.6 and 4.11 (SIP: no `answer` action),
SECURITY.md, PROTOCOL.md and the install line ("Makes and takes calls: a call coming in is answered only at the
Echo, one goes out only when Home Assistant or the settings page asks. Hears the room during a call") say it.  C4:
the answer here tells the core `CALL_ANSWERING` (the ringtone stops at the press, the light shows connected).  C2:
the test's "no room after the end" read the SDK, not hassmic: `testcall` now keeps a `dup()` of the room's socket and
reads it after each end (EOF and no frame).  C5: 3.6 said mute and do not disturb end calls; they do not.  C6/W6:
the screen's peer cut at a character's edge, the core's peer 128 bytes; the teller started in `plugin_start` and made
again while states wait.  W2: the media reader counted only whole frames: packets of one byte, ~690 000 a second, a
core of hassmic's time; every packet counts now, and one of another size waits `READ_MIN_MS`.  W3: one stray number
far ahead silenced the rest of a call (and a 16-bit numbering's wrap would): three frames in a row more than 64 away
start the jitter buffer anew.  W4: a frame exactly 32 behind overwrote the newest's slot.  W5: the last 10 ms of a
call's room started the next call.  Measured: `fake_plugins_call.py` 90 checks (the race five times without a wait,
the kept copy after both ends, the slow answer, the tokens refused for an answer, the 63-byte cut), `unit-call` (a
stray 1000050, a wrap from 65535, a restart from 99, the frame 32 behind, the leftover), `unit-plugin_broker` (a
fresh token refused for a ringing call, `CALL_ANSWERING` told, the busy look, one-byte packets for a second: 2 ms of
CPU, a teller that could not be made at first); each fails with its fix taken out (C1: both halves out; either alone
passes).  Not seen on an Echo: any of it.

**Calls: a review of e8d52b9, 2026-11-22 (PC only).**  D1 (medium): a LAN host that sends captured Drop In packets
again passes the AEAD (the nonce is the call id, direction and number, all in the packet).  Since W3 three old frames
in a row started call.c's jitter buffer anew from them and the far side's own were then dropped as "far": the Echo
replayed the far side's earlier words (the reviewer's repro: 2 of 140 genuine frames played, 128 replayed).  Older,
and worse: every replay moved the address the room is sent to (sealed, but to the replaying host instead of the other
Echo) and refreshed the call's keepalive, so a call outlived its vanished peer.  Now the new start is for a plugin's
call only (`m.who`), and `dropin.c` `on_audio` keeps a replay window (32 numbers behind the newest, a bit each):
a frame taken once, the address and `rx_at` moved only by a frame newer than all.  The wire is unchanged (released
Echos call this one and back).  D2: the "numbered anew" line once, then once in 10 s with the count, and the call's
count at its end (alternating numberings made ~33 lines a second).  D4: BUSY's words for a ring asked too fast were
off by one (the bucket: one a second, two kept).  D5/D6: Drop In let its claim go at each "idle" told, and its queue
for the core dropped the oldest event when full: an "idle" could go (claim held for good, no call either way until a
restart), and a Drop In placed on the claim the one before had left lost it at that one's "idle" (its states not
shown).  The claim now goes when the queue is empty and no call of Drop In's runs, and a full queue drops results,
then states of calls that are over, never the current call's nor the last "idle".  Notes: `core_call`'s guard has a
test of its own (`HASSMIC_DROPIN_LATE_IDLE`: Drop In's end in the order before C1's fix, `fake_plugins_call.py` 6d);
`call_led` compared by name; CALL_LIVE's token stays on the wire (API 0.4's layout), read as every text field and
never used, PROTOCOL.md says so; GUIDE and SECURITY.md say that an action marked `calls` can, on the plugin's side,
connect a caller who rang there first (an outgoing call the owner allowed).  Measured: `unit-dropin` (new: dropin.c
and call.c against a stand-in Echo over loopback: replays not taken, the room not redirected, a moved peer followed,
the call ended 1 s after the last new frame while replays go on, the core held up through 20 refusals and two calls),
`unit-call` (the reviewer's replay against Drop In's media: 140 of 140; 99 new numberings: one line and the count),
`fake_plugins_call.py` 6d; each fails on e8d52b9 (6d with the guard taken out).  Not seen on an Echo: any of it.

**The built-in microWakeWord deprecated, the owner's move, and updates of another plugin API, 2026-11-21 (PC only).**
The maintainer: do not cut the built-in engine yet; mark it deprecated, give the owner a button that moves to the
plugin, and cut in a later, named release (docs/plugins.md 5.9 rewritten, 8, 12's seventh round, 13).  Built: the
page says "deprecated" wherever the engine is chosen, Home Assistant's problem sensor "Built-in microWakeWord is
deprecated: move to its plugin" while it listens; the Wake word page's "Move to the plugin" (plugins on, the plugin
from the index with the action button, each model through the store's item path with its threshold and window, the
same two words, the engine last; "Switch back" is the setting); the bundle's `plugin-api`, the plugins' builds
fetched and kept beside before an update of another plugin API (an online update held back and said where one would
stop, "Install it all the same" on the page; a push never held), packages for an older API deleted a week after the
self test, and the wipe of files and storage when an update drops `wake`.  Measured: `tests/fake_mww_migrate.py` 26
checks with the real plugin's PC build (a real "Alexa" heard by the plugin after the move); `tests/fake_plugins_update.py`
20; `make unit-plugin_store` with the week's edges and the wipe; the plugin's own `make test` against this tree 16.
Seen in a browser (brave, 1280 and 390 px): the Wake word page before, the move's dialog, the plugin's dialog, the
wait for the button, the page after.  Open: the cut release (5.9 says what must be true first: the CPU and latency
measurements on a Dot 2 among them), anything of it on an Echo; the update entity cannot say before the download
which plugins an update would stop.

**The move copies, and updates with plugins say more, 2026-11-21, a review of 387b298 (PC only).**  Eleven findings
(docs/plugins.md 13 "The move copies" has the table, 5.9 the rules).  The plugin's list is its own folder (no alias
to `state/mww`): the move copies each model there through the item path, fields checked and brought into the
plugin's range before anything is written, kept only where the plugin checked it; an Echo whose plugin read
`state/mww` gets its own copies at the next start (`ps_mww_own`).  The engine switched only from the built-in one,
else copied and the switch offered as its own step; only the official plugin without a question.  A push's prep
within its 30 s in all (timed lock, `pf_look_until`), its wake plugin's self-test mark forgotten.  A plugin switched
off, plugins off: not held, said (`note`).  The week by running time without Home Assistant's clock; room beside
made at `PS_BESIDE`; the wipe retried until done.  The reviewer's scripts were gone from the scratchpad: the new
checks reproduce the findings against 6f39dd8's build instead (`fake_mww_migrate.py` 18 of its checks fail there and
the rest never runs, `fake_plugins_update.py` 7: the push answered after 45 s, the switched-off and plugins-off
updates held or silent, no "0.1 0 <age>", no room made).  Tests: `fake_mww_migrate.py` 41 checks,
`fake_plugins_update.py` 36, `unit-plugin_store` (the week by running time, the wipe retried), `unit-plugin_broker`
(`plugin_item_checked_only`), the plugin's own `make test` (its models in its own list).  Screenshots (brave,
1280 and 390 px): the move from the built-in engine, the copy beside Amazon's engine and its separate switch.  Open:
nothing of it on an Echo; a move interrupted by the plugin stopping mid-copy is covered by the unit test only.

**The members' handover as it holds, 2026-11-21, a review of a6c5a00 (PC only).**  A member with the network's key
kept another member's newer list out (T1: the ticket's 64 nonces spent as each was told; E1, E3: a place of its own
over the honest member's as it arrives, for good; C1: one arb message under the honest id with a counter ahead, arb
drops that member until a restart).  The maintainer's decision: the handover is not made to hold against a key
holder (it already disturbs arbitration, Drop In, ducking); the guarantee is the site's daily look and the week's
warning.  Built: the nonces a ring of the last 64 per ticket (no cap, no early ticket); E1, E3, C1 said in
SECURITY.md, 5.6, GUIDE.md and the comments, "five minutes at the most" and R3's closing withdrawn; `.revoked-at`'s
older form ahead of the clock is no word.  Tests: `fake_plugins_sync.py` 183 (the two new checks fail against
a6c5a00's `plugin_fetch.c`: 64 answered, the honest one 404), `unit-plugin_index` 19,250 (the new check fails
against a6c5a00's).  The review's `repro_rev23.py` T1: the list taken while every ticket is spent.  Open: E1, E3,
C1 by decision; nothing of it on an Echo.

**The self test for what the owner chose, 2026-11-21, a review of 913ec8d (PC only).**  Six findings (docs/plugins.md
13 "The self test for what the owner chose" has the table).  `plugin_selftest_ok` excuses the wake plugin only for the
owner's choices (plugins off, `PLUGINS=0`, the plugin switched off, withdrawn); a silent launcher, the sandbox, an
unread manifest or acceptance, a missing capability, a changed program, no package for this API hold the update again
("install it all the same" and a push drop the mark).  A slot left empty takes a word of the saved pick listed later
(`core_wake_plugin_changed`).  `ps_mww_own` does nothing without the official wake plugin there and read (no mark, no
log, the marks and fields left).  No `key` for an unread card; `mww_field` clamps before it rounds.  Known limits said
in 5.9 (room beside past a ROLLBACK build's package, a crash before `accepted`, a fallback to the alias era without
its fields).  Tests: `fake_plugins_update.py` 44 checks (against 8240eb0's build the silent launcher's and no
package's fail), `fake_mww_migrate.py` 60 (against 8240eb0's 15 fail: the no-plugin start, the sideload's, 0.995, the
start without a package, the key, and the alias era's copy behind them); the review's three scripts against the new
build: none reproduces.  Open: nothing of it on an Echo.

**The move once, room after the install, 2026-11-21, a review of 61028a8 (PC only).**  Ten findings (docs/plugins.md
13 "The move once" has the table, 5.9 the rules).  `ps_mww_own` after the first scan, once (`state/plugins/.mww-own`),
official with `wake` only, never over a model the plugin has, files and fields only (the plugin checks and names the
copies); `mww:` artifacts carry two files.  Room beside made by the store's install after the new package is in place
(`ps_stage_room`).  `plugin_selftest_ok` asks only for a wake plugin that runs.  `mww_field` at two decimals; the
prep's lock against the monotonic clock; `.api-since` with the boot's id and clock; a copy again keeps the plugin's
fields (`kept`), "switch" refused while it listens, the fingerprint in the dialog; a failed handoff clears the note.
The reviewer's five scripts against the new build: none reproduces (r1's own setup check fails as it should: the
copy keeps the two files only).  Tests: `fake_mww_migrate.py` 54 checks, `fake_plugins_update.py` 40,
`unit-plugin_store` (against a6c5a00's build 10 of `fake_mww_migrate.py`'s new checks fail, and the fingerprint's,
added after that run, reads a field that build does not have; 6 of `fake_plugins_update.py`'s; 12 of the unit's, the
restart within a boot and a day of restarts among them, with a stand-in for `ps_stage_room`).  Not checked by a test: the prep's lock against a wall clock that
steps (a PC test cannot step the clock), the move's dialog's words.  Open: nothing of it on an Echo.

**The members' handover bounded in all, 2026-11-21, a review of 6f39dd8 (PC only).**  Six findings (docs/plugins.md
13 "The members' handover bounded in all" has the table, 5.5 and 5.6 the rules).  The revocation list's floor line
never falls (a clockless take kept the vouched line).  Fetches from members four at once, then one per 20 s, their
log lines five, then one per 10 min, the rest counted; a place per arb id, source address and port, the one that
began to wait first asked first.  A request for a member's list names a ticket from the announcement (`M_REVOKED` 19
bytes), its nonce taken once per ticket, a ticket for two hours; the announcement's serial and port are readable on
the LAN, said.  A member's newer list is word as of its serial; `.revoked-at`'s older form without a clock is no
word.  The index's old-form exception only under a3cbbc5's time.  The reviewer's `repro_members.py` speaks the old
11-byte message, which this build ignores (0 of 5); adapted to the ticket (scratchpad `w23/repro_members_v2.py`):
R1 still reads the announcement (by design, said), R5 200 then 404, R2 3 fetches and 3 lines for 497 messages, R4
refused; R3 there asks neither the spoofer nor the honest member within its 18 s, since R2's places wait ahead at
three a minute; `fake_plugins_sync.py` checks R3 alone (not closed against a member with the key: the next review).  Tests: `unit-plugin_index`
19,249 checks (7 fail against 61028a8's plugin_index.c), `fake_plugins_sync.py` 181 (the R2 and R3 checks fail with
the budget and the place key taken out: 496 fetches, honest asked 0x), the index's `make check` (its new check fails
against the tool before).  Open: nothing of it on an Echo; the announcement still shows the LAN that an Echo has
plugins.

**Sync between Echos, 2026-11-19 (PC only).**  5.4's "the acceptance travels" is built: the acceptance voucher
(`ps_voucher`, keyed with `arb_web_key`), the target's judgement (`web.c` `sync_judge`: nonce, mode, MAC over its
own check's findings, member heard, official, this API, "never back" known), the install through the install slot,
the announcement (log, `state/plugins/.synced` shown on every page until dismissed, Home Assistant's `synced`), and
the page's "Copy plugins" table (package, settings without secrets, files by digest).  `tests/fake_plugins_sync.py`:
81 checks, 25 s.  Not seen on an Echo.  Open: `storage` (not built), a community listing and the revocation list
(phase 3), the second press for `request.audio` with `net.*` (no such capability yet; marked in `sync_judge`), the
house-wide secret sealed Echo to Echo (5.4: not built until asked for).  docs/plugins.md 13 "Sync between Echos".

**Sync's announcement, 2026-11-20 (PC only; after a read of 0fc16f7).**  Kept: any member may vouch, no button on
the target for an official plugin.  Changed: the note is written (statefile.c, "pending") before the install and
resolved against the store at the next start; one note an install, 16 at most, the 17th sync answered "button";
each keeps the key of the browser that brought the package; dismissed by a request only from another browser let in
with the target's own button (`state/web_vouched` marks the ones let in on a voucher; browsers of earlier builds
count as the button's), else by the action button through the page's one wait (`W_NOTE`, armed for the notes there
at that moment); every member's page shows the others' notes.  `sync_judge` also refuses: plugins off on the
target; a version older than the newest the target saw listed (`plugin_fetch.c` `pf_seen`, `state/plugins/.listed`,
only raised; no list ever seen: nothing to hold against, said in docs/SECURITY.md).  `synced` held in the core until
a link of Home Assistant's subscribes (keyed where a key is set), over a restart through the note's `told` mark.
`/set` takes no secret; `/api/plugins/sync` hashes without `ps_lock` and grows its answer (8 MB, else an error).
`accepted`: "synced, voucher named <node>".  `tests/fake_plugins_sync.py`: 116 checks, 37 s.  Not tested: the
page's own drawing of the notes (node syntax only), an answer of `/api/plugins/sync` past its bound (the test
plugin has one list), the digest read while a file changes, a power cut between the note and the install (a
"pending" line written by the test stands in for it).  Not seen on an Echo.  Known and left: a press meant for the
assistant while a `W_NOTE` wait is armed takes the note off (as adb's wait; log and event stay).  Changed by the
ninth read (below): `state/web_button` in place of `state/web_vouched` (what is not listed counts as vouched), the
dismissal by numbers, the wait for the button bounded, a dismissed note's event kept on file.  Changed by the
tenth read (below): the note's wait is served by the button held 1 s, never a press (the "known and left" above is
gone with it), three such waits an hour an Echo, the note settled by the folder's package, never older than what was
installed before.

**On the Echos, 2026-11-19.**

| | Dot 2 (biscuit, 3.18, USB) | Dot 3 (donut, 4.4.22) | Show 5 (checkers, 4.9.77) | Dot 5 (cannoli) |
|---|---|---|---|---|
| `scripts/plugin-probe.sh`: `plugrun -T` with the probe built by zig 0.17.1 (static musl) | 73 checks, 0 wrong; domain `u:r:hassmic:s0`; uid 6900, 32 MB, 64 descriptors, 8 threads | 73, 0 wrong; no hassmic domain (the launcher's own, `su`) | 73, 0 wrong; no hassmic domain | not run: adb there does not know this PC's key |

The Dot 2 then got this tree by `ota-push.sh`: hassmic under `plugrun -L` from `main.sh` (the launcher root's and
init's child, hassmic `puffin`), self test passed, promoted.  The plugin from its repository (zig, 114 kB stripped,
a sideload) installed through the real page (the button by `sendevent`), runs as uid 6900 under the launcher, took
pymicro-wakeword's `alexa` and `okay_nabu`, and listens as the engine ("alexa" cutoff 0.90 over 5 x 30 ms).

CPU on the Dot 2, 60 s each, idle room, one slot, utime+stime of the processes (100 ticks = 1 % of a minute's core):

| Engine | hassmic | plugin | together |
|---|---|---|---|
| the plugin | 1168 ticks (19.5 %) | 231 (3.9 %) | 23.3 % |
| hassmic's own microWakeWord | 1306 (21.8 %) | | 21.8 % |
| Amazon's | 2997 (50.0 %) | | 50.0 % |

So the plugin costs 1.5 points of a core over the engine inside hassmic.  Not measured yet: a detection (nobody
spoke: the PC's sound goes to headphones), `wake_fed()` at WAKE_HEARD against the 300 ms limit, blocks lost, two
slots, music playing, 10 min runs.  musl's `getrlimit` gets EPERM (it asks `prlimit64` first, which the ARM filter
has no row for): the probe reads with `ugetrlimit`; a plugin that needs its limits needs that row.

Open, in this order:

- [x] the launcher under `main.sh` on a Dot 2 (above); [ ] a Dot 3
- [ ] `plugprobe` and `scripts/plugin-probe.sh` (docs/plugins.md 6): the filter's ARM program (235 instructions)
      against the 39 checks the prototype passed, per model, the table here
- [x] the plugin built with musl (`make` in its repository), started on an Echo (Dot 2, above)
- [ ] CPU and latency (docs/plugins.md 4.13), Dot 2, 10 min each, idle and with music: hassmic's own engine with one
      and two slots against Amazon's; the plugin's CPU time, the capture thread's time for the sends, blocks lost;
      `wake_fed()` at WAKE_HEARD minus its end as a distribution against the 300 ms limit; the same with a reply
      playing.  These decide whether the engine leaves the core
- [ ] the two repositories on GitHub (their environments and secrets: `PLUGIN_SIGNING_KEY`, `INDEX_SIGNING_KEY`),
      the plugin's first release, then its entry in the index, which lists it (no step in hassmic's release any
      more: 2026-11-20)
- [ ] sync between Echos (the acceptance voucher)
- [x] the Echo's own fetch of an official plugin from hassmic's release, and the push of a `.hmp` after a bundle
      (since 2026-11-20 from the plugin index instead, above; 2026-11-19, PC only; docs/plugins.md 13 "The Echo's own fetch" and 5.4 "As built").  `plugin_fetch.c` looks
      at the release of the version that runs, else the channel's, through `update.c`'s fetch (`update_fetch`);
      `plugin_assets.c` reads GitHub's answer (`make unit-plugin_assets`: 235,210 checks); `web.c` stages what was
      downloaded as an upload is staged (`POST /api/plugins/fetch`, the list at `/api/plugins/official`), official
      or refused, then the upload's install with the button.  By itself only for the wake engine's plugin left
      with a package for another plugin API, on the update look's pace while "Online updates" is on, installed
      only where the store asks for no button (`web_plugin_auto`; removed 2026-11-23 with versioned scopes).  Pushed: `ota-push.sh --plugin`, `ota.c`
      "HMOTA-PLUG1" (the update key's challenge over the package's digest, then the same rule).
      `tests/fake_plugins_fetch.py`: 62 checks, 11 s.  Fixed on the way: a start with the chosen wake plugin not
      installed for this API dropped the owner's choice of engine (`settings_peek_raw`).
      [ ] on an Echo: all of it (the firmware's libcurl 7.50.1 calls the progress function during a transfer, which
      is what ends a cancelled download; GitHub's real answer, of which only the releases API's documented shape
      was read: no release has a `.hmp` yet); [ ] 5.9's rest: the new release's packages fetched *before* an
      update that changes the API minor is handed to root, the migration, the old minor's package deleted a week
      after the self test; [ ] `update.c`'s own look takes 1 MB of `/releases?per_page=10`, which every `.hmp`
      asset of ten releases adds some 1.7 kB of JSON to (2 MB are taken for the plugins' look)
- [x] the event entity "Plugin" (2026-11-19; `proto_esphome.c` `KEY_PLUGIN`, `core_plugin_event`, fired by `web.c`
      for installed, updated, removed; `synced` listed, fired by the sync when there is one; `plugins` is a
      feature now, so its switch closes Home Assistant's links) and a ring pattern of its own while an install waits
      (stock's `wait`, slot `plugin`, `web_attention(2)`; the band and the face on the Shows).  PC only:
      `tests/fake_plugins_ha.py`, 37 checks.  [ ] on an Echo: that `wait` shows as on donut's file (three cyan LEDs
      going round, layer 4 beside the listening ring's) on each ring model, the Dot 5's binary set included
- [x] the manifest read as written (2026-11-19, an audit of `ps_manifest_parse`): whole numbers within 32 bits and
      nothing else for one, no escape for a control character or half a surrogate pair in any text, no key twice or
      with an escape, lists where lists are meant, a default of its row's kind and range, `optional` and the
      capabilities without parameters `true`/`false` only, one object from the first byte with no NUL; a
      capability this build has nothing behind (all but `files` and `wake`, `ps_caps_built`) refused at install;
      3.3's combinations and that held again when a plugin is to be started (`ps_scan` -> `refused`, the card's
      detail).  `make unit-plugin_store`: 111 checks.  [ ] `hassmic-plugins`' `tools/index.py` `manifest_check`
      follows: its cross-check ("what the Echo refuses is refused here") fails until it does, since it is now the
      laxer one where the Echo refuses: a default that is not of its row's kind (a switch's not true/false, a
      number's no whole number or outside min..max, a choice's none of its options, a host's no host name, any on
      a file list); a capability without parameters set to anything but `true`; `models` with an entry that is no
      name; an option or a field twice; a field's min over its max; an escape for a control character in a text
      the Echo does not read (the catalog's, an unknown key's).  4000 changed manifests (`CHANGED=4000`): 112
      refused by the Echo only, all of these kinds.  And outside that cross-check: what `ps_caps_built` refuses at
      install, the index still lists
- [x] hassmic's crash marks (2026-11-19; `state/plugins/.fall`, `.falls`, `plugin.c` `fall_*`, `plugin_resume`,
      page "Switch plugins on again"), on the PC.  [ ] on an Echo: that bionic's debuggerd still writes its
      tombstone after our handler, and that no stock library's abort at an orderly end leaves a mark
- [x] the watchdog's rest (2026-11-19): pings on the broker's own clock (`btime`, a round counts 1 s at most), the
      control socket's queue full for 5 s, CPU over a core for a minute for an ordinary plugin (`cpu_watch`,
      `HASSMIC_PLUGIN_CPU` for tests).  [ ] on an Echo: `/proc/<pid>/stat` of a plugin's user is readable for
      hassmic's (Android mounts /proc with hidepid; the log says "no CPU watchdog" once if not)
- [x] updates against what was accepted, parameter by parameter (2026-11-19; `plugin_store.c` `wider`, the check's
      `changes`), the author key's fingerprint for a sideload (`ps_fingerprint`, `plugcheck.py show`).  [ ] the
      wipe of files and storage when an update drops `wake` (3.3): such an update is asked for with the button now
- [x] a fuzz target over the broker's dispatch (2026-11-19; `make unit-plugfuzz`, libFuzzer, 60 s: 352,040 runs,
      nothing found) and `make unit-plugin_broker` (the watchdog and the marks, each both ways, 35 checks)
- [x] the fifth read's findings (2026-11-19, docs/plugins.md 13 has the table), PC only:
      *updates* by the strict rule (`wider`: the same or less without the button, anything else with it; the
      accepted section and its digest take in the settings whole, "hassmic plugin accepted 2", a digest of the
      first form still counts as accepted; `memory_mb`/`threads` as `limit` lines).  `make unit-plugin_store`: 138
      checks, among them the reviewer's 31 pairs, 42 of the rule's own (15 that are less, 27 near it that are
      not), and 3000 manifests with one value of their capabilities or settings changed at random (seed
      20261119; 9 kinds of change: a number up or down, another text, another kind of value, a member taken out,
      a key or an element more, two elements swapped, a key renamed): 1763 still manifests, 181 of them
      without the button, each a capability, an entry of a list of grants or a row taken out, or one of the four
      quantities made smaller, and none other.
      *Crash marks*: only a mark that names a plugin counts; `core_begin` ends a plugin's message where the broker
      calls the core; the wake engine's plugin named by a mark waits `RETRY_MS` and is started.
      *CPU*: `PLUGRUN_USAGE`/`PLUGRUN_USED` (launcher version 2), `cpu_watch` asks, `cpu_used` decides on the
      launcher's two numbers.  `make unit-plugin_broker`: 56 checks; `unit-plugrun`: 69.
      *Small ones*: a manifest that does not parse is listed (`ps_scan`), `api` strict, UTF-8, numbers of at most
      39 characters, 0x7f nowhere, a host default a host name, no `-0`; `main.c` `attention` per asker.
      [ ] on an Echo: that the launcher's `/proc/<pid>/stat` read works as root in `su` under each model's policy
      (`USED` with d = 1), and what a named mark's five minutes look like at the Echo.
      [ ] `hassmic-plugin-microwakeword` and `hassmic-plugins` were not touched: nothing under `sdk/` changed
- [x] the tenth read's findings (2026-11-20, of the ninth's commit 2250848, two reviewers; docs/plugins.md 13 has
      the table), PC only:
      *the push port*: a place taken over left its connection counted as holding one for the 10 s of its
      signature's read; four addresses that each sent "HMOTA-PUSH1 16777216" and nothing kept the owner out 0 of
      39.  `pconn.body` is now the place's own word (`ubody.who`, cleared by the takeover under `cl`), the
      signature's read looks at the generation; with the reviewer's script, 4 such addresses for 20 s: adb by key
      11 of 11, a signed push 10 of 11; 8 addresses: 11 of 11 and 8 of 11 (the misses: both places young, said
      "busy: other updates").  `spent` only for an end that is the sender's own doing; `body` and `pre` cleared in
      one hold.
      *the action button's waits*: a press that served nothing (contested record, quiet time) now keeps strangers
      back `QUIET_MS` from itself; the armed key's asks are not counted and an ask over the count still contests;
      `state/web_wait` keeps the hold (and the note waits' times) over a restart within a boot; Improv drops a
      phone that lingers 60 s after the network is back.  In `one_wait` (4 s, 2 s): the stranger left asking is
      held past the first one's 6 s by the owner's late press, twice over after a run-out; after a kill and
      restart with a login 0.5 s old its first ask is "busy" with 3 to 6 s to go and the press approves nobody.
      *the notes*: `W_NOTE` by the hold (`web_hold`, buttons.c `held`, SIGURG on the PC); three waits an hour an
      Echo (`note_arms`); the store installs a package whole (`pkg/<api>.new`, `pkg_settle`), `program_is` at
      every start, `state/plugins/.installed` and rule 8's second half; `PLUGIN_HELD` 32; `ps_fopen` for the
      page's own files, `.synced` unreadable closes sync; `state/web_button` rewritten at an eviction; the key's
      first 8 bytes on the note and in the list of browsers.
      Before and after: the new checks run against the build of 2250848 fail (`fake_ota_port` 2, `fake_improv` 2,
      `fake_web` 29 with what follows from them, `fake_plugins_sync` 15) and pass now.
      Tests: `tests/fake_web.py` 168 checks, `tests/fake_improv.py` 62, `tests/fake_ota_port.py` 16,
      `tests/fake_plugins_sync.py` 156; `make -j8 unit`: all passed; `tests/run.py -j 8`: 54 of 54, none flaky (the first run 51: `fake_ha_timer_sound.py`, `fake_web_sounds.py` and `fake_plugins_race.py` log in a new browser after a restart and met the wait kept over it: a short quiet time for the first two, another boot for the third).
      `scripts/otatool.py` and `sdk/` did not change: the two repositories beside this one were not touched.
      [ ] not run on an Echo: any of it.  The hold on a real keypad (buttons.c's 1 s stage calls `held` before the
      "Button" event) and the volume pair's hold on a Show (1 to 2 s, let go) are by reading only.
      [ ] not tested: `body_done`'s one hold of `cl` (microseconds), a power cut between the store's two renames
      (the unit test lays out what one leaves), a failed write of `state/web_wait` or `.installed`, the pages'
      own words (node syntax only).
      [ ] known and left, in docs/SECURITY.md: a vouched browser can spend an Echo's three note waits an hour and
      keep the bringer's browser at "later"; after a restart within a boot an unapproved browser may wait up to
      90 s; the push port under a flood from many addresses (a push slower than 256 kB/s can lose its place; two
      young places keep a third bundle out for their 2 s); `.installed` and `.listed` only rise (a factory reset
      clears them); a sideload installed with the button raises the floor a later official copy is held to.
      [ ] decided otherwise than asked: the armed key's asks are not capped but not counted at all; an over-count
      ask that contests is answered "rate"; no separate "asks were dropped" flag for `again` (a contest clears
      it); the time kept for a restart is also rewritten when a press ends a wait; the Show's face words the
      plugins' pattern for both waits ("Plugins: the settings page says how to use ..."); the Shows got a hold
      of the volume pair that serves the note's wait and nothing else.
- [x] the sixteenth read's findings (2026-11-20, of the fifteenth's commit ef23000; docs/plugins.md 13 has the
      table), PC only.  The commit judged clean against its threats; small things left.
      *The scan at the adoption* (the reviewer's `adopt_scan`: not set up, the switch worked, a scan asked,
      root silent, adopted: the link lasted 19.3 s after "provisioned" with `PROVISIONED_SECS` 3): a scan that
      is out is dropped once the Echo is taken on in `M_OOBE`, whatever else stands, and "provisioned" ends at
      its time with or without a scan out.  The test's own sequence (`PROVISIONED_SECS` 4, root's answer to the
      scan 14 s late): the link ended 4.2 s after "provisioned", no list notified; with improv.c's two lines as
      ef23000 had them 15.0 s and the list notified.
      *The order in web.c* (not reproduced): `login_ask` reads `improv_holds()` and `web_approve`
      `improv_waits()` before `login_expire` takes the mark of a phone's wait's end, not after.
      Words: what "provisioned" after an adoption still serves (device info, identify once per `IDENT_SECS`);
      the minute once the network is back holds without a press; no "the phone that just gave the network"
      (a link has no identity); `hold_write`: a LAN asker beside a Bluetooth device, two more writes per
      `QUIET_MS` at the most.
      Decided otherwise than asked: "two more per `QUIET_MS`" where "at most two" was offered (the phone's own
      moving write can fall into the same `QUIET_MS` as a login's two; by reading).
      Tests: `tests/fake_improv.py` 161 checks (155), the new six in `taken()` (a fifth Echo); 2 of them fail
      on ef23000's logic.
      `make host build/plugrun-host build/testwake` builds; `make -j8 unit`: all passed; `tests/run.py -j 8`:
      54 of 54, none flaky, 271.1 s (`improv` 193.5 s); `make DEVICE=donut STUBS=1` builds.  `sdk/` and
      `scripts/otatool.py` did not change.
      [ ] not tested: the order in `login_ask`/`web_approve` (by reading).  Not run on an Echo: any of it.
- [x] the fifteenth read's findings (2026-11-20, of the fourteenth's commit 807c103; docs/plugins.md 13 has the
      table), PC only.  Improv and the button once more.  The reviewer's sequences on 807c103 and now
      (`ONLINE_SECS` 12, `QUIET_MS` 3 s in A; the real 60 s : 30 s in E):
      *A* not set up, a central connected, the network there by other means, a scan every ~2 s: connected at
      20 s, a phone's wait from the moment Home Assistant took the Echo on (0 minutes offline as a set-up Echo),
      the owner's press for his own login refused for the browser and taken for the central, "Cafe" joined and
      saved; now the central is let go at `ONLINE_SECS` whatever it scans (not connected at 20 s, advertising
      stopped), the adoption shows no wait, the press approves the owner's login, nothing authorized, nothing
      saved.  With the central still connected at the adoption (the test's own sequence, `ONLINE_SECS` 6): its
      link is ended then.
      *A2* the same, the central leaving instead of a press: the owner's login was ended "busy"; now it is
      still "waiting".
      *C* a press good for 1 s, a switch that fails after it, scans all the while: a scan answered 1.5 s in
      (after the failure, the button's time over); now none in 25 s of 167 asked (`E_UNKNOWN` beside the
      switch, not authorized after it).
      *E* a phone's wait showing, hassmic killed and started again: `state/web_wait` did not exist and the
      stranger's first ask was armed; now the file is there while the wait shows and the ask is "busy", retry
      59 s (2 `QUIET_MS` written ahead; the time actually owed is `QUIET_MS` from the restart).
      *B*, *B2*, *D* (how often the file is written, how soon): not findings; B's rate is unchanged by reading
      (the new term is a moving time like the two before it), not run again.
      Words and small things: the 90 s of Home Assistant's own client said where "two minutes" stood; the
      "2 `QUIET_MS` too late" rewrite made to fire at the shipped times (threshold `QUIET_MS`); `show()` raises
      what web.c reads before the hook and lowers it after; `settle_until` cleared by a new switch.
      Decided otherwise than asked, or chosen among what was offered: the scan beside a switch is refused in
      `command()` instead of the worker reading the switch's result first (root can answer between that read
      and the command; no order closes it); the phone's hold over a restart is `QUIET_MS` from now with
      `QUIET_MS` to spare, renewed per `QUIET_MS` (one small write per half minute while a phone is connected
      to an Echo without its network), not `LOGIN_MS + QUIET_MS` once; the wait is not kept showing over the
      real client's 90 s gap (words only); `offline_since` begins anew at the adoption.
      Tests: `tests/fake_improv.py` 155 checks (127), the new ones at the end of `more()` and in
      `taken()` (a third and a fourth Echo, not set up); against 807c103's build 11 of the new ones fail.
      `make host build/plugrun-host build/testwake` builds; `make -j8 unit`: all passed; `tests/run.py -j 8`:
      54 of 54, none flaky, 273.1 s (`improv` 187.1 s; a first run had it flaky: the new scan loop waited 3 s on
      a link that was already ended and measured 10.0 s for the 6, the test's fault, written as a write command
      since); `tests/ota_push_test.sh`, `tests/otatool_test.sh`: all good; `make DEVICE=donut STUBS=1` builds.
      `sdk/` and `scripts/otatool.py` did not change.
      [ ] **for `main`**: as the fourteenth's note below.  main's improv.c is the older one (no `on_ms`, no
      `core_oobe() ? mode : M_LOST`): there a mode is kept for as long as a link is up and `authorized()` goes
      by the state, so, by reading only (not run on a main build): a central that connected while the Echo was
      not set up and stays connected is still "authorized" after Home Assistant took the Echo on and may
      switch its network with no button.  The older form of this finding, closed on this branch since the
      twelfth read's `may()` (`M_OOBE` and `core_oobe()`); it reaches main with the branch.
      [ ] not run on an Echo: any of it.  How soon Home Assistant adopts after "provisioned" on a real network
      (the phone has `PROVISIONED_SECS` either way); the real client's 90 s gap as the owner sees it.
      [ ] not tested: `settle_until` cleared (not visible from outside), `show()`'s order (by reading).
- [x] the fourteenth read's findings (2026-11-20, of the thirteenth's commit 860a3d0; docs/plugins.md 13 has the
      table), PC only.  Improv and the button again, half of it against the thirteenth's own fixes.  The
      reviewer's five sequences on 860a3d0 and now:
      *a* a central connecting and leaving, 118 times in 20 s (`QUIET_MS` its real 30 s): `state/web_wait`
      replaced 118 times; now once (`web_quiet` only marks, `phone_over` applies, `hold_save` writes a time
      anyone can keep moving with `QUIET_MS` to spare).  A stranger's login after them: "busy", as before.
      *b* the owner's phone connected `WAIT_SECS` (5 set) before the press: ended by the Echo, the press the
      assistant's, and the same address turned away 4 times in 4 s; now ended only after 5 s without anything
      from it (the sequence's phone is silent: still at 5.0 s, the press the assistant's), and the same phone
      is kept at its first connect, 1.1 s later.  With the real times: 120 s of silence, and the real client
      leaves by itself after 90.
      *c* a central that leaves a second early and returns, or takes a new address each time: held the link
      20.0 of 20.0 s; **now the same, 20.0 of 20.0 s, and it is said so**: nothing bounds a central that means
      to stay (improv.c's header, SECURITY.md, GUIDE.md, CHANGELOG.md; the shun, which only hit the honest
      client, is gone).  The owner's rule: press only when your own app has asked for the button; if the app
      cannot find or connect to the Echo while the ring shows the wait, do not press.
      *d* a login armed, a phone's wait come and gone, the press 0.5 s later: approved the browser; now the
      login ends with the phone's wait ("busy", retry 30 s), the press approves nobody.
      *f* the network back 0.7 s of every 2 s for 30 s (`ONLINE_SECS` 3): still connected; **as written, still
      connected**: the sequence begins its 2 s cycle about 0.1 s after the connection, the worker looks once a
      second from the connection on, and the network is there from 0.1 to 0.8 s of each even second: no look
      ever finds it, with any counting.  The same sequence begun half a second later (let go after 6 s, 2.1 s of network in three pieces), and the test's
      0.8 s of every 1.95 s (let go after 7.8 s; 860a3d0's counting: not within 24 s) show the fix: a look
      that finds the network counts.  A network that is back only between two looks is not seen; the worker
      would have to look more often than once a second for that, not done.
      Item 5 (older, by reading): real.  A failed switch's carrier (wifi.sh is on the new network for up to 30 s
      before "no address"; dhcpcd -K keeps the old address on the interface) reset `offline_since`; the phone
      left and the Echo went to `M_OFF` for `OFFLINE_LOST`.  Reproduced with the test's stand-in carrier, fixed
      (`join_id`, `SETTLE_SECS`).
      Decided otherwise than asked, or left: the hold after a phone's wait is persisted with slack, not dropped
      (plugins.md says what a restart would open); approved browsers' waits are not ended with the phone's
      wait (web.c's section argues it); `WAIT_SECS` stays 120, now from the last thing the link sent.
      Tests: `tests/fake_improv.py` 127 checks (110), the new ones on a second Echo (`more()`); against
      860a3d0's build 13 of the 18 run there fail (the 19th, the time kept in the file, came after), with only
      items 4 and 5 taken out of this tree their 3.
      `make host build/plugrun-host build/testwake` builds; `make -j8 unit`: all passed; `tests/run.py -j 8`:
      54 of 54, none flaky (`improv` once more alone after its last check was added: passed, 142.9 s);
      `tests/ota_push_test.sh`, `tests/otatool_test.sh`: all good; `make DEVICE=donut STUBS=1` builds.  `sdk/`
      and `scripts/otatool.py` did not change.
      [ ] **for `main`**: as the thirteenth's note below, plus `ble.h`/`ble.c`'s `heard` hook and web.c's
      `phone_over`/`hold_save` (main's web.c has neither quiet time nor `state/web_wait`).
      [ ] not run on an Echo: any of it.  Home Assistant's flow against a real Echo (its 90 s idle disconnect
      against `WAIT_SECS` 120; the Home Assistant app's own Improv client, whose idle behaviour was not read),
      a failed switch's carrier on a device (how long the look after wifi.sh's "failed" still finds it:
      `SETTLE_SECS` 5 is a guess from the script's order, not a measurement).
      [ ] not tested: a restart within the quiet time after a phone's wait; `lk` no longer taken under `mu`
      (by reading).
- [x] the thirteenth read's findings (2026-11-20, of the twelfth's commit 5b05d5b; docs/plugins.md 13 has the
      table), PC only.  All Improv and the button it shares with the page: the press being captured, the hole
      "a switch without a press" stayed closed.  The reviewer's six sequences on 5b05d5b and now:
      *s1* a press with no phone connected: was taken (never reached the assistant), advertised "authorized", a
      central connecting after it joined and saved its own open network; now the assistant's (`button: action`),
      nothing authorized, that central's switch refused.
      *s2* an unauthorized central on an Echo with no network: was kept without end, advertising off, logins
      "busy", through a network back 5 x 2 s, 6 of 6 identifies done, and the owner's press authorized it (its
      network taken); now ended after `WAIT_SECS` (120; with 6 set: at 6 s, advertising on again), with the
      reviewer's five times (120 s not reached in the run) let go by the network's 5 x 2 s counted together, a
      login taken after; identifies once per `IDENT_SECS`.  The owner's press with that central still on the
      link would still be its: **not closed**, the ring does not tell whose phone waits (SECURITY.md, GUIDE.md
      and improv.c's header say so; `WAIT_SECS` and the address held back `SHUN_SECS` 60 narrow it).
      *s3* "provisioned", the network gone again, the link kept: was "provisioned" for good, the press went to
      the assistant, every switch refused; now the link is ended `PROVISIONED_SECS` after the switch, a phone
      that connects again is asked for the button and the press works.
      *s4* adopted mid-switch: as before (set-up rules from then, let go, nothing saved).
      *s5* not set up, on a network by other means, a central from the offline time: was served for as long as
      it stayed (joined its own network after 12 s); now let go after `ONLINE_SECS` on the network.
      *s6* a stranger's login 0.5 s after the press for the phone: was armed, the second press approved it; now
      "busy" (`improv_holds`), the second press approves nobody.
      Beside the list: `ble.c` left the advertising off after a link the Echo itself ended while it still wanted
      to advertise (the loop had its look at `adv_upkeep` before the Disconnect's answer and then waited without
      a time): `srv_gone` pokes it.  New with this fix's `WAIT_SECS` path; `M_OFF` drops wanted none.
      Also: `mu` held for no state-file write (`command` -> `ask` -> `asked`), `improv_waits`/`improv_holds`
      lock-free; the worker's wait on the monotonic clock; `plugin_ask`'s NULL into `strcmp` guarded.
      Before and after: `tests/fake_improv.py`'s checks against 5b05d5b's build (its sources built beside this
      tree, this tree's test): 17 of 110 fail; now 110 pass.  Measured there (times set: on a network 3 s, not
      authorized 18 s): let go 3.0 to 4.0 s after the network's return, 11.0 s with the network back 1.9 s at a
      time (5b05d5b: not within 16 s), 17.6 s without a press and no network.
      Tests: `tests/fake_improv.py` 110 checks (83); `make host build/plugrun-host build/testwake` builds;
      `make -j8 unit`: all passed; `tests/run.py -j 8`: 54 of 54, none flaky (twice); `tests/ota_push_test.sh`,
      `tests/otatool_test.sh`: all good; `make DEVICE=donut STUBS=1` builds.  `sdk/` and `scripts/otatool.py`
      did not change.
      [ ] **for `main`**: none of the Improv fixes is on it (the twelfth's neither).  A port touches
      `src/hassmic/improv.c` (whole), `improv.h`, `ble.c` (`srv_gone`'s poke, the central's address to
      `connection`, the comments), `ble.h`, `main.c` (the hook, `on_action`'s comment), `tests/fake_improv.py`,
      CHANGELOG.md, docs/GUIDE.md, docs/SECURITY.md, CLAUDE.md.  What it leans on from this branch: web.c's rule
      for the button (`strangers_from`, `QUIET_MS`, `hold_save`: `web_quiet`; `login_ask`'s `improv_holds`,
      `web_approve`'s `improv_waits`), main.c's `attention(ATT_IMPROV, ...)` (main shares one hook between the
      page and the phone), `tests/webclient.py`'s `ask()` and `HASSMIC_LOGIN_MS=<wait>:<quiet>`.  main's web.c
      has no quiet time and no gate on Improv at all: there the two gates are new lines in its `login_ask` and
      `web_approve`, `web_quiet` has nothing to move, and the test's login checks need this branch's page.
      [ ] not run on an Echo: any of it.  A real phone's app against `WAIT_SECS` (does Home Assistant's flow
      survive the link's end at two minutes and say so?) and against "provisioned" ending the link at a minute.
      [ ] not tested: the wall clock set back under the worker (by reading: `cv` is on `CLOCK_MONOTONIC`), the
      quiet time after a wait that ended without a press (0.3 s in the tests), `plugin_ask`'s NULL (not
      reachable while the slot is held in `CHECKING`).
- [x] the twelfth read's findings (2026-11-20, of the eleventh's commit bbfe206; docs/plugins.md 13 has the
      table), PC only:
      *Improv, a hole that `main` has too* (improv.c as of ae3a42d: `M_OFF` sets the state to authorized,
      `authorized()` reads the state; ble.c is the same file): set up, network gone 10 min, a phone connected
      with no press, network back, the phone ends its link and connects again on the advertising its end
      switched on: served in `M_OFF` as authorized.  The reviewer's script on bbfe206: the Echo joined and saved
      the phone's open network 5 of 5.  Now `may()` (not set up, or a press within `AUTH_SECS` in `M_LOST`,
      spent by one switch), links in `M_OFF` dropped, the data cleared before the drop, `M_LOST` over
      `ONLINE_SECS` after the network's return whatever the links do.  `fake_improv.py`'s new checks against
      bbfe206's improv.c: 13 fail; now: the phone that ends its link is out 0.5 s after it, the one that waits
      is let go once at 2.5 to 3.2 s (3 s set) and does not come back.
      *the broker*: capabilities and limits from the same hold as the digest (`struct run`).
      *the page*: an arming ask waits for the writer of its wait (`hold_flush(1)`); `load_button` rewrites
      `web_button` when a line names no client.
      *the store*: an owed floor stays in memory and any write that works settles all (`floors_owed` 0/1).
      *the push port*: `body_done`'s unreachable test of `ended` removed.
      Before and after: the new checks against bbfe206's sources fail (`fake_improv` 13, `fake_web` `files` 2,
      `unit-plugin_store` 2, `unit-plugin_broker` 1) and pass now.  main's improv.c in this tree (with a
      stand-in `improv_waits`): the link in `M_OFF` is served and the phone that ends its link stays.
      Tests: `tests/fake_improv.py` 83 checks, `tests/fake_web.py` 175; `make -j8 unit`: all passed;
      `tests/run.py -j 8`: 54 of 54, none flaky; `tests/ota_push_test.sh`, `tests/otatool_test.sh`: all good;
      `make DEVICE=donut STUBS=1` builds.  `sdk/` and `scripts/otatool.py` did not change.
      [ ] **for `main`**: the Improv fix is not on it; it does not depend on this branch's plugins (improv.c,
      two comments in ble.c/ble.h, fake_improv.py; `improv_waits` and `ONLINE_SECS` came with this branch).
      [ ] not run on an Echo: any of it; a real controller's timing between a link's end and the next
      advertising event is not measured (the PC's connects on the enable command itself).
      [ ] not tested: both of a reconnect's events ahead of the worker (by reading: `back_since`), two threads
      in `hold_flush` within one write.
- [x] the eleventh read's findings (2026-11-20, of the tenth's commit ce0e449; docs/plugins.md 13 has the table),
      PC only:
      *Improv*: an unauthorized phone's scans kept its link and the logins' "busy" for good (reproduced: 20 s
      online, a scan every 2 s, `ONLINE_SECS` 3: never dropped).  A scan on a set-up Echo needs the button; the
      linger counts from the network's return and only a switch or a scan within `AUTH_SECS` moves it.  The
      reviewer's script now: dropped once in those 20 s, the login "waiting"; no advertising after the drop.
      *the store*: `.installed` says `+` past 64 ids; the floor is raised after the package is in place, from
      the folder at every scan and by Remove, owed when a write fails; a first install's leftover folder goes.
      *the push port*: a whole bundle keeps its place through its signature's check (`body_whole`); a
      connection the listener ended takes none and spends no address.
      *the broker*: `program_open`, the digest and the program under one hold, once more after a rescan.
      *the hold*: `web_hold(down_ms)`, only a hold begun after the arming; the pair 1 to 2 s by the clock.
      *the page's lock*: `state/web_wait` written outside `lk` (`hold_flush`, one writer, the latest wins).
      The reviewer's `web_wait_fuzz.py` (LOGIN 2 s, QUIET 1 s): 1336 asks in 30 s, 14 writes (nearest two 1.09 s
      apart); one key alone, 47617 asks in 10 s: 5 writes, one per login armed.
      *words*: a vain press clears `again`; no boot id: `-` and the clock.
      Tests: `make -j8 unit` all passed; `tests/run.py -j 8`: 54 of 54 (a first run 54 with `esphome-timers`
      and `improv` flaky under load, the latter this read's own new check, whose loop measured its own sleeps:
      rewritten; the second run none flaky); `tests/ota_push_test.sh`, `tests/otatool_test.sh`: all good;
      `make DEVICE=donut STUBS=1` builds.  `sdk/` and `scripts/otatool.py` did not change.
      [ ] not run on an Echo: any of it.  The pair's bound and the down time on a real keypad are by reading and
      `make unit-buttons` (a FIFO).
      [ ] not tested: the listener-ended connection's race, the revoke's failed write (`button_stale`), two
      writers arriving out of order at `hold_flush`.
      [ ] known and left: pairing itself still needs the keys' repeats (a pair held past 2 s without them does
      nothing); `save_clients`/`save_button` are still written under `lk` (a login approved, a revoke: one
      each); a revoke whose `web_clients` write fails is back after a restart (logged only).
      [ ] decided otherwise than asked: the floor's failed write does not fail the install (owed instead); past
      64 ids every plugin's sync asks for the button, not only the unknown ones'.
- [x] the ninth read's findings (2026-11-20, of the eighth's commit c14c780 and the sync's announcement b11c0be;
      docs/plugins.md 13 has the tables), PC only:
      *the time after a wait* (`web.c` "what waits for the action button", invariants I1 and I2): the eighth read's
      rule held for signed waits only, and the reviewer's three sequences each ended with a stranger's browser
      approved by the owner's press (contested then asking alone after 10 s; a login run out; a login approved and
      a second press).  Now `wait_over` for every kind: no other unapproved key before `QUIET_MS` (30 s) after the
      press, or after arming + `LOGIN_MS` (60 s) where no press ended the wait; the key whose own login ran out
      asks again at once; a contested login holds until 30 s after the later of the first one's minute and the
      last competing ask (90 s at least; `CONTEST_MS` gone); the login page keeps asking while "contested", "busy",
      "rate"; a page told "busy: a login" asks again when the button no longer holds one; Improv's wait takes the
      press from a login armed before it; adb "off" withdraws only one's own wait; `login_with_button` in the
      tests retries on "busy" only.  In `one_wait` (wait 4 s, quiet 2 s): the second browser left asking is told
      "contested" for the whole 6 s and three presses in that time approve nobody; after a run-out and after an
      approval it is "busy" for 2 s.
      *The push port*: the listener ends the oldest connection that holds no bundle's place (a 2.5 MB signed
      bundle at 320 kB/s went through in 8 s under 56 idle connections from two addresses; on c14c780 it was cut
      after 1 s), tells it "FAILED busy"; a bundle's place is kept for its first 2 s, once per address in 10 s.
      *The notes of copied plugins*: a dismissal names the "done" notes by number, drawn at random (a pending
      one was covered by "up to the newest"); the wait for the button once for a fresh note, then once an hour an
      Echo; `state/web_button` (keys the button let in; unknown = vouched); a dismissed note stays "gone" on file
      until Home Assistant took its event; an install failing after its files were written keeps its note;
      old-format notes are the button's; dropped lines and a full `plugin_said` are logged.
      Tests: `tests/fake_web.py` 149 checks (`one_wait` rewritten), `tests/fake_improv.py` 56,
      `tests/fake_ota_port.py` 14, `tests/fake_plugins_sync.py` 135; `tests/run.py` 54 of 54 (screen-9 flaky under load, passed alone).
      `scripts/otatool.py` and `sdk/` did not change: the two repositories beside this one were not touched.
      [ ] not run on an Echo: any of it.  The 30 s is argued from the wait's minute, not measured on people; two
      browsers logged in one after the other now wait half a minute between (the page does it by itself).
      [ ] not tested: the pages' own asking again (`web/app.js` login loop, `waitNoLogin`: node syntax only), the
      log line of a full `plugin_said`, a failed write of `state/web_button`.
      [ ] known and left: a login nobody asked for shows the same ring and a press lets it in; a stranger delays
      logins for as long as he asks, and with three addresses at the count's limit keeps every new login out; a
      late press for a login that ended serves an approved browser's wait armed in that moment; the push port
      under a flood from many addresses; `.listed` only rises (a factory reset clears it).  All in
      docs/SECURITY.md.
      [ ] noticed, not changed: the push port logs a line for every connection it ends or that sends no request
      (`reply`'s "update: FAILED ..."): connections opened three a second write three lines a second to boot.log.
- [x] the eighth read's findings (2026-11-20, of the install slot's commit; docs/plugins.md 13 has the table), PC only:
      *the action button's wait* (`web.c` "what waits for the action button"; older than plugins, in released
      builds): one armed wait, ended only by the press, its time or its owner's signed word; an approved browser's
      (adb, a plugin) ahead of logins not approved, which are not armed during it nor `QUIET_MS` (30 s) after;
      two unapproved browsers at once: contested, not armed, `CONTEST_MS` (10 s) without a competing ask; unsigned
      asks 40 per address and 120 in all per 10 s (`ask_rate`); no stranger's login while Improv's wait shows.
      Before: three unsigned requests and the owner's press approved a stranger's browser (the reviewer's run, and
      `tests/fake_plugins_race.py`'s sequence against 0fc16f7); now the press installs the plugin, nobody is approved.
      *The push port* (`ota.c`): the body's floor per step (64 kB in every 10 s, the whole in 10 s + size at
      32 kB/s; the burst of 16 MB less a byte now ends 10 s after it fell silent, 8.7 min before), two unsigned
      bundles (one an address, the slowest under 256 kB/s gives way: a signed push got in 0.5 s after two such
      senders held both places), connections before the key 2 an address and 4 in all, "FAILED busy" said and
      printed by both otatools.
      *The install's decision* is the store's (`ps_stage_install`'s `press`, the check again under `ps_lock`);
      staging writes carry the claim's generation (`stage_gen`); `/install` looks at the file in CHECKING.
      *Core marks*: the bracket at start around the plugin's own data only; for a plugin that is not the wake
      engine's the fifth mark in ten minutes switches it off (30 s after the third, 5 min after the fourth).
      *libcurl*: a failed load tried again after 60 s.  *Small*: `/api/vouch/login` stops at its nonce.
      Tests: `tests/fake_web.py` 140 checks (`one_wait`, `ask_rate` new), `tests/fake_plugins_race.py` 66 (48),
      `tests/fake_ota_port.py` 11 (new, `ota-port` in `tests/run.py`), `tests/fake_improv.py` 52,
      `tests/fake_plugins_sync.py` 81; `make unit-plugin_store`, `unit-plugin_broker`; `make unit-plugfuzz` 295,529
      runs in 61 s.  `scripts/otatool.py` changed: both repositories beside this one synced (`make test`, `make
      check` there pass).
      [ ] not run on an Echo: any of it.  The 30 s and 10 s are argued from the wait's minute, not measured on
      people; the port's 256 kB/s against a real push over a weak link (a 4 MB bundle at the edge of Wi-Fi comes
      slower and can lose its place to a newcomer while someone else pushes junk).
      [ ] `fwcurl.c`'s retry has no test (no failing `dlopen` on the PC without a hook in the loader); the write
      bound to its generation is tested in the store, not as the HTTP race it closes.
      [ ] a stranger can still make the ring show a login nobody asked for, and a press for it approves him: the
      button cannot tell (docs/SECURITY.md says not to press for a ring one did not ask for).
- [x] the seventh read's findings (2026-11-19, of the Echo's own fetch; docs/plugins.md 13 has the table), PC only:
      *the install slot* (`web.c`): one owner and a generation per claim, every change under `lk` from the claim
      and state it names (`pl_claim`, `pl_move`, `pl_close`), `pl_rules` for who takes what from whom (upload 30 s
      idle, a checked package 2 min, hassmic's own fetch gives way at once), the press armed for browser,
      generation and listed digest (`pl_press`, `plugin_accepted`).  Before: the press could install another
      browser's package (6 of 6 on the PC with the reviewer's script; 0 with it now).
      *GitHub's pace* is the Echo's (`plugin_fetch.c`: `PF_AUTO` an hour whatever came of the look, `PF_ASKED`
      30 s; `POST /api/plugins/official` "look" | "again"); a cancelled look keeps the list; a fetch has 5 min as a
      whole (`FETCH_MS`: 4 MB at 32 kB/s = 128 s, a look <= 45 s).
      *The push port* (`ota.c`): the line 5 s, a challenge's answer 10 s, a body 10 s + 32 kB/s, a thread per
      connection (4), a package allocated after the challenge, one unsigned bundle at a time.
      *libcurl* loaded once for update.c, https.c, davs.c (`fwcurl.c`).  *Small*: `ps_scan` asks the folder's API of
      the manifest; an update's own program not counted twice; `ps_cut`; `plugin_core_enter`/`_leave` for main()'s
      loading of the engine plugin's words; the dialog shows "Source and issues" as text; `plugcheck.py`'s id rule
      is the Echo's.
      `tests/fake_plugins_race.py`: 48 checks, 60 s; `tests/fake_plugins.py`: a second browser under an open
      dialog is refused.
      [ ] not run on an Echo: the fetch's five minutes against a real weak link, the port's 32 kB/s floor against
      a push over one (a 4 MB bundle needs 2 min 8 s there; slower than that is refused now).
      [ ] `plugin_core_enter` has no test that makes main() fall there (the handler's read is covered only by
      the broker's side, `unit-plugin_broker`).
- [x] the sixth read's findings (2026-11-19, docs/plugins.md 13 has the table), PC only:
      *what the owner reads of the plugin* is accepted with it: `description` and `source` in the accepted section
      ("hassmic plugin accepted 3"; forms 2 and 1 still count as accepted, `accepted_is`) and in `wider`, with the
      new text and the new address in the dialog; `version_name` and `license` outside it, shown as a label and a
      licence name only.
      *Packages for another plugin API* (removed 2026-11-23 with versioned scopes: one package a plugin): additions only, beside an installed, accepted package for this build's
      (never a first install; two at most; from "Install from file" too, with a dialog of its own); what was
      accepted is per package (`accepted`: `digest` + `api`, `beside <api> <digest>`; `struct acc`); "never back"
      over all of a plugin's packages; the card names each kept package and deletes it (`ps_package_drop`,
      `POST /api/plugins/<id>/drop`); a plugin here for other APIs only is a card that cannot run (`here` 0).
      *Stored settings* carry their row's type (`config`: `<row>:<type>=<value>`), are read only by a row of that
      type that takes them, and go at an install when no row answers to them (`config_tidy`).
      *Crash marks, second kind* (`core <id>`, `state/plugins/.cores`): hassmic's fault in what the core does with
      a plugin's report; the third within 10 min holds that plugin's start 5 min, each time anew
      (`HASSMIC_PLUGIN_CORE` for tests).  The wake engine's plugin always has one of the `RUN_MAX` places.
      *Robustness*: no file of `state/` is waited for (FIFOs), no reason is cut inside a character.
      *Lists*: no generic "an entry less is less" for a capability's list; a capability that names a settings row
      the manifest lacks is refused.
      `make unit-plugin_store`: 195 checks (54 pairs of the rule's own; 3000 + 400 changed manifests: 1777 and 310
      still manifests, 182 and 147 without the button); `unit-plugin_broker`: 74; `unit-plugin_assets`: 235,164;
      `tests/fake_plugins_ha.py`: 58 (37 before); `tests/fake_plugins_fetch.py`: 63.
      [ ] stricter here than in the two other repositories now, which follow separately: an id that ends in `-`
      or has `--` (`sdk/plugcheck.py` `ID`, the index's id rule), a capability that names a settings row the
      manifest lacks (`hassmic-plugins` `manifest_check`).  Nothing under `sdk/` changed.
      [ ] not built: what a hassmic that speaks a kept package's API does with a `beside` line on an Echo (the PC
      test renames the folder to stand in for that hassmic); the main thread's work on a plugin's words at start
      is not marked (a fault there names nobody)
- [ ] the cut (5.9)
- [x] 2026-12-08: `net.listen`, `net.announce` (issue #206: what an AirPlay receiver as a plugin needs; docs/plugins.md
      4.6 "As built").  TCP ports of its own (28940-28999, kept), the broker listens and accepts, the source looked at
      (private or link-local, not the Echo's own), the connection handed over; `lockdown.sh` admits TCP to that range
      from private sources only (`IN_TCP` into `hassmic_in`); mDNS by avahi's service files beside hassmic's own,
      swept at start.  Measured on the PC: Linux 7.3 refuses a classic socket filter on a TCP socket to a process
      without `CAP_NET_ADMIN` over its network namespace (`EPERM`; UDP takes it; `unshare -rn` as root takes it, the
      user namespace that run.py enters after it does not): the listener goes on without the filter there, the firewall
      and the broker's look hold.  `tests/fake_plugins_listen.py` all passed; the unit tests' new checks pass.
      [ ] not tried on an Echo: avahi taking a plugin's service file and announcing it (hassmic's own and the Zigbee
      coordinator's are taken so), a phone finding it, the TCP socket filter on the Echos' kernels (3.18 to 5.4).
      The AirPlay plugin itself is not this tree's (docs/plugins.md 5.2).
- [x] 2026-12-08: `net.ptp` (issue #206: AirPlay 2's clock on PTP's own ports; docs/plugins.md 4.6 "As built",
      net.ptp).  hassmic binds UDP 319 and 320 (no `SO_REUSEADDR`, `private_only`) and hands the socket over; sends by
      `PTP_SEND` to a device on the network at 319 or 320, twenty a second.  `lockdown.sh`: UDP 319:320 jumped to `hassmic_in`, then ACCEPT (`IN_PTP`,
      `PTP_OK`).  The SDK's client did not take `PTP_OPENED` as an answer at first (`make unit-hmplugin` found it).
      `tests/fake_plugins_listen.py` all passed (the namespace's `ip_unprivileged_port_start` lowered to 319); the
      unit tests' new checks pass.
      [x] 2026-12-08, the Echo Dot 4 (brownie, 4.9.77), the first way: hassmic started by `runas -r 3990 -C
      NET_BIND_SERVICE` had CapAmb 0 (/proc/<pid>/status); `runas` without `-r`, 0x400.  A real group other than the
      effective one makes the exec a set-id one, and the kernel clears the ambient set there: no capability for
      hassmic on any Echo that way.  Built instead: root's launcher binds (`PLUGRUN_PTP`, launcher version 4: a UDP
      socket in `u:r:hassmic:s0` by `/proc/self/attr/sockcreate`, handed over), hassmic tries its own bind first (the
      PC's tests, a hassmic run as root); `runas -C` taken out of main.sh and run.sh again.  `make unit-plugrun`
      (both ports, in an `unshare -rn` namespace that lets the user bind them, `EADDRINUSE` while held, bound again
      after; the number echoed; the errno without one), `unit-plugin_broker` (an older launcher: `FAILED` and said; the
      ask never waited for, a second one of that port `BUSY`, the launcher's socket handed over and filtered, an
      answer of another number or after the 2 s dropped; `BUSY`; `FAILED` at 2 s; the plugin gone first: closed), `tests/fake_plugins_listen.py` with
      `HASSMIC_PTP_SELF=0` (plugrun-host binds).  The Dot 2 and the Echo 2 need no ambient capability now either.
      [ ] not tried on an Echo: root's bind in hassmic's context, an iPhone's PTP reaching the plugin.
      [ ] not built: PTP over IPv6.


## Laser port — 2026-11-26

See `devices/laser/README.md`.  Started in a worktree of its own (branch `laser-port`, from 120b3f3).

What one unit showed (stock 8349, rooted by gamer-firebreak's laser route): laser's software is cannoli's
build.  `libmixerAPI.so` and `libpryon.so` are byte-identical to cannoli's (`devices/laser/probe.md5`);
the Alexa client is `puffin`, with aipc davs dbus inet ace_kvstore ace_group drmrpc system audio
keystore cache shell ace_maplite, so `DAEMON_GROUPS` is cannoli's; `/dev/stpbt`, `btmanagerd`, the wake
word manifest and the earcons sit at cannoli's paths; every service cannoli's device.conf names exists,
and `PUFFIN_START=1 && audio_mixer.init=true` starts the Alexa client here too; the Wi-Fi driver is
`wlan_mt76x3_sdio` and answers gen4m's `iwpriv wlan0 driver get_power_mode`.  Different: text LED
animations (144 in `/system/etc/led-resources`, 30 volume steps), the SoC zone `mtktscpu`, a TSL2572
light sensor (IIO `iio:device1` of 2-0039, `calibrated_lux`), a TI TAS5805M amplifier with a digital
volume per channel ("Master TAS5805m Playback Volume A" and "B", 110 as vendor mixer_paths.xml sets
them), and no Wi-Fi motion.

- [x] **Builds.**  `make DEVICE=laser all` at the first try; with `STUBS=1` every binary byte-identical
      (`devices/laser/stubs`, tools/mkstubs.sh).  `scripts/probe.sh` on the Echo: identical.
- [x] **Trial run on the unit (2026-11-26).**  The live policy patched on the Echo with
      devices/laser/sepolicy.rules, sepolicy-hassmic.rules and the mirror rules (magiskpolicy, the
      installer's chain; no type missing), then `scripts/deploy.sh` and `run.sh`: hassmic as puffin in
      u:r:hassmic:s0, "Echo 4 26e3f5"; the stock wake word engine loaded ("alexa "Alexa" (en), active");
      `pryon_test` ran the stock model on testdata/alexa_espeak.raw; micAsr and micRaw 5 s each at
      16 kHz, a room floor of -59 and -61 dBFS; `capture-test.sh -p` played that sample and the
      microphones heard it; the daemon's own capture dump (SIGTTIN) held 6.0 s in 6 s; the Bluetooth
      controller came up with the idme's address.  Two things seen there: the mixer's MixerGetRate,
      MixerGetNumCh and MixerGetSampleSizeBits answered -1 (at a boot's start they answer 16000, 1,
      16: the first boot from the install says so), and a Sendspin server on the LAN was connected,
      unpaired.
- [x] **The install (2026-11-26).**  laser-os-builder `--port` baked `build/laser/hassmic.bundle` into
      the image; gamer-firebreak's route ran end to end on the unit: its check (the window, the loader's
      identity, the rescue rehearsal: the loader's `reboot` hung, the watchdog reset the Echo, the
      next window was caught), then `boot_b`, `uboot_b`, `system_b` as ten pieces and `misc`, and its
      checks of the booted Echo.  The route had a bug on its first run that day: `fastboot devices`
      lists the loader in RAM as "SERIAL  Android Fastboot", and it looked for "fastboot"; fixed.
      First boot: the overlay mounted, the lockdown applied, the ring's set installed (4221 files in
      228 s through the overlay, boot+37 to boot+265: `sysinstall.sh leds` runs a chmod and a chcon a
      file; the stock boot swirl ran until then), Alexa off at boot+270, hassmic up at boot+272 with
      "improv: not set up and no network: advertising, open to any phone".
- [x] **Setup from a phone (2026-11-27).**  Improv over BLE on the installed unit: the phone found it, sent the
      Wi-Fi, the Echo joined; it worked as on the other Dots (the owner).
- [x] **Without the unit (2026-11-27).**  `tools/sepolicy-check.sh laser` passes: laser's sepolicy.rules now
      repeats laser-os-builder's root rules word for word (cannoli's repeats cannoli-os-builder's), so the check,
      which starts from the stock policy, sees what the Echo runs (before: "no init -> su").  The build identity
      of the models whose bundle is baked into an image (`tools/source-id.py <codename>`, was
      devices/cannoli/version.py; Makefile `SOURCE_ID`): laser's too, so two builds of one dirty tree differ in
      VERSION as factory promotion needs.  Calls from the firmware, not run: `call_mic` 1 (stock's calls record
      micHfp, libpjmedia-audiodev.so byte for byte cannoli's, AFE.cfg's "Voice" path), `sco` cannoli's PCM path
      (DL6/UL5, O00..O03; laser's own mixer_paths.xml sets those switches for bt-sco, the same MT7663 and
      btmtksdio), `sco_msbc_chip` 1 (cannoli's chip); docs/re-hfp.md.  Found: the ring has 24 LEDs (24 lp5036
      LED nodes in init.ledcontroller.rc, 24 pixels a frame in stock's animations), which ring.c, the designs and
      the page take from the set; and no frame file (two LP5036 at 0-0030/0-0031, a `ledmod_N` class device a LED
      with color/red/green/blue/brightness), so the ring live needs a writer of its own in ringlive.c.  The
      kernel (the FIT's `kernel-1`, a zImage of 6.5 MB, its decompressor's strings gzip's) has no gzip, xz, lz4,
      lzo or lzma header in its payload: its AFE routes and DAPM table are not read yet.
- [x] **Home Assistant, the voice pipeline, the buttons, Amazon's downloads (2026-11-27, the owner, on the
      installed unit).**  Adopted by Home Assistant; requests through the voice pipeline answered; every button
      works; "Download from Amazon": the login and every model downloaded.
- [x] **Push updates (2026-11-27).**  `scripts/ota-push.sh` to the installed unit twice: taken, run, self test
      passed, promoted to the factory copy (`sysinstall factory`: 73 files, the copy before kept to roll back to).
      The first push ran the trial build `scripts/deploy.sh` had left in /data/local/hassmic (main.sh: a binary
      there wins), whose self test main.sh rightly did not take for the update's; moved aside, the update ran.
- [x] **Volume curve (2026-11-28).**  `board_vol_laser` (volcurve.c), measured on the unit, `make unit-volcurve`
      passes.  How, and why laser needed its own method, in the "Volume curve" note above.
- [ ] The rollback, as on cannoli.  The ring set's install on a first boot was 228 s of 4.5 minutes (2026-11-26:
      `sysinstall.sh leds` ran a chmod and a chcon a file, ~8400 processes through the overlay); in batches by toybox's
      xargs since 2026-11-27, timed on the layer's first boot: 6.4 s, boot+33.3 to boot+39.7 (2026-12-17, below).
- [x] **The beam on 24 LEDs (2026-11-27).**  The front end runs on the DSP; libasp passes its beam index on unchanged
      (`lasp_onEvent`, `beam_index` over LIPC), and so does ledcontroller: LipcMonitor (0x1cd38) drops negatives and
      calls 0x19260, which runs the store's beam task, `LaserAnimationStore::getBeamIndexTask` in libled_resources.so
      (`onBeamIndex(v)` on `active-start` and `active-end`: v into each frame's +0x1c), then the setter (0x19350);
      `LedDevice` (0x1eb40) writes LED i from pixel (i + n - turn) mod n with n the frame's 24.  The Echo reported
      `BeamDirection` 18 at a start: the index is in LEDs of the 24, as on the Dots' 12, and ring.c's turn is right
      as it was.  A first reading took AFE.cfg's `BeamInfos` (12 beams, indexes 0..11) for the device's and turned
      ours by twice the index for a day (`ring_beam_step`, never released: the push of 2026-11-27 logged "beam is at
      LED 36"); that table is the simulator's ("used in simulator only, when passing a position file").
- [x] **The ring live, built from the firmware (2026-11-27).**  No frame file: two TI LP5036, a LED class device a
      LED.  libacehal_led.so (read out of it): `aceLedHal_setMultiState` takes 24 x {on, brightness, R, G, B}, sets
      the level from the first, hands a 72-byte frame to `setLedFrame`, whose writer writes "%d %d %d" (each
      channel x its thermal table's factor) to `/sys/class/leds/lp5036:ledmod_<i>/color` through descriptors it
      keeps (`initLedClassLed`: LED i = ledmod_i), then "1"/"0" into both chips' `ledhven` (i2c 0-0030, 0-0031)
      as the ring goes lit or dark.  The level: each rgbTable entry is {pwm 1, current N}, N into `global_current`
      at a level change and left there (43..255: never 0).  ringlive.c: `board.ring_led_color` (a %d pattern) and
      `ring_led_power`, the frame written LED by LED (only what changed; all of it again after the Echo's own
      pattern, a fight or a first frame: `leds_forget`), the supply as the HAL; read-back where the files read
      (ledcontroller opens them write-only).  Root: `LED_FRAME` is a list with globs (main.sh `led_frame`).
      `tests/unit/ringlive_leds_test.c` (stand-in files, HASSMIC_FAKE_RING_LEDS), `ringlive_conf.py` both ways.
- [x] **Wi-Fi motion, built from the firmware (2026-11-27).**  The driver is cannoli's `wlan_mt76x3_sdio` (MT7663):
      `nicRxProcessDataPacket` calls `nicRxFillRFB` once (+0x6c), ucGroupVLD at +16, group 3 at +32, RCPI in word 3
      (`.part.4` reads it, 255 a chain not receiving): `hassmic_rcpi4m.c`'s 32-bit defaults.  Kernel 4.9.77+ with
      MODVERSIONS (the stock modules' vermagic), no readable image (the zImage's payload has no gzip, xz, lz4, lzo
      or lzma header), so no IKCONFIG and no `__kcrctab`: checkers' config (Amazon's 4.9.77 MediaTek tree) with
      MODVERSIONS and LOCALVERSION "+"; struct module as laser's stock modules have it (0x200 bytes, init 0xdc, exit
      0x1e4).  CRCs: genksyms on kernel.org's 4.9.77 gives laser's stock CRCs exactly for simple prototypes (40 of
      69) and wrongly for everything reaching task_struct (29: mutex_*, seq_*, proc_*, module_layout, param_ops_*):
      Amazon's/MediaTek's structs.  So `HM_KALLSYMS`: the module imports only what stock modules import (21 symbols,
      `devices/laser/Module.symvers` by `tools/kcrc.py --modules`), finds probe_kernel_read, stop_machine,
      register_module_notifier, sprint_symbol and v7_coherent_kern_range by `kallsyms_lookup_name` at load, has int
      parameters (no param_ops_uint), no preempt_disable (no preempt_count_sub) and no struct mutex of its own (an
      atomic and msleep).  main.sh's `kmod()`: a mark on the flash around insmod (`KMOD_TRY`), so a load the
      kernel fell in is not tried at every boot after it (no USB on this Echo), every model.
- [ ] The ring: ours among stock's text animations (ring.c) on 24 LEDs, the turn towards a talker
      around the Echo (and LED 0's place against beam 0).  The ring live on the unit: tested (2026-11-28, the
      owner) — `board.ring_led_color`/`ring_led_power`, a colour from Home Assistant, the Echo's own pattern
      over it and back.
- [x] **Wi-Fi motion's first load on the unit (2026-11-27): taken, hooked, then a panic.**  insmod took the module
      (vermagic, every CRC) and `nicRxProcessDataPacket+0x6c (call to nicRxFillRFB) hooked in wlan_mt76x3_sdio`;
      a second later hassmic's first read of /proc/hassmic_rcpi4m panicked the kernel (pstore console-ramoops:
      NULL dereference at 0x30 in mutex_lock from seq_read): laser's struct file_operations has one pointer more
      between read and open (the stock perf_cpu_info.ko: open at 0x34, release at 0x3c, 124 bytes; kernel.org's
      0x30, 0x38, 120), so no open was called and seq_read found no seq_file.  The Echo rebooted, and main.sh's
      KMOD_TRY did what it is for: "the last load ... never came back", not loaded again.  HM_FOPS lays the words
      out as that stock module does.
- [x] **KMOD_TRY's "off and on" (2026-11-27).**  Switched off and on within a second on the page, between two of
      root's looks: the mark stayed and nothing was tried.  hassmic now writes state/wifi-motion-on when a person
      switches it on (the page, an import, Home Assistant; never the start's load), and main.sh's kmod() takes a note
      newer than the mark as the word to try once more.
- [x] **Wi-Fi motion on the unit (2026-11-27).**  Switched on again: loaded, hooked, `/proc/hassmic_rcpi4m`
      "RCPI RX0 = 98, AGE = 20, FRAMES = 206, KIND = 200d, HOOKED = 1" a few minutes on: 98 = -61 dBm, the level
      netwatch reported for the access point; the owner: it works.
- [ ] Wi-Fi motion's levels against wifimotion.c's over a longer time (cannoli's chip: RCPI1 where RCPI0 is 255).
- [ ] The speaker gain (off: a digital volume, one control a channel), phone calls (the path above, set from the
      firmware: tried with scoprobe and a phone; the echo cap `call_echo_cap_db` once micHfp is measured).  The
      volume curve was here too: measured (2026-11-28, above).
- [x] **The root README's table and the CHANGELOG (2026-11-28).**  The install is verified on a unit: the README's
      table lists the Echo 4 as cannoli, by hand without a guided setup; the CHANGELOG has it under 2026-11-27.  The
      Licence section and NOTICE name the radio programs' own licences and Qorvo's notice.
- [x] **The layer (2026-12-17).**  gamer-firebreak roots an Echo 4 as the Dots now: TWRP in slot B's boot image and
      the rooted system image made on the PC, which ran on the unit that day without a port.  So the port goes on as
      the Dots' does, as a layer for `firebreak unlock --device laser --overlay`: `device.conf` `LAYER=1`,
      `hassmic-laser-overlay.zip` from `scripts/overlay.py pack`, CI's and a release's.  Built here with zig 0.17.1 on
      the path: the bundle of 81 files at 14,262,825 bytes, the layer at 14,291,197 (83 manifest entries, 82 under
      `system/hassmic`, for 8349; `laser.rules` and `hassmic.rules` with the mirror's after each).  Checked on the PC
      with gamer-firebreak's own code, `magiskpolicy` under qemu-arm where TWRP runs it: the stock 8349 ext4 image
      with firebreak's root and the layer in it reads back as its own tree, the four policy steps drop no rule, and
      `e2fsck` reports on it what it reports on stock's and nothing more.  Space, in blocks of 4 KiB: stock's 173,160
      free, firebreak's root alone 173,154, with the layer 169,620 (694,923,264 bytes): the layer takes 3,534 for its
      14,260,524 bytes of files.
- [x] **The layer on an Echo 4 (2026-12-17, the unit above).**  `unlock --device laser --overlay build/laser/overlay.zip`
      from the rooted Fire OS of the day's run without a port: 2 min 32 s, through the preloader's window and TWRP
      (the route's 83 s for the image with the layer, 77 s without), TWRP dropping no rule of the four steps, the
      rooted Fire OS up and enforcing.  Read on it: the image holds the layer's 82 files under `/system/hassmic`,
      `VERSION` `2026.12.16.165609+laser8349-4b79e0af…`, and `/init.rc` imports `/init.hassmic.rc`.  The port that
      started was the old one: `== satellite start … 2026.11.28.145003+… from /data/local/hassmic/ota/current`, the
      unit's installed update, its factory copy in the overlay and the test binary `deploy.sh` pushed on 2026-12-07,
      all left in `/data` by the route before; the overlay shows them over the layer's files, by design (prepare.sh:
      an installed copy runs, the flashed one only where there is none).  Those moved aside
      (`/data/hassmic-before-the-layer`: `upper/hassmic`, `upper/etc`, `previous`, `reached`, `ota`, the test binary
      and its mark; `hassmic.conf` and `state/` kept) and `adb reboot`: the rooted system back on adb in 65 s, the
      first restart of a rooted Laser.  The layer's copy then ran as on a fresh Echo: `== satellite start, uptime 24s,
      2026.12.16.165609+laser8349-4b79e0af59f5f912eb316bef from /system/hassmic`; lockdown at boot+33; the ring's set
      (4,221 animations, digest b778a5e6f4f07d9b) installed boot+33.3 to boot+39.7, 6.4 s (228 s on 2026-11-26); the
      ring live on the 24 LEDs; `hassmic 2026.12.16.165609 … self test: passed` at boot+47.3; Wi-Fi on at boot+52;
      `rollback: reached from the network, boot count 0` at boot+63.0, the setup kept (adoption, Sendspin pairing);
      the settings page on 28931 answering 200.  The daemon in `u:r:hassmic:s0` (uid 5100), plugrun in `su`, enforcing;
      at boot+130, 198 denials in all, none with hassmic's domain as source: 128 dbus-daemon searching hassmic's
      `/proc` entries, 16 `ifconfig`/`iwpriv` ioctls from su.  No `!!` line in that boot's log.
- [ ] From the layer (voice works: the guided setup, below): setup from a phone on a unit without a setup, the
      settings page's Amazon downloads, and `stock` after it; and on an Echo 4 never rooted before (its stock U-Boot starts the TWRP).
- [x] **Guided setup** (2026-12-29): `devices/laser/setup.sh` on `scripts/lib/firebreak.sh`, the steps cannoli's and
      brownie's setups share, with `unlock --check` before the unlock (on a laser it also rehearses the rescue move: the
      loader's `reboot`, the watchdog, the preloader's window caught again).  The shared steps call the Echo by the model's
      `SHORT` and say its `TOOLS_NOTE`, `CHECK_NOTE` and `CHECK_HINT`.  Checked with stand-ins (`make
      unit-setup_firebreak`) and in a dry run.
      **First run on an Echo 4** (2026-12-29, a live Debian 13, adb 34.0.5), on NS6571/6199, U-Boot 2019.04-g0a0a16d: check
      passed, TWRP went to slot B, then "Recovery command failed or its response was truncated", adb offline.  The wires:
      `Protocol error` in adb's log on an xHCI and an EHCI port, -71 at one enumeration; `echo` 25 of 25, longer reads
      broken anywhere from 22 KB to 959 MB.  `boot_a` was not 8349's: `firebreak stock --device laser`, 8 of 8 in 4m04s,
      booted.  The unlock again: the backup, one `cat` of 1 GB, broke off at 959 and at 90 MB, and the next try refused
      ("incomplete backup exists").  Backup made by hand in 16 MB pieces, each hashed on the Echo and repeated when it
      broke (one break), in gamer-firebreak's format; it took it, and unlock and install went through: hassmic
      2026.12.29.135241, self test passed, on the Wi-Fi.  Also by hand: USB autosuspend off, firebreak's cache on a USB
      stick, adb reconnected, a wifi.conf there from before.
      From that run (stand-ins only, not on an Echo): `link_holds` (256 MB read back) with TWRP up before the unlock and
      after a stop, `unlock_why` in place of `UNLOCK_HINT` (it blamed another build for the broken link), `backup_aside`.
      Added after it: `usb_awake` (offers USB autosuspend off, by hand in that run), and an end to every adb call of the link
      test.
      **Second run, on another Echo 4** (2026-12-29, the same PC, setup at 65eb7383): through without help, 7 of 7, on 8349
      already, so no `stock`.  The unlock step took 10m56s: the backup in one stream 182 s, the image 228 s (firebreak's
      cache on a slow USB stick), slot A 87 s; no adb protocol errors.  The wires' try failed once, the USB cable not
      plugged in, and passed when repeated.  hassmic 2026.12.29.170005, self test passed, on the Wi-Fi.  Set beforehand:
      autosuspend off, a wifi.conf, sleep blocked.  Nothing stopped, so the link test, `unlock_why` and `backup_aside`
      did not run.
      Not yet: any of these on an Echo, `usb_awake`'s question, the Wi-Fi typed in, a layer built here.
      **Voice, sound, volume, buttons, the ring and Home Assistant** tried by the owner of those units afterwards and
      working (reported 2026-12-29).
      Better in gamer-firebreak itself: a backup read in pieces, and one that broke off started over.

## Thread and Zigbee — 2026-11-27

The Echo 4's radio (docs/re-thread.md): a Qorvo GP712 on `/dev/gp`, Amazon's OpenThread RCP for it, stock running
Thread (its otbr-agent with that RCP on a pty, Thread 1.x of Qorvo's fork) and Zigbee (Qorvo's host stack behind
`libacehal_zigbee.so`) at once.  The ask: stock killed, the radio Home Assistant's, Thread or Zigbee picked on the page,
as border router/coordinator and as a plain router extending a network.

- [x] **The RCP alone (2026-11-27).**  ot-rcp takes a socket for its stdin/stdout (toybox `nc -L`, then rcpbridge):
      Spinel 4.3, RCP API 11, min host 4, radio caps 0x1f (no transmit security, no timed transmit), channels 11-25,
      Qorvo's OUI.  As root and as `openthread`.
- [x] **Our border router (2026-11-27).**  ot-br-posix main (7d52ce8, OpenThread 27ded13) built with NDK r21e
      (`scripts/otbr-build.sh`): 3.2 MB, libc only.  The current host refuses the RCP ("missing required
      capabilities: tx-security tx-timing"); with `skip-rcp-compatibility-check` it does the MAC security itself
      (SubMac), CSL transmitter and link metrics subject compiled out.  On the unit: as `openthread` with NET_ADMIN and
      NET_RAW (runas `-c`: CapEff 0x3000), a client of rcpbridge; leader in 12 s, border routing running, OMR prefix
      published, SRP server running (auto mode, seconds later), border agent active, `_meshcop._udp` seen from a PC
      beside the Echo's `_esphomelib._tcp` (OpenThread's mDNS beside avahi on 5353).  python-otbr-api 3.1.0 (what
      Home Assistant's OTBR integration is) against its REST: API version 0.6.0, coprocessor version, border agent id,
      extended address, the dataset as TLVs and JSON, ePSKc state; its factory reset, then a new network "home-
      assistant" on channel 15 and enabled, as the integration's config flow does for a border router without one.
- [x] **Router role (2026-11-27).**  otbr-agent without `-B`: "Backbone interface is not specified", border routing
      stopped, SRP server and border agent off.
- [x] **Zigbee through the remote radio (2026-11-27).**  zigbee-herdsman 11.2.5 (Zigbee2MQTT's library), adapter zoh,
      `tcp://<echo>:28934` from a PC over the Echo's Wi-Fi: driver started (RCP API 11 taken), network up on channel 25
      in 441 ms, permit join on and off.
- [x] **Who gets in (2026-11-27).**  The PC's address on 28933 refused on the unit ("neither Home Assistant nor the
      address named on the page"); `tests/fake_radio.py` holds the rest.
- [x] **Home Assistant's OTBR integration on a real Home Assistant (2026-11-27).**  Added with the URL (port 28933)
      on the owner's Home Assistant (Docker): it found no network and formed its own ("ha-thread-fdde", channel 15);
      the Echo on gprcp leader within 6 s of it, `_meshcop._udp` with the border agent's port 28937 seen from a PC.
- [ ] A Thread device on the Echo's network; a Matter device commissioned through it (in Docker: the Matter server's
      own container, no add-on); a second border router (Home Assistant's, Apple's, Google's) beside it; router mode
      on another border router's network.
- [ ] A Zigbee device joined through Zigbee2MQTT with the Echo as its remote radio, and how it holds over Wi-Fi for a day.
- [x] **A Zigbee coordinator for ZHA and Zigbee2MQTT (2026-11-27).**  zigbeed (src/zigbee/, docs/zigbee.md): a Zigbee
      PRO stack of our own on the RCP, the deCONZ serial protocol for its host (zigpy-deconz and zigbee-herdsman's
      deconz adapter both speak it; Qorvo's HAL left alone: it cannot join a network, so the router needed a stack of
      our own anyway).  PC: zigpy-deconz forms, interviews a router and a sleepy end device two hops away (key
      tunnelled), reads, Mgmt_Lqi, energy scan, restart, leave (tests/fake_zigbee.py); zigbee-herdsman's deconz
      adapter the same (tests/fake_zigbee_z2m.py); through hassmic's port and mDNS (tests/fake_radio.py).  Echo 4:
      zigpy-deconz over Wi-Fi formed a network on the GP712 (channel 25, 0.5 s once resumed), energy scan one
      channel a request (Amazon's RCP answers status 3, invalid argument, to a mask of sixteen), permit joining, the
      network back by itself after an update; `_zigbee-coordinator._tcp` with radio_type=deconz seen from a PC.
- [x] **The Echo as a Zigbee router of a network another coordinator runs (2026-11-27).**  zigbeed -r router:
      scan, association, the network key, Zigbee 3.0's own link key (request, verify, confirm), device announce,
      routing (route discovery, many-to-one, route records, source routes), link status, children (update device,
      the tunnelled key passed on, indirect frames).  Against zigbee-on-host (Zigbee2MQTT's own stack, written by
      others) as trust center: joined, key confirmed, interviewed; an end device that hears only our router joined
      through it and was interviewed and read (tests/fake_zigbee_z2m.py).  Echo 4: joined the owner's ZHA network
      (an EmberZNet coordinator) as a router at once with joining open, its own link key confirmed (2026-11-27;
      before that every association response was dropped: zigbeed gave the RCP its EUI-64 in air order, Spinel's
      is big-endian, and tests/zbair.py read it the same wrong way).
- [ ] **Zigbee devices of other manufacturers on zigbeed** (coordinator and router): a bulb, a sleepy sensor
      (IAS), a remote that binds, an Aqara device (they are particular about their parent), a Hue bulb's touchlink
      left aside.  A network moved in by ZHA's backup restore from another coordinator's radio (from zigbeed's own
      backup: done, below).  A Friends of Hue switch (PTM 215Z) through the router's Green Power proxy.
- [x] **zigbeed's missing parts (2026-11-27).**  APS fragmentation both ways (1024 bytes, blocks of 64, window 1),
      broadcasts held for sleeping children, a new network key from the coordinator (page button; unicast by each
      device's key and broadcast, the switch 20 s later; a frame under the pending key switches; the key's number
      learnt from the network after a deCONZ restore, which carries none), address conflicts (ours moves; a sleepy
      child's changed by its parent; network status 0x0D), PAN ID conflicts (network report and update), the
      router's choice of network (page: the networks heard), a Green Power basic proxy on the router (zigpy's sink:
      commissioning, pairing, protected notifications), deCONZ MAC poll indications and its watchdog enforced, ZHA's
      backup restored onto a wiped coordinator, the end device's rejoin when its parent goes.  All in
      tests/fake_zigbee.py.  A review of the stack (2026-11-27) found and fixed: an unsecured rejoin that gave the
      network key under the well-known key with joining closed, replay holes (no counter for unknown senders, 0 as
      "anything", a wrap clause, counters lost at restart), address remaps from unsecured frames, the indirect queue
      and its expiry starved by association requests, update device and key commands from any member, a blocking
      energy scan that could hang the daemon, permit 0xFF for good, joiners filling the node table, three stack
      overflows (source-routed frames, route record relays, a long ZCL read answer), route replies not hop by hop,
      link status of 27+ entries never sent, multicast's control byte dropped when relayed, a radio source-match
      entry left behind, a hop table reused while in flight, a late transmit confirm shifting every callback.
      CI (2026-11-28): tests/fake_zigbee.py failed with the whole suite in 4 of 5 runs and once alone too; CI's
      test-logs artifact (zigbee-failed.pcap, zigpy's log) showed three bugs, none of them the test's.  A route
      reply for a node known by address alone made its entry by memset: next hop 0x0000, the coordinator itself, and
      `route_at` 0 taken as fresh while the clock since boot was under ROUTE_MS (5 min): a fresh CI machine, or an
      Echo just booted, sent ZHA's leave to the end device after a backup restore to its own address (MAC no ack),
      a PC up for hours never did (`node_init`; `next_hop` never ours).  A restart within 9-12 s from fresh random
      sequence numbers could repeat the last ones sent, which neighbours still held: the router dropped the route
      request as seen (now carried over a clean stop, `seqs` in zb.state; random after a crash as before).  And a
      route discovery held back every new one for its destination for 10 s, answered or not: a lost request failed
      every retry (now only while it waits, PEND_MS, and unanswered).  Reproduced on the PC without load by
      ZIGBEED_CLOCK_MS (zigbeed's clock from 30 s at each start), which both Zigbee tests now set.  A start with no
      state (a wipe, ZHA's backup restored) still begins at random numbers and can lose its first request to a
      neighbour's tables (46187355278's leave: R took the request id for one it held and never answered); the retry
      asks anew now.  The review also found: route requests relayed twice by every router (the plain broadcast
      relay's copy, cost unchanged, went first, and the next routers dropped command()'s with the cost: the cost
      a request carried never counted past one hop; now command() alone, repeated as broadcasts are), a `heard` of 0 taken as
      heard in the last 2 min (address conflicts), the conflict report's 0 for "none yet", and the clean stop's
      numbers taken twice if zigbeed fell within seconds of a clean start (used up by a save at once).
- [x] **Zigbee: joins that got stuck (2026-12-24, issues #426, #389).**  The router's scan filtered on `zb.epan`, which
      is set as an association begins: after one that got no key only that network counted, beside the owner's choice
      (`prefer_epan`) none, and the state file kept it over restarts.  The scan now filters on the choice and `-e`
      (`only_epan`) alone; networks that failed come after the others; a choice made during an association ends it;
      a network key is taken only while one is awaited.  The trust center sealed a device's own link key with the
      key-transport key where the spec has the key-load key (zigbee-on-host does it so too): our joiner takes either,
      so no test saw it; it now logs which.  The page's device count took joiners in from their association request, and
      devices the host only gave an install code's key for.
      tests/fake_zigbee_choice.py (the binary before fails it), the key checks in fake_zigbee.py and _z2m.py.
- [ ] **#389's devices that pair but stay unknown to ZHA:** whether the key-load key was it; needs a log of a real
      device's join on this build.  The network key's frame differed from other coordinators', and went once
      only: changed for #427, below.
- [ ] **#427: Sonoff ZBMINIR2, on the build with the key-load key: associates every ~10 s (LQI 221-255, the association
      response acked), never a frame under the network key** (2026-12-25).  Our network key's frame differed from a
      real coordinator's (a Silicon Labs EUI-64; zigbee-on-host's test vector NET2_TRANSPORT_KEY_NWK_FROM_COORD) in the
      MAC's destination (EUI-64, there the short address), the NWK header (both EUI-64s, there none) and radius (1,
      there 30); now the same, from the router's tunnel too (`nwk_deliver_key`), and its ack is logged.
      fake_zigbee.py holds the shape.  Whether that was the cause: not tried with a device.  "acknowledged" and still
      joining anew: the device refuses the frame; "not acknowledged" (three tries): the radio, its timing or its
      address; "never sent": it did not poll.
- [x] **Zigbee: a sleepy device's unsecured rejoin never got its response** (2026-12-25, found reading #427's path).
      `queue_indirect` kept one frame per joiner, and the network key, queued right behind the rejoin response, took
      its place (coordinator; a router unless the device polled before the tunnelled key came; since the stack's first
      version).  Now one response and one key each, in that order, ahead of older frames, the key held for the poll by the address the device was told.  Second: a rejoiner whose old address is
      another device's by now polled in vain (its poll was looked up as that device's; still so while that one has
      frames waiting).  An independent review found two regressions in the first try (a stranger's rejoins from a sleepy
      child's address got that child dropped; an awake device slow to set its new address missed the key, now sent up
      to three times, the last by EUI-64), a key without its response where the places were full, refusals taking the
      places, and the response's NWK destination (now the address the device has).  Its second round: forged rejoins
      starving a child of its own frames (new), and, from before, changing a member's capability and child state.  Its third: a
      member known as a router that comes back as a sleepy device was never our child (now by its announce), and a child
      that polls every 3 s and more still starved (its own frames are passed over a second time only with half their time left).  Its fourth: that rule put frames
      over 3.84 s old before the response (fixed), and an announce sent to us alone makes a child although the MAC
      header is nobody's word (docs/zigbee.md "Security"; one a router secured no longer does).
      tests/fake_zigbee_rejoin.py: scripted devices, frame by frame; the build before fails it.  Not tried with a real
      sensor.  Known limit: while a key rotation's frames for many sleepy children that do not poll fill the 32 places
      (7.68 s at most), a rejoin finds none and is not answered ("no room for the rejoin response"); the device tries again.
- [ ] **Zigbee: routes by cost.**  A route request now carries its path's cost, but every later copy of it is
      dropped by the broadcast table (`btt_seen` in `nwk_rx`) before command()'s discovery table could compare
      costs, so the first copy to arrive wins, not the cheapest.  Let route requests past the broadcast table to the
      discovery table's own duplicate and cost check (the destination answers a cheaper one again); needs a test
      with two paths of different cost (zbair links with different LQI).  Nothing depends on it in a two-hop network.
- [ ] **Home Assistant's OTBR add-on with the Echo as its remote radio.**  It refuses Amazon's RCP and takes no skip
      parameter: with our own radio program, which has both in software ("Thread 1.4" below, Phase 1).  Not on the
      owner's Home Assistant (Docker, no add-ons): someone else's, or OTBR's own Docker image against port 28934.
- [ ] NAT64, TREL and the rest of 1.3/1.4: "Thread 1.4" below.

### Thread 1.4: our own radio program, and the rest (plan, 2026-11-27)

The aim: everything Thread 1.4 has, on the Echo 4's own radio.  Thread 1.3 and 1.4 added nothing to the radio:
their features are the border router's (our otbr-agent is OpenThread of 2026-11-26, a 1.4 stack).  The radio
gap is 1.2's: transmit security, timed transmit, enhanced acks (secured), link metrics probing, CSL (a parent for
synchronized sleepy end devices).

What is known (2026-11-27, from the firmware and Qorvo's public code):
- Amazon's ot-rcp is Qorvo's GP712 OpenThread platform: its RADIO_CAPS 0x1f are what Qorvo's public library
  `libQorvoGP712_ftd.a` returns from `qorvoRadioGetCaps` (qpg-openthread, `gp712/lib`; the platform's sources in
  openthread/ot-qorvo `src/gp712`, a Raspberry Pi with a GP712 board).  Its 1.2 functions are stubs there:
  `qorvoRadioSetMacKey`/`SetMacFrameCounter` do nothing, `EnableCsl`, `ReceiveAt`, `ConfigureEnhAckProbing` return
  "not implemented".  Qorvo never wired 1.2 to the GP712's OpenThread platform.
- The kernel MAC under it (`gp712_mac.ko`, Qorvo's, `/dev/gp`) has what 1.2 needs but CSL's own: timed transmit
  (`gpMacDispatcher_ScheduleTimedTx`, `gpHalMac_PrepareTimedTxPBM`, absolute events), enhanced acks and enhanced
  frame pending, the ack's frame counter and key id (acks the chip secures), enhanced-ack probing
  (`gpMacDispatcher_ConfigureEnhAckProbing`: link metrics), receive and transmit timestamps, MAC security tables.
  No CSL symbol.  The public library's RPC client (`gpMacDispatcher_wrapper_client`, `gpCom_IoctlUser`, unstripped)
  lacks ScheduleTimedTx: the driver is newer than it.
- Upstream OpenThread's radio program does transmit security and timed transmit in software over any radio
  (`OPENTHREAD_CONFIG_MAC_SOFTWARE_TX_SECURITY_ENABLE`, `OT_CONFIG_MAC_TARGET_TIME_TX_ENABLE`: SubMac's
  `kSwEnabledCapabilities`), and reports them to the host.  It runs on the Echo's SoC next to the driver, so the
  timing is Linux's (timerfd, SCHED_FIFO) plus the driver's RPC, not a UART's.
- Qorvo's EULA: use, and distribution in products, only with Qorvo silicon (the Echo 4 is): fetched at build time,
  pinned by SHA-256, never in git (as scripts/otbr-build.sh does with its sources); our own RPC client where it
  does not fit.

Phase 0, investigation (about a day; nothing to buy):
- [x] **0.1 Qorvo's public library speaks to Amazon's driver (2026-11-27), with one byte changed.**  As it is, the
      driver refuses it ("non matching API for module: 72": hex, gpMacDispatcher; the library offers API 2.8.0.0,
      the driver, 2.10.3.2, serves 2.7.0.0 only, matched on all four bytes, as Amazon's ot-rcp announces it).  The
      byte patched in the library's object (docs/re-gp712.md §0), a probe on it in place of Amazon's ot-rcp (static,
      musl, hard float: the library is the Raspberry Pi's armhf; zig): init, the EUI-64, a beacon request on each
      channel sent without error, beacons and traffic of nearby networks heard on 11, 20 and 25 with the driver's
      timestamps.  Its energy scan answered values that are no dBm (+112, +127): open.  Gate A: passed.
- [x] **0.2 The driver's RPC mapped (2026-11-27), docs/re-gp712.md** (the .ko has full symbols and DWARF): the ioctls
      (0x40044703 write, 0x80044704 read, SIGIO a driver reset), the framing, gpVersion's negotiation, every
      gpMacDispatcher command both sides have (ids and lengths alike in 2.7 and 2.8; 2.8 adds 133, 157
      GetCurrentTimeUs, 167, which the driver does not serve: the RCP keeps away from them, otPlatTimeGet from
      CLOCK_MONOTONIC_RAW, the driver's timestamps' own clock).  What it means for Phase 2: **no CSL in the driver**
      (only an unused CSL IE finder), **enhanced-ack probing a stub** (0x9E always 0xE8: no link metrics), enhanced
      frame pending real, timed transmit (ScheduleTimedTx 0x8E) timed on the chip's clock, which no command reads.
      Our own client instead of Qorvo's library: 600 to 800 lines, all of it known now.
- [ ] 0.3 What a second radio needs to show: an nRF52840 dongle (about 10 EUR) as OpenThread CLI (an SSED with CSL)
      and as sniffer with timestamps; or a SkyConnect/ZBT-1 the owner has.
- Gate A: the public library works with Amazon's driver: Phase 1 on it.  Else Phase 1 on our own RPC client
  (a few days more).

Phase 1, `gprcp`: our radio program (3 to 6 days):
- [x] **gprcp (2026-11-27).**  scripts/gprcp-build.sh: OpenThread's RCP at otbr-agent's commit (27ded13, RCP API 12)
      on our copy of ot-qorvo's gp712 platform (src/gprcp/: the chip's caps from Qorvo's library, otPlatTimeGet from
      CLOCK_MONOTONIC_RAW, no settings, the microsecond alarm, a glibc shim) and Qorvo's library with the byte of 0.1;
      software transmit security and timed transmit; zig, static musl hard float, 214 kB; the sources by checksum
      (ot-qorvo, OpenThread, mbedtls, Qorvo's library), CI with a pinned zig.  Root's radio_watch runs it under
      rcpbridge (setting `radio_program`, ours by default; Amazon's on request, and for the rest of the boot after
      three zigbeed or otbr-agent starts on ours that did not live 30 s: /data/local/hassmic/radio-program, the page).
- [x] **zigbeed on it (2026-11-27):** version, EUI-64, beacon requests sent, 4 networks nearby heard.
- [x] **otbr-agent on it without `skip-rcp-compatibility-check` (2026-11-27):** leader within 20 s, border routing,
      the border agent; through main.sh as shipped too (rcpbridge's child gprcp, otbr-agent's URL without the flag).
- [ ] Home Assistant's OTBR add-on with the Echo as its remote radio (TCP 28934), on a real Home Assistant (not the
      owner's: Docker, no add-ons).
- [x] **Energy scan (2026-11-27):** the values that were no dBm (+122, +91, -114 beside -88; Amazon's ot-rcp +56,
      -124) are the driver's 802.15.4 ED levels (0..255, 5.1 a dB from -89 dBm) that Qorvo's library, Amazon's
      ot-rcp too, reads as int8 dBm (docs/re-gp712.md "Energy scan").  gprcp turns them back: on the unit -53 to
      -79 dBm over channels 11 to 26.  Left: Amazon's program (the fallback) still reports them raw, and a scan the
      driver refuses hands on the last value again (needs our own confirm handler).
- [ ] Measured: timed transmit, scheduled against sent (the second radio's timestamps), its spread; latency.
- Gate B: the spread, for Phase 2's CSL.

Phase 2, Thread 1.2's radio features (3 to 5 days; the second radio).  After 0.2 mostly closed: the driver has no
CSL and its enhanced-ack probing always fails; what is left is the RCP's software security and timing (Phase 1), and
enhanced acks from the chip, to be held to the second radio:
- [ ] 2.1 Enhanced acks from the chip for 2015 frames, secured (the driver's TxAckAfterRx), held to the second
      radio's capture.  **Against a second radio (2026-11-27, tools/gp712/twoway.py: the owner's SLZB-06Mg26U on
      SMLIGHT's Thread RCP firmware, SL-OPENTHREAD 2.7.2.0, for 4 minutes, then its Zigbee coordinator firmware
      again):** 2006 data frames to the Echo heard 10 of 10, acked (Imm-Ack) 8 of 10; 2015 frames (frame version 2),
      broadcast or to its short address, heard 0 of 10 and so never acked; promiscuous, the same 2015 frames 10 of
      10.  The chip hears them and a receive filter of the driver's drops them: what a Thread 1.2 CSL child sends.
      gpMacDispatcher_SetMacVersion(2) (Qorvo's qorvoRadioReset sets 1, 2006) made the driver reset itself
      ("Driver reset detected"): not that way.  **Not possible on this chip (2026-11-27, docs/re-gp712.md §5):**
      the chip's address filter takes 2003 and 2006 frames only (MACFILT 0x6a30, bit 2 never set); bit 2 would let
      2015 frames in, but the driver has no enhanced ACK at all (every getter of one a stub, enhanced frame pending
      `bx lr`) and this chip's register has no room for k8e's 2015 and CSL-IE switches: an Imm-Ack at best.
      **Reopened (the owner's wish: real enhanced acks), 2026-11-27:** the chip runs programs from its own RAM, an
      8051 (Qorvo's coex program) and a sequence processor (the MAC filter, which likely decides the ack too).  A
      program of ours ran on the 8051 (src/kmod/hassmic_gp8051.c, docs/re-gp712.md "The chip's own programs"): ~3.5
      instructions a microsecond, ~670 in the 192 us turnaround (more where the peer's ack wait allows: 864 us is
      802.15.4's macAckWaitDuration).  What an Enh-Ack from it needs, each still to be found: (a) the filter
      program taking 2015 frames and not answering them with the hardware's Imm-Ack (its bytecode, not decoded);
      (b) the 8051 told at once that such a frame came in (int_ctrl's sources: unknown), its header read from the
      packet buffer; (c) an ack frame built in a buffer and sent at the turnaround (the TX queue 0x480, as the host
      does: no hardware "send as ack" path is known); (d) the AES engine (ssp) for a secured ack; (e) coex kept
      (one core: ours merged with it).
      **Enh-Acks from the chip's own ACK path (2026-11-27):** the filter program decoded (sequencer bytecode,
      tools/gp712/dseq.py; docs/re-gp712.md "The MAC filter program"): it builds the ACK frame in the hardware's
      ACK buffer (PBM 7: data 0x6900, options 0x60e0, +9 the length without FCS) and strobes 0x434 = 4, and the
      hardware sends it at its turnaround.  tools/gp712/mkseq.py extends it in its free RAM (0x34ac-): hooks at
      0x3020 (phase 1: the template reset) and 0x3420 (the ack): a 2015 frame (0x6a30 bit 2 set) gets an Enh-Ack
      (FCF 0x2802 to a short source, 0x2c02 to an extended one, seq, the source's PAN and address), every other
      frame the Imm-Ack as before.  Against the SLZB (tools/gp712/enhack.py, its Thread firmware for 3 minutes):
      SLZB -> Echo 2015 frames: 9 of 10 answered `02 28 SS 57 7e 01 51`, every one taken as the ack by the
      EFR32; Echo -> SLZB 2015 frames: 8 of 10 acked (the chip takes an Enh-Ack: 0 of 10 without the patch);
      2006 frames: Imm-Acks as before (9 and 10 of 10).  OpenThread takes an unsecured Enh-Ack without IEs
      for a secured frame too (`Mac::ProcessEnhAckSecurity`): a CSL parent's acks need no IEs.  Left: the patch
      made at every start of the driver (a module of ours; today a test), the 2015 PAN ID compression rules
      (the filter parses 2015 headers by 2006's: extended/extended frames, Thread's usual 2015 frame, put the
      source 2 bytes off), secured frames from Thread devices, CSL with a CSL child (a Seeed XIAO nRF52840,
      ordered 2026-11-27).
      **The PAN ID compression (same day):** a parser of ours for frame version 2 (tools/gp712/mkseq.py; at
      0x2c00, chip RAM the sequencer was measured to run code from) by 802.15.4-2015's table 7-2, hooked into
      both of the filter's parsing places (0x30be header length, 0x3132 fields); 2003/2006 frames take the
      filter's own code.  No dst PAN: the broadcast PAN; no src PAN: the dst's, else stack 0's (the Enh-Ack's
      dst PAN).  Live on a Zigbee channel: 2006 traffic as before.  Not yet against a 2015 sender.
      **Made at every start (same day):** hassmic_gptime hooks gpBaseComps_StackInit's one call to gpHal_Init
      and patches the filter right after it on the driver's thread (src/kmod/hassmic_gpfilter.h, made by
      mkseq.py; only where the 1196 bytes are the analysed program by FNV-1a and each hook's place holds its
      original; `enhack=0` leaves it out; /proc FILTER, FILTER_REFUSED).  On the unit (as a test copy beside the
      loaded module): applied at gprcp's start, every hook read back, 0x6a30 = 7, frames as before.
      **In the product, off (2026-11-27):** setting `thread_csl` (experimental): root's main.sh radio_csl loads the
      module (marked against a load the kernel fell in), and where it hooked all of it runs otbr-agent-csl (the
      CSL transmitter, its frames to the RCP 4 ms ahead), else says why on the radio page; with CSL off or Zigbee
      the module's patch is switched off for the driver's next start (it cannot be unloaded).  radio_csl's cases
      tried in the Echo's mksh against stand-in files; the whole of it with the XIAO.
      **On the unit, as shipped (same day):** this build pushed (ota-push), the Echo rebooted, radio thread with
      thread_csl on through state/config: root loaded the module ("radio: CSL on"), the radio as br:gprcp:csl,
      otbr-agent-csl on gprcp, the patch at gprcp's start (FILTER 1, none refused); thread_csl off: br:gprcp,
      the plain otbr-agent, enhack 0, no patch at that start.  Found: root's status file outlived the switch off
      (csl_said began as "", the off state's word): it begins as "-" now.  Then everything as it was.
      **Enhanced frame pending (same day):** the filter looks the sender up in the data-pending tables for a data
      request command only; Thread 1.2's sleepy devices also poll with 2015 data frames, answered by an Enh-Ack
      whose frame pending bit says whether their parent holds something: a fifth hook (0x343e) lets 2015 data
      frames through to that lookup.  Not tried with a device that polls so (the XIAO).
      **What the GP712 misses, and the patch (same day, tools/gp712/rxloss.py, rxpatch.py):** promiscuous on a
      Zigbee channel of the house, each sender's MAC sequence numbers: 16 to 18 % missed in all, nearly all of it
      from the three weakest senders (-93 to -101 dBm, the edge of sensitivity); the strong ones 1 to 3 % (the
      coordinator at -73 dBm 9 of ~320, a router at -55 dBm 2 of ~140).  With the Echo's Wi-Fi kept busy (2 MB/s of
      UDP to it) the same, 17.4 %: its Wi-Fi is on 5 GHz here (5500 MHz), no 2.4 GHz coexistence to see; on a 2.4
      GHz network untried, and Bluetooth (2.4 GHz too) is left as a cause of the misses against the SLZB.  The
      whole patch, unpatched/patched/unpatched/patched for 30 s each: 19.0 % against 16.9 % missed (620 and 704
      numbered frames), no driver reset: no cost to what the chip hears.
- [-] 2.2 Link metrics: enhanced-ack probing through the driver; `OPENTHREAD_CONFIG_MLE_LINK_METRICS_SUBJECT_ENABLE`.
      Not possible: no enhanced ACK (2.1).
- [-] 2.3 CSL transmitter: the driver's timed transmit where the RPC has it, else Phase 1's; an SSED on the nRF
      dongle attached with CSL, delivery rate against period.  Not possible: a CSL child's frames are 2015 ones,
      which the chip neither takes nor answers with an Enh-Ack (2.1).
- **Gate C: CSL off, for good (2026-11-27).**  The timing was good enough (2b.2: a constant +425 us, sd 6 to 8 us);
  the acks are what the chip lacks.  A CSL child picks another parent; every other Thread 1.4 feature stands.

Phase 2b, the driver extended by a kernel module of ours (the owner's wish, 2026-11-27).  The GP712 has no firmware of
its own to update: no request_firmware in Amazon's gp712_mac.ko, no image of one in the firmware; the chip is driven
register by register from the kernel, whose MAC is that module.  So what the chip can do and the driver does not
offer comes from a module beside it, as Wi-Fi motion's (devices/laser: MODVERSIONS, imports only what stock modules
import, the rest by kallsyms_lookup_name; main.sh kmod()'s KMOD_TRY guard against a boot loop; off by default):
- [x] **2b.1 The chip's clock beside the host's (2026-11-27).**  src/kmod/hassmic_gptime.c (device.mk KMOD_RADIO;
      the Makefile builds every model's modules by one rule now): the driver's two calls to gpHal_GetTime
      (gpPd_DataIndication+0x10c, gpPd_cbDataConfirm+0x74, one each) made calls to a wrapper that calls it and then
      gpOsal_TimeGetCurrent as the driver does right after, the pair in /proc/hassmic_gptime.  Nothing called from
      outside the driver's own context.  On the unit: both hooked, pairs with every frame and confirm, host - chip
      2383064386 then 2383064408 us 1.8 s later (12 ppm), no oops.  Not loaded by main.sh yet (2b.2 needs it).
- [x] 2b.2 Timed transmit on it: DataRequest with option 0x10 and ScheduleTimedTx (0x8E) at a chip time from 2b.1;
      gprcp's timed transmit by it instead of Linux's timers.  Measured against the second radio.
      **The chip's half works (2026-11-27, tools/gp712/gptimed.c, Qorvo's DataRequest wrapped at link time):** the
      frame staged (txOptions | 0x10) with CSMA mode 0 around it (with CSMA the driver asserts, gpHal_MAC.c:1799,
      and its thread starts again), then 0x8E [handle, chip time u32, stack] through gpCom_DataRequestAndWaitForAck
      (module 0x72, the dispatcher's ack buffer and flag read from gpMacDispatcher_SetPanId's literals).  20 timed
      frames 30 ms ahead on channel 26, the chip's own TX timestamp (hassmic_gptime's TX) against the target: all
      +255 or +256 us, every 0x8E acked 0; the immediate frames beside them went 1.0 to 1.3 ms after the call.  So
      the chip holds its time to 1 us with a constant +255 us (likely its SHR: preamble + SFD = 160 us, plus the
      turnaround to TX, 192 us at most, less what the timestamp counts); in gprcp that is subtracted.
      **gprcp on it (same day):** src/gprcp/timed.c reports OT_RADIO_CAPS_TRANSMIT_TIMING where hassmic_gptime is
      loaded with its three hooks, and stages each frame with a target (mTxDelayBaseTime + mTxDelay: the end of the
      SFD) at the chip time of the latest pair counted after its own start (the chip's clock begins again whenever
      the library opens the driver: 0.7 s into a run with the host at 227 s), the drift followed between pairs 10 s
      apart.  tools/gp712/timedtx.py (Spinel's STREAM_RAW with TxDelay, the RCP's RCP_TIMESTAMP): caps 0x7f, 20
      frames 30 ms ahead mean +1 us, -9 .. +15 (the pairs' jitter: the driver reads the chip over SPI, then the
      host clock).  A time already past is sent at once (measured with gptimed at 1 ms ahead: +282 .. +5963).
      Staging and 0x8E take 0.6 to 1.4 ms together, so OpenThread's OPENTHREAD_CONFIG_MAC_CSL_REQUEST_AHEAD_US
      (2000) leaves little for Spinel's way from otbr-agent: raise it in otbr-build.sh with 2b.3 (the short leads
      over adb measured adb, not this).  Left: main.sh loading the module (with 2b.3: nothing sends timed frames
      before CSL).
      **The second radio's view (2026-11-27, tools/gp712/twoway.py, the SLZB above):** each radio sends a frame
      timed 30 ms ahead on its own clock, the other timestamps it.  A = SLZB's arrival - Echo's target, B = Echo's
      arrival - SLZB's target; the clocks' offset cancels in A + B, the Echo's transmit error plus its receive
      timestamp's, which is what a CSL parent's schedule stands on.  A + B = +425 us, sd 6 to 8 (17, 14 and 10
      frames; 17, 37 and 77 byte frames alike: both ends refer to the frame's start, the offset is a constant,
      to be taken out in timed.c once it is known which end has it); A and B alone spread 30 to 70 us (the pairs'
      jitter and the clocks' drift between the two halves).  The Echo missed 1 to 5 of every 15 of the SLZB's
      frames (the Wi-Fi's coexistence: the driver is the FEM_COEX build).  Gate B: the spread passes; the offset is
      a calibration.
- [-] 2b.3 CSL transmitter in gprcp on 2b.2 (the chip's enhanced, secured acks and the driver's timestamps as they
      are); an SSED on the nRF dongle as the child.  [-] Not possible (2.1, Gate C).  A CSL child
      cannot be an RCP behind OpenThread's posix host (it has no CSL receiver: an SoC, the nRF dongle).  The test
      build of the border router is ready: OTBR_CSL=1 scripts/otbr-build.sh (CSL transmitter on, frames handed to
      the RCP 4 ms ahead).
      **With the XIAO (2026-11-28, a second Echo 4 as the border router, thread_csl on as shipped):** upstream
      Zephyr's XIAO firmware halted as it first slept, CSL or not: its 802.15.4 driver is built on the open source
      service layer (no delayed receive, CSMA or timestamps), and OpenThread's software CSMA then asserts in it
      (nrf_802154_trx_standalone_cca); the XIAO's firmware is now NCS v3.4.2's OpenThread CLI (Nordic's own
      service layer; tools/gp712/xiao-build.sh), flashed over USB (xiao-flash.sh: a shell command, or devmem into
      GPREGRET; the double press never brought the bootloader on this unit).  With it: the XIAO a child 1 to 2 s
      after its start (version 5), the Echo synchronized to its CSL schedule (child table CSL 1), its polls taken
      and acked (15 of 15).  The Echo's CSL transmissions to it fail: of 45 unicasts 9 acked, 20 indirect retries
      ran out, 20 pings of 20 lost, then CSL 0 again.  The XIAO took 20 of the 45 (the rest outside its window)
      and of those 9 as security errors: retransmissions of frames it had taken and acked (their frame counter
      used), so the Echo missed its Enh-Acks too (a CSL child's are secured and carry a CSL IE: longer than the
      SLZB's of the Enh-Ack test).
      **The acks, measured (same day; tools/gp712/timedack.py, cslsweep.py, the XIAO's shell commands ackie and
      acks):** the XIAO sent its Enh-Acks (counted at its driver's tx_ack_started: every one secured, with the CSL
      IE, 23 and 31 bytes, e.g. FCF 2a4a, seq, dst 0400, aux 0d + counter + key index 1, CSL IE 040d phase period
      0c35) and the Echo took none; the filter program saw them all up to its match (counters in it at 0x3530..,
      mkseq_isa.py; at 0x2e40 a counter broke receiving, and the test module takes 32 bytes a write).  Unsecured
      Enh-Acks the XIAO made longer (ackie, 16 bytes of IE at most, an address's first entry kept): 7, 13, 17 bytes
      taken, 21 and 23 not, at once and timed: the chip's ack wait, register 0x408 = 32 x 32 us from gpHal_Init, to
      the ack's end (docs/re-gp712.md "The ack wait"; an earlier "length is not it" had an IE the driver refused).
      63 (2 ms, the 6-bit field's top; 64 took no ack at all) takes them: hassmic_gptime writes it with the filter
      patch.  Tried on the way, wrong: 0x6a33 bit 2 (the filter's hand-up mask by frame type), 0x08a, the buffer's
      acked_mode bit, an ack in software; the driver's gpHal_GetRxEnhancedAckFromTxPbm and ...FromTxAckAfterRx are
      stubs on this chip (0, 0xff).  **CSL works (same day):** every CSL frame acked at the first try, pings 10 of 10
      for timed frames shifted anywhere within +-1.5 ms (the child's window is wide: gprcp reports OpenThread's
      worst CSL accuracy and uncertainty, so the +425 us of 2b.2 need no calibration); then as shipped (this build
      pushed, the Echo started anew, thread_csl on, its own otbr-agent-csl): the XIAO a CSL child in 1 s,
      synchronized, 20 pings of 20, round trip ~290 ms (half the 500 ms period).
  Found on the way: the GP712 has channels 11 to 25 (otbr-agent: "Failed to
      set PAN channel to 26", the network on the one it had): csltest.py's default is 20.  Tools: xiaobridge.py
      (the XIAO's port held open by one process: the upstream firmware's halts first looked like a closed port's),
      csltest.py on the Echo's own border router.
- [-] 2b.4 Link metrics (enhanced-ack probing: the chip writing a Link Metrics IE into its acks within 192 us): only
      if the chip's ack path can carry header IEs (DWARF of gpHal's ack templates); likely not on this older chip.
      Not possible: no enhanced ACK at all (2.1).
- [~] gprcp never slept (2026-12-26, found on an Echo 4 as Zigbee router while looking at issue #447): 72 to 88 % of
      a core, its main loop ~20,000 times a second (ftrace's raw_syscalls: select, poll and the driver's ioctl, none
      waiting).  Qorvo's gpBaseComps_StackInit calls hal_SleepSetGotoSleepEnable(0) and nothing in the library calls it
      with 1; the count read as 1 in the running program.  system.c calls it with 1 once everything is up.
      [ ] built and tried on an Echo 4: CPU, Zigbee (devices answer, rejoin), Thread (sleepy children, timed frames in
      software, where a late wake-up from select() would show)
- 2b's outcome: gprcp times frames on the chip where hassmic_gptime is loaded, and nothing in Thread needs that
  without CSL, so main.sh does not load the module; both stay for a radio that may need them.

Phase 3, Thread 1.3 and 1.4's border router features (independent of 1 and 2; a day or two each):
- [x] **3.1 NAT64 (2026-11-27).**  otbr's translator (OTBR_NAT64), setting `thread_nat64` (off by default): root's
      radio_nat64, one MASQUERADE for 192.168.255.0/24 on the Wi-Fi and IPv4 forwarding while it is on (FORWARD's
      policy drops all but ot0's, lockdown.sh keeps those two), ot-ctl `nat64 enable|disable` told to every
      otbr-agent; cleared at every radio_watch start.  On the unit: from the Thread side 192.168.100.1 and 8.8.8.8
      answered through it (`ot-ctl ping 8.8.8.8`: the synthesized fde3:…:2::808:808, translator counters, mapping).
- [~] **3.2 Upstream DNS (2026-11-27).**  OTBR_DNS_UPSTREAM_QUERY; the resolver's file patched to
      /data/local/hassmic/thread-resolv.conf (root's folder), written by radio_dns from the Wi-Fi's DNS servers on
      the home network (the radio's user reaches only local addresses), before otbr-agent starts, read again by it.
      Not shown to work: the Echo's own queries never reach OpenThread's DNS server (the CLI to itself, the host's
      ot0 to an address of its own: both stay local); a Thread device's query is the test.
- [x] **3.3 TREL (2026-11-27).**  OTBR_TREL, `trel://wlan0` beside the RCP for a border router, its port fixed at
      28936 (lockdown.sh: IPv6 INPUT; IPv4's range has it), OpenThread's own mDNS.  On the unit: enabled, port 28936.
      Another TREL border router on the LAN (an Apple TV, Home Assistant's add-on): not tried.
- [x] **3.4 DHCPv6 prefix delegation (2026-11-27).**  OTBR_DHCP6_PD (OpenThread's own client), setting `thread_pd`
      (off by default: a delegated prefix is routable as far as the home router routes), ot-ctl `br pd`.  A router
      that delegates: not tried.
- [x] **3.5 The backbone router (2026-11-27).**  Laser's kernel has IPV6_MROUTE (and IP NAT, MASQUERADE): OTBR on,
      multicast across the home network (Matter groups).  On the unit: Primary.
- [x] **3.6 The ephemeral key (2026-11-27).**  OTBR_EPSKC; REST `POST /node/ba-epskc/key` (lifetime 2 min, port
      28938), radio.c `radio_share`, the code to the page sealed (seal2, "hassmic seal back 3", the answer's nonce),
      the status only its time left; page "Share the network…".  The border agent's own port fixed at 28937
      (OpenThread's default was ephemeral, above 32767, which the Echo's INPUT drops: no phone app reached it
      before).  On the unit: the border agent active on 28937.  tests/fake_radio.py: the request, the seal, the
      status, the end.  A phone's app taking the network: not tried.
- [ ] 3.7 TCAT (commissioning over Bluetooth): OpenThread's TCAT on hassmic's BLE (ble.c's GATT server, as Improv).
      The largest; last.
- [x] **3.8 What Home Assistant reads (2026-11-27).**  Home Assistant's OTBR integration (python-otbr-api 3.0.0, the
      version HA pins) against the Echo's otbr-agent on gprcp, every call HA makes: coprocessor version ("OPENTHREAD/
      openthread-27ded13; GP712; gprcp"), extended address, border agent id, create/get the active dataset, enable,
      the pending dataset after set_channel, factory reset (DELETE /node; HA's fallback delete_active_dataset gets a
      405 from upstream's REST, never asked while factory reset works).  /diagnostics: 404 (upstream's REST at this
      pin; HA does not ask).  mDNS: `_meshcop._udp` with the border agent's port 28937 while active (49152, its
      placeholder, while not); a border router's record outlives a factory reset or a kill (its new extended address
      is a new name) until its TTL: Home Assistant may list a stale one for that long.

Phase 4, Zigbee with the new radio program:
- [ ] 4.1 Green Power bidirectional commissioning: the commissioning reply in the GPD's receive window (gprcp's
      timed transmit).
- [ ] 4.2 zigbeed's open items above (manufacturers' devices, a backup of another coordinator).

Phase 5, real devices and time: a Matter-over-Thread device commissioned through Home Assistant, a CSL device
(Phase 2), the Echo beside another border router (Home Assistant's ZBT-1, an Apple TV), a week of each.

Phase 6, the words: docs/re-thread.md (the driver's RPC), GUIDE, CHANGELOG, SECURITY (NAT64's forwarding,
TREL's port, ePSKc).

Risks, in order: the public library and Amazon's driver differ in version (Phase 1 on our own RPC client); CSL's
timing through Linux and the RPC (Phase 2.3 may end with CSL off); kernel features NAT64 or the backbone router need
(IPv6 multicast routing, NAT); Qorvo's EULA.

## Brownie port — 2026-12-06

See `devices/brownie/README.md`.  The Echo Dot 4 (B7W64E, the Kids Edition the same), worked out from the firmware
alone (`update-kindle-brownie_mt8512_nand-NS6575_user_8349_0013323246980.bin`, payload unpacked with
tools/payload_dump.py, the SquashFS with unsquashfs, boot.img's FIT and its 14 device trees): no Dot 4 has run the
port.  Since then gamer-firebreak's route has rooted one Echo Dot 4, a stage at a time, and its command, run from that
Echo's TWRP with the layer, has put the port on it; then `stock` and the whole command from stock ran on it, and the
port was set up there: all at the end of this section.

What the firmware shows: laser's platform with cannoli's storage.  MT8512, kernel 4.9.77+ (its zImage a gzip stream,
IKCONFIG in it: MODVERSIONS, OVERLAY_FS=y, UBIFS, SQUASHFS), the MT7663 behind btmtksdio v0.0.1.13 and
`wlan_mt76x3_sdio`; `libmixerAPI.so` and `libpryon.so` byte-identical to laser's and cannoli's, the mixer daemon,
`libasp.so` and PuffinApp builds of their own (`devices/brownie/probe.md5`); `fstab.mt8512` cannoli's but the names
(NAND, UBI, a SquashFS system as root, A/B), U-Boot 2019.04 as a FIT with `hashed-nodes`: cannoli's route
(gamer-firebreak, `INSTALL=cannoli-ubi`, the layer).  Every service of cannoli's device.conf is in brownie's init files.

- [x] **Builds.**  `make DEVICE=brownie all`; with `STUBS=1` every binary byte-identical (`devices/brownie/stubs`,
      tools/mkstubs.sh).  Wi-Fi motion's module (`hassmic_rcpi4m.ko`, laser's `HM_KALLSYMS` way): the driver is
      laser's; `devices/brownie/kconfig` its IKCONFIG with LOCALVERSION "+", no stack protector and no trusted keys
      (kernel.org's tree has no Amazon keys), vermagic `4.9.77+ SMP preempt mod_unload modversions ARMv7 p2v8` as the
      stock modules'; `devices/brownie/Module.symvers` by `tools/kcrc.py --check` over every stock module and the
      boot image: laser's CRCs but `kallsyms_lookup_name` EXPORT_SYMBOL_GPL; every CRC the module carries is the
      kernel's.
- [x] **The layer for any model gamer-firebreak roots.**  `device.conf` `LAYER=1` (cannoli, cheesecake, brownie, laser); `scripts/overlay.py`
      takes the model from the bundle's device.conf (PRODUCT, and LAYER=1 there) and packs
      `devices/<codename>/sepolicy.rules` as `<codename>.rules`; CI builds and publishes
      `hassmic-<codename>-overlay.zip` for each, `scripts/content-id.sh` hashes the layer where there is one;
      `tests/overlay_test.py` packs a brownie bundle and laser's, and refuses one without device.conf or LAYER=1 and an
      unknown product.
- [x] **The light ring on three drivers.**  The MP device tree has lp5036@31, is31fl3246@31 and aw21036@36, all
      disabled: U-Boot enables the one the board has.  libacehal_led.so (`findLedDrvName`) takes the first of
      led_mute_ring_config.json's `led_driver` list whose `ledmod_0/color` exists and writes "%d %d %d" per LED, as
      laser's; `rgbTable` is per driver there.  `board.ring_led_chips` (the list, in stock's order) with a `%s` in
      `ring_led_color`; ringlive.c `ringlive_chip` finds the one there, `ringlive_table` takes that driver's table
      (`make unit-ringlive`).  No ledhven.
- [x] **Calls from the firmware.**  The kernel's DAPM table (mt8512-afe-pcm, read out of the Image): DL6 -> I00/I01
      -> O00/O01 -> PCM1 Playback, PCM1 Capture -> I02/I03 -> O02/O03 -> UL5, the machine driver's "HFP Out"/"HFP
      In" on PCM1: cannoli's.  Stock's own calls record micHfp (libpjmedia-audiodev.so cannoli's).
- [x] **Checked on the PC.**  The stock wake word: brownie's `pryon_test` under qemu-arm against its
      own en-US ALEXA model (every file laser's byte for byte) took testdata/alexa_espeak.raw as Accept, 0.937 of
      0.923, as on donut.  The light ring's set: `hassmic -G` (the host build with brownie's board.c) on brownie's
      /system/etc made 2422 files (9.6 MB, into the overlay's upper folder on /data) and the layer config; its
      led-resources are text animations of 12 LEDs (206 files; laser's are 24).  The MAX98396's "Speaker Volume A":
      the kernel's TLV in the Image, DB_RANGE 0..0x11, DB_SCALE 400/100 (+4..+21 dB, 1 dB a step), cannoli's.
- [x] **The USB pads, from a photo of a board.**  The owner's photo with the base off and the pads the
      owner named: GND on TM92, D- (white) on TM49, D+ (green) on TM48, the right column of six round pads between the two
      screws, above the amplifier (AR1); `docs/img/src/brownie-pads.typ` traced from it, the README's step 1.  Which
      pad is which name is read off the photo (the stack of three names beside the right column, TM92's pad the one
      of it without a cleared ring).  Wired since: an Echo Dot 4 answered on these pads, its boot loader caught by
      gamer-firebreak's own listener, and was rooted through them.  `TM91`, a pad of the left column, carries 12 V: the
      README says to tape over it first.
- [x] **The second amplifier.**  The photographed board has the TAS5805M (TI's logo and "5805" on AR1): vendor
      mixer_paths.xml's "speaker-ti" sets "Master TAS5805m Playback Volume A" 110, one channel.  `speaker_gain_alt`
      as cronos': stock 110, 0.5 dB a step assumed, to 118 (+4 dB) until heard; spkgain.c takes whichever control
      card 0 has.  The control's range is not in a table of the Image (Amazon's driver; athena measured 0..158).
- [x] **Read off a Dot 4.**  One Echo Dot 4, on Fire OS 8149 as it came, its boot loader reached over the pads and
      rooted by gamer-firebreak's route a stage at a time, through gamer-firebreak's own functions (TWRP from slot B, the backup,
      the policy tool and the UBI helper in that TWRP, the rooted image built and read back by the Echo's kernel, slot
      A written and read back, rooted Fire OS booted).  `devices/brownie/README.md`, "What a Dot 4 showed", has the
      table: a DVT/PVT board (`Amazon Brownie DVT/PVT`, fdt-12, the tree gamer-firebreak's recovery boots), not the MP tree
      this port was read from, and every path board.c names is there: the mute switch's state, /dev/stpbt,
      /proc/idme/bt_mac_addr, the wake word's manifest, the light sensor as iio:device1 with calibrated_lux, the
      twelve lp5036 color files, /system/etc/led_mute_ring_config.json, 70 earcon files, DL6's and UL5's PCM devices.
      A TAS5805M at 2c, the control at 110, no max98396 node; an LP5036 at 31; a tsl2572; three murata,ncp03wf104
      thermistors with the tree's three ti,tmp108 nodes disabled (thermal_type mtktscpu is the SoC's zone either
      way); gpio-keys with volume up, volume down and KEY_HELP, gpio-privacy-state and -button; wlan_mt76x3_sdio and
      btmtksdio loaded, /system/bin/btmanagerd; /proc/mtd: brhgptlk_0..3 of 0x40000 each with reserve_0..2 between,
      then ubi0 of 0x1fac0000; USB 0e8d:2000 (the boot loader, after power-on and not for long), 1949:02b0 (the
      loader in the RAM), 18d1:d001 (TWRP), 1949:02b8 (rooted Fire OS).  With volume up held from before power-on
      the rooted boot loader's hook started TWRP, whose ring fills in TWRP's orange; with it up, rooted Fire OS; out
      of that TWRP, rooted Fire OS again.  Not read: the TEE volumes, left 8149's.
- [x] **The image fits, on the PC.**  The stock `system_a` volume is 124,944,384 bytes, the stock image all of it;
      gamer-firebreak's rooted image without a port is 114,307,072.  That tree with this port's layer (76 files, 6,816,079
      bytes) applied by gamer-firebreak's own overlay code and written by its own SquashFS writer: 118,775,808 bytes,
      6,168,576 inside the volume, with the policy as the Echo runs it (the root rules; the port's own rules weigh
      kilobytes, as the root rules do: 12,288 in the image).  The rooted image read and written back unchanged came
      out alike.  No Dot involved.
- [x] **On a Dot: put there by the command.**  The layer as the README builds it (`DEVICE=brownie STUBS=1 make all`,
      `scripts/bundle.sh secrets/update.key`, `scripts/overlay.py pack`: 76 files, 6,849,461 bytes, the owner's update
      key).  On a Dot in rooted Fire OS `firebreak unlock --device brownie --overlay` says it is rooted and writes
      nothing.  With the Dot in TWRP (Volume Up held at power-on) the command carries out the second half: it found the
      backup of the run through `stage_root` and validated it; `magiskpolicy` patched the policy in recovery with
      gamer-firebreak's root rules and the layer's four steps (rules, mirror, rules, mirror), dropping none; the image with the
      layer 118,788,096 bytes; `system_a`, `boot_a` and `uboot_a` written and each read back; `select-a` started in the
      loader (the boot loader 23 s into its listening); rooted Fire OS with the port starting.  Two runs: the first
      wrote all three and stopped at the listening (no power cycle came in its three minutes), the second, from TWRP
      again, wrote them again and went on.  First boot, read over adb: `/system` an OverlayFS over
      `/data/hassmic-system` (upper `etc/`, 2424 files: the ring's set); `hassmic.storage.ready` 1; `hassmic` in
      `u:r:hassmic:s0`, SELinux enforcing, with `plugrun` beside it; `hassmic_fw` running; `puffin` stopped;
      `audio_mixer.init` true; ledcontroller listing the `hassmic_*` animations; AIPC clients (`ace_coex_metric`,
      `amakit_server`) at hassmic as Puffin's server; sockets 26053, 28928, 28929, 28931; `/api/hello` "Echo Dot 4
      (brownie)", version 2026.12.06.113342, `/api/state` wanting the action button's login; `calibrated_lux` 210;
      no dropbox entry; `hassmic` about a third of a core, load average about 7.  Denials: `dbus-daemon`'s `search`
      of hassmic's /proc entries (106), `wpa_cli` in `firewall` denied `unlink` of its control socket (1); one
      `aipc_unlink: 700: real_path is (null)` at the start.  wlan0 down: not set up.
- [x] **On a Dot: `stock`, the whole command from stock, set up.**  `firebreak stock --device brownie` put Amazon's
      8349 back on the Echo, which came up in stock Fire OS.  From that stock Echo `firebreak unlock --device brownie
      --overlay` ran in one go: TWRP to slot B through the boot loader's window, the backup, the image with the layer,
      slot A written and selected, rooted Fire OS with the port running.  The recovery came from gamer-firebreak's cache (a
      build of twrp_device_amazon_brownie on that PC), not from its download: that tree has released none, and
      gamer-firebreak's pin for it is empty.  Then, from boot.log: Improv over BLE from a phone, Wi-Fi joined, Home Assistant connected plaintext and set the Noise key, then encrypted (`setup: Home
      Assistant took this Echo on`), clock and time zone from Home Assistant, Sendspin paired with Music Assistant
      (`player role active (paired)`), the arbitration network of three other Echos joined (each key confirmed by
      Home Assistant's tag scan), rollback's `reached from the network`.  Over adb: SELinux enforcing,
      `calibrated_lux` 216, `mtktscpu` among eleven thermal zones, `speaker gain: "Master TAS5805m Playback Volume A"
      0..118, stock 110`; `hassmic` 11 to 34 % of a core while idle (`top`), compare with laser.  Once at the start
      `capture: a block took 133 ms`; whisper without its model (DAVS not tried here).
- [x] **On a Dot: Sendspin's output latency** (2026-12-06, the latency station, the count followed, 70 counted, 6 runs
      x 30 chirps at 10 and 20 cm, 22 C, 70 s of stream first): -23.44 ms early, run medians -22.56..-23.66 (10 cm
      -22.56/-23.66/-23.64, 20 cm -23.51/-23.39/-22.76), std 0.07-0.11 a run; brownie's music_latency_ms 47.  A
      session before it with 30 s of stream first: each run slid from -35 to -24 ms, an exponential of tau 19-21 s
      (rms 0.02-0.08 ms): mixsteer's glide onto the count, still under way at the first chirp (~-14 ms of it left).
- [x] **Guided setup** (PR #456, 2026-12-25 to 28): `devices/brownie/setup.sh` on `scripts/lib/firebreak.sh`, the steps it
      shares with cannoli's, and one of its own, `unlock --check` (the wires tried, nothing written).  Its first
      version, with the same order of steps, a pinned gamer-firebreak (73b402c) and the layer packed on the PC from the
      release's signed bundle (byte-identical to the published one, 2026.12.25.032604), installed two Echo Dot 4s:
      the author's, from Arch Linux, and one other person's (reported on the PR).  `make unit-setup_firebreak`.  Not
      yet on a Dot in the shared form: the published layer fetched, a layer built here, the Wi-Fi typed on the PC.
- [x] **On that second Dot: voice** (2026-12-26, read from Home Assistant).  "Alexa" from another Echo in the same room:
      heard with nothing playing and over a radio stream at volume 30 (one try each), question transcribed, reply
      played.  Seven spoken requests in Spanish over two days transcribed and handled.  Announcement, volume, equalizer, ring light, the
      microphones' switch entity and Music Assistant playback taken and reported back; no disconnect from Home Assistant in the 20 h read.
- [x] **On a Dot: the basic functions** tried by the maintainer and working (reported 2026-12-28).
- [ ] **On a Dot.**  The wake word from across a room and over loud music, the live ring on the driver fitted, Wi-Fi motion loaded, push updates, adb over Wi-Fi, the rollback, Amazon
      downloads.  Then the volume curve on a MAX98396 board (board_vol_brownie's unit has the TAS5805M), the speaker gain's ceiling by ear on both amplifiers, the call channels and
      mSBC (cannoli's taken), Bluetooth audio, the recovery's download.

## Cheesecake port — 2026-12-07

See `devices/cheesecake/README.md`.  The Echo Dot 5 with clock (C4E8S3): cannoli's platform, storage and boot chain
(`INSTALL=cannoli-ubi`, the layer) on Fire OS 8888, with a display of 107 dots on three LED driver chips.

- [x] **On a clock Dot** (2026-12-07): voice, Home Assistant, the settings page, push updates, adb over Wi-Fi, the
      display mapped dot by dot and drawn by `display.c`.  Two more owners report it running (PR #322).
- [ ] **The released layer** (`hassmic-cheesecake-overlay.zip`) put on a clock Dot by `firebreak unlock --device cheesecake
      --overlay`.
- [ ] **Guided setup** (2026-12-30): `devices/cheesecake/setup.sh` on `scripts/lib/firebreak.sh`, with the 12 V warning
      ahead of the wiring, `unlock --check` before the unlock (`step_check`, the library's now, brownie's before) and the
      one-way upgrade of the launch firmware named before gamer-firebreak asks for it (`UNLOCK_NOTES`).  Checked with
      stand-ins only (`make unit-setup_firebreak`).  Not yet: any run on a Dot; `--check` has run on no cheesecake.
- [ ] **Not measured:** the volume curve (the Dot 2's stands in), Sendspin's latency (cannoli's value), Wi-Fi motion's
      module loaded on the Echo.
- [x] **The other two LED drivers** (2026-12-26, from the firmware): `board.display_chips` lists LP5036, IS31FL3246 and
      AW21036 as stock's `led_display_config.json` does, display.c takes the one that is there, main.sh `display_frame`
      gives its files.  The device trees' `frame-channel-map` of frame_0..2 is the same for all three, so one map does.
      The level goes by stock's table (133 steps per driver and cover colour: frame value, brightness, global), where
      display.c wrote 255 into the frame, a linear brightness and no global value before: at the top a Glacier
      AW21036 now gets 175 of 255 a dot, stock's most.  Auto kept the light it had (15 % in the dark = level 61) until stock's curve, below.
      Also: the timers read under core_lock, nothing locked over a fade, a failed write and another's writing written
      again, displayd stopped only once hassmic has the files.  `make unit-display`.
- [ ] **On clock Dots:** the time zone taken while running, by `tzset()` each second (jwtue's fix set TZ in the process and was
      tried there; bionic's tzset reads persist.sys.timezone again when it changed, from the disassembly); the display on an LP5036 and on an IS31FL3246; stock's look (below); on the AW21036 whether the look every 5 s for another's writing ever finds one while displayd is
      down ("something else wrote it" in the log once after the start is
      displayd's own; "still written over" is not).
- [x] **Another owner's clock Dots on this version** (2026-12-26, PR #322; which LED driver was not said): the time zone
      found by itself, timers under and over an hour, the ringing, `clock_show` with text and every icon.  A photo of the
      board: the nine pads as cannoli's, traced as `docs/img/src/cheesecake-pads.typ`.  A wrong time showed
      after a restart until the Echo was further up: now dashes until `clock_synced()` and a zone
      is set (30 s at most).  The Dots' init.puffin.rc empties persist.sys.timezone at every boot: `clock_zone_restore` hands
      root the last one at the start, on every model.  Not tried on an Echo.
- [x] **Auto brightness was much too bright in the dark** (same report; about 30 % asked for): the curve was the port
      author's guess.  Now stock's, over a floor of the owner's (`clock_darkest`, 30; the look not tried on an Echo), from `displayd` (BrightnessManager, 0x3cf00 and 0x3d5c8): step =
      ln(lux / 5) / (0.053 - 0.0002 x slider), cut to 0..132, the slider 50 until set (0.043); lux from the same HAL,
      through a low pass that settles in 3 s.  In % of the table, stock (slider 50) against the guess: 5 lux and less 0 / 79 (61 at
      0 lux), 10 lux 12 / 84, 50 lux 40 / 92, 100 lux 52 / 95, 300 lux 72 / 100; all of it from about 1500 lux.  With
      auto off the slider is the step itself, x 1.32.
- [x] **That version on the same owner's clock Dot** (AW21036, cover colour 2, 2026-12-26): dashes 45 s after plugging in, the
      right time at 65 s; 30 % a good darkest level; less bright than before in a bright room, fine to that owner.  The case's screws
      are T6, not cannoli's T8.
- [x] **The time and timers as stock draws them** (2026-12-27; the owner above saw the other font; from `displayd` and
      its files, not tried on an Echo): the font is `/system/etc/LEDSegmentConfig.json`, digits four dots wide (the "1" three); the colon in
      the middle column, digits outward from it a column apart; the hour's 0 only in the 24-hour clock.  Timers: a countdown is
      scheduled for the last 3599999 ms (0x254d6), drawn as minutes and seconds with two digits each (0x27554); no hours
      anywhere, so `1h23` is gone.  The dot of LED 105 (`TimerIndicator`) is lit while a timer is counted, 106 is the alarms'.  Both were
      the port's PM and AM: gone, stock has none.  Ringing: `00:00` as an animation without an end (0x27984, times at
      0x117ee8): 416 ms lit, 617 fading out, 83 dark, 333 fading in, the fades linear in steps of 33 ms (`blendLocked`,
      0x3fa20); on the digits' group alone (DisplayConfig.json), the timer's dot stays lit, a ringing timer counts until
      its DeleteAlert.  `clock_show` text in the same font where it fits, else the
      narrow one (`21.5°C`: 24 columns of 21).
- [ ] **Stock's thermal limit** of the display (step 119 or 110 of 132 while the Echo is hot) is not done.

## The reset by the button switched off (issue #429, 2026-12-25)

- [x] Setting `button_reset` (on; not on the Shows): buttons.c gives no hold stages with it off.  Amazon's 21 s reset:
      acebuttond (which must stay, the mixer's mute state) sends `holdFr` on com.doppler.buttond; `factory-reset` or,
      after its handoff, the NEO app com.amazon.factory_reset.neo starts `fr_service`, which wipes /data in the
      recovery.  Read on three Echos over adb: `factory-reset` "stopped" on all of them (handed over; Dot 3 up 30 days,
      Dot 4, Echo 4), `neo-init` and `neo-coordinator` running on the Dot 3 only (the others' CLOUD_SERVICES stop them).
      So main.sh `stock_reset` stops device.conf `STOCK_RESET_SERVICES`, on donut and biscuit the neo services too
      (a second line there: the app also needs `dacd`, which ALEXA_SERVICES stop on every model).  Not with
      `MODE=stock-online`: Alexa runs then, hassmic and its settings do not.
- [x] The block run on the Dot 3 (its mksh): both neo services stopped, still stopped after 60 s, hassmic and the mixer
      as before.  (They were started again with the setting on; since the second review they are not, below.)
- [x] An independent review: `pkill -KILL` is no option of the Echos' toybox (usage, nothing killed; hidden by a
      2>/dev/null), `-l KILL` is: on the Dot 3 a process of user factory_reset survived the first and ended with the
      second.  Switched on during a hold past 10 s, warning and reset came at once: such a hold has no stages now.
      A second review, of that: such a hold went on to 21 s with Amazon's services started again by the same switch.
      They stay stopped until the next boot now.
- [x] On a Dot 2 with the setting off, the button held by hand, twice: once with all three services just stopped by
      the switch, once 58 s after a power cycle (stopped at 17 s).  The second, from logcat: acebuttond sent `hold` at 5 s
      and `holdFr` at 21 s, let go after ~32 s; no warning, no reset, no reboot, `fr_service` never started.
- [ ] Whether anything on donut or biscuit misses the neo services over days.

## The clock corrected while hassmic runs (2026-12-26)

- [x] Lengths of time measured by the time of day.  A condition from PTHREAD_COND_INITIALIZER waits until a time of day:
      bionic of 7.1.2 and 9 (pthread_cond.cpp, bionic_futex.h) hands FUTEX_WAIT_BITSET the absolute time with
      FUTEX_CLOCK_REALTIME, as glibc does.  Put back meanwhile, the wait lasts that much longer; put forward, it is over at
      once.  Now by CLOCK_MONOTONIC (monocond.h) in a2dp, audio_android, btout, davs, ledq, mass, plugin, plugin_fetch,
      ringlive, ring_band, screen, sendspin, update and wakeclip.  The same for lengths counted with time(): main.c's 30 s
      for a request, the light sensor's 5 min (proto_esphome), mass.c's session length, davs.c's login code.
      And in two tools: slplay's 2 s for the player, the length of hciscan's scan.
      Left by the time of day: Amazon's token on the flash (davs), the day of detailed logging (settings.c, which
      minds both clocks), the plugin index's serials, the wake clips' age, the timers' end told to Home Assistant.
- [x] Seen on the PC, before and after (tests/clockstep.c, `fake_clock_step.py`).  Back by 20 min: the live ring's
      animation and the Show's band stand still, Music Assistant is not tried again.  Back by a year: no look for updates
      in 75 s, now after its 60 s (by hand, not in the test).  Forward by an hour: "pipeline timeout" 1 s into a request.
      Existing tests with the clock put back by 20 min every 4 s: ring-live and screen-words fail before, pass now; put
      forward as often: end-of-request.
- [x] By reading only: audio_android (forward: "player does not consume", a sound cut off), btout (a route that failed
      tried again late), a2dp and sendspin (the output closed late), davs (a login code run out at once), plugin's waits.
- [ ] On an Echo: none of it tried.

## Plugins switched off and on again quickly are no crash (2026-12-28)

- [x] Found while reviewing PR #471.  `launcher_message` judged a stop when the process was gone: wanted and with a
      reason = a crash.  Plugins (or community plugins, or the plugin's own switch) off and on again before that made it
      wanted with "switched off" as the reason: a crash counted, the start 1 s late, and five times in ten minutes
      switched a healthy plugin off.  Its own switch reset the count at each turn and so never got to five.  Now `stop`
      decides it (`fault`).  In `make unit-plugin_broker`, each way six times, and what the plugin did itself still counts.
- [ ] On an Echo: not tried.

## The press that ends a ring lets no browser in (PR #469, 2026-12-27)

- [x] `on_action` offered every press to `web_approve` first: a login armed beside a ringing timer or a call was approved
      by the press on the ring, and the ring went on.  Now such a press serves no wait (`press_ends`), and the login ends
      as "busy"; an approved browser's wait stays armed.
- [x] A ring or a call that ends without a press.  Looked at only in the instant of the press, a login asked for during
      the ring was approved by a press 0.3 s after the timer was cancelled (PC build).  Now the end of the ring or the
      call ends that login (`web_rang`), and a press up to 2 s after it (`RANG_MS`) still approves no login: with
      `multi_press` on a single press is told 450 ms late.  An approved browser's wait gets that late press: kept from it
      too, a plugin's install right after a Drop In ignored the button (`fake_plugins_sync.py`, CI).  In `tests/fake_ha_timer_sound.py`.
- [ ] On an Echo: not tried.

## A timer that ends during an answer (PR #485, 2026-12-28)

- [x] The ring time ran from the timer's end while its sound waited for the answer: with a ring time shorter than the rest
      of the answer nobody heard it.  It now begins with the first sound (`ring_heard`).
- [x] Home Assistant's media is SPEAKING too, so a ring waited for the end of a radio stream, and with the above it would
      have come then, however late.  The ring now waits only for a request, a reply or an announcement (`run_open`, what
      `duck.c` goes by) and sounds over media.  In `tests/fake_ha_esphome_timers.py`.
- [ ] On an Echo: not tried, the ring over `play_media` (the mixer's Earcon stream beside the TTS stream) neither.

## Setup on Windows with Python before 3.13 (2026-12-28, #474)

- [x] The Dot 2's release bundle had passed the signature check when unpacking stopped at the first file.
      Windows has `os.fchmod` only from Python 3.13 on.  Where it is missing, `scripts/otatool.py` sets the mode by
      name.  `tests/otatool_test.sh` installs the C tool's bundle with and without `os.fchmod`.

## Setup without unzip (2026-12-28, #474)

- [x] With the release build the Dot 2, Dot 3, Echo 2 and Echo Input needed `unzip` for one file only, magiskpolicy out of
      Magisk's APK (`magiskpolicy_get`).  `scripts/zipmember.py` reads it now, from a file as from a server: out of the real
      APK byte for byte the pinned one, and the Shows' adbd over HTTP as before.  `make unit-setup_space` has an `unzip`
      that only fails.
- [ ] On Windows: not tried.

## Announcements and media in FLAC (PR #281, 2026-12-29)

- [x] `play_flac` (`proto_esphome.c`): dr_flac on the socket, forward only, one or two channels, seek tables passed over.
      dr_flac asks again after a short read: past the read limit a reply whose rest came late played whole and then
      whole again at `TTS_END`, so the first end or failed read ends the stream (`ended`; `fake_ha_esphome.py`, the
      rest late and never).
- [x] On an Echo Dot 2 (biscuit, trial build, `play_media` over its API): the build before refused FLAC.  Now 4 s in
      44.1 kHz stereo, 24 bit, with a cover and a seek table, behind an ID3 tag: 4.2 s each; paced in real time 4.6 s;
      a stop within 0.1 s; six channels refused; a stall ends after one limit of 15 s and the next file plays.
- [x] Voice Alarms' own streams (hass_alarm's `stream_builtin` and `stream_ffmpeg`, 15 s each, paced and ramped, sent
      from the PC) on that Dot, listened to: both fine, the compressed one too.
- [ ] On an Echo: an announcement through Home Assistant and a streamed reply in FLAC not tried.
- [x] A FLAC that ends inside its metadata was reported as played, with nothing heard (dr_flac opens it all the same):
      an end by the time it is open is a failure now (`fake_ha_esphome.py`, cut inside its seek table).  Playback still
      begins at the header, not at the first samples: a reply stalled between the two was lost, as an MP3's is.
- [x] A streamed reply whose fetch failed before its audio began (no answer, a 404, an MP3 stalled ahead of its first
      frame, a FLAC inside its metadata) was not fetched again at `TTS_END`: `tts_expected` stayed set for a job that
      never began.  `media_thread` clears it (`fake_ha_esphome.py`, `/headstall.mp3` and a 404 with nothing played since).
      "<wake word>, stop" during such a wait plays nothing: the wake word cancels the fetch (tested; Pryon reports
      "stop" only behind the wake word, so the PC's bare SIGHUP there is no case of an Echo's).  In the second fetch it
      did not: the failed one had left the Echo idle, so the wake word opened a run beside it and the old reply played
      into that.  `EV_TTS_END` puts it back to THINKING (local wake word only; `-w remote` not tried).
- [ ] The same where `TTS_END` came before the fetch failed: nothing asks again, whatever the format.
- [ ] A reply refused as busy is lost if the media it waited for is stopped before its audio (`media_stop_early` leaves
      `tts_expected` set).
- [ ] A reply fails, a new wake word opens a run, then the old run's `TTS_END` comes: the old reply plays into the new run
      (on the PC; whether Home Assistant still sends it then is not known).

## The settings' list read while it is made (2026-12-29)

Found in the review of PR #488. `settings.c` kept the list of the settings this Echo has in one array, filled in place
at the first look and again whenever the Show's adaptive colour came or went (athena only; the other models:
the first look alone). `align_ahead` (the capture thread), `live_names_check`, `core_plugin_event` and `sync_judge` ask
it without `core_lock`: a setting that is on could read as off meanwhile, and `state_json`'s walk could meet a row that
was gone, a NULL it did not expect. Never seen on an Echo. Now every asker gets a copy of a finished list.
`make unit-settings_index` on a PC, four threads and the colour coming and going 1000 times: the old code missed a
setting that is there at 4-7 % of the looks, the new one at none.

## The ring while Home Assistant is away (2026-12-30, discussion #498)

- [x] Setting `offline_ring` (off, exported, page only): stock's `anim_start_error_looping` after 60 s without a voice
      assistant link (`main.c` `offline_tick`, every 200 ms; `HASSMIC_OFFLINE_MS` for tests).  In the firmware and the
      layer config of all eight models with an LED ring or LED unpacked here; stock's `uxconfig.json` (donut) plays it with the
      "cannot connect" prompt.  Three red pulses in 2.3 s, 0x28 to 0xFF, never dark.
- [x] Taken off before any other pattern of the Echo's own and put back after it (`led()`, `led_mu`): the layers would
      mix.  Slot `offline`, last in both `ring_slots`; the band draws it (`P_OFFLINE`), the face has its words, neither
      wakes the screen or holds off its clock.
- [ ] Not seen on an Echo yet, neither a ring nor a Show.  On a Show also measure the band's CPU time: it draws at 60
      frames a second for the whole outage, with the screen dark too (as `setup-mode` does).
- [ ] `tests/fake_ha_offline_ring.py` does not cover Home Assistant's light coming back, a design in the slot, or
      Wyoming (tried by hand in review, they work).

## A phone plugin's answer dropped by the kernel (2026-12-31, issue #508)

- [x] Cause: `nf_conntrack_sip`, assigned by the kernel itself to flows to UDP 5060 (`nf_conntrack_helper` 1, the default
      of 3.18 and 4.4).  A REGISTER makes an expectation for the Echo's SIP port; a message with SDP makes two, for the audio
      port rounded down to an even one and the next.  The SIP plugin's ports are 28940 and 28941
      (where no other plugin took them first): the same port twice, `-EBUSY`, `NF_DROP`, `send` answers EPERM.  On a
      Dot 2 with plain datagrams (REGISTER, then INVITE with SDP; helper 1):

      | SIP port | Audio port | To port | INVITE |
      |---|---|---|---|
      | 45060 | 45061 | 5060 | EPERM |
      | 45100 | 45101 | 5060 | EPERM |
      | 45070 | 45072 | 5060 | sent |
      | 45081 | 45082 | 5060 | sent |
      | 45090 | 45091 | 5062 | sent |

- [x] `lockdown.sh` `helper_off`: the switch written 0 before the rules are loaded and looked at every 5 s; not in
      stock-online mode.  By the kernel images: the SIP helper is in the Dot 2, Echo 2, Echo Show 5 (both) and
      Echo Show 8 (1st gen); the Shows run 4.9, where the switch is 0 by default (not looked at on one).  None in the
      Dot 3's, Echo Input's, Dot 4's, Echo 4's or Echo Show 8's (2nd gen); the Dot 5s' configurations have it off.
      The function run on the Dot 2: 1 became 0, the refused pair of ports then sent on a new connection, and stayed
      refused on the one from before: hence the restart after the update.
- [ ] A real call on a Dot 2 with this version (the reporter's worked with the switch 0 by hand).

## One hassmic at a time (2026-12-31, issue #507)

- [x] The report (a Dot 2): four hassmic processes, one started as `hassmic -V` to see the version, one `-P wyoming` beside
      the configured ESPHome, one a zombie with a thread stuck in the kernel; "micAsr delivers nothing (status 112),
      reopening" for hours, ports "cannot listen yet".  The mixer feeds micAsr to one client only.
- [x] `instance.c`: a record lock on `state/running`, taken before anything else is touched; the second waits 5 s for one
      that is ending, then ends with 75, which `main.sh` tries again every 10 s and does not count as a fast exit (five of
      those put an update back).  A holder that ended but is stuck in the kernel is passed over: root's `main.sh` finds it (`hm_look`), since `/proc` is
      mounted `hidepid=2` and hides it from hassmic.  hassmic refuses to run as root.  `--version`.
- [x] On an Echo Dot 2 (2026-12-31): `-V` as root refused (2), as the daemon's user refused (75, naming the pid); the
      satellite back after a `kill -9`; a made-up zombie that kept the lock (its files shared with a task that lived on):
      the first start refused, `hm_look` named it, the next one passed it over and its self test passed, 26 s after the
      service's start.
- [ ] Why the reporter's first process got stuck: open, a log from a clean boot was asked for.

## A page for each installed plugin (2026-12-31)

- [x] The arrow beside Plugins opens the list from this Echo's `/api/plugins`. A link there and the summary on
      Plugins open `#/plugins/installed/<id>`. A changing sensor leaves the menu in place.
      Copy plugins and its checks of other Echos stay on the overview.
- [x] The page uses separate cards for settings, files, actions, readings and permissions. A voice name with both
      page actions has them beside it. Incomplete groups keep their ordinary rows. The plugin supplies text and
      values through the same API. Status messages, including enrollment progress, stay in the plugin's words.
- [x] `make unit-web_plugin_nav` checks links, bookmarks, grouping and fallback. Chrome on the PC
      with simulated plugins at desktop and phone widths: opening a bookmark before the list arrived, the arrow,
      the summary and its switch, Back, focus during a refresh and removal of the selected plugin.
- [x] Review (2027-01-02), in Firefox with simulated plugins: a summary says why a plugin that is switched on does not
      run (`plgNotice`; waiting, held back, refused and unreadable ones said nothing), each voice's ⓘ opens alone, the
      tab has the plugin's name, the keyboard's focus stays over a redraw, and after a switch, an action
      or a saved name.
- [ ] Voice profiles with a released plugin: Speaker ID 0.4.0, the newest listed, has no `enroll_N`.
- [ ] Not tried on an Echo.

## The note as the Sendspin player's name (issue #514, PR #524, 2027-01-02)

- [x] `web_sendspin_name`: the note, else the fixed name, in `client/hello` and the `_sendspin._tcp` TXT record; no
      setting of its own (the note is in the unsigned hello already).  ESPHome's and Drop In's names stay.
- [x] A change reaches a connected server by `client/goodbye restart`, after which it dials back.  Each session keeps the
      name its hello carried (`hello_name`, `name_check`): one between its hello and the activate, or pairing, is asked
      again once that is over.
- [x] The service file is one for every service, so the note must not break it.  Escaped it takes up to 480 bytes: with a
      512 byte buffer 70 quotes cut the XML inside a tag.  Bytes that are no UTF-8 are left out of a note
      (`note_clean`).  One writer of the file at a time (`mdns_refresh`), and `have_key` never 0 while the key is read.
- [x] A note changed in the moment before a server starts to pair cuts that attempt off: the Echo cannot tell such a server
      from one that waits, and aiosendspin 10.2.1 and 14.0.0 do not dial back then (9.1.1 does).  So a server
      sent away for a new name is expected (`server_known`): gone for 30 s, the mDNS records are announced anew.  The pairing is to be started again.
- [x] Changed while music plays (the PC build, 4 runs each against 9.1.1, 10.2.1 and 14.0.0): the player back with its role
      after 2.3 s, in 2 of the 12 runs 4.3 s, and the stream goes on.
- [x] `tests/fake_ma_sendspin.py` `note_name`, `note_gone` against aiosendspin 9.1.1, 10.2.1 and 14.0.0; `tests/fake_web.py`.
- [ ] Not tried on an Echo with Music Assistant.

## Media sent while the Echo listens waits (issues #510, #519, 2027-01-02)

- [x] #510: `media_start` called `core_pipeline_finish()` on any `play_media` or announcement that arrived in LISTENING or
      THINKING. An alarm integration (`ha-alarm-clocks`) replays its chime the moment the media player leaves PLAYING:
      the wake word cut the chime, the replay arrived in LISTENING and killed the run (`listening -> idle`).
- [x] #519 is another order: the `play_media` came before the request began, and its audio began 7 ms after (`media: WAV`,
      `idle -> listening`, `listening -> speaking`). `core_tts_begin` closed the microphone without a word to Home
      Assistant, whose STT_START then put the Echo back to LISTENING with no audio, until the 30 s timeout; that sends
      no stop either, the stream being off already, so Home Assistant's run never ended.
- [x] A `play_media` (music, not `announce`, not a reply) that arrives in LISTENING is held in `media_pending`
      (`proto_esphome.c`), and so is one fetched before whose audio would begin there (`tts_begin`; fetched anew
      afterwards: Home Assistant's ffmpeg proxy serves an address again until it makes the device's next one, so an
      announcement through the proxy in between loses it). The request streams on, the job starts from `tick` once the
      Echo is IDLE, `media_busy` is free and the run has ended at Home Assistant (`ha_run`, 30 s at most: a streamed
      reply whose fetch failed is fetched again at `TTS_END`). Newest wins, also over an older one still fetched;
      dropped on the media player's stop or a link lost. Log: `media: waits for the request to end`.
- [x] Media or an announcement whose fetch fails or is stopped while the Echo listens no longer ends that request
      (`job_finish`), and a reply of an older run still fetched when the next one starts is let go of (`start_run`): its
      audio took the new request's microphone as in #519.
- [x] An announcement ends the request by a cancel, so what Home Assistant still reports of that run does not change the
      state while it plays. Media and announcements while THINKING as before.
- [x] `pipeline timeout` while LISTENING with the microphone closed aborts Home Assistant's run (`proto->cancel`). Not
      while THINKING: its run ends by itself, and an agent slower than 30 s is still spoken.
- [x] "<wake word>, stop" drops media that waits or is still fetched (`proto->media_drop`, `media_waiting_stop`; the
      keyword and a bare transcript), else the alarm's chime began again right after it. Not after a ring or a call the
      "stop" ended, as with music. The action button cancels the request only, the media then plays.
- [x] `tests/fake_ha_esphome_media.py`: each of these (`HASSMIC_PIPELINE_TIMEOUT` shortens the timeout).
- [ ] `-w remote`: media or an announcement that begins while the Echo only streams for the wake word closes that stream
      without telling Home Assistant; the next run is asked for when it ends. As before, not #519 (a local wake word).
- [ ] On an Echo: not tried.
