#!/bin/bash
# The guided setup of the Echos gamer-firebreak roots (scripts/lib/firebreak.sh, devices/<codename>/setup.sh: cannoli,
# cheesecake, brownie, laser; setup_firebreak_test.sh <codename>), its real steps with stand-ins for adb, gamer-firebreak,
# GitHub, sudo and the prompts: nothing here needs an Echo or the network, and nothing is installed.  What went wrong
# in its first version (PR #431): a dry run that failed, any rooted Dot taken for one with the port, a fixed address
# asked for before the Dot had a network, a layer that broke off kept as the layer.
cd "$(dirname "$0")/../.."; Q=$(mktemp -d); trap 'rm -rf "$Q"' EXIT; fail=0
ok_() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
. scripts/lib/setup.sh > /dev/null 2>&1
fail() { printf '  ✗ %s\n' "$*"; }     # the library's; the count above is a variable
DEVICE=${1:?codename} DDIR=devices/$1; . $DDIR/device.conf
FW=$Q/fw OUT=$Q DAEMON_USER=puffin LOG=$Q/log TTY= DRY= WINDOWS= USB_ONLY=1 UPDATE_REPO=some/repo PRESET= SSH_CONNECTION=
. $DDIR/setup.sh
FIREBREAK=$Q/firebreak UDEV_RULES=$Q/rules WIFI_WAIT=2 HOME=$Q
sleep() { SECONDS=$((SECONDS + 1)); }; _tick() { :; }

# --- the stand-ins: the Dot is what these say
UIDN=0 PORT= IP= STATE_ADB=device RUNS=1 NOISE=$(echo noise | sha256sum | cut -c1-64) FIREBREAK_BACKUPS=$Q/backups
adb_60() { adb "$@"; }; USB_SLEEP=$Q/none
link_read() { echo x >> $Q/reads; [ -n "$BREAKS" ] && [ $(wc -l < $Q/reads) -ge $BREAKS ] && { echo short; return; }; echo "$READS"; }
usb_serial() { [ -n "$STATE_ADB" ] && export ANDROID_SERIAL=dot; }
adb() {
    echo "adb $*" >> $Q/calls
    case "$*" in
    get-state) echo "$STATE_ADB";;
    "shell id -u") echo "$UIDN";;
    "devices -l") [ -z "$OFFLINE" ] || printf 'List of devices attached\n%s\n' "$OFFLINE";;
    *"/dev/urandom"*) [ -z "$NOLINK" ] && echo "$NOISE  /tmp/hassmic-link";;
    *boot_a*) echo "$BOOT_A  -";;
    *ro.product.device*) echo "$PROD";;
    *"/system/hassmic/VERSION"*) [ -f $Q/port ] && echo 2026.12.25.000000;;
    *cmdline*) [ -n "$RUNS" ] && printf '/system/hassmic/hassmic\0-P\0esphome\0';;
    push*) cp "$2" $Q/pushed; ls -l "$2" | cut -c1-10 > $Q/mode;;
    *"wifi/result"*) [ -s $Q/pushed ] && [ -n "$ANSWER" ] && echo "${OTHER_ID:-$(cut -d' ' -f2 $Q/pushed)} $ANSWER"; case "$ANSWER" in ok*) touch $Q/ip;; esac;;
    *ifconfig*) [ -f $Q/ip ] && echo "          inet addr:192.168.1.40  Bcast:192.168.1.255  Mask:255.255.255.0";;
    *"grep -o 'name: "*) echo "name: Echo Dot 5 aabbcc (node echo-dot-5-aabbcc)";;
    esac
}
uv() { echo "uv $* serial=${ANDROID_SERIAL-none}" >> $Q/calls; [ "$1" = run ] && [ -n "$FB_PORT" ] && touch $Q/port; return ${FB_EXIT:-0}; }
build_path_ok() { :; }        # scripts/lib/build.sh is not sourced here
git() { echo "git $*" >> $Q/calls; [ "$1" != clone ] || { mkdir -p "$3/contrib"; echo rule > "$3/contrib/73-$DEVICE.rules"; }; }
curl() {
    echo "curl $*" >> $Q/calls
    case "$*" in
    *api.github.com*) cat $Q/api;;
    *) local o; while [ $# -gt 0 ]; do [ "$1" = -o ] && o=$2; shift; done; cat $Q/served > "$o"; return ${CURL_EXIT:-0};;
    esac
}
todo() { echo "TODO $1"; }; need_sudo() { :; }; need_tools() { echo "TOOLS $*"; }
menu() { printf -v "$1" '%s' "$PICK"; shift; printf 'MENU %s\n' "$@"; }
prompt() { printf -v "$1" '%s' "$3"; }
run() { : > $Q/calls; "$@" > $Q/out 2>&1; RC=$?; }
reset() { PROD=$DEVICE PICK=0 ANSWER= OTHER_ID=; rm -rf $Q/setup.build $Q/pushed $Q/port $Q/unlock.layer $Q/ip $Q/fw $Q/setup.env; STATE_ADB=device UIDN=0 RUNS=1 FB_PORT= FB_EXIT= CURL_EXIT= OFFLINE= NOLINK= BOOT_A= READS=$NOISE; rm -rf $Q/reads $FIREBREAK_BACKUPS; }
said() { grep -q -- "$1" $Q/out; }; called() { grep -q -- "$1" $Q/calls; }

