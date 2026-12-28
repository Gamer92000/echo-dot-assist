# Guided installation for the Echo Dot 5th gen (cannoli), run by scripts/setup.sh (bash, from the repository root,
# with device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to
# this file.  Each step_<id> returns non-zero when it did not finish; the runner then offers retry, skip or quit.  A
# step checks first whether its result is there already, so a rerun (or work done by hand) passes through quietly.
#
# Unlike every other model here, cannoli has no separate unlock tool, root tool and firmware flash: one external
# program, gamer-firebreak (https://github.com/Gamer92000/gamer-firebreak), does all three in one run and bakes this
# port's layer into the image it writes.  So this script does not use unlock_thread/root_thread/step_flash: it installs
# gamer-firebreak, hands it the layer, and runs it with `live` (it asks its own questions and waits out its own power
# cycles; nothing here repeats or answers them).  There is no separate network/deploy step either: the port is in the
# image, and locks the Dot down from its first boot, so the last step waits for it, for the Wi-Fi given from a phone,
# and takes the usual settings.
#
# UNTESTED=1: this guided form has not run on a real Dot yet (the route it wraps has: README.md "Read this first").

UNTESTED=1
FIREBREAK=../gamer-firebreak
FIREBREAK_URL=https://github.com/Gamer92000/gamer-firebreak
LAYER_NAME=hassmic-cannoli-overlay.zip
LAYER=$FW/$LAYER_NAME
UNLOCK_LAYER=$OUT/unlock.layer         # the SHA-256 of the layer an unlock was started with, until it is through
UDEV_RULES=/etc/udev/rules.d/73-cannoli.rules
WIFI_WAIT=900                        # seconds for the Wi-Fi from a phone: the app, a mistyped password, once more

STEPS="
tools|Tools on this PC
firebreak|gamer-firebreak and USB access
layer|The port's layer
usb|Open the Dot and wire USB
unlock|Unlock and install (gamer-firebreak)
install|Wait for the satellite, Wi-Fi, settings
"
# No shortcut for a rooted Dot (scripts/setup.sh would mark the unlock done): rooted says nothing about the port here,
# plain gamer-firebreak roots without a layer.  Each step asks port_there instead.
ROOTED_SKIP=
UPDATE_KEY_HERE=                     # the released layer takes the project's updates: no key of this PC's to back up
NOTES=(
    "Keep the USB wires soldered: they are the way back in if the Dot ever stops starting ($DDIR/README.md)."
    "Going back to stock, and what the layer may do: $DDIR/README.md \"Going back to stock\", \"How the layer works\"."
    "Updates: pick a channel on the settings page. Builds of your own need a layer of your own ($DDIR/README.md \"How the layer works\")."
)

# Nothing is compiled here: without a choice the runner and space_ahead count on a build, and on the NDK's 5 GB
build_mode_set prebuilt
# uv's own installer puts it there; a terminal opened before that, or a rerun past the tools step, does not have it on PATH
command -v uv > /dev/null || [ ! -x "$HOME/.local/bin/uv" ] || export PATH="$HOME/.local/bin:$PATH"

