# Guided installation for the Echo Dot 4th gen (brownie), run by scripts/setup.sh (bash, from the repository root,
# with device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to
# this file.  Everything but the wiring is scripts/lib/firebreak.sh's, shared with the Echo Dot 5s and the Echo 4.
#
# A guided setup with this order of steps installed two Echo Dot 4s (PR #456, 2026-12-25 and 28), the shared steps a
# third (2026-12-30), after a `firebreak stock` by hand: it came on a build older than any gamer-firebreak knows.

ECHO="Echo Dot 4"
BUILD_TOOLS=
# every build's boot.img gamer-firebreak pins for this model (its devices/brownie.py, 2026-12-30), 8349 first.  boot_a is
# a UBI volume, found by its name
_boot_a='/dev/$(cd /sys/class/ubi && grep -lx boot_a ubi0_*/name | cut -d/ -f1)'
STOCK_BOOT="8349 11161600 32d150fe98eccdfbab264aea94c7c8963c9f0aa1b351dcb55aa6c951c273b69a $_boot_a
8888 11161600 ac72f7403c0c8a90e2fd6aa40433ff751decee29d1b58b0193de1df066583876 $_boot_a
8344 11161600 f17732b4a7552732e4357a570deac5df222c66d55fe8419daaf733e58a9fa81d $_boot_a
8338 11161600 758d48e2af6139f232039b95e384df069091701ac8912f37f5644d0466d9155c $_boot_a
8149 11161600 f0c3da025135e69eba80a96bf8057efc7428e6ac7c2d1353f8a9a57032d6b19f $_boot_a
6562 11157504 ce8582bf8b6a72350cbc37208b1f0c8601303b2cd67671689c00f6a552b1ca53 $_boot_a"
. scripts/lib/firebreak.sh
NOTES+=("Recovery (TWRP): hold Volume up from before the power goes on; the ring fills in orange.")

STEPS="
tools|Tools on this PC
firebreak|gamer-firebreak and USB access
layer|The port's layer
usb|Open the Dot and wire USB
check|Try the wires (writes nothing)
unlock|Unlock and install (gamer-firebreak)
install|Wait for the satellite, Wi-Fi, settings
"

step_usb() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && is_dot && { ok "the Dot is on USB already"; return 0; }
    todo "Open the Dot and wire USB (no soldering iron? Stop here: $DDIR/README.md \"What you need\")" \
        "${RED}${B}Unplug the Dot's power cable first, and leave it out while you solder.$N" \
        "Peel the rubber foot off the base and undo the screws under it. Hold the board so that its printing is upright:" \
        "between two screws, up and right of the chip AR1, are six gold pads in two columns of three" \
        "($DDIR/README.md, step 1, has the picture)." \
        "" \
        "${RED}${B}First tape over the LEFT column: TM91 there carries 12 V.$N" \
        "" \
        "black  GND  → TM92, right column, top (or a metal shield)" \
        "white  D-   → TM49, right column, middle" \
        "green  D+   → TM48, right column, bottom" \
        "${RED}${B}red    VCC  → nothing: leave it loose and insulate its end$N" \
        "" \
        "With a multimeter: no two of the three may be shorted." \
        "" \
        "Insulate the joints, route the wires out, put the screws back, stick the foot loosely back on." \
        "Leave the Dot's own power cable OUT for now: the next step says when to plug it in. Plug the USB end into this PC."
}
