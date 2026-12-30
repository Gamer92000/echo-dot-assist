# The guided setup of the Echos that gamer-firebreak (https://github.com/Gamer92000/gamer-firebreak) roots: the Echo Dot 5
# (cannoli), the one with clock (cheesecake), the Echo Dot 4 (brownie) and the Echo 4 (laser).  Their
# devices/<codename>/setup.sh sources this (bash, from the repository root, with device.conf loaded and the helpers of
# scripts/lib/setup.sh), after setting
#   ECHO          the model in a sentence ("Echo Dot 5")
#   BUILD_TOOLS   what building it needs on the PC beside make, cc, unzip, bc and xz
#   BUILD_ZIG     the zig version it needs for that, if any
#   SHORT         what the steps call it ("Dot" when not set); LAYER_MB: the size of its layer's download (7)
#   TOOLS_NOTE    said in the tools step, when set
#   CHECK_NOTE    what its `unlock --check` leaves the Echo in, where that is not Amazon's software
#   BOARD_NOTE    what to say of the board's voltage before the joints are touched, where it is not the Dots' 12 V
#   CHECK_HINT    said when gamer-firebreak's check did not get through, when set
#   STOCK_BOOT    a line "BUILD SIZE SHA256 PARTITION" for each boot image gamer-firebreak roots on this model, the build
#                 its `stock` puts back first; PARTITION is slot A's, as the Echo's shell takes it.  When set, an unlock
#                 that stopped is told apart from one refused for another build
# and adds what is its own: UNTESTED, STEPS, step_usb, UNLOCK_NOTES (what to know before the unlock), and further NOTES.
# Each step_<id> returns non-zero when it did not finish; the runner then offers retry, skip or quit.  A step checks
# first whether its result is there already, so a rerun (or work done by hand) passes through quietly.
#
# Unlike on every other model here there is no separate unlock tool, root tool and firmware flash: gamer-firebreak does
# all three in one run and bakes this port's layer into the image it writes.  So this does not use
# unlock_thread/root_thread/step_flash: it installs gamer-firebreak, hands it the layer, and runs it with `live` (it
# asks its own questions and waits out its own power cycles; nothing here repeats or answers them).  There is no separate
# network/deploy step either: the port is in the image, and locks the Dot down from its first boot, so the last step
# waits for it, puts it on the Wi-Fi (typed here or given from a phone), and takes the usual settings.  The layer is the
# newest release's or built here, as asked.

SHORT=${SHORT:-Dot} LAYER_MB=${LAYER_MB:-7}
FIREBREAK=../gamer-firebreak
FIREBREAK_URL=https://github.com/Gamer92000/gamer-firebreak
FIREBREAK_BACKUPS=${XDG_DATA_HOME:-$HOME/.local/share}/firebreak-backups
NDK=toolchain/android-ndk-r21e
NDK_URL=https://dl.google.com/android/repository/android-ndk-r21e-linux-x86_64.zip
UNLOCK_LAYER=$OUT/unlock.layer         # the SHA-256 of the layer an unlock was started with, until it is through
UDEV_RULES=/etc/udev/rules.d/73-$DEVICE.rules
WIFI_WAIT=900                        # seconds for the Wi-Fi from a phone: the app, a mistyped password, once more

# No shortcut for a rooted Dot (scripts/setup.sh would mark the unlock done): rooted says nothing about the port here,
# plain gamer-firebreak roots without a layer.  Each step asks port_there instead.
ROOTED_SKIP=
UNLOCK_NOTES=()
NOTES=(
    ""                               # the updates: layer_from
    "Keep the USB wires soldered: they are the way back in if the $SHORT ever stops starting ($DDIR/README.md)."
    "adb over USB takes this PC only: keep a copy of ~/.android/adbkey, and of gamer-firebreak's backup of this $SHORT ($FIREBREAK_BACKUPS)."
    "Going back to stock: $DDIR/README.md \"Going back to stock\"."
)

