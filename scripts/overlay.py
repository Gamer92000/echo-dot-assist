#!/usr/bin/env python3
"""overlay.py, the PC side: the port's layer for firebreak, in Python's standard library only.

  overlay.py pack BUNDLE OUT.zip [UPDATE_PUB]    OUT.zip = what `firebreak unlock --device <codename> --overlay OUT.zip`
                                                 bakes into the rooted system image it builds on the computer

The models firebreak roots (device.conf LAYER=1: the Echo Dot 5, `cannoli`, the Echo Dot 4, `brownie`, which has
cannoli's storage and boot chain, the Echo 4, `laser`, on eMMC, the Echo Dot 4 with clock, `ganache`, brownie's
platform with the clock display, and the Echo Pop, `churro`, cannoli's platform with a 5-LED ring, whose routes in
gamer-firebreak are to come) are rooted with nothing to build (firebreak,
devices/<codename>/README.md): firebreak takes Amazon's stock system image, makes the edits the OS builder made, and
writes it; that image is plain rooted stock unless it is given a
layer.  A layer is a ZIP with an overlay.json (firebreak/overlay.py says what it reads): the files to add, each taking
its owner and its SELinux label from a node the image holds, the init files to import, and the policy to apply after
firebreak's root rules.  This one holds what the OS builders baked in for --port (cannoli-os-builder's and
laser-os-builder's system.py, install_port and root_policy: the same files, places and modes, so the factory copy a
boot falls back to is the set an update installs):

  /system/hassmic/<name>   every file of the update bundle but hassmic.rc, with the mode the bundle gives it
  /system/hassmic/update.pub  the key the bundle is signed with (update_key below): nothing is installed on the Echo
                           without that file, and a pushed bundle has to verify under it
  /system/hassmic/VERSION  the bundle's version line
  /init.hassmic.rc         hassmic.rc, imported by init.rc after firebreak's own file
  policy                   the chain install-system.sh applies on the Dot: the model's rules and then hassmic's own
                           (devices/<codename>/sepolicy.rules as <codename>.rules, scripts/system/sepolicy-hassmic.rules), each followed by
                           what scripts/system/sepolicy-mirror.sh makes of the policy as it stands then; the mirror
                           script runs on the computer firebreak runs on
  build                    the Fire OS the layer is made for, as `firebreak builds` names them (8349): a port is
                           worked out against one system's programs, so firebreak refuses a layer that names none, and
                           puts the build a layer names on the Echo before it bakes the layer in, whatever the Echo
                           held.  The bundle's own word too: the `_user_<build>_` of its device.conf's FIRMWARE_FILE,
                           the stock update devices/<codename>/device.conf pins (fireos_build below)

The layer of a bundle is the same bytes whoever packs it (sorted members, one fixed time): CI holds the release job's
to the build job's, as it does the bundle.  The model is the bundle's own word: its device.conf's PRODUCT, the folder
of devices/ whose device.conf names that product, and only one whose device.conf in the bundle says LAYER=1.
"""
import json, os, re, sys, zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from otatool import check, die, slurp, weak

NAME = "echo-dot-assist"
OWNER = "secrets/update.pub"                # the owner's update key: the public half of secrets/update.key
PLACE = "system/hassmic"
# what the policy steps read, in this tree, beside the model's rules (tree() adds them)
SHARED = {"hassmic.rules": "scripts/system/sepolicy-hassmic.rules",
          "sepolicy-mirror.sh": "scripts/system/sepolicy-mirror.sh"}
ROOT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
STAMP = (1980, 1, 1, 0, 0, 0)              # ZIP's epoch: the files' times are not the layer's


