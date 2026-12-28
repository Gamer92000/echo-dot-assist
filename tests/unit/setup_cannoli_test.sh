#!/bin/bash
# The Echo Dot 5's guided setup (devices/cannoli/setup.sh), its real steps with stand-ins for adb, gamer-firebreak,
# GitHub, sudo and the prompts: nothing here needs an Echo or the network, and nothing is installed.  What went wrong
# in its first version (PR #431): a dry run that failed, any rooted Dot taken for one with the port, a fixed address
# asked for before the Dot had a network, a layer that broke off kept as the layer.
cd "$(dirname "$0")/../.."; Q=$(mktemp -d); trap 'rm -rf "$Q"' EXIT; fail=0
ok_() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
. scripts/lib/setup.sh > /dev/null 2>&1
fail() { printf '  ✗ %s\n' "$*"; }     # the library's; the count above is a variable
DEVICE=cannoli DDIR=devices/cannoli; . $DDIR/device.conf
FW=$Q/fw OUT=$Q LOG=$Q/log TTY= DRY= WINDOWS= USB_ONLY=1 UPDATE_REPO=some/repo PRESET= SSH_CONNECTION=
. $DDIR/setup.sh
FIREBREAK=$Q/firebreak UDEV_RULES=$Q/rules WIFI_WAIT=2 HOME=$Q
sleep() { SECONDS=$((SECONDS + 1)); }; _tick() { :; }

# --- the stand-ins: the Dot is what these say
UIDN=0 PORT= IP= STATE_ADB=device RUNS=1
usb_serial() { [ -n "$STATE_ADB" ] && export ANDROID_SERIAL=dot; }
adb() {
    echo "adb $*" >> $Q/calls
    case "$*" in
    get-state) echo "$STATE_ADB";;
    "shell id -u") echo "$UIDN";;
    *ro.product.device*) echo "$PROD";;
    *"/system/hassmic/VERSION"*) [ -f $Q/port ] && echo 2026.12.25.000000;;
    *cmdline*) [ -n "$RUNS" ] && printf '/system/hassmic/hassmic\0-P\0esphome\0';;
    *ifconfig*) [ -f $Q/ip ] && echo "          inet addr:192.168.1.40  Bcast:192.168.1.255  Mask:255.255.255.0";;
    *"grep -o 'name: "*) echo "name: Echo Dot 5 aabbcc (node echo-dot-5-aabbcc)";;
    esac
}
uv() { echo "uv $* serial=${ANDROID_SERIAL-none}" >> $Q/calls; [ "$1" = run ] && [ -n "$FB_PORT" ] && touch $Q/port; return ${FB_EXIT:-0}; }
git() { echo "git $*" >> $Q/calls; [ "$1" != clone ] || { mkdir -p "$3/contrib"; echo rule > "$3/contrib/73-cannoli.rules"; }; }
curl() {
    echo "curl $*" >> $Q/calls
    case "$*" in
    *api.github.com*) cat $Q/api;;
    *) local o; while [ $# -gt 0 ]; do [ "$1" = -o ] && o=$2; shift; done; cat $Q/served > "$o"; return ${CURL_EXIT:-0};;
    esac
}
todo() { echo "TODO $1"; }; need_sudo() { :; }; need_tools() { :; }
prompt() { printf -v "$1" '%s' "$3"; }
run() { : > $Q/calls; "$@" > $Q/out 2>&1; RC=$?; }
reset() { PROD=cannoli; rm -rf $Q/port $Q/unlock.layer $Q/ip $Q/fw $Q/setup.env; STATE_ADB=device UIDN=0 RUNS=1 FB_PORT= FB_EXIT= CURL_EXIT=; }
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
sudo() { echo "sudo $*" >> $Q/calls; }; export -f sudo; export Q
id() { echo "me wheel"; }
run step_firebreak
[ $RC = 0 ] && called "git clone $FIREBREAK_URL" && called "sudo groupadd -r -f plugdev" && ! called usermod
ok_ $? "at the PC: cloned, rules installed with their group made first, no group membership asked"
cp $FIREBREAK/contrib/73-cannoli.rules $UDEV_RULES; mkdir -p $FIREBREAK/.git
run step_firebreak; [ $RC = 0 ] && called "git pull" && ! called sudo; ok_ $? "again: updated, no sudo"
SSH_CONNECTION=x; run step_firebreak; [ $RC = 1 ] && called "usermod -aG plugdev" && called "adb kill-server" && said "next login"; ok_ $? "over ssh, not in plugdev: added, adb's server ended, and stops for the new login"
id() { echo "me plugdev"; }; run step_firebreak; [ $RC = 0 ] && ! called usermod; ok_ $? "over ssh, in plugdev: goes on"
SSH_CONNECTION=; unset -f id