# layer_from prebuilt|source: the newest release's layer, or one built here from this checkout; and what the last screen
# says of updates.  The release's takes the project's updates only; one of your own also what secrets/update.key signs,
# the key done_screen says to back up.  Two files, so that neither passes for the other.
layer_from() {
    build_mode_set $1
    if [ $1 = source ]; then
        LAYER_NAME=hassmic-$DEVICE-mine.zip UPDATE_KEY_HERE=1
        NOTES[0]="Updates: git pull, then DEVICE=$DEVICE STUBS=1 scripts/ota-push.sh <echo-ip>; or pick a channel on the settings page."
    else
        LAYER_NAME=hassmic-$DEVICE-overlay.zip UPDATE_KEY_HERE=
        NOTES[0]="Updates: pick a channel on the settings page. Pushing builds of your own needs a layer of your own ($DDIR/README.md \"How the layer works\")."
    fi
    LAYER=$FW/$LAYER_NAME
}
# the choice of the tools step, kept as the other models' (build_mode); on Windows nothing can be built
if [ -z "$WINDOWS" ] && [ "$(cat $OUT/setup.build 2> /dev/null)" = source ]; then layer_from source; else layer_from prebuilt; fi
# uv's own installer puts it there; a terminal opened before that, or a rerun past the tools step, does not have it on PATH
command -v uv > /dev/null || [ ! -x "$HOME/.local/bin/uv" ] || export PATH="$HOME/.local/bin:$PATH"

# what is on adb is the model being set up, not another Echo or a phone: a stock Dot has no adb, so on a first run it is
# likely neither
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
    local m
    [ -f $OUT/setup.build ] || layer_from prebuilt          # --restart took the last Dot's choice away
    _have adb && _have curl && _have python3 || need_tools adb curl python3 || return 1
    port_there && { ok "the port is on the $SHORT already: nothing else needed"; return 0; }
    [ -z "$WINDOWS" ] || { unlock_elsewhere; return 1; }
    if [ ! -f $OUT/setup.build ]; then
        info "What goes onto the $SHORT: a release of this project, or what is in this folder."
        menu m "Use the newest release (recommended): nothing to compile" "Build it here (Android NDK, 1 GB, and a compiler)"
        [ "$m" = 0 ] && m=prebuilt || m=source
        layer_from $m
        [ -n "$DRY" ] || echo $m > $OUT/setup.build
    fi
    need_tools adb curl fastboot python3 git sha256sum $([ "$BUILD_MODE" = prebuilt ] || echo make cc unzip bc xz $BUILD_TOOLS) || return 1
    # no distribution has the version the build wants, so not one of need_tools' packages
    if [ "$BUILD_MODE" = source ] && [ -n "$BUILD_ZIG" ] && [ -z "$DRY" ] && ! _have zig; then
        fail "missing: zig $BUILD_ZIG. Take it from ziglang.org, put it on the PATH, then try again."
        info "Or use the newest release instead: scripts/setup.sh $DEVICE --restart asks again."
        return 1
    fi
    if command -v uv > /dev/null; then ok "uv"; else
        info "uv runs gamer-firebreak (in a Python environment of its own)."
        ask "Install uv (astral.sh's installer, into ~/.local/bin)?" || return 1
        task "Installing uv" sh -c 'f=$(mktemp) && curl -LsSf -o "$f" https://astral.sh/uv/install.sh && sh "$f"; r=$?; rm -f "$f"; exit $r' || return 1
        export PATH="$HOME/.local/bin:$PATH"
        [ -n "$DRY" ] || command -v uv > /dev/null || { fail "uv was installed, but not into ~/.local/bin: open a new terminal and run this again"; return 1; }
    fi
    # a live USB session's home is RAM: the backup and the adb key would go with it
    case $(df -PT "$HOME" 2> /dev/null | awk 'NR == 2 { print $2 }') in
    overlay|tmpfs|aufs)
        warn "Your home folder looks like a live session's, kept in RAM: gamer-firebreak's backup of the $SHORT and this PC's adb key are lost at shutdown."
        info "Before you switch the PC off, copy $FIREBREAK_BACKUPS and ~/.android to a real drive.";;
    esac
    [ -z "$TOOLS_NOTE" ] || info "$TOOLS_NOTE"
    space_ahead 50   # the layer and gamer-firebreak's checkout; what that downloads and backs up goes to your home folder
}

