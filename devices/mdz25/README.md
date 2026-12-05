# Xiaomi MDZ-25-DA / S1201

> **Vibe-coded:** this experimental port was developed with AI assistance and
> needs independent review. It has been tested on one rooted speaker.

The port uses the speaker's SoundAI audio bridge, LEDs, buttons and existing
Bluetooth services. It depends on the shared Xiaomi L09G code; it is source and
integration notes, not a firmware image or a general installer. Preserve the
device's state, network configuration, stock services and recovery path before
installation. One block of the original device's NAND could not be read, so its
backup completeness was not established.

After the upstream update, the owner confirmed local wake word, voice replies,
bidirectional Drop In and Sendspin on one speaker. Wi-Fi switching, Bluetooth,
buttons and lights had been tested on the earlier build and need retesting on
this one. BLE proxy support has not been established.

The native Bluetooth service accepts audio; a device-specific guard controls
new pairing without removing existing bonds. The guard depends on the exact
stock Bluetooth binary and requires a separate compatibility check after a
firmware change. Echo OTA packages and plugin downloads are disabled; plugin
audio and native SCO are not adapted.

## Build

Use a compatible AArch64 glibc cross compiler and the device's Opus and zlib
libraries, which are not distributed here. For example:

```sh
make -f Makefile -f devices/mdz25/port.mk mdz25 \
  MDZ_CC=/path/to/aarch64-linux-gcc \
  MDZ_OPUS=/path/to/libopus.so.0 MDZ_ZLIB=/path/to/libz.so.1
```

Results are in `build/mdz25/`. The tested speaker uses glibc 2.19; inspect the
generated binary's versioned symbols against the target libc. `MDZ_OPT=-Os`
with a separate `MDZ_OUT` builds a smaller experimental variant, but does not
replace hardware testing or a space and rollback check. See [README_RU.md](README_RU.md)
for the existing device integration, security boundaries and known limitations.