# what is on adb is a Dot 5, not another Echo or a phone: a stock Dot has no adb, so on a first run it is likely neither
is_dot() { [ "$(ashell getprop ro.product.device 2> /dev/null)" = "$PRODUCT" ]; }
# the Dot on USB runs rooted Fire OS with this port in its system (the layer's VERSION, which other models' installs
# have too; gone again with stock's image)
port_there() { [ -z "$DRY" ] && root_adb 2> /dev/null && is_dot && [ -n "$(ashell "cat /system/hassmic/VERSION 2> /dev/null")" ]; }
# scripts/setup.sh on Windows, nothing on adb: the library's words name an XDA thread, and this model has none
unlock_elsewhere() {
    fail "On Windows gamer-firebreak is run by hand: $DDIR/README.md. Then run this again for the settings."
}
echo_ip() { ashell ifconfig $WLAN 2> /dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p'; }

step_tools() {
    _have adb && _have curl || need_tools adb curl || return 1
    port_there && { ok "the port is on the Dot already: nothing else needed"; return 0; }
    [ -z "$WINDOWS" ] || { unlock_elsewhere; return 1; }
    need_tools adb curl fastboot python3 git sha256sum || return 1
    if command -v uv > /dev/null; then ok "uv"; else
        info "uv runs gamer-firebreak (in a Python environment of its own)."
        ask "Install uv (astral.sh's installer, into ~/.local/bin)?" || return 1
        task "Installing uv" sh -c 'f=$(mktemp) && curl -LsSf -o "$f" https://astral.sh/uv/install.sh && sh "$f"; r=$?; rm -f "$f"; exit $r' || return 1
        export PATH="$HOME/.local/bin:$PATH"
        [ -n "$DRY" ] || command -v uv > /dev/null || { fail "uv was installed, but not into ~/.local/bin: open a new terminal and run this again"; return 1; }
    fi
    space_ahead 50   # the layer and gamer-firebreak's checkout; what that downloads and backs up goes to your home folder
}

# gamer-firebreak's own checkout beside this one, and access to the Dot's USB modes, as its guide says (docs/cannoli.md
# "Prepare the host").  The rules' uaccess is enough for whoever sits at the PC; over ssh their group plugdev counts,
# from the next login on.
step_firebreak() {
    port_there && { ok "not needed: the port is on the Dot already"; return 0; }
    if [ -d $FIREBREAK/.git ]; then
        task "Updating gamer-firebreak" in_dir $FIREBREAK git pull --ff-only || return 1
    else
        task "Cloning gamer-firebreak" git clone $FIREBREAK_URL $FIREBREAK || return 1
    fi
    task "Syncing gamer-firebreak (uv sync)" in_dir $FIREBREAK uv sync || return 1
    if cmp -s $FIREBREAK/contrib/73-cannoli.rules $UDEV_RULES; then ok "udev rules installed"; else
        need_sudo "to install gamer-firebreak's udev rules (USB access)" || return 1
        # the group first: the rules name it, and Arch and Fedora have none
        task "Installing udev rules" sh -c "sudo groupadd -r -f plugdev &&
            sudo install -m 644 $FIREBREAK/contrib/73-cannoli.rules $UDEV_RULES &&
            sudo udevadm control --reload-rules && sudo udevadm trigger" || return 1
    fi
    [ -n "$SSH_CONNECTION" ] && [[ " $(id -nG) " != *" plugdev "* ]] || return 0
    need_sudo "to add $USER to plugdev (USB access over ssh)" || return 1
    task "Adding $USER to plugdev" sudo usermod -aG plugdev "$USER" || return 1
    [ -n "$DRY" ] && return 0
    adb kill-server > /dev/null 2>&1     # it would outlive the logout, without the group
    fail "The group counts from your next login: quit here (q), log out and in again, and run this again."
    return 1
}

# This port's layer from the newest release, betas included (README.md "The layer"), checked against the SHA-256 GitHub
# lists for it and only then given its name: a download that broke off is never taken for the layer, and one kept from
# an earlier Dot is replaced once a release has a newer one.
step_layer() {
    local found url sum
    port_there && { ok "not needed: the port is on the Dot already"; return 0; }
    if [ -n "$DRY" ]; then task "Downloading $LAYER_NAME (7 MB)" curl -fsSL -o $LAYER "<the newest release's, $UPDATE_REPO>"; return 0; fi
    rm -f $UNLOCK_LAYER; mkdir -p $FW
    found=$(curl -fsS --max-time 20 "https://api.github.com/repos/$UPDATE_REPO/releases?per_page=1" 2>> "$LOG" | python3 -c '
import json, sys
for a in json.load(sys.stdin)[0]["assets"]:
    if a["name"] == sys.argv[1] and (a.get("digest") or "").startswith("sha256:"):
        print(a["browser_download_url"], a["digest"][7:])' $LAYER_NAME 2>> "$LOG")
    read -r url sum <<< "$found"
    if [ -z "$sum" ]; then
        [ -s $LAYER ] && { warn "GitHub did not name the newest layer: the one downloaded before is used"; return 0; }
        fail "no layer found in the newest release (no network, or GitHub's limit of requests: try again later)"
        info "https://github.com/$UPDATE_REPO/releases"
        return 1
    fi
    [ -s $LAYER ] && _good $LAYER $sum && { ok "$LAYER_NAME, the newest release's"; return 0; }
    task "Downloading $LAYER_NAME (7 MB)" curl -fsSL -o $LAYER.part "$url" || { rm -f $LAYER.part; return 1; }
    _good $LAYER.part $sum || { rm -f $LAYER.part; fail "$LAYER_NAME did not arrive as GitHub lists it: try again"; return 1; }
    mv $LAYER.part $LAYER
}

step_usb() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && is_dot && { ok "the Dot is on USB already"; return 0; }
    todo "Open the Dot and wire USB (no soldering iron? Stop here: $DDIR/README.md \"What you need\")" \
        "Peel the rubber foot off the base, undo the four T8 Torx screws, and find the 3×3 gold test-pad matrix" \
        "in the recess behind the foot ($DDIR/README.md has the wiring picture: FLEX SIDE at the top)." \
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

# gamer-firebreak does the unlock, the backup, the image and every write itself, and asks its own questions (README.md
# "Unlock and install" says what each is for).  A run that stops is resumed by the same command: it carries on from
# wherever the Dot is.  A Dot rooted without the layer goes through it too: it is rooted again, with the layer.
step_unlock() {
    port_there && { rm -f $UNLOCK_LAYER; ok "rooted already, with this port on it"; return 0; }
    if [ -z "$DRY" ]; then
        # a run that stopped goes on with the layer it began with, as gamer-firebreak's guide says ("If a run stops"),
        # also when a release has a newer one by now.  Else the layer step again: it may have been passed over, or be
        # from weeks ago, before the soldering
        if [ -s $LAYER ] && [ -s $UNLOCK_LAYER ] && [ "$(sha256sum < $LAYER | cut -c1-64)" = "$(cat $UNLOCK_LAYER)" ]; then
            ok "$LAYER_NAME, the one the run before began with (the newest: scripts/setup.sh $DEVICE --restart)"
        else
            step_layer || return 1
            sha256sum < $LAYER | cut -c1-64 > $UNLOCK_LAYER
        fi
    fi
    info "It asks for the Dot's power to be cut and connected again, a few times. Do each when it says so."
    # the serial adb_is found (a phone's, with a stock Dot, which has no adb) is not the Dot's to look for; one given
    # by the person stays
    [ -z "$USB_ONLY" ] || unset ANDROID_SERIAL
    live "Unlocking and installing (gamer-firebreak; follow its own prompts)" \
        in_dir $FIREBREAK uv run firebreak unlock --device cannoli --overlay "$PWD/$LAYER" || return 1
    waitfor "Looking for this port on the Dot|This port is on the Dot" port_there "" 60 300 && { rm -f $UNLOCK_LAYER; return 0; }
    fail "gamer-firebreak finished, but the Dot on USB does not answer with this port on it. Trying again runs it again."
    return 1
}

# This mirrors install_satellite (scripts/lib/setup.sh) without scripts/install-system.sh, which INSTALL=cannoli-ubi
# refuses, and with the Wi-Fi, which the other models have joined by then: the Dot is new to Home Assistant and offers
# setup over Bluetooth.  Everything that needs its address (a fixed one, the last screen) comes after that.
step_install() {
    local name ip tok
    if [ -z "$PRESET" ]; then
        prompt PRESET "Settings to start with: a file exported on another Echo's settings page (Enter for none)" ""
        PRESET=${PRESET/#\~/$HOME}
    fi
    while [ -n "$PRESET" ] && ! { [ -f "$PRESET" ] && preset_ok "$PRESET"; }; do
        warn "$PRESET: not a settings export (name=value lines)"
        prompt PRESET "Settings file (Enter for none)" ""
    done
    wait_adb device "Nothing yet? Is the Dot's own power in, and its USB cable? Else cut the power for 5 s and connect it again." || return 1
    if [ -z "$DRY" ] && ! port_there; then
        fail "What is on USB is no Echo Dot 5 with this port on it. Unplug any other device; for the steps before this one: scripts/setup.sh $DEVICE --restart"
        return 1
    fi
    # a first boot installs the light ring's set before hassmic starts, hence 240 s (install_satellite)
    waitfor "Waiting for the satellite to start|Satellite started" satellite_running "" 60 240 &&
        task "Checking it stays up" stays_up ||
        { [ -n "$DRY" ] || { info "end of its log:"; ashell tail -8 /data/local/hassmic/boot.log | sed 's/^/    /'; }; return 1; }
    if [ -n "$DRY" ] || [ -z "$(echo_ip)" ]; then
        tell "Put the Dot on your Wi-Fi, from your phone" \
            "In the Home Assistant app: Settings → Devices & services → Add device. Pick the Echo, then your Wi-Fi," \
            "and type its password. The Echo offers this once it has been without a network for 20 seconds." \
            "${DIM}Not listed? Bluetooth on, and the phone next to the Echo. More: the wiki, \"Setting up from a phone\".$N"
        waitfor "Waiting for the Dot to join your Wi-Fi|The Dot is on your Wi-Fi" '[ -n "$(echo_ip)" ]' "" 60 $WIFI_WAIT || return 1
    fi
    fixed_ask
    if [ -n "$PRESET" ]; then
        if task "Handing over the settings from $(basename "$PRESET")" push_preset "$PRESET" &&
           waitfor "Waiting for the satellite to take them|Settings taken" \
               'satellite_running && [ -n "$(ashell ls $PRESET_ON_ECHO.applied 2>/dev/null)" ]' "" 30 90; then
            [ -n "$DRY" ] || info "$(ashell "grep 'settings: preset applied' /data/local/hassmic/boot.log" | tail -1)"
        else
            warn "the settings were not taken; set them on the settings page"
        fi
    fi
    fixed_set || warn "the fixed address was not set; set it on the settings page (System, Network address)"
    [ -n "$DRY" ] && return 0
    name=$(ashell "grep -o 'name: .* (node' /data/local/hassmic/boot.log" | tail -1 | sed 's/^name: //; s/ (node$//')
    ip=$(echo_ip)
    tok=$(ashell "grep -o 'SP:0[A-Z0-9]*' /data/local/hassmic/boot.log" | tail -1)
    printf 'SAT_NAME=%q\nSAT_IP=%q\nSAT_TOKEN=%q\n' "$name" "$ip" "$tok" > $OUT/setup.env
}
