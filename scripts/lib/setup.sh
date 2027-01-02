# Helpers for the guided setup (scripts/setup.sh and devices/<codename>/setup.sh).  bash; sourced from the repository root.
# The screen: a header with a progress bar and the step list, redrawn per step; below it one line per thing being done
# (a spinner while it runs, ✓ or ✗ after) and a highlighted box whenever the user has to do something.  Command output
# goes to $LOG, and only its tail is shown when something fails.  Every prompt reads from /dev/tty.

if [ -t 1 ]; then
    TTY=1 B=$'\e[1m' DIM=$'\e[2m' RED=$'\e[31m' GRN=$'\e[32m' YEL=$'\e[33m' CYN=$'\e[36m' N=$'\e[0m'
else
    TTY= B= DIM= RED= GRN= YEL= CYN= N=
fi
LOG=${LOG:-/dev/null}
# Debian leaves sbin off a user's PATH (only root and sudo have it), and debugfs (e2fsprogs) lives there: need_tools
# kept offering to install it again
case :$PATH: in *:/usr/sbin:*) ;; *) PATH=$PATH:/usr/sbin:/sbin;; esac
SPIN=(⠋ ⠙ ⠹ ⠸ ⠼ ⠴ ⠦ ⠧ ⠇ ⠏)
# the frame counter's name is its own: the libraries sourced beside this one loop over _f, and release_load's left
# "secrets/fork.conf" in it, which the spinner's arithmetic stopped setup on (#129)
_spin=0 TASK_PID=

say()  { printf '  %s\n' "$*"; }
info() { printf '  %s%s%s\n' "$DIM" "$*" "$N"; }
ok()   { printf '  %s✓%s %s\n' "$GRN" "$N" "$*"; }
warn() { printf '  %s!%s %s\n' "$YEL" "$N" "$*"; }
fail() { printf '  %s✗ %s%s\n' "$RED" "$*" "$N"; }
_clr() { [ -n "$TTY" ] && printf '\r\e[K\e[?25h\e[?7h'; }
_rep() { local s; printf -v s '%*s' "$2" ''; printf '%s' "${s// /$1}"; }
_dur() { [ "$1" -ge 60 ] && printf '%dm%02ds' $(($1 / 60)) $(($1 % 60)) || printf '%ds' "$1"; }

# header CUR TOTAL TITLES...: clear the screen, title, progress bar and the step list with step CUR (1-based) current;
# CUR > TOTAL: all done.  DONE_IDS (space separated) marks steps done; the ones before CUR that are not were skipped.
header() {
    local cur=$1 n=$2 i=0 w=32 d t id
    shift 2
    [ -n "$TTY" ] && printf '\e[H\e[2J'
    printf '\n  %sEcho → Home Assistant%s   %s%s%s\n\n' "$B" "$N" "$DIM" "$MODEL_NAME${DEVICE:+ · $DEVICE}" "$N"
    d=$(( (cur - 1) * w / n )); [ $d -gt $w ] && d=$w
    printf '  %s%s%s%s%s  %s%d/%d%s\n\n' "$GRN" "$(_rep █ $d)" "$DIM" "$(_rep ░ $((w - d)))" "$N" "$DIM" \
        $((cur > n ? n : cur - 1)) "$n" "$N"
    for t in "$@"; do
        i=$((i + 1)); id=${t%%|*}; t=${t#*|}
        if [ $i = "$cur" ]; then printf '  %s▸ %s%s\n' "$B$CYN" "$t" "$N"
        elif [[ " $DONE_IDS " == *" $id "* ]]; then printf '  %s✓%s %s%s%s\n' "$GRN" "$N" "$DIM" "$t" "$N"
        elif [ $i -lt "$cur" ]; then printf '  %s– %s (skipped)%s\n' "$DIM" "$t" "$N"
        else printf '  %s· %s%s\n' "$DIM" "$t" "$N"; fi
    done
    printf '\n'
}

# one spinner frame: label, time since T0, optional note.  The cursor stays hidden until _clr.
_tick() {
    [ -n "$TTY" ] || return 0
    printf '\e[?25l'
    local e=$((SECONDS - $2))
    printf '\r\e[K  %s%s%s %s%s%s%s' "$CYN" "${SPIN[_spin++ % 10]}" "$N" "$1" "$DIM" \
        "$([ $e -ge 3 ] && printf '  %s' "$(_dur $e)")${3:+  · $3}" "$N"
}

# task "label" CMD...: run CMD (stdin closed, output into the log) behind a spinner.  $TASK_NOTE, if set, is a command
# whose output is shown next to the label while it runs (e.g. how much of a download is there).  On failure: the log's tail.
task() {
    local label=$1 r t0=$SECONDS note= i=0 from
    shift
    if [ -n "$DRY" ]; then printf '  %s· %s  $ %s%s\n' "$DIM" "$label" "$*" "$N"; return 0; fi
    printf '\n=== %s: %s\n' "$label" "$*" >> "$LOG"
    from=$(wc -l < "$LOG" 2>/dev/null || echo 0)
    [ -n "$TTY" ] || say "… $label"
    "$@" >> "$LOG" 2>&1 < /dev/null &
    TASK_PID=$!
    while kill -0 $TASK_PID 2>/dev/null; do
        [ -n "$TASK_NOTE" ] && [ $((i++ % 10)) = 0 ] && note=$(eval "$TASK_NOTE" 2>/dev/null)
        _tick "$label" $t0 "$note"; sleep 0.1
    done
    wait $TASK_PID; r=$?; TASK_PID=
    _clr
    if [ $r = 0 ]; then ok "$label"; return 0; fi
    fail "$label"
    [ "$LOG" != /dev/null ] && { tail -n +$((from + 1)) "$LOG" | tail -n 12 | sed "s/^/    $DIM/; s/$/$N/"; info "  full log: $LOG"; }
    return $r
}
# live "label" CMD...: for a command that talks to the user itself (asks, waits for keys): runs in the foreground with
# its output on screen, framed by the label and ✓/✗
live() {
    local label=$1 r
    shift
    if [ -n "$DRY" ]; then printf '  %s· %s  $ %s%s\n' "$DIM" "$label" "$*" "$N"; return 0; fi
    printf '  %s┌ %s%s\n' "$CYN" "$label" "$N"
    ( "$@" ) < /dev/tty; r=$?          # a subshell: CMD may be in_dir, whose cd must not stick
    # an adb server CMD started (a CMD that runs adb) likely holds the terminal: the next adb call starts one without
    # it (scripts/setup.sh's stdin, issue #106)
    [ -n "$WINDOWS" ] && adb kill-server > /dev/null 2>&1
    if [ $r = 0 ]; then ok "$label"; else fail "$label"; fi
    return $r
}
# in_dir DIR CMD...: for task, CMD run from DIR
in_dir() { cd "$1" && shift && "$@"; }

# waitfor "label[|done label]" CHECK [HINT [AFTER [TIMEOUT]]]: spinner until the shell command CHECK succeeds (tried
# every 2 s).  HINT is shown once after AFTER seconds (default 60); with TIMEOUT seconds, gives up and returns 1.
# CHECK may set WAIT_ABORT: the wait then ends at once, returns 1 and leaves saying why to the caller.
# An Echo that stays "offline" on adb over Wi-Fi (adb_is counts it) gets a hint of its own.
waitfor() {
    local label=${1%%|*} donel=${1#*|} check=$2 hint=$3 after=${4:-60} timeout=$5 t0=$SECONDS i offhint=1 usbhint=1
    if [ -n "$DRY" ]; then printf '  %s· %s%s\n' "$DIM" "$label" "$N"; return 0; fi
    ADB_OFFLINE=0 ADB_USB_MANY= WAIT_ABORT=
    until eval "$check" > /dev/null 2>&1; do
        [ -n "$WAIT_ABORT" ] && { _clr; return 1; }
        if [ -n "$hint" ] && [ $((SECONDS - t0)) -ge "$after" ]; then _clr; warn "$hint"; hint=; fi
        if [ -n "$usbhint" ] && [ -n "$ADB_USB_MANY" ]; then
            _clr; warn "More than one device is on adb over USB: $(echo $ADB_USB_MANY). adb cannot tell which one is the Echo."
            info "Unplug every other one (devices on adb over Wi-Fi may stay); the setup goes on by itself."
            usbhint=
        fi
        if [ -n "$offhint" ] && [ $ADB_OFFLINE -ge 10 ]; then
            _clr; warn "The Echo takes adb's connection but stays \"offline\": its adb hangs. Unplug the Echo's power and plug it back in."
            offhint=
        fi
        [ -n "$timeout" ] && [ $((SECONDS - t0)) -ge "$timeout" ] && { _clr; fail "$label: gave up after $(_dur $timeout)"; return 1; }
        for i in {1..20}; do _tick "$label" $t0; sleep 0.1; done
    done
    _clr
    ok "$donel"
}

# tell "title" [line]...: what the user has to do next, while the script goes on (e.g. waits for the device)
tell() {
    printf '\n  %s▶ %s%s\n' "$YEL$B" "$1" "$N"
    shift
    local l; for l; do printf '    %s\n' "$l"; done
}
# todo "title" [line]...: as tell, then waits for Enter
todo() {
    tell "$@"
    [ -n "$DRY" ] && return 0
    printf '\n  %sPress Enter when done.%s ' "$DIM" "$N"
    read -r _ < /dev/tty || exit 1
    [ -n "$TTY" ] && printf '\e[1A\r\e[K'
    return 0
}

# ask "question" [y|n]: default answer second; returns 0 for yes.  A dry run takes the default.
ask() {
    local d=${2:-y} a p
    [ "$d" = y ] && p="Y/n" || p="y/N"
    [ -n "$DRY" ] && { printf '  %s? %s [%s] %s%s\n' "$DIM" "$1" "$p" "$d" "$N"; [ "$d" = y ]; return; }
    while :; do
        printf '  %s?%s %s %s[%s]%s ' "$CYN" "$N" "$1" "$DIM" "$p" "$N"
        read -r a < /dev/tty || exit 1
        case ${a:-$d} in [yY]*) return 0;; [nN]*) return 1;; esac
    done
}
# wifi_conf: asks the Wi-Fi name and password into secrets/wifi.conf (line 1 SSID, line 2 passphrase), the name checked
# against what the Echo hears: one wrong capital letter left an Echo scanning with no word why (forum, 2026-10-10).
# Sets WIFI_NEW=1 when it wrote the file (the caller deletes it if joining fails, so a typo is asked again).
wifi_conf() {
    local ssid pass heard= match
    WIFI_NEW=
    [ -f secrets/wifi.conf ] && return 0
    if [ -z "$DRY" ]; then
        # the Echo's own scan; scan_results: bssid, frequency, signal, flags, [country,] ssid (tab separated), header
        # first; the SSID is the last field (the Dot 5 prints a country_code column before it, issue #252)
        heard=$(adb shell 'W="wpa_cli -i wlan0 -p /data/misc/wifi/sockets"; $W status >/dev/null 2>&1 || { start wpa_supplicant; sleep 3; }
            $W scan >/dev/null; sleep 5; $W scan_results' 2>/dev/null | tr -d '\r' | awk -F'\t' 'NR > 1 && NF >= 5 && $NF != "" { print $NF }' |
            sed 's/\\"/"/g' | while IFS= read -r l; do printf '%b\n' "$l"; done | sort -u)   # wpa_cli writes \xNN, \\, \"
        if [ -n "$heard" ]; then info "Networks the Echo hears:"; printf '%s\n' "$heard" | head -20 | sed 's/^/      /'
        else warn "Could not list the networks the Echo hears: the name is not checked, type it exactly."; fi
    fi
    while :; do
        prompt ssid "Wi-Fi name (WPA2, same network as Home Assistant)"
        [ -n "$ssid" ] || [ -n "$DRY" ] || continue
        [ -z "$heard" ] || printf '%s\n' "$heard" | grep -qxF -- "$ssid" && break
        match=$(printf '%s\n' "$heard" | grep -ixF -- "$ssid" | head -1)
        if [ -n "$match" ]; then
            warn "The Echo hears \"$match\", not \"$ssid\": Wi-Fi names are case-sensitive."
            ask "Use \"$match\"?" y && { ssid=$match; break; }
        else
            warn "The Echo does not hear \"$ssid\" (hidden networks are not listed, and it may be out of range)."
            ask "Use \"$ssid\" anyway?" n && break
        fi
    done
    prompt pass "Wi-Fi password" "" -s
    [ -n "$DRY" ] && return 0
    mkdir -p secrets; ( umask 077; printf '%s\n%s\n' "$ssid" "$pass" > secrets/wifi.conf ); WIFI_NEW=1
}
# prompt VAR "question" [default] [-s]: -s hides the input.  A dry run takes the default.  The question gets a colon
# unless it ends in one or a "?": without it "Wi-Fi name (…)" did not read as a question to answer (forum, 2026-10-09)
prompt() {
    local _answer _q=$2               # a name no caller uses: printf -v would set this local instead of the caller's VAR
    [ -n "$DRY" ] && { printf -v "$1" '%s' "$3"; return 0; }
    [[ $_q == *[:?] ]] || _q="$_q:"
    printf '  %s?%s %s%s ' "$CYN" "$N" "$_q" "${3:+ $DIM[$3]$N}"
    if [ "$4" = -s ]; then read -r -s _answer < /dev/tty || exit 1; echo; else read -r _answer < /dev/tty || exit 1; fi
    printf -v "$1" '%s' "${_answer:-$3}"
}