# --- a dry run walks every step, with nothing there and nothing asked of anything
reset; DRY=1; r=0
for s in $(printf '%s\n' "$STEPS" | sed -n 's/|.*//p'); do run step_$s; [ $RC = 0 ] && [ ! -s $Q/calls ] || { r=1; echo "     step_$s: $RC"; cat $Q/calls; }; done
ok_ $r "dry run: every step passes, nothing is run"
[ ! -e $Q/fw ]; ok_ $? "dry run: no folder made"
DRY=
live() { shift; ( "$@" ); }            # from here on: no terminal to hand over

# --- the layer
sum() { sha256sum < "$1" | cut -c1-64; }
api() { echo "[{\"assets\": [{\"name\": \"x\", \"browser_download_url\": \"no\"}, {\"name\": \"$LAYER_NAME\", \"browser_download_url\": \"https://example.invalid/l.zip\", \"digest\": \"sha256:$1\"}]}]" > $Q/api; }
echo layer1 > $Q/served; api $(sum $Q/served)
reset; run step_layer; [ $RC = 0 ] && cmp -s $LAYER $Q/served; ok_ $? "layer: downloaded and checked"
run step_layer; [ $RC = 0 ] && ! called "l.zip"; ok_ $? "layer: the newest one is not downloaded again"
cp $Q/served $Q/old; echo layer2 > $Q/served; api $(sum $Q/served)
run step_layer; [ $RC = 0 ] && cmp -s $LAYER $Q/served; ok_ $? "layer: an older one is replaced"
echo '{"message": "rate limit"}' > $Q/api; run step_layer
[ $RC = 0 ] && said "downloaded before"; ok_ $? "layer: GitHub without an answer, the checked one kept"
reset; run step_layer; [ $RC = 1 ] && [ ! -e $LAYER ]; ok_ $? "layer: no answer and none there: fails"
api 0000; run step_layer; [ $RC = 1 ] && [ -z "$(ls $FW)" ]; ok_ $? "layer: other bytes than GitHub lists: refused, nothing left"
api $(sum $Q/served); CURL_EXIT=18 run step_layer; CURL_EXIT=
[ $RC = 1 ] && [ -z "$(ls $FW)" ]; ok_ $? "layer: a download that broke off leaves nothing"

