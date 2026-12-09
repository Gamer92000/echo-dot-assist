# Echo Dot 3rd gen Refresh (C78MP8)
# Fire OS NS6575, Android API 25, ARM32

TARGET := armv7a-linux-androideabi24

AUDIO := src/hassmic/audio_mixer.c
WAKE  := src/hassmic/wake_pryon.c

LIBS := libmixerAPI.so libpryon.so libopus.so libz.so