# menu VAR ITEM...: pick one with the arrow keys (numbers work too); VAR gets its index.  $MENU_SEL: the one selected
# at first (default 0).  Without a terminal: that one.  An empty ITEM is a blank line between groups: never selected.
menu() {
    local _var=$1 _n=$(($# - 1)) _sel=${MENU_SEL:-0} _i _k _k2 _d      # underscores: see prompt
    shift
    [ -n "$TTY" ] || { printf -v "$_var" '%s' $_sel; return 0; }
    # line wrap off while it is drawn: the redraw goes up one line per item, so an item wider than the terminal
    # has to be cut, not wrapped
    printf '\e[?25l\e[?7l'
    while :; do
        for ((_i = 0; _i < _n; _i++)); do
            if [ -z "${@:_i+1:1}" ]; then printf '\r\e[K\n'
            elif [ $_i = $_sel ]; then printf '\r\e[K  %s❯ %s%s\n' "$CYN$B" "${@:_i+1:1}" "$N"
            else printf '\r\e[K    %s\n' "${@:_i+1:1}"; fi
        done
        IFS= read -rsn1 _k < /dev/tty || exit 1
        _d=0
        case $_k in
        $'\e') read -rsn2 -t 0.1 _k2 < /dev/tty; case $_k2 in '[A') _d=-1;; '[B') _d=1;; esac;;
        k) _d=-1;;
        j) _d=1;;
        [1-9]) [ "$_k" -le $_n ] && [ -n "${@:_k:1}" ] && _sel=$((_k - 1));;
        '') break;;
        esac
        # step over blank lines
        [ $_d != 0 ] && { _sel=$(( (_sel + _n + _d) % _n )); while [ -z "${@:_sel+1:1}" ]; do _sel=$(( (_sel + _n + _d) % _n )); done; }
        printf '\e[%dA' $_n
    done
    printf '\e[?25h\e[?7h'
    printf -v "$_var" '%s' $_sel
}

# checklist VAR ITEM...: tick any number of items (Space or the item's number toggles one, a: all or none), Enter to
# go on; VAR gets the indices of the ticked ones, space separated.  All ticked at first except the indices in
# $CHECK_OFF.  Without a terminal: that default.
checklist() {
    local _var=$1 _n=$(($# - 1)) _sel=0 _i _k _k2 _box _all _on=() _out=      # underscores: see prompt
    shift
    for ((_i = 0; _i < _n; _i++)); do _on[_i]=1; done
    for _i in $CHECK_OFF; do _on[_i]=0; done
    if [ -n "$TTY" ]; then
        printf '\e[?25l\e[?7l'                  # line wrap off: see menu
        while :; do
            for ((_i = 0; _i < _n; _i++)); do
                [ ${_on[_i]} = 1 ] && _box="[$GRN✓$N]" || _box='[ ]'
                if [ $_i = $_sel ]; then printf '\r\e[K  %s❯%s %s %s%s%s\n' "$CYN$B" "$N" "$_box" "$B" "${@:_i+1:1}" "$N"
                else printf '\r\e[K    %s %s\n' "$_box" "${@:_i+1:1}"; fi
            done
            printf '\r\e[K\n\r\e[K    %s↑↓ move · Space tick · a all/none · Enter go on%s\n' "$DIM" "$N"
            IFS= read -rsn1 _k < /dev/tty || exit 1
            case $_k in
            $'\e') read -rsn2 -t 0.1 _k2 < /dev/tty; case $_k2 in '[A') _sel=$(( (_sel + _n - 1) % _n ));; '[B') _sel=$(( (_sel + 1) % _n ));; esac;;
            k) _sel=$(( (_sel + _n - 1) % _n ));;
            j) _sel=$(( (_sel + 1) % _n ));;
            ' ') _on[_sel]=$((1 - _on[_sel]));;
            [1-9]) [ "$_k" -le $_n ] && { _sel=$((_k - 1)); _on[_sel]=$((1 - _on[_sel])); };;
            a) _all=1; for ((_i = 0; _i < _n; _i++)); do [ ${_on[_i]} = 1 ] || _all=0; done
               for ((_i = 0; _i < _n; _i++)); do _on[_i]=$((1 - _all)); done;;
            '') break;;
            esac
            printf '\e[%dA' $((_n + 2))
        done
        printf '\e[?25h\e[?7h'
    fi
    for ((_i = 0; _i < _n; _i++)); do [ ${_on[_i]} = 1 ] && _out="$_out $_i"; done
    printf -v "$_var" '%s' "${_out# }"
}

# need_sudo "why": ask for the sudo password now, not in the middle of a task
need_sudo() {
    [ -n "$DRY" ] && return 0
    sudo -n true 2>/dev/null && return 0
    info "sudo: $1"
    sudo -v < /dev/tty
}

# package that provides TOOL, for the package manager MGR
_pkg() {
    case $2:$1 in
    pacman:adb|pacman:fastboot|dnf:adb|dnf:fastboot) echo android-tools;;
    pacman:pyusb) echo python-pyusb;;  apt:pyusb) echo python3-usb;;  dnf:pyusb) echo python3-pyusb;;
    pacman:pyserial) echo python-pyserial;;  apt:pyserial) echo python3-serial;;  dnf:pyserial) echo python3-pyserial;;
    pacman:python3) echo python;;
    *:debugfs) echo e2fsprogs;;
    pacman:7z) echo p7zip;;  apt:7z) echo p7zip-full;;  dnf:7z) echo p7zip p7zip-plugins;;
    pacman:sqlite3|dnf:sqlite3) echo sqlite;;
    *:cc) echo gcc;;
    *:qemu-arm) echo qemu-user;;                    # Ubuntu 26.04 has no qemu-user-static any more
    *:sha256sum) echo coreutils;;
    apt:xz) echo xz-utils;;
    apt:ninja|dnf:ninja) echo ninja-build;;
    *) echo "$1";;
    esac
}
# python3 has to run, not only be found: on Windows it is often the Store's stand-in, which only fails
_have() {
    case $1 in
    pyusb) python3 -c 'import usb' 2>/dev/null;;
    pyserial) python3 -c 'import serial' 2>/dev/null;;
    python3) python3 -c '' 2>/dev/null;;
    *) command -v "$1" > /dev/null;;
    esac
}

