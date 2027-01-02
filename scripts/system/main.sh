#!/system/bin/sh
# The updatable part of the boot logic; started by /system/hassmic/boot.sh (root, su domain), which picks the factory copy
# or a signed update and exports HASSMIC_DIR (where this script and its neighbours are) and HASSMIC_SYS.
#   main.sh firewall    egress lock + re-assert loop, and the root side of push updates; started at "on boot"
#   main.sh satellite   Alexa off, then keep hassmic running, and check that the firewall service keeps its rules right
# Model: device.conf next to this script (devices/<codename>/device.conf: service names, the daemon's user).
# Config: /data/local/hassmic/hassmic.conf (shell syntax).  No config = do nothing = stock behaviour.
#   (NAME= of older installs is ignored: hassmic names itself after the model and its MAC address)
#   PROTO=esphome               optional: esphome (default, port 26053) or wyoming (port 16700)
#   ARGS=""                     optional extra hassmic arguments
#   MODE=stock-online           optional: stock Alexa with internet, e.g. to let it fetch a wake-word model.  hassmic stays
#                               off, nothing is stopped or blocked except firmware updates (lockdown.sh ota-only)
#   PLUGINS=0                   optional: no plugins at all (docs/plugins.md): hassmic starts without their launcher.
#                               An Echo whose wake word engine is a plugin then listens for Amazon's wake word
#   ADB_WIFI=1                  optional: leave adb over Wi-Fi open (root shell for the whole network, no password; read
#                               by lockdown.sh).  Without it: closed, opened for 30 min from the settings page (action button)
umask 022                                   # init gives us 077; what we create must be readable by the daemon's user
D=${HASSMIC_DIR:-/system/hassmic}
SYS=${HASSMIC_SYS:-/system/hassmic}
OTA=/data/local/hassmic/ota
CONF=/data/local/hassmic/hassmic.conf
LOG=/data/local/hassmic/boot.log
# Every line of the log starts with when it was written (src/hassmic/clock.c says why): UTC once the clock was set from
# Home Assistant since boot (property hassmic.clock.synced, set below), else seconds since boot.  hassmic stamps its own
# lines; say for single lines from here, stamped for what a long-running piece writes.  Not for what goes on a pipe
# hassmic reads (factory(), results).
stamp() { if [ "$(getprop hassmic.clock.synced)" = 1 ]; then date -u '+%Y-%m-%d %H:%M:%SZ'; else read -r u _ < /proc/uptime; echo "boot+$u"; fi; }
say() { echo "$(stamp) $*"; }
stamped() { while IFS= read -r l; do echo "$(stamp) $l"; done; }
# Both of our services are oneshot, and init drops a "start" that comes while the service is still running: "stop" only
# asks init to kill it and returns, and when init gets to the start before it has reaped the old process, that start
# does nothing and the reaped oneshot stays stopped.  Lost so after a push update on an Echo Show 8 (2026-10-15: the
# satellite down for 3 min).  ctl.restart is init's own stop-then-start: it starts the service again once the old one
# is reaped, and returns at once (lockdown.sh restarts adbd so too).  Where the service must really be gone before
# anything else happens (the factory reset empties its state, the firewall rules are loaded from here), svc_stop waits
# until init says so ("stopping" until it reaped it), 20 s at most; false if it is still there then.
svc_restart() { setprop ctl.restart $1; }
# init's stop and restart kill the service's process group with SIGKILL (Android 7.1 and 9: the Dot 3's light ring
# stayed lit, src/hassmic/ringlive.c): hassmic never sees it, and the plugins' launcher (a session of its own) kills every
# plugin as hassmic's socket closes.  So before a restart of ours hassmic is asked to end (SIGTERM: it tells its plugins
# STOP and waits up to 2 s for them to keep what they keep, main.c on_term), and waited for, 3 s at most.  pidof lists
# its log reader too, which ignores the signal and ends with it
hm_term() {
    ps=$(pidof hassmic) i=0
    [ -n "$ps" ] || return 0
    kill -TERM $ps 2>/dev/null
    while [ $i -lt 6 ]; do
        alive=; for p in $ps; do kill -0 $p 2>/dev/null && alive=1; done
        [ -n "$alive" ] || return 0
        sleep 0.5; i=$((i + 1))
    done
}
# hassmic refused to start beside another (exit 75): what root sees of the others, which hassmic itself may not (/proc is
# mounted hidepid=2; src/hassmic/instance.c).  The pids of those that will never run again into $stuck: without memory (a
# zombie whose thread hangs in a driver, issue #507) or with SIGKILL (bit 8) waiting.  The rest named in the log (cmdline
# by one dd read, as radio_pid; two tr: biscuit's toybox takes '\0\n' for something else)
HM_PROC=/proc
hm_look() {
    stuck= other=
    for s in $(grep -l '^Name:.hassmic$' $HM_PROC/[0-9]*/status 2>/dev/null); do
        p=${s%/status}; p=${p##*/}
        if ! grep -q '^VmSize:' $s 2>/dev/null || grep -q '^S[a-z]*Pnd:.*[13579bdf]..$' $s 2>/dev/null; then
            [ -f $s ] && stuck="$stuck $p"
        else
            other=1
            say "another hassmic is running, started by hand? pid $p: $(dd if=$HM_PROC/$p/cmdline bs=160 count=1 2>/dev/null | tr '\0' ' ' | tr -c 'a-zA-Z0-9/._=:, -' '?')"
        fi
    done
    [ -z "$stuck" ] || say "hassmic$stuck ended but is stuck in the kernel: the next start passes it over"
}
svc_stop() {
    stop $1
    i=0
    while :; do
        case "$(getprop init.svc.$1)" in running|stopping) ;; *) return 0;; esac
        [ $i -lt 40 ] || return 1
        sleep 0.5; i=$((i + 1))
    done
}
[ -f $CONF ] || exit 0
# Without the model's facts the satellite cannot start, but the firewall needs none of them: it must go up regardless.
if [ ! -f $D/device.conf ]; then
    say "== $D/device.conf missing: no satellite" >> $LOG
    [ "$1" = firewall ] && sh $D/lockdown.sh watch 2>&1 | stamped >> $LOG
    exit 1
fi
. $D/device.conf
# Root runs what this file says, and ADB_WIFI in it opens a root shell: nobody else may write it.  "adb push" leaves it
# writable for everyone (seen on two of three Echos), and hassmic faces the network.
chown root:root $CONF; chmod 644 $CONF
. $CONF

# uxeventd plays the "ready for setup" voice prompts and the orange setup spinner on an unregistered device.  hassmic drives
# LEDs (ledctrl) and earcons itself, so it goes.  Stopped before "class_start main" it never starts (SVC_DISABLED).
quiet() { for s in $UX_SERVICE $SETUP_SERVICES; do stop $s; done; }

# Amazon's wifisvc runs HTTP connectivity tests against AWS hosts.  Behind the egress lock they always fail, and it then
# tears the Wi-Fi link down and rebuilds it (seen: ~100 s after boot, link gone for 193 s, and again later).  It is only needed
# to bring the link up: wpa_supplicant (saved profile, reconnects by itself) and dhcpcd keep it up.  So stop it once the link
# is up with an address, and let it run again only if one of the two stays away for a minute.
# boot.log is appended to by several long-lived processes (hassmic, the firewall watcher, this loop), all through ">>",
# i.e. O_APPEND.  So it is rotated by copy + truncate: their next write simply lands at the new end.  One old copy is kept.
LOG_MAX=1048576
rotate_log() {
    [ "$(wc -c < $LOG 2>/dev/null || echo 0)" -gt $LOG_MAX ] || return 0
    cp $LOG $LOG.1 && : > $LOG && echo "== log rotated, previous part in $LOG.1"
}

# The firewall rules belong to the firewall service (hassmic_fw: "lockdown.sh watch" loads them and checks them every
# 5 s).  That service can fail without anyone noticing: on the Echo 2 it hung at its start and there was no lock for the
# whole boot (2026-09-30, see the scan below).  So this service looks too, every 10 s, with the same check ("lockdown.sh
# check": every rule of the chain, the chain first in OUTPUT, INPUT policy DROP, each of stock's rules the satellite
# needs, IPv6 off where it cannot be filtered): wrong twice in a row means the watcher is not doing its job.  Then say so, stop that service (two runs building the chain at once interleave their
# rules), load the rules from here, and start the service again.
fwmiss=0
fwcheck() {
    if fwwrong=$(sh $D/lockdown.sh check); then fwmiss=0; return; fi
    fwmiss=$((fwmiss + 1))
    [ $fwmiss -ge 2 ] || return
    echo "== firewall rules wrong on two looks 10 s apart ($fwwrong; uptime $(cut -d. -f1 /proc/uptime)s): the firewall service is not doing its job; rules loaded from here, service restarted"
    fwmiss=0
    if svc_stop hassmic_fw; then
        sh $D/lockdown.sh > /dev/null
        start hassmic_fw
    else
        # still there after 20 s: hung, so not building the chain beside us; the lock matters more than the risk of
        # two loads interleaving.  init starts a new watcher once the old one is gone.
        echo "== the firewall service did not stop within 20 s: rules loaded anyway, restarted when it has"
        sh $D/lockdown.sh > /dev/null
        svc_restart hassmic_fw
    fi
}

# Rollback (device.conf ROLLBACK, devices/cannoli/prepare.sh): the boot count goes back to 0 once the Echo is reached
# from the network, a TCP connection from another address established on a port of ours (ESPHome 26053, Wyoming 16700,
# Sendspin 28928, push updates 28929, the settings page 28931): what an update must not lose, since without it only a
# USB cable reaches the Echo.  The version that runs is written down as reached (the last 8), and sysinstall.sh keeps
# only a reached copy to roll back to.  Looked at every 10 s until the first such connection of the boot.  A boot
# nobody could have reached the Echo on does not count (the count goes back down by one): one before it is set up
# (Improv, a reset: no state/adopted), or one without a network address in its first 5 minutes, watched for a minute
# at least (a satellite restarted later in the boot has not seen its start: the address is read here, not taken from
# netwatch's last round).  Only for a version reached before (in ROLLBACK/reached): an update that loses the network
# itself (Wi-Fi, the address) is counted like any other that cuts the Echo off; three excused boots in a row at most
# (ROLLBACK/excused, back to 0 when reached), so one that was reached once and loses the network later still steps
# back; and only this script excuses, so a main.sh that is broken never does.
reached= excused= had_addr= reach_from=
reach_check() {
    [ -n "$ROLLBACK" ] && [ -z "$reached" ] && [ -d "$ROLLBACK" ] && [ ! -L "$ROLLBACK" ] || return 0
    up=$(cut -d. -f1 /proc/uptime); reach_from=${reach_from:-$up}
    ifconfig ${WLAN:-wlan0} 2>/dev/null | grep -q "inet addr:" && had_addr=1
    v=$(cat $D/VERSION 2>/dev/null)
    if [ -z "$excused" ] && [ -n "$v" ] && grep -qxF "$v" $ROLLBACK/reached 2>/dev/null; then
        why=
        if [ ! -f /data/local/hassmic/state/adopted ]; then why="not set up yet"
        elif [ -z "$had_addr" ] && [ "$up" -ge 300 ] && [ $((up - reach_from)) -ge 60 ]; then
            why="no network address in 5 minutes"
        fi
        e=$(cat $ROLLBACK/excused 2>/dev/null); case "$e" in ''|*[!0-9]*) e=0;; esac
        if [ -n "$why" ] && [ "$e" -ge 3 ]; then
            excused=1; echo "rollback: this boot counts ($why, but the third excused boot in a row was the last)"
        elif [ -n "$why" ]; then
            excused=1
            echo $((e + 1)) > $ROLLBACK/excused.new && mv -f $ROLLBACK/excused.new $ROLLBACK/excused
            n=$(cat $ROLLBACK/boots 2>/dev/null); case "$n" in ''|*[!0-9]*) n=1;; esac
            [ "$n" -le 0 ] || { echo $((n - 1)) > $ROLLBACK/boots.new && mv -f $ROLLBACK/boots.new $ROLLBACK/boots; sync; }
            echo "rollback: this boot does not count ($why)"
        fi
    fi
    found=
    while read -r _ l r st _; do
        case "$st:${l#*:}" in 01:65C5|01:413C|01:7100|01:7101|01:7103) case $r in 0100007F:*) ;; *) found=1; break;; esac;; esac
    done < /proc/net/tcp
    [ -n "$found" ] || return 0
    reached=1
    echo 0 > $ROLLBACK/boots.new && mv -f $ROLLBACK/boots.new $ROLLBACK/boots
    rm -f $ROLLBACK/excused
    [ -z "$v" ] || grep -qxF "$v" $ROLLBACK/reached 2>/dev/null ||
        { { tail -n 7 $ROLLBACK/reached 2>/dev/null; echo "$v"; } > $ROLLBACK/reached.new && mv -f $ROLLBACK/reached.new $ROLLBACK/reached; }
    sync
    echo "rollback: reached from the network, boot count 0 (${v:-factory})"
}

# Wi-Fi motion (device.conf KMOD): our kernel module hooks the Wi-Fi driver's receive path for the level of every frame
# from the access point (src/kmod/).  Loaded only once Wi-Fi motion is switched on (wifi_motion=on in hassmic's
# state/config; field 13 of the state/settings of older versions; hassmic waits for /proc/<module> meanwhile), so while it is off - the default - no kernel code is touched; and
# only with the link up, so that a driver that is a module itself (donut's) is there to be hooked.  It cannot be
# unloaded: it stays until the next reboot.  A failed load is not tried again until then.
# state/config, the daemon's settings, read in place: only on/off and whole numbers come of it.  Never through a link,
# nor from anything but a plain file (a FIFO would hold the loop reading it): /dev/null then
cfg() { local c=/data/local/hassmic/state/config; if [ -f $c ] && [ ! -L $c ]; then echo $c; else echo /dev/null; fi; }
# A load that never came back (the kernel fell in it: an oops, a panic and the reboot) is not tried at every boot after
# it, which on an Echo without a USB connector (laser) would be a boot loop: KMOD_TRY is written to the flash before
# insmod and removed once insmod returned, whatever it said.  Found at a look: the last try fell; not tried again
# until Wi-Fi motion is switched off (the mark goes) and on again.  Off and on within a second falls between two looks
# (the Echo 4, 2026-11-27): hassmic writes state/wifi-motion-on when a person switches it on (never at its start), and
# a note newer than the mark is that word too.
KMOD_TRY=/data/local/hassmic/kmod-try; KMOD_ON=/data/local/hassmic/state/wifi-motion-on; KMOD_SAID=
kmod() {
    [ -n "$KMOD" ] && [ -f $D/$KMOD ] || return 0
    grep -q "^${KMOD%.ko} " /proc/modules && return 0
    if [ -f /data/local/hassmic/state/config ]; then
        grep -qx 'wifi_motion=on' $(cfg) || { rm -f $KMOD_TRY; KMOD_SAID=; return 0; }
    else
        local o=/data/local/hassmic/state/settings
        [ -f $o ] && [ ! -L $o ] && set -- $(cat $o 2>/dev/null)
        [ "${13}" = 1 ] || { rm -f $KMOD_TRY; KMOD_SAID=; return 0; }
    fi
    [ -e $KMOD_TRY ] && [ -f $KMOD_ON ] && [ ! -L $KMOD_ON ] && [ $KMOD_ON -nt $KMOD_TRY ] && { rm -f $KMOD_TRY; KMOD_SAID=; echo "kmod: Wi-Fi motion switched on again: $KMOD tried once more"; }
    if [ -e $KMOD_TRY ]; then
        [ -n "$KMOD_SAID" ] || echo "kmod: the last load of $KMOD never came back (the kernel fell in it?): not tried again until Wi-Fi motion is switched off and on"
        KMOD_SAID=1; return 0
    fi
    # no mark, no load: without it a load the kernel fell in would be tried at every boot
    { echo "$KMOD" > $KMOD_TRY && sync; } || { echo "kmod: $KMOD not loaded, its mark ($KMOD_TRY) could not be written"; KMOD=; return 0; }
    if out=$(insmod $D/$KMOD $KMOD_ARGS 2>&1); then echo "kmod: $KMOD loaded (Wi-Fi motion switched on)"
    else echo "kmod: $KMOD not loaded, not tried again until reboot: $out"; KMOD=; fi
    rm -f $KMOD_TRY
}

