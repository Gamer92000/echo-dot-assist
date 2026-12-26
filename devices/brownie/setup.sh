# Guided installation for the Echo Dot 4 (brownie), run by scripts/setup.sh (bash, from the repository root, with
# device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to this file.
# Each step_<id> returns non-zero when it did not finish; the runner then offers retry, skip or quit.
#
# Unlike the Dots before it nothing here is an XDA thread's: gamer-firebreak unlocks, roots and bakes this port's layer
# into the system image in one command, which asks its own questions and is run in the foreground (live).  So there is
# no firmware, root or build step, and install_satellite finds the port installed (device.conf LAYER=1).
# Run on one Echo Dot 4, from a PC with Arch Linux (2026-12-25); fb_windows has not been tried.

FB_REPO=https://github.com/Gamer92000/gamer-firebreak
# the commit these steps were written against; FIREBREAK_REF=main takes the newest
FB_REF=${FIREBREAK_REF:-73b402c3cb95f712d4c267f19bdf18924d570a14}
FB_GUIDE=$FB_REPO/blob/main/docs/brownie.md
FB=toolchain/gamer-firebreak
UV_VERSION=0.14.0
PORT_LAYER=$OUT/hassmic-brownie-overlay.zip
UNLOCK_WINDOWS=1        # gamer-firebreak runs on Windows itself, in a PowerShell of its own (fb_windows)

STEPS="
tools|Tools on this PC
files|gamer-firebreak and this port's layer
udev|USB access to the Echo
usb|USB wires to the Echo
check|Try the wires (writes nothing)
unlock|Unlock and install
network|Join Wi-Fi
install|Check the satellite
"
ROOTED_SKIP="files udev usb check unlock"    # done on an Echo that is rooted already (scripts/setup.sh asks)
NOTES=(
    "Leave the USB wires soldered: they are the only way back in if both system slots ever break."
    "gamer-firebreak's backup of this Echo: ${XDG_DATA_HOME:-$HOME/.local/share}/firebreak-backups/ (Windows: %LOCALAPPDATA%\\firebreak-backups). Keep a copy."
    "adb over USB takes this PC's key only (~/.android/adbkey): keep a copy of that too, above all from a live USB stick."
    "Recovery (TWRP): hold Volume up from before the power goes on; the ring fills in orange."
    "Updates: the settings page, Online updates. Back to Amazon's software: $DDIR/README.md, \"Going back to stock\"."
)
BOOT_HINT="Nothing yet? The first start after the install is slow. After 5 minutes: unplug the Echo's power, plug it back in."

port_installed() { [ "$(ashell '[ -s /system/hassmic/VERSION ] && echo yes')" = yes ]; }
# uv: on the PATH, or the one step_tools put into toolchain/
uv_bin() { command -v uv || { [ -x toolchain/uv/uv ] && echo "$PWD/toolchain/uv/uv"; }; }

step_tools() {
    need_tools curl git adb fastboot python3 || return 1
    if [ -n "$(uv_bin)" ]; then ok "uv"
    elif [ -n "$WINDOWS" ]; then fail "missing: uv"; info "winget install astral-sh.uv, then open Git Bash again."; return 1
    else
        ask "Download uv $UV_VERSION into toolchain/ (it runs gamer-firebreak)?" || return 1
        task "Downloading uv" sh -c "mkdir -p toolchain/uv && curl -fsSL -o toolchain/uv/install.sh https://astral.sh/uv/$UV_VERSION/install.sh &&
            UV_UNMANAGED_INSTALL=$PWD/toolchain/uv sh toolchain/uv/install.sh" || return 1
    fi
    # a live USB session's home is RAM: the backup and the adb key would go with it
    case $(df -PT "$HOME" 2>/dev/null | awk 'NR == 2 { print $2 }') in
    overlay|tmpfs|aufs) warn "Your home folder looks like a live session's RAM disk: gamer-firebreak's backup of the Echo and this PC's adb key are lost at shutdown."
        info "Before you switch off, copy ~/.local/share/firebreak-backups and ~/.android to a real drive.";;
    esac
    need_space 2000 "gamer-firebreak's downloads and its backup"
}

