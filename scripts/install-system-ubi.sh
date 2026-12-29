#!/bin/sh
# Install hassmic on a model with INSTALL=twrp-ubi in devices/<codename>/device.conf (crumpet, and any later model
# of the same generation): / is squashfs on a UBI volume, read-only by construction, so there is no mounted
# filesystem to write hassmic into the way twrp-ab (donut) or running (athena) do.  scripts/install-system.sh hands
# over to this one.
#
# What this script does, and does not do:
#   - Builds a new system.img on this PC: dumps the running system volume from the Echo, unpacks it, adds
#     /system/hassmic and /system/etc/init/hassmic.rc (and, only here, the sepolicy tool and rules -- see below),
#     and repacks it.  This part is this repository's job, same as every other model.
#   - Does NOT flash that image, and does NOT unlock or root the Echo.  Both are a separate project's job
#     (device.conf's comment names it; not this repository) with its own RAM-recovery exploit and its own trust
#     boundary -- vendoring that here would make this script depend on tools this project has no business
#     depending on.  This script ends by telling you the exact command to run there.
#
# /sepolicy lives in boot.img's ramdisk here, not on the system partition, and this script never touches boot.img:
# scripts/system/boot.sh reapplies hassmic's domain to the live kernel policy at every boot instead (the su domain
# is permissive, so the write needs no policy change of its own).  For that, unlike every other model, the sepolicy
# tool and the rules it applies have to persist on the system partition (everywhere else they are a one-time
# argument to a PC-side or on-device patch and never shipped): SEPOLICY_TOOL goes in as $SYS/mp, and
# devices/$DEVICE/sepolicy.rules, scripts/system/sepolicy-hassmic.rules and scripts/system/sepolicy-mirror.sh go in
# next to it under the same names boot.sh already expects.
#
# Root cause of a bug this script exists to not repeat: an early build of this image came from an *unprivileged*
# `unsquashfs` extraction of the dumped system volume, which silently drops the stock files' real ownership and
# mode bits (unprivileged unsquashfs cannot apply them) -- not just on the new hassmic files, on every stock file
# in the image.  That hung the Echo at boot with no USB enumeration at all, many times, before the cause was found.
# The fix, and the reason every step below that touches the extracted tree needs root: always extract and repack
# with `sudo unsquashfs -xattrs` / `sudo mksquashfs`, never the plain unprivileged command.
#
# Needs: the Echo already rooted and reachable over adb (permissive su domain, SELinux Enforcing -- a separate
# project's job, not this one's); SEPOLICY_TOOL; mksquashfs and unsquashfs (squashfs-tools) runnable as root on
# this PC (a scoped NOPASSWD sudoers rule for them is enough; running this whole script as root is not needed).
#   install-system-ubi.sh               the Echo names itself (model and MAC address); name it in Home Assistant
#   install-system-ubi.sh --uninstall   hands the already-dumped STOCK image (unmodified: this install only ever
#                                        adds files, never removes or replaces any stock one) to the same flashing
#                                        tool, so the inactive slot goes back to exactly what the Echo shipped with.
#                                        Also deletes hassmic.conf, so even before you flash and reboot, boot.sh's
#                                        own early-exit already makes the running system behave like stock again.
set -e
cd "$(dirname "$0")/.."
. scripts/lib/device.sh; device_load adb
[ "$INSTALL" = twrp-ubi ] || die "$DEVICE installs with INSTALL=$INSTALL, not with this script ($DDIR/README.md)"
UNINSTALL=; [ "$1" != --uninstall ] || UNINSTALL=1
. scripts/lib/build.sh
if [ -z "$UNINSTALL" ]; then
    [ -f $SEPOLICY_TOOL ] || die "no $SEPOLICY_TOOL: lib/armeabi-v7a/libmagiskpolicy.so of Magisk v30.7's APK ($DDIR/README.md; scripts/setup.sh fetches it)"
    sudo -n /usr/bin/mksquashfs -version > /dev/null 2>&1 && sudo -n /usr/bin/unsquashfs -version 2>&1 | grep -q '^unsquashfs version' ||
        die "mksquashfs/unsquashfs must run as root without a password prompt here (a scoped NOPASSWD sudoers rule for
  /usr/bin/mksquashfs and /usr/bin/unsquashfs is enough): an unprivileged extraction silently drops the stock
  files' real ownership, which hangs the Echo at boot -- see this script's own comment at the top"