# The time from Home Assistant (src/hassmic/clock.c): hassmic, which may not set the clock, leaves "<epoch> <its
# CLOCK_BOOTTIME when that was the time>" in state/clock, the latter as /proc/uptime words it (that clock).  What has
# passed since is added, the clock set, and the RTC, so that the next boot starts close.  hassmic takes the time only from
# Home Assistant's keyed link; here only a time from 2026 on counts, and only a fresh one (a file from before a reboot
# speaks of another boot's clock).  mksh's numbers end at 2^31 on these Echos (2038 for the time, 248 days of uptime
# in centiseconds): so seconds and centiseconds apart, and nothing larger is formed.
# A third word "ntp": an NTP server's time (src/hassmic/sntp.c, the owner's setting "Time from the internet"), taken
# only while the clock is not Home Assistant's since boot (hassmic.clock.from says whose it is; hassmic asks no NTP
# server then either: Home Assistant's time comes over its keyed link, NTP's over anything on the path).
WIFI=/data/local/hassmic/wifi                   # scripts/device/wifi.sh's answers and lock
# A request or file of the daemon's (state/NAME) taken into root's own folder before root looks at it: a rename moves a
# link as a link, and there nothing can swap it between the look and the read (no link, no FIFO that would hold this
# loop), and a newer one hassmic writes meanwhile is not deleted with it.  Only a plain file with one name: /data has
# no protected_hardlinks (no model's init.rc sets it), so the daemon could hard-link a file of root's into state/, and
# that is a plain file too.  Prints where it is now; false when there is none.  The caller removes it.
TAKEN=/data/local/hassmic/taken
take() {
    local t=$TAKEN.$1
    [ -e /data/local/hassmic/state/$1 ] || [ -L /data/local/hassmic/state/$1 ] || return 1
    rm -rf $t; mv -f /data/local/hassmic/state/$1 $t 2>/dev/null || return 1      # rm -rf: never follows a link
    if [ -f $t ] && [ ! -L $t ] && set -- $(ls -ld $t 2>/dev/null) && [ "$2" = 1 ]; then echo $t; return 0; fi
    rm -rf $t; return 1
}
clock_set() {
    local t= at= src= up now was d a first ds c who
    c=$(take clock) || return 0
    read -r t at src < $c; rm -f $c
    read -r up _ < /proc/uptime
    case "$t" in ''|*[!0-9]*) t=x;; esac
    case "$at" in [0-9]*.[0-9][0-9]) case "${at%.*}${at#*.}" in *[!0-9]*) t=x;; esac;; *) t=x;; esac
    case "$src" in '') who="Home Assistant" src=ha;; ntp) who="the internet (NTP)";; *) t=x;; esac
    [ "$t" = x ] && { echo "clock: state/clock not understood, ignored"; return; }
    if [ $src = ntp ] && [ "$(getprop hassmic.clock.from)" = ha ]; then echo "clock: Home Assistant's time stands, NTP's ignored"; return; fi
    if [ ${#t} -ne 10 ] || [ $t -lt 1767225600 ]; then echo "clock: $t is not a time of ours, ignored"; return; fi
    ds=$(( ${up%.*} - ${at%.*} ))                   # whole seconds since hassmic had the time
    if [ ${#at} -gt 12 ] || [ $ds -lt 0 ] || [ $ds -gt 600 ]; then echo "clock: the time from $who is stale, ignored"; return; fi
    now=$(( t + (ds * 100 + 1${up#*.} - 1${at#*.} + 50) / 100 )) was=$(date +%s)     # 1xx: centiseconds without octal
    if ! date -u @$now > /dev/null 2>&1 || [ $(( $(date +%s) - now )) -gt 2 ]; then echo "clock: could not be set"; return; fi
    hwclock -w -u 2>/dev/null
    first=; [ "$(getprop hassmic.clock.synced)" = 1 ] || first=1
    setprop hassmic.clock.from $src                 # before .synced: hassmic reads "synced" first, then whose
    setprop hassmic.clock.synced 1
    d=$((now - was)); a=behind; [ $d -lt 0 ] && { d=$((-d)); a=ahead; }
    echo "clock: set from $who, $d s $a${first:+ (times in this log are UTC from here on, seconds since boot before)}"
}

# Home Assistant's time zone (src/hassmic/clock.c, tz.c): state/timezone holds a zone name of this Echo's time zone
# data, or a POSIX TZ string where none has Home Assistant's rule (bionic takes either).  The property is what native
# code reads; where Android's framework runs (Echo Show), its alarm service is told too (IAlarmManager.setTimeZone,
# transaction 3 on Android 7 to 9): it sets the same property and tells the Java side, which takes names only.  A rule
# (no zone of the Echo's data has Home Assistant's) is right for native code only: Java reads the property at boot and
# makes it GMT, so an Echo Show's screen shows GMT then.  The log stays in UTC.
# state/ is the daemon's: the file is taken first (take).  The binder calls are bounded: a stuck system_server must not
# stop the firewall check that runs after this.
tz_set() {
    local z= t f
    f=$(take timezone) || return 0
    z=$(dd if=$f bs=92 count=1 2>/dev/null); rm -f $f   # bounded: the daemon wrote it (Dot 3 toybox head has no -c)
    # a zone name (Europe/Berlin, Etc/GMT+3) or a POSIX rule (CET-1CEST,M3.5.0,M10.5.0/3, <+03>-3, IST-5:30), never
    # a path: bionic reads the property in every process (tzcode takes ":<file>")
    case "$z" in
    [A-Za-z]*|\<*) ;;
    *) z=;;
    esac
    case "$z" in ''|*..*|*//*|*/|*[!A-Za-z0-9\<\>+,./:_-]*) z=;; esac
    case "$z" in
    *,*) case "${z%%,*}" in */*) z=;; esac;;          # a rule: "/" only in its rules, after the first ","
    */*) case "$z" in *[:\<\>.,]*) z=;; esac;;        # a name: no ":" (UTC:/etc/x), "<", ">", "."
    esac
    [ -n "$z" ] || { echo "time zone: state/timezone not understood, ignored"; return; }
    [ ${#z} -le 91 ] || { echo "time zone: state/timezone too long, ignored"; return; }
    [ "$z" = "$(getprop persist.sys.timezone)" ] && return
    case "$z" in
    *,*|*\<*|*:*) ;;                                  # a rule ("M10.5.0/3" has a slash too): Java would make it GMT
    [A-Za-z]*/*)
        t=; command -v timeout > /dev/null && t="timeout 5"
        command -v service > /dev/null && $t service check alarm 2>/dev/null | grep -q ': found' &&
            $t service call alarm 3 s16 "$z" > /dev/null 2>&1;;
    esac
    # the alarm service set it already where it runs; everywhere else (and if that call failed) it is set here
    [ "$z" = "$(getprop persist.sys.timezone)" ] || setprop persist.sys.timezone "$z"
    echo "time zone: $z, from Home Assistant"
}

# mDNS through the stock avahi-daemon, from the service file hassmic prints (satellite start, below).  The init-started
# avahi runs in its own SELinux domain, which may not read /data/misc/avahi/services (avc denied), and magiskpolicy
# cannot parse a rule for a type with a hyphen ("avahi-daemon").  So it runs from here, in our domain.
# Host name = the ESPHome node name, as on a real ESPHome device.  Stock avahi calls every Echo "linux" (a second one
# "linux-2"), and Home Assistant showed that next to the name.  [server] is the stock file's first section, so host-name
# lands in it.
# Also a restart when hassmic asks (state/mdns, src/hassmic/netaddr.c: a new address, or Home Assistant missing while
# the Echo is set up).  The old daemon says goodbye to its records when it ends, and has to be gone before the new one
# starts: two at once see each other's host name and the new one renames itself.  The new one announces a few seconds
# after the goodbye, so Home Assistant sees the service go and come back and looks at where it is now.
AVAHI_SVC=/data/misc/avahi/services/hassmic.service
# >>> avahi (tests/unit/avahi_test.py runs this block)
# avahi_conf <stock conf> <node>: stock's file with ours in it.
# enable-dbus=warn: on the Echo Show D-Bus runs but its policy keeps org.freedesktop.Avahi from root, and avahi with
# D-Bus required exits ("Failed to acquire D-Bus name"): no mDNS at all (2026-10-13).  hassmic only needs the service
# file, which avahi announces without D-Bus; where D-Bus works (the Dots) it is used as before.
# IPv4 only (issue #386): every stock file has use-ipv6=yes, and after a reboot avahi announced the Echo 8 to 16 s
# before DHCP gave it IPv4, with a SLAAC address (a ULA) as its only routable one.  Home Assistant's zeroconf takes
# the first address that is not link-local, and ESPHome's flow writes it as the host of an entry that is not
# connected: the Echo stayed unavailable, as nothing of ours listens on IPv6 (and ip6tables drops it).  So no
# announcement before IPv4 is up (use-ipv6), and no AAAA records over IPv4 either (publish-aaaa-on-ipv4), which still
# listed the ULA beside the IPv4 address.  Both keys known to every model's avahi (0.6.31; an unknown key stops it).
# An entry that holds the IPv6 address already takes the IPv4 one at the next announcement (netaddr.c restarts avahi
# while Home Assistant is missing).  Keys of ours dropped from stock's, wherever an owner put them by hand.
avahi_conf() {
    local l
    echo "[server]"; echo "host-name=$2"; echo "enable-dbus=warn"; echo "use-ipv6=no"
    while IFS= read -r l || [ -n "$l" ]; do
        case "$l" in
        '[server]'|host-name=*|enable-dbus=*|use-ipv6=*|publish-aaaa-on-ipv4=*) ;;
        '[publish]') echo "$l"; echo "publish-aaaa-on-ipv4=no";;
        *) echo "$l";;
        esac
    done < "$1"
}
# <<< avahi
avahi_start() {
    local conf=/system/etc/avahi-daemon.conf node i=0
    node=$(sed -n 's|^ *<name>\([a-z0-9-]*\)</name>$|\1|p' $AVAHI_SVC 2>/dev/null)
    if [ -n "$node" ]; then
        avahi_conf $conf $node > /data/misc/avahi/avahi-daemon.conf
        conf=/data/misc/avahi/avahi-daemon.conf
    fi
    stop avahi-daemon; pkill avahi-daemon
    while [ $i -lt 5 ] && pidof avahi-daemon > /dev/null; do sleep 1; i=$((i + 1)); done
    sleep 2
    # --no-proc-title: avahi rewrites its argv/environment memory for the title ("avahi-daemon: running [...]"), and
    # started without a terminal on the Echo Show it died two seconds in, its parent shell with it (2026-10-13)
    avahi-daemon -f $conf --no-drop-root --no-proc-title > /dev/null 2>&1 &
}

# >>> kiosk (tests/unit/kiosk_test.py runs this block)
# Kiosk Satellite (device.conf KIOSK_PACKAGE, docs/kiosk-satellite.md), an app of the user's choice on the screen.  It has
# no HOME category (hassmic-home is the home screen), so nothing else opens it, and nothing brings it back when it ends.
# Runtime permissions and app ops it would otherwise ask a person for on a screen with no one at it.  Android's "unknown
# permission" for those a release lacks is ignored.  Idempotent, a few hundred ms.
KIOSK_APP=/data/local/hassmic/kiosk-app         # exists while the app is installed: the page's answer, as adb-open
kiosk_grants() {
    for p in READ_EXTERNAL_STORAGE WRITE_EXTERNAL_STORAGE ACCESS_COARSE_LOCATION ACCESS_FINE_LOCATION; do
        pm grant $KIOSK_PACKAGE android.permission.$p > /dev/null 2>&1
    done
    for o in SYSTEM_ALERT_WINDOW WRITE_SETTINGS GET_USAGE_STATS REQUEST_INSTALL_PACKAGES; do
        appops set $KIOSK_PACKAGE $o allow > /dev/null 2>&1
    done
    dumpsys deviceidle whitelist +$KIOSK_PACKAGE > /dev/null 2>&1       # no doze: the dashboard and its ESPHome server stay up
    dpm set-active-admin $KIOSK_PACKAGE/.KioskAdminReceiver > /dev/null 2>&1   # device admin: it turns the screen off (force-lock)
    kiosk_perm RECORD_AUDIO kiosk_mic
    kiosk_perm CAMERA kiosk_camera
}
# Microphone and camera follow their settings (settings page, default off; state/config has name=on or off).  hassmic
# is the satellite and keeps its own capture either way; an app plugin that talks (a doorbell's two-way talk) needs a
# recorder of its own.  Athena, 2026-10-26: the audio HAL lets the app record beside hassmic's VOICE_RECOGNITION, but only
# a recorder on the VOICE_COMMUNICATION source (its own pipeline, with echo cancellation) gets audio; VOICE_RECOGNITION and
# CAMCORDER opened and delivered nothing.  Revoking a permission that was granted ends the app's process: kiosk_tick
# opens it again.
kiosk_on() { grep -qx "$1=on" $(cfg) 2>/dev/null; }
kiosk_perm() {
    if kiosk_on $2; then
        pm grant $KIOSK_PACKAGE android.permission.$1 > /dev/null 2>&1
        appops set $KIOSK_PACKAGE $1 allow > /dev/null 2>&1
    else
        pm revoke $KIOSK_PACKAGE android.permission.$1 > /dev/null 2>&1
        appops set $KIOSK_PACKAGE $1 deny > /dev/null 2>&1
    fi
}
kiosk_perms_now() { for s in kiosk_mic kiosk_camera; do if kiosk_on $s; then echo $s=on; else echo $s=off; fi; done; }
kiosk_perm_sync() {
    [ -n "$KIOSK_PACKAGE" ] || return 0
    last=$(kiosk_perms_now)                 # kiosk_grants applies it when it sees the app
    while sleep 2; do
        [ "$(getprop sys.boot_completed)" = 1 ] || continue
        now=$(kiosk_perms_now)
        [ "$now" = "$last" ] && continue
        last=$now
        [ -f $KIOSK_APP ] || continue
        kiosk_perm RECORD_AUDIO kiosk_mic
        kiosk_perm CAMERA kiosk_camera
        echo "kiosk satellite:" $now
    done
}
# The update helper: the app hands out a script on its content provider that starts a process with its own code and a
# token, through which it installs its updates without a dialog.  Its own instructions have it piped into sh from adb
# after every boot.  Here as the shell user (what adb is on a locked device: pm install is allowed to it) with inet, which
# its listening socket needs, never as root.  That is the shell user's power in the app's hands, whatever the settings
# above say: docs/SECURITY.md.  Idempotent ("already running"), so it is asked again: an update of the app ends the helper.
# Not waited for: its pipe ends only when the provider and every child are done with it, and kiosk_tick also keeps the
# rotation and the app on screen.  A session of its own, so that one left over from the last round goes with all its
# children (setsid from a background job execs, so $! is the group; checked on a Show 5): kill of a shell alone left them.
KIOSK_PID=$KIOSK_APP.asking                     # root's, kept over a restart of this loop; a pid is checked before it is killed
KIOSK_SAID=$KIOSK_APP.said                      # appears when the round is over: renamed, never half written
kiosk_stale() {
    p=$(cat $KIOSK_PID 2> /dev/null)
    [ -n "$p" ] && grep -q update-helper/start /proc/$p/cmdline 2> /dev/null || return 0
    kill -9 -$p 2> /dev/null; echo "kiosk update helper: no answer, asked again"
}
kiosk_ask_helper() {
    kiosk_stale
    setsid sh -c "$D/runas shell shell,log,inet sh -c 'content read --uri content://$KIOSK_PACKAGE.update-helper/start | sh' > $KIOSK_SAID.new 2>&1; mv $KIOSK_SAID.new $KIOSK_SAID" < /dev/null > /dev/null 2>&1 &
    echo $! > $KIOSK_PID        # lost in a crash just here: the next round runs beside it and hears "already running"
}
kiosk_helper_said() {
    [ -f $KIOSK_SAID ] || return 0
    out=$(cat $KIOSK_SAID); rm -f $KIOSK_SAID
    case "$out" in
    "") ;;
    *"update helper started."*) echo "kiosk update helper: started";;
    *"already running."*) ;;
    *) echo "kiosk update helper: $(echo "$out" | tail -1)";;
    esac
}
# The app is gone, so its helper goes too: that is the shell user's power for code that is no longer on the Echo.  Android's
# uninstall ends only the processes it started for the app's uid, not one of ours as shell: on a Show 5 it was still up
# after one (2026-11-03).  By its name (`ks-update-helper-<uid>`) in the command line: the Show 5's toybox pkill has no -f.
# One grep for all of /proc, once per uninstall.  Its folder and log in /data/local/tmp go too: empty there, but named by
# the uid, which a reinstall changes, so each reinstall left a pair behind.
kiosk_helper_end() {
    for f in $(grep -l ks-update-helper- /proc/[0-9]*/cmdline 2> /dev/null); do
        f=${f#/proc/}; kill -9 ${f%/cmdline} 2> /dev/null
    done
    rm -rf /data/local/tmp/ks-update-helper-*
}
# One look, every 10 s, without Java (a pm per round would be a whole runtime): the folder of the app's APK says it is
# there, and is another one after an install or update (the same uid can come back), so grants never wait for a boot.  Where our
# home screen is what shows, the app has ended (setting switched off, crash, its own update) or never opened: no check for
# its process, which can be up without a screen.  dumpsys: 20 ms on a Show 5.  Half a minute for it to come up, a minute
# between tries while it does not stay, so an app that cannot start does not fill the log.
# The app's own adaptive brightness (on by default) writes screen_brightness from the light sensor every few seconds, and
# set Android's mode back to manual 3 s after root set it to adaptive (checkers, 2026-11-07): the Echo's brightness
# settings (backlight below, issue #126) could not hold.  So it goes off, as a person would switch it in the app.  The
# app reads its preferences only at its start, so it is stopped first, and opened again as ever (kiosk_tick, the screen
# UI).  Off, it left the brightness alone (watched a minute; its "default brightness" was never written).  The file is
# the app's, in a folder the app writes: looked at and written as the app's own user (runas), so a link or a FIFO put
# there reaches only what the app could anyway, and in place (cat >), so it keeps its SELinux label.  A file without the
# key (a new install, before the app changed it) gets it; one not ending in </map> (being written) waits for the next
# tick.  Each tick, a fork and a grep: switched on again in the app, it goes off again.
KIOSK_ADAPTIVE='    <boolean name="flutter.ks.screen.adaptive_brightness" value="false" />'
# As the app's user: check | write.  The verdict on stdout (done, todo, wait, written), never by exit code: runas's own
# failures exit 1 too.  Android takes a .bak beside the file as the real one at the app's start (one left by a write
# the app did not finish), so it goes once the file itself is whole.
kiosk_prefs() {
    $D/runas "$1" "$1" sh -c '
        p=/data/data/$0/shared_prefs/FlutterSharedPreferences.xml
        [ -f "$p" ] && [ "$(tail -n 1 "$p")" = "</map>" ] || { echo wait; exit 0; }
        grep -qxF "$1" "$p" && [ ! -e "$p.bak" ] && { echo done; exit 0; }
        [ "$2" = write ] || { echo todo; exit 0; }
        { grep -vx "</map>" "$p" | grep -v "name=\"flutter.ks.screen.adaptive_brightness\""; echo "$1"; echo "</map>"; } > "$p.hm" &&
            cat "$p.hm" > "$p" && rm -f "$p.bak" && echo written; rm -f "$p.hm"' $KIOSK_PACKAGE "$KIOSK_ADAPTIVE" $2 2>/dev/null
}
kiosk_brightness() {      # (a write that failed is not tried again for this install: each try stops the app)
    local u
    [ "$kiosk_bfail" = "$kiosk_seen" ] && return 0
    u=$(echo $(stat -c %U /data/data/$KIOSK_PACKAGE 2>/dev/null))       # (toybox pads it: " u0_a154")
    case "$u" in *[!a-z0-9_]*|'') return 0;; u[0-9]*_a[0-9]*) ;; *) return 0;; esac     # an app's user, nothing else
    case "$(kiosk_prefs "$u" check)" in
    todo) ;;
    "") echo "kiosk satellite: its adaptive brightness could not be looked at (as $u)"; kiosk_bfail=$kiosk_seen; return 0;;
    *) return 0;;
    esac
    am force-stop $KIOSK_PACKAGE > /dev/null 2>&1
    if [ "$(kiosk_prefs "$u" write)" = written ]; then echo "kiosk satellite: its own adaptive brightness switched off (the Echo's brightness settings set the screen)"
    else echo "kiosk satellite: its adaptive brightness could not be switched off"; kiosk_bfail=$kiosk_seen; fi
}
kiosk_seen= kiosk_bfail= kiosk_wait=0 kiosk_failing= kiosk_ask=0 kiosk_norot= kiosk_pm=0
kiosk_tick() {
    [ "$(getprop sys.boot_completed)" = 1 ] || return 0
    k=$(ls -d /data/app/$KIOSK_PACKAGE-* 2>/dev/null)
    if [ -z "$k" ]; then
        kiosk_stale > /dev/null
        [ -f $KIOSK_APP ] && { kiosk_helper_end; echo "kiosk satellite: uninstalled"; }
        rm -f $KIOSK_APP $KIOSK_PID $KIOSK_SAID $KIOSK_SAID.new; kiosk_seen=
        return 0
    fi
    [ -f $KIOSK_APP ] || : > $KIOSK_APP
    if [ "$k" != "$kiosk_seen" ]; then
        # the folder may come first, and grants before the package manager knows the app would fail and not come back
        # (a leftover folder never comes right: pm is a whole runtime, so once a minute)
        if [ $kiosk_pm -gt 0 ]; then kiosk_pm=$((kiosk_pm - 1))
        elif pm path $KIOSK_PACKAGE > /dev/null 2>&1; then kiosk_seen=$k; kiosk_grants; kiosk_ask=0
        else kiosk_pm=5; fi
    fi
    kiosk_helper_said
    [ -n "$BACKLIGHT" ] && [ -n "$kiosk_seen" ] && kiosk_brightness
    # The app writes accelerometer_rotation=1, user_rotation=0 about 5 s after it opens.  With no sensor Android keeps the
    # rotation it has, until something makes it look again: after a reinstall the Show 5 went to portrait, band across
    # the middle (2026-11-01).  So on the rotation itself, not the settings the app keeps writing; settings is Java, only then.
    if [ -n "$KIOSK_ROTATION" ]; then
        case "$(dumpsys window policy 2>/dev/null | grep mCurrentRotation)" in
        *"mCurrentRotation=$KIOSK_ROTATION"*) ;;
        "") [ -n "$kiosk_norot" ] || echo "kiosk satellite: dumpsys names no rotation here, landscape not watched"; kiosk_norot=1;;
        *)  settings put system accelerometer_rotation 0
            settings put system user_rotation $KIOSK_ROTATION
            echo "kiosk satellite: back to landscape";;
        esac
    fi
    # hassmic names an empty file state/screen-ui.<its pid> while its screen UI (screen.c, the Echo Show's own screen)
    # is meant to run, restarts included, and the UI opens the app itself: it is that UI's home app unless another was
    # chosen there, and the UI knows when its own screen was asked for (the face, the music, the drawer).  Opened here
    # as well, the app would cover them within 10 s.  The pid comes from the name (a glob: the folder listed), never from
    # opening a file the daemon could swap; a name of more than digits is none (statefile.c's temp file beside it)
    ui=
    for f in /data/local/hassmic/state/screen-ui.*; do
        n=${f##*/screen-ui.}; case "$n" in ''|*[!0-9]*) ;; *) ui=$n;; esac
    done
    comm=; [ -n "$ui" ] && read -r comm < /proc/$ui/comm 2>/dev/null
    if [ -n "$ui" ] && [ -d /proc/$ui ] && case "$comm" in hassmic*) true;; *) false;; esac; then   # (a pid of a hassmic
                                                    # that died, taken by another process since: no UI's)
        kiosk_failing= kiosk_wait=0
    elif [ $kiosk_wait -gt 0 ]; then
        kiosk_wait=$((kiosk_wait - 1))
    else
        case "$(dumpsys activity activities 2>/dev/null | grep mResumedActivity)" in
        *" org.hassmic.home/"*)
            if $D/runas shell shell sh -c "monkey -p $KIOSK_PACKAGE -c android.intent.category.LAUNCHER 1" > /dev/null 2>&1
            then [ -n "$kiosk_failing" ] || echo "kiosk satellite: opened"
            else [ -n "$kiosk_failing" ] || echo "kiosk satellite: could not be opened"; fi
            if [ -n "$kiosk_failing" ]; then kiosk_wait=5; else kiosk_wait=2; fi       # ticks skipped; its start takes 15-30 s
            kiosk_failing=1;;
        *) kiosk_failing=;;
        esac
    fi
    if [ $kiosk_ask -le 0 ]; then kiosk_ask=30; kiosk_ask_helper; else kiosk_ask=$((kiosk_ask - 1)); fi
}
kiosk_helper() {
    [ -n "$KIOSK_PACKAGE" ] || return 0
    while :; do kiosk_tick; sleep 10; done
}
# <<< kiosk

