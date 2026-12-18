# Echo 1 / misto on EchoRoot

> **Vibe-coded:** this experimental port was developed with AI assistance and
> requires independent review.

This branch adapts echo-dot-assist to the first-generation Amazon Echo (`misto`)
running EchoRoot. It uses the existing `audioproxyd`, `audioCtrl`, `buttond` and
`ledd`; it does not install EchoRoot, unlock the device or redistribute Amazon
firmware, libraries, wake-word models or sounds.

## Status

On one Echo 1, the author observed ESPHome/Home Assistant, local wake word,
the action button, voice replies, Sendspin, Drop In, web access, Wi-Fi scanning
and switching, and the native volume wheel. Drop In queue pacing reduced the
perceived delay; this does not measure end-to-end or DAC latency. A failed Wi-Fi
switch to a nonexistent network returned to the previous connection; one
successful switch was confirmed. Wi-Fi persistence after reboot was not tested.

Drop In uses Opus encoder complexity 1 on misto (5 on the original targets) to
reduce Cortex-A8 CPU use. In one comparison, `hassmic` fell from roughly 65–86%
to 28–46% CPU during calls, and the user reported clearer speech both ways.
These are single-device observations, not a guarantee against network loss; the
lower complexity may affect coding quality. Bitrate and FEC settings are unchanged.

After the port was updated to the current upstream call pipeline, one device
was tested again: the owner confirmed wake word, voice replies, bidirectional
Drop In and Sendspin. The EchoRoot clock is set from authenticated Home
Assistant time; upstream Android OTA packages are not offered on this port.
Plugin audio output, native SCO call capture and live per-pixel ring effects
are not implemented by the EchoRoot adapter.

On one Echo 1, the older stock Pryon library and its local en-US Alexa model
were loaded in a glibc helper process, while the satellite remains static musl.
The helper takes PCM over a pipe and reports detections; it does not save audio.
A synthetic Alexa fixture was detected twice in each of two runs. The owner
confirmed Alexa and Assist work with Pryon, and switched in Home Assistant from
Pryon to microWakeWord and back, with both responding. This is a preliminary
single-device test, not a comparison of accuracy or long-term stability.
Only the firmware's en-US Alexa model is listed by default. microWakeWord's
models and selection remain separate. If the stock library, model or helper is
missing, the Amazon engine cannot start; select microWakeWord instead.

BlueZ 4.101 exposes A2DP source/sink and AVRCP SDP records. The HA pairing
switch changes BlueZ's pairable/discoverable settings while leaving the radio
powered. Pairing a phone, reconnecting a bonded phone, and audio profiles still
need end-to-end testing. **BLE proxy support is not established.** Pairing remains
open until the switch is turned off. The ring supports a limited set of effects;
the stock volume animation remains under `buttond`.

An Amazon PT346SK Echo voice remote was paired and tested on one Echo 1. Its
volume buttons and Sendspin play/pause, previous and next buttons work. With
local wake enabled, holding its microphone button starts an Assist request using
the remote's microphone; on one device the owner confirmed voice replies. The
launcher permits the audio group to access the Bluetooth PCM nodes and ALSA
control node, so the existing PulseAudio Bluetooth module can serve the remote.
On one device the owner confirmed that physical mute blocks remote voice, local
wake works after unmuting, Sendspin still plays, and the remote reconnects and
works after reboot. During push-to-talk the wake detectors receive silence
to keep their sample positions aligned with the microphone buffer. To check
this, turn off **Wake word in the request**, give a command via the remote
without a wake word, then use a wake word at the speaker. Only the command
should appear in the Assist transcript. The wake word can still appear in
the separate ESPHome metadata.

Drop In tries the stock `BVoIPMic.shm` stream in `asr_voip` mode only during
calls. This requires the initial audio mode to be `default`. The normal Assist
microphone stays available for wake words and as a fallback if the call
stream fails. Set `MISTO_VOIP_MIC=0` in the environment of `hassmic` to force
the previous capture path. The call log labels the dedicated input `micHfp`.
That label does not mean the audio goes through Bluetooth. Simultaneous use
with other Bluetooth devices remains untested. In a 35-second call on one
Echo 1, the dedicated input supplied 99% of outgoing frames. The audio mode
returned to `default` after hangup. Two-person double talk is still untested.

### Stock DSP equalizer

Adjust bass, mid and treble in Home Assistant or the web panel (−6 to +6 dB).
Set all three to zero for flat EQ. On one Echo 1, the owner confirmed that
changing the levels audibly changed playback without a reboot.

The adapter sends
the complete profile to the local `com.doppler.audio.alexa` endpoint via
`lipc-hash-prop`. The endpoint belongs to `audioproxyd` and works without
`alexad`. A failed Alexa state notification in the stock log is expected
when that service is offline.

The DSP handles the filtering. The stock daemon persists the result in
`/var/local/userEq.cfg` and reloads it at startup. The adapter checks this
file after each update because a successful LIPC call alone does not confirm
DSP acceptance. Missing files default to flat EQ. Unknown file formats are
left untouched. To test the adapter with a simulated endpoint on Linux,
run `sh tests/unit/misto_eq_test.sh` from the repository root.

The Home Assistant mic-mute switch reports the effective mute state. It can
mute the microphone in software. The physical mute remains under `buttond`
and must be released using the button. The ring shows the red privacy pattern
while either mute is active.