# gamer-firebreak's own checkout beside this one, and access to the Dot's USB modes, as its guide says (docs/<codename>.md
# "Prepare the host").  The rules' uaccess is enough for whoever sits at the PC; over ssh their group plugdev counts,
# from the next login on.
step_firebreak() {
    port_there && { ok "not needed: the port is on the $SHORT already"; return 0; }
    if [ -d $FIREBREAK/.git ]; then
        task "Updating gamer-firebreak" in_dir $FIREBREAK git pull --ff-only || return 1
    else
        task "Cloning gamer-firebreak" git clone $FIREBREAK_URL $FIREBREAK || return 1
    fi
    task "Syncing gamer-firebreak (uv sync)" in_dir $FIREBREAK uv sync || return 1
    if cmp -s $FIREBREAK/contrib/73-$DEVICE.rules $UDEV_RULES; then ok "udev rules installed"; else
        need_sudo "to install gamer-firebreak's udev rules (USB access)" || return 1
        # the group first: the rules name it, and Arch and Fedora have none
        task "Installing udev rules" sh -c "sudo groupadd -r -f plugdev &&
            sudo install -m 644 $FIREBREAK/contrib/73-$DEVICE.rules $UDEV_RULES &&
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

# A layer of this checkout, changes included: built against the stubs (no firmware to download; the same bytes as against
# the firmware's libraries), signed with secrets/update.key, whose public half the layer then carries.
layer_build() {
    if [ -x $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang ]; then ok "Android NDK r21e"; else
        [ -n "$DRY" ] || mkdir -p toolchain
        need_space $NDK_MB "The Android NDK" || return 1
        TASK_NOTE="du -h toolchain/ndk.zip | cut -f1" task "Downloading Android NDK r21e (1 GB)" curl -fsSL -o toolchain/ndk.zip $NDK_URL &&
            task "Unpacking the NDK" unzip -q -o toolchain/ndk.zip -d toolchain && rm -f toolchain/ndk.zip || return 1
    fi
    kernel_tools || return 1
    # a key from before without its public half, which port-bundle.sh wants: the secret key's last 32 bytes (otatool.py)
    if [ -z "$DRY" ] && [ -f secrets/update.key ] && [ ! -f secrets/update.pub ]; then
        [ "$(wc -c < secrets/update.key)" -eq 64 ] || { fail "secrets/update.key is not an update key (64 bytes)"; return 1; }
        tail -c 32 secrets/update.key > secrets/update.pub || return 1
    fi
    task "Building" env DEVICE=$DEVICE STUBS=1 PREBUILT=0 scripts/port-bundle.sh || return 1
    task "Packing the layer" layer_pack
}
# overlay.py falls back to the release's key where the pair does not fit: this Dot would refuse what is pushed later
layer_pack() {
    local o
    o=$(python3 scripts/overlay.py pack $OUT/hassmic.bundle $LAYER.part) || return 1
    echo "$o"
    case $o in *"it signed this bundle"*) mv $LAYER.part $LAYER; return;; esac
    echo "secrets/update.pub does not belong to secrets/update.key"
    rm -f $LAYER.part; return 1
}

