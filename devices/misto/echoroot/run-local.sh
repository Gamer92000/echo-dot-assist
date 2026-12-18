#!/bin/sh
set -eu
case "$0" in */*) cd "${0%/*}" ;; esac
[ -x ./hassmic ] || { echo 'Place run-local.sh and mww/ beside the existing hassmic executable.' >&2; exit 1; }
[ -s ./mww/okay_nabu/manifest.json ] && [ -s ./mww/okay_nabu/model.tflite ] || { echo 'Okay Nabu model files are missing.' >&2; exit 1; }
export HASSMIC_STATE="$PWD/state-local"
export HASSMIC_WIFI="$PWD/wifi-local"
export HASSMIC_MWW="$PWD/mww"
export HASSMIC_MODELS="$PWD/models"
if [ -f /etc/avahi/services/echo1-assist.service ]; then
    export HASSMIC_MDNS_FILE=/etc/avahi/services/echo1-assist.service
fi
export MISTO_SHMBUF=/usr/local/bin/shmbuf_tool
MISTO_PAPLAY=$(command -v paplay) || { echo 'paplay not found' >&2; exit 1; }
export MISTO_PAPLAY
# PulseAudio's system user is in the audio group. The remote's voice transport
# opens the Bluetooth PCM device; EchoRoot creates these nodes root-only.
for node in /dev/snd/controlC0 /dev/snd/pcmC0D2c /dev/snd/pcmC0D2p; do
    if [ -c "$node" ]; then
        if ! /bin/busybox chown root:audio "$node" || ! chmod 660 "$node"; then
            echo "remote: cannot give PulseAudio access to $node" >&2
        fi
    fi
done
mkdir -p "$HASSMIC_STATE"
if [ ! -f "$HASSMIC_STATE/config" ]; then
    printf 'wake_engine=microwakeword\n' > "$HASSMIC_STATE/config"
fi
if [ ! -f "$HASSMIC_STATE/mww_word" ]; then
    printf 'okay_nabu\n' > "$HASSMIC_STATE/mww_word"
fi
# Echo 1 native ledd backend, local microWakeWord, activation sound enabled.
echo_name='Echo 1'
if [ -s ./name-local ]; then
    IFS= read -r echo_name < ./name-local
fi
exec ./hassmic -P esphome -p 6053 -n "$echo_name" -w local \
    -V -B -z 28928 -o 0 -a 28930 -i 28932 -W 28931
