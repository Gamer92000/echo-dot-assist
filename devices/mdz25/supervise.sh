#!/bin/sh
# Restart only the local port and its audio bridge; SSH and Xiaomi's flash
# services are independently managed by S45sshen.
base=/data/mdz25-assist
state=$base/state
while :; do
    if [ -f "$base/wifi-service.sh" ] && ! ps w | grep -q '[s]h /data/mdz25-assist/wifi-service.sh run'; then
        HASSMIC_STATE="$state" HASSMIC_WIFI=/tmp/mdz25-assist-wifi sh "$base/wifi-service.sh" run >>/tmp/mdz25-wifi.log 2>&1 &
    fi
    if [ -f "$state/restart" ] && [ ! -L "$state/restart" ]; then
        rm -f "$state/restart"
        killall hassmic 2>/dev/null || true
        sleep 2
    fi
    if ! pidof sai-bridge >/dev/null; then
        killall hassmic 2>/dev/null || true
    fi
    if ! pidof hassmic >/dev/null; then
        if ifconfig wlan0 2>/dev/null | grep -q 'inet addr:'; then
            sh "$base/start-assist.sh" >>/tmp/mdz25-start.log 2>&1 || true
        fi
    fi
    sleep 5
done