# >>> backlight (tests/unit/backlight_test.py runs this block)
# The Echo Show's backlight (device.conf BACKLIGHT; settings.c backlight_auto, issue #126) as stock's Display settings
# set it, which are Android's own (KnightSettings: "Adaptive brightness" = screen_brightness_mode, its slider
# screen_brightness, or with adaptive on screen_auto_brightness_adj): from state/config, screen_brightness_auto on/off,
# screen_brightness in percent of 255, screen_brightness_adjust -100..100.  Adaptive runs Amazon's lux curve
# (framework-res config_autoBrightnessLevels, cronos: setting 4 of 255 under 5 lux, 74 at 20, 155 at 30, 230 from 100),
# which the adjustment bends as stock's slider does (-1..1, gamma up to 7: +1 makes 4 about 141).  Off by default, at
# 47 % = 120, what every Show ran at before (device.conf).  A key's value from before it was first set here goes into
# alexa-settings, as alexa-off.sh does, so alexa-on.sh puts stock's back.  Kiosk Satellite's own adaptive brightness is
# switched off (kiosk_brightness above).  Changed by anything else (an app, a person with adb), the brightness is set
# again, but three times at most until the settings change: never a fight with something that keeps writing it.
# settings is Java (~2 s a call on a Show 5): SettingsProvider's file first, and only it each round.
bl_get() {      # name default min max: state/config's whole number, within min..max; the default where there is none
    local v
    v=$(grep "^$1=" $(cfg) 2>/dev/null | tail -n 1); v=${v#*=}      # (checkers' toybox: -1 is all)
    case "$v" in ''|-|*[!0-9-]*|?*-*|?????*) v=$2;; esac      # (the daemon's file: digits only, 4 at most)
    [ "$v" -lt $3 ] && v=$3; [ "$v" -gt $4 ] && v=$4
    echo $v
}
bl_now() {
    if grep -qx screen_brightness_auto=on $(cfg) 2>/dev/null; then echo 1; else echo 0; fi
    bl_get screen_brightness 47 1 100; bl_get screen_brightness_adjust 0 -100 100
}
bl_put() {
    local was
    grep -qF "name=\"$1\" value=\"$2\"" /data/system/users/0/settings_system.xml 2>/dev/null && return 0
    # nothing back is a failed call (Java under load), not "unset": noted as null, alexa-on.sh would delete stock's value
    was=$(settings get system $1 2>/dev/null | tr -d '\r')
    [ -n "$was" ] || { [ -n "$bl_failing" ] || echo "backlight: $1 could not be read"; return 1; }
    [ "$was" = "$2" ] && return 0
    grep -q "^system $1 " /data/local/hassmic/alexa-settings 2>/dev/null || echo "system $1 $was" >> /data/local/hassmic/alexa-settings
    settings put system $1 "$2" > /dev/null 2>&1 || { [ -n "$bl_failing" ] || echo "backlight: $1 could not be set"; return 1; }
}
bl_adj() { local a=${1#-}; a=$((a / 100)).$((a % 100 / 10))$((a % 10)); [ $1 -lt 0 ] && a=-$a; echo $a; }     # -100..100: -1.00..1.00
bl_ok() {       # bl_now's three: Android's settings have them already (SettingsProvider's file; none to read: say yes)
    local x=/data/system/users/0/settings_system.xml
    [ -r $x ] || return 0
    if [ $1 = 1 ]; then grep -qF 'name="screen_brightness_mode" value="1"' $x && grep -qF "name=\"screen_auto_brightness_adj\" value=\"$(bl_adj $3)\"" $x
    else grep -qF 'name="screen_brightness_mode" value="0"' $x && grep -qF "name=\"screen_brightness\" value=\"$((($2 * 255 + 50) / 100))\"" $x; fi
}
backlight_set() {       # bl_now's three; fails when a setting did not take (the loop tries again)
    if [ $1 = 1 ]; then bl_put screen_auto_brightness_adj $(bl_adj $3) && bl_put screen_brightness_mode 1
    else bl_put screen_brightness_mode 0 && bl_put screen_brightness $((($2 * 255 + 50) / 100)); fi
}
# Adaptive colour (device.conf ADAPTIVE_COLOUR: athena; settings.c adaptive_colour, issue #162): stock's Display settings'
# "Adaptive Color", which warms the screen's white with the room's light, yellow at night.  KnightSettings sets it through
# AmbientDisplayManager, i.e. the binder service ambientdisplayinfo (com.amazon.android.display.IAmbientDispayService in
# athena's boot-fosframework.vdex: TRANSACTION_setAmbientToggle = 1, a boolean in and an int back,
# TRANSACTION_getAmbientToggle = 2, a boolean back), which fosservices' AmazonLedBrightnessControllerService answers
# over the picture quality HAL and keeps across a reboot (checkAmbientPersistentValue; issue #162's reporter saw it
# stay off).  Off unless state/config's last line says on.  Set when the setting changes and once at the start, not
# whenever it differs: that service switches it off itself while a video plays (mIVideoSessionListener, mWasAmbientOn)
# and back on after, and setting it back meanwhile would fight that.  Stock's value goes into alexa-settings ("service
# ambientdisplayinfo <0|1>"), for alexa-on.sh.  service is native: no Java call.
ac_want() {
    case "$(grep '^screen_adaptive_colour=' $(cfg) 2>/dev/null | tail -n 1)" in *=on) echo 1;; *) echo 0;; esac
}
ac_get() {      # 1 or 0; nothing when the call failed.  Its print: Result: Parcel(00000000 00000001   '........')
    case "$(service call ambientdisplayinfo 2 2>/dev/null)" in
    *"Parcel(00000000 00000001 "*) echo 1;; *"Parcel(00000000 00000000 "*) echo 0;;
    esac
}
ac_seen= ac_available= ac_left=0
ac_report() {     # transient readback, owned by root outside state/: hassmic may read it, but cannot invent success
    local f=/data/local/hassmic/adaptive-colour
    if [ -n "$1" ]; then
        [ "$(cat $f 2>/dev/null)" = "$1" ] || { echo "$1" > $f.tmp && mv -f $f.tmp $f; }
    else rm -f $f; fi
}
colour_tick() {     # a round of the backlight loop: 5 tries for a value, then left until the setting changes
    local want was w
    # An explicit page write retries even if the requested value stayed the same (failed set or external override).
    if [ -f /data/local/hassmic/state/adaptive-colour-request ]; then
        rm -f /data/local/hassmic/state/adaptive-colour-request
        ac_left=5
    fi
    want=$(ac_want)
    [ "$want" = "$ac_seen" ] || ac_seen=$want ac_left=5
    was=$(ac_get)
    [ -n "$was" ] && [ -z "$ac_available" ] && ac_left=5   # system_server can appear after the first five rounds
    ac_available=$was
    ac_report "$was"
    [ $ac_left -gt 0 ] || return 0
    w=off; [ $want = 1 ] && w=on
    if [ -n "$was" ] && [ "$was" != "$want" ]; then
        grep -q "^service ambientdisplayinfo " /data/local/hassmic/alexa-settings 2>/dev/null ||
            echo "service ambientdisplayinfo $was" >> /data/local/hassmic/alexa-settings
        service call ambientdisplayinfo 1 i32 $want > /dev/null 2>&1
        was=$(ac_get)
        ac_report "$was"
        [ "$was" = "$want" ] && echo "adaptive colour: $w"
    fi
    if [ "$was" = "$want" ]; then ac_left=0; return 0; fi
    ac_left=$((ac_left - 1))
    [ $ac_left = 0 ] && echo "adaptive colour: could not be switched $w (service ambientdisplayinfo), left until the setting changes"
}
backlight() {
    [ -n "$BACKLIGHT" ] && command -v settings > /dev/null || return 0
    until [ "$(getprop sys.boot_completed)" = 1 ]; do sleep 2; done
    # A failure is tried again in 2 s, said once a streak (settings down or refused would fill the log, a Java call a
    # round), and after 10 in a row every 30 s.  Set again after a change from elsewhere: 3 times, then left alone
    last= bl_failing= fails=0 drifts=0
    while :; do
        now=$(echo $(bl_now))
        if [ "$now" != "$last" ]; then drifts=0; fi
        if [ "$now" != "$last" ] || { [ $drifts -lt 3 ] && ! bl_ok $now; }; then
            if backlight_set $now; then          # (a set that failed is no drift: tried again as any failure)
                [ "$now" = "$last" ] && drifts=$((drifts + 1))
                set -- $now
                if [ "$now" = "$last" ]; then echo "backlight: changed elsewhere, set again$([ $drifts = 3 ] && echo "; left to it from now on, until the setting changes")"
                elif [ $1 = 1 ]; then echo "backlight: adaptive, adjusted $3"
                else echo "backlight: $2 %"; fi
                last=$now bl_failing= fails=0
            else
                bl_failing=1 fails=$((fails + 1))
            fi
        fi
        [ -n "$ADAPTIVE_COLOUR" ] && colour_tick
        if [ $fails -ge 10 ]; then sleep 30; else sleep 2; fi
    done
}
# <<< backlight

# wpa_supplicant's socket for the interface, else its global one, as wifi.sh's W(): a "reconfigure" takes the interface's
# socket away until wpa_supplicant restarts (Dot 2, 2026-10-07)
wpa() { if [ -S $WPA_SOCKETS/$WLAN ]; then wpa_cli -i $WLAN -p $WPA_SOCKETS "$@"; else wpa_cli -g@android:wpa_$WLAN IFNAME=$WLAN "$@"; fi 2>/dev/null; }

# Issue #90 (Echo 2, 2026-11-01): wifisvc rewrites every WPA2 entry to "WPA-PSK WPA-PSK-SHA256" at its start (the string
# is in libacehal_network_all.so, on the Dots too; seen on a Dot 2).  An AP that offers PSK-SHA256 as well (WPA2/WPA3
# mixed, PMF optional: scan flags [WPA2-PSK+SAE+PSK-SHA256-CCMP]) gets that AKM and the driver refuses every association
# ("Association request to the driver failed: err=22"): joined fine at setup, never online again after the first reboot.
# So after 30 s off the network (the fourth look, netwatch's first counts) such entries are cut back to the WPA-PSK that
# setup and wifi.sh saved, in memory only (wifisvc would write the file anew anyway), and the supplicant associates
# again.  `get_capability key_mgmt` cannot tell who needs this: no Dot's wpa_supplicant prints PSK-SHA256 there, though
# they all know it.  By wpa_state, not the address: dhcpcd -K keeps that over a lost link, and a wpa_supplicant restarted
# then reads SHA256 back from the file.  The wait spares a healthy link's way up a reassociation at every boot.  Only
# with wifisvc: Android's WifiService owns its networks.  During a switch the link is wifi.sh's.
psk_only() {
    local n fixed=
    [ -n "$WIFI_SERVICE" ] && [ ! -d $WIFI/lock ] || return 0
    wpa status | grep -q '^wpa_state=COMPLETED$' && { down=0; return 0; }
    down=$((down + 1))
    [ $down -ge 4 ] || return 0
    for n in $(wpa list_networks | sed -n 's/^\([0-9][0-9]*\)[[:space:]].*/\1/p'); do
        case " $(wpa get_network $n key_mgmt) " in
        *" WPA-PSK-SHA256 "*) wpa set_network $n key_mgmt WPA-PSK | grep -q OK && fixed="$fixed $n";;
        esac
    done
    [ -n "$fixed" ] || return 0
    wpa reassociate > /dev/null
    echo "netwatch: network$fixed cut back to WPA-PSK, associating again"
}

# Issue #289 (Dot 5, 2026-12-01, once in about six boots): wpa_supplicant on the network at boot+31 s, but wifisvc never
# started dhcpcd-wlan0 (init.svc.dhcpcd-wlan0 never set) and kept running, so netwatch's start of wifisvc never came: no
# IPv4 address 5 minutes on, only SLAAC's IPv6, Home Assistant locked out.  "start dhcpcd-wlan0" by hand: a lease within
# a second.  So after 30 s on the network (the fourth look in a row, as psk_only's) with no address and neither of
# init's dhcpcd services running, dhcpcd-wlan0 is started here.  It is what wifisvc starts at every boot, and a fixed
# address goes the same way from it (wifi.sh keep, once the address stopped wifisvc).  Not oneshot: it stays running,
# so this fires once per such link (once every 40 s should dhcpcd keep dying).  Only with wifisvc (the Dots: Android's
# framework runs its own DHCP); during a switch the link is wifi.sh's.  Called only while there is no address.
dhcp_nudge() {
    [ -n "$WIFI_SERVICE" ] && [ ! -d $WIFI/lock ] && [ "$(getprop init.svc.dhcpcd-$WLAN)" != running ] &&
        [ "$(getprop init.svc.dhcpcd-static)" != running ] && wpa status | grep -q '^wpa_state=COMPLETED$' || { nodhcp=0; return 0; }
    nodhcp=$((nodhcp + 1))
    [ $nodhcp = 4 ] || return 0
    start dhcpcd-$WLAN
    echo "netwatch: on the network 30 s without an address or a DHCP client, dhcpcd-$WLAN started"
}

