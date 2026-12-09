#!/system/bin/sh
# Crumpet: install generated ring resources without modifying SquashFS.
# Invoke as root at satellite startup and on leds-request, serially.
D=/data/local/hassmic
BIN=${1:-$D/hassmic}
R=/system/etc/led-resources
S=$D/led-stock
O=$D/led-managed
N=$D/led-managed.new
B=$D/led-managed.old
export HASSMIC_LED_ROOT="$S"
export HASSMIC_RING_LEDS=0
export HASSMIC_STATE="$D/state"
umask 022
mounted() { grep -q " $R " /proc/mounts; }
ready() {
    sleep 3
    [ "$(getprop init.svc.ledcontroller)" = running ] || return 1
    sleep 2
    [ "$(getprop init.svc.ledcontroller)" = running ]
}
# Keep an immutable stock input tree: never generate from our own overlay.
if [ ! -f "$S/led-resources/layer_config_common.json" ]; then
    if mounted; then
        stop ledcontroller
        umount "$R" || { start ledcontroller; exit 1; }
        start ledcontroller
    fi
    rm -rf "$S.new"
    mkdir -p "$S.new/led-resources" || exit 1
    cp -R "$R/." "$S.new/led-resources/" || exit 1
    chmod 755 "$S.new" "$S.new/led-resources"
    rm -rf "$S"
    mv "$S.new" "$S" || exit 1
fi
want=$("$BIN" -G -) || exit 1
if [ "$want" = "$(cat "$S/hassmic-leds.digest" 2>/dev/null)" ] &&
   [ "$want" = "$(cat "$O/digest" 2>/dev/null)" ] &&
   mounted && [ "$(getprop init.svc.ledcontroller)" = running ]; then
    # Verify the mounted directory is the managed set, not a bench overlay.
    [ "$want" = "$(cat "$R/digest" 2>/dev/null)" ] && exit 0
fi
rm -rf "$N"
mkdir "$N" || exit 1
cp -R "$S/led-resources/." "$N/" &&
    "$BIN" -G "$N" &&
    [ "$want" = "$(cat "$N/digest")" ] &&
    chown -R root:root "$N" &&
    find "$N" -type d -exec chmod 755 {} \; &&
    find "$N" -type f -exec chmod 644 {} \; &&
    chcon -R u:object_r:system_file:s0 "$N" || { rm -rf "$N"; exit 1; }
stop ledcontroller
if mounted; then
    umount "$R" || { start ledcontroller; rm -rf "$N"; exit 1; }
fi
rm -rf "$B"
if [ -d "$O" ]; then
    mv "$O" "$B" || { start ledcontroller; exit 1; }
fi
if mv "$N" "$O" && mount -o bind "$O" "$R"; then
    start ledcontroller
    if ready && printf '%s\n' "$want" > "$S/hassmic-leds.digest.new" &&
        mv "$S/hassmic-leds.digest.new" "$S/hassmic-leds.digest"; then
        rm -rf "$B"
        echo "light ring: Crumpet overlay installed"
        exit 0
    fi
fi
stop ledcontroller
if mounted; then
    umount "$R" || { start ledcontroller; exit 1; }
fi
rm -f "$S/hassmic-leds.digest" "$S/hassmic-leds.digest.new"
rm -rf "$O"
if [ -d "$B" ]; then mv "$B" "$O"; fi
start ledcontroller
echo "light ring: overlay failed; stock resources restored"
exit 1
