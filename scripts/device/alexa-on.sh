#!/system/bin/sh
# Revert alexa-off.sh without rebooting.
. "${0%/*}/device.conf" || exit 1
# Models without toybox (rook, Android 5.1): ensure bundled applets are on PATH even when invoked outside main.sh.
case ":$PATH:" in *:/data/local/hassmic/tb:*) ;; *)
    if [ -x "${0%/*}/toybox" ]; then
        _tb=/data/local/hassmic/tb; mkdir -p "$_tb"
        for _a in $("${0%/*}/toybox"); do [ -e /system/bin/$_a ] || [ -e /system/xbin/$_a ] || ln -sf "${0%/*}/toybox" "$_tb/$_a"; done
        PATH=$PATH:$_tb
    fi;; esac
pkill hassmic; pkill mixcap; pkill mixplay
rm -f /data/misc/avahi/services/hassmic.service
command -v ledctrl > /dev/null && ledctrl -c
for s in $UPDATE_SERVICES $BT_SERVICE; do start $s; done
[ -n "$ALEXA_PROP" ] && setprop $ALEXA_PROP 1     # init trigger starts the Alexa services ($ALEXA_SERVICES)
# Alexa's apps that alexa-off.sh disabled (checkers).  "keep-updates": all but the updater (MODE=stock-online)
DISABLED=/data/local/hassmic/alexa-disabled
if [ -f $DISABLED ]; then
    left=
    while read -r p; do
        case " $UPDATE_PACKAGES " in *" $p "*) [ "$1" = keep-updates ] && { left="$left $p"; continue; };; esac
        pm enable "$p" < /dev/null > /dev/null 2>&1 || { echo "alexa-on: $p could not be enabled"; left="$left $p"; }
    done < $DISABLED
    if [ -n "$left" ]; then printf '%s\n' $left > $DISABLED; else rm -f $DISABLED; fi
fi
[ -n "$WAKE_LOCK" ] && echo "$WAKE_LOCK" > /sys/power/wake_unlock 2>/dev/null
# The settings alexa-off.sh set ("null": there was none); "service ambientdisplayinfo <0|1>" is main.sh's adaptive
# colour (athena), stock's value put back through the service's setAmbientToggle (transaction 1)
SETTINGS=/data/local/hassmic/alexa-settings
if [ -f $SETTINGS ]; then
    while read -r ns k v; do
        if [ "$ns" = service ]; then service call $k 1 i32 "$v" < /dev/null > /dev/null 2>&1
        elif [ "$v" = null ]; then settings delete $ns $k < /dev/null > /dev/null 2>&1; else settings put $ns $k "$v" < /dev/null; fi
    done < $SETTINGS
    rm -f $SETTINGS
fi
# The broadcasts main.sh's android_tell sent (device.conf ANDROID_BROADCASTS, booleans in system_server's memory only):
# stock's are on (the diagnostics ran and bounced the link, checkers 2026-11-11), so each goes again as true.  Only
# once boot completed: a framework still starting has stock's anyway, and am would wait on it.  Nothing kept to retry:
# one that does not arrive leaves the diagnostics off only until system_server's next start, which has stock's again.
if [ -n "$ANDROID_BROADCASTS" ] && command -v am > /dev/null; then
    if [ "$(getprop sys.boot_completed)" = 1 ]; then
        to=; command -v timeout > /dev/null && to="timeout 10"
        for t in $ANDROID_BROADCASTS; do
            act=${t%%/*} kv=${t#*/}
            $to am broadcast -a "$act" --ez "${kv%%=*}" true < /dev/null 2>&1 | grep -q 'Broadcast completed' ||
                { echo "alexa-on: $act not sent"; break; }
        done
    else echo "alexa-on: Android still starting, broadcasts left out (a new system_server has stock's)"; fi
fi
# the rows hassmic's light band kept for itself (ring_band.c): the whole screen the apps' again
[ -n "$SCREEN_BAND" ] && wm overscan reset < /dev/null > /dev/null 2>&1
