# Cross-build for one Echo model, linking against that model's stock libraries.
#   make [DEVICE=donut]      device binaries into build/$(DEVICE)/, against firmware/$(DEVICE)/rootfs
# Everything model-specific comes from devices/$(DEVICE)/ (device.mk here, board.c in the daemon); see devices/README.md.
DEVICE  ?= donut
ifeq ($(wildcard devices/$(DEVICE)/device.mk),)
$(error unknown DEVICE "$(DEVICE)": no devices/$(DEVICE)/device.mk)
endif
include devices/$(DEVICE)/device.mk
# the light ring: the Dots' LEDs through ledcontroller, or a band on the screen (device.mk)
RING    ?= src/hassmic/ring.c
# a screen's UI (screen.h): screen.c runs src/ui/ (libhmui.so, loaded by scripts/device/screen.dex) where there is one
SCREEN  ?= src/hassmic/screen_none.c

NDK     ?= $(CURDIR)/toolchain/android-ndk-r21e
CC      := $(NDK)/toolchains/llvm/prebuilt/linux-x86_64/bin/$(TARGET)-clang
STOCK   := $(CURDIR)/firmware/$(DEVICE)/rootfs/system/lib
# STUBS=1: link against stand-ins for the stock libraries, built from devices/$(DEVICE)/stubs/*.syms (tools/mkstubs.sh):
# same soname, the same function names, empty.  The binaries come out byte-identical; CI builds this way, without the
# firmware.
ifeq ($(STUBS),1)
STOCK   := $(CURDIR)/build/stubs/$(DEVICE)
endif
OUT     := build/$(DEVICE)
BOARD   := devices/$(DEVICE)/board.c
# the commit id (the tags are versions: git describe would put the newest in front)
BUILD   := $(shell git describe --always --dirty --exclude='*' 2>/dev/null || echo nogit)
# "compiled" in ESPHome's device info: the commit's time rather than the clock's, so that a build can be repeated byte
# for byte (CI's release against a local one, a stub link against the firmware's: tools/mkstubs.sh)
BUILD_TIME := $(shell LC_ALL=C git log -1 --format=%cd --date=format:'%b %e %Y %H:%M:%S' 2>/dev/null || echo unknown)
# The version is the commit's time in UTC, 2026.10.02.091530: it only goes up, beta and release share it, and Home
# Assistant compares it as numbers.  A build CI publishes (RELEASE=1) reports just that; any other reports
# VERSION+BUILD (git describe), which online updates take for that version.
VERSION := $(shell TZ=UTC0 git log -1 --format=%cd --date=format-local:%Y.%m.%d.%H%M%S 2>/dev/null || echo 0)
# Where online updates look (UPDATE_REPO): this project's releases, or a fork's own (scripts/fork-release.sh)
include keys/release.conf
-include secrets/fork.conf
UPDATE_REPO := $(strip $(UPDATE_REPO))
ifneq ($(words $(UPDATE_REPO))$(findstring ",$(UPDATE_REPO))$(findstring ',$(UPDATE_REPO)),1)
$(error UPDATE_REPO "$(UPDATE_REPO)": owner/name, no quotes or spaces (keys/release.conf, secrets/fork.conf))
endif
ifeq ($(DEVICE),cannoli)
# BUILD from the sources themselves (version.py), not git describe: two builds of one dirty tree must differ, since
# factory promotion compares the bundle's VERSION (VERSION+BUILD).  The version and build time stay the commit's, as for
# every model: update.c reports VERSION to Home Assistant, which compares it with the releases (a fixed one had every
# release show as an update, installed or not).  Fixed only where git gives none (a source archive).
BUILD := $(shell python3 devices/cannoli/version.py)
ifeq ($(strip $(BUILD)),)
$(error cannot compute Cannoli source identity)
endif
ifeq ($(VERSION),0)
VERSION := 2026.11.13.000000
BUILD_TIME := Nov 13 2026 00:00:00
endif
endif
DEFS    := -DVERSION='"$(VERSION)"' -DBUILD='"$(BUILD)"' -DBUILD_TIME='"$(BUILD_TIME)"' -DREPO='"$(UPDATE_REPO)"' $(if $(RELEASE),-DRELEASE)
CFLAGS  := -O2 -Wall -Wextra -fPIE -Isrc/include $(DEFS) $(if $(CUBE),-DCUBE=1)
LDFLAGS := -pie -fuse-ld=lld -Wl,--allow-shlib-undefined -Wl,--unresolved-symbols=ignore-in-shared-libs
STOCK_LIBS = $(addprefix $(STOCK)/,$(filter $(LIBS),$(1)))

# The build id is compiled in; make must notice when it changes (a new commit), not only when sources change.
# Same for the model the PC builds stand in for (they sit in build/, not build/$(DEVICE)/).
build/.build-id: FORCE
	@mkdir -p build; echo '$(DEFS)' | cmp -s - $@ || echo '$(DEFS)' > $@
build/.device: FORCE
	@mkdir -p build; echo '$(DEVICE)' | cmp -s - $@ || echo '$(DEVICE)' > $@
FORCE:

# A model without the Amazon mixer or Pryon has no use for the tools built on them: they drop out with the library.
BIN := $(OUT)/hassmic $(OUT)/runas $(OUT)/otatool $(if $(filter %screen.c,$(SCREEN)),$(OUT)/libhmui.so) $(if $(LEDSHIM),$(OUT)/libhmled.so) \
       $(if $(filter libmixerAPI.so,$(LIBS)),$(OUT)/mixcap $(OUT)/mixplay $(OUT)/latency) \
       $(if $(filter -lOpenSLES,$(SYSLIBS)),$(OUT)/slplay) \
       $(if $(filter libpryon.so,$(LIBS)),$(OUT)/pryon_test $(OUT)/aed_test $(OUT)/whisper_test)

# The Fire TV helper and install bundle are built by scripts/cube/build.py.
# Echo-only diagnostic tools use a different Pryon ABI and are not Cube tools.
ifneq ($(CUBE),)
BIN := $(OUT)/hassmic
endif

.DEFAULT_GOAL := all
all: $(BIN)

# Kernel module for Wi-Fi motion: the Wi-Fi driver's frame levels (device.mk: KMOD, e.g. hassmic_rcpi; src/kmod/).
# Built against kernel.org's sources of the Echo's kernel version with its own config, by the compiler Amazon built that
# kernel with: arm-eabi-4.8 for the 3.18 kernels of biscuit and radar, whose config is their own (IKCONFIG, read out of
# the firmware's boot.img into devices/<codename>/kconfig: device.mk KCONFIG); aarch64-linux-android-4.9 for donut's
# 4.4, which carries none, so device.mk names a config fragment (KFRAG) that goes on top of the architecture's defconfig.  All in toolchain/ (DEVELOPMENT.md); without
# them `all` leaves the module out and says so.  The tree is prepared out of the source directory, per model.  3.18
# refuses GCC 4.8.0-4.8.2 (asm-offsets.c); the Echos' kernels were built with exactly that compiler, so that check goes,
# as in their own tree.
KVER    ?= 3.18.19
KARCH   ?= arm
KSRC    ?= $(CURDIR)/toolchain/linux-$(KVER)
KCROSS  ?= $(CURDIR)/toolchain/arm-eabi-4.8/bin/arm-eabi-
# what `make kernel-tools` downloads (scripts/kernel-tools.sh; the guided setup and CI): the sources by their checksum,
# the compiler by the digest of its files (googlesource makes its archive anew each time)
KSRC_URL    ?= https://cdn.kernel.org/pub/linux/kernel/v3.x/linux-3.18.19.tar.xz
KSRC_SHA256 ?= 3d80d3b8d98c3141d9e26f6c25d73575d688f1c1651b8076f0f2bfd76325b7c9
KCC_URL     ?= https://android.googlesource.com/platform/prebuilts/gcc/linux-x86/arm/arm-eabi-4.8/+archive/26e93f6af47f7bd3a9beb5c102a5f45e19bfa38a.tar.gz
KCC_DIGEST  ?= fcd6082697317cfa44c0b876e5ca8285a07a13c763c59c7a962e44273e0668a0
KMAKE    = $(MAKE) -s ARCH=$(KARCH) CROSS_COMPILE=$(KCROSS) HOSTCFLAGS="-fcommon -std=gnu89 -w" KCFLAGS="$(KCFLAGS)"
ifneq ($(KMOD),)
ifneq ($(and $(wildcard $(KSRC)/Makefile),$(wildcard $(KCROSS)gcc)),)
all: $(OUT)/$(KMOD).ko
else
all: kmod-missing
endif
endif
kmod-missing:
	@echo "note: $(OUT)/$(KMOD).ko not built (Wi-Fi motion on $(DEVICE)): needs $(KSRC) and $(KCROSS)gcc: make kernel-tools DEVICE=$(DEVICE)"
kernel-tools:
	$(if $(KMOD),scripts/kernel-tools.sh $(KSRC) $(KCROSS) $(KSRC_URL) $(KSRC_SHA256) $(KCC_URL) $(KCC_DIGEST))

ifneq ($(KCONFIG),)
$(OUT)/ktree/.config: $(KCONFIG)
	@mkdir -p $(OUT)/ktree
	sed -i '/GCC_VERSION >= 40800 && GCC_VERSION < 40803/,/^#endif/d' $(KSRC)/arch/arm/kernel/asm-offsets.c
	cp $< $@
	$(KMAKE) -C $(KSRC) O=$(CURDIR)/$(OUT)/ktree olddefconfig modules_prepare
else
# the fragment last: of two lines for one option, the later counts
$(OUT)/ktree/.config: $(KFRAG)
	@mkdir -p $(OUT)/ktree
	$(KMAKE) -C $(KSRC) O=$(CURDIR)/$(OUT)/ktree defconfig
	cat $< >> $@
	$(KMAKE) -C $(KSRC) O=$(CURDIR)/$(OUT)/ktree olddefconfig modules_prepare 2>&1 | grep -v -e 'override: reassigning' -e 'changes choice state' -e '^$$' || true
endif

# Module.symvers: the kernel's own CRCs where it has CONFIG_MODVERSIONS (athena, cannoli: tools/kcrc.py), for modpost;
# copied at every build of the module, so a changed list reaches it.  KMOD_INIT: where a kernel whose struct module is
# not kernel.org's reads the init pointer (cannoli: Android's common kernel), tools/kmod-init.py
$(OUT)/$(KMOD).ko: src/kmod/$(KMOD).c src/kmod/Kbuild $(OUT)/ktree/.config $(wildcard devices/$(DEVICE)/Module.symvers) \
                   $(if $(KMOD_INIT),tools/kmod-init.py)
	@mkdir -p $(OUT)/kmod
	cp src/kmod/$(KMOD).c src/kmod/Kbuild $(OUT)/kmod/
	$(if $(wildcard devices/$(DEVICE)/Module.symvers),cp devices/$(DEVICE)/Module.symvers $(OUT)/ktree/Module.symvers)
	$(KMAKE) -C $(OUT)/ktree M=$(CURDIR)/$(OUT)/kmod HM_KMOD=$(KMOD) modules 2>&1 | grep -v -e 'Module.symvers' -e 'no dependencies and modversions' || true
	$(if $(KMOD_INIT),python3 tools/kmod-init.py $(OUT)/kmod/$(KMOD).ko $(KMOD_INIT))
	cp $(OUT)/kmod/$(KMOD).ko $@

ifeq ($(STUBS),1)
# Written in the list's order, as assembly: the linker lists what it exports from the executable in the order it meets the
# names in the libraries, and the integrated assembler would sort them by name; GNU as (still in r21e) keeps them.
# Symbol table with a plain SysV hash for the same reason: a GNU hash table reorders it by bucket.
$(STOCK)/%.so: devices/$(DEVICE)/stubs/%.syms
	@mkdir -p $(STOCK)
	awk 'BEGIN { print ".syntax unified\n.arch armv7-a\n.text" } $$1 == "T" { print ".globl " $$2 "\n.type " $$2 ", %function\n" $$2 ": bx lr" } $$1 == "U" { print ".pushsection .data\n.word " $$2 "\n.popsection" }' $< > $(STOCK)/$*.s
	$(CC) -fno-integrated-as -shared -nostdlib -fuse-ld=lld -Wl,--hash-style=sysv -Wl,-soname,$*.so $(STOCK)/$*.s -o $@
else
$(STOCK)/%.so:
	@echo "missing $@: unpack the $(DEVICE) firmware first (devices/$(DEVICE)/README.md), or build with STUBS=1"; exit 1
endif

$(OUT)/mixcap $(OUT)/mixplay: $(OUT)/%: src/tools/%.c src/include/mixer_api.h src/include/netio.h $(STOCK)/libmixerAPI.so
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(STOCK)/libmixerAPI.so

# the Android models' mixplay: OpenSL ES on the music stream, as audio_android.c plays
$(OUT)/slplay: src/tools/slplay.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) -lOpenSLES

$(OUT)/latency: src/tools/latency.c src/include/mixer_api.h $(STOCK)/libmixerAPI.so
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) -lm $(STOCK)/libmixerAPI.so