# need_tools TOOL...: all there?  If not, offers to install them with the system's package manager.  TOOL is a command,
# or pyusb / pyserial (python3 modules).
need_tools() {
    local t miss=() mgr= cmd pk
    for t; do _have "$t" || miss+=("$t"); done
    [ ${#miss[@]} = 0 ] && { ok "all tools there"; return 0; }
    for t in pacman apt-get dnf; do command -v $t > /dev/null && { mgr=$t; break; }; done
    fail "missing: ${miss[*]}"
    if [ -n "$WINDOWS" ]; then
        info "curl and sha256sum come with Git for Windows; adb and fastboot with Android's platform-tools (winget install Google.PlatformTools); python3 from python.org."
        info "Put them on the PATH (open Git Bash again afterwards), then try again."
        return 1
    fi
    case $mgr in
    pacman) cmd="pacman -S --needed --noconfirm";;
    apt-get) cmd="apt-get install -y"; mgr=apt;;
    dnf) cmd="dnf install -y";;
    *) info "install them with your package manager, then try again"; return 1;;
    esac
    pk=$(for t in "${miss[@]}"; do _pkg "$t" $mgr; done | tr ' ' '\n' | sort -u | tr '\n' ' ')
    ask "Install ${pk% } with $mgr?" || return 1
    need_sudo "to install packages" || return 1
    task "Installing ${pk% }" sudo $cmd $pk || return 1
    [ -n "$DRY" ] && return 0
    for t in "${miss[@]}"; do _have "$t" || { fail "still missing: $t"; return 1; }; done
}

# udev_rules: scripts/51-echo-unlock.rules into /etc/udev/rules.d (adb, fastboot and the unlocks without sudo;
# ModemManager kept off the bootrom).  Its uaccess gives the devices only to whoever sits at the PC: a setup run over
# ssh saw no adb device (a Raspberry Pi, 2026-10-26).  Over ssh, 52-echo-unlock-ssh.rules gives them to a group the
# user is in already, so no new login: Debian's plugdev, Arch's adbusers, else the sudo group the setup needs anyway
# (plugdev alone does not exist on Arch or Fedora; OWNER= of a person's account is deprecated in udev)
udev_rules() {
    local d=/etc/udev/rules.d ssh= g=
    if [ -n "$SSH_CONNECTION" ]; then
        for g in plugdev adbusers sudo wheel ""; do [[ " $(id -nG) " == *" $g "* ]] && break; done
        [ -n "$g" ] || warn "Over ssh, and $USER is in none of plugdev, sudo or wheel: adb may not see the Echo (run the setup at the PC)."
        [ -n "$g" ] && ssh=$(printf '%s\n' \
            "# scripts/setup.sh, run over ssh by $USER: the Echos' USB devices for its group $g too (uaccess: only the seat's)" \
            "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"0e8d|1949\", MODE=\"0660\", GROUP=\"$g\"" \
            "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"0bb4\", ATTR{idProduct}==\"0c01\", MODE=\"0660\", GROUP=\"$g\"")
    fi
    cmp -s scripts/51-echo-unlock.rules $d/51-echo-unlock.rules &&
        { [ -z "$ssh" ] || [ "$(cat $d/52-echo-unlock-ssh.rules 2> /dev/null)" = "$ssh" ]; } && { ok "udev rules installed"; return 0; }
    need_sudo "to install udev rules" || return 1
    task "Installing udev rules" sh -c 'sudo cp scripts/51-echo-unlock.rules "$1"/ &&
        { [ -z "$2" ] || printf "%s\n" "$2" | sudo tee "$1"/52-echo-unlock-ssh.rules > /dev/null; } &&
        sudo udevadm control --reload && sudo udevadm trigger --subsystem-match=usb' sh $d "$ssh"
}

# qemu_arm: the qemu-arm tools/qrun.sh runs an INSTALL=boot model's policy tool with (QEMU, QEMU_URL, QEMU_SHA256 of
# its setup.sh): the system's; else on an x86_64 PC the static build of QEMU_URL into QEMU; else the package manager's
# (that build is x86_64: a Raspberry Pi, 2026-10-26).  Then the PID namespace qrun.sh needs (bionic's mutexes hang
# above pid 65535): Ubuntu 24.04 and later refuse users one (AppArmor), so it is allowed until the next boot here,
# before the root step, rather than found missing there.
# A 32-bit ARM PC (Raspberry Pi OS or DietPi armv7l) cannot run the policy tool for the root step: its qemu-arm is
# the same architecture as the tool, and bionic's linker there aborts loading the firmware's libc.so ("has invalid
# offset/size of the .strtab section", then SIGABRT in qemu-arm; issue #506, 2026-11-11).  Said before the unlock,
# which would have wiped the Echo by then; the same goes for an aarch64 PC with 16 KiB pages (Debian #1114725).
qemu_arm() {
    local k v pgsz
    case $(uname -m) in
    armv6*|armv7*|armv8l)
        warn "This PC is $(uname -m) (32-bit ARM): the root step runs the Echo's 32-bit ARM bionic magiskpolicy under qemu-arm, which aborts there on the firmware's libc.so (\"has invalid offset/size of the .strtab section\", SIGABRT). The boot image cannot be built."
        info "Use a 64-bit Linux PC instead (x86_64 or aarch64, e.g. an Ubuntu live USB stick)."
        [ -n "$DRY" ] || { ask "Go on anyway?" n || return 1; };;
    aarch64|arm64)
        pgsz=$(getconf PAGESIZE 2>/dev/null || echo 4096)
        [ "$pgsz" -le 4096 ] || {
            warn "This PC is $(uname -m) with $pgsz-byte pages: qemu-arm cannot run the Echo's 32-bit ARM bionic policy tool on such a kernel (it aborts loading the firmware's libc.so). The boot image cannot be built."
            info "Use a 4 KiB-page PC instead (x86_64, or an Ubuntu live USB stick)."
            [ -n "$DRY" ] || { ask "Go on anyway?" n || return 1; }
        };;
    esac
    if ! command -v qemu-arm > /dev/null && [ ! -x $QEMU ]; then
        if [ "$(uname -m)" = x86_64 ]; then
            mkdir -p toolchain
            task "Downloading qemu-arm (runs the policy tool on the PC)" sh -c "curl -fsSL -o $QEMU $QEMU_URL &&
                [ \"\$(sha256sum < $QEMU | cut -c1-64)\" = $QEMU_SHA256 ] && chmod 755 $QEMU" || { rm -f $QEMU; return 1; }
        else need_tools qemu-arm || return 1; fi
    fi
    [ -n "$DRY" ] || unshare --user --map-root-user --pid --fork true 2> /dev/null && return 0
    read -r k v <<< "$(tools/qrun.sh --userns)"
    if [ -z "$k" ]; then fail "This PC does not let users make namespaces (unshare --user), which tools/qrun.sh needs."; return 1; fi
    warn "This PC does not let users make namespaces (on Ubuntu 24.04 and later: AppArmor's default)."
    info "The root step patches the Echo's policy under tools/qrun.sh, which needs one."
    ask "Allow them until the next boot (sudo sysctl $k=$v)?" || return 1
    need_sudo "to allow user namespaces" || return 1
    task "Allowing user namespaces until the next boot" sudo sysctl -w "$k=$v" &&
        unshare --user --map-root-user --pid --fork true 2> /dev/null || { fail "still no user namespace"; return 1; }
}

