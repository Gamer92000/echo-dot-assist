#!/bin/sh
# Requires a musl 1.2 ARM cross compiler and qemu-arm; never sets the host clock.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../../../.." && pwd)
cc=${MISTO_CC:-arm-linux-musleabi-gcc}
qemu=${QEMU_ARM:-qemu-arm}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cd "$root"
common='-static -march=armv7-a -ffunction-sections -fdata-sections -DMISTO_BUILD'
# Literal quotes are part of these macro values, as in the normal build.
# shellcheck disable=SC2086
"$cc" $common -DVERSION='"test"' -DBUILD='"test"' -Isrc/hassmic -Isrc/include -Isdk \
    src/hassmic/clock.c devices/misto/echoroot/tests/clock-misto.c \
    -Wl,--gc-sections,--wrap=__time64,--wrap=__clock_gettime64,--wrap=__clock_settime64 \
    -lpthread -lm -o "$tmp/clock"
"$qemu" "$tmp/clock"
# shellcheck disable=SC2086
"$cc" $common -DVERSION='"test"' -DBUILD='"test"' -Isrc/hassmic -Isrc/include -Isdk \
    -Isrc/third_party/mbedtls/include -Isrc/third_party/mbedtls \
    -DMBEDTLS_CONFIG_FILE='"hassmic_config.h"' src/hassmic/update.c \
    devices/misto/echoroot/tests/update-misto.c -Wl,--gc-sections -lpthread -o "$tmp/update"
"$qemu" "$tmp/update"
echo 'Echo 1 clock and update checks passed'