# update bundles: the same source verifies + unpacks on the Echo and packs + signs on the PC
$(OUT)/otatool: src/tools/otatool.c src/third_party/monocypher.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $^ -o $@ -pie -fuse-ld=lld

build/otatool-host: src/tools/otatool.c src/third_party/monocypher.c
	@mkdir -p build
	cc -O2 -Wall $^ -o $@

$(OUT)/runas: src/tools/runas.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ -pie -fuse-ld=lld

# The screen UI (src/ui/, scene.h): a JNI library for app_process, against the NDK's libandroid (ANativeWindow) and
# libjnigraphics (AndroidBitmap); nothing of the firmware's.  The scene alone is make unit's ui_test on the PC.
UI_SCENE := src/ui/scene.c src/ui/widgets.c src/ui/face.c src/ui/drawer.c src/ui/music.c src/ui/words.c src/ui/lang.c src/ui/gfx.c
UI := src/ui/android.c src/ui/touch.c $(UI_SCENE)
# the Echo Dot 5's ledcontroller loads it (device.mk LEDSHIM, src/ledshim/ledshim.c says why)
$(OUT)/libhmled.so: src/ledshim/ledshim.c build/.build-id
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -fPIC -shared $< -o $@ -fuse-ld=lld -Wl,--no-undefined -Wl,-soname,libhmled.so -llog -ldl