# >>> linklost (tests/unit/linklost_test.py runs this block and netwatch)
# A lost link whose address stayed (Dot 5, 2026-12-31): dhcpcd -K keeps the address on the interface when the network
# goes (net.c net_online, psk_only above), and netwatch took an address for a link.  The Echo lost its access point,
# wpa_supplicant did not get it back, and for 23.5 hours nothing here acted or said so: no look without an address, so no
# wifisvc; psk_only had no entry to cut back, roam_look and hass_link leave a link that is not associated alone.  Its
# network was in reach all the time.  Only pulling the plug ended it.
# So with an address the link is asked too.  Six looks in a row (60 s, as without an address) off the network start
# wifisvc, and wpa_state goes into the log: which state it hangs in is not known yet.  True while the link is down: then
# a wifisvc that runs is left to work, netwatch stops it only on a link.  Tried on that Dot 5 (2027-01-01): after a
# "wpa_cli disconnect" still off after 150 s without this; with it wifisvc started and the Dot was back 5 s later, and 6 s
# later after an "ifconfig wlan0 down".  Not under wifi.sh's lock, only with wifisvc (Android's framework keeps its own
# link).  No answer from wpa_supplicant says nothing about the link, and wifisvc left running on a good one tears it down
# (above): then the interface's carrier tells, as net_online goes by (Dot 2, 2026-10-07: 0 off the network).
link_lost() {
    local st
    [ -n "$WIFI_SERVICE" ] && [ ! -d $WIFI/lock ] || { lost=0; return 1; }
    st=$(wpa status | sed -n 's/^wpa_state=//p')
    [ -n "$st" ] || [ "$(cat /sys/class/net/$WLAN/carrier 2>/dev/null)" != 1 ] || st=COMPLETED
    [ "$st" != COMPLETED ] || { lost=0; return 1; }
    lost=$((lost + 1))
    [ $lost -ge 6 ] && [ "$(getprop init.svc.$WIFI_SERVICE)" != running ] && [ "$(sh $D/wifi.sh saved 2>/dev/null)" != 0 ] || return 0
    start $WIFI_SERVICE
    echo "netwatch: off the network for 60 s, its address kept (wpa_state ${st:-unknown}), $WIFI_SERVICE started"
    lost=0
}
# <<< linklost

# >>> hasslink (tests/unit/hasslink_test.py runs this block)
# Issue #367 (two Dot 3s on one eero mesh node, 2026-12-12; patch and field run on 9 Dot 3s by the reporter): Home
# Assistant's link closed and the Echos stayed unreachable for 21 hours, no answer to ARP or ping from any host, while
# wpa_state stayed COMPLETED, the address was kept (dhcpcd -K), the node listed them as connected (-57 dBm) and
# broadcasts still arrived (the other Echos' arbitration rounds in boot.log; hassmic's mDNS re-announcements every 30
# min reached nobody).  Unicast between the access point and this client was stuck; a reboot, a fresh association,
# ended it at once.  Nothing here noticed: netwatch acts only without an address.
# So: once no Home Assistant link (ESPHome 26053 = 65C5, Wyoming 16700 = 413C, or ARGS' port, established, from
# another host: as reach_check reads them; such a link on a dead network is gone within ~25 to 60 s, main.c's keepalive
# and TCP_USER_TIMEOUT on every link it accepts, so one that stands is live) has been seen for 5 minutes, the Echo pings the gateway and the address Home Assistant last
# came from, then the hosts of up to three other TCP links (private ones only: root reaches nothing else,
# lockdown.sh).  One that ignores ping is asked by ARP (otatool arp): that it must answer, and the answer comes to this
# Echo alone, which is what the stuck link did not bring.  Without it an Echo whose Home Assistant is
# off, behind such a router, left the Wi-Fi once an hour for good.  No use here: an answer from the internet (it
# proves the same way, to the router and back, but an Echo nobody talks to has none), or /proc/net/arp (otatool.c).
# Nothing answers: wpa_cli disconnect, then reconnect (a new authentication and association, as at boot; dhcpcd keeps
# the address).  Anything answers: the Echo's own link works and a new association cannot help (Home Assistant
# restarting or gone, its host off): left alone.  Again after 10, 20, 40, then every 60 minutes while it lasts, so an
# Echo cut off joins again once an hour (a 2 to 4 s gap).  By the clock, not by looks: a look
# is 10 s plus the rest of netwatch's work (a roaming scan, am).  A look without the guards (no address, not
# associated: the rejoin's own gap included) puts the next check 5 minutes after the link is back, never sooner,
# and keeps the backoff: only a Home Assistant link resets it.  Only once set up (state/adopted), only where netwatch
# stops wifisvc (device.conf WIFI_SERVICE: Android's framework keeps its own link), not under wifi.sh's lock.
# A rejoin cut off between its disconnect and its reconnect (netwatch ended in the 2 s by a restart of the satellite,
# wpa_cli failing) would leave wpa_supplicant's "disconnected" flag set: it never joins by itself again, and dhcpcd
# keeps the address, so no other look sees it.  So the mark HL_JOIN stands from before the disconnect until a reconnect
# answered OK, and any later look, a new netwatch's too, sends reconnect while it stands (RECONNECT does nothing unless
# that flag is set, in every wpa_supplicant since 2.0).
HL_TCP=/proc/net/tcp HL_ROUTE=/proc/net/route HL_UPTIME=/proc/uptime HL_JOIN=/data/local/hassmic/wifi-rejoin
hl_due= hl_wait=600 hl_peer= hl_said=
# hassmic's port for Home Assistant as /proc/net/tcp writes it: ARGS' -p (main.c's getopt), else the protocol's own
hl_port() {
    local a p= n=
    for a in $ARGS; do
        if [ -n "$n" ]; then p=$a n=; continue; fi
        case $a in -p) n=1;; -p[0-9]*) p=${a#-p};; esac
    done
    case $p in ''|*[!0-9]*) case ${PROTO:-esphome} in wyoming) p=16700;; *) p=26053;; esac;; esac
    printf '%04X' $p
}
# /proc/net's little-endian hex address (0101A8C0) as a dotted quad (192.168.1.1)
hl_ip() { echo "$((16#${1:6:2})).$((16#${1:4:2})).$((16#${1:2:2})).$((16#${1:0:2}))"; }
hl_private() { case $1 in 10.*|192.168.*|169.254.*|172.1[6-9].*|172.2[0-9].*|172.3[01].*) return 0;; esac; return 1; }
hass_link() {
    local now l r st g p n=0 found= gw= others= asked= answered=
    now=$(cut -d. -f1 $HL_UPTIME)
    if [ -f $HL_JOIN ] && [ -n "$WIFI_SERVICE" ] && [ ! -d $WIFI/lock ]; then
        case "$(wpa reconnect)" in *OK*) rm -f $HL_JOIN; echo "netwatch: Wi-Fi told to join again (a rejoin was cut off)";; esac
    fi
    if ! { [ -n "$addr" ] && [ -n "$WIFI_SERVICE" ] && [ ! -d $WIFI/lock ] && [ -f /data/local/hassmic/state/adopted ] &&
        wpa status | grep -q '^wpa_state=COMPLETED$'; }; then
        [ -z "$hl_due" ] || [ $hl_due -ge $((now + 300)) ] || hl_due=$((now + 300))
        return 0
    fi
    p=$(hl_port)
    while read -r _ l r st _; do
        [ "$st" = 01 ] || continue
        case $r in 0100007F:*) continue;; esac
        case ${l#*:} in "$p"|65C5|413C) found=${r%:*}; break;; esac
        # the other links' hosts (Music Assistant streaming, a browser on the page, a Drop In peer), three at most:
        # asked too, so a link that still carries something is left alone.  Not taken as proof by themselves: a socket
        # stays ESTABLISHED for ~15 min of retransmissions on a dead link
        # private (the hex is little-endian: 10/8, 192.168/16, 169.254/16, 172.16/12) and not the Echo itself, before
        # they count, so links out to the internet take no place
        [ $n -lt 3 ] && [ "${r%:*}" != "${l%:*}" ] || continue
        case ${r%:*} in ??????0A|????A8C0|????FEA9|????1?AC) ;; *) continue;; esac
        case " $others " in *" ${r%:*} "*) ;; *) others="$others ${r%:*}" n=$((n + 1));; esac
    done < $HL_TCP
    if [ -n "$found" ]; then
        [ -n "$hl_said" ] && echo "netwatch: Home Assistant connected again"
        hl_peer=$(hl_ip $found) hl_due= hl_wait=600 hl_said=
        return 0
    fi
    [ -n "$hl_due" ] || hl_due=$((now + 300))
    [ $now -ge $hl_due ] || return 0
    hl_due=$((now + hl_wait)) hl_wait=$((hl_wait * 2)); [ $hl_wait -le 3600 ] || hl_wait=3600
    while read -r l r g _; do [ "$l" = "$WLAN" ] && [ "$r" = 00000000 ] && { gw=$(hl_ip $g); break; }; done < $HL_ROUTE
    for g in $gw $hl_peer $(for l in $others; do hl_ip $l; done); do
        hl_private $g || continue
        case " $asked " in *" $g "*) continue;; esac
        asked="$asked $g"
        { ping -c 2 -W 2 $g || $D/otatool arp $WLAN $g; } > /dev/null 2>&1 && { answered=$g; break; }
    done
    if [ -z "$asked" ]; then
        [ -n "$hl_said" ] || echo "netwatch: no Home Assistant for a while, and no address on the network to ask: left alone"
    elif [ -n "$answered" ]; then
        [ -n "$hl_said" ] || echo "netwatch: no Home Assistant for a while, but $answered answers: Wi-Fi left alone"
    else
        : > $HL_JOIN; wpa disconnect > /dev/null; sleep 2
        case "$(wpa reconnect)" in *OK*) rm -f $HL_JOIN;; esac
        echo "netwatch: no Home Assistant for a while and no answer from$asked: Wi-Fi joined again"
    fi
    hl_said=1
}
# <<< hasslink

# Roaming between the access points of one network (issue #234): scripts/device/roam.sh, roam_look below.  A copy
# without it (an update brought main.sh alone, never so far) does without
roam_look() { :; }
[ -f $D/roam.sh ] && . $D/roam.sh

# Android's framework, told things by broadcast (device.conf ANDROID_BROADCASTS, "action/extra=true|false" each, sent as
# booleans): what they set lives in system_server's memory only, so they go again whenever it is a new one (its pid,
# once boot completed).  Checkers: Amazon's WifiDiagsUtil (fosservices) tests the link against Amazon's captive portal
# hosts every few minutes; behind the egress lock that always fails, and it "bounces" the network: wpa_supplicant
# deauthenticates (reason 3, locally generated, the signal at -36 dBm) and joins again ~4 s later, every link to Home
# Assistant, Sendspin and the arbitration network dropped with it (2026-11-11: 14:37, 15:11, 15:14).  Its config
# receiver (registered with no permission) takes "val" for SET_ENABLENETBOUNCE and SET_ENABLEWIFIDIAGS; which a model
# sends is its device.conf's (athena's receiver has no SET_ENABLENETBOUNCE, so only the other).  What keeps
# both its bounce and NetWatchDog's Wi-Fi restart away is the persistent setting smartconn_status (ANDROID_SETTINGS);
# these stop the tests themselves besides: with mEnableWifiDiags false the handler's RUN_TEST_CONTINUOUSLY logs
# "doNothing" and does not schedule the next one (fosservices of checkers, cronos, crown, cupcake, athena).  Never
# TRIGGERNETRECOVERY: that one ends system_server (System.exit).
# A new system_server registers its receivers some seconds after it starts, and sys.boot_completed stays 1 when only
# the framework restarted: am says "Broadcast completed" with no receiver too, so a broadcast sent at once could be
# lost and the pid still counted as told.  Hence 3 rounds of netwatch (>= 30 s) after a pid is first seen: a margin
# picked, not measured (the receivers' registration after a framework restart has not been timed on any model); a
# broadcast lost anyway costs only the stop of the tests, the setting keeps the resets away.  am is a Java program
# (~2 s each, checkers) and could hang on a framework half up: 10 s at most, and the first failure ends the attempt, so
# netwatch waits 10 s at worst; the next attempt 6 rounds later, logged once per system_server (one that never takes
# them would otherwise write a line a minute for good).  alexa-on.sh sends them back on.
android_told= android_seen= android_wait=0 android_failed=
android_tell() {
    local ss t to act kv out rc ok=1
    [ -n "$ANDROID_BROADCASTS" ] && command -v am > /dev/null || return 0
    [ "$(getprop sys.boot_completed)" = 1 ] || return 0
    ss=$(pidof system_server) && [ -n "$ss" ] && [ "$ss" != "$android_told" ] || return 0
    [ "$ss" = "$android_seen" ] || { android_seen=$ss android_wait=3; }
    [ $android_wait -gt 0 ] && { android_wait=$((android_wait - 1)); return 0; }
    to=; command -v timeout > /dev/null && to="timeout 10"
    for t in $ANDROID_BROADCASTS; do
        act=${t%%/*} kv=${t#*/}
        out=$($to am broadcast -a "$act" --ez "${kv%%=*}" "${kv#*=}" < /dev/null 2>&1); rc=$?
        case "$out" in *'Broadcast completed'*) continue;; esac
        ok=
        [ "$android_failed" = "$ss" ] && break
        if [ $rc = 124 ]; then echo "netwatch: $act not sent: am timed out"
        else echo "netwatch: $act not sent: $(echo "$out" | tail -n 1 | tr -d '\r' | cut -c1-120)"; fi
        break
    done
    if [ -n "$ok" ]; then
        android_told=$ss; echo "netwatch: Android told: $(echo $ANDROID_BROADCASTS | sed 's/com\.amazon\.android\.service\.//g')"
    else android_wait=6 android_failed=$ss; fi
}

# ledcontroller sets ALEXA_PROP once it is up, and init starts Alexa on it.  Where hassmic.rc starts the satellite on
# that same property (donut), alexa-off.sh comes right after.  Cannoli's starts on the overlay and the mixer instead
# (its firewall service may clear the property before the satellite sees it), and ledcontroller sets it only after its
# LED HAL is up, or given up on after 5 s (2026-11-14).  So look again here: at most 10 s of Alexa, cut off by the
# egress lock meanwhile.
alexa_back() {
    [ -n "$ALEXA_PROP" ] && [ "$(getprop $ALEXA_PROP)" = 1 ] || return 0
    # the same trigger starts cloud daemons too (assetmgrd, ahe): lockdown.sh's list, as at the satellite's start
    sh $D/lockdown.sh services > /dev/null 2>&1
    sh $D/alexa-off.sh > /dev/null 2>&1; quiet
    echo "netwatch: $ALEXA_PROP set again (ledcontroller started), Alexa and the cloud daemons stopped"
}

# device.conf WIFI_AWAKE: a driver command that keeps the Wi-Fi out of power save (cannoli: MediaTek's
# ENFORCE_POWER_MODE 0, CAM), sent through wpa_supplicant whenever the driver does not report that mode: once a link is
# up, and again if a reconnect or a driver restart lost it.  Said once per change, not every 10 s.  The check reads
# MediaTek gen4m's get_power_mode ("enforce power mode N", N the command's last word): another driver never matches it
# and would be sent the command every 10 s, so a model whose driver words it otherwise needs its own check here.
wifi_awake() {
    [ -n "$WIFI_AWAKE" ] || return 0
    case "$(iwpriv $WLAN driver get_power_mode 2>/dev/null)" in *"enforce power mode ${WIFI_AWAKE##* }"*) return 0;; esac
    r=$(wpa driver $WIFI_AWAKE | tail -n 1)
    [ "$r" = "$awake_said" ] || echo "netwatch: Wi-Fi kept out of power save ($WIFI_AWAKE: ${r:-no answer})"
    awake_said=$r
}

# >>> forcespeaker (tests/unit/forcespeaker_test.py)
# The built-in speaker whatever the jack detector says (seen on an Echo Dot 3: it reports a plug with the jack empty).
# Setting force_speaker=on in state/config; off or gone: stock behaviour within 10 s.  Amazon's mixer reads the jack from
# two sysfs files (libaudioCtrl.so); a file saying "0" is bind-mounted over both, and the mixer then takes its own speaker
# path and unmutes the amplifier.  Nothing of Amazon's is changed, and a reboot undoes the mounts: only this script puts
# them back.  Applied at startup (firewall, before the mixer starts) and looked at every netwatch round.
SPK_ZERO=/dev/hm-noplug
SPK_H2W=/sys/devices/virtual/switch/h2w/state; SPK_ACC=/sys/bus/platform/drivers/Accdet_Driver/accdet_plugged
spk_n=0; spk_fix=0
spk_on() { case "$(grep '^force_speaker=' $(cfg) 2>/dev/null | tail -n 1)" in force_speaker=on) return 0;; esac; return 1; }
spk_mounted() { grep -q " $SPK_H2W " /proc/mounts 2>/dev/null || grep -q " $SPK_ACC " /proc/mounts 2>/dev/null; }
spk_mount() {
    local f g m= new=
    spk_on || return 1
    spk_mounted && m=1
    { echo 0 > $SPK_ZERO && chmod 644 $SPK_ZERO; } || return 1
    for f in $SPK_H2W $SPK_ACC; do
        [ -e $f ] || continue
        if grep -q " $f " /proc/mounts 2>/dev/null; then m=1; continue; fi
        if mount -o bind $SPK_ZERO $f; then m=1 new="$new $f"
        else for g in $new; do umount $g; done; return 1; fi
    done
    [ -n "$new" ]
}
spk_mixer() { stop mixer; sleep 1; start mixer; }
force_speaker() {
    local od
    if spk_on; then
        if spk_mount; then echo "force-speaker: on, the jack reads empty for the mixer"; spk_n=0; spk_fix=0; fi
        spk_mounted || return 0
        # looked at now and once a minute: a mixer that started before the mounts, or heard the jack's event, is on AUX
        if [ $((spk_n % 6)) = 0 ] && [ $spk_fix -lt 3 ]; then
            od=$(/system/bin/audio_manager_get_prop OutputDevice 2>/dev/null | tail -n 1)
            case "$od" in AUX*)
                spk_fix=$((spk_fix + 1))
                echo "force-speaker: the mixer was on AUX, restarted ($spk_fix of 3)"
                spk_mixer;;
            esac
        fi
        spk_n=$((spk_n + 1))
    elif spk_mounted; then
        for f in $SPK_ACC $SPK_H2W; do grep -q " $f " /proc/mounts 2>/dev/null && umount $f; done
        echo "force-speaker: off, the jack detector decides again"; spk_mixer
    fi
}
# <<< forcespeaker

