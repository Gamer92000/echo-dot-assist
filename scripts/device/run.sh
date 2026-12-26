#!/system/bin/sh
# Start the satellite in the foreground.  Extra arguments go to hassmic (e.g. -P wyoming, -w remote, -E, -V).
D=/data/local/hassmic
. $D/device.conf || exit 1
sh $D/alexa-off.sh >/dev/null
mkdir -p $D/state && chown $DAEMON_USER $D/state    # settings changed from Home Assistant (runs as DAEMON_USER)
[ -n "$UX_SERVICE" ] && stop $UX_SERVICE
mkdir -p /data/misc/avahi/services && $D/hassmic "$@" -S > /data/misc/avahi/services/hassmic.service
# init's avahi may not read that directory (SELinux); run our own from this shell's permissive domain
# In a subshell that exits at once: this shell execs hassmic below, and a child left to it would make the HAL's
# wait(NULL) (SIGCHLD ignored) wait for avahi for ever (the DHA's idme tool, see plugrun.c)
stop avahi-daemon; pkill avahi-daemon; sleep 1; ( avahi-daemon --no-drop-root --no-proc-title > /dev/null 2>&1 & )
# AIPC refuses uid 0 ("Root user is not allowed to use AIPC"), so run as the stock Alexa client's user.
# the plugins' launcher in front, as main.sh has it (docs/plugins.md 2.1)
PLUG=; [ ! -x $D/plugrun ] || PLUG="$D/plugrun -L --"
exec $PLUG $D/runas -r 3990 -Z u:r:hassmic:s0 $DAEMON_USER $DAEMON_GROUPS $D/hassmic "$@"
