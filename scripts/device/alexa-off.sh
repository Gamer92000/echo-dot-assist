#!/system/bin/sh
# Stop Alexa, OTA, and OOBE/UX until next reboot, and stop btmanagerd. Leaves mixer, shmd, ledcontroller, and Wi-Fi untouched.
# Which services that are: device.conf of this model, next to this script.
. "${0%/*}/device.conf" || exit 1
# Keep the stock-only services and independent start properties that were active before Hassmic took ownership.
SERVICE_STATE=/data/local/hassmic/alexa-service-state
if [ ! -f "$SERVICE_STATE" ]; then
    mkdir -p /data/local/hassmic || exit 1
    tmp=$SERVICE_STATE.$$
    umask 077
    if ! {
        for p in $ALEXA_DISABLE_PROPS; do printf 'property %s %s\n' "$p" "$(getprop "$p")"; done
        for s in $AHE_SERVICES $SETUP_SERVICES $UX_SERVICE; do
            if [ -n "$s" ] && [ "$(getprop "init.svc.$s")" = running ]; then
                printf 'service %s\n' "$s" || exit 1
            fi
        done
    } > "$tmp" || ! chmod 600 "$tmp" || ! mv "$tmp" "$SERVICE_STATE"; then
        rm -f "$tmp"
        echo "alexa-off: could not save stock service state" >&2
        exit 1
    fi
fi
# ledcontroller sets ALEXA_PROP=1 after the boot animation, which starts the Alexa services.
[ -n "$ALEXA_PROP" ] && setprop $ALEXA_PROP 0
for p in $ALEXA_DISABLE_PROPS; do setprop "$p" 0; done
for s in $ALEXA_SERVICES $AHE_SERVICES $UPDATE_SERVICES $UPDATE_ONDEMAND; do stop $s; done
# Where Alexa is Android apps (checkers): the framework starts them, and restarts a persistent one that is only stopped,
# so they are disabled.  That outlives a reboot, so what was disabled here is written down (DISABLED): alexa-on.sh, and
# boot.sh when hassmic.conf is gone, turn exactly those back on.  pm is slow (the Java runtime, ~1 s a call), and this
# runs after every restart of hassmic: what is disabled, and only when something is not, what is installed (once: a
# call per package to ask whether it is there kept hassmic waiting 36 s at boot instead of 17 on an Echo Show 8,
# 2026-10-15; a package the firmware lacks cost that call at every start), then pm only for what is there to disable
DISABLED=/data/local/hassmic/alexa-disabled
PKGS="$ALEXA_PACKAGES $SETUP_PACKAGES $UPDATE_PACKAGES"
# Even those two calls are ~2 s each on an Echo Show 5 (checkers, 2026-11-02: alexa-off.sh took 16 s of a 41 s boot,
# all of it pm, settings and wpa_cli below), and at every start but the first there is nothing to do.  So the package
# manager's own files first (plain XML up to Android 11): a package not in packages.xml is not installed, one with
# enabled 2/3/4 in package-restrictions.xml is what "pm list packages -d" calls disabled.  Absence only counts when
# packages.xml ends in </packages>: the package manager writes it again in place after many a change, and a file half
# written lacks packages without saying so ("android" is a quarter of the way in on checkers, Alexa's updated apps in
# /data/app after it); another format says nothing either.  Anything not shown done there goes to pm as before: the
# files can only save calls, never one that is needed.  Not quite: package-restrictions.xml is written 10 s after a
# change, so a pm enable within 10 s before this run would still read as disabled; nothing runs alexa-on.sh that close
# (stock-online's is a boot before), and the next start puts it right.  Names as fixed strings: a dot is no wildcard.
PM=/data/system/packages.xml PMR=/data/system/users/0/package-restrictions.xml
pm_done() {
    grep -q '^</packages>' $PM 2>/dev/null || return 1
    for p in $PKGS; do
        case "$p" in */*) grep -qx "$p" $DISABLED 2>/dev/null && continue; return 1;; esac
        grep -qF "<package name=\"$p\"" $PM || continue
        grep -F "<pkg name=\"$p\"" $PMR 2>/dev/null | grep -q 'enabled="[234]"' || return 1
    done
    return 0
}
if [ -n "$(echo $PKGS)" ] && command -v pm > /dev/null && ! pm_done; then
    NL='
'
    off=$(pm list packages -d 2>/dev/null | tr -d '\r') all=
    for p in $PKGS; do
        case "$p" in
        */*)    # one component of a package that must stay (package/class): pm lists no disabled components, so
                # what was disabled here counts as done
                grep -qx "$p" $DISABLED 2>/dev/null && continue;;
        *)      case "$NL$off$NL" in *"${NL}package:$p$NL"*) continue;; esac
                [ -n "$all" ] || all=$(pm list packages 2>/dev/null | tr -d '\r')
                case "$NL$all$NL" in *"${NL}package:$p$NL"*) ;; *) continue;; esac;;      # not on this firmware
        esac
        if pm disable "$p" > /dev/null 2>&1; then
            grep -qx "$p" $DISABLED 2>/dev/null || echo "$p" >> $DISABLED
        else echo "alexa-off: $p could not be disabled"; fi
    done