def bundle(path):
    """BUNDLE as firebreak's OS builder read it (cannoli_os/system.py read_bundle): the version line and every file
    as (name, octal mode, bytes); anything else ends the packing, as it does a build."""
    data = slurp(path)
    head = re.match(rb"version ([^\x00-\x1f\x7f]{1,63})\n", data[7:])
    if not data.startswith(b"HMOTA1\n") or head is None:
        die(f"{path}: not a bundle with a version line")
    version, files, at, seen = head.group(1), [], 7 + head.end(), set()
    while not data.startswith(b"end\n", at):
        nl = data.find(b"\n", at)
        f = re.fullmatch(rb"file ([A-Za-z0-9._-]{1,64}) ([0-7]{3,4}) ([0-9]{1,10})", data[at:nl]) if nl > at else None
        if not f or f.group(1).startswith(b".") or int(f.group(2), 8) not in (0o644, 0o755):
            die(f"{path}: malformed entry at byte {at}")
        size = int(f.group(3))
        if nl + 1 + size > len(data) or f.group(1) in seen:
            die(f"{path}: a file cut short or named twice: {f.group(1).decode()}")
        seen.add(f.group(1))
        files.append((f.group(1).decode(), f.group(2).decode(), data[nl + 1:nl + 1 + size]))
        at = nl + 1 + size
    if data[at:] != b"end\n" or not files:
        die(f"{path}: the bundle ends badly")
    return version.decode(), files


def conf_var(text, name):
    """a variable of a device.conf as sh reads the plain ones: NAME=value or NAME="value", a comment after it"""
    found = re.search(rb'^' + name.encode() + rb'=("?)([A-Za-z0-9._/-]*)\1[ \t]*(?:#.*)?$', text, re.M)
    return found[2].decode() if found else None


def conf_of(files):
    """the bundle's device.conf, as the bundle carries it: the model's word for what it is and which stock update it was
worked out against"""
    conf = {name: data for name, _, data in files}.get("device.conf")
    if conf is None:
        die("the bundle carries no device.conf: which model it is for is its word")
    return conf


def fireos_build(conf):
    """the Fire OS build the layer is made for, as `firebreak builds` names it: the `_user_<build>_` of the device.conf's
FIRMWARE_FILE, the stock update the model was worked out against (cannoli's update-kindle-cannoli-NS6575_user_8349_…: 8349)"""
    firmware = conf_var(conf, "FIRMWARE_FILE")
    found = re.search(r"_user_(\d+)_", firmware or "")
    if found is None:
        die("the bundle's device.conf names no Fire OS build: no FIRMWARE_FILE with _user_<build>_ in it"
            + (f", but {firmware}" if firmware else ""))
    return found[1]


def model(conf):
    """the codename of the model a bundle's device.conf is for (its PRODUCT), which must have a layer (LAYER=1)"""
    product = conf_var(conf, "PRODUCT")
    if conf_var(conf, "LAYER") != "1":
        die(f"the bundle's model ({product or '?'}) is not one firebreak roots: its device.conf has no LAYER=1")
    devices = os.path.join(ROOT, "devices")
    for codename in sorted(os.listdir(devices)):
        path = os.path.join(devices, codename, "device.conf")
        if product and os.path.isfile(path) and conf_var(slurp(path), "PRODUCT") == product:
            return codename
    die(f"no devices/*/device.conf names the bundle's product {product or '(none)'}")


def tree(codename):
    """the files the policy steps read, as the layer's members, and the chain that names them"""
    rules = codename + ".rules"
    return ({rules: f"devices/{codename}/sepolicy.rules", **SHARED},
            [{"rules": rules}, {"mirror": "sepolicy-mirror.sh"}, {"rules": "hassmic.rules"}, {"mirror": "sepolicy-mirror.sh"}])


def release_pub():
    """RELEASE_PUB as scripts/lib/device.sh release_load reads it: keys/release.conf, a fork's secrets/fork.conf over
    it; the path, in this tree"""
    named = None
    for conf in ("keys/release.conf", "secrets/fork.conf"):
        path = os.path.join(ROOT, conf)
        if not os.path.isfile(path):
            continue
        with open(path, encoding="utf-8") as f:
            for line in f:
                found = re.match(r"RELEASE_PUB=([A-Za-z0-9._/-]+)\s*(?:#.*)?$", line)
                if found:
                    named = found[1]
    if named is None or not os.path.isfile(os.path.join(ROOT, named)):
        die("no RELEASE_PUB in keys/release.conf: the release key's public half")
    return os.path.join(ROOT, named)