The **Lights** page and the ESPHome **Ambient light (raw)** sensor show the
Echo 1's ambient-light ADC reading in counts. This reading has no lux
calibration. **LED auto brightness** uses the reading to adjust the ring
and choose the factory bright or dim setting for the red mute button. A fixed
**LED brightness** turns off automatic adjustment. The **Light sensor**
feature controls whether ESPHome publishes readings and is enabled by
default on this model.

## Build

The `misto` make target requires a Linux ARM musl cross compiler and static
Opus and zlib installations, including their headers. With a suitable compiler
on PATH and `MISTO_DEPS` pointing to their common prefix:

```sh
make DEVICE=misto misto MISTO_CC=arm-linux-musleabi-gcc MISTO_DEPS=/path/to/deps
```

The executables are `build/misto/hassmic` and `build/misto/misto-pryon-helper`.
The helper uses this device's own glibc and Pryon library: no Amazon library or
model is distributed. The port can choose Amazon's engine or microWakeWord in
the existing wake-engine setting; the stock en-US Alexa model is the default
Amazon word. The old Pryon API and audio path remain experimental. This repository does not include a
prebuilt Echo 1 release. Static binary distribution requires a review of the
third-party licence and relinking requirements, including freeaptx (LGPL).
`echoroot/tests/run-misto-regressions.sh` runs isolated clock and OTA checks
with a musl 1.2 cross compiler and `qemu-arm`; it does not set the host clock.

## Wi-Fi on a fresh EchoRoot

If the Echo is already connected and reconnects on boot, skip this section.
Otherwise, use the UART console as root. To save one WPA/WPA2 Personal
network, replace `WIFI_SSID`, run the commands, and type the Wi-Fi passphrase
when `wpa_passphrase` waits for input. This replaces the saved network file.

```sh
umask 077
wifi_conf=$(/bin/busybox mktemp /etc/wpa_supplicant.conf.XXXXXX)
if wpa_passphrase 'WIFI_SSID' > "$wifi_conf"; then
    /bin/busybox sed -i '/^[[:space:]]*#psk=/d' "$wifi_conf" &&
        /bin/busybox mv "$wifi_conf" /etc/wpa_supplicant.conf
else
    /bin/busybox rm -f "$wifi_conf"
fi
```

In `/etc/network/interfaces`, include these entries and preserve any
unrelated interface configuration:

```text
auto lo
iface lo inet loopback

auto wlan0
iface wlan0 inet dhcp
    udhcpc_opts -t 16
    pre-up wpa_supplicant -B -D nl80211 -c /etc/wpa_supplicant.conf -i wlan0
    post-down killall -q wpa_supplicant
```

`auto wlan0` brings up Wi-Fi at boot. Reboot from the UART console and use
`/bin/busybox ifconfig wlan0` to find the DHCP address for SSH.

## Install on a fresh EchoRoot

From the repository root on Linux or WSL, after building `build/misto/hassmic`,
stage the launcher, binary and ESPHome's pinned Okay Nabu model. You need
`curl`, `tar`, `sha256sum`, and an SSH client on the build machine.

```sh
(
set -eu
stage=$(mktemp -d)
model="$stage/mww/okay_nabu"
mkdir -p "$model"
cp build/misto/hassmic build/misto/misto-pryon-helper "$stage/"
for file in install.sh S99echoassist run-local.sh echoassist-supervise.sh \
    misto-wifi-scan.py misto-wifi-join.py misto-wifi-dhcp.sh misto-bt-pair.py; do
    cp "devices/misto/echoroot/$file" "$stage/"
done
models=https://raw.githubusercontent.com/esphome/micro-wake-word-models/40ff33f57f8fc6ad71a75ef085abbf742495b225
curl -fLS "$models/models/v2/okay_nabu.json" -o "$model/manifest.json"
curl -fLS "$models/models/v2/okay_nabu.tflite" -o "$model/model.tflite"
curl -fLS "$models/LICENSE" -o "$model/LICENSE"
curl -fLS "$models/NOTICE" -o "$model/NOTICE"
(
    cd "$stage"
    sha256sum hassmic misto-pryon-helper S99echoassist ./*.sh ./*.py mww/okay_nabu/* > SHA256SUMS
)
tar -C "$stage" -czf echo1-assist-install.tar.gz .
)
```

Replace `ECHO_IP` with the DHCP address. Use a distinct device name for
each Echo so Home Assistant can tell them apart.

```sh
scp -O echo1-assist-install.tar.gz root@ECHO_IP:/tmp/
ssh root@ECHO_IP
```

```sh
stage=$(/bin/busybox mktemp -d /tmp/echo1-assist-install.XXXXXX)
/bin/busybox gzip -dc /tmp/echo1-assist-install.tar.gz | /bin/busybox tar -xf - -C "$stage"
sh "$stage/install.sh" 'Echo 1 Kitchen'
sh /etc/init.d/S99echoassist status
```

Open `http://ECHO_IP:28931` for the web interface. In Home Assistant, add the
ESPHome device using discovery or the Echo's address and port `6053`. Sendspin
uses TCP `28928`. The service starts at boot. For diagnostics, see
`/tmp/echoassist.log`.

The installer checks EchoRoot's native audio and button services and refuses
to replace an existing installation. If it finds an executable copy of
`S30misto` in `/etc/init.d`, move the copy out of that directory and reboot
before retrying. EchoRoot's startup script also runs executable backups
named like `S30misto.before-mac`, which can start audio services twice.
The web Wi-Fi helper attempts to return to the previous profile if the new
connection or DHCP fails. A successful switch can change the Echo's address.

The initial port was based on upstream commit
`28ff81c812e3f86911ec5ce30767fb4b4494f4df`; the updated port still needs
independent review and broader hardware testing before it is ready to merge.
