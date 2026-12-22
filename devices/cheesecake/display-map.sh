#!/system/bin/sh
MAP=${1-}
TARGET=/system/etc/LEDSegmentConfig.json
LOG=/data/local/hassmic/boot.log

say() { echo "boot+$(cut -d' ' -f1 /proc/uptime) display-map: $*" >> "$LOG"; }
start_displayd() { [ "$RESTART" = 1 ] || return 0; start displayd; }

if [ -n "$MAP" ] && { [ ! -f "$MAP" ] || [ -L "$MAP" ]; }; then MAP=; fi
MOUNTED=$(awk '$2 == "/system/etc/LEDSegmentConfig.json" { print "yes"; exit }' /proc/mounts)
if [ -n "$MAP" ]; then
    SOURCE_INODE=$(stat -c '%d:%i' "$MAP" 2>/dev/null)
    TARGET_INODE=$(stat -c '%d:%i' "$TARGET" 2>/dev/null)
    [ -n "$SOURCE_INODE" ] && [ "$SOURCE_INODE" = "$TARGET_INODE" ] && exit 0
elif [ "$MOUNTED" != yes ]; then
    exit 0
fi

RESTART=
case "$(getprop init.svc.displayd)" in
    running|stopping|restarting)
        RESTART=1
        stop displayd
        i=0
        while :; do
            case "$(getprop init.svc.displayd)" in
                running|stopping|restarting)
                    [ "$i" -lt 40 ] || { say "DisplayD did not stop; map unchanged"; exit 1; }
                    sleep 0.5
                    i=$((i + 1))
                    ;;
                *) break ;;
            esac
        done
        ;;
esac

if [ "$MOUNTED" = yes ]; then
    umount "$TARGET" || { say "cannot unmount old display map"; start_displayd; exit 1; }
fi
if [ -n "$MAP" ]; then
    case "$MAP" in /data/local/hassmic/ota/v*/LEDSegmentConfig.json)
        chcon u:object_r:system_file:s0 "$MAP" || { say "cannot label $MAP"; start_displayd; exit 1; }
        ;;
    esac
    mount -o bind "$MAP" "$TARGET" || { say "cannot bind $MAP"; start_displayd; exit 1; }
    say "using $MAP"
else
    say "using stock display map"
fi
start_displayd || { say "cannot start DisplayD"; exit 1; }
