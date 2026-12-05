#!/bin/sh
set -eu
base=/data/mdz25-assist
export LD_LIBRARY_PATH="$base/lib"
export HASSMIC_STATE="$base/state"
export HASSMIC_MODELS="$base/models"
export HASSMIC_LOG=/tmp/mdz25-assist
export HASSMIC_CAPTURE_FIFO=/tmp/mdz25-mic.pcm
export HASSMIC_ACTION_KEY=28
export HASSMIC_LED_ENABLE=1
export HASSMIC_WIFI=/tmp/mdz25-assist-wifi
mkdir -p "$HASSMIC_STATE" "$HASSMIC_MODELS"
chmod 700 "$HASSMIC_STATE"
# Keep the tested LAN-only policy before starting any new process.
if route -n | grep -q '^0.0.0.0'; then
    echo 'Refusing to start with an external default route' >&2
    exit 1
fi
[ "$(cat /proc/sys/net/ipv6/conf/all/disable_ipv6)" = 1 ] || exit 1
route -n | grep -q '^224.0.0.251' || route add -host 224.0.0.251 dev wlan0
if pidof hassmic >/dev/null; then echo 'hassmic already running'; exit 0; fi
/etc/init.d/pns stop
/etc/init.d/touchpad stop
/etc/init.d/led stop
if ! pidof sai-bridge >/dev/null; then
    "$base/sai-bridge" "$HASSMIC_CAPTURE_FIFO" >>/tmp/mdz25-sai.log 2>&1 &
fi
sleep 2
pidof sai-bridge >/dev/null || { echo 'SoundAI bridge failed' >&2; exit 1; }
if ! pidof mdz25-mdns >/dev/null; then
    "$base/mdz25-mdns" >>/tmp/mdz25-mdns.log 2>&1 &
fi
# Leave update installation disabled; upstream Echo packages cannot update MDZ25.
[ ! -f "$HASSMIC_STATE/clock" ] || rm -f "$HASSMIC_STATE/clock"
"$base/hassmic" -P esphome -n Xiaomi-MDZ25 -L -B -z 28928 -o 0 >>/tmp/mdz25-assist.log 2>&1 &
pid=$!
sh "$base/clock-watch.sh" "$pid" >>/tmp/mdz25-start.log 2>&1 &
echo "Started MDZ25 Assist, pid $pid"
