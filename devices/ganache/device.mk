# Echo Dot 4th gen with clock 2020 (ganache), Fire OS NS6575 / 8349: Android 7.1.2, ARM32 bionic; stock mixer and
# Pryon, as brownie's (the audio libraries byte for byte brownie's, devices/ganache/probe.md5).
TARGET := armv7a-linux-androideabi24
AUDIO := src/hassmic/audio_mixer.c
WAKE := src/hassmic/wake_pryon.c
LIBS := libmixerAPI.so libpryon.so libopus.so libz.so
# The ring is ledcontroller's, with text animations like laser's and brownie's (/system/etc/led-resources/*.animation,
# 206 of them): ring.c makes ours in that format, so none of cannoli's binary ones and no libhmled.so shim.  The clock
# display's chip (lp5036@30) is not ledcontroller's: hassmic drives it itself (segclock.c, board.c clock_frame), and
# stock's displayd is stopped while hassmic runs (device.conf CLOCK_SERVICE).
# Wi-Fi motion: the same wlan_mt76x3_sdio.ko (MT7663) as laser's and brownie's, read out of ganache's own firmware
# (not run yet): it imports nicRxFillRFB and nicRxGetRcpiValueFromRxv like theirs, so src/kmod/hassmic_rcpi4m.c with
# its 32-bit defaults.  Kernel 4.9.77+ (32-bit ARM), Amazon's MediaTek tree, the same as brownie's: ganache's own
# IKCONFIG (devices/ganache/kconfig says what changed and that it is brownie's but the three changes), AOSP's
# arm-eabi-4.8.  The kernel's CRCs from ganache's own image (tools/kcrc.py on its boot.img's vmlinux: all 21 the
# module imports are ganache's, and every stock module in its rootfs agrees with them — 465 and 184 of the kernel's
# two export runs checked against the twelve); the file is brownie's Module.symvers byte for byte (laser's differ only
# in kallsyms_lookup_name's kind, EXPORT_SYMBOL there, EXPORT_SYMBOL_GPL here and on brownie's); HM_KALLSYMS all the
# same, as laser's and brownie's (Amazon's file_operations).
KMOD    := hassmic_rcpi4m
KCFLAGS := -DHM_KALLSYMS
KVER    := 4.9.77
KSRC_URL    := https://cdn.kernel.org/pub/linux/kernel/v4.x/linux-4.9.77.tar.xz
KSRC_SHA256 := 7c29bc3fb96f1e23d98f664e786dddd53a1599f56431b9b7fdfba402a4b3705c
KCONFIG := devices/ganache/kconfig