$(OUT)/libhmui.so: $(UI) src/ui/scene.h src/ui/ui.h src/ui/gfx.h build/.build-id
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -fPIC -shared -Isrc/ui $(UI) -o $@ -fuse-ld=lld -Wl,--no-undefined -Wl,-soname,libhmui.so -landroid -ljnigraphics -lm

# not part of "all": what the Echo Dot 5's LEDs show, read back through libhmled.so (see the file)
$(OUT)/ledstate: src/tools/ledstate.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ -pie -fuse-ld=lld

# not part of "all": raw HCI probe on the Bluetooth controller (stop btmanagerd first, see the file)
$(OUT)/hciscan: src/tools/hciscan.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ -pie -fuse-ld=lld

# not part of "all": stands in for the Bluetooth stack on the mixer's A2DP output sockets (see the file)
$(OUT)/a2dpprobe: src/tools/a2dpprobe.c src/include/aipc_api.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ -pie -fuse-ld=lld -ldl

# not part of "all": LD_PRELOAD shim to see a stock daemon's libcurl requests (see the file)
$(OUT)/libcurlspy.so: src/tools/curlspy.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -fPIC -shared $< -o $@ -fuse-ld=lld -ldl

# not part of "all": what the Echo's device attestation HAL answers (the key, its fields, a signature), for the
# questions dha.c was written against
$(OUT)/dha_test: src/tools/dha_test.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ -pie -fuse-ld=lld -ldl

