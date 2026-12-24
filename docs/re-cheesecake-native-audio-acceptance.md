# Cheesecake native audio acceptance

This checklist covers the Cheesecake-only native LIPC path for audiod volume and playback mute, route state and setting, and LASP listening mode and equalizer controls.
It also records the operator checks needed to accept real playback, physical controls, Bluetooth routing, and wake-word arbitration.
The host-side runners referenced below live in the parent workspace under `research/` and are not part of this submodule.

## Existing automated evidence

`make unit-audio-lipc` covers native LIPC reads and writes, event filtering, LASP queue ordering, route formatting and fallback, and EQ payload ownership.
The native volume, playback-mute, OutputDevice, LASP listening-mode, and EQ paths have been exercised through the configured Hassmic identity with the global policy Enforcing.
The 2026-12-19 capture `research/audio-policy-captures/audio-policy-20261219T101709.117817Z/session.json` records 11 audiod events across MainVolume, TTSVolume, and playback Mute changes, followed by baseline restoration.
The one-off Hassmic run `research/audio-policy-captures/hassmic-daemon-20261219T073000Z/device-run.log` recorded external MainVolume adoption in 0.22 seconds and playback-Mute clearing in 0.24 seconds.
These tests establish property and synchronization behavior, but they do not establish that playback is audible after routing or that physical mute engages the privacy latch.
The direct A2DP helper has only tested an idempotent disconnect while the route was already `SPEAKER##`.
The A2DP connect path now uses native LIPC in production, but a real connected-sink transition and playback have not been accepted.
The 2026-12-19 on-device smoke test passed a native disconnect with an unpaired test address and confirmed `SPEAKER##` readback, but it does not prove a connected-sink transition.
That diagnostic helper capture also contains repeated `getattr` AVC denials on a same-domain Unix stream socket; native reads and the setter still succeeded, so confirm production Hassmic's AVCs before changing policy.
The 2026-12-20 isolated LASP capture accepted COMPUTER with fresh LSB metadata, valid arbitration energies, and successful native metadata/getter/stop calls, but `InListeningMode` stayed false, so it did not prove a listening-state clear transition.
The capture used the Cheesecake DSP receiver and also logged an AP `AUDIOALG` zero-frame warning; a stock Puffin positive control is still needed before treating either observation as an API failure.

## Operator test procedure

Run the cases on the 8349 diagnostic or candidate Hassmic image with root ADB available and retain each runner's capture directory.
Start with MainVolume and TTSVolume at 20 or below, playback Mute clear, the physical privacy latch released, and the output route on `SPEAKER##`.
Record the image ID, Hassmic PID and SELinux context, global and Hassmic-domain policy state, starting property values, and any new AVC denials.
Temporarily enable **System › Log › Music and volume in detail** and **System › Log › Requests and wake words in detail** when a case depends on those log lines, then restore both settings.
Record and restore the `separate_volumes` and `even_volume` settings because they change how Hassmic handles external MainVolume writes.
Restore the recorded volume, mute, EQ, route, privacy-latch, service, and policy baselines after each case.

### 1. Native volume and event synchronization

From the workspace root, with Hassmic stopped, run `python3 research/run_cheesecake_audio_policy_probe.py --serial G0922N0632630280 --test-audiod-events` to check native event names, property readback, and restoration.
Review the capture for `MainVolumeChanged`, `TTSVolumeChanged`, and `MuteChanged` from `com.doppler.audiod`.
Then start the candidate Hassmic service and use the physical Volume buttons and Home Assistant once each to confirm ordinary volume control and any available display feedback.
The event probe restores the tested properties and deletes its staged helpers before exit, so its recorded remote helper paths cannot be reused afterward.
The production Hassmic event-reaction test still needs a freshly staged second LIPC client, with `separate_volumes` and `even_volume` both off, to set MainVolume once and TTSVolume once while Hassmic is running.
Confirm MainVolume is adopted and logged as “changed outside” within 500 ms, while TTSVolume is restored to its target, then restore both baselines.
If either separate-volume setting is on, record that configuration and expect external MainVolume to be restored rather than adopted.

### 2. Playback mute and physical privacy mute

With Hassmic stopped, run `python3 research/run_cheesecake_playback_mute_test.py --serial G0922N0632630280` from the workspace root and listen through the timed Music sample.
The runner stages its own native helper, toggles global playback `Mute` for two seconds, restores the baseline, and removes its staged files.
The production-Hassmic check that sets `Mute` from a second LIPC client still needs a freshly staged helper; Hassmic is expected to clear this global property on its volume-sync pass, so confirm playback resumes and the log records the clear.
Separately press the physical Mute button once and confirm the GPIO privacy state and button LED engage, then try one known wake request and confirm no microphone request reaches Home Assistant.
Release physical Mute, repeat the wake request, and confirm the microphone path and request work again.
Do not treat playback `Mute` as microphone privacy control or as proof that Hassmic directly controls the physical mute-button LED.

