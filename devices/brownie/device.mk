# Echo Dot 4th gen (brownie), Fire OS NS6575 / 8349: Android 7.1.2, ARM32 bionic; stock mixer and Pryon (libmixerAPI.so and
# libpryon.so are byte-identical to laser's and cannoli's: devices/brownie/probe.md5, evidence/bins.txt).
TARGET := armv7a-linux-androideabi24
AUDIO := src/hassmic/audio_mixer.c
WAKE := src/hassmic/wake_pryon.c
LIBS := libmixerAPI.so libpryon.so libopus.so libz.so
# The ring is ledcontroller's, with text animations of 12 pixels like the Dots' (/system/etc/led-resources/*.animation):
# ring.c makes ours in that format, no libhmled.so shim (as laser).
# Wi-Fi motion: the same wlan_mt76x3_sdio module as laser's on the same kernel (4.9.77+, vermagic read on the unit,
# evidence/modules.txt); the CRCs of the 21 symbols laser's Module.symvers lists are identical in brownie's stock modules
# (tools/kcrc.py --modules over the 12 stock .ko of the unit, 2026-12-04: byte-identical output), so Module.symvers is
# laser's.  kconfig is the unit's own /proc/config.gz (laser's has no IKCONFIG), LOCALVERSION "+" the one edit.
# Not built here: no cross toolchain (PORTING_NOTES.md).
KMOD    := hassmic_rcpi4m
KCFLAGS := -DHM_KALLSYMS
KVER    := 4.9.77
KSRC_URL    := https://cdn.kernel.org/pub/linux/kernel/v4.x/linux-4.9.77.tar.xz
KSRC_SHA256 := 7c29bc3fb96f1e23d98f664e786dddd53a1599f56431b9b7fdfba402a4b3705c
KCONFIG := devices/brownie/kconfig
# no THREAD := 1 (laser's Thread/Zigbee radio): brownie has no GP712, no /dev/gp, no ot-rcp, no KMOD_RADIO
