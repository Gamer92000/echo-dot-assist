#!/system/bin/sh
# Start the satellite in the foreground.  Extra arguments go to hassmic (e.g. -P wyoming, -w remote, -E, -V).
D=/data/local/hassmic
. $D/device.conf || exit 1
sh $D/alexa-off.sh >/dev/null
mkdir -p $D/state && chown $DAEMON_USER $D/state    # settings changed from Home Assistant (runs as DAEMON_USER)
[ -n "$UX_SERVICE" ] && stop $UX_SERVICE
mkdir -p /data/misc/avahi/services && $D/hassmic "$@" -S > /data/misc/avahi/services/hassmic.service
# init's avahi may not read that directory (SELinux); run our own from this shell's permissive domain
# The DHA helper uses plain wait(), so keep Avahi out of Hassmic's child table.
stop avahi-daemon; pkill avahi-daemon; sleep 1; ( avahi-daemon --no-drop-root --no-proc-title > /dev/null 2>&1 & )
# AIPC refuses uid 0 ("Root user is not allowed to use AIPC"), so run as the stock Alexa client's user.
# the plugins' launcher in front, as main.sh has it (docs/plugins.md 2.1)
run_hassmic() {
    if [ -x "$D/plugrun" ]; then
        "$D/plugrun" -L -- "$D/runas" -r 3990 -Z u:r:hassmic:s0 "$DAEMON_USER" "$DAEMON_GROUPS" "$D/hassmic" "$@"
    else
        "$D/runas" -r 3990 -Z u:r:hassmic:s0 "$DAEMON_USER" "$DAEMON_GROUPS" "$D/hassmic" "$@"
    fi
}
stop_hassmic() {
    ps=$(pidof hassmic)
    [ -z "$ps" ] || kill -TERM $ps 2>/dev/null
    i=0
    while [ $i -lt 30 ] && kill -0 "$child" 2>/dev/null; do sleep 0.1; i=$((i + 1)); done
    kill -TERM "$child" 2>/dev/null
}
clock_main=$D/main.sh
clock_pid=
if [ -f "$clock_main" ]; then
    HASSMIC_DIR=$D sh "$clock_main" clock >> "$D/clock-setter.log" 2>&1 & clock_pid=$!
fi
stop_clock() {
    [ -n "$clock_pid" ] || return 0
    kill -TERM "$clock_pid" 2>/dev/null
    wait "$clock_pid" 2>/dev/null
    clock_pid=
}
while :; do
    run_hassmic "$@" & child=$!
    trap 'stop_hassmic; wait "$child" 2>/dev/null; stop_clock; exit 0' INT TERM HUP
    restart=
    while kill -0 "$child" 2>/dev/null; do
        if [ -f "$D/state/artifacts/request" ]; then
            if out=$(DAEMON_USER="$DAEMON_USER" READ_AS="$D/runas $DAEMON_USER $DAEMON_GROUPS" sh "$D/artifact-install.sh" "$D/state" "$D" 2>&1); then
                echo "== artifacts installed, restarting hassmic: $out"
                restart=1
            else echo "== artifacts not installed: $out"
            fi
        elif [ -f "$D/state/restart" ]; then
            rm -f "$D/state/restart"
            echo "== hassmic restart requested"
            restart=1
        fi
        [ -z "$restart" ] || { stop_hassmic; break; }
        sleep 1
    done
    wait "$child"; rc=$?
    [ -n "$restart" ] || { stop_clock; exit "$rc"; }
done
