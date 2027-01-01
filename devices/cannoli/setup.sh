# Guided installation for the Echo Dot 5th gen (cannoli), run by scripts/setup.sh (bash, from the repository root,
# with device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to
# this file.  Everything but the wiring is scripts/lib/firebreak.sh's, shared with the one with clock, the
# Echo Dot 4 and the Echo 4.
#
# UNTESTED=1: this guided form has not run on a real Dot 5 yet (the route it wraps has: README.md "Read this first").

UNTESTED=1
ECHO="Echo Dot 5"
BUILD_TOOLS="flex bison"             # kernel 5.4's kconfig
. scripts/lib/firebreak.sh

STEPS="
tools|Tools on this PC
firebreak|gamer-firebreak and USB access
layer|The port's layer
usb|Open the Dot and wire USB
unlock|Unlock and install (gamer-firebreak)
install|Wait for the satellite, Wi-Fi, settings
"

step_usb() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && is_dot && { ok "the Dot is on USB already"; return 0; }
    todo "Open the Dot and wire USB (no soldering iron? Stop here: $DDIR/README.md \"What you need\")" \
        "${RED}${B}Unplug the Dot's power cable first, and leave it out.$N" \
        "Peel the rubber foot off the base, undo the four T8 Torx screws, and find the 3×3 gold test-pad matrix" \
        "in the recess behind the foot ($DDIR/README.md has the wiring picture: FLEX SIDE at the top)." \
        "" \
        "${RED}${B}Tape over the pad RIGHT of the centre before you solder: on the Dot 5 with clock it carries 12 V.$N" \
        "" \
        "black  GND  → centre pad of the nine, or the metal shield" \
        "white  D-   → straight below GND" \
        "green  D+   → the corner pad left of D-" \
        "${RED}${B}red    VCC  → nothing: leave it loose and insulate its end$N" \
        "" \
        "Soldering the GND pad is hard; taping the ground wire to the metal shield works too." \
        "" \
        "Insulate the joints, route the wires out, put the screws back, stick the foot loosely back on." \
        "Leave the Dot's own power cable OUT for now: the next step says when to plug it in. Plug the USB end into this PC."
}
