#!/bin/bash
# The guided setup in a folder with a space in its path, as under a Windows user "Anna Smith": it goes through with the
# release build, which nothing has to be compiled for; a build here is refused, as make splits paths at spaces.  The
# repository is a copy of this tree, GitHub and the release are stand-ins: no network, no Echo.
cd "$(dirname "$0")/../.."; ROOT=$PWD; Q=$(mktemp -d); trap 'rm -rf "$Q"' EXIT; fail=0
ok_() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; tail -15 $Q/out; echo; fail=1; fi; }

mkdir -p $Q/src $Q/bin $Q/rel "$Q/Anna Smith"
git ls-files -z -- .gitignore LICENSE NOTICE scripts devices keys tools wakealign src/third_party | xargs -0 cp --parents -t $Q/src
( cd $Q/src && git init -q && git add -A && git -c user.name=t -c user.email=t@t -c commit.gpgsign=false commit -qm x )
cat > $Q/bin/curl <<'EOF'
#!/bin/sh
# the release of the commit here, as GitHub tells it, and its files from $FAKE_RELEASE
[ -z "$FAKE_OFFLINE" ] || exit 22
out= prev=
for a; do [ "$prev" != -o ] || out=$a; prev=$a; done
case "$a" in
*/git/ref/tags/*) printf '"sha": "%s"\n' "$(git rev-parse HEAD)";;
*/Magisk-*.apk) cp "$FAKE_RELEASE/magisk.apk" "$out";;
*/releases/download/*) cp "$FAKE_RELEASE/${a##*/}" "$out";;
*) exit 22;;
esac
EOF
printf '#!/bin/sh\nexit 1\n' > $Q/bin/adb
for t in unzip sha256sum python3; do command -v $t > /dev/null || cp $Q/bin/adb $Q/bin/$t; done
chmod +x $Q/bin/*
export PATH=$Q/bin:$PATH HOME="$Q/Anna Smith" FAKE_RELEASE=$Q/rel FAKE_OFFLINE=
unset DEVICE PREBUILT ANDROID_SERIAL
dir="$HOME/echo-dot-assist"
git clone -q $Q/src "$dir"

# setsid: no terminal to ask on, so nothing waits for a key
( cd "$dir" && setsid -w bash scripts/setup.sh biscuit --dry-run ) > $Q/out 2>&1
ok_ $? "a dry run in \"Anna Smith\""
grep -q "GitHub has a release build" $Q/out && grep -q "scripts/install-system.sh" $Q/out; ok_ $? "with the release build, to the last step"

# a real run up to the question before anything touches the Echo: the progress file is written and read here.  "y" for
# the virtual machine's question where there is one, "no" for the start
( cd "$dir" && printf 'y\nno\n' | timeout 30 script -qec "bash scripts/setup.sh biscuit" /dev/null ) > $Q/out 2>&1
grep -q "Nothing done" $Q/out && ! grep -q "ambiguous redirect" $Q/out && [ -f "$dir/build/biscuit/setup.done" ]
ok_ $? "the progress file is in the folder"

# the release's binaries, verified and packed for an update, as scripts/ota-push.sh does it
mkdir -p $Q/bins "$dir/secrets"
for f in hassmic runas plugrun otatool; do echo $f > $Q/bins/$f; done
( cd "$dir" && python3 scripts/otatool.py keygen $Q/release.key secrets/release.pub &&
  python3 scripts/otatool.py pack $Q/release.key 2026.01.01.000000 $Q/rel/hassmic-biscuit.bundle $Q/bins/* &&
  echo RELEASE_PUB=secrets/release.pub > secrets/fork.conf &&
  python3 scripts/otatool.py keygen secrets/update.key secrets/update.pub &&
  DEVICE=biscuit PREBUILT=1 bash -c '. scripts/lib/device.sh; . scripts/lib/build.sh; device_load; build_binaries &&
      scripts/bundle.sh secrets/update.key "$(build_version)"' &&
  [ -s build/biscuit/hassmic.bundle.sig ] ) > $Q/out 2>&1
ok_ $? "the release downloaded, verified and packed there"

# magiskpolicy out of Magisk's APK without unzip, which not every Git for Windows has (issue #474): the setup asks for it
# only to build here
mkdir -p $Q/nozip; printf '#!/bin/sh\necho "unzip was called" >&2; exit 1\n' > $Q/nozip/unzip; chmod +x $Q/nozip/unzip
head -c 100000 /dev/urandom > $Q/policy
python3 -c 'import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED) as z: z.write(sys.argv[2], "lib/armeabi-v7a/libmagiskpolicy.so")' $Q/rel/magisk.apk $Q/policy
( cd "$dir" && PATH=$Q/nozip:$PATH DEVICE=biscuit bash -c '. scripts/lib/device.sh; . scripts/lib/setup.sh; device_load
      task() { shift; "$@"; }
      MAGISK_SHA256=$(sha256sum < $1 | cut -c1-64) MAGISKPOLICY_SHA256=$(sha256sum < $2 | cut -c1-64)
      magiskpolicy_get && cmp $2 $SEPOLICY_TOOL && [ ! -e toolchain/Magisk-v30.7.apk ]' sh $Q/rel/magisk.apk $Q/policy ) > $Q/out 2>&1
ok_ $? "magiskpolicy without unzip"
! grep -n 'BUILD_MODE" = prebuilt.*need_tools.*unzip' devices/{biscuit,donut,radar,cupcake}/setup.sh > $Q/out
ok_ $? "the Dots, the Echo 2 and the Input ask for no unzip with the release build"

# no release build to be had: it would be built here
( cd "$dir" && FAKE_OFFLINE=1 setsid -w bash scripts/setup.sh biscuit --dry-run ) > $Q/out 2>&1
[ $? != 0 ] && grep -q "has a space in it" $Q/out && ! grep -q "echo prebuilt" $Q/out
ok_ $? "a build here is refused, and says why, without a release build there is not"
# for real, in the tools step (something in setup.done: past the question at the start)
echo started > "$dir/build/biscuit/setup.done"
( cd "$dir" && printf 'y\n' | FAKE_OFFLINE=1 timeout 30 script -qec "bash scripts/setup.sh biscuit" /dev/null ) > $Q/out 2>&1
grep -q "has a space in it" $Q/out && [ ! -e "$dir/build/biscuit/setup.build" ]; ok_ $? "a refused build is not kept as the choice"
# past the tools step: no build chosen, refused before anything is downloaded for it; the step passed over is written down
( cd "$dir" && printf 'y\n' | timeout 30 script -qec "bash scripts/setup.sh biscuit --from files" /dev/null ) > $Q/out 2>&1
grep -q "has a space in it" $Q/out && ! grep -q "NDK" $Q/out && grep -qx tools "$dir/build/biscuit/setup.done"
ok_ $? "--from past the tools step is refused at once, and the progress written"

# the same in the other scripts, with the NDK there
mkdir -p "$dir/toolchain/android-ndk-r21e"
( cd "$dir" && DEVICE=biscuit PREBUILT=0 bash -c '. scripts/lib/device.sh; . scripts/lib/build.sh; device_load; build_binaries' ) > $Q/out 2>&1
[ $? != 0 ] && grep -q "has a space in it" $Q/out && [ -f "$dir/build/biscuit/hassmic" ]
ok_ $? "build_binaries refuses it too, and leaves the release's files"

# a build chosen before the folder came here: refused, and the way out it names works
echo source > "$dir/build/biscuit/setup.build"
( cd "$dir" && setsid -w bash scripts/setup.sh biscuit --dry-run ) > $Q/out 2>&1
[ $? != 0 ] && grep -q "echo prebuilt > build/biscuit/setup.build" $Q/out; ok_ $? "a build chosen earlier is refused, with the way out"
( cd "$dir" && echo prebuilt > build/biscuit/setup.build && setsid -w bash scripts/setup.sh biscuit --dry-run ) > $Q/out 2>&1
ok_ $? "the way out works"

# Windows has only the release's, whatever a run on Linux left in the folder
mkdir -p $Q/win
printf '#!/bin/sh\n[ "$*" != -s ] || { echo MINGW64_NT-10.0; exit; }\nPATH=${PATH#*:} exec uname "$@"\n' > $Q/win/uname; chmod +x $Q/win/uname
echo source > "$dir/build/biscuit/setup.build"
( cd "$dir" && PATH=$Q/win:$PATH setsid -w bash scripts/setup.sh biscuit --dry-run ) > $Q/out 2>&1
[ $? = 0 ] && ! grep -q "has a space in it" $Q/out; ok_ $? "on Windows a build chosen on Linux does not count"

exit $fail