# --- gamer-firebreak and USB access
reset
# a program, not an exported function: the step's `sh -c` is dash on Debian and Ubuntu, which takes no functions, and the
# real sudo ran in its place (CI)
mkdir -p $Q/bin; printf '#!/bin/sh\necho "sudo $*" >> "$Q/calls"\n' > $Q/bin/sudo; chmod +x $Q/bin/sudo; export Q PATH="$Q/bin:$PATH"
[ "$(command -v sudo)" = "$Q/bin/sudo" ] || { echo "FAIL the sudo stand-in does not run"; exit 1; }
id() { echo "me wheel"; }
run step_firebreak
[ $RC = 0 ] && called "git clone $FIREBREAK_URL" && called "sudo groupadd -r -f plugdev" && ! called usermod
ok_ $? "at the PC: cloned, rules installed with their group made first, no group membership asked"
cp $FIREBREAK/contrib/73-$DEVICE.rules $UDEV_RULES; mkdir -p $FIREBREAK/.git
run step_firebreak; [ $RC = 0 ] && called "git pull" && ! called sudo; ok_ $? "again: updated, no sudo"
SSH_CONNECTION=x; run step_firebreak; [ $RC = 1 ] && called "usermod -aG plugdev" && called "adb kill-server" && said "next login"; ok_ $? "over ssh, not in plugdev: added, adb's server ended, and stops for the new login"
id() { echo "me plugdev"; }; run step_firebreak; [ $RC = 0 ] && ! called usermod; ok_ $? "over ssh, in plugdev: goes on"
SSH_CONNECTION=; unset -f id