# While the settings page switches networks or sets the address (wifi.sh holds its lock), the link is that script's
# business: no wifisvc.
# Whenever the address changes, wifi.sh writes down which network the Echo is on, for the page: wpa_supplicant can also
# move to another saved network by itself when the one it is on goes away.
netwatch() {
    miss=0 addr= down=0 nodhcp=0 lost=0
    while :; do
        reach_check                                     # first: nothing below may keep it from seeing a link
        rotate_log
        clock_set
        tz_set
        fwcheck
        force_speaker
        if f=$(take mdns); then
            why=$(dd if=$f bs=60 count=1 2>/dev/null | tr -cd 'a-zA-Z0-9 '); rm -f $f
            [ -f $AVAHI_SVC ] && { echo "mDNS: announcing again (${why:-asked for}), avahi restarted"; avahi_start; }
        fi
        if a=$(ifconfig $WLAN 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p'); [ -n "$a" ]; then
            miss=0 nodhcp=0
            [ "$a" = "$addr" ] || { addr=$a; [ -f $D/wifi.sh ] && sh $D/wifi.sh status; }
            kmod
            wifi_awake
            # an address alone is no link: dhcpcd -K keeps it over a lost one (link_lost)
            link_lost || { [ -n "$WIFI_SERVICE" ] && [ "$(getprop init.svc.$WIFI_SERVICE)" = running ] && [ ! -d $WIFI/lock ] && { sleep 5; stop $WIFI_SERVICE; echo "netwatch: link up, $WIFI_SERVICE stopped"; }; }
        elif [ -d $WIFI/lock ]; then
            lost=0 miss=0 addr= nodhcp=0
        else
            miss=$((miss + 1)) addr= lost=0
            # No saved network (a reset, a new install): nothing for wifisvc to bring up; the phone's setup (Improv) does
            # (checkers has no WIFI_SERVICE of its own: Android's WifiService brings its networks up)
            [ $miss -ge 6 ] && [ -n "$WIFI_SERVICE" ] && [ "$(getprop init.svc.$WIFI_SERVICE)" != running ] && [ "$(sh $D/wifi.sh saved 2>/dev/null)" != 0 ] &&
                { start $WIFI_SERVICE; echo "netwatch: no address for 60 s, $WIFI_SERVICE started"; miss=0; }
            dhcp_nudge
        fi
        psk_only
        roam_look
        hass_link
        # a fixed address (issue #191, wifi.sh keep): wifisvc's dhcpcd-wlan0 (a boot, a lost network) gives way to it;
        # the Dots only (Android's framework keeps it with the network), and only where one is set or still runs.  Not
        # while wifisvc runs: it starts its dhcpcd again (Dot 2, 2026-11-24: set at boot+34 s, DHCP again, set once
        # more at boot+50 s once the look above had stopped wifisvc)
        [ -z "$ANDROID" ] && [ -f $D/wifi.sh ] && { [ -f $WIFI/address ] || [ "$(getprop init.svc.dhcpcd-static)" = running ]; } &&
            { [ -z "$WIFI_SERVICE" ] || [ "$(getprop init.svc.$WIFI_SERVICE)" != running ]; } && sh $D/wifi.sh keep
        android_tell
        ledc_watch
        alexa_back
        sleep 10
    done
}

# Root side of a push update.  hassmic (DAEMON_USER) received a bundle, checked its signature and left it in state/ota/
# with a "request" file.  Here the bundle is verified again by the tool and key from the read-only system partition - that
# check is the one that counts - unpacked into a fresh root-owned directory and made current, if it was built for this
# model (its device.conf names the product this Echo reports).  This runs in the firewall service so that it can restart
# the satellite service.
# Two keys count: the owner's (update.pub, written by install-system.sh: push updates) and the project's release key
# (keys/release.pub, in every build: the online updates hassmic downloads once the owner switches them on in Home
# Assistant, update.c).  The release key of the copy that runs wins over the factory copy's: both are root's, written
# from bundles that verified, and so a new release key can come with an update signed by the old one.
release_pub() { for k in $D/release.pub $SYS/release.pub; do [ -s $k ] && { echo $k; return; }; done; }
# A third key (issue #175): the one the settings page's "Sources" named for updates from a server of the owner's, or
# hassmic's own where the owner chose no signature check there (src/hassmic/sources.c).  hassmic asks for it in
# state/update-key (its 32 bytes, or an empty file to take it away), only once an approved browser asked for it and
# the action button was pressed for that very choice (web.c W_SOURCE); root keeps it in a file of its own, read by
# hassmic to show whether root holds it.  This is the one place where root trusts something hassmic says about what
# root installs: code that took hassmic over could name its own key here (docs/SECURITY.md "Updates" says so).
PAGE_PUB=/data/local/hassmic/page-update.pub
page_pub() {
    local f n
    f=$(take update-key) || return 0
    n=$(wc -c < $f 2>/dev/null | tr -cd 0-9)
    if [ "$n" = 32 ]; then
        if cmp -s $f $PAGE_PUB; then :
        elif cp $f $PAGE_PUB.new && chmod 644 $PAGE_PUB.new && mv -f $PAGE_PUB.new $PAGE_PUB; then
            say "== update key of the settings page (Sources) trusted beside the release key: $(od -An -tx1 -v $PAGE_PUB | tr -d ' \n' | cut -c1-16)..."
        else rm -f $PAGE_PUB.new; say "== update key of the settings page: cannot be kept"
        fi
    elif [ "$n" = 0 ]; then
        [ -e $PAGE_PUB ] && { rm -f $PAGE_PUB; say "== update key of the settings page (Sources) no longer trusted"; }
    else say "== update key of the settings page: not 32 bytes ($n), ignored"
    fi
    rm -f $f
}
rejected() { say "== update rejected: $1"; rm -rf $new; echo "FAILED $1" > $RES; }
# The installed update passed its self test (hassmic left state/ota/healthy: started, wake word engine loaded, a second
# of microphone audio; main.c): it becomes the factory copy on the system partition, bootstrap included, so the Echo
# falls back to the last version that worked.  Only if it is the update installed now and the hassmic running is its
# binary: not after a fall back to the factory copy, not with a test binary from deploy.sh in /data.
factory() {
    want=$1 cur=$(readlink $OTA/current)
    have=$(cat $cur/VERSION 2>/dev/null)
    running=
    for p in $(pidof hassmic); do [ "$(readlink /proc/$p/exe)" = "$cur/hassmic" ] && running=1; done
    if [ -z "$cur" ] || [ "$have" != "$want" ]; then echo "FAILED $want is not the installed update (that is ${have:-none}); nothing written"
    elif [ -z "$running" ]; then echo "FAILED $want is installed but not what runs now ($([ -x $TRIAL ] && echo "the test binary $TRIAL runs" || echo "fell back to the factory copy?")); nothing written"
    elif cmp -s $cur/VERSION $SYS/VERSION; then echo "OK $want is the factory copy already"
    elif out=$(sh $cur/sysinstall.sh factory $cur 2>&1); then echo "$out" | stamped >&2; echo "OK $want is now the factory copy"
    else echo "$out" | stamped >&2; echo "FAILED $(echo "$out" | tail -1)"
    fi
}
# hassmic's word that its self test passed, taken: `healthy` names the build that passed (ota.c ota_healthy, its
# VERSION as the bundle's), and only the update installed now is promoted.  It said "1", and the update installed in
# the seconds between a late pass of the build before (main.c selftest_thread asks every 10 s while the wake word
# plugin holds it) and that build's end was promoted untested at the next look: factory() saw it installed and
# running (a review of 1d704e9, U1).  A "1" left by a build before this rule names no build and goes.  Taken into
# root's own folder first and read only as a plain file with one name (take() says why), at most 128 bytes, never
# said: a file of root's linked there is only compared.  Called at the top of every look, and by the install before
# it installs: one that came with the request is the build that runs now, the update installed until then
healthy() {
    local t=$TAKEN.healthy hv= cv cur
    [ -e $IN/healthy ] || [ -L $IN/healthy ] || return 0
    rm -rf $t; mv -f $IN/healthy $t 2>/dev/null || return 0
    if [ -f $t ] && [ ! -L $t ] && set -- $(ls -ld $t 2>/dev/null) && [ "$2" = 1 ]; then
        hv=$(dd if=$t bs=128 count=1 2>/dev/null | tr -cd 'a-zA-Z0-9.+-')
    fi
    rm -rf $t
    cur=$(readlink $OTA/current)
    # every start says so; only an update that is not the factory copy yet has anything to do
    [ -n "$cur" ] && [ -f $cur/VERSION ] && ! cmp -s $cur/VERSION $SYS/VERSION || return 0
    cv=$(dd if=$cur/VERSION bs=128 count=1 2>/dev/null | tr -cd 'a-zA-Z0-9.+-')
    if [ -n "$hv" ] && [ "$hv" = "$cv" ]; then say "== factory copy: $(factory "$(cat $cur/VERSION)")"       # its stderr: the log
    else say "== factory copy: the self test that passed was another build's than the installed update ${cv:-?}; nothing written$([ -x $TRIAL ] && echo " (the test binary $TRIAL runs in its place)")"
    fi
}
# The request's nonce (ota.c stage: "1 <32 hex digits>"), printed for the answer's second line, "nonce <hex>":
# hassmic takes an answer only with its own request's nonce.  Without it, an answer root wrote to a request it took
# after hassmic had stopped waiting for it (a minute) was read by the handoff that came next as its own: the pusher was
# told the other's words, the wake word plugin's mark kept for a bundle root then installed (a review of 9bbfd66, W3).
# Called in hassmic's folder (ota_watch's cd -P), which may hold anything by that name: taken into root's own folder
# and read only as a plain file with one name (take() says why), 80 bytes, hex digits and spaces kept, never said;
# printed only as 32 hex digits, else "-" (a request of a hassmic before the nonce: it reads the first line only).
# The request goes here and nowhere else: ota_watch deleted it again after this, and a request hassmic wrote in between
# (the next handoff, once it stopped waiting for this one) went with it, its bundle answered under this one's nonce and
# its own answer never written (a review of 06683b6, X2); only one that cannot be taken is deleted where it is
ota_nonce() {
    local t=$TAKEN.request n=
    rm -rf $t
    if mv -f request $t 2>/dev/null; then
        if [ -f $t ] && [ ! -L $t ] && set -- $(ls -ld $t 2>/dev/null) && [ "$2" = 1 ]; then
            set -- $(dd if=$t bs=80 count=1 2>/dev/null | tr -cd '0-9a-f '); n=$2
        fi
    else rm -rf request                                 # (rm never follows a link)
    fi
    rm -rf $t
    case "$n" in *[!0-9a-f]*) n=;; esac
    [ ${#n} = 32 ] || n=-
    echo $n
}
# >>> stockreset (tests/unit/stockreset_test.py)
# Amazon's factory reset by the action button held 21 s (acebuttond tells of it, device.conf STOCK_RESET_SERVICES carry
# it out: all of /data goes, hassmic.conf included, and the Echo is a stock one).  hassmic's own at 10 s comes before it;
# with the setting button_reset off (issue #429) nothing does, so what carries it out is stopped, looked at every 10 s
# (class late_start brings factory-reset up after the first looks).  Switched on again, they come back with the next
# boot only: started at once, during a hold that began with the setting off (buttons.c gives that one no reset of ours),
# they would hear its 21 s and wipe the Echo; and with the setting on ours at 10 s comes first anyway.
# acebuttond itself stays: the mixer has the mute state from it.
stock_reset() {
    [ -n "$STOCK_RESET_SERVICES" ] || return 0
    local l s v=on now=
    while IFS= read -r l || [ -n "$l" ]; do case $l in button_reset=off) v=off;; button_reset=*) v=on;; esac; done 2>/dev/null < $(cfg)
    [ $v = off ] || return 0
    for s in $STOCK_RESET_SERVICES; do
        case "$(getprop init.svc.$s)" in running|restarting) stop $s; now="$now $s";; esac
    done
    # a NEO app started before that may outlive neo-init: whatever is left of the reset's own user (only the two are).
    # The Echos' toybox takes the signal as -l KILL and knows no -KILL
    pkill -l KILL -u factory_reset
    [ -z "$now" ] || echo "button: factory reset by holding it is off, Amazon's stopped too until the next boot:$now"
}
# <<< stockreset
ota_watch() {
    IN=/data/local/hassmic/state/ota
    # The answer is written and chowned in root's own folder and only then renamed into state/ota: in the daemon's
    # folder, a result.tmp it left as a link to a root file (hassmic.conf, ota/current/main.sh) had root write it and
    # chown it to the daemon, which could then put commands in it for root's next start.  A rename replaces a link
    # where the answer lands; it never follows one.  The folder itself is the daemon's to replace (state/ is its own):
    # a link there had root delete, read and leave files by these names in a folder of root's.  So root goes into it
    # (cd -P), checks that the folder it is in is state/ota itself (pwd -P: the folder, whatever names point at it
    # now) and uses names relative to it from then on; the bundle and its signature are moved into root's own folder
    # before they are read (no FIFO that holds this loop, nothing swapped between the check and the install).
    RES=$OTA/result.tmp INB=$OTA/in INREAL=$(cd -P /data/local/hassmic/state && pwd -P)/ota inbad=
    srn=0
    while sleep 2; do
        healthy
        [ $srn != 0 ] || stock_reset 2>&1 | stamped
        srn=$(((srn + 1) % 5))
        # artifacts another Echo's page copied here (src/hassmic/artifacts.c): into the models folders, which are root's
        if [ -f /data/local/hassmic/state/artifacts/request ]; then
            if out=$(DAEMON_USER=$DAEMON_USER READ_AS="$D/runas $DAEMON_USER $DAEMON_GROUPS" \
                     sh $D/artifact-install.sh /data/local/hassmic/state /data/local/hassmic 2>&1); then
                say "== artifacts installed, restarting hassmic: $(echo $out)"
                hm_term; svc_restart hassmic
            else say "== artifacts not installed: $(echo $out)"
            fi
        fi
        # Designs for the light ring applied on the settings page (src/hassmic/ringdesign.c): the set made and installed
        # again.  ledcontroller then starts with nothing on: hassmic sets what showed again once it reads the answer,
        # given after ledcontroller loaded the set (~1.3 s on a Dot 2)
        # The request is taken (take) and only looked at and read there
        if f=$(take leds-request); then
            id=$(dd if=$f bs=16 count=1 2>/dev/null | tr -cd 0-9); rm -f $f
            leds > $LEDNEW.out 2>&1; stamped < $LEDNEW.out; rm -f $LEDNEW.out
            if [ $LEDS = ok ]; then sleep 2; sh $D/alexa-off.sh > /dev/null 2>&1; fi
            echo "$id $LEDS $LEDWHY" > /data/local/hassmic/leds.result.new && mv /data/local/hassmic/leds.result.new /data/local/hassmic/leds.result
            chmod 644 /data/local/hassmic/leds.result
            say "== light ring designs: $LEDS${LEDWHY:+ ($LEDWHY)}"
        fi
        # Wi-Fi from the settings page (src/hassmic/wifi.c): a scan, or a switch to another network, which takes up to two
        # minutes; so in the background, one at a time (wifi.sh's lock), and a request waits while one runs
        if [ -f /data/local/hassmic/state/wifi-request ] && [ ! -d $WIFI/lock ] && [ -f $D/wifi.sh ]; then
            sh $D/wifi.sh take 2>&1 | stamped &           # takes the lock first thing, long before the next look
        fi
        # Factory reset (main.c core_reset: the action button held 10 s, Home Assistant's button, the settings page):
        # everything of hassmic's goes (state/: settings, names, Home Assistant's key, approved browsers, Bluetooth
        # bonds, Sendspin, microWakeWord models) and every saved Wi-Fi network; the installed system, Amazon's models in
        # models/ aed/ whisper/ and hassmic.conf stay.  The satellite starts again from scratch: the setup (OOBE).
        if f=$(take reset); then
            why=$(dd if=$f bs=40 count=1 2>/dev/null | tr -cd 'a-zA-Z0-9 ')
            # Emptying state/ under a running hassmic would leave it writing into the empty one: if it does not go, the
            # request goes back for the next look (a rename: nothing followed), and the rest of this loop (a reboot, an
            # update) still gets its turn.
            if ! svc_stop hassmic; then
                mv -f $f /data/local/hassmic/state/reset 2>/dev/null || rm -f $f
                [ -n "$resetwait" ] || say "== factory reset (${why:-asked for}): hassmic did not stop within 20 s, trying again"
                resetwait=1
            else
                resetwait=; rm -f $f
                say "== factory reset (${why:-asked for}): forgetting settings and Wi-Fi networks"
                while [ -d $WIFI/lock ] && [ -n "$(cat $WIFI/lock/pid 2>/dev/null)" ] && kill -0 "$(cat $WIFI/lock/pid)" 2>/dev/null; do sleep 1; done   # a switch running ends first
                [ -f $D/wifi.sh ] && sh $D/wifi.sh forget 2>&1 | stamped
                st=/data/local/hassmic/state
                # a call the stopped hassmic left in Android's call mode (audio_android.c's state/call-mode): back to
                # MODE_NORMAL before its mark goes with state/ (media.audio_policy setPhoneState: 3 on Android 7, 4 on 9)
                if [ -n "$ANDROID" ] && [ -f $st/call-mode ]; then
                    [ "$(getprop ro.build.version.sdk)" -ge 28 ] 2>/dev/null && tx=4 || tx=3
                    service call media.audio_policy $tx i32 0 > /dev/null 2>&1 && say "factory reset: Android's call mode left by a call set back"
                fi
                # (state/running stays: a copy started by hand may hold its lock, and a new file would let two run)
                for f in $st/* $st/.[!.]*; do [ "$f" = $st/running ] && continue; [ -e "$f" ] || [ -L "$f" ] && rm -rf "$f"; done
                rm -f $PAGE_PUB                     # (the settings page's Sources: gone with state/sources)
                rm -f /data/misc/avahi/services/hassmic.service /data/misc/avahi/services/hassmic-plugin-*.service   # (plugins' announcements: plugin.c)
                [ -z "$RADIO_RCP" ] || : > $RADIO_FORGET          # radio_watch stops the radio and forgets its network
                start hassmic
                say "== factory reset done, the satellite starts again"
                continue
            fi
        else resetwait=
        fi
        # A reboot (main.c core_reboot: the settings page, Home Assistant's restart button): what a power cycle does, for
        # an Echo that is stuck where nothing less helps (issue #17).  The request goes first (taken out of state/), and if
        # it cannot go there is no reboot: one left behind would reboot every boot (the firewall start drops one from
        # before it, too).
        if f=$(take reboot); then
            why=$(dd if=$f bs=40 count=1 2>/dev/null | tr -cd 'a-zA-Z0-9 '); rm -f $f
            say "== reboot (${why:-asked for})"; hm_term; sync; setprop sys.powerctl reboot; sleep 30
        fi
        # asked for on the settings page: a rename (main.c core_rename; the name is in what the satellite builds at start,
        # mDNS and avahi's host name included) or the wake word moving to or from Home Assistant (core_wake_engine)
        if f=$(take restart); then
            why=$(dd if=$f bs=40 count=1 2>/dev/null | tr -cd 'a-z '); rm -f $f
            say "== ${why:-restart} asked for on the settings page, restarting hassmic"
            hm_term; svc_restart hassmic
        fi
        page_pub                                    # (before an update the same look may install)
        [ -f $IN/request ] || continue
        if ! cd -P $IN 2>/dev/null || [ "$(pwd -P)" != "$INREAL" ]; then
            cd /; rm -f $IN 2>/dev/null                 # a link goes (rm without -r never follows one); a folder stays
            [ -n "$inbad" ] || say "== update: $IN is not hassmic's own folder (a link?), request ignored"
            inbad=1; continue
        fi
        inbad=
        # the build that runs, before the next is installed (above).  From / in a subshell, as at the top of the look:
        # factory() runs sysinstall.sh as root, and here the folder it ran in was the daemon's own (a review of 0119caf)
        (cd /; healthy)
        nonce=$(ota_nonce)                              # (takes the request; a newer one is the next look's)
        rm -rf result                                   # a folder by that name too (rm never follows a link)
        rm -rf $INB; mkdir $INB; mv -f bundle bundle.sig $INB/ 2>/dev/null
        odd=; for f in $INB/bundle $INB/bundle.sig; do [ -f $f ] && [ ! -L $f ] || odd=1; done
        new=$OTA/v$(cut -d. -f1 /proc/uptime)-$$
        key=
        [ -z "$odd" ] && for k in $SYS/update.pub $(release_pub) $PAGE_PUB; do
            [ -s $k ] && $SYS/otatool verify $k $INB/bundle $INB/bundle.sig > /dev/null 2>&1 && { key=$k; break; }
        done
        rm -f $RES
        if [ ! -f $SYS/update.pub ]; then echo "FAILED no update key on this device (install-system.sh puts it there)" > $RES
        elif [ -n "$odd" ]; then rejected "the bundle or its signature is missing or not a plain file"
        elif [ -z "$key" ]; then rejected "the signature verifies against neither the update key, the release key nor the key of the settings page's Sources"
        elif ! ver=$($SYS/otatool install $key $INB/bundle $INB/bundle.sig $new 2>&1); then
            rejected "$(echo "$ver" | tail -1)"
        elif prod=$(. $new/device.conf 2>/dev/null && echo "$PRODUCT"); [ "$prod" != "$(getprop ro.product.device)" ]; then
            rejected "version $ver is built for ${prod:-an unknown model}, this Echo is $(getprop ro.product.device); not installed"
        elif ! { chmod 755 $new && [ -f $new/main.sh ] && $new/runas -Z u:r:hassmic:s0 $DAEMON_USER shell $new/hassmic -T > /dev/null 2>&1; }; then  # the daemon's user can really run it, where it runs
            rejected "version $ver does not run as the daemon's user (self-check failed), not installed"
        elif [ -s $OTA/refused ] && grep -qxF "$(cat $new/VERSION 2>/dev/null)" $OTA/refused; then
            # prepare.sh took this version out: two boots in a row nobody on the network reached the Echo with it (the
            # exact version string: a build of the same commit by another key or channel is another version)
            rejected "version $ver was rolled back on this Echo (not reached from the network with it); not installed again"
        elif [ -f $new/otatool ] && ! $new/otatool verify $key $INB/bundle $INB/bundle.sig > /dev/null 2>&1; then
            # Once it passes its self test, its otatool becomes the one on the system partition that checks every later
            # update: so it must pass that check itself.
            rejected "version $ver brings an otatool that does not verify it; not installed"
        else
            old=$(readlink $OTA/current)
            ln -sfn $new $OTA/current                   # toybox: replaces the link itself (checked on the device); no mv -T there
            echo 0 > $OTA/tries
            for d in $OTA/v*; do [ "$d" = "$new" ] || [ "$d" = "$old" ] || rm -rf "$d"; done        # keep the previous one
            say "== update $ver installed (signed with ${key##*/}), restarting"
            trial_drop "the update $ver installed after it runs in its place"        # else it would (issue #251)
            echo "OK $ver" > $RES
        fi
        rm -rf $INB
        okv=; grep -q "^OK" $RES && okv=1                # read here, not back from the daemon's folder
        echo "nonce $nonce" >> $RES                     # (ota_nonce)
        chown $DAEMON_USER $RES; chmod 644 $RES; mv -f $RES result
        cd /
        if [ -n "$okv" ]; then
            sleep 2                                     # let hassmic relay the result to the pusher
            hm_term; svc_restart hassmic
            exec sh $SYS/boot.sh firewall               # and run the new firewall script as well
        fi
    done
}

