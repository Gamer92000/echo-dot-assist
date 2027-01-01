# Guided installation for the Echo 4th gen (laser), run by scripts/setup.sh (bash, from the repository root, with
# device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to this
# file.  Everything but the wiring is scripts/lib/firebreak.sh's, shared with the Echo Dot 5 and Dot 4.
#
# It has run on two Echo 4s (2026-12-29), the second without help (README.md "The guided setup").  What it does after an
# unlock that stopped has not run on an Echo.

ECHO="Echo 4"
SHORT=Echo
LAYER_MB=14
BUILD_TOOLS="cmake ninja" BUILD_ZIG=0.17.1       # the radio's programs (scripts/otbr-build.sh, gprcp-build.sh)
TOOLS_NOTE="gamer-firebreak builds a 1 GB system image on this PC: about 2.5 GB of free memory, and 3.5 GB free in your home folder."
CHECK_NOTE="It then restarts the Echo by itself and catches it again, about half a minute: leave the power in, then go on to the next step."
BOARD_NOTE=
CHECK_HINT="The wires answer, but the Echo refuses the loader? One on its factory build did, with nothing written: $DDIR/README.md \"Read this first\"."
# build 8349's boot.img, as gamer-firebreak pins it (the OTA's own, 2026-12-29)
STOCK_BOOT="8349 10469376 771c93d070a19f33928842779f2dabcc42fa50159f5d0dd7fab7ba17b1a32830 /dev/block/platform/11230000.mmc/by-name/boot_a"
. scripts/lib/firebreak.sh
# no build is marked verified for this model, so gamer-firebreak asks on every one
UNLOCK_NOTES=("It asks whether to root Fire OS 8349 on this Echo, before it writes slot A: the answer is yes.")
NOTES+=("Never let the Echo update, and do not set it up with the Alexa app: this port is made for the Fire OS build it has now.")

STEPS="
tools|Tools on this PC
firebreak|gamer-firebreak and USB access
layer|The port's layer
usb|Open the Echo and wire USB
check|Try the wires (writes nothing)
unlock|Unlock and install (gamer-firebreak)
install|Wait for the satellite, Wi-Fi, settings
"

step_usb() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && is_dot && { ok "the Echo is on USB already"; return 0; }
    todo "Open the Echo and wire USB (no soldering iron? Stop here: $DDIR/README.md \"What you need\")" \
        "${RED}${B}Unplug the Echo's power cable first, and leave it out while you solder.$N" \
        "Peel the rubber foot off the base, undo the four T10 Torx screws under it and lift the" \
        "base off. Hold the board so that its printing is upright: six large round gold pads in two columns of three," \
        "TM1, TM6, TM5 on the left and TM2, TM3, TM4 on the right ($DDIR/README.md, step 1, has the picture)." \
        "" \
        "green  D+   → TM1, left column, top" \
        "black  GND  → TM6, left column, middle (or a metal shield)" \
        "white  D-   → TM2, right column, top" \
        "${RED}${B}red    VCC  → nothing: leave it loose and insulate its end$N" \
        "" \
        "Soldering the GND pad is hard; taping the ground wire to a metal shield over the chips works too." \
        "With a multimeter: no two of the three may be shorted." \
        "" \
        "Insulate the joints and route the wires out: they stay on after the install." \
        "Leave the Echo's own power cable OUT for now: the next step says when to plug it in. Plug the USB end into this PC."
}