$(OUT)/pryon_test: src/tools/pryon_test.c src/include/pryon_api.h $(STOCK)/libpryon.so $(STOCK)/libz.so
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(STOCK)/libpryon.so $(STOCK)/libz.so

$(OUT)/aed_test: src/tools/aed_test.c src/include/pryon_api.h $(STOCK)/libpryon.so
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(STOCK)/libpryon.so

$(OUT)/whisper_test: src/tools/whisper_test.c src/include/pryon_api.h $(STOCK)/libpryon.so
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(STOCK)/libpryon.so

# Sound detection (sound.h) runs on the same engine as the wake word: a model with Pryon has it, the PC build fakes it.
SOUND := $(if $(CUBE),src/hassmic/sound_none.c,$(if $(filter %wake_pryon.c,$(WAKE)),src/hassmic/sound_pryon.c,src/hassmic/sound_none.c))
# So does whisper detection (whisper.h), with a model from Amazon (scripts/artifacts.sh).
WHISPER := $(if $(CUBE),src/hassmic/whisper_none.c,$(if $(filter %wake_pryon.c,$(WAKE)),src/hassmic/whisper_pryon.c,src/hassmic/whisper_none.c))

RNNOISE := $(addprefix src/third_party/rnnoise/,denoise.c rnn.c rnn_data.c pitch.c kiss_fft.c celt_lpc.c)
HASSMIC := src/hassmic/main.c src/hassmic/wyoming.c src/hassmic/proto_wyoming.c src/hassmic/proto_esphome.c src/hassmic/buttons.c $(RING) $(SCREEN) src/hassmic/ringdesign.c src/hassmic/ringlive.c src/hassmic/musiclight.c src/hassmic/ledq.c \
           src/hassmic/sendspin.c src/hassmic/mass.c src/hassmic/json.c src/hassmic/arb.c src/hassmic/dropin.c src/hassmic/call.c src/hassmic/duck.c src/hassmic/ringstop.c src/hassmic/ble.c src/hassmic/ble_crypto.c src/hassmic/a2dp.c src/hassmic/a2dp_codecs.c src/hassmic/sbc.c src/hassmic/btout.c src/hassmic/ota.c src/hassmic/update.c src/hassmic/https.c src/hassmic/adbwifi.c src/hassmic/wifi.c src/hassmic/netaddr.c src/hassmic/improv.c src/hassmic/wifimotion.c src/hassmic/spkgain.c src/hassmic/ws.c src/hassmic/net.c src/hassmic/noise.c src/hassmic/hash.c src/hassmic/sounds.c src/hassmic/soundpack.c src/hassmic/micgain.c src/hassmic/micend.c src/hassmic/afemeta.c src/hassmic/wordtail.c src/hassmic/wakealign.c src/hassmic/micdenoise.c src/hassmic/earsup.c src/hassmic/settings.c src/hassmic/web.c src/hassmic/artifacts.c src/hassmic/dha.c src/hassmic/afe_parcel.c src/hassmic/davs.c src/hassmic/diag.c src/hassmic/clock.c src/hassmic/tz.c src/hassmic/apcountry.c src/hassmic/geo.c build/geo_data.c src/hassmic/statefile.c src/hassmic/volcurve.c src/hassmic/resample.c build/web_assets.c \
           src/hassmic/wake.c src/hassmic/wake_mww.c src/hassmic/mww_features.c src/hassmic/mww_model.c src/hassmic/mww_store.c \
           src/third_party/monocypher.c src/third_party/freeaptx.c $(RNNOISE)