# --- the unlock: root is not the port
reset; DRY=1; run step_unlock; DRY=; r=0
for l in "${UNLOCK_NOTES[@]}"; do grep -qF -- "$l" $Q/out || r=1; done; ok_ $r "unlock: what the model has to say before it is said"
reset; mkdir -p $FW; echo l > $LAYER; touch $Q/port
run step_unlock; [ $RC = 0 ] && ! called "uv run"; ok_ $? "unlock: the port is on the Dot: passed over"
reset; mkdir -p $FW; echo l > $LAYER; FB_PORT=1; run step_unlock
[ $RC = 0 ] && called "uv run firebreak unlock --device $DEVICE --overlay .*$LAYER_NAME serial=none"; ok_ $? "unlock: rooted without the port: gamer-firebreak runs, with the layer and no serial of ours"
reset; mkdir -p $FW; echo l > $LAYER; run step_unlock; [ $RC = 1 ] && said "does not answer with this port"; ok_ $? "unlock: no port afterwards: fails"
reset; mkdir -p $FW; echo l > $LAYER; FB_EXIT=3; run step_unlock; [ $RC != 0 ] && ! said "firebreak stock"; ok_ $? "unlock: gamer-firebreak failed: fails, and blames no other build unasked"
reset; FB_PORT=1; run step_unlock; [ $RC = 0 ] && cmp -s $LAYER $Q/served && called "uv run"; ok_ $? "unlock: no layer (the step passed over, or the file gone): fetched first"
reset; FB_PORT=1; mkdir -p $FW; cp $Q/old $LAYER; run step_unlock; [ $RC = 0 ] && cmp -s $LAYER $Q/served; ok_ $? "unlock: a layer from weeks ago: the newest one goes on"
reset; mkdir -p $FW; cp $Q/old $LAYER; sum $Q/old > $Q/unlock.layer; FB_EXIT=3; run step_unlock; r=$RC; FB_EXIT=; FB_PORT=1; run step_unlock
[ $r != 0 ] && [ $RC = 0 ] && cmp -s $LAYER $Q/old && said "began with" && ! called curl && [ ! -e $Q/unlock.layer ]
ok_ $? "unlock: stopped and run again: the same layer though there is a newer one, forgotten once it is through"
reset; FB_EXIT=3; run step_unlock; [ "$(cat $Q/unlock.layer)" = "$(sum $Q/served)" ]; ok_ $? "unlock: stopped: the layer it began with is written down"
run step_layer; [ $RC = 0 ] && [ ! -e $Q/unlock.layer ]; ok_ $? "layer: the step anew (--restart) forgets the stopped run's"
reset; mkdir -p $FW; cp $Q/old $LAYER; echo 0000 > $Q/unlock.layer; FB_PORT=1; run step_unlock; cmp -s $LAYER $Q/served; ok_ $? "unlock: the file is not the stopped run's: the newest one"
reset; mkdir -p $FW; cp $Q/old $LAYER; echo > $Q/unlock.layer; FB_PORT=1; run step_unlock; cmp -s $LAYER $Q/served; ok_ $? "unlock: nothing but a line end written down: the newest one"
reset; touch $Q/port; echo 0000 > $Q/unlock.layer; run step_unlock; [ $RC = 0 ] && [ ! -e $Q/unlock.layer ]; ok_ $? "unlock: through, seen only at the retry: the stopped run's layer forgotten"
reset; cp $Q/api $Q/api.ok; echo '{}' > $Q/api; run step_unlock; [ $RC = 1 ] && ! called "uv run"; ok_ $? "unlock: no layer to be had: not started"; mv $Q/api.ok $Q/api
# a run that stopped, with TWRP up: the link first, then slot A, and only what was found is said
twrp() { reset; STATE_ADB=recovery; BREAKS=; ask() { return 1; }; }
twrp; FB_EXIT=3; run step_unlock; [ $RC = 1 ] && called "uv run" && [ $(wc -l < $Q/reads) = $((2 * LINK_ROUNDS)) ] && called "rm -f /tmp/hassmic-link"; ok_ $? "unlock: TWRP up: the link is tried before and after, its file removed"
twrp; BREAKS=3; run step_unlock; [ $RC = 1 ] && ! called "uv run" && said "D+ and D- twisted"; ok_ $? "unlock: TWRP up over a link that breaks: not started, says what to do"
twrp; BREAKS=3; ask() { return 0; }; FB_EXIT=3; run step_unlock; called "uv run" && ! said "firebreak stock"; ok_ $? "unlock: gone on over it all the same: the link is blamed, no other build"
twrp; NOLINK=1; run step_unlock; [ $RC = 1 ] && ! called "uv run" && [ ! -e $Q/reads ] && called "rm -f /tmp/hassmic-link"; ok_ $? "unlock: no noise to be had from the Echo: not taken for a good link, nothing left there"
twrp; STATE_ADB=device OFFLINE="dot                    offline usb:3-6.1 transport_id:1" FB_EXIT=3; run step_unlock; [ $RC = 1 ] && said "adb lost it" && ! said "firebreak stock"; ok_ $? "unlock: offline afterwards: the wires"
twrp; OFFLINE="192.168.1.9:5555       offline transport_id:2" FB_EXIT=3; run step_unlock; [ $RC = 1 ] && ! said "adb lost it" && [ $(wc -l < $Q/reads) = $((2 * LINK_ROUNDS)) ]; ok_ $? "unlock: another Echo offline over Wi-Fi: not taken for this one's wires, the link is tested"
twrp; PROD=oriole FB_EXIT=3; run step_unlock; [ ! -e $Q/reads ]; ok_ $? "unlock: a phone in recovery is not tested"
if [ -n "$STOCK_BOOT" ]; then
    twrp; FB_EXIT=3 BOOT_A=$NOISE; run step_unlock; [ $RC = 1 ] && said "firebreak stock --device $DEVICE"; ok_ $? "unlock: another build in slot A: said, with the command"
    twrp; FB_EXIT=3 BOOT_A=$(echo $STOCK_BOOT | cut -d' ' -f3); run step_unlock; [ $RC = 1 ] && ! said "firebreak stock"; ok_ $? "unlock: the right build in slot A: not blamed"
    twrp; FB_EXIT=3 BOOT_A=$(tail -1 <<< "$STOCK_BOOT" | cut -d' ' -f3); run step_unlock; [ $RC = 1 ] && ! said "firebreak stock"; ok_ $? "unlock: the last build of the list in slot A: not blamed either"
    twrp; FB_EXIT=3 BOOT_A=; run step_unlock; [ $RC = 1 ] && ! said "firebreak stock"; ok_ $? "unlock: slot A not read: not blamed"
    twrp; FB_EXIT=3 BOOT_A=$(sha256sum < /dev/null | cut -c1-64); run step_unlock; [ $RC = 1 ] && called "boot_a" && ! said "firebreak stock"; ok_ $? "unlock: slot A's read brought nothing: not blamed"
