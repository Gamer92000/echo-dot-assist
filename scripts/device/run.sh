#!/system/bin/sh
# Start the satellite in the foreground.  Extra arguments go to hassmic (e.g. -P wyoming, -w remote, -E, -V).
D=/data/local/hassmic
. $D/device.conf || exit 1
# Only one satellite runs at a time (hassmic would end with 75): asked before anything of the running one's is changed
[ "$(getprop init.svc.hassmic)" != running ] || { echo "the satellite is running: stop hassmic first (start hassmic afterwards)"; exit 75; }
sh $D/alexa-off.sh >/dev/null
mkdir -p $D/state && chown $DAEMON_USER $D/state    # settings changed from Home Assistant (runs as DAEMON_USER)
[ -n "$UX_SERVICE" ] && stop $UX_SERVICE
# the folder and the file the daemon's user's, written as that user, as main.sh does: hassmic writes the file anew (the
# encryption key, the Zigbee coordinator once its port is open)
mkdir -p /data/misc/avahi/services && chown $DAEMON_USER /data/misc/avahi/services
$D/hassmic "$@" -S | $D/runas $DAEMON_USER $DAEMON_GROUPS sh -c 'rm -f "$1"; cat > "$1" && chmod 644 "$1"' sh /data/misc/avahi/services/hassmic.service
# init's avahi may not read that directory (SELinux); run our own from this shell's permissive domain
stop avahi-daemon; pkill avahi-daemon; sleep 1; avahi-daemon --no-drop-root --no-proc-title > /dev/null 2>&1 &
# AIPC refuses uid 0 ("Root user is not allowed to use AIPC"), so run as the stock Alexa client's user.
# the plugins' launcher in front, as main.sh has it (docs/plugins.md 2.1)
PLUG=; [ ! -x $D/plugrun ] || PLUG="$D/plugrun -L --"
exec $PLUG $D/runas -r 3990 -Z u:r:hassmic:s0 $DAEMON_USER $DAEMON_GROUPS $D/hassmic "$@"