# This port's layer from the newest release, betas included (README.md "The layer"), checked against the SHA-256 GitHub
# lists for it and only then given its name: a download that broke off is never taken for the layer, and one kept from
# an earlier Dot is replaced once a release has a newer one.
step_layer() {
    local found url sum
    port_there && { ok "not needed: the port is on the $SHORT already"; return 0; }
    if [ "$BUILD_MODE" = source ]; then
        [ -n "$DRY" ] || { rm -f $UNLOCK_LAYER; mkdir -p $FW; }
        layer_build; return
    fi
    if [ -n "$DRY" ]; then task "Downloading $LAYER_NAME ($LAYER_MB MB)" curl -fsSL -o $LAYER "<the newest release's, $UPDATE_REPO>"; return 0; fi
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
    task "Downloading $LAYER_NAME ($LAYER_MB MB)" curl -fsSL -o $LAYER.part "$url" || { rm -f $LAYER.part; return 1; }
    _good $LAYER.part $sum || { rm -f $LAYER.part; fail "$LAYER_NAME did not arrive as GitHub lists it: try again"; return 1; }
    mv $LAYER.part $LAYER
}

# For a model that names it in its STEPS.  gamer-firebreak's own try: its loader into the Echo's RAM, a few questions to
# it, nothing written.  A bad joint shows here rather than in the unlock
step_check() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && is_dot && { ok "the $SHORT is on adb: the wires work"; return 0; }
    info "One power cycle, when gamer-firebreak asks for it: the $SHORT answers for about a second after power-on."
    if [ -n "$CHECK_NOTE" ]; then info "$CHECK_NOTE"
    else info "The $SHORT starts Amazon's software after it: go straight on to the next step, or unplug its power. Never let it update."; fi
    usb_awake
    [ -z "$USB_ONLY" ] || unset ANDROID_SERIAL       # a phone's (step_unlock)
    live "Trying the wires (gamer-firebreak; follow its own prompts)" \
        in_dir $FIREBREAK uv run firebreak unlock --device $DEVICE --check && return 0
    info "It \"did not answer\"? Try again first; then another USB port, then the solder joints (D+ and D- swapped?)."
    [ -z "$CHECK_HINT" ] || info "$CHECK_HINT"
    warn "Before you touch the joints: unplug the $SHORT's power cable AND its USB end from this PC.${BOARD_NOTE- The board carries 12 V.}"
    info "Sure of the joints? Skip this step (s): the unlock asks the $SHORT the same before it writes anything."
    return 1
}

# Linux may put a USB device to sleep after two idle seconds, and the first run on an Echo 4 (2026-12-29) went with that
# turned off by hand, after it had dropped adb on other Echos of the same PC.  Offered, not needed: off until the PC
# restarts, for what is plugged in from now on, which the Echo is at each of its power cycles.  Asked once a run: two
# steps want it, and each again at a retry.
USB_SLEEP=/sys/module/usbcore/parameters/autosuspend USB_ASKED=
usb_awake() {
    [ -z "$DRY$USB_ASKED" ] && [ -f "$USB_SLEEP" ] && [ "$(cat "$USB_SLEEP")" != -1 ] || return 0
    USB_ASKED=1
    ask "Keep this PC from putting USB devices to sleep, until it restarts? It can drop the $SHORT in the middle of a write." || return 0
    need_sudo "to turn off USB autosuspend" &&
        task "Turning off USB autosuspend" sudo sh -c "echo -1 > $USB_SLEEP" ||
        { USB_ASKED=; warn "USB autosuspend stays on: going on without."; }      # a mistyped password: asked again
    return 0
}