fi
# A setup wizard that is disabled never says it finished: Android keeps the home button, status bar and lock screen in
# their not-set-up state until device_provisioned and user_setup_complete are 1, which the wizard sets at its end
# (checkers after a wipe: both 0, Amazon's com.amazon.ds2.oobe.efd in front, 2026-10-13).  What they were is written
# down (SETTINGS, "namespace key value"): alexa-on.sh puts it back, and the wizard with it.
# The same way, ANDROID_SETTINGS of device.conf ("namespace/key=value" each): Android's own settings for a satellite.
# The brightness is the user's setting, not one of these: main.sh backlight.
SETTINGS=/data/local/hassmic/alexa-settings
if command -v settings > /dev/null; then
    want=; [ -n "$(echo $SETUP_PACKAGES)" ] && want="global/device_provisioned=1 secure/user_setup_complete=1"
    tries=3
    for t in $want $ANDROID_SETTINGS; do
        ns=${t%%/*} kv=${t#*/}; k=${kv%%=*} val=${kv#*=}
        # SettingsProvider's own file first (plain XML up to Android 11; it writes within 200 ms of a change): already
        # the value, no Java call (~2 s each, checkers).  Anything else asks settings as before
        grep -qF "name=\"$k\" value=\"$val\"" /data/system/users/0/settings_$ns.xml 2>/dev/null && continue
        # Nothing back is a failed call (Java under load), not "unset" (that answers "null"); noted as null, alexa-on.sh
        # would delete stock's value.  A value stored as "" would look the same (none of these keys has one).  So three
        # calls at most, and one only once a key failed all three in this run (with Java down every key would cost three
        # of ~2 s).  Then the setup flags are set all the same, stock's value not noted (alexa-on.sh leaves them): they
        # must not wait.  Any other key is left for the next run of this script, which reads it again, so that stock's
        # value is always noted before ours is set.
        n=0; v=
        while [ -z "$v" ] && [ $n -lt $tries ]; do
            [ $n = 0 ] || sleep 1; n=$((n + 1))
            v=$(settings get $ns $k 2>/dev/null | tr -d '\r')
        done
        if [ -z "$v" ]; then
            tries=1
            case " $want " in
            *" $t "*) echo "alexa-off: $ns $k could not be read: set without stock's value noted";;
            *) echo "alexa-off: $ns $k could not be read: left for the next run"; continue;;
            esac
        else
            [ "$v" = "$val" ] && continue
            grep -q "^$ns $k " $SETTINGS 2>/dev/null || echo "$ns $k $v" >> $SETTINGS
        fi
        settings put $ns $k "$val" || echo "alexa-off: $ns $k could not be set"
    done
fi
if [ -n "$BT_SERVICE" ]; then
    # Amazon's Bluetooth stack (speaker mode, pairing through the Alexa app).  hassmic drives the radio itself, for Home
    # Assistant's Bluetooth proxy and as a Bluetooth speaker, and /dev/stpbt does not keep a second user out: it has to go.
    stop $BT_SERVICE
    # Its AIPC service directory outlives it and stays its own (0710): hassmic answers the mixer on that service in its
    # place when it plays to a Bluetooth speaker (btout.c) and could neither remove nor reuse it.
    i=0; while [ "$(getprop init.svc.$BT_SERVICE)" != stopped ] && [ $i -lt 20 ]; do sleep 0.25; i=$((i + 1)); done
    [ "$(getprop init.svc.$BT_SERVICE)" = stopped ] || { echo "alexa-off: $BT_SERVICE did not stop; keeping /dev/aipc/0" >&2; exit 1; }
    rm -rf /dev/aipc/0
fi
# Setup mode (unregistered device): oobed advertises for the Alexa app and keeps the orange setup animation on the ring.
for s in $SETUP_SERVICES $UX_SERVICE; do stop $s; done
# uxeventd starts the orange `setup-mode` spinner; `ledctrl -c` does not clear it and `-g` does not list it. Unset by name.
# Bounded like the wpa_cli below: with ledcontroller not up yet (cannoli: the satellite starts before it), ledctrl waits
# on its socket for good, and with it the satellite's start: hassmic never started.
command -v ledctrl > /dev/null && { timeout 5 ledctrl -c >/dev/null; timeout 5 ledctrl -u setup-mode >/dev/null; }
# The boot swirl (anim_start_phase2) ends when Alexa says it has booted: the stock rc unsets it on this property
# (device.conf BOOT_DONE_PROP: cannoli's).
[ -n "$BOOT_DONE_PROP" ] && setprop $BOOT_DONE_PROP 1
# oobed leaves a Wi-Fi Direct group up for the Alexa app (p2p-p2p0-0 + dnsmasq).  wpa_supplicant itself must stay: it also runs wlan0.
# Bounded: on an Echo Show with no group up, wpa_cli once waited on p2p0's socket for good (2026-10-13), and with it the
# satellite's start, hassmic never started.  Only when the group is there: without one the call still took 7 s
# (checkers, 2026-11-02), at every start.
[ -d /sys/class/net/p2p-p2p0-0 ] && timeout 5 wpa_cli -p $WPA_SOCKETS -i p2p0 p2p_group_remove p2p-p2p0-0 >/dev/null 2>&1
sleep 1
getprop | grep -E "init.svc.($(echo $ALEXA_SERVICES $AHE_SERVICES $UPDATE_SERVICES $UPDATE_ONDEMAND $SETUP_SERVICES $UX_SERVICE mixer shmd ledcontroller | tr ' ' '|'))\]"