# The layer is packed here from the release's bundle, which is signed (the layer itself is not); CI packs the published
# hassmic-brownie-overlay.zip the same way, to the same bytes.  HASSMIC_LAYER=file: a layer of your own instead.
layer_get() {
    local t d=$OUT/.layer b=hassmic-$DEVICE.bundle f
    t=$(prebuilt_tag) || { echo "GitHub has no release build of this commit (changes here, or CI not done yet): check out the newest release tag (git tag -l 'v*')" >&2; return 1; }
    rm -rf $d; mkdir -p $d
    for f in $b $b.sig; do
        curl -fsSL --retry 3 -o $d/$f "https://github.com/$UPDATE_REPO/releases/download/$t/$f" || { echo "cannot download $f of $t" >&2; return 1; }
    done
    python3 scripts/otatool.py install $RELEASE_PUB $d/$b $d/$b.sig $d/files > /dev/null ||
        { echo "$b of $t does not verify against $RELEASE_PUB" >&2; return 1; }
    python3 scripts/overlay.py pack $d/$b $d/layer.zip $RELEASE_PUB && mv $d/layer.zip $PORT_LAYER && rm -rf $d
}
fb_get() {
    [ -d $FB/.git ] || git clone -q $FB_REPO $FB || return 1
    git -C $FB fetch -q origin && git -C $FB checkout -q --detach "$(git -C $FB rev-parse -q --verify "origin/$FB_REF^{commit}" || echo $FB_REF)"
}
step_files() {
    task "Fetching gamer-firebreak (${FB_REF:0:12})" fb_get || return 1
    [ -n "$WINDOWS" ] || task "Preparing gamer-firebreak" in_dir $FB "$(uv_bin)" sync || return 1
    if [ -n "$HASSMIC_LAYER" ]; then task "Taking the layer $HASSMIC_LAYER" cp "$HASSMIC_LAYER" $PORT_LAYER
    else task "Making the layer from the release's signed bundle" layer_get; fi
}

# the project's rules, and gamer-firebreak's: TWRP is Google's 18d1:d001 on USB, which the first do not name
step_udev() {
    local r=$FB/contrib/73-brownie.rules d=/etc/udev/rules.d
    udev_rules || return 1
    if cmp -s $r $d/73-brownie.rules; then ok "gamer-firebreak's udev rules installed"
    else
        need_sudo "to install udev rules" || return 1
        task "Installing gamer-firebreak's udev rules" sh -c "sudo groupadd -f plugdev && sudo install -m 644 $r $d/73-brownie.rules &&
            sudo udevadm control --reload && sudo udevadm trigger" || return 1
    fi
    [ -z "$SSH_CONNECTION" ] || [ -n "$DRY" ] || [[ " $(id -nG) " == *" plugdev "* ]] && return 0
    fail "Over ssh, $USER has to be in the group plugdev to reach the Echo"
    info "sudo usermod -aG plugdev,dialout $USER, log in again, then go on."
    return 1
}

step_usb() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && { ok "the Echo is on USB already"; return 0; }
    todo "Solder a USB cable to the Echo's test pads" \
        "Under the rubber foot: the screws, then the board. The picture: $DDIR/README.md, step 1." \
        "Between two screws, up and right of the chip AR1: six gold pads, two columns of three." \
        "" \
        "${RED}${B}First tape over the LEFT column: TM91 there carries 12 V.$N" \
        "" \
        "black  GND  → TM92, right column, top (or a metal shield)" \
        "white  D-   → TM49, right column, middle" \
        "green  D+   → TM48, right column, bottom" \
        "${RED}${B}red    +5 V → nothing: leave it loose and insulate its end$N" \
        "" \
        "Echo unplugged from its power while you solder. Check with a multimeter that no two of the three are shorted." \
        "Then plug the USB end into this PC, and unplug phones and other Echos from it." \
        "Keep the Echo's own power adapter at hand: the next steps say when to plug it in and out."
}

