# Cheesecake Fire OS 6.5.7.5 / 8349: the pinned firmware reports Android 7.1.2, SDK 25 and ARM32.
# API 24 is the existing NDK target used by the other Android 7.1.2 Echo profiles.
TARGET := armv7a-linux-androideabi24
AUDIO  := src/hassmic/audio_mixer.c
NATIVE_AUDIO_LIPC := 1
DISPLAYD := 1
WAKE   := src/hassmic/wake_pryon.c
LIBS   := libmixerAPI.so libpryon.so libopus.so libz.so
LEDSHIM := 1

# The MT7653 receive path and module ABI match Cannoli's 5.4.86 driver build.
KMOD      := hassmic_rcpi4m
KCFLAGS   := -DHM_DRIVER_SYMS
KMOD_INIT := 0xfc
KVER      := 5.4.86
KSRC_URL    := https://cdn.kernel.org/pub/linux/kernel/v5.x/linux-5.4.86.tar.xz
KSRC_SHA256 := eb36b5fc6ef7b953acba0a3e62d872e0330c4d34b38d58f5714493a4fe3b0e8b
KCONFIG   := devices/cheesecake/kconfig
