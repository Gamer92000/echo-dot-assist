# Guided installation for the Echo Dot 5th gen (cannoli), run by scripts/setup.sh (bash, from the repository root,
# with device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to
# this file.  Each step_<id> returns non-zero when it did not finish; the runner then offers retry, skip or quit.  A
# step checks first whether its result is there already, so a rerun (or work done by hand) passes through quietly.
#
# Unlike every other model here, cannoli has no separate unlock tool, root tool and firmware flash: one external
# program, gamer-firebreak (https://github.com/Gamer92000/gamer-firebreak), does all three in one guided run and bakes
# this port's layer into the image it writes. So this script does not use unlock_thread/root_thread/step_flash: it
# installs gamer-firebreak, hands it the layer, and runs it with `live` (it asks its own questions and waits out its
# own power cycles; this setup does not repeat or script around them, the same reason the other models' unlock tools
# are only ever run by hand). There is also no separate network/deploy step: the port is already in the image gamer-
# firebreak writes, so the last step only waits for it to come up and takes the usual settings.
#
# README.md has the physical steps in full (opening the Dot, the wiring, firebreak's own prompts). This file only
# automates what is safe to automate around them. UNTESTED=1: this guided form has not run on a real Dot yet (the
# manual route it wraps has, on two units; README.md "Install").

UNTESTED=1
FIREBREAK=../gamer-firebreak
FIREBREAK_URL=https://github.com/Gamer92000/gamer-firebreak
FIREBREAK_GUIDE=https://github.com/Gamer92000/gamer-firebreak/blob/main/docs/cannoli.md
LAYER_NAME=hassmic-cannoli-overlay.zip
LAYER=$FW/$LAYER_NAME

STEPS="
tools|Tools on this PC
firebreak|gamer-firebreak and USB access
layer|The port's layer
usb|Open the Dot and wire USB
unlock|Unlock and install (gamer-firebreak)
install|Wait for the satellite, settings
"
ROOTED_SKIP="firebreak layer usb unlock"     # an already-ported Dot (gamer-firebreak run by hand already): scripts/setup.sh asks
NOTES=(
    "No separate unlock or root: everything above was gamer-firebreak, into the image it wrote. Going back to stock," \
    "and what the layer may do: $DDIR/README.md \"Going back to stock\" / \"How the layer works\"."
    "Updates: DEVICE=cannoli scripts/ota-push.sh <echo-ip> (your own build), or a channel on the settings page."
    "Wi-Fi was set up from your phone (Home Assistant app), not this PC: there is no separate Wi-Fi step here."
    "Music Assistant, Bluetooth speaker: $DDIR/README.md"
)

step_tools() {
    command -v curl > /dev/null || need_tools curl || return 1
    need_tools adb python3 git || return 1
    if ! command -v uv > /dev/null; then
        info "uv runs gamer-firebreak (its own venv, no system Python packages touched)."
        ask "Install uv (astral.sh's official installer, curl | sh into ~/.local/bin)?" || return 1
        task "Installing uv" sh -c 'curl -LsSf https://astral.sh/uv/install.sh | sh' || return 1
        command -v uv > /dev/null || { export PATH="$HOME/.local/bin:$PATH"; command -v uv > /dev/null; } ||
            { fail "uv installed, but is not on PATH: open a new terminal (or add ~/.local/bin to PATH) and run this again"; return 1; }
    else ok "uv"; fi
    space_ahead 50   # the layer (about 7 MB) and gamer-firebreak's own checkout and cache; nothing built here
}

