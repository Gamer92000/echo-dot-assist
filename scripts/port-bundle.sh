#!/bin/sh
# The port's update bundle, build/<codename>/hassmic.bundle, signed with secrets/update.key (the key pair is made here
# when there is none): what firebreak's layer is packed from on the models it roots (scripts/overlay.py: a bundle of
# your own gives a layer with your update.pub in it), and what an OS builder's --port bakes into a system image as the
# factory copy (laser-os-builder).  The binaries come as ota-push.sh takes them (scripts/lib/build.sh build_binaries):
# this commit's release build from GitHub where there is no Android NDK in toolchain/ (the Echo 4's build also needs
# cmake, ninja, zig and the kernel tools), else built here; PREBUILT=1 always the release build, PREBUILT=0 always
# built here.
#   DEVICE=<codename> scripts/port-bundle.sh
set -e
cd "$(dirname "$0")/.."
. scripts/lib/device.sh; device_load
[ $# = 0 ] || die "usage: DEVICE=<codename> scripts/port-bundle.sh"
mkdir -p secrets
[ -f secrets/update.key ] || {
    python3 scripts/otatool.py keygen secrets/update.key secrets/update.pub
    echo "new update signing key: secrets/update.key (keep it, back it up)"
}
[ -f secrets/update.pub ] || die "secrets/update.key without secrets/update.pub: the layer and the OS builder take the .pub"
. scripts/lib/build.sh; build_binaries
VERSION=$(build_version)
scripts/bundle.sh secrets/update.key "$VERSION"
echo "$OUT/hassmic.bundle: $DEVICE, $VERSION"
