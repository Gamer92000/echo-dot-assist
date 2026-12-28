#!/bin/sh
# The PC's otatool (scripts/otatool.py) against the Echo's (src/tools/otatool.c, as build/otatool-host): the Echo only
# installs what its C copy verifies, so the two must agree on keys, signatures and the bundle format.  EdDSA signatures
# are deterministic: the same key and bundle give the same bytes from both.
cd "$(dirname "$0")/.."; T=$(mktemp -d); C=build/otatool-host; PY="python3 scripts/otatool.py"; fail=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fail=1; fi; }
make -s $C || exit 1
printf 'one\n' > $T/a.txt; head -c 300000 /dev/urandom > $T/blob; cp $C $T/tool

$C keygen $T/c.sec $T/c.pub; $PY keygen $T/p.sec $T/p.pub
[ "$(stat -c %a $T/p.sec)" = 600 ] && [ "$(stat -c %s $T/p.sec)" = 64 ] && [ "$(stat -c %s $T/p.pub)" = 32 ]; ok $? "keygen: 64-byte secret (0600), 32-byte public"
$C pack $T/c.sec 1.2.3+x $T/c.bundle $T/tool $T/a.txt:644 $T/blob:600 >/dev/null
$PY pack $T/c.sec 1.2.3+x $T/p.bundle $T/tool $T/a.txt:644 $T/blob:600 >/dev/null
cmp -s $T/c.bundle $T/p.bundle && cmp -s $T/c.bundle.sig $T/p.bundle.sig; ok $? "pack with C's key: bundle and signature byte for byte the same"
$PY pack $T/p.sec 4.5.6 $T/pp.bundle $T/tool $T/a.txt:644 >/dev/null
[ "$($C verify $T/p.pub $T/pp.bundle $T/pp.bundle.sig)" = 4.5.6 ]; ok $? "C verifies Python's key and signature"
[ "$($PY verify $T/c.pub $T/c.bundle $T/c.bundle.sig)" = 1.2.3+x ]; ok $? "Python verifies C's"
$C install $T/c.pub $T/p.bundle $T/p.bundle.sig $T/by-c >/dev/null && $PY install $T/c.pub $T/c.bundle $T/c.bundle.sig $T/by-py >/dev/null &&
    diff -r $T/by-c $T/by-py && [ "$(stat -c %a $T/by-py/tool $T/by-py/a.txt $T/by-py/blob $T/by-py/VERSION | tr '\n' ' ')" = "755 644 600 644 " ] &&
    [ "$(stat -c %a $T/by-c/blob)" = 600 ] && cmp -s $T/blob $T/by-py/blob; ok $? "install: the same files, contents and modes from both"
! $PY verify $T/p.pub $T/c.bundle $T/c.bundle.sig 2>/dev/null; ok $? "Python refuses another key's signature"
cp $T/c.bundle $T/bad.bundle; printf X | dd of=$T/bad.bundle bs=1 seek=40 conv=notrunc 2>/dev/null
! $PY verify $T/c.pub $T/bad.bundle $T/c.bundle.sig 2>/dev/null && ! $C verify $T/c.pub $T/bad.bundle $T/c.bundle.sig 2>/dev/null; ok $? "both refuse a tampered bundle"
! $PY install $T/c.pub $T/c.bundle $T/c.bundle.sig $T/by-py 2>/dev/null; ok $? "install refuses a DESTDIR that exists"
! $PY pack $T/c.sec 1 $T/x.bundle "$T/.hidden" 2>/dev/null; ok $? "pack refuses a name the Echo would refuse"
# a file whose first bytes are whitespace (the random blob above starts with one in 2 % of runs)
printf '\n \tws\n' > $T/ws; $PY pack $T/c.sec 1 $T/ws.bundle $T/ws:644 $T/a.txt:644 >/dev/null
$C install $T/c.pub $T/ws.bundle $T/ws.bundle.sig $T/ws-c >/dev/null && cmp -s $T/ws $T/ws-c/ws && cmp -s $T/a.txt $T/ws-c/a.txt
ok $? "install: a file starting with whitespace"
# Python on Windows has os.fchmod only from 3.13 on (issue #474)
python3 -c 'import os, sys; sys.path.insert(0, "scripts"); import otatool as o; vars(os).pop("fchmod", None); sys.exit(o.main(sys.argv[1:]))' \
    install $T/c.pub $T/c.bundle $T/c.bundle.sig $T/no-fchmod >/dev/null && diff -r $T/by-c $T/no-fchmod &&
    [ "$(stat -c %a $T/no-fchmod/tool $T/no-fchmod/blob | tr '\n' ' ')" = "755 600 " ]; ok $? "install: the same without os.fchmod"
