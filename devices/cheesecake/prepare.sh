#!/system/bin/sh
B=/data/local/hassmic
STATE=$B/state
WIFI=$B/wifi
LOG=$B/boot.log
LEDS=$B/leds

say() { echo "boot+$(cut -d' ' -f1 /proc/uptime) prepare: $*" >> "$LOG"; }
fail() { say "!! $*"; setprop hassmic.debug.stock 1; exit 1; }
link_data() { ln -sfn "$2" "$1"; }
target_data() {
    [ -L "$1" ] || return 1
    p=$(readlink "$1" 2>/dev/null) || return 1
    case "$p" in "$B/ota"/v*) ;; *) return 1;; esac
    name=${p#"$B/ota"/v}
    case "$name" in ''|*[!0-9-]*) return 1;; esac
    [ -d "$p" ] && [ ! -L "$p" ] && [ -f "$p/main.sh" ] && [ -f "$p/VERSION" ] || return 1
    echo "$p"
}
refuse() {
    [ -n "$1" ] || return 0
    grep -qxF "$1" "$B/ota/refused" 2>/dev/null || echo "$1" >> "$B/ota/refused"
}
rollback() {
    n=$(cat "$ROLLBACK/boots" 2>/dev/null); case "$n" in ''|*[!0-9]*) n=0;; esac
    if [ "$n" -ge 2 ]; then
        current=$(target_data "$B/ota/current")
        factory=$(target_data "$B/ota/factory")
        if [ -n "$current" ] && [ "$current" != "$factory" ]; then
            refuse "$(cat "$current/VERSION" 2>/dev/null)"
            rm -f "$B/ota/current"
            say "!! $n boots without network reach: update $(cat "$current/VERSION" 2>/dev/null) removed; the factory copy remains"
        elif [ -n "$factory" ]; then
            previous=$(target_data "$B/ota/previous")
            refuse "$(cat "$factory/VERSION" 2>/dev/null)"
            rm -f "$B/ota/current"
            if [ -n "$previous" ] && [ "$previous" != "$factory" ]; then
                link_data "$B/ota/factory" "$previous" && rm -f "$B/ota/previous" || fail "cannot roll back the promoted factory copy"
                say "!! $n boots without network reach: rolled back to $(cat "$previous/VERSION" 2>/dev/null)"
            else
                rm -f "$B/ota/factory" "$B/ota/previous" || fail "cannot return to the image copy"
                say "!! $n boots without network reach: promoted copy removed; the immutable image copy runs"
            fi
        fi
        n=0
    fi
    [ "$n" -lt 99 ] || n=98
    echo $((n + 1)) > "$ROLLBACK/boots.new" && mv -f "$ROLLBACK/boots.new" "$ROLLBACK/boots" || fail "cannot advance rollback boot count"
    sync
}

[ ! -L "$B" ] || fail "$B is a symlink"
[ ! -L "$B/ota" ] || fail "$B/ota is a symlink"
mkdir -p "$B/ota" "$STATE" "$WIFI" || fail "cannot create state directories"
chown 0:0 "$B" "$B/ota" "$WIFI" && chmod 755 "$B" "$B/ota" "$WIFI" || fail "cannot secure root directories"
. /system/hassmic/device.conf
ROLLBACK=${ROLLBACK:-$B/rollback}
[ "$INSTALL" = cheesecake-ubi ] && [ "$ROLLBACK" = "$B/rollback" ] || fail "unexpected Cheesecake rollback mode or path"
[ ! -L "$ROLLBACK" ] || fail "$ROLLBACK is a symlink"
mkdir -p "$ROLLBACK" && chown 0:0 "$ROLLBACK" && chmod 700 "$ROLLBACK" || fail "cannot secure rollback state"
if [ -f /system/hassmic/display-map.sh ]; then
    sh /system/hassmic/display-map.sh /system/hassmic/LEDSegmentConfig.json || say "display map mount failed; stock map remains"
fi
chown puffin:aipc "$STATE" && chmod 700 "$STATE" || fail "cannot secure Hassmic state"
links=$(find "$STATE" -type l -prune -o -type f -exec sh -c 'set -- $(ls -ld "$1" 2>/dev/null); [ "$2" = 1 ] || echo unsafe' sh {} \;) || fail "cannot inspect Hassmic state"
[ -z "$links" ] || fail "refusing state ownership change because a regular file has multiple hard links"
find "$STATE" -type l -prune -o -exec chown puffin:aipc {} \; || fail "cannot assign Hassmic state ownership"
find "$STATE" -type l -prune -o -exec chcon u:object_r:system_data_file:s0 {} \; || fail "cannot normalize Hassmic state labels"

if [ ! -f "$B/cannoli-initialized" ]; then
    [ -f "$B/hassmic.conf" ] || printf 'ARGS=""\n' > "$B/hassmic.conf" || fail "cannot create Hassmic config"
    chmod 600 "$B/hassmic.conf" && touch "$B/cannoli-initialized" || fail "cannot secure first-boot state"
fi

if [ ! -f "$B/hassmic.conf" ] || [ -L "$B/hassmic.conf" ]; then
    setprop hassmic.debug.stock 1 || fail "cannot restore stock startup"
    say "Hassmic disabled by missing config; stock services enabled"
    exit 0
fi
sh -n "$B/hassmic.conf" || fail "Hassmic config does not parse"
chown 0:0 "$B/hassmic.conf" && chmod 600 "$B/hassmic.conf" || fail "cannot secure Hassmic config"
mode=$( . "$B/hassmic.conf"; printf '%s' "${MODE:-}" ) || fail "Hassmic config does not parse"

if [ "$mode" != stock-online ]; then
    mkdir -p "$LEDS/etc" || fail "cannot create persistent ring resource directory"
    [ ! -L "$LEDS" ] && [ ! -L "$LEDS/etc" ] && [ ! -L "$LEDS/stock-copied" ] || fail "persistent ring path contains a symlink"
    if [ ! -f "$LEDS/stock-copied" ]; then
        rm -rf "$LEDS/etc/led-resources"
        cp -a /system/etc/led-resources "$LEDS/etc/" && touch "$LEDS/stock-copied" || fail "cannot seed persistent ring resources"
    fi
    [ -d "$LEDS/etc/led-resources" ] && [ ! -L "$LEDS/etc/led-resources" ] &&
        [ -d /system/etc/led-resources ] && [ ! -L /system/etc/led-resources ] || fail "ring resources are not regular directories"
    chown -R 0:0 "$LEDS" && chmod 755 "$LEDS" "$LEDS/etc" "$LEDS/etc/led-resources" &&
        chcon -R u:object_r:system_file:s0 "$LEDS/etc" || fail "cannot label persistent ring resources"
    if ! awk '$2 == "/system/etc/led-resources" { found = 1 } END { exit !found }' /proc/mounts; then
        mount -o bind "$LEDS/etc/led-resources" /system/etc/led-resources || fail "cannot bind persistent ring resources"
    fi
    rollback
fi

if [ "$mode" = stock-online ]; then
    timeout -k 5 60 sh /system/hassmic/lockdown.sh ota-only >> "$LOG" 2>&1 || fail "stock-online firewall setup failed"
    setprop hassmic.debug.stock 1 || fail "cannot enable stock services"
else
    timeout -k 5 60 sh /system/hassmic/lockdown.sh >> "$LOG" 2>&1 || fail "firewall setup failed"
fi

setprop hassmic.storage.ready 1 || fail "cannot signal storage readiness"
