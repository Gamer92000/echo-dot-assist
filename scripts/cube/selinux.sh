#!/system/bin/sh
# Apply EDA's policy to the running kernel only. No partition or global enforcement changes.
# Removing the Cube startup hook and rebooting removes these additions.
set -eu
d=${0%/*}
[ "$(getenforce)" = Enforcing ] || { echo 'Cube sandbox requires enforcing SELinux' >&2; exit 1; }
command -v magiskpolicy >/dev/null || { echo 'Cube sandbox requires magiskpolicy' >&2; exit 1; }
[ -s "$d/sepolicy.rules" ] && [ -s "$d/sepolicy-mirror.sh" ] && [ -x "$d/runas" ] && [ -x "$d/plugrun" ] || exit 1
umask 077
t=$(mktemp -d /dev/cube-assist-policy.XXXXXX)
trap 'rm -f "$t/policy" "$t/log" "$t/errors" "$t/live" "$t/base" "$t/mirror"; rmdir "$t"' EXIT
trap 'exit 1' HUP INT TERM
# magiskpolicy can return success after dropping a bad rule. Compile first, accepting
# only its exact diagnostics for types already declared by an earlier service start.
magiskpolicy --print-rules > "$t/live"
# A restart must not mirror our own earlier additions back into the policy.
grep -v hassmic "$t/live" > "$t/base"
sh "$d/sepolicy-mirror.sh" "$t/base" > "$t/mirror"
magiskpolicy --apply "$d/sepolicy.rules" --apply "$t/mirror" --save "$t/policy" > "$t/log" 2>&1 || { cat "$t/log" >&2; exit 1; }
sed '/^Type hassmic already exists$/d; /^Type hassmic_plugin_type already exists$/d; /^Type hassmic_plugin already exists$/d; /^Type hassmic_plugin_file already exists$/d' "$t/log" > "$t/errors"
[ ! -s "$t/errors" ] || { cat "$t/errors" >&2; exit 1; }
magiskpolicy --load "$t/policy" --live
# Upstream runas deliberately falls back on old policies; this installation must not.
context=$("$d/runas" -Z u:r:hassmic:s0 root root /system/bin/cat /proc/self/attr/current)
[ "$context" = u:r:hassmic:s0 ] || { echo 'Cube sandbox domain transition failed' >&2; exit 1; }
echo 'EDA SELinux policy loaded; hassmic domain verified'
