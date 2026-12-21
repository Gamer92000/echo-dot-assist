# Echo Dot 3rd gen refresh, 2019-2020 (crumpet), Fire OS 6574.1: armv7, Android 7.1 bionic (API 24 NDK target), same
# Amazon mixer + Pryon audio stack as donut (same hardware generation, raw NAND instead of eMMC).
TARGET  := armv7a-linux-androideabi24
AUDIO   := src/hassmic/audio_mixer.c
WAKE    := src/hassmic/wake_pryon.c
LIBS    := libmixerAPI.so libpryon.so libopus.so libz.so

# Wi-Fi motion: no kernel module built for crumpet yet (device.conf KMOD=, matching this)

# Opt in only on units where the physical switch produces digital zeros on micRaw.
ifeq ($(MIC_RAW_RING),1)
MIC_RING_SRC := src/hassmic/micring.c
endif
