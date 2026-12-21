# Guided installation for the Echo 2 (radar), run by scripts/setup.sh (bash, from the repository root, with
# device.conf loaded and the helpers of scripts/lib/setup.sh).  The same steps, written out: README.md next to this file.
# Each step_<id> returns non-zero when it did not finish; the runner then offers retry, skip or quit.  A step checks
# first whether its result is there already, so a rerun (or work done by hand) passes through quietly.
# Nothing here was run on the device yet (2026-09-28): the unlock follows R0rt1z2's XDA thread (read 2026-09-28: pads,
# fastboot entry, the slot switch and boot-root as here), whose instructions are
# authoritative where this script simplifies.
UNTESTED=1                                  # scripts/setup.sh lists the model as untested

XDA=https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-2nd-gen-2017-radar.4801290/
FTVDB=https://ftvdb.com/echo/firmware/com.amazon.radar.android.os/17af64ecc5b8f0303daf4e2a37c75b1a-12718777476-fire-os-6-5-7-2-ns6572-6436-2026-03-21/
NDK=toolchain/android-ndk-r21e
NDK_URL=https://dl.google.com/android/repository/android-ndk-r21e-linux-x86_64.zip

STEPS="
tools|Tools on this PC
files|Downloads
udev|USB access for the unlock
usb|USB cable to the Echo
unlock|Unlock, boot TWRP
flash|Stock firmware into both slots
root|Root
build|Build
network|Lock down, join Wi-Fi
install|Install
"
ROOTED_SKIP="udev usb unlock flash root"     # done on an Echo that is rooted already (scripts/setup.sh asks)
NOTES=(
    "adb over Wi-Fi is closed: scripts/adb-wifi.sh <echo-ip> (or debug access on the settings page, http://<echo-ip>:28931/) opens it for 30 min."
    "Updates: git pull, then scripts/ota-push.sh <echo-ip>."
    "More wake words, whisper or sound detection models: the settings page, http://<echo-ip>:28931/ → \"Download from Amazon\"."
    "Music Assistant, Bluetooth speaker: $DDIR/README.md"
)

slot() { ashell bcbtool get_active | tr -d " \n"; }

step_tools() {
    command -v curl > /dev/null || need_tools curl || return 1
    build_mode || return 1
    # python3 for otatool.py; what the unlock needs on this PC is the XDA thread's to say (step_unlock)
    if [ "$BUILD_MODE" = prebuilt ]; then need_tools adb python3 unzip curl sha256sum || return 1; return 0; fi
    need_tools adb python3 make cc unzip debugfs curl sha256sum bc xz || return 1
    space_ahead 1300
}

step_files() {
    local need=()
    # a rooted Echo needs the firmware only to build against.  The unlock's files are not asked for here: the XDA
    # thread says which (step_unlock)
    rooted_already && { [ "$BUILD_MODE" = prebuilt ] || [ -d $FW/rootfs/system/lib ]; } ||
        need+=($FW/$FIRMWARE_FILE $FIRMWARE_SHA256 "Fire OS $FIRMWARE_ID: $FTVDB")
    need_files "${need[@]}" || return 1
    [ "$BUILD_MODE" = prebuilt ] && return 0          # nothing to build with
    if [ -x $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang ]; then ok "Android NDK r21e"; else
        mkdir -p toolchain
        need_space $NDK_MB "The Android NDK" || return 1
        TASK_NOTE="du -h toolchain/ndk.zip | cut -f1" task "Downloading Android NDK r21e (1 GB)" curl -fsSL -o toolchain/ndk.zip $NDK_URL &&
            task "Unpacking the NDK" unzip -q -o toolchain/ndk.zip -d toolchain && rm -f toolchain/ndk.zip || return 1
    fi
    kernel_tools
}

# lets the unlock reach the Echo without sudo, and keeps ModemManager from probing the bootrom's serial port mid-handshake
step_udev() { udev_rules; }      # scripts/lib/setup.sh