HASSMIC_H := $(wildcard src/hassmic/*.h src/include/*.h) build/.build-id

# The settings page (web.c), gzip'd into the binary
WEB := web/index.html:/ web/app.js:/app.js web/crypto.js:/crypto.js web/tar.js:/tar.js web/loudness.js:/loudness.js web/matrix.js:/matrix.js web/ring.js:/ring.js
# The countries' borders (geo.c; geo/README.md), built in as they are
build/geo_data.c: tools/geo/embed.py geo/borders.bin
	@mkdir -p build
	python3 tools/geo/embed.py $@ geo/borders.bin

build/web_assets.c: tools/embed.py $(foreach w,$(WEB),$(firstword $(subst :, ,$(w))))
	@mkdir -p build
	python3 tools/embed.py $@ $(WEB)

# SYSLIBS (device.mk): NDK system libraries a backend needs beside the stock ones (-lOpenSLES on checkers): they come
# with the NDK, so no stubs are needed for them.
$(OUT)/hassmic: $(HASSMIC) $(BOARD) $(AUDIO) $(WAKE) $(SOUND) $(WHISPER) $(HASSMIC_H) $(addprefix $(STOCK)/,$(LIBS))
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -Isrc/hassmic $(filter %.c,$^) -o $@ $(LDFLAGS) -lm -ldl $(SYSLIBS) $(addprefix $(STOCK)/,$(LIBS))

# PC build for protocol tests: file audio backend, no wake word (SIGUSR1 triggers), fake sound and whisper detection, identity of $(DEVICE).
build/hassmic-host: $(HASSMIC) $(BOARD) src/hassmic/audio_file.c src/hassmic/wake_none.c src/hassmic/sound_none.c src/hassmic/whisper_none.c $(HASSMIC_H) build/.device
	@mkdir -p build
	cc -O2 -Wall -Wextra $(DEFS) -Isrc/include -Isrc/hassmic $(filter %.c,$^) -o $@ -lpthread -lm -ldl -lopus -lz

# The same with a screen whatever $(DEVICE) has (screen.c, the band): tests/fake_screen.py, with a stand-in UI.
build/hassmic-host-screen: $(filter-out $(RING) $(SCREEN),$(HASSMIC)) src/hassmic/ring_band.c src/hassmic/screen.c $(BOARD) src/hassmic/audio_file.c src/hassmic/wake_none.c src/hassmic/sound_none.c src/hassmic/whisper_none.c $(HASSMIC_H) build/.device
	@mkdir -p build
	cc -O2 -Wall -Wextra $(DEFS) -Isrc/include -Isrc/hassmic $(filter %.c,$^) -o $@ -lpthread -lm -ldl -lopus -lz

# ARM build with file audio but the device's wake word engine, for running under qemu-arm (tools/qrun.sh).
$(OUT)/hassmic-qemu: $(HASSMIC) $(BOARD) src/hassmic/audio_file.c $(WAKE) $(SOUND) $(WHISPER) $(HASSMIC_H) $(call STOCK_LIBS,libpryon.so libopus.so libz.so)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -Isrc/hassmic $(filter %.c,$^) -o $@ $(LDFLAGS) -lm -ldl $(call STOCK_LIBS,libpryon.so libopus.so libz.so)

host: build/hassmic-host build/hassmic-host-screen $(OUT)/hassmic-qemu build/otatool-host

# Building blocks of the Sendspin client, checked against reference implementations (aiohttp, python noiseprotocol).
UNIT := src/hassmic/hash.c src/hassmic/ws.c src/hassmic/net.c src/hassmic/noise.c src/third_party/monocypher.c
# One target per test, so make -j unit runs them side by side (tests/run.py does: most of them wait or compile).
UNIT_TESTS := hash ws noise ble_crypto micgain micend afemeta wordtail wakealign wifimotion spkgain tz apcountry geo statefile ledq micdenoise earsup dha_jwt a2dp_codecs \
	sbc web_crypto web_tar web_soundpack web_matrix web_loudness ring_pack mww blueprint_dropin buttons buttons_privacy buttons_grab afe_parcel lux ring_band ringlive ringviz sounds wifictl ringbar volcurve band_map setup_wipe firmware kiosk backlight alexaoff \
	screen ui touch json pb uninstall_boot sysinstall_aligners resample fork_release cube_audio cube_routing cube_identity
unit: $(addprefix unit-,$(UNIT_TESTS))
unit-hash:
	@mkdir -p build
	cc -O2 -Wall -Isrc/hassmic -Isrc/include tests/unit/hash_test.c $(UNIT) -lpthread -o build/hash_test && build/hash_test
unit-ws:
	@mkdir -p build
	cc -O2 -Wall -D_GNU_SOURCE -Isrc/hassmic -Isrc/include -include stdlib.h tests/unit/ws_test.c $(UNIT) -lpthread -o build/ws_test
	.venv/bin/python tests/unit/ws_ref.py build/ws_test
unit-noise:
	@mkdir -p build
	cc -O2 -Wall -Isrc/hassmic -Isrc/include tests/unit/noise_test.c $(UNIT) -lpthread -o build/noise_test
	.venv/bin/python tests/unit/noise_ref.py build/noise_test
unit-ble_crypto:
	@mkdir -p build
	cc -O2 -Wall -Isrc/hassmic tests/unit/ble_crypto_test.c src/hassmic/ble_crypto.c -o build/ble_crypto_test && build/ble_crypto_test
unit-micgain:
	@mkdir -p build
	cc -O2 -Wall -Isrc/hassmic tests/unit/micgain_test.c src/hassmic/micgain.c -lm -o build/micgain_test && build/micgain_test
unit-micend:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/micend_test.c src/hassmic/micend.c -lm -o build/micend_test && build/micend_test
unit-afemeta:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/afemeta_test.c src/hassmic/afemeta.c -o build/afemeta_test && build/afemeta_test
unit-wordtail:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/wordtail_test.c src/hassmic/wordtail.c -lm -o build/wordtail_test && build/wordtail_test
unit-wakealign:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/wakealign_test.c src/hassmic/wakealign.c src/hassmic/statefile.c -lm -o build/wakealign_test
	.venv/bin/python tests/unit/wakealign_ref.py build/wakealign_test
unit-wifimotion:
	@mkdir -p build
	cc -O2 -Wall -Isrc/hassmic tests/unit/wifimotion_test.c src/hassmic/wifimotion.c -lpthread -lm -o build/wifimotion_test && build/wifimotion_test
unit-spkgain:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/spkgain_test.c src/hassmic/spkgain.c -lpthread -o build/spkgain_test && build/spkgain_test
unit-tz:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/tz_test.c src/hassmic/tz.c -o build/tz_test && .venv/bin/python tests/unit/tz_ref.py build/tz_test
unit-apcountry:
	@mkdir -p build
	cc -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -Isrc/hassmic tests/unit/apcountry_test.c src/hassmic/apcountry.c -o build/apcountry_test && build/apcountry_test

unit-geo: build/geo_data.c
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/geo_test.c src/hassmic/geo.c build/geo_data.c -lz -lm -o build/geo_test && .venv/bin/python tests/unit/geo_ref.py build/geo_test

unit-statefile:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/statefile_test.c src/hassmic/statefile.c -Wl,--wrap=fsync,--wrap=rename -lpthread -o build/statefile_test && build/statefile_test
unit-ledq:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/ledq_test.c src/hassmic/ledq.c -lpthread -o build/ledq_test && build/ledq_test
unit-micdenoise:
	@mkdir -p build
	cc -O2 -Wall -Isrc/hassmic tests/unit/micdenoise_test.c src/hassmic/micdenoise.c $(RNNOISE) -lm -o build/micdenoise_test && build/micdenoise_test
unit-earsup:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/earsup_test.c src/hassmic/earsup.c -lpthread -lm -o build/earsup_test && build/earsup_test
unit-dha_jwt:
	@mkdir -p build
	cc -O2 -Wall -Isrc/hassmic -Isrc/include -include stdlib.h tests/unit/dha_hal_fake.c -shared -fPIC -o build/dha_hal_fake.so
	cc -O2 -Wall -Isrc/hassmic -Isrc/include tests/unit/dha_jwt_test.c src/hassmic/dha.c src/hassmic/afe_parcel.c src/hassmic/hash.c -o build/dha_jwt_test -ldl && build/dha_jwt_test build/dha_hal_fake.so && build/dha_jwt_test --service && build/dha_jwt_test --service2
unit-a2dp_codecs:
	@mkdir -p build
	cc -O2 -Wall -Isrc/hassmic tests/unit/a2dp_codecs_test.c src/hassmic/a2dp_codecs.c src/hassmic/sbc.c src/third_party/freeaptx.c -lm -ldl -lopus -o build/a2dp_codecs_test && build/a2dp_codecs_test
unit-sbc:
	if command -v sbcenc >/dev/null; then tests/unit/sbc_ref.sh; else echo "sbc: sbcenc/sbcdec (package sbc) missing, skipped"; fi
unit-web_crypto:
	if command -v node >/dev/null; then .venv/bin/python tests/unit/web_crypto_test.py; elif [ -n "$$CI" ]; then echo "web crypto: node missing"; exit 1; else echo "web crypto: node missing, skipped"; fi
unit-kiosk:
	.venv/bin/python tests/unit/kiosk_test.py
unit-backlight:
	.venv/bin/python tests/unit/backlight_test.py
unit-alexaoff:
	.venv/bin/python tests/unit/alexaoff_test.py
unit-web_soundpack:
	if command -v node >/dev/null; then .venv/bin/python tests/unit/web_soundpack_test.py; else echo "web sound pack: node missing, skipped"; fi

unit-web_tar:
	if command -v node >/dev/null; then .venv/bin/python tests/unit/web_tar_test.py; else echo "web tar: node missing, skipped"; fi
unit-web_matrix:
	if command -v node >/dev/null; then .venv/bin/python tests/unit/web_matrix_test.py; else echo "web matrix: node missing, skipped"; fi
# the page's timer sound level (web/loudness.js) against BS.1770, and main.c's ring beep at Alexa's level
unit-web_loudness:
	if command -v node >/dev/null; then .venv/bin/python tests/unit/web_loudness_test.py; elif [ -n "$$CI" ]; then echo "web loudness: node missing"; exit 1; else echo "web loudness: node missing, skipped"; fi
unit-setup_wipe:
	bash tests/unit/setup_wipe_test.sh
# a fork's own releases (scripts/fork-release.sh, keys/release.conf, secrets/fork.conf), against a stand-in gh
unit-fork_release:
	bash tests/unit/fork_release_test.sh
# which firmware hassmic goes onto (device.sh firmware_ok, device_check_firmware; setup's firmware_accept), PR #98
unit-firmware:
	bash tests/unit/firmware_test.sh
unit-uninstall_boot:
	bash tests/unit/uninstall_boot_test.sh
# the wake word aligners onto /system: the installers stage them, sysinstall.sh where they fit
unit-sysinstall_aligners:
	bash tests/unit/sysinstall_aligners_test.sh
unit-ring_pack:
	if command -v node >/dev/null; then node tests/unit/ring_pack_test.js; else echo "ring packs: node missing, skipped"; fi
unit-mww:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/mww_test.c src/hassmic/mww_features.c src/hassmic/mww_model.c -lm -o build/mww_test
	.venv/bin/python tests/unit/mww_ref.py build/mww_test
unit-blueprint_dropin:
	.venv/bin/python tests/blueprint_dropin.py
unit-buttons:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/buttons_test.c src/hassmic/buttons.c -lpthread -o build/buttons_test && build/buttons_test build/buttons_test.fifo
unit-buttons_privacy:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/buttons_privacy_test.c src/hassmic/buttons.c -lpthread -o build/buttons_privacy_test && build/buttons_privacy_test build/buttons_privacy.fifo
unit-buttons_grab:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/buttons_grab_test.c src/hassmic/buttons.c -Wl,--wrap=ioctl -lpthread -o build/buttons_grab_test && build/buttons_grab_test build/buttons_grab.fifo && build/buttons_grab_test build/buttons_grab.fifo nokey
unit-afe_parcel:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/afe_parcel_test.c src/hassmic/afe_parcel.c -o build/afe_parcel_test && build/afe_parcel_test
unit-lux:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/lux_test.c -lm -o build/lux_test && build/lux_test
# What the live ring's music effects make of a track, without an Echo (tools/ringviz.py, tools/ringmusic.py)
build/ringviz: tools/ringviz.c src/hassmic/ringlive.c src/hassmic/musiclight.c src/hassmic/ringdesign.c src/hassmic/json.c src/hassmic/statefile.c $(HASSMIC_H)
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tools/ringviz.c src/hassmic/ringlive.c src/hassmic/musiclight.c src/hassmic/ringdesign.c src/hassmic/json.c src/hassmic/statefile.c -lm -lpthread -o $@
unit-ringviz: build/ringviz
	@mkdir -p build/viz
	.venv/bin/python tools/ringmusic.py build/viz/track.raw build/viz/truth.json
	build/ringviz build/viz/track.raw build/viz
	.venv/bin/python tools/ringviz.py build/viz build/viz/truth.json --check
unit-ringlive:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/ringlive_test.c src/hassmic/ringlive.c src/hassmic/musiclight.c src/hassmic/ringdesign.c src/hassmic/json.c src/hassmic/statefile.c -lm -lpthread -o build/ringlive_test && build/ringlive_test
	python3 tests/unit/ringlive_conf.py
unit-ring_band:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/ring_band_test.c src/hassmic/ring_band.c src/hassmic/afe_parcel.c src/hassmic/screen_none.c src/hassmic/ringdesign.c src/hassmic/statefile.c -lm -lpthread -o build/ring_band_test && build/ring_band_test
# volcurve.c with each model's board.c: each names its curve, measured on it or the Dot 2's as a stand-in (a todo line)
unit-volcurve:
	@mkdir -p build
	for d in $(patsubst devices/%/board.c,%,$(wildcard devices/*/board.c)); do \
	  cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/volcurve_test.c src/hassmic/volcurve.c devices/$$d/board.c -lm -o build/volcurve_$$d && build/volcurve_$$d || exit 1; done
