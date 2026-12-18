#!/bin/sh
# First install on an already configured EchoRoot (Amazon Echo 1 / misto).
set -eu
PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
export PATH
umask 077
die() { printf '%s\n' "$*" >&2; exit 1; }
bb=/bin/busybox
base=/home/root/echo1-assist
init=/etc/init.d/S99echoassist
mdns=/etc/avahi/services/echo1-assist.service
run=/var/run/echoassist
name=${1:-Echo 1}
case "$name" in ''|*[!A-Za-z0-9._\ -]*) die 'Use letters, digits, spaces, dots, underscores or hyphens in the device name.' ;; esac
[ "${#name}" -le 40 ] || die 'Device name is too long.'
case "$0" in */*) cd "${0%/*}" ;; esac
package=$PWD
[ "$("$bb" id -u)" = 0 ] || die 'Run as root on the Echo.'
case "$("$bb" uname -m)" in armv7*) ;; *) die 'Expected an ARMv7 Echo 1 running EchoRoot.' ;; esac
for path in "$base" "$init" "$mdns" "$run"; do
    [ ! -e "$path" ] && [ ! -L "$path" ] || die "Already exists: $path. This installer is for a fresh device."
done
# EchoRoot's rcS starts executable files matching S??*, including backups.
for path in /etc/init.d/S30misto?*; do
    if [ -f "$path" ] && [ -x "$path" ]; then
        die "Found another misto startup script: $path. Move the backup outside /etc/init.d and reboot first."
    fi
done
for tool in /usr/local/bin/shmbuf_tool /usr/local/bin/lipc-get-prop /usr/local/bin/lipc-set-prop /usr/bin/python; do
    [ -x "$tool" ] || die "Missing EchoRoot tool: $tool"
done
command -v paplay >/dev/null || die 'EchoRoot paplay is missing.'
[ -c /dev/input/event0 ] || die 'Action button device is missing.'
[ -e /dev/shm/BMicsOut.shm ] || die 'Microphone shared memory is not ready.'
[ -S /var/run/pulse/native ] || die 'PulseAudio socket is not ready.'
for daemon in audioproxyd audioCtrl buttond ledd; do
    pids=$("$bb" pidof "$daemon") || die "EchoRoot service is not running: $daemon"
    for pid in $pids; do
        if "$bb" grep -q '^State:[[:space:]]*[Tt]' "/proc/$pid/status"; then
            die "EchoRoot service is paused: $daemon. Resume it with kill -CONT $pid."
        fi
    done
done
"$bb" sha256sum -c SHA256SUMS >/dev/null || die 'Package checksum check failed.'

base_created=0
init_created=0
mdns_created=0
started=0
rollback() {
    code=$?
    trap - EXIT HUP INT TERM
    [ "$code" -ne 0 ] || exit 0
    set +e
    if [ "$started" -eq 1 ] && ! /bin/sh "$init" stop; then
        printf '%s\n' 'Could not stop the service. Installed files were retained for diagnosis.' >&2
        exit "$code"
    fi
    if [ "$mdns_created" -eq 1 ]; then "$bb" rm -f "$mdns"; fi
    if [ "$init_created" -eq 1 ]; then "$bb" rm -f "$init"; fi
    if [ "$base_created" -eq 1 ]; then
        saved=$("$bb" mktemp -d /home/root/echo1-assist-failed.XXXXXX)
        [ -n "$saved" ] && "$bb" mv "$base" "$saved/" && printf 'Failed install retained at %s\n' "$saved" >&2
    fi
    exit "$code"
}
trap rollback EXIT
trap 'exit 1' HUP INT TERM

"$bb" mkdir -m 755 "$base"
base_created=1
"$bb" mkdir -m 700 "$base/state-local" "$base/wifi-local"
for file in hassmic misto-pryon-helper run-local.sh echoassist-supervise.sh misto-wifi-scan.py misto-wifi-join.py misto-wifi-dhcp.sh misto-bt-pair.py; do
    "$bb" cp "$package/$file" "$base/$file"
    "$bb" chmod 755 "$base/$file"
done
"$bb" mkdir -m 755 "$base/mww" "$base/mww/okay_nabu"
for file in manifest.json model.tflite LICENSE NOTICE; do
    "$bb" cp "$package/mww/okay_nabu/$file" "$base/mww/okay_nabu/$file"
done
printf '%s\n' "$name" > "$base/name-local"
"$bb" cp "$package/S99echoassist" "$init"
init_created=1
"$bb" chmod 755 "$init"
if [ -d /etc/avahi/services ] && "$bb" pidof avahi-daemon >/dev/null; then
    HASSMIC_STATE="$base/state-local" "$base/hassmic" -P esphome -p 6053 -n "$name" -z 28928 -S > "$base/mdns.xml"
    /usr/bin/python -c 'from xml.etree import ElementTree as E; import sys; E.parse(sys.argv[1])' "$base/mdns.xml"
    "$bb" cp "$base/mdns.xml" "$mdns"
    mdns_created=1
    "$bb" chmod 644 "$mdns"
    "$bb" rm "$base/mdns.xml"
fi

started=1
/bin/sh "$init" start
ports_ready() {
    # Some EchoRoot images leave lo down. Inspect the listener table directly.
    sockets=$("$bb" netstat -lnt 2>/dev/null || :)
    for port in 6053 28928 28931; do
        printf '%s\n' "$sockets" | "$bb" grep -q ":$port[[:space:]].*LISTEN" || return 1
    done
}
n=0
while ! ports_ready; do
    [ "$n" -lt 25 ] || die 'Service did not open its ports. Check /tmp/echoassist.log locally.'
    sleep 1
    n=$((n + 1))
done
read -r first < "$run/child"
sleep 3
read -r second < "$run/child"
[ "$first" = "$second" ] && kill -0 "$second" && ports_ready || die 'Service did not stay up.'
/bin/sh "$init" status
printf 'Installed %s. Web: TCP 28931, ESPHome: TCP 6053, Sendspin: TCP 28928.\n' "$name"