# On Windows gamer-firebreak is tried from an administrator PowerShell only: its command to paste there
fb_windows() {      # WHAT ARGS
    todo "$1, in a PowerShell opened as administrator" \
        "The USB drivers first, once: \"Windows\" in $FB_REPO#windows" \
        "" "cd \"$(cygpath -w "$PWD/$FB")\"" "uv run --managed-python firebreak $2" "" \
        "Follow what it says there. Not tried on an Echo Dot 4 from Windows yet: Linux is the tried way." \
        "Come back here when it has ended."
}

step_check() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && { ok "the Echo is on adb: the wires work"; return 0; }
    info "One power cycle: gamer-firebreak starts its loader in the Echo's RAM and asks it a few things."
    info "The loader answers for under a second after power-on: only plug the power in when it says so."
    if [ -n "$WINDOWS" ]; then
        fb_windows "Try the wires" "unlock --device brownie --check"
        ask "Did it end without an error?" n || [ -n "$DRY" ]; return
    fi
    live "gamer-firebreak: check" in_dir $FB "$(uv_bin)" run firebreak unlock --device brownie --check && return 0
    info "\"did not answer\": swap nothing yet, try again; then another USB port, then the solder joints (D+ and D- swapped?)."
    return 1
}

step_unlock() {
    if [ -z "$DRY" ] && root_adb && port_installed; then ok "rooted, with this port on it, already"; return 0; fi
    info "Four power cycles, each when gamer-firebreak asks. It asks for a typed yes before its first write."
    info "If it stops, choose \"try again\": it goes on from where the Echo is. Do not use TWRP's own menus or wipe."
    if [ -n "$WINDOWS" ]; then
        fb_windows "Unlock and install" "unlock --device brownie --overlay \"$(cygpath -w "$PWD/$PORT_LAYER")\""
    else
        live "gamer-firebreak: unlock" in_dir $FB "$(uv_bin)" run firebreak unlock --device brownie --overlay "$PWD/$PORT_LAYER" ||
            { info "What it said, and what to do: $FB_GUIDE"; return 1; }
    fi
    wait_adb device "$BOOT_HINT" || return 1
    [ -n "$DRY" ] && return 0
    root_adb || { fail "the Echo is on adb, but not as root"; return 1; }
    port_installed || { fail "rooted, but /system/hassmic is not there: the layer did not go on"; return 1; }
    ok "rooted, with this port $(ashell cat /system/hassmic/VERSION) on it"
}

echo_ip() { ashell ifconfig $WLAN | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p' | grep .; }
step_network() {
    local how
    wait_adb device "$BOOT_HINT" || return 1
    [ -z "$DRY" ] && echo_ip > /dev/null && { ok "on Wi-Fi already: $(echo_ip)"; return 0; }
    menu how "From your phone, over Bluetooth (the way an Echo Dot 4 was set up)" "From this PC, over the USB cable"
    if [ "$how" = 0 ]; then
        tell "In the Home Assistant app on your phone, Bluetooth on, near the Echo" \
            "Settings → Devices & services → Add device, pick the Echo, then your Wi-Fi, and type its password." \
            "The Echo offers this 20 seconds after it started without a network; its ring spins orange until it is set up." \
            "WPA2, 2.4 or 5 GHz, a network Home Assistant is reached from."
        waitfor "Waiting for the Echo to join Wi-Fi|The Echo is on Wi-Fi" echo_ip "Nothing yet? Go on, or stop with Ctrl-C and run the setup again for the other way." 180 900
        return
    fi
    wifi_conf
    task "Joining Wi-Fi" scripts/wifi-join.sh || { [ -n "$WIFI_NEW" ] && rm -f secrets/wifi.conf; return 1; }
}

step_install() { install_satellite; }