# Sendspin's rate (resample.c): the resampler against the true sine, chunk sizes, its lag; the servo against a model
# of the Echo Show 5's queue with its clock off
unit-resample:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/resample_test.c src/hassmic/resample.c -lm -o build/resample_test && build/resample_test
# the page's band (web/ring.js) against ring_band.c's, pixel for pixel
unit-band_map:
	if command -v node >/dev/null; then .venv/bin/python tests/unit/band_map_test.py; elif [ -n "$$CI" ]; then echo "band map: node missing"; exit 1; else echo "band map: node missing, skipped"; fi
unit-sounds:
	@mkdir -p build
	python3 tests/unit/sounds_zip.py build/sounds_dir build/sounds_test.zip
	cc -O2 -Wall -Wextra -DSYNTH -Isrc/hassmic tests/unit/sounds_test.c src/hassmic/sounds.c src/hassmic/statefile.c -o build/sounds_test && build/sounds_test synth build/sounds_dir build/sounds_test.zip
	if [ -d firmware/checkers/rootfs/system/priv-app ]; then cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/sounds_test.c src/hassmic/sounds.c src/hassmic/statefile.c src/hassmic/volcurve.c devices/checkers/board.c -o build/sounds_checkers && HASSMIC_EARCON_ROOT=firmware/checkers/rootfs build/sounds_checkers; else echo "sounds: firmware/checkers not unpacked, its apps' sounds skipped"; fi
	if [ -d firmware/cronos/rootfs/system/priv-app ]; then cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/sounds_test.c src/hassmic/sounds.c src/hassmic/statefile.c src/hassmic/volcurve.c devices/cronos/board.c -o build/sounds_cronos && HASSMIC_EARCON_ROOT=firmware/cronos/rootfs build/sounds_cronos; else echo "sounds: firmware/cronos not unpacked, its apps' sounds skipped"; fi
	if [ -d firmware/athena/rootfs/system/priv-app ]; then cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/sounds_test.c src/hassmic/sounds.c src/hassmic/statefile.c src/hassmic/volcurve.c devices/athena/board.c -o build/sounds_athena && HASSMIC_EARCON_ROOT=firmware/athena/rootfs build/sounds_athena; else echo "sounds: firmware/athena not unpacked, its apps' sounds skipped"; fi