# need_files DEST SHA256 "where to get it" [DEST SHA256 "where"]...: waits until every DEST is there with its checksum.
# Files are picked up from ~/Downloads or the repository root the moment they land there (not while a browser is still
# writing them), so the user only has to download them.
declare -A _seen
_good() { [ -z "$2" ] || [ "$(sha256sum < "$1" | cut -c1-64)" = "$2" ]; }
# Also takes the browser's renamed copies ("boot-root (1).zip"): two files of one name can be wanted (checkers needs
# both XDA threads' boot-root.zip).  A copy that is not the file is left alone; only one of the name itself is reported.
_pickup() {
    local f=$1 sum=$2 name=${1##*/} c sig
    for c in "$HOME/Downloads/$name" "./$name" "$HOME/Downloads/${name%.*} ("*")${name#"${name%.*}"}"; do
        [ -s "$c" ] && [ ! -e "$c.part" ] && [ ! -e "$c.crdownload" ] || continue
        sig=$(stat -c %s.%Y "$c"); [ "${_seen[$f:$c]}" = "$sig" ] && continue
        _seen[$f:$c]=$sig
        if _good "$c" "$sum"; then mkdir -p "${f%/*}"; mv "$c" "$f"; return 0; fi
        [ "${c##*/}" = "$name" ] && [ -z "$_PICKUP_QUIET" ] || continue
        # people renamed another firmware version to the expected name (issue #62): say that only this exact file does
        _clr; fail "$c is not the right file (checksum): only this exact file works, another version renamed to its name does not; download it from the link below"
    done
    return 1
}
need_files() {
    local dest=() sum=() src=() miss=() left lines=() i t0=$SECONDS
    while [ $# -ge 3 ]; do dest+=("$1"); sum+=("$2"); src+=("$3"); shift 3; done
    # two wanted files of one name: a copy that fits neither is not worth a word, it may be the other's
    _PICKUP_QUIET=$(printf '%s\n' "${dest[@]##*/}" | sort | uniq -d)
    for i in "${!dest[@]}"; do
        if [ -f "${dest[i]}" ] && ! _good "${dest[i]}" "${sum[i]}"; then
            mv "${dest[i]}" "${dest[i]}.wrong"; warn "${dest[i]##*/} is not the right file (checksum; another version does not work); moved aside to ${dest[i]}.wrong"
        fi
        [ -f "${dest[i]}" ] || _pickup "${dest[i]}" "${sum[i]}" || { miss+=($i); continue; }
        ok "${dest[i]##*/}"
    done
    [ ${#miss[@]} = 0 ] && return 0
    # "Waiting for 3 download(s)" with a clock read as the script downloading: people waited an hour (forum, 2026-10-15)
    for i in "${miss[@]}"; do lines+=("$B${dest[i]##*/}$N" "  $DIM${src[i]}$N"); done
    tell "Download these ${#miss[@]} file(s) yourself, in your browser" \
        "This script does NOT download them (the sites need a click or a login). Save each into $B$HOME/Downloads$N" \
        "(or this folder); it goes on by itself as soon as they are there." "" "${lines[@]}"
    [ -n "$DRY" ] && return 0
    while [ ${#miss[@]} -gt 0 ]; do
        left=()
        for i in "${miss[@]}"; do
            if _pickup "${dest[i]}" "${sum[i]}"; then _clr; ok "${dest[i]##*/}"; else left+=($i); fi
        done
        miss=("${left[@]}")
        [ ${#miss[@]} = 0 ] && break
        for i in {1..20}; do _tick "Waiting for you to save ${#miss[@]} file(s) into ~/Downloads" $t0; sleep 0.1; done
    done
    _clr
}

# build_mode: where the Echo's binaries come from (scripts/lib/build.sh), asked once and kept in $OUT/setup.build: the
# release build CI made of this commit, where GitHub has one (nothing to compile, so no NDK, kernel tools or firmware
# unpacking), or a build here.  Sets BUILD_MODE and exports PREBUILT for the scripts the steps run.
build_mode() {
    local t m
    # building takes Linux (the NDK's compilers, the firmware's ext4 image): on Windows the release's is the only one,
    # whatever an earlier run left in setup.build, and also when this step fails and is skipped
    if [ -n "$WINDOWS" ]; then
        build_mode_set prebuilt
        if t=$(prebuilt_tag); then ok "GitHub has a release build $(prebuilt_of $t)"; return 0; fi
        fail "no release build of this commit on GitHub, and on Windows nothing can be built"
        info "CI publishes one a few minutes after a push: then git checkout main && git pull. Or git checkout the newest release tag (git tag -l 'v*')."
        info "Changed files count too: git status has to show none."
        [ -n "$DRY" ]; return
    fi
    if [ -f $OUT/setup.build ]; then m=$(cat $OUT/setup.build)
    elif t=$(prebuilt_tag); then
        ok "GitHub has a release build $(prebuilt_of $t)"
        menu m "Use it (recommended): nothing to compile" "Build it here (Android NDK, 1 GB, and a compiler)"
        [ "$m" = 0 ] && m=prebuilt || m=source
    else
        m=source
        # a clean checkout between two releases went on to the NDK without a word, which filled a live USB session's
        # RAM disk (issue #132): the newest release is offered first, by its tag (checked out by hand: this script is
        # read as it runs), where it has this model's bundle (a model newer than it has none).  A ranged GET, not HEAD:
        # the download's redirect is signed for GET
        if [ -n "$TTY" ] && _clean && t=$(git tag -l 'v*' --sort=-creatordate | head -1) && [ -n "$t" ] &&
            curl -fsL --max-time 20 -r 0-0 -o /dev/null \
                "https://github.com/$UPDATE_REPO/releases/download/$t/hassmic-$DEVICE.bundle" 2>/dev/null; then
            info "no release build of this commit on GitHub (not published yet: CI takes a few minutes after a push)"
            ok "the newest release, $t, has one"
            menu m "Stop here and take $t (recommended): nothing to compile" "Build it here (Android NDK, 1 GB, and a compiler)"
            if [ "$m" = 0 ]; then
                tell "Take the release build" "git checkout $t" "scripts/setup.sh $DEVICE" \
                    "Its setup goes on where this one stopped. It is that release's setup too: what changed here since" \
                    "is left out, the Echo's side and the PC's (git log $t..main says what)."
                exit 0
            fi
            m=source
        else
            info "no release build of this commit on GitHub (changes here, or not published yet): it is built here"
        fi
    fi
    # the NDK is an x86_64 program: a Raspberry Pi 4 built with it under qemu-user's binfmt in ~15 min (2026-10-26)
    [ "$m" = source ] && [ "$(uname -m)" != x86_64 ] &&
        info "this PC is $(uname -m): the NDK (x86_64) runs here only under qemu-user's binfmt (qemu-user-binfmt), slowly"
    build_mode_set $m
    [ -n "$DRY" ] || echo $m > $OUT/setup.build      # after it: a build that is refused is not kept as the choice
}
build_mode_set() {
    BUILD_MODE=$1
    if [ "$1" = prebuilt ]; then export PREBUILT=1; else build_path_ok; export PREBUILT=0; fi
}

# Disk space, on the disk under the repository (firmware/, toolchain/ and build/ are in it).  A live USB session's own
# disk is RAM, about 7 GB on a tester's PC (issue #132): the NDK broke off there with "write error (disk full?)", and a
# Show's firmware, 6.7 GB at its peak, only fit an 8 GB stick with the .bin moved out.
NDK_MB=5200                         # r21e: the 1 GB zip, unpacked beside it into 4 GB
free_mb() { df -Pk . | awk 'NR == 2 { print int($4 / 1000) }'; }
# need_space MB WHAT: before a step fills the disk, rather than a write error in the middle of it
need_space() {
    [ -n "$DRY" ] || [ "$(free_mb)" -ge "$1" ] && return 0
    fail "$2 needs about $(( ($1 + 999) / 1000 )) GB free here, and there are $(df -Ph . | awk 'NR == 2 { print $4 }')"
    info "Make room, or move this folder to a bigger drive (on a live USB not the session's own disk: that is RAM), then try again."
    return 1
}
# space_ahead MB [MB_IMG]: said once at the start, what the setup is still to unpack here: MB of firmware (until its
# libraries are there; MB_IMG once the system image is) and, built here, the NDK.  A warning only: the steps that take
# it check again (need_space).
space_ahead() {
    local mb=0
    if [ -d $FW/rootfs/system/lib ]; then :; elif [ -n "$2" ] && [ -f $FW/images/system.img ]; then mb=$2; else mb=$1; fi
    [ "$BUILD_MODE" = prebuilt ] || [ -x $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang ] || mb=$((mb + NDK_MB))
    [ -n "$DRY" ] || [ "$(free_mb)" -ge $mb ] ||
        warn "less than $(( (mb + 999) / 1000 )) GB free here ($(df -Ph . | awk 'NR == 2 { print $4 }')): what this setup unpacks takes about that"
}

# Nothing here comes out of the XDA threads' files any more (2026-11-09: their author asks that they are only used by
# hand, as the threads say; unlock_thread).  The two programs the install took out of boot-root.zip come from where
# they were made instead, each checked against its own sha256 (a file that broke off is fetched again, issue #10):
#
# magiskpolicy_get: magiskpolicy (device.conf SEPOLICY_TOOL), which the install patches the Echo's SELinux policy with:
# devices/<codename>/sepolicy.rules (init may start our boot service as root; on the Shows adbd may go root too).  From
# Magisk's own release: v30.7's lib/armeabi-v7a/libmagiskpolicy.so is byte for byte the patch/magiskpolicy32 of the
# threads' boot-root.zip (Dots' and the Shows', 2026-11-09).  32-bit ARM, bionic: the Dots and athena run it on the Echo
# (install-system.sh), the Shows on the PC under qemu against the unpacked firmware (install-boot.sh).
MAGISK_URL=https://github.com/topjohnwu/Magisk/releases/download/v30.7/Magisk-v30.7.apk
MAGISK_SHA256=e0d32d2123532860f97123d927b1bb86c4e08e6fd8a48bfc6b5bee0afae9ebd5
MAGISKPOLICY_SHA256=e5fafc1fa9486950ce9ba476f5723754d260014515ced72b4560238e6c560f3a
magiskpolicy_get() {
    local apk=toolchain/Magisk-v30.7.apk
    [ -z "$DRY" ] && [ -f $SEPOLICY_TOOL ] && [ "$(sha256sum < $SEPOLICY_TOOL | cut -c1-64)" = $MAGISKPOLICY_SHA256 ] &&
        return 0
    task "Downloading magiskpolicy (Magisk v30.7, 12 MB)" sh -c "mkdir -p toolchain ${SEPOLICY_TOOL%/*} &&
        curl -fsSL -o $apk $MAGISK_URL && [ \"\$(sha256sum < $apk | cut -c1-64)\" = $MAGISK_SHA256 ] &&
        python3 scripts/zipmember.py $apk lib/armeabi-v7a/libmagiskpolicy.so $SEPOLICY_TOOL && chmod 755 $SEPOLICY_TOOL &&
        [ \"\$(sha256sum < $SEPOLICY_TOOL | cut -c1-64)\" = $MAGISKPOLICY_SHA256 ]" || { rm -f $SEPOLICY_TOOL $apk; return 1; }
    rm -f $apk
}
# adbd_get: the Shows' adbd for our root boot image (device.conf ADBD, mkbootroot.py --adbd): Fire OS's own is a user
# build and never stays root.  A userdebug one, which goes by ro.secure, from Google's own Android 7.1.1 emulator image
# (system-images;android-25;google_apis;armeabi-v7a r18): static, 32-bit ARM, FunctionFS and /dev/android_adb, the same
# properties and root_seclabel as the CyanogenMod build the threads' boot-root images carry, which the Shows took
# before.  Of the 953 MB zip only its ramdisk (1.3 MB) comes over, by HTTP ranges (scripts/zipmember.py).
ADBD_URL=https://dl.google.com/android/repository/sys-img/google_apis/armeabi-v7a-25_r18.zip
adbd_get() {
    [ -z "$DRY" ] && [ -f $ADBD ] && [ "$(sha256sum < $ADBD | cut -c1-64)" = $ADBD_SHA256 ] && return 0
    task "Downloading adbd (Google's Android 7.1.1 emulator image: its ramdisk, 1.3 MB)" sh -c "mkdir -p ${ADBD%/*} &&
        python3 scripts/zipmember.py $ADBD_URL armeabi-v7a/ramdisk.img $ADBD --cpio sbin/adbd && chmod 755 $ADBD &&
        [ \"\$(sha256sum < $ADBD | cut -c1-64)\" = $ADBD_SHA256 ]" || { rm -f $ADBD; return 1; }
}

# WINDOWS (scripts/setup.sh under Git Bash, issue #49): only an Echo that is unlocked already, i.e. on adb in Fire OS
# or TWRP (stock Fire OS has no adb).  The unlock is done by hand, as the model's XDA thread says (unlock_thread says
# why), and the threads' tools are Linux's; everything after them is adb, which works there.  unlock_elsewhere says so,
# with the model's WIN_UNLOCK if it has one.  A model with UNLOCK_WINDOWS gets to its step_unlock on Windows from stock
# (none since firebreak left the Echo Dot 2's, 2026-11-09).
unlock_elsewhere() {
    fail "On Windows this needs an Echo that is unlocked already, on adb over USB."
    info "Unlocked? Plug it in (Fire OS or TWRP, as \"adb devices\" lists it), then try again."
    info "Not yet: unlock it by hand, as its XDA thread says ($XDA), then go on here.${WIN_UNLOCK:+ $WIN_UNLOCK}"
}

# twrp_check: TWRP 3.7 or newer, before the firmware step wipes anything.  Every unlock here puts 3.7.0_9-0 on the
# recovery partition (ro.twrp.version in the ramdisks of amonet-biscuit v2.0.0, amonet-radar v1.0.0, amonet-checkers
# v2.0.1, kamakiri-donut v1.0.0 and v1.1.0: the same twrp-donut.img); an Echo unlocked some other way may have an
# older one, and the TWRP 3.2.3 of amonet v1 (Dots sold unlocked by EchoLocal) cannot install 6574.1 (issue #49), only
# found out after the wipe.  The property where it is set, else the log's first line ("Starting TWRP %s-%s on ...":
# version, then the commit).
TWRP_MIN=3.7
twrp_check() {
    local v maj min
    [ -n "$DRY" ] && return 0
    v=$(ashell getprop ro.twrp.version)
    [ -n "$v" ] || v=$(ashell "grep -o 'Starting TWRP [0-9][^ ]*' /tmp/recovery.log" | head -1 | sed 's/^Starting TWRP //')
    if [ -z "$v" ]; then
        warn "Could not tell this TWRP's version. It has to be $TWRP_MIN or newer to install $FIRMWARE_ID: an older one fails after the wipe."
        ask "Wipe and flash anyway?" n; return
    fi
    maj=${v%%.*} min=${v#*.}; min=${min%%[!0-9]*}
    if [ "$maj" -gt 3 ] 2>/dev/null || { [ "$maj" -eq 3 ] && [ "$min" -ge 7 ]; } 2>/dev/null; then ok "TWRP $v"; return 0; fi
    fail "TWRP $v is too old to install $FIRMWARE_ID ($TWRP_MIN or newer); nothing was wiped."
    info "Put this model's unlock on it again (it brings TWRP 3.7): $DDIR/README.md. That needs Linux on the PC itself."
    return 1
}

# rooted_already: the user said at the start that the Echo on USB is unlocked and rooted already (setup.sh marks the
# model's ROOTED_SKIP steps done and leaves "rooted" in the progress file): no unlock tool, no firmware to flash
rooted_already() { [[ " $DONE_IDS " == *" rooted "* ]]; }

# wipe_asked: the user chose "Start from scratch" on a rooted Echo (setup.sh leaves "wipe" in the progress file) and it
# has not happened yet.  The Echo Shows' step_system has nothing to write when the system is the right one already, but
# /data still holds what the Echo collected, so that promise is kept there; "wiped" stops a rerun wiping again.
wipe_asked() { [[ " $DONE_IDS " == *" wipe "* && " $DONE_IDS " != *" wiped "* ]]; }

# wipe_data: the Echo Shows' wipe in TWRP.  /data goes with the old system, as the Dots' step_flash wipes it: a newer
# build's app updates stay in /data/app and outlive the downgrade, and PackageManager runs them over the older /system.
# On an Echo Show 8 from build 0013222532996 (2026-11-01) 16 were left after the install, Spotlight's among them; with
# its system copy off the partition (STOCK_APPS_OUT) and Amazon's account apps gone it crashed every minute or so, a
# "Spotlight has stopped" on screen.  The Shows' TWRP has a screen, the Dots' none: answering its "Keep System Read
# only?" restarts USB, so it is answered first, not during the wipe.  Once per run: a write that failed and is tried
# again needs no second one.  Not by the progress file: a later run may find an Echo that booted its old system since.
wipe_data() {
    [ -z "$WIPED" ] || return 0
    todo "On the Echo's screen, get to TWRP's main menu" \
        "If it asks \"Keep System Read only?\", tap \"Keep Read Only\" and wait for the menu." \
        "Do not swipe to allow modifications."
    wait_adb recovery || return 1
    task "Wiping cache and data" wipe_twrp || { fail "the wipe did not take: try this step again"; return 1; }
    WIPED=1
    mark_done wiped
}
# wipe_twrp (the wipe, read back from /data/app) is install-boot.sh's too, for the uninstall: scripts/lib/twrp.sh.
# Run through task, in a process of its own.
. scripts/lib/twrp.sh

# kernel_tools: what Wi-Fi motion's kernel module is built with (make kernel-tools: the model's kernel sources and the
# compiler Amazon used), so that the build has it as CI's does.  Without them `make` quietly leaves the module out, and
# the install once stopped over the missing file (issue #5).
kernel_tools() {
    [ -z "$DRY" ] && KERNEL_TOOLS_CHECK=1 make -s kernel-tools DEVICE=$DEVICE > /dev/null 2>&1 &&
        { ok "kernel sources and compiler (Wi-Fi motion)"; return 0; }
    mkdir -p toolchain
    TASK_NOTE="du -ch toolchain/.kernel-tools.* 2>/dev/null | tail -1 | cut -f1" \
        task "Downloading kernel sources and compiler for Wi-Fi motion (115 MB)" make -s kernel-tools DEVICE=$DEVICE
}

# USB_ONLY (the guided setup): the Echo being set up is the one on USB; installed ones on adb over Wi-Fi must not be
# mistaken for it.  Its serial is looked up again each time (TWRP may report another one than Fire OS) and exported, so
# the scripts the steps run talk to it as well.  adb -d fails as soon as a second device is on USB (a phone, another
# Echo, an "unauthorized" one), and the setup then waited for an Echo that was there: ADB_USB_MANY lists them for
# waitfor's hint (issue #45).
usb_serial() {
    local s
    ADB_USB_MANY=$(adb devices -l 2>/dev/null | awk 'NR > 1 && / usb:/ { print $1 }')
    [ "$(echo "$ADB_USB_MANY" | grep -c .)" -gt 1 ] || ADB_USB_MANY=
    s=$(adb -d get-serialno 2>/dev/null)
    if [ -n "$s" ] && [ "$s" != unknown ]; then export ANDROID_SERIAL=$s; else unset ANDROID_SERIAL; return 1; fi
}

# With several Echos on adb, one has to be picked, as for every script (ANDROID_SERIAL).
pick_serial() {
    local list s
    [ -n "$ANDROID_SERIAL" ] || [ -n "$DRY" ] || [ -n "$USB_ONLY" ] && return 0
    list=($(adb devices 2>/dev/null | awk 'NR > 1 && $2 ~ /^(device|recovery)$/ { print $1 }'))
    [ ${#list[@]} -gt 1 ] || return 0
    say "More than one Echo is on adb. Which one?"
    menu s "${list[@]}"
    export ANDROID_SERIAL=${list[s]}
}
# adb_is device|recovery: the Echo on adb in that state?  Over Wi-Fi (ANDROID_SERIAL host:port) adb does not come back
# by itself after a reboot, so it is reconnected here.  ADB_OFFLINE counts the checks in a row that found it "offline"
# even after reconnecting: the Echo's adbd takes the connection and never answers.  Seen on an Echo Dot 3 after the
# Alexa app moved it to another Wi-Fi network and back (2026-10-05); only a power cycle brought adb back.
adb_is() {
    local s
    [ -n "$USB_ONLY" ] && { usb_serial || return 1; }
    s=$(adb get-state 2>/dev/null)
    if [ "$s" != "$1" ] && [[ $ANDROID_SERIAL == *:* ]]; then
        [ "$s" = offline ] && adb disconnect "$ANDROID_SERIAL" > /dev/null 2>&1
        timeout 5 adb connect "$ANDROID_SERIAL" > /dev/null 2>&1; s=$(adb get-state 2>/dev/null)
    fi
    [ "$s" = offline ] && ADB_OFFLINE=$((${ADB_OFFLINE:-0} + 1)) || ADB_OFFLINE=0
    [ "$s" = "$1" ]
}

# wait_adb device|recovery [hint]: until the Echo is on adb in that state; hint: what to do when nothing came in a
# minute, in place of the replug every model has
wait_adb() {
    local hint="Nothing yet? Unplug the Echo's power and plug it back in."   # not in ${2:-...}: bash quotes on its '
    pick_serial
    case $1 in
    recovery) waitfor "Waiting for TWRP (white ring)|TWRP is up" "adb_is recovery" "${2:-$hint}";;
    # an unlocked Echo shows fastboot as a rainbow, not the green of a stock one: people looking for green missed it
    *) waitfor "Waiting for the Echo to boot|Echo is up" "adb_is device" \
           "${2:-$hint Rainbow ring? That is fastboot on an unlocked Echo: fastboot reboot.}";;
    esac
}

# The unlocks are R0rt1z2's (kamakiri, amonet, saiyaku; the model's XDA thread, $XDA), and their author asks that they
# are run by hand, as the thread says, never from an installer, a wrapper or a script (kamakiri-donut v1.1.0's LICENSE
# and README, 2026-11-06).  Which Echos and board revisions one is for, how to get the Echo ready, the timing, what to do
# when a step stalls and which files go with which revision are the thread's, kept current with its files; a copy here
# goes stale, and a stalled run reported here never reaches the one who can fix it.  So no setup here runs an unlock
# or retells its steps (issue #154's framing of amonet's fastbrick went with that, 2026-11-09): unlock_thread names the
# thread and waits while the person works through it in a terminal of their own, then the step looks at what came of
# it, the Echo on adb (twrp_or_unlocked).  The same for boot-root, the threads' root zip (root_thread).

# unlock_thread TOOL UNTIL [LINE]...: the unlock by hand, TOOL as $XDA says, until UNTIL ("TWRP is running on the Echo
# (white ring)"); Enter when done.  Then up to 3 min for the Echo on adb (TWRP, or Fire OS: stock has no adb): an Enter
# pressed while TWRP still starts must not fail the step, whose retry shows all of this again; none there: where to go
# on, the thread first, then the model's LINEs.  Returns 0 with the Echo on adb.  Which firmware versions still unlock
# is not tracked here (the threads know, as far as anyone does): the person is told only that older is likelier.
unlock_thread() {
    local tool=$1 until=$2; shift 2
    todo "Unlock the Echo by hand: $tool, as its XDA thread says" \
        "$B$XDA$N" \
        "" \
        "Open the thread in your browser and follow it from its first post, in a terminal window of its own." \
        "Which Echos it is for, which files to download, how to get the Echo ready and every command: all of it" \
        "is there, and kept up to date. This setup does not run $tool and does not repeat its steps: R0rt1z2" \
        "asks (since kamakiri-donut v1.1.0) that his unlocks are only ever run by hand, as his threads say." \
        "" \
        "The older the Echo's firmware, the likelier the unlock works: updates close the holes it uses. Which" \
        "versions still unlock is not tracked here, and an unlock that does not take can leave the Echo unusable." \
        "" \
        "${B}Stop once $until$N: this setup does the rest." \
        "Then come back to this window and press Enter: it checks the Echo and goes on from there." \
        "" \
        "Stuck, or the Echo does something the thread does not say? Ask in the thread, with what the Echo did," \
        "in your own words, and the tool's output or log as it is."
    pick_serial
    waitfor "Looking for the Echo on adb|The Echo is on adb" 'adb_is recovery || adb_is device' \
        "Nothing on adb yet. Is TWRP running, with the USB cable to this PC in? Still looking for 2 minutes." 60 180 &&
        return 0
    tell "The Echo is not on adb: the unlock is not finished" \
        "Once $until, it is on adb (the USB cable to this PC plugged in)." \
        "Go on in the thread, and ask there if it does not say what to do. Then press Enter here to look again." \
        "$@"
    return 1
}

# twrp_or_unlocked [HINT] [THEN]: an unlocked Echo is on adb (stock Fire OS has none): in TWRP, 0; or in Fire OS, which
# the unlock left with TWRP on the recovery partition, restarted into it, 0 once TWRP is up (HINT: how to start TWRP by
# hand, for wait_adb; THEN: a function run between the restart and the wait, the Shows' twrp_screen).  1: not on adb,
# the unlock is still to do; 2: on adb, but TWRP did not come up.  A dry run: 1.
twrp_or_unlocked() {
    [ -n "$DRY" ] && return 1
    adb_is recovery && { ok "TWRP is running"; return 0; }
    adb_is device || return 1
    ok "unlocked already (Fire OS on adb: stock has none)"
    task "Restarting into TWRP" adb reboot recovery || return 2
    [ -n "$2" ] && "$2"
    wait_adb recovery "$1" || return 2
}

# root_thread THREAD [HINT] [LINE]...: the whole root step, boot-root by hand as THREAD says.  boot-root.zip is
# R0rt1z2's, from the same threads, and installed the way they say, as the unlock is (unlock_thread says why): the
# thread's current file; the setup neither downloads nor reads it (magiskpolicy_get says where the policy tool comes
# from).  First the Echo on adb, TWRP or Fire OS, without a time limit: a run of this step
# again may find it still in Fire OS's first start after boot-root, and waiting for TWRP alone would never end there.
# Root adb then is the result already; Fire OS without it is restarted into TWRP (HINT: how to start TWRP by hand, for
# the waits).  Enter when done, then up to 10 min for root adb: the first start after a firmware flash and a wipe takes
# minutes (the old step waited without a limit); none: where to go on, then the model's LINEs.  Returns 0 with root adb.
root_adb() { adb_is device && [ "$(ashell id -u)" = 0 ]; }
root_thread() {
    # without HINT: stock Fire OS has no adb, and a replug alone starts it again, so TWRP the way the thread starts it
    local thread=$1 hint=$2 replug="Nothing on adb yet? Fire OS has no adb before boot-root: start TWRP as the thread says."
    shift 2
    pick_serial
    if [ -z "$DRY" ]; then
        root_adb && { ok "root adb already"; return 0; }
        waitfor "Waiting for the Echo on adb (TWRP or Fire OS)|The Echo is on adb" 'adb_is recovery || adb_is device' \
            "${hint:-$replug}" 180 || return 1
        root_adb && { ok "root adb"; return 0; }
        # Fire OS on adb without root: let a start that is still going finish first (root adb may come at its end)
        # rather than restart it under the person's hands, then TWRP for boot-root
        if adb_is device; then
            waitfor "Waiting for Fire OS to finish starting|Fire OS is up" \
                '[ "$(ashell getprop sys.boot_completed)" = 1 ] || root_adb' "" 60 300
            root_adb && { ok "root adb"; return 0; }
            task "Restarting into TWRP" adb reboot recovery || return 1
            wait_adb recovery "$hint" || return 1
        fi
    fi
    todo "Root the Echo by hand: boot-root, as the XDA thread says" \
        "$B$thread$N" \
        "" \
        "TWRP is running on the Echo. Install boot-root as the thread says, with the file the thread offers now." \
        "This setup does not install it, and does not use it: like the unlock, it is done as its thread says." \
        "" \
        "${B}Stop once the Echo has started Fire OS again$N. Then press Enter here: it checks for root over adb." \
        "" \
        "Stuck, or the Echo does something the thread does not say? Ask in the thread, with what the Echo did," \
        "in your own words."
    waitfor "Looking for root adb (Fire OS's first start can take minutes)|adb is root" 'root_adb' \
        "Still no root adb after 3 minutes. The Echo's ring or screen still busy? Give it time." 180 600 && return 0
    tell "No root adb: boot-root is not in place yet" \
        "Once it is installed and Fire OS has started, adb is a root shell (\"adb shell id -u\" says 0)." \
        "Go on in the thread, and ask there if it does not say what to do. Then press Enter here to look again." \
        "$@"
    return 1
}

# ashell CMD: adb shell, output without the carriage returns
ashell() { adb shell "$@" | tr -d '\r'; }

# satellite_running: the satellite's own hassmic runs.  pidof alone does not say so: at the satellite's start main.sh
# runs hassmic as root for other jobs, -G (the light ring's 2422 files, then sysinstall.sh copies them with no
# hassmic running at all) and -S (the avahi service file), and an update's staging runs -T.  On a first boot the copy
# takes long: radar was up at boot + 129 s, and the "stays up" check had seen -G, then nothing (issue #224).  The
# daemon is the one started with -P (main.sh's loop, always) and without -S; its log reader is a fork of it.  Command
# lines read on the PC: the Echo's shells differ in what they have, cat they all have.  A pid gone is an empty line.
satellite_running() {
    adb shell 'for p in $(pidof hassmic); do cat /proc/$p/cmdline; echo; done' 2>/dev/null | tr '\0\r' '  ' |
        grep ' -P ' | grep -v -q -E ' -S( |$)'
}
stays_up() { sleep 10; satellite_running; }

# network_lock, network_wifi: every model's step_network after copying hassmic over, in two parts that can also be
# called one by one (issue #49).  The lock: lockdown.sh closes adb over Wi-Fi, which stock opens at every boot, and
# restarts adbd a second after it ends to do so (so not over adb over Wi-Fi: that connection would be gone for good).
# Its own exit status does not count (an older lockdown.sh restarted adbd under itself: exit 255 with the rules not
# loaded); "lockdown.sh check" does, asked until adb is back and it passes, 30 s at most.  Its word, not its exit
# status: adb shell passes that on only with the shell protocol.
network_lock() {
    [[ $ANDROID_SERIAL == *:* ]] && { fail "Locking down closes adb over Wi-Fi: connect the Echo by USB for this step"; return 1; }
    wait_adb device || return 1
    task "Locking down the Echo's internet access" sh -c 'adb shell sh /data/local/hassmic/lockdown.sh
        for i in $(seq 30); do
            sleep 1; adb shell "sh /data/local/hassmic/lockdown.sh check && echo LOCKED" 2>&1 | grep -q LOCKED && exit 0
        done; exit 1'
}
network_wifi() {
    wait_adb device || return 1
    wifi_conf
    # a typo in what was just typed would otherwise be retried forever
    task "Joining Wi-Fi" scripts/wifi-join.sh || { [ -n "$WIFI_NEW" ] && rm -f secrets/wifi.conf; return 1; }
    # the Wi-Fi profile survives a reboot, the egress lock does not until the install
    warn "Do not restart the Echo until it is installed."
    info "A fixed address: reserve one in your router (DHCP reservation), or the Echo keeps one of its own (asked at the install)."
}

# ---- a fixed address (issue #191): asked with the settings to start with, set once the installed satellite runs, as
# the settings page sets it (System, "Network address"): root's wifi.sh tries it and keeps it only once a connection
# from elsewhere reaches the Echo there within two minutes.  This PC is that connection: it asks the new address for
# the page's hello while root waits (on another network than the Echo, Home Assistant has to reach it instead).
# The checks are the page's words for what wifi.c and wifi.sh refuse (web/app.js addrProblem).
ipnum() {   # a.b.c.d -> its value; fails on anything else (no leading zeros)
    [[ $1 =~ ^(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})$ ]] || return 1
    local a=${BASH_REMATCH[1]} b=${BASH_REMATCH[2]} c=${BASH_REMATCH[3]} d=${BASH_REMATCH[4]}
    [ $a -le 255 ] && [ $b -le 255 ] && [ $c -le 255 ] && [ $d -le 255 ] || return 1
    echo $(( (a << 24) | (b << 16) | (c << 8) | d ))
}
mask_bits() { echo $(( (0xffffffff << (32 - $1)) & 0xffffffff )); }
mask_dotted() { local m; m=$(mask_bits $1); echo "$(( m >> 24 & 255 )).$(( m >> 16 & 255 )).$(( m >> 8 & 255 )).$(( m & 255 ))"; }
prefix_of() {   # 255.255.255.0, /24 or 24 -> 24, for 8 to 30; fails on anything else
    local t=${1#/} n p
    # base 10 said: bash takes "08" for octal and fails on it
    if [[ $t =~ ^[0-9]{1,2}$ ]]; then t=$((10#$t)); [ $t -ge 8 ] && [ $t -le 30 ] && echo $t; return; fi
    n=$(ipnum "$t") || return 1
    for ((p = 8; p <= 30; p++)); do [ $n = $(mask_bits $p) ] && { echo $p; return 0; }; done
    return 1
}
unicast_num() { [ -n "$1" ] && [ $(( $1 >> 24 )) != 0 ] && [ $(( $1 >> 24 )) != 127 ] && [ $(( $1 >> 24 )) -lt 224 ]; }
addr_problem() {   # ip mask gateway dns [dns2]: what is wrong with them, nothing when all is well
    local ip gw d1 d2 pre m host hi hg
    ip=$(ipnum "$1"); unicast_num "$ip" || { echo "The address is not one a device can have (four numbers 0 to 255, as 192.168.1.50)."; return; }
    pre=$(prefix_of "$2") || { echo "The subnet mask is not one of a home network (255.0.0.0 to 255.255.255.252)."; return; }
    gw=$(ipnum "$3"); unicast_num "$gw" || { echo "The router's address is not one a device can have."; return; }
    d1=$(ipnum "$4"); d2=; [ -z "$5" ] || d2=$(ipnum "$5") || d2=x
    unicast_num "$d1" && { [ -z "$5" ] || { [ "$d2" != x ] && unicast_num "$d2"; }; } || { echo "A DNS server's address is not one a device can have."; return; }
    m=$(mask_bits $pre) host=$(( ~$(mask_bits $pre) & 0xffffffff ))
    hi=$(( ip & host )) hg=$(( gw & host ))
    [ $(( ip & m )) = $(( gw & m )) ] || { echo "The router is not in the Echo's network: with that subnet mask the two addresses must begin alike."; return; }
    [ $ip != $gw ] || { echo "That is the router's own address."; return; }
    [ $hi != 0 ] && [ $hi != $host ] || { echo "That address is the network's own (the first or the last of it): no device can have it."; return; }
    [ $hg != 0 ] && [ $hg != $host ] || echo "The router's address is the network's own (the first or the last of it)."
}
# fixed_ask: FIXED="<ip> <prefix> <gateway> <dns> <dns2|->" or empty (the router's address, as before).  The mask, router
# and DNS servers offered are what the Echo has from the router now (its dhcpcd's properties; Android: its route table
# and net.dns*)
fixed_ask() {
    local cur mask gw d1 d2 ip m g n1 n2 why
    FIXED=
    if [ -z "$DRY" ]; then
        cur=$(ashell ifconfig $WLAN | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')
        mask=$(ashell ifconfig $WLAN | sed -n 's/.*Mask:\([0-9.]*\).*/\1/p')
        gw=$(ashell getprop dhcp.$WLAN.gateway)
        [ -n "$gw" ] && [ "$gw" != 0.0.0.0 ] || gw=$(ashell "ip route show table all 2>/dev/null" | sed -n "s/^default via \([0-9.]*\) dev $WLAN .*/\1/p" | head -n 1)
        d1=$(ashell getprop dhcp.$WLAN.dns1) d2=$(ashell getprop dhcp.$WLAN.dns2)
        [ -n "$d1" ] || d1=$(ashell getprop net.dns1) d2=$(ashell getprop net.dns2)
    fi
    info "Its address now: ${cur:-none yet}, from your router. A reservation in the router keeps it the same; or the Echo keeps one of its own."
    info "A fixed address of its own: pick one outside the range your router hands out (its DHCP pool), or two devices may get the same one."
    while :; do
        prompt ip "Fixed address (Enter: from the router, as now)" ""
        [ -n "$ip" ] || return 0
        prompt m "Subnet mask" "$mask"
        prompt g "Router" "$gw"
        prompt n1 "DNS server" "${d1:-$g}"
        prompt n2 "Second DNS server (- for none)" "${d2:--}"
        [ "$n2" = - ] && n2=
        why=$(addr_problem "$ip" "$m" "$g" "$n1" "$n2")
        [ -z "$why" ] && break
        warn "$why"
    done
    FIXED="$ip $(prefix_of "$m") $g $n1 ${n2:--}"
}
# fixed_set: hands FIXED to root as the settings page's request would (state/wifi-request, hassmic's user's; main.sh's
# watcher takes it within 2 s) and follows it: while root waits to be reached, this PC asks the new address.
FIXED_R=                # FIXED_WAIT: how long fixed_set waits for root's word (s; tests shorten it)
fixed_look() {
    local id=$1 ip=$2 r
    r=$(ashell cat /data/local/hassmic/wifi/address-result 2>/dev/null)
    case "$r" in
    "$id waiting "*) curl -s -m 2 -o /dev/null "http://$ip:28931/api/hello"; return 1;;
    "$id ok "*|"$id failed "*) FIXED_R=$r; return 0;;
    *) return 1;;
    esac
}
fixed_set() {
    local id=$(( RANDOM * 32768 + RANDOM + 1 )) ip=${FIXED%% *} why
    [ -n "$FIXED" ] || return 0
    FIXED_R=
    # adb over Wi-Fi goes to the address the Echo leaves: the answer would never come back here
    if [[ $ANDROID_SERIAL == *:* ]]; then
        warn "Over adb on Wi-Fi the setup would lose the Echo as its address changes: set $ip on its settings page (System, Network address)."
        return 0
    fi
    task "Asking the Echo for $ip" adb shell "echo 'address $id fixed $FIXED' > /data/local/hassmic/state/wifi-request &&
        chown $DAEMON_USER /data/local/hassmic/state/wifi-request && chmod 600 /data/local/hassmic/state/wifi-request" || return 1
    if ! waitfor "Setting $ip: the Echo keeps it once this PC reaches it there|The Echo answered" "fixed_look $id $ip" \
        "No answer yet: is this PC on the Echo's network? Else Home Assistant has to reach it there" 60 ${FIXED_WAIT:-300}; then
        warn "No word from the Echo on $ip: its settings page (System, Network address) says what it has."
        return 0
    fi
    [ -n "$DRY" ] && return 0
    case "$FIXED_R" in
    *" ok "*) ok "Fixed address: $ip";;
    *)
        why=$(echo "$FIXED_R" | cut -d' ' -f3)
        case $why in
        inuse) warn "Another device answers at $ip already: the Echo keeps its address from the router.";;
        nogateway) warn "On $ip the router did not answer (its address, the subnet mask?): the Echo went back to its address from the router.";;
        unreached) warn "Nothing reached the Echo at $ip within two minutes: it went back to its address from the router.";;
        *) warn "The Echo did not take $ip ($why): it keeps its address from the router.";;
        esac
        info "Later: its settings page, System, Network address.";;
    esac
}

# preset_ok FILE: an export of the settings page (name=value lines, # comments), nothing else
preset_ok() { ! grep -v -e '^[[:space:]]*$' -e '^#' "$1" | grep -qv '^[a-z_][a-z0-9_]*=[^[:cntrl:]]*$'; }

# push_preset FILE: hand it to hassmic (state/preset, its own user's), which applies it once when it starts; restart
# it (main.sh starts it again).  The .applied of an earlier preset goes first: install_satellite waits for that file,
# and an old one passed the wait at once (issue #49).
PRESET_ON_ECHO=/data/local/hassmic/state/preset
push_preset() {
    local f=$1
    [ -z "$WINDOWS" ] || f=$(cygpath -m "$f")     # adb.exe takes C:/...; Git Bash leaves paths alone (MSYS_NO_PATHCONV)
    adb shell rm -f $PRESET_ON_ECHO.applied && adb push "$f" $PRESET_ON_ECHO &&
        adb shell "chown $DAEMON_USER $PRESET_ON_ECHO; chmod 600 $PRESET_ON_ECHO; kill \$(pidof hassmic)"
}

# firmware_accept: before hassmic goes onto a model installed from the running OS (INSTALL=running: no firmware step
# puts the pinned build back) whose stock libraries are not the pinned firmware's (firmware_ok): the person decides
# here, since install-system.sh runs under task with no terminal to ask on (device_check_firmware), and the answer goes
# to it as HASSMIC_FIRMWARE_OK=1.  Asked again by a later run of the setup: the answer is kept nowhere.
firmware_accept() {
    local fw a
    [ -z "$DRY" ] && [ "$INSTALL" = running ] && [ "$HASSMIC_FIRMWARE_OK" != 1 ] || return 0
    fw=$(ashell getprop ro.build.display.id)
    firmware_ok "$fw" && return 0
    printf '\n'
    warn "${B}This Echo runs $fw; hassmic is built and tested for $FIRMWARE_ID.$N"
    if [ -n "$PROBE_DIFF" ]; then
        warn "Of the stock files scripts/probe.sh compares (the audio and wake word code), these differ from $FIRMWARE_ID's:"
        printf '%s\n' "$PROBE_DIFF" | sed 's/^ */      /'
    else
        warn "scripts/probe.sh did not run: whether its libraries are $FIRMWARE_ID's is not known."
    fi
    warn "If Amazon changed the audio or wake word code in them, hassmic may crash or hear nothing."
    prompt a "Type yes to install on $fw anyway:"
    [ "$a" = yes ] || { info "Nothing installed: hassmic is built for $FIRMWARE_ID ($DDIR/README.md)."; return 1; }
    export HASSMIC_FIRMWARE_OK=1
}

# install_satellite: the last step of every model.  Installs (scripts/install-system.sh), waits until the installed
# satellite runs; the Echo names itself (model and MAC address, read from its log), people name it in Home Assistant.  Settings to start with (--preset, or asked): an export of another Echo's settings page.  Name and address go to $OUT/setup.env for the final screen.  There is no trial run before
# it: run.sh does not read hassmic.conf, so a trial announced itself under the default name, and Home Assistant kept that
# device next to the installed one.
install_satellite() {
    local name ip tok
    if [ -z "$PRESET" ]; then
        prompt PRESET "Settings to start with: a file exported on another Echo's settings page (Enter for none)" ""
        PRESET=${PRESET/#\~/$HOME}
    fi
    while [ -n "$PRESET" ] && ! { [ -f "$PRESET" ] && preset_ok "$PRESET"; }; do
        warn "$PRESET: not a settings export (name=value lines)"
        prompt PRESET "Settings file (Enter for none)" ""
    done
    wait_adb device || return 1
    fixed_ask
    firmware_accept || return 1
    if [ "$INSTALL" = boot ]; then   # in the foreground: a new boot image may need the power replugged (install-boot.sh)
        live "Installing (the Echo reboots)" bash -o pipefail -c "scripts/install-system.sh 2>&1 | tee -a '$LOG'" || return 1
    else task "Installing (the Echo reboots)" scripts/install-system.sh || return 1; fi
    [ -n "$DRY" ] || sleep 10
    wait_adb device || return 1
    # main.sh restarts a hassmic that dies, so it has to be seen twice, 10 s apart, to not be a crash loop.  A first
    # boot installs the light ring's set before hassmic starts (radar: up at boot + 129 s), hence 240 s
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
    name=$(ashell "grep -o 'name: .* (node' /data/local/hassmic/boot.log" | tail -1 | sed 's/^name: //; s/ (node$//')
    ip=$(ashell ifconfig $WLAN | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')     # toybox ifconfig; no ip on the Echo
    # hassmic logs its Sendspin pairing token at every start
    tok=$(ashell "grep -o 'SP:0[A-Z0-9]*' /data/local/hassmic/boot.log" | tail -1)
    printf 'SAT_NAME=%q\nSAT_IP=%q\nSAT_TOKEN=%q\n' "$name" "$ip" "$tok" > $OUT/setup.env
}

# install_screen_apps: screen models only, after install_satellite.  Kiosk Satellite is the user's to want (scripts/lib/kiosk.sh
# fetches it); its setup has text fields, so yes to it brings the keyboard along, and no still offers the keyboard alone.
. scripts/lib/kiosk.sh
install_screen_apps() {
    info "Kiosk Satellite shows a Home Assistant dashboard on the screen; this Echo stays the voice assistant."
    info "It is someone else's app with the power of an adb shell (docs/SECURITY.md), and it updates itself from the internet."
    if ask "Install Kiosk Satellite?" n; then
        wait_adb device || return 1
        task "Installing Simple Keyboard" keyboard_get || warn "the keyboard was not installed; the app's setup can still be done from a PC"
        if task "Installing Kiosk Satellite, newest release" kiosk_get; then echo 'SAT_KIOSK=1' >> $OUT/setup.env
        else warn "Kiosk Satellite was not installed; later: scripts/kiosk-install.sh"; fi
        return 0
    fi
    info "The Echo has no on-screen keyboard. Simple Keyboard (open source, no network access) adds one, for an app you type into."
    ask "Install Simple Keyboard?" n || return 0
    wait_adb device || return 1
    task "Installing Simple Keyboard" keyboard_get || warn "the keyboard was not installed; install any keyboard app by hand"
}

# done_screen [line]...: the end: what to do in Home Assistant, then the model's own notes
done_screen() {
    local SAT_NAME="$MODEL_NAME" SAT_IP= SAT_TOKEN= SAT_KIOSK=
    [ -f $OUT/setup.env ] && . $OUT/setup.env
    printf '  %s%s"%s" is running%s%s\n' "$GRN$B" "✓ " "$SAT_NAME" "${SAT_IP:+ at $SAT_IP}" "$N"
    tell "Add it in Home Assistant" \
        "Settings → Devices & services → discovered ESPHome \"$SAT_NAME\" → Add, and give it its name there" \
        "${DIM}(not listed? Add ESPHome by hand: ${SAT_IP:-its IP}, port 26053, no encryption key)$N" \
        "${DIM}Home Assistant 2026.8 or later then gives the Echo its encryption key by itself; an older one cannot,$N" \
        "${DIM}and without the key Home Assistant does not set the Echo's clock (the wiki: In Home Assistant, \"The encryption key\").$N" \
        "Then pick an Assist pipeline (and the wake word) in its settings, and under Configure tick" \
        "\"Allow the device to perform Home Assistant actions\": the words of Bluetooth connection announcements" \
        "and the fallback of the Echos' wake word arbitration need it."
    tell "Its settings page" \
        "http://${SAT_IP:-<its IP>}:28931/ (log in with a press of the action button)" \
        "${DIM}Features, settings Home Assistant does not show, the other Echos.$N"
    [ -n "$SAT_TOKEN" ] && tell "Music Assistant (optional)" \
        "It finds the Echo by itself; to play on it, pair it with this token:" \
        "$B$SAT_TOKEN$N" \
        "${DIM}Or switch on \"Music Assistant without pairing\" on the settings page (any server on the LAN may then play).$N"
    [ -n "$SAT_KIOSK" ] && tell "Kiosk Satellite" \
        "The Echo opens it by itself. Do its setup from this PC, where you can paste the Home Assistant token:" \
        "http://${SAT_IP:-<its IP>}:2324" \
        "${DIM}Leave its voice assistant off. Scanning a QR code needs \"Kiosk Satellite camera\" on the settings page.$N"
    tell "The next Echo" \
        "scripts/setup.sh${DEVICE:+ $DEVICE} --restart" \
        "${DIM}With this one's settings: export them on its settings page first; the install step asks for the file.$N"
    # a model's setup.sh clears it where the Echo takes no updates signed here (firebreak.sh: the released layer's key)
    [ -z "${UPDATE_KEY_HERE-1}" ] || warn "Back up secrets/update.key: it signs your updates."
    local l; for l; do info "$l"; done
    printf '\n'
}
