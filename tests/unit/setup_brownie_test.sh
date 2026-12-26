#!/bin/bash
# The guided setup of the models gamer-firebreak roots (device.conf LAYER=1), by the Echo Dot 4's: the real steps of
# devices/brownie/setup.sh and install_satellite, with stand-ins for adb and gamer-firebreak.  Nothing here needs an Echo.
cd "$(dirname "$0")/../.."; Q=$(mktemp -d); trap 'rm -rf "$Q"' EXIT; fail=0
ok_() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
DEVICE=brownie; . scripts/lib/device.sh; . scripts/lib/setup.sh > /dev/null 2>&1; . scripts/lib/build.sh; device_load
OUT=$Q LOG=/dev/null DRY= WINDOWS= TTY= USB_ONLY= DONE_IDS=
. $DDIR/setup.sh
sleep() { :; }
adb_is() { [ "$1" = "$AT" ]; }
wait_adb() { adb_is "$1"; }
ashell() { case "$*" in "id -u") echo $ID;; *"/system/hassmic/VERSION ]"*) [ -z "$PORT" ] || echo yes;; cat*VERSION) echo 1;; ifconfig*) echo "$IF";; esac; }
uv_bin() { echo uv; }
live() { shift; echo "$*" >> $Q/live; [ -z "$FB_FAIL" ] || return 1; AT=device ID=$AFTER_ID PORT=$AFTER_PORT; }
run() { : > $Q/live; "$@" > $Q/out 2>&1; RC=$?; }

for s in $(printf '%s\n' "$STEPS" | grep . | cut -d'|' -f1); do declare -F step_$s > /dev/null; ok_ $? "step $s has its function"; done
for s in $ROOTED_SKIP; do printf '%s\n' "$STEPS" | grep -q "^$s|"; ok_ $? "ROOTED_SKIP: $s is a step"; done

AT= ID= PORT= AFTER_ID=0 AFTER_PORT=1; run step_unlock
[ $RC = 0 ] && grep -q "firebreak unlock --device brownie --overlay .*hassmic-brownie-overlay.zip" $Q/live; ok_ $? "unlock: one command, with the layer"
AT=device ID=0 PORT=1; run step_unlock; [ $RC = 0 ] && [ ! -s $Q/live ]; ok_ $? "rooted with the port on it: left alone"
AT=device ID=0 PORT=; run step_unlock; [ $RC = 0 ] && [ -s $Q/live ]; ok_ $? "rooted without the port: gamer-firebreak runs again"
AT= PORT= AFTER_PORT=; run step_unlock; [ $RC != 0 ] && grep -q "did not go on" $Q/out; ok_ $? "rooted, but no port after it: the step fails"
AT= ID= PORT= AFTER_ID=2000 AFTER_PORT=1; run step_unlock; [ $RC != 0 ]; ok_ $? "no root after it: the step fails"
AT= ID= PORT= AFTER_ID=0; FB_FAIL=1 run step_unlock; [ $RC != 0 ]; ok_ $? "gamer-firebreak failed: the step fails"
AT=; run step_check; [ $RC = 0 ] && grep -q -- "--check" $Q/live && ! grep -q overlay $Q/live; ok_ $? "check: asks for no write"
AT=recovery; run step_check; [ $RC = 0 ] && [ ! -s $Q/live ]; ok_ $? "check: an Echo on adb needs none"
AT=device IF="  inet addr:192.168.1.7  Bcast:x"; run step_network; [ $RC = 0 ] && grep -q "192.168.1.7" $Q/out; ok_ $? "on Wi-Fi already: nothing asked"

# install_satellite: no install-system.sh (it refuses this model), and a missing port stops it
task() { echo "$*" >> $Q/tasks; }; waitfor() { :; }; fixed_ask() { :; }; fixed_set() { :; }; prompt() { :; }; adb() { :; }
: > $Q/tasks; AT=device PORT=1; run step_install
[ $RC = 0 ] && ! grep -q install-system $Q/tasks && [ -f $Q/setup.env ]; ok_ $? "install: the port is there, install-system.sh is not run"
PORT=; run step_install; [ $RC != 0 ] && grep -q "not on the Echo" $Q/out; ok_ $? "install: no port, said so"
LAYER= INSTALL=twrp-ab; : > $Q/tasks; run install_satellite; grep -q install-system.sh $Q/tasks; ok_ $? "the other models still run install-system.sh"
exit $fail