# the dex programs against each model's own firmware that runs them, where it is unpacked here (CI: the dex only):
# wifictl.dex where Android's framework runs (device.conf ANDROID), ringbar.dex with the band (SCREEN_BAND)
frameworks = $(foreach m,$(patsubst devices/%/device.conf,%,$(shell grep -l '^$(1)' devices/*/device.conf)),$(if $(wildcard firmware/$(m)/rootfs/system/framework),--framework=firmware/$(m)/rootfs))
unit-wifictl:
	.venv/bin/python tools/mkwifictl.py --check $(call frameworks,ANDROID=1)
	.venv/bin/python tests/unit/wifictl_run.py
unit-ringbar:
	.venv/bin/python tools/mkringbar.py --check $(call frameworks,SCREEN_BAND=1)
	.venv/bin/python tests/unit/ringbar_run.py
# every model with the screen UI (device.mk SCREEN), against its own firmware where that is unpacked here (CI: the dex only)
SCREEN_MODELS := $(patsubst devices/%/device.mk,%,$(shell grep -l '^SCREEN ' devices/*/device.mk))
unit-screen:
	.venv/bin/python tools/mkscreen.py --check $(foreach m,$(SCREEN_MODELS),$(if $(wildcard firmware/$(m)/rootfs/system/framework),--framework=firmware/$(m)/rootfs))
# the screen UI as pictures, on the PC (FreeType, the firmware's Roboto): tools/uishot.c says how
build/uishot: tools/uishot.c $(UI_SCENE) src/ui/scene.h src/ui/ui.h src/ui/gfx.h
	@mkdir -p build
	cc -O2 -Wall -Wextra $$(pkg-config --cflags freetype2) tools/uishot.c $(UI_SCENE) -o $@ $$(pkg-config --libs freetype2) -lz -lm
unit-json:
	@mkdir -p build
	cc -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all tests/unit/json_test.c src/hassmic/json.c -o build/json_test && build/json_test
# the ESPHome API's protobuf reader (pb.h) on what anyone on the network may send
unit-pb:
	@mkdir -p build
	cc -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -Isrc/hassmic tests/unit/pb_test.c -o build/pb_test && build/pb_test
unit-ui:
	@mkdir -p build
	cc -O2 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all tests/unit/ui_test.c $(UI_SCENE) -lm -o build/ui_test && build/ui_test
unit-touch:
	@mkdir -p build
	cc -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all tests/unit/touch_test.c src/ui/touch.c -o build/touch_test && build/touch_test

# what the daemon reports, and what bundles are called (ota-push.sh, CI)
version:
	@echo $(VERSION)$(if $(RELEASE),,+$(BUILD))

clean:
	rm -rf build

.PHONY: all host unit $(addprefix unit-,$(UNIT_TESTS)) version clean kmod-missing kernel-tools FORCE

# Cube adapter with a local fake helper; no Android device or audio output.
unit-cube_audio:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/unit/cube_audio_test.c src/hassmic/audio_cube.c src/hassmic/statefile.c -lpthread -lm -o build/cube_audio_test && build/cube_audio_test

# Cube-only protocol test executable: never run against a real helper/device.
build/hassmic-routing-host: $(HASSMIC) devices/gazelle/board.c src/hassmic/audio_cube.c src/hassmic/wake_none.c src/hassmic/sound_none.c src/hassmic/whisper_none.c $(HASSMIC_H)
	@mkdir -p build
	cc -O2 -Wall -Wextra -DCUBE=1 $(DEFS) -Isrc/include -Isrc/hassmic $(filter %.c,$^) -o $@ -lpthread -lm -ldl -lopus -lz

unit-cube_routing:
	@mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/hassmic tests/cube_routing_test.c src/hassmic/audio_cube.c src/hassmic/statefile.c -lpthread -lm -o build/cube_routing_test && build/cube_routing_test

unit-cube_identity:
	@mkdir -p build
	cc -O2 -Wall -Wextra -DCUBE_NET_ROOT='"."' -Isrc/hassmic tests/unit/cube_identity_test.c src/hassmic/audio_cube.c src/hassmic/statefile.c -lpthread -lm -o build/cube_identity_test && build/cube_identity_test