step_usb() {
    [ -z "$DRY" ] && { adb_is recovery || adb_is device; } && { ok "the Echo is on USB already"; return 0; }
    # no USB socket, like the Dot 3: the data lines end on pads of the amplifier/tweeter board (XDA thread, pictures);
    # power still comes from its own adapter, which the unlock also needs for entering fastboot
    todo "Solder a USB cable to the Echo's amplifier/tweeter board" \
        "Pads and how to open it: pictures in $XDA" \
        "" \
        "black  GND  → TP13 (or any ground)" \
        "white  D-   → TP14" \
        "green  D+   → TP15" \
        "${RED}${B}red    VCC  → nothing: leave it loose and insulate its end$N" \
        "" \
        "A cable with a USB-A plug for the PC. A USB-C plug there needs a 5.1 kΩ resistor from its CC wire" \
        "(often yellow) to ground, or the PC sees nothing." \
        "" \
        "Plug the USB cable into this PC. Leave the power adapter unplugged for now."
}

step_unlock() {
    twrp_or_unlocked; case $? in 0) return 0;; 2) return 1;; esac
    [ -n "$WINDOWS" ] && { unlock_elsewhere; [ -n "$DRY" ]; return; }       # Windows: on adb at the start (setup.sh), not now
    unlock_thread amonet-radar "TWRP is running on the Echo (white ring)" || return 1
    [ -n "$DRY" ] || twrp_or_unlocked
}

step_flash() {
    local s0 s1 s2
    wait_adb recovery || return 1
    twrp_check || return 1
    task "Wiping cache and data" adb shell 'twrp wipe cache && twrp wipe data' || return 1
    task "Copying the firmware to the Echo" adb push $FW/$FIRMWARE_FILE /sdcard/update.zip || return 1
    [ -n "$DRY" ] || s0=$(slot)
    task "Flashing the first slot" adb shell twrp install /sdcard/update.zip || return 1
    # TWRP makes the slot it flashed the active one (radar setup log 2026-10-10: get_active said b right after flashing
    # B, and switching back to a by hand put the second install into B again).  Switch only if it did not.
    if [ -z "$DRY" ]; then
        s1=$(slot)
        if [ "$s1" = "$s0" ]; then
            task "Switching slots" adb shell 'case $(bcbtool get_active) in a) bcbtool set_active b;; b) bcbtool set_active a;; *) exit 1;; esac' || return 1
            s1=$(slot); [ "$s1" != "$s0" ] || { fail "slot switch did not take (active: $s1)"; return 1; }
        fi
    fi
    task "Restarting TWRP" adb reboot recovery || return 1
    [ -n "$DRY" ] || sleep 5
    wait_adb recovery || return 1
    task "Flashing the second slot" adb shell twrp install /sdcard/update.zip || return 1
    [ -n "$DRY" ] || { s2=$(slot); [ "$s2" != "$s1" ] || { fail "the second install went into slot $s1 again"; return 1; }; }
}

step_root() {
    root_thread $XDA "" || return 1
    # online with Amazon it would update itself, and an update can close the hole the unlock uses
    warn "Do not set the Echo up with the Alexa app."
}

step_build() {
    # the firmware's libraries are only needed to link against
    if [ "$BUILD_MODE" != prebuilt ] && [ ! -d $FW/rootfs/system/lib ]; then
        task "Unpacking the firmware" sh -c "unzip -o -q $FW/$FIRMWARE_FILE payload.bin -d $FW &&
            python3 tools/payload_dump.py $FW/payload.bin $FW/images && mkdir -p $FW/rootfs &&
            debugfs -R 'rdump / $FW/rootfs' $FW/images/system.img && [ -d $FW/rootfs/system/lib ]" || return 1
    fi
    magiskpolicy_get || return 1
    if [ "$BUILD_MODE" = prebuilt ]; then task "Downloading the release build of this commit" build_binaries || return 1
    else task "Building" build_binaries || return 1; fi
    wait_adb device || return 1
    task "Checking the Echo's firmware" sh -c 'out=$(scripts/probe.sh) && echo "$out" && ! echo "$out" | grep -q DIFFERENT' ||
        { fail "the Echo runs another firmware than $FIRMWARE_ID: redo the firmware step"; return 1; }
}

step_network() {
    wait_adb device || return 1
    task "Copying hassmic to the Echo" scripts/deploy.sh || return 1
    # adb can drop out for a moment here, shortly after the boot (seen on an Echo Dot 2, issue #2)
    network_lock && network_wifi
}

step_install() {
    magiskpolicy_get || return 1        # again: the build step may have been skipped
    install_satellite
}
