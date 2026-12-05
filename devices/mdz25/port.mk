# Include after the root Makefile. Firmware libraries remain outside Git.
MDZ := devices/mdz25
MDZ_CC ?= aarch64-linux-gcc
MDZ_LIB ?= devices/mdz25/target-libs
MDZ_OUT ?= build/mdz25
MDZ_OPT ?= -O2
MDZ_OPUS ?= $(MDZ_LIB)/libopus.so.0.8.0
MDZ_ZLIB ?= $(MDZ_LIB)/libz.so.1.2.11
MDZ_SOURCES := $(filter-out src/hassmic/update.c,$(filter %.c,$(HASSMIC))) $(MDZ)/board.c $(MDZ)/audio_mdz25.c $(MDZ)/led_mdz25.c $(MDZ)/math_compat.c $(MDZ)/bt_pair.c $(MDZ)/update_none.c src/hassmic/wake_none.c src/hassmic/sound_none.c src/hassmic/whisper_none.c
MDZ_OBJECTS := $(addprefix $(MDZ_OUT)/obj/,$(notdir $(MDZ_SOURCES:.c=.o)))
MDZ_MBED_OBJ := $(patsubst $(MBEDTLS_DIR)/library/%.c,$(MDZ_OUT)/mbedtls/%.o,$(MBEDTLS_C))
MDZ_FLAGS := $(MDZ_OPT) -Wall -Wextra -std=gnu11 -DL09G_PORT -DMDZ25_PORT $(DEFS) $(MBEDTLS_INC) -Isdk -Isrc/include -Isrc/hassmic -Idevices/l09g/include -Idevices/l09g -I$(MDZ)

$(MDZ_OUT)/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c $(MBEDTLS_H) $(MDZ)/port.mk
	@mkdir -p $(@D)
	$(MDZ_CC) $(MDZ_OPT) $(MBEDTLS_INC) -I$(MBEDTLS_DIR)/library -c $< -o $@

define MDZ_COMPILE
$(MDZ_OUT)/obj/$(notdir $(1:.c=.o)): $(1) $(HASSMIC_H) $(MDZ)/port.mk
	@mkdir -p $$(@D)
	$(MDZ_CC) $(MDZ_FLAGS) -c $$< -o $$@
endef
$(foreach source,$(MDZ_SOURCES),$(eval $(call MDZ_COMPILE,$(source))))

$(MDZ_OUT)/hassmic: $(MDZ_OBJECTS) $(MDZ_MBED_OBJ)
	$(MDZ_CC) $(MDZ_OBJECTS) $(MDZ_MBED_OBJ) -o $@ -pthread -lm -ldl -Wl,--wrap=expf,--wrap=logf,--wrap=log2f,--wrap=powf,--wrap=explicit_bzero,--allow-shlib-undefined $(MDZ_OPUS) $(MDZ_ZLIB)

$(MDZ_OUT)/sai-bridge: $(MDZ)/sai_bridge.c
	@mkdir -p $(@D)
	$(MDZ_CC) $(MDZ_OPT) -Wall -Wextra $< -o $@ -ldl -pthread

.PHONY: mdz25
mdz25: $(MDZ_OUT)/hassmic $(MDZ_OUT)/sai-bridge $(MDZ_OUT)/mdz25-mdns $(MDZ_OUT)/bt_guard.so

$(MDZ_OUT)/mdz25-mdns: $(MDZ)/mdns.c
	@mkdir -p $(@D)
	$(MDZ_CC) $(MDZ_OPT) -Wall -Wextra $< -o $@

$(MDZ_OUT)/bt_guard.so: $(MDZ)/bt_guard_preload.c
	@mkdir -p $(@D)
	$(MDZ_CC) $(MDZ_OPT) -Wall -Wextra -shared -fPIC -pthread $< -o $@
