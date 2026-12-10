#!/system/bin/sh
# Cube Assist only. No flashing, system remounts, network changes or stock-service kills.
ROOT=${CUBE_ASSIST_HOME:-/data/local/cube-assist}
case "$ROOT" in /data/local/cube-assist|/data/local/tmp/cube-assist-trial) ;; *) echo 'Unexpected install directory' >&2; exit 1 ;; esac
export CUBE_ASSIST_HOME="$ROOT" HASSMIC_STATE="$ROOT/state" HASSMIC_MODELS="$ROOT/models" HASSMIC_LOG="$ROOT/boot.log"
export HASSMIC_AED="$ROOT/aed" HASSMIC_WHISPER="$ROOT/whisper"
export CUBE_AUDIO_SOCKET=cube-assist-audio
# Frequent status heartbeats belong on Android tmpfs, not persistent flash.
export CUBE_ROUTING_STATUS=/dev/cube-assist-routing-status
export HASSMIC_MDNS_FILE="$ROOT/services.xml"
export CLASSPATH="/system/framework/aspclient.jar:$ROOT/current/classes.dex"
kill_owned() {
    file=$1 expected=$2
    [ -f "$ROOT/$file" ] || return
    pid=$(cat "$ROOT/$file")
    case "$pid" in ''|*[!0-9]*) return ;; esac
    if [ -r "/proc/$pid/cmdline" ] && grep -aq "$expected" "/proc/$pid/cmdline"; then kill "$pid" 2>/dev/null; fi
}
android_ready() {
    [ "$(getprop sys.boot_completed)" = 1 ] &&
        service check settings 2>/dev/null | grep -q ': found' &&
        service check audio 2>/dev/null | grep -q ': found'
}
wait_android() {
    waited=0
    while ! android_ready; do
        [ ! -f "$ROOT/stop" ] || return 1
        now=$(cut -d. -f1 /proc/uptime)
        if [ "$lease" -gt 0 ] && [ "$((now-start))" -ge "$lease" ]; then echo 'Trial lease expired';return 1;fi
        [ "$waited" -lt 120 ] || { echo 'Android settings/audio not ready after 120 seconds';return 1; }
        [ "$waited" -ne 0 ] || echo 'Waiting for Android boot, settings and audio'
        sleep 1
        waited=$((waited+1))
    done
    [ ! -f "$ROOT/stop" ]
}
cleanup() {
    kill_owned native.pid "$ROOT/current/hassmic"
    kill_owned audio.pid CubeAudio
    sleep 1
    if android_ready; then timeout 12 app_process / CubeAudio reset >> "$ROOT/guard.log" 2>&1; fi
    # Settings restoration remains independent of the Java runtime.
    original=$(cat "$ROOT/original-wake-setting" 2>/dev/null)
    service check settings 2>/dev/null | grep -q ": found" || return 0
    case "$original" in 0|1) settings put secure alexa_wake_word_disabled "$original" ;; null) settings delete secure alexa_wake_word_disabled ;; esac
}
case "${1:-status}" in
start)
    [ -f "$ROOT/current/hassmic" ] && [ -f "$ROOT/current/classes.dex" ] || exit 1
    if ! mkdir "$ROOT/run.lock" 2>/dev/null; then
        pid=$(cat "$ROOT/supervisor.pid" 2>/dev/null)
        case "$pid" in ''|*[!0-9]*) pid=0 ;; esac
        if [ "$pid" -gt 0 ] && [ -r "/proc/$pid/cmdline" ] && grep -aq "$ROOT/service.sh" "/proc/$pid/cmdline"; then echo 'Already running';exit 0;fi
        rmdir "$ROOT/run.lock" 2>/dev/null && mkdir "$ROOT/run.lock" || exit 1
    fi
    rm -f "$ROOT/stop"
    nohup sh "$ROOT/service.sh" supervise "${2:-0}" > "$ROOT/supervisor.log" 2>&1 < /dev/null &
    echo "$!" > "$ROOT/supervisor.pid"
    echo 'Cube Assist supervisor started'
    ;;