fi
[ "$(adb get-state 2>/dev/null)" = device ] || die "$DEVICE installs from the running OS only: boot it and run this again"
device_check_firmware
t() { adb shell "$@"; }
[ "$(t id -u)" = 0 ] && [ "$(t cat /proc/self/attr/current | tr -d '\0')" = u:r:su:s0 ] ||
    die "adb is not a root shell in the su domain ($(t id); $(t cat /proc/self/attr/current | tr -d '\0'))"

SYSDEV=${SYSTEM_UBI_DEV:-/dev/block/ubiblock1_1}
SYSSIZE=${SYSTEM_IMG_SIZE:-}
STOCK=$FW/system-stock.img
mkdir -p $FW
if [ "$1" = --redump ] || [ ! -s $STOCK ]; then
    echo "dumping the running system volume ($SYSDEV) ..."
    t "cat $SYSDEV" > $STOCK.new || die "could not read $SYSDEV"
    [ -z "$SYSSIZE" ] || [ "$(stat -c%s $STOCK.new)" = "$SYSSIZE" ] ||
        die "$SYSDEV is $(stat -c%s $STOCK.new) bytes, expected $SYSSIZE: wrong device, or SYSTEM_IMG_SIZE needs updating ($DDIR/device.conf)"
    mv $STOCK.new $STOCK
else
    echo "reusing $STOCK (--redump to read the Echo's system volume again)"
fi

if [ -n "$UNINSTALL" ]; then
    t "rm -f /data/local/hassmic/hassmic.conf"
    echo "deleted /data/local/hassmic/hassmic.conf: boot.sh now does nothing on its own, even before you flash and reboot"
    echo
    echo "$STOCK (the dump taken above, unmodified) is ready to flash back to the inactive slot, restoring the Echo to"
    echo "exactly what it shipped with -- this install never removed or replaced a stock file, so nothing else to undo."
    echo "With the Echo in the RAM recovery that rooted it, copy it to that project's images directory as system.img,"
    echo "alongside the same boot.img the Echo already boots, and run its own installer against the inactive slot,"
    echo "e.g. (names from that project; check its own docs for the exact ones):"
    echo "  cp $STOCK /path/to/that/project/transaction-images/system.img"
    echo "  python3 tools/install_transaction.py --adb adb --serial <recovery serial> --images /path/to/that/project/transaction-images --work <new work dir> --donor-dir <donor cache>"
    echo "Reboot normally afterwards.  Or skip flashing: hassmic.conf is already gone, so stock behaviour is already"
    echo "back on this slot; flashing $STOCK over the other, inactive slot is only needed to make the OTHER slot clean"
    echo "too (e.g. before handing the Echo to someone else, or before a future hassmic update from a known-clean base)."
    exit 0
fi

build_binaries
notice_make
mkdir -p secrets
[ -f secrets/update.key ] || { python3 scripts/otatool.py keygen secrets/update.key secrets/update.pub; echo "new update signing key: secrets/update.key (keep it, back it up)"; }

