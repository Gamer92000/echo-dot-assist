# Cube Assist

Home Assistant Assist and Sendspin for an **already unlocked and rooted Fire TV Cube 3**. Built from [Echo Dot Assist](https://github.com/Gamer92000/echo-dot-assist), retaining its native ESPHome/Wyoming protocols, signed settings page, Sendspin implementation and arbitration.

This installer does **not** unlock a Cube, flash firmware, modify boot/recovery/system partitions, or install TWRP. Unlocking/rooting must already be complete. This development build requires `gazelle` with working Magisk root and **Fire OS 7 / Android 9 (API 28)**, as listed in [Amazon's device specifications](https://developer.amazon.com/docs/device-specs/identify-fire-tv-devices.html).

## Firmware used with this PR

| Fire OS build | Evidence |
| --- | --- |
| `PS7717.5741N` | Tested locally on Study and Lounge; the detailed test scope is recorded below. |
| `PS7718.5826N` | [Reported working by @baudneo](https://github.com/Gamer92000/echo-dot-assist/pull/157#issuecomment-7234734661). |
| `PS7711.5272N` | [Reported working on a second Cube by @baudneo, 5 December 2026](https://github.com/Gamer92000/echo-dot-assist/pull/157#issuecomment-7430679575). |

**Check your exact firmware against this list before installing.** The installer
shows this evidence and accepts these three builds, while retaining the Cube 3,
API 28, root and required stock-component checks. Other builds need validation
before being added; these reports do not establish that every feature works on
every firmware. Compatibility with an unlock method, including Ghost, does not
establish Cube Assist compatibility. This project neither performs an unlock nor
validates the unlock method's firmware support.

## What it does

- Captures the processed microphone through Amazon's existing audio front end. Keeps the stock audio HAL, AFE and Fire TV services running.
- Uses the Cube's local Amazon/Pryon Alexa wake-word model. Suppresses stock Alexa while Home Assistant is ready; restores the original setting when the connection or service ends.
- Ducks TV playback at the start of the accepted Assist request. The settings page adds **Extra TV ducking**, 0–24 dB, on top of Android audio focus. The default is 6 dB. Original player gain is restored at the end, with a bounded safety envelope.
- Routes replies and Sendspin together using **Auto / Cube speaker / TV**, with actual-output and TV-state diagnostics in HA. Unknown TV state falls back to the Cube.
- Shows matching state bars on the Cube and along the bottom of the TV picture. Uses the Cube's stock animation files; the overlay does not take focus or remote input. The Lights page explains the bars instead of showing Echo rings.
- Includes EDA arbitration (automatic/keyed network and Kiosk compatibility), settings export/import, browser approval, microphone controls, timers, announcements and Drop In code. Multi-device arbitration and Drop In need testing with another satellite; their inclusion is not a claim of completed end-to-end validation.
- Advertises ESPHome and Sendspin through Android's existing mDNS service.
- Uses EDA's real Pryon sound and whisper detectors, Amazon model downloader and model-copy installer. Amazon sign-in depends on this Cube's own attestation key; Amazon decides which downloads its device type may receive. Copy/import remains available for compatible models.
- Includes the upstream plugin broker, signed index, physical-button approval and sandbox. Plugin music uses the same speaker/HDMI routing and ducking as Sendspin; plugin discovery records are published through Android mDNS.

TV cancellation has been demonstrated with programmes played **by the Cube**. Cancellation of a different TV input is not established. Unlike an isolated Echo conversion, Fire TV apps and Amazon services still have their existing network access.

## Feature scope compared with EDA

Voice processing, local/server/plugin wake engines, two wake words, timers,
announcements, Drop In, arbitration, peer music ducking, sound packs, separate
volumes, optional even volume steps, model management, signed configuration and
plugins use the shared EDA implementations. Existing Cube volume settings keep
their meaning; even volume steps remain off unless selected. The Cube adapter
provides the processed microphone, audio outputs, buttons and matching state bars.

The following differences are deliberate, rather than silently advertised features:

| EDA feature | Cube behavior and reason |
| --- | --- |
| Bluetooth proxy, audio and phone calls | Fire OS owns Bluetooth, including the remote. EDA's exclusive controller takeover is not enabled. Use Fire TV's Bluetooth settings. |
| Echo Show home UI, backlight and touchscreen | An HDMI television is not an onboard Show display. The Cube keeps Fire TV apps and its overlay bar; Kiosk Satellite can provide dashboards. |
| Custom/live ring designs, music light effects and ring brightness | EDA's writable ring driver/LED-manager interface is not exposed by this adapter. Stock Cube animations remain in use, mirrored on TV. This is an unimplemented adapter, not a claim that custom Cube effects are impossible. |
| Echo equalizer | The stock EDA ASP equalizer getter returns failure on the tested Cube. The port does not show controls that do nothing or change another Fire TV app's audio. |
| AFE energy/beam arbitration and dedicated call microphone | The helper provides processed assistant PCM, not Echo micAsr telemetry or micHfp. Arbitration uses EDA's PCM fallback; calls use the processed assistant microphone. |
| Ultrasound, ambient temperature, audio-jack and Thread/Zigbee features | The tested Cube lacks the corresponding Echo services/libraries, jack state and onboard radio interface. Generic sensor probes remain upstream's; unsupported hardware is not invented. |
| Wi-Fi, clock, ADB and phone-based Bluetooth provisioning | Managed by the running Fire OS. The separate installer uses authorized ADB; Assist does not replace Android's networking or system-clock owner. |
| Echo firmware OTA and factory reset | Echo firmware packages must never be installed on a Cube. Update through the reversible Cube installer; reset archives only Assist settings. |

Model downloads need the owner's Amazon sign-in and may be restricted by Amazon
per device type. The firmware's built-in Alexa model is used in place and is not
included in model exports. Sound detection can use the stock AED model; whisper
detection needs an installed whisper model. Sharing a model does not guarantee
compatibility: wake-word imports use EDA's separate `pryon_test` loader check.

Plugin permissions, signatures, update/revocation checks and approval are EDA's,
not a Cube-specific bypass. The Cube build includes the current SDK scopes,
including listening sockets, service announcements and PTP. Individual plugins
still need their own compatible package and declared capabilities; compiling the
runtime is not proof that every third-party plugin has been tested on hardware.

The parity preparation is based on upstream `e177d2c` (10 December checkout).
The Cube's stock AED model and EDA's attestation implementation passed isolated
Study tests without replacing the running service. Android plugin discovery
passed add/update/withdrawal tests while retaining unchanged core registrations.
All eleven Echo targets compile/link with public symbol stubs; shared non-Cube
code matches upstream after preprocessing, ignoring whitespace and checkout
paths. These checks do not substitute for real Echo hardware tests or the pending
Amazon sign-in, whisper-model and official-plugin checks on the updated Cube.

## Install

On the computer, install Python 3 and Android Platform Tools (`adb`). Enable ADB debugging in Fire TV Developer options and accept this computer's authorization prompt on the TV. The Cube and Home Assistant must be reachable on the same trusted network.

Build the Cube bundle as described below; the output is `dist/cube-assist-gazelle.zip`. No prebuilt Cube release is published by the existing Echo release workflow. It contains our native executable, Android helper and service script, with SHA-256 checksums. It contains no Amazon libraries, firmware or wake-word models. Checksums detect corruption; they are not a publisher signature. Build or obtain the bundle from a source you trust.

Windows:

```powershell
python scripts/cube/setup.py --device 192.0.2.10
```

Linux:

```sh
python3 scripts/cube/setup.py --device 192.0.2.10
```

The wizard checks prerequisites, backs up an existing Cube Assist installation, copies and verifies the bundle, starts it, checks the settings/API/microphone processes, then adds its removable Magisk startup hook. It walks through HA, browser approval, Music Assistant, arbitration and a voice test. Rerunning it preserves settings and creates another backup.

For a separate, bounded 10-minute trial without a startup hook:

```sh
python scripts/cube/setup.py install --device 192.0.2.10 --trial
```

`--preset SETTINGS.conf` applies a settings-page export during setup. `check` performs prerequisite checks without installing. `--yes` skips interactive prompts and prints the setup guide. `--protocol wyoming` retains the old port 10700 for compatibility; use the default **ESPHome** integration for EDA's richer HA controls and encrypted API.

## Home Assistant

1. Settings → Devices & services: configure the discovered **Fire TV Cube 3** ESPHome device. If discovery is unavailable, add ESPHome manually: Cube IP, port **26053**.
2. Select your working Assist pipeline on the new device page. Speech-to-text and text-to-speech must already work in that pipeline.
3. If migrating from the prototype, disable its **Cube Assist Temporary** Wyoming integration. Do not run both microphone bridges together.
4. Say “Alexa, what time is it?” naturally while TV dialogue plays. Check that TV audio ducks while you speak, both status bars appear, the Cube answers, and TV volume recovers.

The ESPHome integration can provision its encryption key through the normal first-connection flow. Do initial pairing on your trusted LAN. Once HA has provisioned a key, generic plaintext API test clients will no longer connect.

## Settings and bars

Open `http://CUBE_IP:28931`, choose **Ask**, then briefly press the Cube's **action button** to approve that browser. Do not hold it: the inherited long-press action resets Cube Assist settings. The browser approval/key protocol is EDA's authenticated signed-request protocol; the page itself uses HTTP.

Voice contains microphone processing and **Extra TV ducking**. Start at 6 dB and increase if programme speech remains distracting. This affects active Fire TV media/game players, not TV programmes from another HDMI input.

**Mic level** sets the automatic speech level sent to HA after a wake, from -35 to -15 dBFS (default -26 dBFS). It does not adjust wake-word sensitivity. The Amazon wake engine receives the processed 16 kHz microphone stream without additional software gain. The current Cube build uses the firmware-bundled en-GB Alexa model and its unchanged thresholds; it does not yet select Alexa's downloaded model or expose an Amazon sensitivity control. It retains Amazon's audio front end, but identical sensitivity to stock Alexa has not been established. In a limited saved-recording comparison, both installed model versions accepted the same wake, and extra input gain did not improve detection; this is not a reliability benchmark.

Lights explains listening, thinking, speaking, finished, microphone mute, timer, error and setup/approval bars. The on-screen bar uses the same animation frames as the physical bar. Stock hardware privacy indication remains under Fire OS control. Custom Echo ring designs, per-LED ring fills and Echo equalizer controls are not advertised as Cube features.

System can restart or reset **Cube Assist only**. A reset archives its state and clears its HA/music/browser pairings; it does not factory-reset Fire TV or forget its Wi-Fi. Manage networking and ADB in Fire TV Settings.

## Music Assistant / Sendspin

Use Music Assistant with its Sendspin provider enabled. The reference interoperability test uses `aiosendspin 10.2.1`, matching Music Assistant 2.10.8. The discovered player is **Fire TV Cube 3**.

Pair with the `SP:…` Sendspin token printed by setup. It is also available through HA's disabled-by-default **Sendspin pairing token** diagnostic entity. Keep it private. If discovery fails, add `CUBE_IP:28928` manually; the websocket path is `/sendspin`. Leave unpaired access disabled.

Run `python scripts/cube/setup.py guide --device CUBE_IP --yes` to repeat the guide and retrieve the token. Start music from Music Assistant, then issue an Assist request during playback to check ducking and recovery. Sendspin protocol/streaming has been tested against the strict reference server and a paired Music Assistant instance on the real Cube. Pair your own server during setup.

## Arbitration

The Arbitration settings retain EDA's options: arbitration on/off, EDA or Kiosk mode, automatic or manual timing, arbitration window and score offset. Use the same mode and network key as the other participating satellites. EDA uses UDP **28930**; Kiosk compatibility uses its own protocol/port. Start with automatic timing and offset zero.

The Cube port currently ranks wakes using processed-microphone measurements. It does not claim the Echo mixer's separate AFE energy/beam telemetry. Validate which device wins from several seating positions before tuning offsets. Drop In shares the arbitration network and uses UDP **28932**.

## Stop, restore and remove

```sh
python scripts/cube/setup.py status --device CUBE_IP
python scripts/cube/setup.py stop --device CUBE_IP
python scripts/cube/setup.py start --device CUBE_IP
python scripts/cube/setup.py uninstall --device CUBE_IP
```

Add `--trial` for the separate trial installation. Stopping restores the saved `alexa_wake_word_disabled` value, releases ducking, removes the TV overlay and unsets only LED patterns recorded as owned by Cube Assist. Uninstall also removes its startup hook and **retains** the files/settings in a dated backup.

Installed files: `/data/local/cube-assist`. Startup hook: `/data/adb/service.d/90-cube-assist.sh`. Backups: `/data/local/cube-assist-backups/`. No partition backup is made: this installer changes application files and a recorded reversible setting, not firmware. Preserve the original unlock/recovery backups separately.

If setup reports a failure, it attempts to restore the previous installation and prints the backup path. With ADB root, run `CUBE_ASSIST_HOME=/data/local/cube-assist sh /data/local/cube-assist/service.sh stop` to restore stock wake behaviour. If the application directory is damaged, its `original-wake-setting` is also in the dated backup; restore that exact secure-setting value (`null` means delete the setting).

The supervisor restores Alexa on child-process failure and retries with a bounded failure count. A stale startup lock is recovered on the next boot. No reboot is required for install/uninstall. Full power-cycle behaviour has not yet been tested on the user's Cube.

## Build and test

Use an installed Android SDK, NDK and JDK. Copy `libpryon.so` and `libopus.so` from **your own Cube** into a private local directory for linking; do not redistribute them.

```sh
python scripts/cube/build.py --sdk ANDROID_SDK --java JAVA_HOME --stock PRIVATE_LIB_DIRECTORY
python -m unittest discover -s tests -p test_cube_installer.py
node tests/cube_web.js
# Linux host, local fake audio helper only:
make unit-cube_audio
```

`node tests/cube_web.js` checks both Cube and Echo page builders without a device. Eight installer tests use a fake device. The Cube audio unit test checks the common volume/AFE interface, listening messages, unchanged capture samples and earcon callback against a local fake helper, without playing or recording audio. Keep device recordings, pairing keys and firmware out of distributions.

The port is based on upstream main `d71209987fdacc152c49bb40fbc0c83c9ee03c7e`. The compatibility matrix includes all nine current Echo targets, including Echo Dot 5 (`cannoli`); these are compile/link checks with public vendor symbol stubs, not Echo hardware tests. Host Sendspin, wake alignment, volumes, web, remote follow-up and remote barge-in tests pass, along with Cube routing, settings and installer checks.

On a Cube 3 with the supported firmware, the routing build passed TV-to-Cube-to-TV music handoff, Assist replies, ducking, both bars and reboot persistence. The 9 November update incorporating upstream's resampler passed TV radio playback, spoken replies, ducking/recovery and both bars. HA/Sendspin pairings and the checked routing settings survived installation unchanged. The initial 200 ms buffer stalled playback; the corrected 96 ms buffer advanced normally with no additional AudioTrack underruns in a short steady observation. Long-duration glitch testing, a cold power-cycle, multi-device arbitration and quantitative AEC/wake-sensitivity comparisons remain outstanding.

## Attribution

This experimental device port builds on Gamer92000 / Julian Imhof's MIT-licensed Echo Dot Assist. `LICENSE` and third-party notices remain. The existing Echo targets, setup and release paths are retained; the Cube has a separate installer and does not use Echo unlocking or flashing instructions. This is not an Amazon release.

## Audio routing and current EDA integration

Assist owns music and spoken audio together. Auto uses fresh CEC power or a
receiver-sense profile verified for the connected HDMI sink; Unknown falls back
to the Cube. Cube speaker and TV overrides are available, with actual output,
fallback and evidence exposed in Home Assistant. A saved receiver profile is
specific to the attached display and is not distributed in installer packages.

Cube output volume and TV output volume are independent trims. Music level
during Assist remains a percentage (17% by default) and covers the completed
spoken reply. Upstream's additional music-duck stage is disabled on Cube builds
to avoid double attenuation. Extra TV ducking separately affects other Fire TV
apps. KS supplies visuals and should keep its own Sendspin audio disabled when
Assist is supplying that music.

The shared EDA Sendspin resampler is retained. The Android adapter requests a 96 ms
music buffer with audio thread priority, and logs underrun deltas every 10 seconds.
The buffer must stay below Sendspin's 120 ms queue ceiling: on this API 28 firmware,
a larger buffer can wait for a full startup buffer while Sendspin waits for the
playback head to advance. The actual buffer size is logged when a track opens.
Its queued time is read directly from AudioTrack's playback head; it does not use
the Echo Show OpenSL slot accounting. The volume curve describes the adapter's
PCM multiplier, not a measured acoustic response. Source 6 microphone/AFE and
Amazon ASP signaling are retained. Automatic TV routing still needs appropriate
power evidence; a cable or cached HDCP state alone is not proof that the TV is on.

Wake alignment data is bundled with its CC BY 4.0 attribution from wakealign/.
The installer retains existing HA/Sendspin credentials, routing settings and the
receiver profile, and backs up the previous installation before updating.

## November 18 upstream refresh

The source tracks EDA `v2026.11.18.004106-beta` / main `d712099`. Its geographic
lookup data is embedded by the Cube build and included in corresponding source,
with the Natural Earth attribution in `geo/README.md`. The shared ESPHome API
retains upstream automatic Sendspin pairing and time-zone/location handling.

The new dedicated call-microphone API explicitly reports unavailable on Cube;
calls continue to use the existing processed assistant microphone. Cube music
uses the helper's complete-reply ducking. The later parity update also connects
EDA's **Duck for other Echos** decisions to that same envelope, without applying
a second attenuation stage to plugin music.
Live ring effects remain unavailable on Cube; its existing TV and physical bars
are unchanged. The updated source requires a fresh hardware listening/routing
check; the November 9 and 10 installation results above describe the earlier build.

## Tester fixes: Ethernet, cold boot and active HDMI input

At this validation stage, the installer accepted PS7717.5741N and PS7718.5826N. The latter was reported
working by a PR tester (Ethernet, stock components, buttons, wake word, ESPHome
and Sendspin); it has not been independently tested on the maintainer's Cube.
Other builds still fail preflight before installation.

Cube identity prefers a valid wlan0 MAC and falls back to eth0 when unavailable.
Naming and ESPHome use the same address for the process lifetime. Changing which
interface is available between boots can change the advertised name/MAC; existing
Wi-Fi identities are retained when wlan0 remains available. No pairing files are
rewritten by this fix.

The supervisor waits up to 120 seconds for Android boot completion and both
settings/audio services. Stop and trial expiry cancel the wait. Audio-helper
startup failures retry within the existing five-attempt limit, with cleanup.

Builds accept `--ndk NDK_ROOT`; otherwise they select a usable SDK NDK and then
try `toolchain/android-ndk-r21e`. SDK platforms/build-tools and a JDK are still
required. An explicit invalid NDK path fails rather than silently selecting another.

Auto routing additionally reads Fire OS's cached CEC active source through the
HDMI binder. A valid source outside the Cube's physical-address branch selects
its speaker and reports **TV on another input; using Cube**. The Cube's own path
and descendant paths (HDMI-IN, including behind an AVR) keep TV routing. Forced
modes are unchanged. Unknown, inactive, invalid or inaccessible active-source
information leaves the existing power-based decision in charge. These reads do
not request an input switch or add CEC bus queries. CEC source state is cached:
TVs that do not report input changes may still need a forced output selection.

The November 30 candidate needs Study hardware testing, especially cold boot,
Ethernet with Wi-Fi disabled, and another HDMI input. Host tests simulate those
conditions; they do not establish behavior on every TV or firmware.

## November 30 upstream refresh

The current candidate integrates EDA main `a82c470`, matching
`v2026.11.29.174103-beta`. It uses upstream's vendored TLS library and new audio
interfaces. Cube Sendspin continues to use the AudioTrack playback head directly;
the Dot mixer clock-steering diagnostic is not applicable. The Cube installer now packages upstream's plugin launcher; plugin processes use
its unchanged UID separation, syscall filter, resource limits and broker protocol.
Existing Echo plugin support is unchanged.

## Plugin sandbox on Cube

The installer packages upstream's unchanged `plugrun` and `runas`. The launcher
stays in Magisk's root domain; `runas -Z` moves hassmic into `u:r:hassmic:s0` and the
launcher moves each plugin into `u:r:hassmic_plugin:s0` as its own UID/GID. Existing settings,
HA/Sendspin pairings and plugin files are preserved on update. The launcher exits
with hassmic and kills its plugin children. Older bundles without a launcher remain
installable for rollback; built-in Amazon wake detection needs no plugin.

Plugin music has its own helper connection and AudioTrack, separate from Sendspin,
and shares Cube/TV routing, output levels and complete-reply ducking. Upstream
plugin signature checks, capabilities, action-button approvals and watchdogs remain
in charge. Community plugins stay disabled unless the owner enables them.

The Study PS7717.5741N Cube passed all 76 checks of upstream's ARM sandbox probe on
1 December 2026: plugin UID/GID 6900, syscall filtering, 32 MB address-space limit,
64 descriptors and eight threads. This is a probe result, not yet an end-to-end
plugin or new-firmware validation.

The Cube build derives its policy directly from
`scripts/system/sepolicy-hassmic.rules`, replacing only the launcher's `su` domain
with `magisk` and explicitly enforcing the two process domains. The shared policy,
launcher, broker and filter are not forked. EDA's `sepolicy-mirror.sh` is likewise
reused with `su` replaced by `magisk`, preserving Android services' access to the
daemon (notably netd's use of its sockets). Earlier hassmic rules are excluded from
the mirror input on restart. No Echo model policy is applied. Cube audio is brokered
by its existing privileged Android helper. The native daemon still uses UID
0, which that helper authenticates; this is not a claim that the whole Cube service
runs unprivileged. Plugin UIDs, dropped capabilities and restrictions are upstream's.

On startup, `selinux.sh` compiles the additions against the live policy before
loading them through Magisk. It rejects dropped-rule diagnostics, verifies the
daemon domain transition and leaves global SELinux enforcing. A failure stops
startup with Alexa restored; it does not silently enable plugins in the weaker
fallback. This needs a working `magiskpolicy` (tested with Magisk 30.7). The policy
is loaded into memory only, after Android starts, using the existing removable
Cube service hook. No firmware, boot image or system partition is changed.

Uninstall removes that hook; reboot afterward to remove the in-memory policy
additions. Failed installation restores the old files and settings, but those
additions likewise remain until reboot. Downgrading removes newer policy/wrapper
files; reboot after downgrading to a pre-policy bundle before using its plugins.
Do not use Echo flashing scripts on a Cube. Trial installation has the same
in-memory policy lifetime even after its ten-minute service lease expires.

The Study kernel still supplies no usable plugin CPU-share controls. Per-plugin
users, seccomp, resource limits, SELinux and the broker watchdog are active, but
CPU-share scheduling is not guaranteed. The configuration page's upstream
“complete” sandbox label refers to its filter and dedicated SELinux domain.

The sandbox-enabled `9d64094` build was installed on Study with a complete backup.
Its HA and paired Sendspin connections recovered, and saved keys, output levels,
routing selection and receiver profile matched the backup. Plugins were enabled;
the Amazon wake engine and community-plugin setting were left unchanged. A silent
live adapter test drained the plugin queue from 88 ms to zero, kept a separate
Sendspin stream usable after closing the plugin stream, and released both tracks.
The normal official-plugin installation still needs the owner's action-button
approval; no plugin acceptance is synthesized by the Cube installer.

Host validation includes the upstream launcher/filter/musl probes, plugin lifecycle,
wake-engine/watchdog tests, music-plugin tests, Cube HA API and independent audio
streams, nine installer tests, seven supervisor tests and three tooling tests.
The broad plugin test needs `/proc/sys/net/core/wmem_default`; on this WSL kernel
it is absent inside an unprivileged network namespace, so that unchanged test was
run alone in WSL's main network namespace, where it passed. Echo preprocessing
isolation and both Echo/Cube page fixtures still pass.

A normal Study reboot also restored the launcher, processed-microphone capture,
HA's encrypted connection and paired Sendspin session automatically. All eleven
checked key/routing/calibration files still matched the pre-update hashes; plugins
remained enabled and global SELinux remained enforcing. A power-disconnected cold
boot and listening confirmation of voice/music/bars remain untested on this build.

### SELinux follow-up validation (1 December 2026)

Study now runs `7344559` / `2026.12.01.075040-dev`. The first policy candidate
exposed missing netd access to daemon sockets and was automatically rolled back;
reusing EDA's incoming-permission mirror resolved it. An unrelated ADB transfer
drop was recovered from the complete backup. The installer now reconnects before
attempting rollback, without blindly retrying an interrupted write.

- The compiled policy audit includes inherited attributes: the daemon cannot set
  Android properties, change security policy, change domains or ptrace processes.
  Plugins retain only their private attribute and the upstream allow-list.
- All 76 upstream seccomp probe checks pass inside the plugin domain. That probe
  alone does not prove broker networking: its standalone control socket belongs
  to the launcher, which this policy intentionally refuses.
- `tests/cube_selinux_probe.c` separately checks permitted broker-labelled socket
  and file I/O, and denied file opens, socket creation, Binder access and domain
  escapes. It runs as root without seccomp to isolate SELinux's effect. All 14
  checks pass, including after reboot. It is a temporary test, not an installed plugin.
- Rebooting the restored old installation removed the temporary policy additions.
  Rebooting the updated installation reapplied them automatically, restored HA
  and paired Sendspin, and resumed processed-microphone capture. SELinux remained
  enforcing and all twelve checked config/key/routing/calibration hashes matched.
- A silent audio probe running in the daemon domain drained the plugin queue
  (88 ms to zero) and kept Sendspin usable after plugin close. The helper returned
  to idle. The device reports `sandbox complete`; no plugin is installed yet.
- Twelve installer, nine supervisor, four tooling and three policy-loader host
  tests pass, as do Cube API/routing and Echo/Cube UI regressions. Policy errors
  are fatal before helper/native startup, repeated loading is tested, and legacy
  downgrade removes newer policy/wrapper files.

The shared policy, mirror, launcher, process wrapper, broker and syscall filter
remain identical to upstream. Only Study was updated. An official-plugin install
through normal physical approval, fresh audible voice/music/bar checks, and a
power-disconnected cold boot remain pending; PS7718 has not been tested here with
this policy. The installer and documentation follow-up does not change the
installed `7344559` executable payload.

### Upstream refresh (4 December 2026)

The test candidate integrates main `17b6380` (`v2026.12.03.223434-beta`). Cube
implements the new `music_ahead_us()` interface using its existing AudioTrack
playback-head queue measurement. No Echo latency calibration is copied to Cube;
speaker and HDMI presentation latency still need separate measurements. Upstream
Sendspin, ESPHome version tracking and timer/action-button changes are retained.

Fire OS continues to manage the Cube's clock. The Echo-specific optional NTP
control is absent on Cube, whose supervisor does not implement EDA's root-side
clock-setting script; Echo's new Time page and NTP behaviour remain unchanged.
This candidate is built for testing only. Neither Study nor Lounge was updated
during this refresh; December 1 hardware results above concern the older build.

### Local Home Assistant access with a VPN

An Android VPN can capture the native Assist service's outgoing speech downloads
even when HA's incoming connection and Sendspin music still work. Excluding the
Magisk Android app does not exclude this separate service.

On Cube, outgoing HTTP/HTTPS and voice-media TCP connections to addresses on the
current, directly attached `eth0` or `wlan0` subnet bind that individual socket to
the matching interface. IPv4 and IPv6 prefixes are checked on each connection;
internet addresses and other private subnets retain Android's normal routing.
This does not change VPN preferences, firewall rules, other apps, or Echo code.
If a matched local connection cannot bind, it fails rather than silently using
the VPN. HA on another VLAN or reachable only through the VPN needs its normal
network route; this is not a bypass for every private address or a DNS override.
