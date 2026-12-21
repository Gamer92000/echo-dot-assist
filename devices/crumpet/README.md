# Echo Dot 3rd gen refresh, 2019-2020 (`crumpet`)

Model C78MP8, MediaTek MT8167, `ro.product.device` = `crumpet`. A later hardware revision of the same Echo Dot 3
family as `donut`: same CPU family and Android 7.1 userspace, but raw NAND (UBI) instead of eMMC, and `/` is a
read-only squashfs image, not an ext4 filesystem dm-verity can be turned off on. Supported with Fire OS 6574.1
(`NS65741`) only; `scripts/probe.sh` checks that the Echo runs exactly this firmware. Values in `device.conf` were
measured directly on an `mp-prq` board-revision unit.

- **Unlock and root**: [Devily0204/echo-mt8167-installer](https://github.com/Devily0204/echo-mt8167-installer) (a
  separate project, not included here): a RAM-recovery exploit over USB, a bootchain patch, and a root-adb install,
  giving a permissive `su` SELinux domain with the rest of the policy still Enforcing. By hand, as that project's
  own docs say; this repository does not run or vendor any of it, the same way its unlock/root tooling does not
  build hassmic images.
- **Install**: `INSTALL=twrp-ubi`. `/` is squashfs on a UBI volume with no writable mount the running OS can give
  back, so `scripts/install-system.sh`'s usual ways (`twrp-ab`, `running`) do not apply: `scripts/install-system-ubi.sh`
  dumps the running system volume, adds `/system/hassmic/` and `/system/etc/init/hassmic.rc` to a repacked copy, and
  hands that image to the unlock project's own flashing tool for the inactive A/B slot (see that script's own
  comment for the exact command). `/sepolicy` lives in `boot.img`'s ramdisk here, not on the system partition and
  never touched by this install: `scripts/system/boot.sh` reapplies hassmic's domain to the live kernel policy at
  every boot instead, using a copy of magiskpolicy and the policy rules carried on the system partition for exactly
  this (every other model does this patch once, under the running OS or in TWRP, and never ships the tool itself).