def update_key(source, named=None, owner=None, release=None):
    """The update key the layer carries, as a path in this tree and where it comes from.

    The key the bundle is signed with, so that the Dot takes what the one who built the bundle signs after it (main.sh
    ota_watch: the owner's update.pub, beside the release key in release.pub).  Named: as named, relative to this tree
    (CI names the release key's public half, since its build job signs with a throwaway key).  Else the owner's
    secrets/update.pub when the bundle's signature, the .sig beside it, verifies under it: a bundle built and signed
    here, as scripts/port-bundle.sh signs it, with secrets/update.key.  Else the release key's public half: what CI
    signs a released bundle with, and what one downloaded from a release verifies against.
    """
    if named:
        return (named if os.path.isabs(named) else os.path.join(ROOT, named)), "named"
    sig, mine = source + ".sig", os.path.join(ROOT, owner or OWNER)
    if os.path.isfile(sig) and os.path.isfile(mine) and check(slurp(sig), slurp(mine), slurp(source)):
        return mine, "the owner's, " + (owner or OWNER) + ": it signed this bundle"
    return release or release_pub(), "the release key's public half"


def pack(source, out, named=None):
    """the layer of bundle `source` as `out`; the update key is `named`, or the bundle's own (update_key)"""
    key_path, why = update_key(source, named)
    key = slurp(key_path)
    if len(key) != 32 or weak(key):
        die(f"{key_path}: not a public key (32 bytes, a point of the right order)")
    version, files = bundle(source)
    if "hassmic.rc" not in [name for name, _, _ in files]:
        die(f"{source}: the bundle carries no hassmic.rc")
    conf = conf_of(files)
    codename, build = model(conf), fireos_build(conf)   # the model first: a bundle of one without a layer is refused as such
    members = {name: data for name, _, data in files}
    files_of_tree, policy = tree(codename)
    mine = sorted(set(members) & {"VERSION", "update.pub", "overlay.json", *files_of_tree})
    if mine:
        die(f"{source}: the bundle names a file of the layer's own: " + " ".join(mine))
    # the bundle's files as install_port places them; update.pub and VERSION after them, both 644; hassmic.rc as
    # init.rc's own kind of file.  Owner and label come from `like` as firebreak reads it: system/bin's and init.rc's
    entries = [{"path": f"{PLACE}/{name}", "member": name, "mode": mode, "like": "system/bin"}
               for name, mode, _ in files if name != "hassmic.rc"]
    entries += [{"path": f"{PLACE}/update.pub", "member": "update.pub", "mode": "644", "like": "system/bin"},
                {"path": f"{PLACE}/VERSION", "member": "VERSION", "mode": "644", "like": "system/bin"},
                {"path": "init.hassmic.rc", "member": "hassmic.rc", "mode": "644", "like": "init.rc"}]
    manifest = {"format": 1, "name": NAME, "version": version, "build": build, "files": entries,
                "imports": ["init.hassmic.rc"], "policy": policy}
    members.update({name: slurp(os.path.join(ROOT, path)) for name, path in files_of_tree.items()})
    members["update.pub"], members["VERSION"] = key, version.encode()
    members["overlay.json"] = json.dumps(manifest, indent=1, sort_keys=True).encode()
    if os.path.lexists(out):
        os.unlink(out)
    with zipfile.ZipFile(out, "x", zipfile.ZIP_DEFLATED) as z:
        for name in sorted(members):
            z.writestr(zipfile.ZipInfo(name, STAMP), members[name])
    os.chmod(out, 0o644)
    print(f"{out}: {codename}, Fire OS {build}, version {version}, {len(files)} files of the bundle, update key {key[:4].hex()} ({why}), {os.path.getsize(out)} bytes")


def main(a):
    if len(a) == 3 and a[0] == "pack":
        pack(a[1], a[2])
        return 0
    if len(a) == 4 and a[0] == "pack":
        pack(a[1], a[2], a[3])
        return 0
    print("usage: overlay.py pack BUNDLE OUT.zip [UPDATE_PUB]", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]) or 0)