supervise)
    lease=${2:-0};case "$lease" in ''|*[!0-9]*) exit 1 ;; esac
    start=$(cut -d. -f1 /proc/uptime)
    trap 'cleanup; rmdir "$ROOT/run.lock" 2>/dev/null' EXIT
    trap 'touch "$ROOT/stop"; exit 0' TERM INT
    tries=0;policy_ready=0
    while [ ! -f "$ROOT/stop" ]; do
        wait_android || exit 1
        cleanup
        if [ -f "$ROOT/current/selinux.sh" ] && [ "$policy_ready" = 0 ]; then
            sh "$ROOT/current/selinux.sh" || { echo 'SELinux setup failed; stopped with Alexa restored'; exit 1; }
            policy_ready=1
        fi
        if [ "$policy_ready" = 1 ] && [ -f "$ROOT/current/artifact-install.sh" ]; then
            READ_AS="$ROOT/current/runas -Z u:r:hassmic:s0 root root" \
                sh "$ROOT/current/artifact-install.sh" migrate "$ROOT/state" "$ROOT"
        fi
        rm -f "$ROOT/state/restart" "$ROOT/state/reboot"
        if [ -f "$ROOT/state/reset" ]; then
            stamp=$(cut -d. -f1 /proc/uptime)
            mv "$ROOT/state" "$ROOT/state-before-reset-$stamp" || exit 1
            mkdir -m 700 "$ROOT/state" || exit 1
        fi
        protocol=$(cat "$ROOT/protocol" 2>/dev/null);case "$protocol" in esphome|wyoming) ;; *) protocol=esphome ;; esac
        port=26053;[ "$protocol" = wyoming ] && port=10700
        [ ! -f "$ROOT/boot.log" ] || mv "$ROOT/boot.log" "$ROOT/boot.previous.log"
        "$ROOT/current/hassmic" -P "$protocol" -p "$port" -z 28928 -S > "$ROOT/services.xml.new" && mv "$ROOT/services.xml.new" "$ROOT/services.xml"
        [ ! -f "$ROOT/audio.log" ] || mv "$ROOT/audio.log" "$ROOT/audio.previous.log"
        app_process / CubeAudio > "$ROOT/audio.log" 2>&1 &
        audio_pid=$!;echo "$audio_pid" > "$ROOT/audio.pid"
        ready=0
        for n in 1 2 3 4 5 6 7 8 9 10; do
            if grep -q 'ready local socket=' "$ROOT/audio.log"; then ready=1;break;fi
            kill -0 "$audio_pid" 2>/dev/null || break
            sleep 1
        done
        if [ "$ready" != 1 ]; then
            tries=$((tries+1))
            echo "Audio helper failed (attempt $tries/5)"
            [ "$tries" -lt 5 ] || exit 1
            sleep 2
            continue
        fi
        [ ! -f "$ROOT/boot.log" ] || mv "$ROOT/boot.log" "$ROOT/boot.previous.log"
        # Upstream's launcher execs hassmic with the same PID; its plugins die with it.
        # Older rollback bundles without a launcher still run built-in wake engines.
        unset HASSMIC_PLUGIN_FD
        set -- "$ROOT/current/hassmic"
        if [ "$policy_ready" = 1 ]; then set -- "$ROOT/current/runas" -Z u:r:hassmic:s0 root root "$@"; fi
        if [ -x "$ROOT/current/plugrun" ]; then set -- "$ROOT/current/plugrun" -L -- "$@"; fi
        "$@" -P "$protocol" -p "$port" -z 28928 -a 28930 -i 28932 -W 28931 -o 0 -L -B -V > "$ROOT/boot.log" 2>&1 &
        native_pid=$!;echo "$native_pid" > "$ROOT/native.pid"
        requested=0
        while kill -0 "$native_pid" 2>/dev/null && kill -0 "$audio_pid" 2>/dev/null; do
            [ -f "$ROOT/stop" ] && exit 0
            now=$(cut -d. -f1 /proc/uptime)
            if [ "$lease" -gt 0 ] && [ "$((now-start))" -ge "$lease" ]; then echo 'Trial lease expired';exit 0;fi
            if [ -f "$ROOT/state/artifacts/request" ] && [ -f "$ROOT/current/artifact-install.sh" ] && [ "$policy_ready" = 1 ]; then
                if out=$(DAEMON_USER=root READ_AS="$ROOT/current/runas -Z u:r:hassmic:s0 root root" \
                         sh "$ROOT/current/artifact-install.sh" "$ROOT/state" "$ROOT" 2>&1); then
                    echo "Artifacts installed, restarting Assist: $out"
                    requested=1;break
                else echo "Artifacts not installed: $out"
                fi
            fi
            if [ -f "$ROOT/state/restart" ] || [ -f "$ROOT/state/reboot" ] || [ -f "$ROOT/state/reset" ]; then requested=1;break;fi
            sleep 2
        done
        # Applying models/settings is not a crash, and must not exhaust the retry budget.
        if [ "$requested" = 1 ]; then tries=0;continue;fi
        tries=$((tries+1));[ "$tries" -lt 5 ] || { echo 'Repeated failures; stopped with Alexa restored';exit 1; }
        sleep 2
    done
    ;;
stop)
    touch "$ROOT/stop"
    cleanup
    for n in 1 2 3 4 5 6 7 8 9 10;do [ ! -d "$ROOT/run.lock" ] && break;sleep 1;done
    if [ -d "$ROOT/run.lock" ];then
        kill_owned supervisor.pid "$ROOT/service.sh"
        sleep 2
        rmdir "$ROOT/run.lock" 2>/dev/null
    fi
    echo 'Cube Assist stopped; original Alexa wake setting restored'
    ;;
status)
    [ -d "$ROOT/run.lock" ] && echo 'Supervisor lock present' || echo 'Stopped'
    echo "Alexa wake disabled: $(settings get secure alexa_wake_word_disabled)"
    tail -10 "$ROOT/boot.log" 2>/dev/null
    ;;
*) echo 'Usage: service.sh start [trial_seconds] | stop | status' >&2;exit 2 ;;
esac
