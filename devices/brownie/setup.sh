# Guided installation for the Echo Dot 4th gen (brownie), run by scripts/setup.sh (bash, from the repository root,
# with device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to
# this file.  Everything but the wiring and its check is scripts/lib/firebreak.sh's, shared with the Echo Dot 5.
#
# A guided setup with this order of steps installed two Echo Dot 4s (PR #456, 2026-12-25 and 28).  Since then the steps
# are the shared ones: the same gamer-firebreak command, another way to the layer and to the Wi-Fi.

ECHO="Echo Dot 4"
BUILD_TOOLS=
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
        "The Dot is unplugged from its power while you solder. With a multimeter: no two of the three may be shorted." \
        "" \
        "Insulate the joints, route the wires out, put the screws back, stick the foot loosely back on." \
        "Leave the Dot's own power cable OUT for now: the next step says when to plug it in. Plug the USB end into this PC."
}

# gamer-firebreak's own try: its loader into the Dot's RAM, a few questions to it, nothing written.  A bad joint shows
# here rather than in the unlock
step_check() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && is_dot && { ok "the Dot is on adb: the wires work"; return 0; }
    info "One power cycle, when gamer-firebreak asks for it: the Dot answers for under a second after power-on."
    [ -z "$USB_ONLY" ] || unset ANDROID_SERIAL       # a phone's (step_unlock)
    live "Trying the wires (gamer-firebreak; follow its own prompts)" \
        in_dir $FIREBREAK uv run firebreak unlock --device $DEVICE --check && return 0
    info "It \"did not answer\"? Try again first; then another USB port, then the solder joints (D+ and D- swapped?)."
    return 1
}
