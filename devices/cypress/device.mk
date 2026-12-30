# Echo Show 15 2nd gen 2024 (cypress), Fire OS 7575.1 (PS75751.7860N): armv7 (32-bit userland of an Amlogic
# MT7961/Amlogic SoC on a 5.4.125-amlogic kernel), Android 9 bionic (API 28 on the device, API 24 NDK target).
# No Amazon mixer daemon: libasp runs inside the audio HAL, so audio goes through Android's AudioRecord/AudioTrack via
# OpenSL ES (audio_android.c). libpryon.so, libopus.so and libz.so are the firmware's own.
TARGET  := armv7a-linux-androideabi24
AUDIO   := src/hassmic/audio_android.c
WAKE    := src/hassmic/wake_pryon.c
LIBS    := libpryon.so libopus.so libz.so
# No LED ring: the ring as a band along the bottom of the screen (ring_band.c, ringbar.dex)
RING    := src/hassmic/ring_band.c
# hassmic's screen UI (a face, Music Assistant, a drawer; screen.c), Android 9 framework
SCREEN  := src/hassmic/screen.c
SYSLIBS := -lOpenSLES
