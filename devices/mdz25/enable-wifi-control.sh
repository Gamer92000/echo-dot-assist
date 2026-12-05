#!/bin/sh
# Run detached: failure restores the previous Wi-Fi file and restarts Wi-Fi.
set -u
umask 077
conf=/data/wifi/wpa_supplicant.conf
base=/data/mdz25-assist
backup=$base/wpa-before-web-wifi.conf
tmp=/data/wifi/.wpa-web-wifi.tmp
[ -s "$conf" ] || exit 1
chmod 700 /data/wifi || exit 1
[ ! -e "$backup" ] || { echo 'backup already exists; refusing to overwrite'; exit 1; }
cp -p "$conf" "$backup" || exit 1
{
    echo 'ctrl_interface=/var/run/wpa_supplicant'
    echo 'update_config=1'
    sed '/^[[:space:]]*ctrl_interface=/d; /^[[:space:]]*update_config=/d' "$backup"
} > "$tmp" || exit 1
chmod 600 "$tmp" && mv "$tmp" "$conf" || exit 1
echo 'Activating Wi-Fi control'
/etc/init.d/wireless restart
i=0
while [ "$i" -lt 75 ]; do
    if wpa_cli -i wlan0 status 2>/dev/null | grep -q '^wpa_state=COMPLETED$' &&
       ifconfig wlan0 2>/dev/null | grep -q 'inet addr:' &&
       ! route -n | grep -q '^0.0.0.0' &&
       [ "$(cat /proc/sys/net/ipv6/conf/all/disable_ipv6)" = 1 ]; then
        echo 'Wi-Fi control active; connection and route policy verified'
        exit 0
    fi
    sleep 1; i=$((i + 1))
done
echo 'Activation failed; restoring previous Wi-Fi configuration'
cp -p "$backup" "$conf"
/etc/init.d/wireless restart