# a key under which any signature holds (src/include/edkey.h: small order): the null signature (R the identity, s = 0)
# verifies under it for every bundle, and both refuse the key all the same: all zero (order 4), the identity
printf '\001' > $T/null.sig; head -c 63 /dev/zero >> $T/null.sig; head -c 32 /dev/zero > $T/zero.pub
printf '\001' > $T/id.pub; head -c 31 /dev/zero >> $T/id.pub
for k in zero id; do
    ! $PY verify $T/$k.pub $T/c.bundle $T/null.sig 2>/dev/null && ! $C verify $T/$k.pub $T/c.bundle $T/null.sig 2>/dev/null &&
        $PY verify $T/$k.pub $T/c.bundle $T/null.sig 2>&1 | grep -q "any signature holds" &&
        $C verify $T/$k.pub $T/c.bundle $T/null.sig 2>&1 | grep -q "any signature holds"; ok $? "both refuse a key of small order ($k) with the null signature"
done
python3 -c 'import sys; sys.path.insert(0, "scripts"); import otatool as o; sys.exit(not (o.weak(bytes(32)) and o.weak(b"\1" + bytes(31)) and not o.weak(o.key_pair(bytes(32))[1])))'; ok $? "otatool.py weak(): the all-zero key and the identity, never keygen's"
# R4 of a review of 3c5d7ff: six encodings Monocypher reads as points of small order (the C side refuses them, edkey.h)
# that decode() does not read at all; weak() took them for no weak key, and the Makefile and the index's tool for keys
for k in 0100000000000000000000000000000000000000000000000000000000000080 ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff \
         edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff \
         eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff; do
    python3 -c 'import sys; sys.path.insert(0, "scripts"); import otatool as o; sys.exit(not o.weak(bytes.fromhex(sys.argv[1])))' $k &&
        python3 -c 'import sys; open(sys.argv[2], "wb").write(bytes.fromhex(sys.argv[1]))' $k $T/nc.pub &&
        ! $PY verify $T/nc.pub $T/c.bundle $T/null.sig 2>/dev/null && ! $C verify $T/nc.pub $T/c.bundle $T/null.sig 2>/dev/null &&
        $PY verify $T/nc.pub $T/c.bundle $T/null.sig 2>&1 | grep -q "any signature holds" &&
        $C verify $T/nc.pub $T/c.bundle $T/null.sig 2>&1 | grep -q "any signature holds"; ok $? "weak() and both otatools: $k (Monocypher's small order, decode() no point) is no key"
done
# sdk/plugcheck.py takes its signatures through otatool.check: a listing and a manifest "signed" with the null signature
# under the identity as the key (under which, without the rule, it verifies for every text) are none
python3 -c 'import sys, hashlib, json; sys.path.insert(0, "sdk"); import plugcheck
m = {"id": "probe", "version": 1, "author_key": "01" + "00" * 31}; mj = json.dumps(m).encode()
text = b"hassmic plugin listing 2\nid probe\nversion 1\ntier official\nmanifest " + hashlib.blake2b(mj, digest_size=32).hexdigest().encode() + b"\nserial 1\n"
null = b"\1" + bytes(63)
f = {"manifest.json": mj, "listing.sig": null.hex().encode() + b"\n" + text}
sys.exit(not (plugcheck.listing_read(f, m, b"\1" + bytes(31)) is None and not plugcheck.otatool.check(null, b"\1" + bytes(31), plugcheck.SIGN_MANIFEST + mj)))'
ok $? "plugcheck.py: a listing and a manifest with the null signature under the identity as the key: none"
# chgrp (the device side's, main.sh's light ring live): a file's group by number; never 0, a name or what is not a file
: > $T/frame; $C chgrp $(id -g) $T/frame && [ "$(stat -c %g $T/frame)" = "$(id -g)" ]; ok $? "chgrp: a file's group by number"
! $C chgrp 0 $T/frame 2>/dev/null; ok $? "chgrp: never group 0"
! $C chgrp users $T/frame 2>/dev/null; ok $? "chgrp: a number only"
! $C chgrp $(id -g) $T 2>/dev/null; ok $? "chgrp: a file only"
rm -rf $T
[ $fail = 0 ] && echo "all good" || { echo FAILED; exit 1; }