# The wires under load, with TWRP up: LINK_ROUNDS times 16 MB of noise made in the Echo's RAM, read back and compared.
# `unlock --check` moves too little to tell: on an Echo 4 (2026-12-29) it passed, as did short adb commands, 25 of 25,
# while longer reads broke off anywhere from 22 KB to 959 MB ("Protocol error" in adb's log, error -71 in the kernel's).
# A link that only fails now and then can still pass.  Nothing is written but /tmp, which is RAM in TWRP.
LINK_ROUNDS=16
# with an end to it: over a link that breaks adb may never come back
adb_60() { timeout 60 adb "$@"; }
link_read() { timeout 20 adb exec-out cat /tmp/hassmic-link 2>> "$LOG" | sha256sum | cut -c1-64; }
link_holds() {
    local i sum r=0
    sum=$(adb_60 shell 'head -c 16777216 /dev/urandom > /tmp/hassmic-link && sha256sum /tmp/hassmic-link' 2>> "$LOG" | cut -c1-64)
    [ ${#sum} = 64 ] || r=1
    for ((i = 0; r == 0 && i < LINK_ROUNDS; i++)); do [ "$(link_read)" = "$sum" ] || { r=1; break; }; done
    adb_60 shell rm -f /tmp/hassmic-link > /dev/null 2>&1
    return $r
}
link_advice() {
    info "Short commands get through such wires, the gigabyte images do not. Another USB port of the PC (no hub) may do."
    info "Else unplug the $SHORT's power cable AND its USB end from this PC, then: wires of a few"
    info "cm with D+ and D- twisted, ground soldered, the joints heated again. Then try again."
}

# gamer-firebreak reads slot A in one go and refuses to start over where a read broke off ("incomplete backup exists"):
# its backup.json comes last, so a folder without one is of no use to it.  Moved aside, never deleted.
backup_aside() {
    local d to
    for d in "$FIREBREAK_BACKUPS/$DEVICE"-*; do
        [ -d "$d" ] && [ ! -e "$d/backup.json" ] && [ -n "$(ls -A "$d")" ] || continue
        case $d in *.incomplete-*) continue;; esac
        to=$d.incomplete-$(date +%Y%m%d-%H%M%S)
        mv "$d" "$to" || return 1
        warn "A backup that broke off was in the way: moved to $to ($(du -sh "$to" | cut -f1)). Delete it when you like."
    done
}

# Why an unlock stopped, asked of the Echo rather than guessed: gamer-firebreak's own words stand above this, and the
# hint about another build used to follow every failure, a broken link's too.
NO_BYTES=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855     # the sum of a read that brought nothing
unlock_why() {
    local build size sum part held at= known=
    # on USB only: another Echo's adb over Wi-Fi may well stay "offline" (adb_is), and says nothing of these wires
    if adb devices -l 2> /dev/null | grep -qE "[[:space:]]offline[[:space:]].*usb:"; then
        warn "A device on USB is \"offline\" on adb. The $SHORT? Then adb lost it: the wires, most likely."
        link_advice; return
    fi
    adb_is recovery && is_dot || return
    if ! task "Testing the USB link" link_holds; then link_advice; return; fi
    [ -n "$STOCK_BOOT" ] || return
    while read -r build size sum part; do
        if [ "$size" != "$at" ]; then
            held=$(adb_60 shell "head -c $size $part | sha256sum" 2> /dev/null < /dev/null | cut -c1-64) at=$size
            [ ${#held} = 64 ] && [ "$held" != $NO_BYTES ] || return
        fi
        [ "$held" != "$sum" ] || return
        known=$known${known:+, }$build
    done <<< "$STOCK_BOOT"
    build=${known%%,*}
    warn "Slot A does not hold the boot image of a Fire OS build gamer-firebreak roots here ($known)."
    info "Put stock $build on both slots (TWRP goes, the $SHORT's data stays), and keep the $SHORT off the Wi-Fi:"
    info "    cd $FIREBREAK && uv run firebreak stock --device $DEVICE"
    info "Then try this step again. $DDIR/README.md \"The guided setup\" has more."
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
        backup_aside || return 1
        usb_awake
        # TWRP is up already (a run that stopped): the link can be tried before a gigabyte goes over it
        if adb_is recovery && is_dot && ! task "Testing the USB link" link_holds; then
            link_advice
            ask "Go on over this link anyway?" n || return 1
        fi
    fi
    info "It asks for the $SHORT's power to be cut and connected again, a few times. Do each when it says so."
    local l; for l in "${UNLOCK_NOTES[@]}"; do info "$l"; done
    # the serial adb_is found (a phone's, with a stock Dot, which has no adb) is not the Dot's to look for; one given
    # by the person stays
    [ -z "$USB_ONLY" ] || unset ANDROID_SERIAL
    live "Unlocking and installing (gamer-firebreak; follow its own prompts)" \
        in_dir $FIREBREAK uv run firebreak unlock --device $DEVICE --overlay "$PWD/$LAYER" ||
        { unlock_why; return 1; }
    waitfor "Looking for this port on the $SHORT|This port is on the $SHORT" port_there "" 60 300 && { rm -f $UNLOCK_LAYER; return 0; }
    fail "gamer-firebreak finished, but the $SHORT on USB does not answer with this port on it. Trying again runs it again."
    info "adb says \"unauthorized\"? The $SHORT takes only the PC that rooted it: ~/.android/adbkey is its key."
    return 1
}

# The Wi-Fi typed on this PC.  The satellite runs by now, so not with wifi-join.sh, which would work beside main.sh's
# netwatch: the same request to root as the settings page's (wifi.c, wifi.sh join), which saves nothing until the Dot is
# on the network with an address and its router answers, and says how far it got.  The password leaves the PC only as its
# PSK, over USB, in a file: never on a command line or in the setup's log.
wifi_look() {
    WIFI_R=$(ashell cat /data/local/hassmic/wifi/result 2> /dev/null)
    case "$WIFI_R" in "$1 ok "*|"$1 failed "*) return 0;; *) return 1;; esac
}
# whole under its own name: root takes the request the moment it is there
wifi_hand() { adb push "$1" $2.new && adb shell "chown $DAEMON_USER $2.new && chmod 600 $2.new && mv $2.new $2"; }
wifi_pc() {
    local id=$(( RANDOM * 32768 + RANDOM + 1 )) f=$OUT/.wifi-request.$$ on=/data/local/hassmic/state/wifi-request why r
    [ ! -f secrets/wifi.conf ] || info "Using the name and password kept in secrets/wifi.conf."
    wifi_conf
    if [ -z "$DRY" ]; then
        [ -n "$(sed -n 2p secrets/wifi.conf | tr -d '\r')" ] || ask "No password: is it an open network?" n || { wifi_forget; return 1; }
        why=$( ( umask 077; python3 - $id secrets/wifi.conf $f << 'PY'
import hashlib, sys
with open(sys.argv[2], "rb") as c:
    ssid, pw = [l.rstrip(b"\r") for l in (c.read() + b"\n\n").split(b"\n")[:2]]
if not 1 <= len(ssid) <= 32: sys.exit("a Wi-Fi name has 1 to 32 bytes")
if not pw: psk = "-"
elif len(pw) == 64 and all(b in b"0123456789abcdefABCDEF" for b in pw): psk = pw.decode().lower()
elif not 8 <= len(pw) <= 63 or any(b < 0x20 or b > 0x7e for b in pw):
    sys.exit("a Wi-Fi password has 8 to 63 characters of an English keyboard")
else: psk = hashlib.pbkdf2_hmac("sha1", pw, ssid, 4096, 32).hex()
with open(sys.argv[3], "w", newline="\n") as o: o.write(f"join {sys.argv[1]} {ssid.hex()} {psk}\n")
PY
        ) 2>&1 ) || { rm -f $f; fail "$why"; wifi_forget; return 1; }
        [ -z "$WINDOWS" ] || f=$(cygpath -m "$f")
    fi
    task "Handing the Wi-Fi to the $SHORT" wifi_hand "$f" $on; r=$?
    rm -f "$f"
    [ $r = 0 ] || { [ -n "$DRY" ] || adb shell rm -f $on.new; wifi_forget; return 1; }
    WIFI_R=
    waitfor "Joining the Wi-Fi|The $SHORT answered" "wifi_look $id" "" 60 180 || { wifi_forget; return 1; }
    [ -n "$DRY" ] && return 0
    set -- $WIFI_R
    [ "$2" = ok ] && { ok "The $SHORT is on your Wi-Fi"; return 0; }
    case $4 in
    notfound) fail "The $SHORT could not find that network: out of reach, or the name is not exactly right (capitals count).";;
    noassoc) fail "The network did not let the $SHORT in: a router that takes only WPA3, or only devices it knows, refuses it.";;
    wrongkey) fail "The password was not accepted: almost always a typing mistake.";;
    noaddress) fail "The $SHORT got onto the network, but no address from it (DHCP).";;
    nogateway) fail "The $SHORT got an address, but the router did not answer.";;
    *) fail "The $SHORT could not join the network ($4).";;
    esac
    wifi_forget
    return 1
}
# what was just typed goes, or it would be tried again forever; a wifi.conf of the person's own stays (network_wifi)
wifi_forget() {
    if [ -n "$WIFI_NEW" ]; then rm -f secrets/wifi.conf; else info "These details came from secrets/wifi.conf: correct or delete it to type them anew."; fi
}
wifi_phone() {
    tell "Put the $SHORT on your Wi-Fi, from your phone" \
        "In the Home Assistant app: Settings → Devices & services → Add device. Pick the Echo, then your Wi-Fi," \
        "and type its password. The Echo offers this once it has been without a network for 20 seconds." \
        "${DIM}Not listed? Bluetooth on, and the phone next to the Echo. More: the wiki, \"Setting up from a phone\".$N"
    waitfor "Waiting for the $SHORT to join your Wi-Fi|The $SHORT is on your Wi-Fi" '[ -n "$(echo_ip)" ]' "" 60 $WIFI_WAIT
}