fi
twrp; mkdir -p $FIREBREAK_BACKUPS/$DEVICE-a $FIREBREAK_BACKUPS/$DEVICE-b $FIREBREAK_BACKUPS/other-c; touch $FIREBREAK_BACKUPS/$DEVICE-b/backup.json
for x in $DEVICE-a $DEVICE-b other-c; do echo $x > $FIREBREAK_BACKUPS/$x/system_a.bin; done; FB_EXIT=3; run step_unlock; cp $Q/out $Q/out1; run step_unlock
grep -q "moved to" $Q/out1 && ! said "moved to" && [ ! -e $FIREBREAK_BACKUPS/$DEVICE-a ] && [ "$(cat $FIREBREAK_BACKUPS/$DEVICE-a.incomplete-*/system_a.bin)" = $DEVICE-a ] && [ -e $FIREBREAK_BACKUPS/$DEVICE-b/system_a.bin ] && [ -e $FIREBREAK_BACKUPS/other-c/system_a.bin ]
ok_ $? "unlock: a backup that broke off is moved aside once, whole; finished ones and other models' stay"
# USB autosuspend: asked where it is on, before gamer-firebreak runs; a no goes on
awake() { twrp; USB_ASKED= STATE_ADB=; FB_EXIT=3; USB_SLEEP=$Q/sleep; echo $1 > $USB_SLEEP; }
awake 2; ask() { return 0; }; run step_unlock; [ "$(grep -n "sudo sh -c echo -1 > $USB_SLEEP" $Q/calls | cut -d: -f1)" -lt "$(grep -n "uv run" $Q/calls | cut -d: -f1)" ]; ok_ $? "unlock: USB autosuspend turned off first"
awake 2; run step_unlock; ! called "sudo sh" && called "uv run"; ok_ $? "unlock: autosuspend left on when not wanted, and gone on"
awake 2; ask() { echo ASKED; return 1; }; run step_check; cp $Q/out $Q/out1; run step_unlock; grep -q ASKED $Q/out1 && ! said ASKED && called "uv run"; ok_ $? "unlock: autosuspend asked about in the step before: not again"
awake 2; ask() { echo ASKED; }; need_sudo() { return 1; }; run step_check; run step_unlock; need_sudo() { :; }; said ASKED && said "stays on" && called "uv run"; ok_ $? "unlock: autosuspend wanted, but no sudo: asked again, and gone on"
awake -1; ask() { echo ASKED; }; run step_unlock; ! said ASKED; ok_ $? "unlock: autosuspend off already: not asked"
USB_SLEEP=$Q/none
unset -f ask; BREAKS=
for w in 1000/device /device; do reset; UIDN=${w%/*}; touch $Q/port; port_there; [ $? != 0 ]; ok_ $? "port_there: no without root (id '$UIDN')"; done
reset; touch $Q/port; STATE_ADB=recovery; ! port_there; ok_ $? "port_there: no in TWRP"

reset; touch $Q/port; PROD=donut; ! port_there; ok_ $? "port_there: no for another Echo with hassmic on it"

# --- the wiring is shown unless the Dot itself is there
reset; run step_usb; [ $RC = 0 ] && ! said TODO; ok_ $? "usb: the Dot is there: nothing to wire"
reset; PROD=oriole; run step_usb; [ $RC = 0 ] && said "TODO Open the $SHORT"; ok_ $? "usb: a phone on adb: the wiring is shown"
reset; STATE_ADB=; run step_usb; said "TODO Open the $SHORT"; ok_ $? "usb: nothing on adb (a stock Dot): the wiring is shown"

# a pad with 12 V beside the three: the power out, then the pad taped over, then the first wire; and the pads by name,
# as the model's README has them: a wrong side here puts 12 V on the PC
reset; STATE_ADB=
todo() { printf '%s\n' "$@"; }; run step_usb; todo() { echo "TODO $1"; }
line() { grep -n -m1 -- "$1" $Q/out | cut -d: -f1; }
u=$(line "Unplug the $SHORT's power cable first") t=$(line "[Tt]ape over the") g=$(line "^black  GND")
[ $DEVICE != laser ] || t=$((u + 1))      # no such pad among the Echo 4's
[ -n "$u" ] && [ -n "$t" ] && [ -n "$g" ] && [ $u -lt $t ] && [ $t -lt $g ]; ok_ $? "usb: power out, then the 12 V pad taped over, then the wires"
case $DEVICE in
brownie) pads=("tape over the LEFT column: TM91" "^black  GND .* TM92," "^white  D- .* TM49," "^green  D+ .* TM48,");;
laser) pads=("^green  D+ .* TM1," "^black  GND .* TM6," "^white  D- .* TM2,");;
*) pads=("ape over the pad RIGHT of the centre" "^black  GND .* centre pad" "^white  D- .* straight below GND" "^green  D+ .* corner pad left of D-");;
esac
r=0; for l in "${pads[@]}" "red    VCC .* nothing"; do said "$l" || { r=1; echo "     not said: $l"; }; done; ok_ $r "usb: each wire's pad, and the 12 V one"
# what the Dot with clock must say and try, whatever else changes
if [ $DEVICE = cheesecake ]; then
    [[ "${UNLOCK_NOTES[*]}" == *"one-way upgrade"* ]]; ok_ $? "unlock: the launch firmware's one-way upgrade is named"
    m=$(line "before anything else: the centre pad"); [ -n "$m" ] && [ $m -lt $t ]; ok_ $? "usb: the pads are measured before the tape"
    [[ $STEPS == *$'\n'"check|"* ]]; ok_ $? "steps: the wires are tried before the unlock"
fi

# --- the wires tried (where the model's steps have it): nothing written, not asked of a Dot that answers already
if [[ $STEPS == *$'\n'"check|"* ]]; then
    reset; STATE_ADB=; run step_check
    [ $RC = 0 ] && called "uv run firebreak unlock --device $DEVICE --check serial=none" && ! called overlay; ok_ $? "check: gamer-firebreak's --check, no layer, no serial of ours"
    reset; run step_check; [ $RC = 0 ] && ! called "uv run"; ok_ $? "check: the Dot is on adb: passed over"
    reset; PROD=oriole; run step_check; called "uv run"; ok_ $? "check: a phone on adb is not the Dot"
    reset; STATE_ADB=; FB_EXIT=1; run step_check; [ $RC = 1 ] && said "solder joints" && said "unplug the $SHORT's power cable AND" && { [ -z "$CHECK_HINT" ] || said "refuses the loader"; }; ok_ $? "check: no answer: fails, says what to look at, and the power out before that"
fi
for s in $(printf '%s\n' "$STEPS" | sed -n 's/|.*//p'); do declare -F step_$s > /dev/null || { echo "FAIL step $s has no function"; fail=1; }; done
# what is said is about this model: "Dot" only where it is one
if [ "$SHORT" != Dot ]; then
    ! printf '%s\n' "${NOTES[@]}" "$STEPS" | grep -w Dot && ! declare -f $(declare -F | awk '$3 ~ /^(step_|wifi_|layer_)/ { print $3 }') | grep -v SHORT | grep -w Dot
    ok_ $? "the steps do not call the $ECHO a Dot"
fi
printf '%s\n' "${NOTES[@]}" | grep -q "adbkey"; ok_ $? "last screen: the adb key the Dot is locked to is named"

# --- the install: Wi-Fi first, then what needs an address
fixed_ask() { echo "FIXED_ASK ip=$(echo_ip)"; }; fixed_set() { :; }
reset; run step_install; [ $RC = 1 ] && said "no $ECHO with this port"; ok_ $? "install: no port: says so at once"
reset; touch $Q/port; PICK=1; run step_install; [ $RC = 1 ] && said "from your phone" && ! said FIXED_ASK && [ ! -e $Q/setup.env ]
ok_ $? "install: no Wi-Fi in time: fails before an address is asked for"
reset; touch $Q/port; PICK=1; tell() { echo "TELL $1"; touch $Q/ip; }; run step_install
[ $RC = 0 ] && said "from your phone" && said "FIXED_ASK ip=192.168.1.40"; ok_ $? "install: the fixed address is asked for once the Dot has a network"
grep -q "SAT_IP=192.168.1.40" $Q/setup.env && grep -q "Echo.*Dot.*5.*aabbcc" $Q/setup.env; ok_ $? "install: name and address kept for the last screen"
reset; touch $Q/port $Q/ip; run step_install; [ $RC = 0 ] && ! said "from your phone"; ok_ $? "install: on the Wi-Fi already: nothing asked of the phone"
reset; touch $Q/port $Q/ip; RUNS=; run step_install; [ $RC = 1 ] && said "end of its log"; ok_ $? "install: no satellite: fails with its log"

# --- the Wi-Fi typed here: the settings page's request to root.  secrets/ is the person's: the test has its own folder
top=$PWD; mkdir -p $Q/repo/secrets; cd $Q/repo; tell() { echo "TELL $1"; }
wifi_conf() { WIFI_NEW=$NEW; printf '%s\n%s\n' "$SSID" "$PASS" > secrets/wifi.conf; }
wifi() { reset; touch $Q/port; SSID="It's IEEE" PASS="hunter22-x" NEW=1; }
wifi; ANSWER="ok 00 192.168.1.40 1"; : > $LOG; run step_install
[ $RC = 0 ] && said "FIXED_ASK ip=192.168.1.40" && ! said "TELL Put the Dot"; ok_ $? "Wi-Fi here: joined, then the fixed address"
hex=$(printf %s "$SSID" | od -An -tx1 | tr -d ' \n')
psk=$(python3 -c 'import hashlib; print(hashlib.pbkdf2_hmac("sha1", b"hunter22-x", b"It\x27s IEEE", 4096, 32).hex())')
grep -qxE "join [1-9][0-9]* $hex $psk" $Q/pushed && ! grep -q $'\r' $Q/pushed && [ "$(cat $Q/mode)" = "-rw-------" ]; ok_ $? "Wi-Fi here: the request as wifi.sh takes it, readable by nobody else"
called "chown puffin .*wifi-request.new && chmod 600 .* && mv .*wifi-request.new .*wifi-request" && ! grep -q "$psk\|hunter22" $Q/calls $LOG $Q/out && [ -z "$(ls -A $Q | grep wifi-request)" ]
ok_ $? "Wi-Fi here: whole when root sees it; no password or PSK in the log, a command or left on the PC"
wifi; ANSWER="failed 00 wrongkey"; run step_install; [ $RC = 1 ] && said "password was not accepted" && [ ! -e secrets/wifi.conf ] && ! said FIXED_ASK; ok_ $? "Wi-Fi here: a wrong password: said, what was typed forgotten"
wifi; NEW=; ANSWER="failed 00 notfound"; run step_install; [ $RC = 1 ] && [ -e secrets/wifi.conf ] && said "came from secrets/wifi.conf"; ok_ $? "Wi-Fi here: a wifi.conf of one's own stays, and is named"
wifi; PASS=short; run step_install; [ $RC = 1 ] && said "8 to 63" && [ ! -e $Q/pushed ]; ok_ $? "Wi-Fi here: a password too short: nothing sent"
wifi; run step_install; [ $RC = 1 ] && said "gave up" && [ ! -e secrets/wifi.conf ]; ok_ $? "Wi-Fi here: no answer: gives up, what was typed forgotten"
wifi; OTHER_ID=4294967295 ANSWER="ok 00 192.168.1.40 1"; run step_install; [ $RC = 1 ] && said "gave up"; ok_ $? "Wi-Fi here: another request's answer is not taken for this one's"
wifi; PASS=; ANSWER="ok 00 192.168.1.40 1"; ask() { return 1; }; run step_install; [ $RC = 1 ] && [ ! -e $Q/pushed ]; ok_ $? "Wi-Fi here: no password and not an open network: nothing sent"
wifi; PASS=; ANSWER="ok 00 192.168.1.40 1"; ask() { return 0; }; run step_install; [ $RC = 0 ] && grep -qxE "join [0-9]+ $hex -" $Q/pushed; ok_ $? "Wi-Fi here: an open network"


# --- a layer of one's own
reset; PICK=1; run step_tools; [ "$(cat $Q/setup.build)" = source ] && [ "$BUILD_MODE" = source ] && [ "${LAYER##*/}" = hassmic-$DEVICE-mine.zip ] && said "TOOLS .* make cc unzip bc xz${BUILD_TOOLS:+ $BUILD_TOOLS}"; ok_ $? "own build: asked, kept for the next run"
if [ -n "$BUILD_ZIG" ]; then
    _have() { [ "$1" != zig ]; }; run step_tools; [ $RC = 1 ] && said "missing: zig $BUILD_ZIG"; ok_ $? "own build: no zig: says so before anything is built"
    _have() { :; }
    run step_tools; ! said "missing: zig"; ok_ $? "own build: zig there: goes on"
fi
run step_tools; ! said MENU && [ "$BUILD_MODE" = source ]; ok_ $? "own build: not asked again"
( cd "$top"; WINDOWS=1; . $DDIR/setup.sh; [ "$BUILD_MODE" = prebuilt ] ); ok_ $? "own build: never on Windows, whatever was kept"
mkdir -p $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin scripts; printf '#!/bin/sh\n' > $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang; chmod +x $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang
kernel_tools() { :; }
cat > scripts/port-bundle.sh << 'E'
#!/bin/sh
echo "build $DEVICE stubs=$STUBS prebuilt=$PREBUILT" >> $Q/calls; echo bundle > $Q/hassmic.bundle; exit ${MAKE_EXIT:-0}
E
chmod +x scripts/port-bundle.sh
echo 'import os, sys; open(sys.argv[3], "w").write("mine"); print(os.environ["KEY_WORDS"])' > scripts/overlay.py
export KEY_WORDS="the owner's, secrets/update.pub: it signed this bundle"
python3 "$top/scripts/otatool.py" keygen secrets/update.key $Q/right.pub; echo old > $Q/unlock.layer; run step_layer
[ ! -e $Q/unlock.layer ]; ok_ $? "own build: a new layer ends the stopped unlock's claim to the old one"
[ $RC = 0 ] && called "build $DEVICE stubs=1 prebuilt=0" && [ "$(cat $LAYER)" = mine ] && ! called curl; ok_ $? "own build: built here without the firmware, packed, nothing fetched"
cmp -s secrets/update.pub $Q/right.pub; ok_ $? "own build: the public half of a key kept without it"
rm -f $LAYER; KEY_WORDS="the release key's public half"; run step_layer; [ $RC = 1 ] && [ -z "$(ls $FW)" ]; ok_ $? "own build: a layer that would refuse one's own updates is not kept"
export MAKE_EXIT=2; run step_layer; [ $RC = 1 ] && [ ! -e $LAYER ]; ok_ $? "own build: a build that failed fails the step"; unset MAKE_EXIT
OUT=$Q/none; run done_screen "${NOTES[@]}"; said "secrets/update.key" && said "DEVICE=$DEVICE STUBS=1 scripts/ota-push.sh"; ok_ $? "own build: the last screen names the key and how to update"
OUT=$Q; reset; touch $Q/port; run step_tools; [ "$BUILD_MODE" = prebuilt ] && [ -z "$UPDATE_KEY_HERE" ]; ok_ $? "--restart: the last Dot's choice is gone, with the port there too"
layer_from source; reset; run step_tools; [ "$BUILD_MODE" = prebuilt ] && [ -z "$UPDATE_KEY_HERE" ] && [ "${LAYER##*/}" = hassmic-$DEVICE-overlay.zip ]; ok_ $? "--restart: asked anew, the release's by default"
cd "$top"

OUT=$Q/none; run done_screen; ! said "secrets/update.key" && ( unset UPDATE_KEY_HERE; done_screen ) | grep -q "secrets/update.key"
ok_ $? "last screen: no update key to back up here, the other models' as before"
[ "$BUILD_MODE" = prebuilt ] && [ -z "$ROOTED_SKIP" ]; ok_ $? "no build counted on, no shortcut for a rooted Dot"
# the address on the last screen: said to be out of this PC's reach where it is
OUT=$Q; reset; echo SAT_IP=192.168.1.40 > $Q/setup.env
run done_screen; called "curl .*http://192.168.1.40:28931/" && ! said "gets no answer"; ok_ $? "last screen: the Echo answers this PC: nothing said"
CURL_EXIT=28; run done_screen; said "gets no answer from 192.168.1.40" && said "Add it in Home Assistant"; ok_ $? "last screen: no answer: said, and the rest all the same"
DRY=1; run done_screen; ! called curl; ok_ $? "last screen: a dry run asks nothing"; DRY= CURL_EXIT=
exit $fail
