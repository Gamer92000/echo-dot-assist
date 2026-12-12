# Echo Dot 4th gen 2020 (brownie), Fire OS NS6575 / 8349: Android 7.1.2, ARM32 bionic; stock mixer and Pryon.
TARGET := armv7a-linux-androideabi24
AUDIO := src/hassmic/audio_mixer.c
WAKE := src/hassmic/wake_pryon.c
LIBS := libmixerAPI.so libpryon.so libopus.so libz.so
# The ring is ledcontroller's, with text animations like laser's (/system/etc/led-resources/*.animation, 206 of them):
# ring.c makes ours in that format, so none of cannoli's binary ones and no libhmled.so shim.
# Wi-Fi motion: laser's wlan_mt76x3_sdio.ko (MT7663) on the same kernel, read out of the firmware's (not run
# yet): its nicRxFillRFB and nicRxGetRcpiValueFromRxv are laser's instruction for instruction, and nicRxProcessDataPacket
# calls nicRxFillRFB once (+0x6c), so src/kmod/hassmic_rcpi4m.c with its 32-bit defaults.  Kernel 4.9.77+ (32-bit ARM),
# Amazon's MediaTek tree: its own IKCONFIG this time (devices/brownie/kconfig says what changed), AOSP's arm-eabi-4.8.
# The kernel's CRCs from its own image (tools/kcrc.py on boot.img, 649 of them checked against the stock modules), the
# same as laser's for every symbol the module imports; HM_KALLSYMS all the same, as laser's (Amazon's file_operations).
KMOD    := hassmic_rcpi4m
KCFLAGS := -DHM_KALLSYMS
KVER    := 4.9.77
KSRC_URL    := https://cdn.kernel.org/pub/linux/kernel/v4.x/linux-4.9.77.tar.xz
KSRC_SHA256 := 7c29bc3fb96f1e23d98f664e786dddd53a1599f56431b9b7fdfba402a4b3705c
KCONFIG := devices/brownie/kconfig