# This mirrors install_satellite (scripts/lib/setup.sh) without scripts/install-system.sh, which INSTALL=cannoli-ubi
# refuses, and with the Wi-Fi, which the other models have joined by then.  Everything that needs its
# address (a fixed one, the last screen) comes after that.
step_install() {
    local name ip tok w
    if [ -z "$PRESET" ]; then
        prompt PRESET "Settings to start with: a file exported on another Echo's settings page (Enter for none)" ""
        PRESET=${PRESET/#\~/$HOME}
    fi
    while [ -n "$PRESET" ] && ! { [ -f "$PRESET" ] && preset_ok "$PRESET"; }; do
        warn "$PRESET: not a settings export (name=value lines)"
        prompt PRESET "Settings file (Enter for none)" ""
    done
    wait_adb device "Nothing yet? Is the $SHORT's own power in, and its USB cable? Else cut the power for 5 s and connect it again." || return 1
    if [ -z "$DRY" ] && ! port_there; then
        fail "What is on USB is no $ECHO with this port on it. Unplug any other device; for the steps before this one: scripts/setup.sh $DEVICE --restart"
        return 1
    fi
    # a first boot installs the light ring's set before hassmic starts, hence 240 s (install_satellite)
    waitfor "Waiting for the satellite to start|Satellite started" satellite_running "" 60 240 &&
        task "Checking it stays up" stays_up ||
        { [ -n "$DRY" ] || { info "end of its log:"; ashell tail -8 /data/local/hassmic/boot.log | sed 's/^/    /'; }; return 1; }
    if [ -n "$DRY" ] || [ -z "$(echo_ip)" ]; then
        info "The $SHORT is not on your Wi-Fi yet."
        menu w "Type the Wi-Fi's name and password here" "Give it from your phone (Home Assistant app, Bluetooth)"
        # not there: "try again" asks anew, with the other way beside it
        if [ "$w" = 0 ]; then wifi_pc; else wifi_phone; fi || return 1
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