# --- the unlock: root is not the port
reset; mkdir -p $FW; echo l > $LAYER; touch $Q/port
run step_unlock; [ $RC = 0 ] && ! called "uv run"; ok_ $? "unlock: the port is on the Dot: passed over"
reset; mkdir -p $FW; echo l > $LAYER; FB_PORT=1; run step_unlock
[ $RC = 0 ] && called "uv run firebreak unlock --device cannoli --overlay .*$LAYER_NAME serial=none"; ok_ $? "unlock: rooted without the port: gamer-firebreak runs, with the layer and no serial of ours"
reset; mkdir -p $FW; echo l > $LAYER; run step_unlock; [ $RC = 1 ] && said "does not answer with this port"; ok_ $? "unlock: no port afterwards: fails"
reset; mkdir -p $FW; echo l > $LAYER; FB_EXIT=3; run step_unlock; [ $RC != 0 ]; ok_ $? "unlock: gamer-firebreak failed: fails"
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
for w in 1000/device /device; do reset; UIDN=${w%/*}; touch $Q/port; port_there; [ $? != 0 ]; ok_ $? "port_there: no without root (id '$UIDN')"; done
reset; touch $Q/port; STATE_ADB=recovery; ! port_there; ok_ $? "port_there: no in TWRP"

reset; touch $Q/port; PROD=donut; ! port_there; ok_ $? "port_there: no for another Echo with hassmic on it"

# --- the wiring is shown unless the Dot itself is there
reset; run step_usb; [ $RC = 0 ] && ! said TODO; ok_ $? "usb: the Dot is there: nothing to wire"
reset; PROD=oriole; run step_usb; [ $RC = 0 ] && said "TODO Open the Dot"; ok_ $? "usb: a phone on adb: the wiring is shown"
reset; STATE_ADB=; run step_usb; said "TODO Open the Dot"; ok_ $? "usb: nothing on adb (a stock Dot): the wiring is shown"

# --- the install: Wi-Fi first, then what needs an address
fixed_ask() { echo "FIXED_ASK ip=$(echo_ip)"; }; fixed_set() { :; }
reset; run step_install; [ $RC = 1 ] && said "no Echo Dot 5 with this port"; ok_ $? "install: no port: says so at once"
reset; touch $Q/port; run step_install; [ $RC = 1 ] && said "from your phone" && ! said FIXED_ASK && [ ! -e $Q/setup.env ]
ok_ $? "install: no Wi-Fi in time: fails before an address is asked for"
reset; touch $Q/port; tell() { echo "TELL $1"; touch $Q/ip; }; run step_install
[ $RC = 0 ] && said "from your phone" && said "FIXED_ASK ip=192.168.1.40"; ok_ $? "install: the fixed address is asked for once the Dot has a network"
grep -q "SAT_IP=192.168.1.40" $Q/setup.env && grep -q "Echo.*Dot.*5.*aabbcc" $Q/setup.env; ok_ $? "install: name and address kept for the last screen"
reset; touch $Q/port $Q/ip; run step_install; [ $RC = 0 ] && ! said "from your phone"; ok_ $? "install: on the Wi-Fi already: nothing asked of the phone"
reset; touch $Q/port $Q/ip; RUNS=; run step_install; [ $RC = 1 ] && said "end of its log"; ok_ $? "install: no satellite: fails with its log"
OUT=$Q/none; run done_screen; ! said "secrets/update.key" && ( unset UPDATE_KEY_HERE; done_screen ) | grep -q "secrets/update.key"
ok_ $? "last screen: no update key to back up here, the other models' as before"
[ "$BUILD_MODE" = prebuilt ] && [ -z "$ROOTED_SKIP" ]; ok_ $? "no build counted on, no shortcut for a rooted Dot"
exit $fail