# The light ring's own animations (src/hassmic/ring.c): Home Assistant's light, and the listening ring turned towards
# the talker beside a ringing timer.  ledcontroller reads animations only at its start and only from the system
# partition, so the hassmic about to run makes its set from stock's files (-G) and, when that is not the installed
# set, sysinstall.sh writes it and ledcontroller starts again (about a second without the ring, before hassmic runs).
# The set includes the designs the settings page applied (state/ring-applied, src/hassmic/ringdesign.c), and ota_watch
# runs this again when it applies new ones.  One at a time (a satellite start and a request could meet).  LEDS says
# what came of it: ok (installed, ledcontroller restarted), same (nothing to do) or failed (LEDWHY: why).
# Each LED's own layer (the fill, issue #57) takes 9.7 MB of the partition: without room for it, the set without them
# (HASSMIC_RING_LEDS=0), which counts as installed from then on; Home Assistant then has the light but no fill.
# >>> trial
# A binary in /data wins over the installed one: lets a new build be tried without a trip through TWRP
# (scripts/deploy.sh; the guided setup's network step too, whose install step removes it again).  Only until something
# newer is installed: one left behind ran on for good (issue #251, an Echo Dot 2: hassmic of 2026-11-18 under the
# update of 2026-11-26, every later update installed and never run, its self test "another build's", never promoted).
# So an update's install removes it (ota_watch), and every start of either service removes it once the installed
# update is no longer the one it was pushed over: deploy.sh writes that one's VERSION (or "-", none) into $TRIAL.over
# beside it.  No clock in that: a Dot has no battery for its clock, which is the PC's or a default until Home Assistant
# sets it.  Without the mark (deploy.sh before it: the Echos left so), the binary's change time (adb push sets the
# PC's modification time, never this one) against the VERSION of the copy that would run, written as that copy was:
# older, removed; no stat or no time: kept, as before (a clock wrong at either write can mistake it once).  32-bit
# mksh: those times fit until 2038.  Both services get here at a start: the mv lets one of them say so.
# A test binary that keeps exiting is moved aside too (the satellite's loop: hassmic.failed), else the factory copy
# ran it as well.
TRIAL=/data/local/hassmic/hassmic
# The binary first, its mark after: the other service's look in between must not find the binary without its mark
# (it would go by the clock).  $2: where it is kept instead of removed (the loop's, for its developer to look at)
trial_drop() {
    if [ -e $TRIAL ] || [ -L $TRIAL ]; then
        mv -f $TRIAL ${2:-$TRIAL.stale} 2>/dev/null || return 0
        [ -n "$2" ] || rm -rf $TRIAL.stale
        rm -f $TRIAL.over
        if [ -n "$2" ]; then say "== test binary $TRIAL moved to $2: $1"; else say "== test binary $TRIAL removed: $1"; fi
    else rm -f $TRIAL.over
    fi
}
vers() { dd if=$1 bs=64 count=1 2>/dev/null | tr -cd 'a-zA-Z0-9.+-'; }      # a VERSION as one word, or nothing
trial_check() {
    local t v over cur
    [ -e $TRIAL ] || return 0
    if [ -f $TRIAL.over ]; then
        over=$(vers $TRIAL.over) cur=$(vers $OTA/current/VERSION)
        [ "$over" = "${cur:--}" ] || trial_drop "it was pushed over ${over:-?}, and ${cur:-no update} is installed since"
        return 0
    fi
    t=$(stat -c %Z $TRIAL 2>/dev/null) v=$(stat -c %Z $D/VERSION 2>/dev/null)
    case "$t" in ''|*[!0-9]*) return 0;; esac
    case "$v" in ''|*[!0-9]*) return 0;; esac
    [ "$t" -lt "$v" ] && trial_drop "older than the copy installed after it, $(vers $D/VERSION), which runs now"
}
trial_check >> $LOG 2>&1
BIN=$D/hassmic; [ -x $TRIAL ] && BIN=$TRIAL
# <<< trial
# >>> ledc
# ledcontroller with libhmled.so (the Echo Dot 5, where the build brings it: src/ledshim/ledshim.c says why): root runs
# ledcontroller itself in place of init's service, with the shim preloaded.  Its binary carries a file capability
# (CAP_WAKE_ALARM), and exec of such a file marks the process secure: the linker then ignores LD_PRELOAD.  So a copy
# without it (cp keeps no xattrs), which runs as init's does otherwise (user ledcontroller, groups aipc dbus als; in su,
# not ledcontroller's domain: the copy is no ledcontroller_exec), and with the capability as an ambient one (runas -C:
# that leaves the exec as it is).  Without it every pattern's start logged "PowerServiceTimer: Error while creating
# alarm timer" and the ring kept one frame of the first pattern for good, patterns piling up as active (a Dot 5 whose
# SCP runs 8349's image, 2026-11-30).  One LED manager session at a time: init's
# is stopped first, and gone before ours starts (issue #424: `stop` and kill only ask, and the SCP serves one client; an
# LED manager whose init failed stayed dark until a reboot; an overlap is the suspected cause, not a proven one).  ledc_watch (netwatch) starts it again when it died, which
# is also what libhmled.so makes of a failed init, or when init's came back.
LEDC=/data/local/hassmic/ledcontroller-hm
ledc_ours() { [ -f $D/libhmled.so ] && [ -x /system/bin/ledcontroller ]; }
ledc_gone() {       # program, tenths of a second: waits until none of it runs
    local i=0
    while [ -n "$(pidof $1)" ]; do [ $i -lt $2 ] || return 1; sleep 0.1; i=$((i + 1)); done
}
# "missing": only where ours does not run already.  The satellite's start and netwatch are two processes: one at a time
# (flock; without it as before), until ours is there, or the second would end the first's in the middle of its init.
# The lock's descriptor is not ledcontroller's (9>&-): it would hold it for as long as it runs.
ledc_start() {
    {
        flock 9 2>/dev/null
        [ "$1" = missing ] && [ -n "$(pidof ledcontroller-hm)" ] && [ "$(getprop init.svc.ledcontroller)" != running ] && return 0
        ledc_run
    } 9> $LEDC.lock
}
ledc_run() {
    local p i=0
    stop ledcontroller
    for p in $(pidof ledcontroller-hm); do kill $p; done
    ledc_gone ledcontroller-hm 50 || { for p in $(pidof ledcontroller-hm); do kill -9 $p; done; ledc_gone ledcontroller-hm 20; } ||
        echo "light ring: the ledcontroller before does not end"
    ledc_gone ledcontroller 50 || echo "light ring: init's ledcontroller does not end"
    cmp -s /system/bin/ledcontroller $LEDC 2>/dev/null ||
        { cp /system/bin/ledcontroller $LEDC.new && chmod 755 $LEDC.new && mv $LEDC.new $LEDC; } ||
        { echo "light ring: cannot copy ledcontroller, init's runs (no light from Home Assistant)"; start ledcontroller; return 1; }
    setsid $D/runas -C WAKE_ALARM ledcontroller aipc,dbus,als env LD_PRELOAD=$D/libhmled.so HASSMIC_LED_UID=$(id -u $DAEMON_USER) $LEDC \
        < /dev/null > /dev/null 2>&1 9>&- &
    while [ -z "$(pidof ledcontroller-hm)" ] && [ $i -lt 30 ]; do sleep 0.1; i=$((i + 1)); done
}
# why ours ended, as far as libhmled.so said (logcat has its own time on the line: it may be an older one's)
ledc_why() {
    local t=; command -v timeout > /dev/null && t="timeout 5"
    $t logcat -d -s hassmic-led:E 2>/dev/null | grep aceLedMgr_init | tail -n 1
}
ledc_restart() { if ledc_ours; then ledc_start; else stop ledcontroller; start ledcontroller; fi; }
# Not while leds() holds its lock (it restarts ledcontroller itself; two LED managers would fight for the session); a
# lock it left behind (ledlock_live) does not count.  Ours dying 3 times, each within 10 min of its start: init's runs
# from then on, until the next satellite start (no light from Home Assistant).
ledc_died=0 ledc_since=0
ledc_watch() {
    ledc_ours && [ $ledc_died -lt 3 ] && ! ledlock_live || return 0
    [ -n "$(pidof ledcontroller-hm)" ] && [ "$(getprop init.svc.ledcontroller)" != running ] && return 0
    local now why
    if [ -z "$(pidof ledcontroller-hm)" ]; then
        why=$(ledc_why); [ -z "$why" ] || echo "light ring: libhmled.so's last word on a failed start (maybe an earlier one): $why"
        now=$(cut -d. -f1 /proc/uptime)
        [ $((now - ledc_since)) -lt 600 ] || ledc_died=0
        ledc_since=$now ledc_died=$((ledc_died + 1))
        [ $ledc_died -lt 3 ] || { echo "light ring: ledcontroller with libhmled.so died 3 times, init's runs; if the ring stays dark, restart the Echo"; stop ledcontroller; start ledcontroller; return 0; }
    fi
    echo "light ring: $([ -n "$(pidof ledcontroller-hm)" ] && echo "init's ledcontroller ran again" || echo "ledcontroller with libhmled.so was gone"), starting ours"
    ledc_start missing
}
# <<< ledc

