#!/bin/sh
# What a model's update bundle holds, apart from its version: CI publishes it beside each bundle and publishes a beta only
# when it differs from the newest release's, so a commit that changes only CI or the docs offers Echos nothing.
#   [DEVICE=<codename>] scripts/content-id.sh [make variables, e.g. STUBS=1]     -> prints a sha256
# Needs that model's build in build/<codename>/ (make all). hassmic is the only file with the version in it (VERSION,
# BUILD, BUILD_TIME, and BUILD_EPOCH, the commit's time as a number: left out, every commit was a new beta), so it is
# built again with those fixed, beside copies of the rest, and that is packed with version 0. Packing is deterministic
# (version line, then each file's name, mode, size and bytes) and builds repeat byte for byte (Wi-Fi motion's module
# at the same path only, as in CI: its debug info names the build folder); the key is a throwaway, since only the
# bundle is hashed, not its signature.
# On the models firebreak roots (device.conf LAYER=1: the Echo Dot 5, cannoli, with clock, cheesecake,
# the Dot 4, brownie, and the Echo 4, laser) what CI publishes besides the bundle is firebreak's layer (scripts/overlay.py): the bundle's files, the release
# key and the policy files, so the layer is hashed there, and a change to a rule or to the mirror script publishes too.
set -e
cd "$(dirname "$0")/.."
. scripts/lib/device.sh; device_load
N=build/$DEVICE-content
rm -rf $N; mkdir -p $N
# not 'hassmic*': that left out Wi-Fi motion's module (hassmic_rcpi*.ko), so a change to it alone published no beta
find $OUT -maxdepth 1 -type f ! -name hassmic ! -name 'hassmic.bundle*' -exec cp -p {} $N/ \;
make -s DEVICE=$DEVICE RELEASE=1 OUT=$N VERSION=0 BUILD=0 BUILD_TIME=0 BUILD_EPOCH=0 "$@" $N/hassmic >&2
python3 scripts/otatool.py keygen $N/throwaway.key $N/throwaway.pub > /dev/null
BUNDLE_FROM=$N scripts/bundle.sh $N/throwaway.key 0 > /dev/null
if [ "${LAYER:-}" = 1 ]; then
    scripts/overlay.py pack $N/hassmic.bundle $N/overlay.zip "$RELEASE_PUB" > /dev/null
    sha256sum $N/overlay.zip | cut -d' ' -f1
else
    sha256sum $N/hassmic.bundle | cut -d' ' -f1
fi