# gamer-firebreak's own checkout beside this one, synced, with its udev rules and group membership in place (its
# README: git clone, uv sync, the 73-cannoli.rules, plugdev/dialout). Re-run safe: each piece checks first.
step_firebreak() {
    if [ -d $FIREBREAK/.git ]; then
        task "Updating gamer-firebreak" in_dir $FIREBREAK git pull --ff-only || return 1
    else
        task "Cloning gamer-firebreak" git clone $FIREBREAK_URL $FIREBREAK || return 1
    fi
    task "Syncing gamer-firebreak (uv sync)" in_dir $FIREBREAK uv sync || return 1
    if cmp -s $FIREBREAK/contrib/73-cannoli.rules /etc/udev/rules.d/73-cannoli.rules 2>/dev/null; then
        ok "udev rules installed"
    else
        need_sudo "to install gamer-firebreak's udev rules (USB access for the unlock)" || return 1
        task "Installing udev rules" sh -c "sudo install -m 644 '$FIREBREAK/contrib/73-cannoli.rules' /etc/udev/rules.d/ &&
            sudo udevadm control --reload-rules && sudo udevadm trigger" || return 1
    fi
    local missing=() g
    for g in plugdev dialout; do getent group $g > /dev/null 2>&1 && [[ " $(id -nG) " == *" $g "* ]] || missing+=($g); done
    if [ ${#missing[@]} -gt 0 ]; then
        need_sudo "to add $USER to ${missing[*]}" || return 1
        task "Adding $USER to ${missing[*]}" sudo usermod -aG "$(IFS=,; echo "${missing[*]}")" "$USER" || return 1
        warn "Log out and back in (or reboot) before the unlock step, so the new group takes effect."
    else ok "in plugdev and dialout already"; fi
}

# This port's layer, from the newest release of this repository, beside the bundle (devices/cannoli/README.md "The
# layer"): the exact lookup that page shows, run here instead of by hand.
step_layer() {
    [ -s $LAYER ] && { ok "$LAYER_NAME"; return 0; }
    mkdir -p $FW
    task "Finding the newest release's layer" sh -c "curl -fsS 'https://api.github.com/repos/$UPDATE_REPO/releases?per_page=1' |
        python3 -c 'import json, sys
a = [a for a in json.load(sys.stdin)[0][\"assets\"] if a[\"name\"] == \"$LAYER_NAME\"]
sys.exit(\"the newest release carries no layer yet: see the releases page\") if not a else print(a[0][\"browser_download_url\"])' > $OUT/.layer-url" || return 1
    task "Downloading $LAYER_NAME" sh -c "curl -fsSL -o '$LAYER' \"\$(cat $OUT/.layer-url)\"" || { rm -f $LAYER; return 1; }
    [ -s $LAYER ]
}

step_usb() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && { ok "the Dot is on USB already"; return 0; }
    todo "Open the Dot and wire USB (no soldering iron? Stop here: README.md \"What you need\")" \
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

# gamer-firebreak does the unlock, the backup, the image build and every write itself, and asks its own questions (a
# typed "yes", two or three power cycles: README.md "Install" says exactly what each one does and why). `live` hands
# it the terminal rather than this setup repeating or scripting around its prompts, the same reason the other models'
# unlock tools are only ever run by hand (scripts/lib/setup.sh, unlock_thread). A run that stops partway is resumed by
# running this step again: gamer-firebreak carries on from wherever the Dot is.
step_unlock() {
    [ -z "$DRY" ] && root_adb 2>/dev/null && { ok "already rooted, this port already on it"; return 0; }
    [ -s $LAYER ] || { fail "no layer yet (the layer step)"; return 1; }
    live "Unlocking and installing (gamer-firebreak; follow its own prompts)" \
        in_dir $FIREBREAK uv run firebreak unlock --device cannoli --overlay "$PWD/$LAYER" || return 1
    wait_adb device "Nothing yet? gamer-firebreak itself waits up to ten minutes for the first boot; give it time, or run this step again."
}

# No separate deploy, lockdown or Wi-Fi step: hassmic is already in the image gamer-firebreak wrote, and lockdown runs
# from boot (device.conf, "How the port runs"). This mirrors install_satellite (scripts/lib/setup.sh) for the parts
# that still apply here, without its scripts/install-system.sh call, which INSTALL=cannoli-ubi refuses.
step_install() {
    if [ -z "$PRESET" ]; then
        prompt PRESET "Settings to start with: a file exported on another Dot's settings page (Enter for none)" ""
        PRESET=${PRESET/#\~/$HOME}
    fi
    while [ -n "$PRESET" ] && ! { [ -f "$PRESET" ] && preset_ok "$PRESET"; }; do
        warn "$PRESET: not a settings export (name=value lines)"
        prompt PRESET "Settings file (Enter for none)" ""
    done
    wait_adb device || return 1
    fixed_ask
    waitfor "Waiting for the satellite to start|Satellite started" satellite_running "" 60 240 &&
        task "Checking it stays up" stays_up ||
        { [ -n "$DRY" ] || { info "end of its log:"; ashell tail -8 /data/local/hassmic/boot.log | sed 's/^/    /'; }; return 1; }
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
    local name ip tok
    name=$(ashell "grep -o 'name: .* (node' /data/local/hassmic/boot.log" | tail -1 | sed 's/^name: //; s/ (node$//')
    ip=$(ashell ifconfig $WLAN | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')
    tok=$(ashell "grep -o 'SP:0[A-Z0-9]*' /data/local/hassmic/boot.log" | tail -1)
    printf 'SAT_NAME=%q\nSAT_IP=%q\nSAT_TOKEN=%q\n' "$name" "$ip" "$tok" > $OUT/setup.env
    info "Wi-Fi, if not joined from your phone yet: Home Assistant app → add device → Improv, or the Alexa app's old route is gone (no cloud)."
    info "gamer-firebreak's own guide for this model: $FIREBREAK_GUIDE"
}