LEDNEW=/data/local/hassmic/leds.new
LEDLOCK=/data/local/hassmic/leds.lock
# leds()'s lock held by a shell of this boot that still runs (a pid of an earlier boot may be taken again by now)
ledlock_live() {
    local p b; [ -d $LEDLOCK ] || return 1
    read -r p b 2>/dev/null < $LEDLOCK/pid || return 1     # no pid: left by one killed as it took it (a live one writes at once)
    [ "$b" = "$(cat /proc/sys/kernel/random/boot_id 2>/dev/null)" ] && kill -0 "$p" 2>/dev/null
}
leds() {
    LEDS=failed LEDWHY=
    # Cannoli's boot swirl is no animation of ledcontroller's but the kernel's LED trigger "boot-anim" on each LP5036
    # module; stock's LED HAL takes it off once its LED manager on the SCP answers.  Where that never happens (an SCP
    # that does not run, PLAN.md) the ring would turn for good.  Taking the trigger off turns the LED off (the kernel
    # does), and is nothing to a ring that is already ledcontroller's.
    for t in /sys/class/leds/*/trigger; do
        [ -f "$t" ] && grep -q '\[boot-anim\]' "$t" && echo none > "$t"
    done
    [ "${LED_CUSTOM:-1}" != 0 ] || { LEDS=stock; LEDWHY="this model uses compiled stock LED animations"; return 0; }
    [ -d /system/etc/led-resources ] || { LEDWHY="no light ring on this model"; return 0; }    # no ledcontroller (checkers: a screen)
    i=0
    boot=$(cat /proc/sys/kernel/random/boot_id 2>/dev/null)
    while ! mkdir $LEDLOCK 2>/dev/null; do
        # one left by an install that was killed half way (the satellite restarted): its shell is gone, or it was of
        # an earlier boot, whose pid may be taken again by now.  No pid yet: one being taken this moment, so that only
        # counts after two seconds
        p= b=; read -r p b 2>/dev/null < $LEDLOCK/pid
        if { [ -z "$p" ] && [ $i -ge 2 ]; } || { [ -n "$p" ] && { [ "$b" != "$boot" ] || ! kill -0 "$p" 2>/dev/null; }; }; then
            rm -rf $LEDLOCK; continue
        fi
        i=$((i + 1)); [ $i -lt 60 ] || { LEDWHY="another install of the ring's set still runs"; echo "light ring: $LEDWHY"; return 0; }
        sleep 1
    done
    echo "$$ $boot" > $LEDLOCK/pid
    have=$(cat /system/etc/hassmic-leds.digest 2>/dev/null)
    want=$($BIN -G - 2>/dev/null) || want=
    [ -n "$want" ] && [ "$want" != "$have" ] && [ -n "$have" ] && [ "$(HASSMIC_RING_LEDS=0 $BIN -G - 2>/dev/null)" = "$have" ] && want=$have
    if [ -n "$want" ] && [ "$want" = "$have" ]; then LEDS=same; rm -rf $LEDLOCK; return 0; fi  # 0.1 s, not 0.7
    for own in 1 0; do
        rm -rf $LEDNEW; mkdir -p $LEDNEW
        if ! out=$(HASSMIC_RING_LEDS=$own $BIN -G $LEDNEW 2>&1); then LEDWHY="no animations of ours"; echo "light ring: no animations of ours ($out)"; break; fi
        small=; [ $own = 1 ] || small=", without the LEDs' own"
        echo "light ring: installing ours (${out#ring: })$small"
        if out=$(sh $D/sysinstall.sh leds $D $LEDNEW 2>&1); then echo "$out"; ledc_restart; LEDS=ok LEDWHY=; break; fi
        echo "$out"; LEDWHY=$(echo "$out" | head -n 1); LEDWHY=${LEDWHY#sysinstall leds: }
        case "$out" in *"has room for"*) ;; *) break;; esac     # no room: again without the LEDs' own
    done
    rm -rf $LEDNEW $LEDLOCK
}

# The light ring live (ringlive.c): hassmic writes the ring's frame itself.  That file and nothing else of the LED
# driver's: led_current (the chip's current), the calibration, the boot animation and the mute button's PWM stay
# ledcontroller's and root's.  init chowns it to ledcontroller at every boot (/init.ledcontroller.rc, 0644); its group
# becomes LED_GID, which no stock process has and hassmic gets beside its others (runas below), and that group may write.
# ledcontroller still owns it and keeps writing through the descriptor it holds.  sysfs: the next boot has init's again.
# Only where device.conf names it (a model measured with scripts/led-probe.sh, or read out of its HAL), and only files in
# sysfs.  LED_FRAME is a list, globs allowed: the Echo 4 has a colour file per LED and the chips' supply switches
# (board.c ring_led_color, ring_led_power), the Dots one frame file.  By otatool: toybox's chgrp takes names only, and
# no stock group is this one (the Dot 3: "chgrp: group '3991': No such file").
LED_GID=3991
LED_TABLE=/system/etc/led_mute_ring_config.json; LED_TABLE_COPY=/data/local/hassmic/led-table.json
led_frame() {
    [ -n "$LED_FRAME" ] || return 0
    local f n=0 bad=0
    for f in $LED_FRAME; do
        [ -f "$f" ] || { echo "light ring live: $f is not there, left alone"; bad=$((bad + 1)); continue; }
        case $(readlink -f "$f") in /sys/*) ;; *) echo "light ring live: $f is not in sysfs, left alone"; bad=$((bad + 1)); continue;; esac
        if $D/otatool chgrp $LED_GID "$f" && chmod 0664 "$f"; then n=$((n + 1))
        else echo "light ring live: $f could not be given to hassmic"; bad=$((bad + 1)); fi
    done
    [ $n -gt 0 ] || return 0
    # The brightness table hassmic caps its colours by: ledcontroller's 0760 on the Dot 2 (0644 on the Dot 3; on the
    # Echo 4 a link into ledcontroller's /data/ledcontroller), so a copy, 0644, in root's own folder (hassmic may not
    # write there: no link of its can point this elsewhere)
    if [ -f $LED_TABLE ] && ! cmp -s $LED_TABLE $LED_TABLE_COPY 2>/dev/null; then
        rm -f $LED_TABLE_COPY.new
        if cp $LED_TABLE $LED_TABLE_COPY.new && chmod 0644 $LED_TABLE_COPY.new && mv -f $LED_TABLE_COPY.new $LED_TABLE_COPY
        then echo "light ring live: the brightness table copied for hassmic"
        else rm -f $LED_TABLE_COPY.new; echo "light ring live: the brightness table could not be copied"; fi
    fi
    if [ $bad = 0 ]; then echo "light ring live: hassmic may write $([ $n = 1 ] && echo "$LED_FRAME" || echo "the ring's $n files")"
    else echo "light ring live: hassmic may write $n of the ring's files, $bad not"; fi
}

# >>> display
# The clock display's (the Dot 5 with clock, display.c): the same grant as the ring's, for the three chips of the LED
# driver the Echo was built with, the first of device.conf's DISPLAY_LEDS ("<LED class name>[:<global file>] ...") that
# is there.  Stock's displayd draws the clock too, and it blanks the display in a dark room, over whatever ours drew
# (BrightnessManager in its logcat, 2026-12-08): it is stopped, but only once hassmic has the files it cannot do
# without (else stock's clock stays, and hassmic says it has no display).  init starts it as the boot is done
# (alexa-off.sh sets that), the UX layer later: displayd_watch stops it again
# (the mark is a file: display_frame runs in the start's pipeline, a shell of its own)
DISPLAY_OURS=/data/local/hassmic/display-ours
display_frame() {
    rm -f $DISPLAY_OURS
    [ -n "$DISPLAY_LEDS" ] || return 0
    local l led glob f c d=${LEDS_CLASS:-/sys/class/leds} bad=0
    for l in $DISPLAY_LEDS; do
        led=${l%%:*} glob=; case $l in *:*) glob=${l#*:};; esac
        [ -e "$d/$led:frame_0/frame" ] || continue
        for c in 0 1 2; do for f in frame brightness $glob; do
            f=$d/$led:frame_$c/$f
            [ -f "$f" ] && $D/otatool chgrp $LED_GID "$f" && chmod 0664 "$f" && continue
            echo "clock display: $f could not be given to hassmic"
            case $f in */frame|*/brightness) bad=1;; esac
        done; done
        [ $bad = 0 ] || { echo "clock display: stock's stays"; return 0; }
        : > $DISPLAY_OURS
        echo "clock display: hassmic may write $led's"
        [ -n "$DISPLAY_SERVICE" ] && svc_stop $DISPLAY_SERVICE && echo "clock display: stock's $DISPLAY_SERVICE stopped"
        return 0
    done
    echo "clock display: none of the LED drivers ($DISPLAY_LEDS) is there, stock's stays"
}
displayd_look() { [ "$(getprop init.svc.$DISPLAY_SERVICE)" = running ] && stop $DISPLAY_SERVICE; }
displayd_watch() {
    [ -n "$DISPLAY_SERVICE" ] && [ -f $DISPLAY_OURS ] || return 0
    while :; do displayd_look; sleep 5; done
}
# <<< display

# The 802.15.4 radio (device.conf RADIO_RCP: the Echo 4's GP712 behind Amazon's ot-rcp; hassmic's radio.c,
# docs/re-thread.md).  Stock's Thread border router (otservice), its Thread service (connthreadsvc) and its Zigbee hub
# (zigbeeservice) are Amazon's: init starts them again at every wlan.driver.status=ok, so they are stopped again at
# every look (RADIO_SERVICES).  In their place, as state/config says (hassmic's settings radio, thread_role,
# zigbee_role):
#   off                     nothing holds the radio
#   rcpbridge               always while the radio is on: Amazon's RCP for one client at a time on $RADIO_DIR/rcp.sock
#                           (src/tools/rcpbridge.c), a fresh one for each, ended with it.  The one holder of the radio:
#                           whatever else uses it connects there, one after the other (a mode switch waits for the
#                           last host to leave), and the RCP dies with rcpbridge whatever kills it
#   zigbeed                 Zigbee as the coordinator or a router: our own stack (src/zigbee/, docs/zigbee.md), a
#                           client of rcp.sock as otbr-agent is; the coordinator serves the deCONZ protocol on
#                           $RADIO_DIR/zb.sock for hassmic to forward to Home Assistant (ZHA, Zigbee2MQTT), both answer
#                           the page on zb.ctl.  Each role keeps its network in a folder of its own (zigbee-<role>):
#                           a switch to the router and back finds the coordinator's network as it was
#   otbr-agent              Thread as a border router or a router: our own (scripts/otbr-build.sh), a client of
#                           rcp.sock, its REST API on $RADIO_DIR/rest.sock for hassmic, which forwards it to Home
#                           Assistant (radio.c).  As the radio's user with NET_ADMIN and NET_RAW and nothing else of
#                           root's (stock's otservice: user openthread, those two capabilities), its socket and
#                           settings in $RADIO_DIR.  A router has no backbone interface: no border routing, no SRP
#                           server, no border agent
# The remote roles: rcpbridge alone; hassmic forwards a TCP port to rcp.sock for the host it lets in.
# $RADIO_DIR is the radio's user's, mode 0750, its group hassmic's too (DAEMON_GROUPS): hassmic reaches the two sockets
# (0770 by the umask) and nothing else in there.  A process that keeps exiting is started again at most every 10 s.
RADIO_DIR=/data/local/hassmic/thread
RADIO_FORGET=/data/local/hassmic/thread-forget     # factory reset: the Thread network goes with state/
radio_want() {      # off | rcp | br | router | zbc | zbr: what state/config asks for
    local l m=off t=border_router z=coordinator
    while IFS= read -r l || [ -n "$l" ]; do
        case $l in radio=*) m=${l#radio=};; thread_role=*) t=${l#thread_role=};; zigbee_role=*) z=${l#zigbee_role=};; esac
    done 2>/dev/null < $(cfg)
    case $m:$t:$z in
    thread:border_router:*) echo br;;
    thread:router:*) echo router;;
    thread:*) echo rcp;;
    zigbee:*:coordinator) echo zbc;;
    zigbee:*:router) echo zbr;;
    zigbee:*) echo rcp;;
    *) echo off;;
    esac
}
# $1 = name for the log's lines ("" where the program names itself), $2 = pid file, then the command: started in the
# background through sh, which writes its own pid and execs it (the pid is the program's; $!, the pipe's last part's)
radio_spawn() {
    local n=${1:+$1: } pf=$2; shift 2
    rm -f $pf
    sh -c 'umask 007; echo $$ > "$0"; exec "$@"' $pf "$@" 2>&1 | while IFS= read -r l; do echo "$(stamp) $n$l"; done >> $LOG &
    local i=0; while [ ! -s $pf ] && [ $i -lt 20 ]; do sleep 0.1; i=$((i + 1)); done
}
# A pid file's process, if it still is the program named (its pid may be anyone's by now): the pid, else nothing.
# One dd read of cmdline, as the firewall's watcher reads them (a /proc read loop on a process that ends spins)
radio_pid() {
    local p c
    [ -f $1 ] && read -r p < $1 && [ -n "$p" ] && kill -0 $p 2>/dev/null || return 0
    c=$(dd if=/proc/$p/cmdline bs=4096 count=1 2>/dev/null | tr '\0' ' ')
    case "$c" in *"$2"*) echo $p;; esac
}
radio_alive() { [ -n "$(radio_pid $1 $2)" ]; }
radio_end() {       # pid file, program: TERM, then KILL after 5 s, only while it is still that program
    local p i=0
    p=$(radio_pid $1 $2)
    if [ -n "$p" ]; then
        kill $p 2>/dev/null
        while [ -n "$(radio_pid $1 $2)" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
        [ -z "$(radio_pid $1 $2)" ] || kill -9 $p 2>/dev/null
    fi
    rm -f $1
}
# The radio program (setting radio_program): ours, gprcp (OpenThread's RCP on Qorvo's library: transmit security and
# timing in software, scripts/gprcp-build.sh), or Amazon's ot-rcp ($RADIO_RCP).  Ours where it is there and asked for,
# unless it failed this boot: three starts of zigbeed or otbr-agent on it that did not live 30 s, and Amazon's runs
# until the next boot (radio_fb), said in RADIO_PROGRAM_FILE (root's folder; hassmic shows it)
RADIO_PROGRAM_FILE=/data/local/hassmic/radio-program
radio_program() {
    local l v=ours
    while IFS= read -r l || [ -n "$l" ]; do case $l in radio_program=amazon) v=amazon;; radio_program=*) v=ours;; esac; done 2>/dev/null < $(cfg)
    [ $v = ours ] && [ -x $D/gprcp ] && [ -z "$radio_fb" ] && { echo gprcp; return; }
    [ $v = ours ] && [ -n "$radio_fb" ] && { echo fallback; return; }
    echo amazon
}
radio_fb=
# CSL (setting thread_csl, experimental; PLAN.md "Thread 1.4" 2.1): devices that sleep on a schedule of their own need
# their parent to send at their moments (timed transmit on the chip's clock) and to answer their 802.15.4-2015 frames
# with Enh-Acks; the GP712 does both only with our module (hassmic_gptime: the clock to gprcp, the filter program
# patched at every start of the driver), so the border router built with the CSL transmitter (otbr-agent-csl) runs only
# where the module hooked all of it.  A load is marked on the flash first (RADIO_KMOD_TRY, as kmod() does): one the
# kernel fell in is not tried again until the setting is switched off and on.  The module cannot be unloaded: with
# CSL off (or Zigbee) its filter patch is switched off for the next start of the driver (its parameter enhack).
# RADIO_CSL_FILE: "on" or "unavailable <why>" for hassmic (radio.c csl_now), written when it changes
# csl_said starts as no state's word: the first look writes or removes the file (one a satellite before left)
RADIO_CSL_FILE=/data/local/hassmic/radio-csl; RADIO_KMOD_TRY=/data/local/hassmic/radio-kmod-try; csl_said=-; csl_nomod=
radio_csl() {       # $1 = the role (br, router, ...), $2 = the program; csl=csl where it runs with CSL (no subshell:
                    # csl_said must outlive the call)
    local m=$D/hassmic_gptime.ko p=/sys/module/hassmic_gptime/parameters/enhack why= st= out
    case $1 in
        br|router) if [ "$(radio_opt thread_csl)" != on ]; then rm -f $RADIO_KMOD_TRY; csl_nomod=; why=-; fi;;
        *) why=-;;
    esac
    if [ "$why" = - ]; then
        if [ -w $p ]; then echo 0 > $p; fi              # a module from before: no patch at the driver's next start
    else
        if [ "$2" != gprcp ]; then why="needs our radio program"
        elif [ ! -x $D/otbr-agent-csl ] || [ ! -f $m ]; then why="not in this build"
        elif [ -n "$csl_nomod" ]; then why=$csl_nomod       # a load that failed: not again until switched off and on
        elif ! grep -q '^hassmic_gptime ' /proc/modules; then
            if [ -e $RADIO_KMOD_TRY ]; then why="the module's last load never came back (switch it off and on to try again)"
            elif { echo hassmic_gptime > $RADIO_KMOD_TRY && sync; }; then
                out=$(insmod $m 2>&1) || { why="the module did not load: $out"; csl_nomod=$why; }
                rm -f $RADIO_KMOD_TRY
            else why="the module's mark could not be written"; fi
        fi
        if [ -z "$why" ]; then
            if [ -w $p ]; then echo 1 > $p; fi
            grep -q '^FILTER_HOOKED = 1' /proc/hassmic_gptime 2>/dev/null && grep -q '^HOOKED = 3' /proc/hassmic_gptime ||
                why="the module could not hook the radio driver"
            # a driver start whose filter program was not the one analysed (or a hook's place): left unpatched there
            [ -n "$why" ] || grep -q '^FILTER_REFUSED = 0 ' /proc/hassmic_gptime ||
                why="the radio chip's filter program is not the one this build knows"
        fi
        st=on; [ -z "$why" ] || st="unavailable $why"
    fi
    if [ "$st" != "$csl_said" ]; then
        csl_said=$st
        if [ -n "$st" ]; then
            echo "$st" > $RADIO_CSL_FILE.new && mv -f $RADIO_CSL_FILE.new $RADIO_CSL_FILE
            echo "radio: CSL $st" >&2
        else rm -f $RADIO_CSL_FILE; fi
    fi
    csl=; [ "$st" != on ] || csl=csl
}
radio_opt() {       # $1 = a setting of state/config: on or off (unset: off)
    local l v=off
    while IFS= read -r l || [ -n "$l" ]; do case $l in "$1=on") v=on;; "$1="*) v=off;; esac; done 2>/dev/null < $(cfg)
    echo $v
}
# The upstream DNS servers for the Thread devices' names (otbr-agent's resolver, otbr-build.sh): the Wi-Fi's, those on
# the home network only (otbr-agent runs as the radio's user, whom the egress lock lets reach local addresses alone).
# In root's own folder (a file in the radio user's, root writing it, could be a link to anywhere); written only when it
# changes (flash); otbr-agent reads it again within minutes
RADIO_RESOLV=/data/local/hassmic/thread-resolv.conf
radio_dns() {
    local p v out= cur
    for p in net.dns1 net.dns2 dhcp.$WLAN.dns1 dhcp.$WLAN.dns2 dhcp.$WLAN.dns3 dhcp.$WLAN.dns4; do
        v=$(getprop $p)
        case $v in 10.*|192.168.*|172.1[6-9].*|172.2[0-9].*|172.3[01].*|169.254.*|fd*|FD*|fe80:*|FE80:*) ;; *) continue;; esac
        case " $out " in *" $v "*) continue;; esac
        out="$out $v"
    done
    cur=$(while read -r l; do echo -n " ${l#nameserver }"; done 2>/dev/null < $RADIO_RESOLV)
    [ "$cur" = "$out" ] && return 0
    { for v in $out; do echo "nameserver $v"; done; } > $RADIO_RESOLV.new && chmod 0644 $RADIO_RESOLV.new && mv -f $RADIO_RESOLV.new $RADIO_RESOLV
    echo "radio: DNS for Thread devices:${out:- none on the home network}"
}
# NAT64 (thread_nat64): IPv4 from OpenThread's translator (out of ot0, from OPENTHREAD_POSIX_CONFIG_NAT64_CIDR) goes
# out as the Echo's own: IPv4 forwarding (FORWARD drops all but ot0's: stock's rules, lockdown.sh's keep) and one
# MASQUERADE for that range on the Wi-Fi.  $1 = on | off
RADIO_NAT64_CIDR=192.168.255.0/24
radio_nat64() {
    local r="-s $RADIO_NAT64_CIDR -o $WLAN -j MASQUERADE"
    if [ "$1" = on ]; then
        iptables -w -t nat -C POSTROUTING $r 2>/dev/null || iptables -w -t nat -A POSTROUTING $r
        echo 1 > /proc/sys/net/ipv4/ip_forward
    else
        while iptables -w -t nat -C POSTROUTING $r 2>/dev/null; do iptables -w -t nat -D POSTROUTING $r; done
        echo 0 > /proc/sys/net/ipv4/ip_forward
    fi
}
# a border router's switches (ot-ctl to the daemon's socket, as root): $1 = command words, $2 = enable | disable
radio_ctl() { $D/ot-ctl -I ot0 $1 $2 2>/dev/null | grep -q '^Done' ; }
radio_sysctl() {    # $1 = 1 while a border router runs: forwarding and router advertisements as stock's rc set them
    local v=/proc/sys/net/ipv6/conf
    echo $1 > $v/all/forwarding; echo $1 > $v/$WLAN/forwarding
    [ $1 = 1 ] || return 0
    echo 2 > $v/$WLAN/accept_ra; echo 64 > $v/$WLAN/accept_ra_rt_info_max_plen 2>/dev/null
}
radio_watch() {
    # pid files on tmpfs (/dev): a reboot takes them with the processes, so no pid of a boot before is ever killed
    local want have=off run=/dev/hassmic-radio pb po pz tb=0 to=0 tz=0 now s zr nat=off a64= apd= w prog rcp fails=0
    [ -n "$RADIO_RCP" ] || return 0
    pb=$run/bridge.pid; po=$run/otbr.pid; pz=$run/zigbee.pid
    mkdir -p $run; chmod 0700 $run
    radio_end $pb rcpbridge; radio_end $po otbr-agent; radio_end $pz zigbeed  # left by a satellite before this one (killed with it, normally)
    radio_nat64 off                                 # and its NAT64 (rule and IPv4 forwarding): told again where wanted
    while :; do
        for s in $RADIO_SERVICES; do [ "$(getprop init.svc.$s)" = running ] && { stop $s; echo "radio: stock's $s stopped"; }; done
        # factory reset (ota_watch): whatever runs stops and the Thread network is forgotten, whatever was running
        if [ -f $RADIO_FORGET ]; then
            radio_end $po otbr-agent; radio_end $pz zigbeed; radio_end $pb rcpbridge; radio_sysctl 0
            [ "$nat" = on ] && radio_nat64 off; nat=off; a64=; apd=
            rm -rf $RADIO_DIR; rm -f $RADIO_FORGET $RADIO_RESOLV
            [ "$have" = off ] || echo "radio: $have ends"
            echo "radio: the Thread network forgotten (factory reset)"
            have=off
        fi
        want=$(radio_want)
        now=$(cut -d. -f1 /proc/uptime)
        prog=$(radio_program); rcp=$RADIO_RCP; [ $prog = gprcp ] && rcp=$D/gprcp
        radio_csl ${want%%:*} $prog                     # before the radio starts: the driver's start is patched
        [ "$want" = off ] || want=$want:$prog         # another program: everything on the radio starts anew
        [ -z "$csl" ] || want=$want:csl                 # CSL on or off: the same
        if [ "$want" != "$have" ]; then
            [ "$have" = off ] || echo "radio: $have ends"
            radio_end $po otbr-agent; radio_end $pz zigbeed; radio_sysctl 0
            [ "$nat" = on ] && radio_nat64 off; nat=off; a64=; apd=
            radio_end $pb rcpbridge                         # a fresh radio for the next role (its RCP reset with it)
            [ "$want" = off ] || echo "radio: $want starts"
            have=$want; tb=0; to=0; tz=0; fails=0
            [ "$want" = off ] || { echo "$prog" > $RADIO_PROGRAM_FILE.new && mv -f $RADIO_PROGRAM_FILE.new $RADIO_PROGRAM_FILE; }
        fi
        # ours failing: a client of the radio (zigbeed, otbr-agent) that ended within 30 s of its start, three times
        if [ $prog = gprcp ] && [ "$have" != off ]; then
            for s in "$pz:zigbeed:$tz" "$po:otbr-agent:$to"; do
                w=${s##*:}; s=${s%:*}
                [ "$w" -gt 0 ] && [ $((now - w)) -lt 30 ] && [ -f ${s%%:*} ] && ! radio_alive ${s%%:*} ${s#*:} && {
                    fails=$((fails + 1)); rm -f ${s%%:*}; echo "radio: ${s#*:} ended on our radio program ($fails)"; }
            done
            if [ $fails -ge 3 ]; then
                radio_fb=1; echo "radio: our radio program keeps failing: Amazon's ot-rcp until the next boot"
                continue
            fi
        fi
        if [ "$have" != off ]; then
            if [ ! -d $RADIO_DIR ] || [ -L $RADIO_DIR ]; then rm -rf $RADIO_DIR; mkdir $RADIO_DIR; fi
            chown $RADIO_USER:$RADIO_USER $RADIO_DIR; chmod 0750 $RADIO_DIR
            if ! radio_alive $pb rcpbridge && [ $((now - tb)) -ge 10 ]; then
                tb=$now
                radio_spawn "" $pb $D/runas $RADIO_USER $RADIO_GROUPS $D/rcpbridge $RADIO_DIR/rcp.sock $rcp
            fi
        fi
        case ${have%%:*} in zbc|zbr)
            if ! radio_alive $pz zigbeed && [ $((now - tz)) -ge 10 ] && [ -S $RADIO_DIR/rcp.sock ]; then
                tz=$now
                zr=coordinator; [ ${have%%:*} = zbr ] && zr=router
                [ -d $RADIO_DIR/zigbee-$zr ] && [ ! -L $RADIO_DIR/zigbee-$zr ] || { rm -rf $RADIO_DIR/zigbee-$zr; mkdir $RADIO_DIR/zigbee-$zr; }
                chown $RADIO_USER:$RADIO_USER $RADIO_DIR/zigbee-$zr; chmod 0750 $RADIO_DIR/zigbee-$zr
                radio_spawn "" $pz $D/runas $RADIO_USER $RADIO_GROUPS $D/zigbeed -r $zr -R $RADIO_DIR/rcp.sock \
                    -d $RADIO_DIR/zigbee-$zr -C $RADIO_DIR/zb.ctl $([ $zr = coordinator ] && echo "-H $RADIO_DIR/zb.sock")
            fi;;
        esac
        [ ${have%%:*} = br ] && radio_dns               # before otbr-agent's start: its resolver reads it then
        case ${have%%:*} in br|router)
            if ! radio_alive $po otbr-agent && [ $((now - to)) -ge 10 ] && [ -S $RADIO_DIR/rcp.sock ]; then
                to=$now
                [ ${have%%:*} = br ] && radio_sysctl 1
                # skip-rcp-compatibility-check on Amazon's RCP only: it has no transmit security or timing, which a
                # Thread 1.2+ host asks of every RCP (the host does the security itself and has CSL transmit off,
                # otbr-build.sh); ours has both.  A border router: TREL (Thread over the Wi-Fi to other border
                # routers) as a second radio link
                ob=$D/otbr-agent; case $have in *:csl) ob=$D/otbr-agent-csl;; esac
                radio_spawn otbr $po $D/runas -c NET_ADMIN,NET_RAW $RADIO_USER $RADIO_GROUPS $ob -I ot0 \
                    $([ ${have%%:*} = br ] && echo "-B $WLAN") -s -d 5 --rest-listen-address $RADIO_DIR/rest.sock \
                    "spinel+hdlc+unix://$RADIO_DIR/rcp.sock$([ $prog = gprcp ] || echo '?skip-rcp-compatibility-check')" \
                    $([ ${have%%:*} = br ] && echo "trel://$WLAN")
                a64=; apd=                                  # a new otbr-agent starts with its defaults: told again
            fi;;
        esac
        # the border router's owner switches, told to each otbr-agent once it answers (it starts with NAT64 and
        # prefix delegation on: until it is told, nothing of NAT64 leaves, the MASQUERADE and forwarding are ours)
        if [ ${have%%:*} = br ]; then
            w=$(radio_opt thread_nat64)
            [ "$w" = "$nat" ] || { radio_nat64 $w; nat=$w; echo "radio: NAT64 $w"; }
            if radio_alive $po otbr-agent; then
                [ "$a64" = "$w" ] || { radio_ctl nat64 $([ $w = on ] && echo enable || echo disable) && a64=$w; }
                w=$(radio_opt thread_pd)
                [ "$apd" = "$w" ] || { radio_ctl "br pd" $([ $w = on ] && echo enable || echo disable) && { apd=$w; echo "radio: prefix delegation $w"; }; }
            fi
        fi
        sleep 2
    done
}

