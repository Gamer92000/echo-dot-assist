#!/system/bin/sh
# Join Wi-Fi without the Alexa app, through the stock wpa_supplicant.  Run lockdown.sh first.
#   wifi-join.sh "<ssid>" "<passphrase>"
# Profile is saved to /data/misc/wifi/wpa_supplicant.conf (update_config=1), so it survives reboots.
#   wifi-join.sh <file>                   line 1 = SSID, line 2 = passphrase (keeps the secret out of shell history;
#                                         scripts/wifi-join.sh on the PC pushes secrets/wifi.conf and deletes it after)
# Nothing is saved until the Echo is on the network; then every network saved before goes, as the settings page's
# switch does (wifi.sh join): run once per try, this added a profile each time and kept them all, and the Echo moved
# between them (issue #213).  A failed join leaves the saved configuration as it was.
CR=$(printf '\r')
if [ -f "$1" ]; then
    { IFS= read -r SSID; IFS= read -r PSK; } < "$1"
    # a file written on Windows: its lines end in CR LF, and the name with a CR is no network's
    SSID=${SSID%$CR}; PSK=${PSK%$CR}
    [ -n "$PSK" ] || { echo "no passphrase: line 2 of the file (line 1 the Wi-Fi name, line 2 its passphrase) is missing or empty"; exit 1; }
else SSID=${1:?usage: wifi-join.sh <ssid> <passphrase> | <file>}; PSK=${2:?passphrase missing}; fi
W="wpa_cli -i wlan0 -p /data/misc/wifi/sockets"
iptables -S OUTPUT | grep -q hassmic_out || { echo "refusing: run lockdown.sh first"; exit 1; }
$W status >/dev/null 2>&1 || { start wpa_supplicant; sleep 3; }
# the networks saved before, and which of them are enabled (select_network disables the rest; a failed join enables
# those again).  disabled=2 is a P2P group of wpa_supplicant's (Wi-Fi Direct), not a network to join: never touched.
IDS=$($W list_networks | sed -n 's/^\([0-9][0-9]*\)[[:space:]].*/\1/p')
ON=; for i in $IDS; do case "$($W get_network $i disabled | tail -1)" in 1|2) ;; *) ON="$ON $i";; esac; done
N=$($W add_network | tail -1)
$W set_network $N ssid $(printf %s "$SSID" | od -An -tx1 | tr -d " \n")      # hex form: apostrophes and spaces are safe
# Probe for the name too, as wifi.sh does: a hidden network leaves its name out of its beacons, and the Echo sat in
# SCANNING (PR #61).  Without it only hidden networks are missed, so a refusal is a warning.
$W set_network $N scan_ssid 1 | grep -q OK || echo "warning: scan_ssid refused, a hidden network will not be found"
# FAIL for a passphrase wpa_supplicant does not take (WPA2: 8 to 63 characters)
$W set_network $N psk "\"$PSK\"" | grep -q OK || { echo "the password is not one WPA2 takes (8 to 63 characters)"; $W remove_network $N >/dev/null; exit 1; }
$W set_network $N key_mgmt WPA-PSK
$W enable_network $N
$W select_network $N
# connected, or why not: the script used to end the same either way, and an Echo with a mistyped name sat in SCANNING
# while setup went on (forum, 2026-10-10)
i=0; while [ $i -lt ${WIFI_JOIN_SECS:-20} ]; do $W status | grep -q "^wpa_state=COMPLETED" && break; sleep 1; i=$((i + 1)); done
$W status | grep -E "^(wpa_state|ssid)"
S=$($W status | grep "^wpa_state=" | cut -d= -f2)
if [ "$S" != COMPLETED ]; then
    # What the network asks for, read as wifi.c reads it: SAE without PSK is WPA3 only, and the key_mgmt above is WPA-PSK
    # (issue #90: reported as a name or password nobody had mistyped).  Whether a model's wpa_supplicant could do SAE is
    # another matter: donut's has the code, get_capability says nothing either way.  A name wpa_cli escapes (a quote, not
    # ASCII) is not found here and gets the words below.
    TAB=$(printf '\t')
    # The SSID is the last field: the Dot 5 prints a country_code column before it (issue #252)
    FLAGS=$($W scan_results | while IFS=$TAB read -r b f l fl rest; do [ "${rest##*$TAB}" = "$SSID" ] && echo "$fl"; done)
    case $S:$FLAGS in
    *PSK*) ;;
    *SAE*) S=WPA3;;
    esac
    case $S in
    WPA3) echo "not connected: \"$SSID\" is WPA3 only, and setup joins WPA2 networks; use a WPA2 or WPA2/WPA3 mixed network";;
    *HANDSHAKE*) echo "not connected ($S): the password is probably wrong";;
    *) echo "not connected ($S): no network named \"$SSID\" in range (names are case-sensitive), or the password is wrong";;
    esac
    # nothing was saved: the new network out again, and what was enabled before enabled again (select_network
    # disabled it), so this is the configuration on disk as well
    $W remove_network $N >/dev/null; for i in $ON; do $W enable_network $i >/dev/null; done
    exit 1
fi
# On it: the networks saved before go (the same name with an older password too), then it is saved
for i in $IDS; do [ "$($W get_network $i disabled | tail -1)" = 2 ] || $W remove_network $i >/dev/null; done
$W save_config | grep -q OK || echo "warning: on \"$SSID\", but wpa_supplicant.conf could not be written: a reboot goes back"
# A fresh lease, as wifi.sh's lease() and dhcp_off() get one (their comment has the measurements; that script is not on
# the Echo before the install, this one is): init's dhcpcd-wlan0 runs with -K, so on another network it keeps the old
# network's lease, and the address the old one left made the fallback here skip DHCP altogether: laser, 2026-12-05
# (PR #311), from 10.0.3.0/24 to 10.0.2.0/24, the old address and gateway stayed on wlan0 until a reboot.  init stops
# a service with SIGKILL, which leaves its address behind: it goes before dhcpcd is started anew.  On the same
# network the new dhcpcd has its lease back within milliseconds.
for sv in dhcpcd-wlan0 dhcpcd-static; do
    [ -n "$(getprop init.svc.$sv 2>/dev/null)" ] || continue
    [ "$(getprop init.svc.$sv 2>/dev/null)" = stopped ] && continue
    stop $sv
    k=0; while [ $k -lt 5 ] && [ "$(getprop init.svc.$sv 2>/dev/null)" != stopped ]; do sleep 1; k=$((k + 1)); done
done
k=0; while [ $k -lt 4 ] && [ -n "$(ifconfig wlan0 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')" ]; do ifconfig wlan0 0.0.0.0; k=$((k + 1)); done
# the lease counts once dhcpcd's hook wrote the result again (a model without the property: the address alone)
setprop dhcp.wlan0.result hassmic 2>/dev/null
start dhcpcd-wlan0
k=0; while [ $k -lt ${WIFI_ADDR_SECS:-15} ]; do
    ip=$(ifconfig wlan0 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')
    res=$(getprop dhcp.wlan0.result 2>/dev/null)
    [ -n "$ip" ] && { [ -z "$res" ] || [ "$res" = ok ]; } && break
    sleep 1; k=$((k + 1))
done
ifconfig wlan0 | grep "inet addr" || echo "warning: on \"$SSID\", but no address from its DHCP server after ${WIFI_ADDR_SECS:-15} s"