- **Audio**: the same Amazon `mixer` daemon and `libmixerAPI.so` as donut (`micAsr` 16 kHz post-AEC capture; TTS,
  Music and Earcon streams; byte-identical to donut's own copies, confirmed by `probe.md5`). Wake word:
  `libpryon.so`, also byte-identical to donut's. `libasp.so`, `mixer` and `PuffinApp` are crumpet's own.
- **Hardware**:
  - speaker amplifier: board-revision dependent, selected by the bootchain's own device tree, not by anything in
    this repository. An `mp-prq` unit carries a TI TAS5770 at i2c `1-0034` (`tas5770@34`); its stock device tree
    otherwise names a TAS2770 at `1-0044` (`tas2770@44`), which does not exist on this board and left it silent
    until the unlock project's bootchain patch selected the right one for the unit's actual board ID.
  - everything else not yet characterized separately from donut's write-up; the two devices share a generation.
- **Findings**: this port's own investigation is not yet written up as `docs/` pages the way donut's and athena's
  are; what is known lives in this file and in `device.conf`'s own comments.

## Optional microphone ring

On a C78MP8 running NS65751/8888N, the microphone button lit and silenced `micRaw` while
`gpio-privacy/state` stayed at zero. The [signal identified in PR #332](https://github.com/Gamer92000/echo-dot-assist/pull/332)
also works here as an experimental visual cue.

After preparing a matching [build environment](../../DEVELOPMENT.md#build-and-test), run the offline
test and build the daemon with the feature enabled.

```sh
make DEVICE=crumpet unit-micring
make DEVICE=crumpet MIC_RAW_RING=1 build/crumpet/hassmic
```

This option is off by default. Only the Crumpet device binary uses it. Rebuild without
`MIC_RAW_RING=1` to omit the reader. With LEDs disabled (`-L`) the reader never starts.

The extra mixer reader runs continuously on the Echo, including while idle. It releases
each buffer after counting samples, without storing or sending audio. It needs exclusive
access to `micRaw`. Stop any diagnostic reader of that stream before testing.

1. Start with the button light off. An already silent stream cannot establish the initial baseline.
2. Light the button. Expect the existing mute pattern (red by default). Press again and expect it to clear.
3. With software mute on, repeat the button cycle. The ring should remain red until both sources release it.

The LED thread checks the hint every 200 ms. After a gap of 250 ms or ambiguous samples, the
reader needs new activity before it can request red again. A fault that delivers valid zero
buffers can still trigger red. Keep using the button light as the physical reference. The hint
cannot stop or start a voice session, release software mute, or change Home Assistant or Drop In state.

## Install

There is no guided `scripts/setup.sh crumpet` yet (below is the only way, by hand). Plan an evening; steps 1 and 2
are a separate project's work and are not detailed here.

> **This port is new and has had one real-hardware install cycle**, not the many donut and athena have behind
> them. If something here does not match what you see, that is more likely than donut's or athena's equivalent
> steps being wrong.

### Requirements

Besides the general [requirements](../../README.md#requirements):

- An Echo Dot 3rd gen **refresh** (C78MP8, 2019-2020), **not** the original 2018 `donut` (D9N29T) or the one with
  the clock (`doebrite`, 36EBT3).
- The Echo already unlocked and rooted by
  [Devily0204/echo-mt8167-installer](https://github.com/Devily0204/echo-mt8167-installer): a permissive `su`
  domain over adb, SELinux still Enforcing, exactly as that project's own documentation leaves it. This repository
  starts from there.
- `magiskpolicy32`: `lib/armeabi-v7a/libmagiskpolicy.so` of `Magisk-v30.7.apk`,
  [Magisk v30.7](https://github.com/topjohnwu/Magisk/releases/tag/v30.7) (APK
  `e0d32d2123532860f97123d927b1bb86c4e08e6fd8a48bfc6b5bee0afae9ebd5`); `scripts/setup.sh` fetches it itself, into
  `firmware/crumpet/`, git-ignored like everything below `firmware/`.
- `mksquashfs`/`unsquashfs` (squashfs-tools), runnable as root on this PC without a password prompt --
  `scripts/install-system-ubi.sh` rebuilds the system image with them, and needs real root to preserve the stock
  files' own ownership and SELinux contexts (an unprivileged extraction silently drops both, and the Echo will not
  boot the result). A scoped sudoers rule for just those two binaries is enough; running the whole script as root
  is not needed and not recommended.

### 1. Unlock and root

By hand, following [Devily0204/echo-mt8167-installer](https://github.com/Devily0204/echo-mt8167-installer)'s own
documentation, until the Echo is rooted and `adb shell id` on it says `uid=0(root)` with SELinux still
`Enforcing` (`adb shell getenforce`).

### 2. Build

On a commit GitHub has a build of (any pushed commit on `main` or `release`, once CI has published it;
[README](../../README.md#install)): `export PREBUILT=1`. The scripts below then use that build, checked against
the release key, and only `magiskpolicy32` above still needs fetching.

```sh
scripts/probe.sh            # must not list any DIFFERENT library
```

If `probe.sh` reports a different library, the Echo runs another firmware or board revision than this was built
for: stop here.

### 3. Lock down, then join Wi-Fi

Same as every other model:

```sh
scripts/deploy.sh
adb shell sh /data/local/hassmic/lockdown.sh
mkdir -p secrets && printf '%s\n%s\n' 'My SSID' 'my passphrase' > secrets/wifi.conf      # git-ignored
scripts/wifi-join.sh
```

### 4. Install it, adopt it in Home Assistant

```sh
scripts/install-system.sh        # dispatches to scripts/install-system-ubi.sh for this model
```

Builds the new system image on this PC (minutes, mostly `mksquashfs`) and tells you the exact command to flash it
through the unlock project's own tooling, since this repository does not flash anything itself: see
`scripts/install-system-ubi.sh`'s own comment for why. Follow that command, then power-cycle the Echo normally.

First boot of a freshly repacked image can take noticeably longer than a normal reboot (observed: a few minutes,
not seconds) before adb and the light ring respond again -- this is not by itself a sign anything went wrong; give
it time before concluding it has not booted.

1. Home Assistant shows a discovered ESPHome device; name it there, or add it by hand (ESPHome, the Echo's IP, port
   26053, empty encryption key; Home Assistant sets one itself).
2. Pick the Assist pipeline in the device's settings.
3. Say "Alexa", ask something.

The log is `/data/local/hassmic/boot.log`, same as every other model.

**Back up `secrets/update.key`**, created by the installer: it signs your updates. Push updates go over Wi-Fi
(`scripts/ota-push.sh`) once installed, same as every other model.

### 5. Optional: Music Assistant

Same as donut: Music Assistant finds the Echo by itself (Sendspin player, TCP 28928) and, with recent Home
Assistant and Music Assistant versions, pairs with it automatically once adopted. See donut's
[README](../donut/README.md#6-optional-music-assistant) for the manual pairing path on older versions.