# A push update runs "firewall" again (exec, same PID) while the previous firewall watcher is still looping: stop it first,
# or every update adds one and old and new rules take turns.  Matched by command line, which also catches the ones that
# earlier versions left behind.  Nothing here may loop on reads of a /proc file: a process that exits between the open and
# the read leaves the reader spinning on the read error for ever, and this script never gets to the firewall watcher and
# the installer below.  Seen with the Echo 2's tr (Fire OS 6572, 2026-09-30: no egress lock, push updates unanswered),
# then with the shell's own read -d '' loop on the Echo Show (2026-10-13: an update passed its self test and was never
# promoted, main.sh at 100 % CPU on a dead process's cmdline).  So: comm with one read (only shells can be the
# watcher), and those cmdlines with one dd read, which ends whatever the read returns.
if [ "$1" = firewall ]; then
    for p in /proc/[0-9]*; do
        comm=; { read -r comm < $p/comm; } 2>/dev/null
        [ "$comm" = sh ] || continue
        c=$(dd if=$p/cmdline bs=4096 count=1 2>/dev/null | tr '\0' ' ')
        case "$c" in *lockdown.sh*watch*) kill ${p#/proc/} 2>/dev/null;; esac
    done
fi

if [ "$MODE" = stock-online ]; then
    # hassmic is off on purpose: that must not count as an update that failed to come up.  Alexa's apps that
    # alexa-off.sh disabled (checkers) come back, all but the updater.
    [ "$1" = firewall ] || { echo 0 > $OTA/tries; { [ -s /data/local/hassmic/alexa-disabled ] || [ -s /data/local/hassmic/alexa-settings ]; } && sh $D/alexa-on.sh keep-updates 2>&1 | stamped >> $LOG; exit 0; }
    { rotate_log; echo "== stock-online, uptime $(cut -d. -f1 /proc/uptime)s: Alexa runs, updaters cut off"; } 2>&1 | stamped >> $LOG
    sh $D/lockdown.sh ota-only watch 2>&1 | stamped >> $LOG
    exit 0
fi

case "$1" in
firewall)
    spk_mount                                           # before the mixer starts, if it can (force_speaker)
    quiet
    [ -f $D/wifi.sh ] && sh $D/wifi.sh clean           # a Wi-Fi request from before this start is nobody's
    rm -f /data/local/hassmic/state/reboot             # nor a reboot: it would reboot every boot
    sh $D/lockdown.sh watch 2>&1 | stamped >> $LOG &
    ota_watch >> $LOG 2>&1                              # execs on an update: no pipe around it, its lines say when
    ;;
satellite)
    # The installer that unpacked us may have been an older one running with umask 077: make sure the daemon's user gets in.
    [ "$D" != "$SYS" ] && chmod 755 $D
    {
        rotate_log
        echo "== satellite start, uptime $(cut -d. -f1 /proc/uptime)s, $(cat $D/VERSION 2>/dev/null || echo factory) from $D"
        sh $D/lockdown.sh services        # stops the cloud daemons that were not up yet at "on boot"; the firewall is the watcher's
        # wake word sets under a short name (echo-de) from installs by hand: the name scripts/artifacts.sh gives them
        [ -f $D/artifact-install.sh ] && READ_AS="$D/runas $DAEMON_USER $DAEMON_GROUPS" sh $D/artifact-install.sh migrate /data/local/hassmic/state /data/local/hassmic
        leds                              # before alexa-off.sh: a ledcontroller that started again may want Alexa back
        led_frame
        display_frame
        ledc_ours && [ -z "$(pidof ledcontroller-hm)" ] && { echo "light ring: ledcontroller with libhmled.so"; ledc_start missing; }
        sh $D/alexa-off.sh; quiet
        # Android models: with the screen off Android lets the SoC suspend once no wake lock is held (autosleep), and the
        # satellite must keep listening: a kernel wake lock of root's, for as long as the satellite runs
        [ -n "$WAKE_LOCK" ] && echo "$WAKE_LOCK" > /sys/power/wake_lock
    } 2>&1 | stamped >> $LOG
    # hassmic offers Wi-Fi motion where the module can be loaded (wifimotion.c), the loop below loads it when needed
    [ -n "$KMOD" ] && [ -f $D/$KMOD ] && export HASSMIC_WIFI_KMOD=/proc/${KMOD%.ko}
    # online updates: hassmic checks downloads against the key root will check them against (ota.c)
    export HASSMIC_RELEASE_PUB=$(release_pub)
    netwatch 2>&1 | stamped >> $LOG &
    displayd_watch &
    kiosk_helper 2>&1 | stamped >> $LOG &
    radio_watch 2>&1 | stamped >> $LOG &
    kiosk_perm_sync 2>&1 | stamped >> $LOG &
    rm -f /data/local/hassmic/adaptive-colour       # readback from a previous boot is no proof the service is up now
    backlight 2>&1 | stamped >> $LOG &
    # mDNS through the stock avahi-daemon: hassmic prints the service file for its protocol, name and MAC address.
    # The MAC in it is how Home Assistant tells devices apart.  On radar wlan0 appears only later in the boot, hassmic
    # printed its placeholder MAC, and Home Assistant offered the adopted Echo as a new device.  So wait for Wi-Fi
    # (there is no mDNS without it anyway); hassmic keeps going meanwhile.  The directory belongs to the daemon's user so
    # hassmic can rewrite the file itself when Home Assistant sets or clears the encryption key.
    mkdir -p /data/misc/avahi/services
    chown $DAEMON_USER /data/misc/avahi/services
    (
        i=0
        while [ $i -lt 120 ] && ! grep -q '[1-9a-f]' /sys/class/net/$WLAN/address 2>/dev/null; do sleep 1; i=$((i + 1)); done
        [ $i -gt 0 ] && echo "mDNS: waited ${i}s for the $WLAN address"
        # written as the daemon's user, into its own folder: a link it left there by that name only reaches what it may
        # write anyway (as root, the write and a chown went through it to any file of root's)
        $BIN -P ${PROTO:-esphome} $ARGS -S | $D/runas $DAEMON_USER $DAEMON_GROUPS sh -c 'rm -f "$1"; cat > "$1" && chmod 644 "$1"' sh $AVAHI_SVC
        avahi_start
    ) 2>&1 | stamped >> $LOG &
    # The bootstrap counted this start as an attempt; a minute of hassmic running counts as success.
    (sleep 60; pidof hassmic > /dev/null && echo 0 > $OTA/tries) &
    fast=0 stuck=
    while :; do
        t0=$(cut -d. -f1 /proc/uptime)
        # AIPC refuses uid 0, so run as the stock Alexa client's user (device.conf).  Real group 3990, which no stock process
        # has: hassmic creates its outgoing sockets under it and lockdown.sh lets that reach any address, so replies and music
        # play from wherever Home Assistant points.  Not the effective group: the mixer only records for group aipc.
        # in its own SELinux domain (scripts/system/sepolicy-hassmic.rules: su, which the unlock makes permissive, lets
        # any process set any property, adb's port and ctl.start included); runas says when the policy has none yet
        # LED_GID: the ring's frame (led_frame above), only where there is one
        # The plugins' launcher in front (plugrun, docs/plugins.md 2.1): it makes a socketpair, leaves a root process
        # behind that starts plugins in their sandbox, and becomes runas: hassmic's pid and exit code stay what they
        # are.  Root opens no file of hassmic's for it: programs and sockets arrive as descriptors.  Without it (a
        # bundle from before plugins, PLUGINS=0) the line as it always was, and hassmic has no plugins
        [ "$BIN" = $TRIAL ] && [ ! -x $TRIAL ] && BIN=$D/hassmic      # an update's install took it away (ota_watch)
        PLUG=; [ "${PLUGINS:-1}" = 0 ] || [ ! -x $D/plugrun ] || PLUG="$D/plugrun -L --"
        HASSMIC_STUCK=$stuck HASSMIC_PLUGINS=${PLUGINS:-1} $PLUG $D/runas -r 3990 -Z u:r:hassmic:s0 $DAEMON_USER $DAEMON_GROUPS${LED_FRAME:+,$LED_GID}${DISPLAY_LEDS:+,$LED_GID} \
            $BIN -P ${PROTO:-esphome} $ARGS >> $LOG 2>&1
        rc=$?
        # 75 (instance.h INSTANCE_EXIT): another hassmic runs, one started by hand (issue #507).  Nothing is wrong with
        # this copy: not one of the fast exits below, which would put an update back.  Asked again until that one is gone;
        # one that ended but is stuck in the kernel never goes: the next start is told to pass it over
        stuck=
        if [ $rc = 75 ]; then
            hm_look >> $LOG
            [ -n "$stuck" ] && [ -z "$other" ] && sleep 1 || sleep 10
            continue
        fi
        say "hassmic exited rc=$rc, restart in 3 s" >> $LOG
        # An update whose daemon does not stay up is worse than no update: with hassmic down there is no push port either.
        # Five exits within 20 s each -> back to the factory copy right now, without waiting for three reboots.
        if [ $(( $(cut -d. -f1 /proc/uptime) - t0 )) -lt 20 ]; then fast=$((fast + 1)); else fast=0; fi
        if [ $fast -ge 5 ] && [ "$BIN" = $TRIAL ]; then
            v=$(vers $D/VERSION); trial_drop "it exited 5 times within 20 s each; ${v:-the factory copy} runs" $TRIAL.failed >> $LOG
            BIN=$D/hassmic fast=0
        elif [ $fast -ge 5 ] && [ "$D" != "$SYS" ]; then
            say "== update $(cat $D/VERSION 2>/dev/null) keeps exiting: running the factory copy" >> $LOG
            echo 3 > $OTA/tries
            exec sh $SYS/boot.sh satellite
        fi
        # ALEXA_PROP may have been set again meanwhile (ledcontroller restart)
        sh $D/alexa-off.sh > /dev/null 2>&1; quiet
        sleep 3
    done
    ;;
esac
