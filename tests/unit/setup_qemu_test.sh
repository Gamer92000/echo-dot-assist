#!/bin/bash
# The Echo Shows' guided setup on an ARM PC (issue #506): qemu_arm (scripts/lib/setup.sh) checks the PC's CPU and page
# size before the firmware step, because the root step runs the Echo's 32-bit ARM bionic magiskpolicy under qemu-arm,
# which aborts on a 32-bit ARM PC (bionic's linker: "has invalid offset/size of the .strtab section", SIGABRT) and on
# an aarch64 PC with 16 KiB pages.  Stand-ins for uname, getconf, qemu-arm and unshare: no Echo and no qemu here.
cd "$(dirname "$0")/../.."; Q=$(mktemp -d); trap 'rm -rf "$Q"' EXIT; fail=0
ok_() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
. scripts/lib/setup.sh > /dev/null 2>&1
LOG=/dev/null OUT=$Q DRY= QEMU=$Q/qemu-arm QEMU_URL=x QEMU_SHA256=x
mkdir -p $Q/bin; : > $Q/calls
printf '#!/bin/sh\nexit 0\n' > $Q/bin/unshare
printf '#!/bin/sh\necho "qemu-arm $*" >> "$Q/calls"; exit 0\n' > $Q/bin/qemu-arm
chmod +x $Q/bin/unshare $Q/bin/qemu-arm
PATH=$Q/bin:$PATH

uname() { echo "$FAKE_ARCH"; }
getconf() { echo "$FAKE_PGSZ"; }
warn() { echo "WARN $*" >> $Q/calls; echo "$*" >> $Q/out; }
info() { echo "INFO $*" >> $Q/calls; echo "$*" >> $Q/out; }
fail() { echo "FAIL $*" >> $Q/calls; }
task() { shift; "$@" > /dev/null 2>&1; }
need_tools() { echo "TOOLS $*" >> $Q/calls; return 0; }

# ask_ans: 0 (yes) or 1 (no); records that it was asked
ask() { echo "ASK $*" >> $Q/calls; return $ASK_ANS; }
run() {      # ARCH PGSZ ASK_ANS: qemu_arm's exit status in $RC
    : > $Q/calls; FAKE_ARCH=$1 FAKE_PGSZ=$2 ASK_ANS=$3
    qemu_arm > $Q/out 2>&1; RC=$?
}

run armv7l 4096 1
[ $RC = 1 ] && grep -q "has invalid offset/size of the .strtab section" $Q/out && grep -q "32-bit ARM" $Q/out &&
    grep -q "^ASK Go on anyway" $Q/calls && ! grep -q "^qemu-arm " $Q/calls
ok_ $? "armv7l (Raspberry Pi, DietPi): warns before the root step, refuses on No, runs no qemu-arm"

run armv7l 4096 0
[ $RC = 0 ] && grep -q "Go on anyway" $Q/calls
ok_ $? "armv7l, says Yes: goes on"

run aarch64 16384 1
[ $RC = 1 ] && grep -q "16384-byte pages" $Q/out && grep -q "^ASK Go on anyway" $Q/calls
ok_ $? "aarch64 with 16 KiB pages: warns, refuses on No"

run aarch64 4096 1
[ $RC = 0 ] && ! grep -q "^ASK" $Q/calls && ! grep -q "^WARN" $Q/calls
ok_ $? "aarch64 with 4 KiB pages: no warning"

run x86_64 4096 1
[ $RC = 0 ] && ! grep -q "^ASK" $Q/calls && ! grep -q "^WARN" $Q/calls
ok_ $? "x86_64: no warning"

DRY=1; run armv7l 4096 1; DRY=
[ $RC = 0 ] && grep -q "32-bit ARM" $Q/out && ! grep -q "^ASK" $Q/calls
ok_ $? "a dry run says it and is not stopped by the question"

exit $fail