# What goes into /system/hassmic: the same set every model installs, plus -- only here -- the sepolicy tool and the
# rules boot.sh needs at every boot (see this script's comment at the top).  "mp" is SEPOLICY_TOOL under the name
# boot.sh looks for; everything else keeps its own name.
FILES="$OUT/hassmic $OUT/runas $OUT/NOTICE $(ls $OUT/plugrun $OUT/otbr-agent $OUT/otbr-agent-csl $OUT/ot-ctl $OUT/zigbeed $OUT/mixcap $OUT/mixplay $OUT/pryon_test 2>/dev/null || true) $OUT/otatool secrets/update.pub $RELEASE_PUB $DDIR/device.conf
       scripts/system/boot.sh scripts/system/main.sh scripts/system/sysinstall.sh scripts/device/lockdown.sh scripts/device/alexa-off.sh scripts/device/alexa-on.sh scripts/device/artifact-install.sh scripts/device/wifi.sh scripts/device/roam.sh
       $(echo wakealign/*.wa wakealign/*.was)"
SEPOFILES="$SEPOLICY_TOOL:mp $DDIR/sepolicy.rules:sepolicy.rules scripts/system/sepolicy-hassmic.rules:sepolicy-hassmic.rules scripts/system/sepolicy-mirror.sh:sepolicy-mirror.sh"

PRISTINE=$OUT/ubi-rootfs-pristine
rm -rf $PRISTINE
sudo -n /usr/bin/unsquashfs -xattrs -d $PRISTINE $STOCK > /dev/null
[ -f $PRISTINE/sepolicy ] && [ -d $PRISTINE/system/etc/init ] || die "$STOCK does not look right"

PSEUDO=$OUT/ubi-pseudo.txt
rm -f $PSEUDO
dirs_seen=
ensure_dirs() {   # ensure_dirs PATH: pseudo "d" lines for every directory above the file at PATH (not PATH itself,
                  # which pseudo_file declares), once each
    _p=$1; _path=
    for _c in $(echo "$_p" | tr / ' '); do
        [ -z "$_path" ] && _path=$_c || _path=$_path/$_c
        [ "$_path" = "$_p" ] && return 0
        case " $dirs_seen " in *" $_path "*) continue;; esac
        dirs_seen="$dirs_seen $_path"
        echo "$_path d 755 0 2000" >> $PSEUDO
        if [ "$_path" = system/hassmic ]; then
            echo "$_path x security.selinux=u:object_r:system_file:s0" >> $PSEUDO
        fi
    done
}
# pseudo_file DEST SRC MODE UID GID: a regular file at system/hassmic/DEST (or system/etc/init/DEST for hassmic.rc),
# its content read from SRC, with SRC's own real path so mksquashfs can "cat" it -- never SRC's basename alone,
# which breaks the moment a prebuilt tool and a repo script share a name
pseudo_file() {
    _dest=$1; _src=$2; _mode=$3; _uid=$4; _gid=$5
    ensure_dirs "$_dest"
    echo "$_dest f $_mode $_uid $_gid cat $(readlink -f "$_src")" >> $PSEUDO
    echo "$_dest x security.selinux=u:object_r:system_file:s0" >> $PSEUDO
}
for f in $FILES; do
    b=$(basename "$f")
    case "$b" in
    update.pub|release.pub|device.conf|NOTICE|*.wa|*.was) mode=644;;
    *) mode=755;;
    esac
    pseudo_file "system/hassmic/$b" "$f" "$mode" 0 2000
done
for pair in $SEPOFILES; do
    src=${pair%:*}; dest=${pair#*:}
    case "$dest" in mp|sepolicy-mirror.sh) mode=755;; *) mode=644;; esac
    pseudo_file "system/hassmic/$dest" "$src" "$mode" 0 2000
done
pseudo_file "system/etc/init/hassmic.rc" "$DDIR/hassmic.rc" 644 0 0

SYSIMG=$OUT/ubi-system-hassmic.img
rm -f $SYSIMG
sudo -n /usr/bin/mksquashfs $PRISTINE $SYSIMG.new -pf $PSEUDO -comp zstd -b 131072 -no-progress > /dev/null
sudo -n chown "$(id -u):$(id -g)" $SYSIMG.new
mv $SYSIMG.new $SYSIMG
echo "built $SYSIMG ($(stat -c%s $SYSIMG) bytes)"

printf 'ARGS="%s"\n' "$DEFAULT_ARGS" > $OUT/hassmic.conf
t "mkdir -p /data/local/hassmic"; adb push $OUT/hassmic.conf /data/local/hassmic/hassmic.conf > /dev/null
t "rm -rf /data/local/hassmic/ota; rm -f /data/local/hassmic/hassmic /data/local/hassmic/hassmic.over"      # boot.sh prefers a binary here; the fresh install wins
echo
echo "$SYSIMG is ready.  This script does not flash it (see its comment at the top): with the Echo in the RAM"
echo "recovery that rooted it, copy it to that project's images directory as system.img, alongside the same boot.img"
echo "the Echo already boots (this install never changes it), and run its own installer against the inactive slot,"
echo "e.g. (names from that project; check its own docs for the exact ones):"
echo "  cp $SYSIMG /path/to/that/project/transaction-images/system.img"
echo "  python3 tools/install_transaction.py --adb adb --serial <recovery serial> --images /path/to/that/project/transaction-images --work <new work dir> --donor-dir <donor cache>"
echo "Reboot normally afterwards; first boot of a freshly repacked image can take several minutes."