### 3. Equalizer control

From the workspace root, run `python3 research/run_cheesecake_audio_policy_probe.py --serial G0922N0632630280 --test-lasp-eq-set` to validate native setter/readback/restoration, then start a steady known audio sample at a comfortable volume and record the current BASS, MIDRANGE, and TREBLE values.
Change BASS by one supported step through Hassmic's existing equalizer control and confirm that native readback shows only that band changed.
Listen for the effect, restore the original EQ JSON, and confirm all three band values match the baseline.
Capture Hassmic's startup and runtime log and reject native acceptance if the native EQ getter or setter falls back to `lipc-get-prop` or `lipc-set-prop`.

### 4. Bluetooth output route

Pair and connect a Bluetooth speaker or headphones that can receive A2DP audio, and record its displayed name and address as exactly 12 hexadecimal digits without separators, for example `a1b2c3d4e5f6`.
Keep `btmanagerd` available because the Mixer asks it for the device name during the `A2DPSourceConnect` property call.
With Hassmic running, route a short low-volume sample to the paired receiver and confirm `OutputDevice` changes from `SPEAKER##` to `BT##<name>`.
Confirm the sample is audible on the Bluetooth receiver and the Echo speaker is silent while the route is active.
Disconnect the receiver through Hassmic and confirm the route returns to `SPEAKER##` and playback is audible from the Echo again.
Capture Hassmic's startup and runtime log, require authoritative `OutputDevice` readback for both transitions, and reject native acceptance if the route setter falls back to the stock CLI.
From the workspace root, `python3 research/run_cheesecake_audio_policy_probe.py --serial G0922N0632630280 --test-a2dp-disconnect a1b2c3d4e5f6` only checks an idempotent disconnect from the speaker baseline and does not replace this roundtrip.
Stop if the native setter returns an error or the output route fails to restore, and record the pre-test route and device state before any recovery action.

### 5. Wake-word arbitration and stream-stop cleanup

From the workspace root, run `python3 research/run_cheesecake_live_lasp_probe.py --serial G0922N0632630280 --timeout 90` with Puffin initially running, no Hassmic instance, the microphone unmuted, and the physical privacy latch released.
After the runner confirms its temporary policy delta and reports that capture is ready, say the wake word once; no assistant response is expected because the probe pauses Puffin and does not run Hassmic or forward an event to Home Assistant.
Accept the helper-level API sequence only if the capture contains valid fresh AFE timestamps, a JSON reply with voice and ambient energies, an observed listening-state transition, and successful native stream-stop restoration without fallback.
The latest capture meets the first two conditions and has successful LIPC stop status, but it does not meet the listening-transition condition, so it remains inconclusive pending the stock Puffin positive control.
That runner exercises the firmware API through a diagnostic helper, so it does not alone accept Hassmic's production call path.
With the candidate Hassmic build running and **Requests and wake words in detail** temporarily enabled, repeat one wake-word request and confirm the production log records the arbitration energies and the LASP state returns to idle after the request.
Confirm a second wake-word request works without restarting Hassmic, and verify Puffin, the temporary policy, and microphone properties return to their recorded baseline.
Capture Hassmic's startup and runtime log and reject native acceptance if the native LASP call reports a fallback to the stock CLI.

### 6. Service restart recovery

With a candidate Hassmic instance and a quiet, low-volume audio sample, first determine whether audiod can be restarted independently on the active image and identify the restart command for that exact build.
Only restart it alone if the service boundary and recovery command are confirmed for that build.
Confirm Hassmic remains alive, volume and mute reads converge to current values, event delivery resumes if the service republishes its events, and playback returns after the service settles.
The stock Cheesecake `liblipc.so` aborts its client process on a D-Bus `Disconnected` signal, so a full system-bus restart is expected to terminate Hassmic rather than reconnect in-process.
Test that full-bus case only in a controlled diagnostic session with the existing supervisor active, and confirm the supervisor relaunches Hassmic and re-establishes the native subscription.
Do not interpret the existing two-second volume polling as proof of same-process LIPC reconnection.

## Acceptance record

For each operator case, record the capture path, exact action, observed audio or device feedback, before-and-after values, restoration result, and relevant log or AVC lines.
Mark a case accepted only when both the native state evidence and the operator-visible outcome match, and the original state is restored.
Record unavailable Bluetooth hardware, absent audio, missing wake detection, timeout, or policy mismatch as inconclusive or failed rather than as a pass.
