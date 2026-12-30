# Guided installation for the Echo Dot 5th gen with clock (cheesecake), run by scripts/setup.sh (bash, from the
# repository root, with device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out:
# README.md next to this file.  Everything but the wiring is scripts/lib/firebreak.sh's, shared with the Echo Dot 5,
# the Echo Dot 4 and the Echo 4.
#
# UNTESTED=1: this guided form has not run on a real Dot with clock yet, nor has gamer-firebreak's --check (the route it
# wraps has, in parts: README.md "Read this first").

UNTESTED=1
ECHO="Echo Dot 5 with clock"
BUILD_TOOLS="flex bison"             # kernel 5.4's kconfig
. scripts/lib/firebreak.sh
# what gamer-firebreak asks on this model and not, or not always, on the others.  The upgrade cannot be undone: said here
# too, before its own question
UNLOCK_NOTES=(
    "It asks whether to root this build of Fire OS, which few Dots with clock have run: the answer is yes."
    "${B}A Dot still on its 2022 launch firmware needs a one-way upgrade: older firmware may never start on it again.$N"
    "gamer-firebreak asks before it does that ($DDIR/README.md \"A Dot on its launch firmware\")."
)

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
        "${RED}${B}Unplug the Dot's power cable first, and leave it out: the board carries 12 V.$N" \
        "Peel the rubber foot off the base and undo the four T6 Torx screws. In the recess behind the foot are nine gold" \
        "pads, three by three. Hold the board with FLEX SIDE printed at the top and a single round pad just above the nine" \
        "($DDIR/README.md, step 1, has the picture). Upside down they look the same, and the" \
        "12 V pad is on the other side: if you do not find those marks, stop and ask, with a photo." \
        "" \
        "With a multimeter, before anything else: the centre pad is connected to the metal shield; the pad right of the" \
        "centre, the pad straight below the centre and the bottom left corner pad are not. Anything else: stop, these are" \
        "not the pads." \
        "" \
        "${RED}${B}Then tape over the pad RIGHT of the centre: it carries 12 V.$N Tape over the one left of the centre too." \
        "" \
        "black  GND  → centre pad of the nine, or the metal shield" \
        "white  D-   → straight below GND" \
        "green  D+   → the corner pad left of D-" \
        "${RED}${B}red    VCC  → nothing: leave it loose and insulate its end$N" \
        "" \
        "With the multimeter again, before any power: each wire is connected to its own contact of the USB plug, and none of" \
        "the three to another or to the 12 V pad (lift a corner of its tape for this, and press it back down)." \
        "" \
        "Insulate the joints, route the wires out, put the screws back, stick the foot loosely back on." \
        "Leave the Dot's own power cable OUT for now: the next step says when to plug it in. Plug the USB end into this PC."
}
