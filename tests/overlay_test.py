#!/usr/bin/env python3
"""scripts/overlay.py: the layer firebreak bakes into an Echo Dot 5's or 4's rooted image, an Echo 4's or an Echo Pop's
(devices/cannoli/README.md, devices/brownie/README.md, devices/laser/README.md, devices/churro/README.md), packed
from a bundle as scripts/otatool.py makes one and read back as firebreak reads it (its firebreak/overlay.py, which is
not here: what it takes is spelled out in full).  The chain the manifest names is install-system.sh's for the Dot, and
the files it reads are in this tree.  The manifest names the Fire OS build the layer is made for, as firebreak asks:
the bundle's device.conf's word, its FIRMWARE_FILE."""
import hashlib, json, os, subprocess, sys, tempfile, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PY = sys.executable
O = [PY, os.path.join(ROOT, "scripts/otatool.py")]
L = [PY, os.path.join(ROOT, "scripts/overlay.py")]


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond: check.failed = True
check.failed = False


def run(argv):
    return subprocess.run(argv, capture_output=True, text=True)


def read(path):
    with open(path, "rb") as f: return f.read()


def pack(t, files, version="2026.12.01.101112+cannoli8349-0123456789abcdef"):
    """a bundle signed with a throwaway key; files as (name, mode, bytes)"""
    held = os.path.join(t, "held")
    os.mkdir(held)
    args = []
    for name, mode, data in files:
        with open(os.path.join(held, name), "wb") as f: f.write(data)
        args.append(f"{held}/{name}:{mode:o}")
    run(O + ["keygen", f"{t}/key", f"{t}/key.pub"])
    run(O + ["pack", f"{t}/key", version, f"{t}/hassmic.bundle", *args])
    return read(f"{t}/key.pub")


def layer(t, name="one"):
    """the layer packed from t/hassmic.bundle with t/owner.pub: (manifest, members)"""
    out = os.path.join(t, name + ".zip")
    done = run(L + ["pack", f"{t}/hassmic.bundle", out, f"{t}/owner.pub"])
    check(done.returncode == 0 and done.stderr == "", f"pack {name}: exit {done.returncode}, says {done.stdout.strip()}")
    with zipfile.ZipFile(out) as z:
        return json.loads(z.read("overlay.json")), {i.filename: z.read(i) for i in z.infolist()}, read(out)


FILES = [("hassmic", 0o755, b"\x7fELF the daemon" * 9), ("runas", 0o755, b"runas"), ("hassmic.rc", 0o644, b"on boot\n    setprop x 1\n"),
         ("main.sh", 0o755, b"#!/system/bin/sh\n"), ("device.conf", 0o644, b"PRODUCT=cannoli\nLAYER=1      # firebreak's\n"
          b"FIRMWARE_FILE=update-kindle-cannoli-NS6575_user_8349_0013323246980.bin\n"), ("alexa-de-DE.wa", 0o644, bytes(2048))]
TREE = {"cannoli.rules": "devices/cannoli/sepolicy.rules", "hassmic.rules": "scripts/system/sepolicy-hassmic.rules",
        "sepolicy-mirror.sh": "scripts/system/sepolicy-mirror.sh"}

with tempfile.TemporaryDirectory() as t:
    owner = pack(t, FILES)
    with open(f"{t}/owner.pub", "wb") as f: f.write(owner)
    manifest, members, first = layer(t)
    files = {f["path"]: f for f in manifest["files"]}

    check((manifest["format"], manifest["name"], manifest["version"]) == (1, "echo-dot-assist", "2026.12.01.101112+cannoli8349-0123456789abcdef") and
          manifest["imports"] == ["init.hassmic.rc"], "the format, the port's name, the bundle's version and the one import")
    check(manifest["policy"] == [{"rules": "cannoli.rules"}, {"mirror": "sepolicy-mirror.sh"}, {"rules": "hassmic.rules"}, {"mirror": "sepolicy-mirror.sh"}],
          "the policy chain is install-system.sh's: the model's rules, hassmic's, each with the mirror's after it")
    check(manifest["build"] == "8349" and isinstance(manifest["build"], str) and manifest["build"].isprintable() and len(manifest["build"]) <= 16 and
          "cannoli, Fire OS 8349, version" in run(L + ["pack", f"{t}/hassmic.bundle", f"{t}/said.zip", f"{t}/owner.pub"]).stdout,
          "the Fire OS build the layer is made for is named, as firebreak reads it: the _user_<build>_ of the bundle's device.conf FIRMWARE_FILE, and said")
    want = {f"system/hassmic/{name}": (f"{mode:o}", "system/bin") for name, mode, data in FILES if name != "hassmic.rc"}
    want.update({"system/hassmic/update.pub": ("644", "system/bin"), "system/hassmic/VERSION": ("644", "system/bin"), "init.hassmic.rc": ("644", "init.rc")})
    got = {path: (f["mode"], f["like"]) for path, f in files.items()}
    check(got == want and len(files) == len(want), "every file of the bundle but hassmic.rc under /system/hassmic with its mode, update.pub and VERSION beside it, hassmic.rc as /init.hassmic.rc")
    check(all(f["member"] == f["path"].split("/")[-1] for f in manifest["files"] if f["path"] != "init.hassmic.rc") and
          files["init.hassmic.rc"]["member"] == "hassmic.rc", "each file's member is its own name, but init.hassmic.rc's, which is hassmic.rc")
    check(all(members[name] == data for name, mode, data in FILES) and members["update.pub"] == owner and
          members["VERSION"] == b"2026.12.01.101112+cannoli8349-0123456789abcdef", "the members are the bundle's files as they are, the owner's key, the version line")
    check(all(members[name] == read(os.path.join(ROOT, path)) for name, path in TREE.items()), "the rules and the mirror script are this tree's files")
    # what firebreak's reader takes of each path and name
    import re
    P = re.compile(r"[A-Za-z0-9_][A-Za-z0-9._+@-]*(?:/[A-Za-z0-9_][A-Za-z0-9._+@-]*)*")
    check(all(P.fullmatch(path) and not path.startswith("/") and ".." not in path.split("/") for path in files) and
          all(0 <= int(f["mode"], 8) <= 0o7777 for f in manifest["files"]) and len(manifest["version"]) <= 64 and manifest["version"].isprintable(),
          "paths relative and inside the image, modes and the version as firebreak reads them")
    check(sorted(members) == sorted([i.filename for i in zipfile.ZipFile(f"{t}/one.zip").infolist()]) and
          all(i.date_time == (1980, 1, 1, 0, 0, 0) for i in zipfile.ZipFile(f"{t}/one.zip").infolist()), "members sorted, one fixed time")
    _, _, again = layer(t, "two")
    check(hashlib.sha256(first).hexdigest() == hashlib.sha256(again).hexdigest(), "the same bundle gives the same layer, byte for byte")
    check(os.stat(f"{t}/one.zip").st_mode & 0o777 == 0o644 and read(f"{t}/one.zip") == first, "the layer is rewritten in place, readable by all")

    # the update key is the key the bundle is signed with
    sys.path.insert(0, os.path.join(ROOT, "scripts")); import overlay
    release = os.path.join(ROOT, "keys/release.pub")
    done = run(L + ["pack", f"{t}/hassmic.bundle", f"{t}/project.zip"])
    with zipfile.ZipFile(f"{t}/project.zip") as z: mine = z.read("update.pub")
    check(done.returncode == 0 and mine == read(release) and len(mine) == 32 and "release key" in done.stdout,
          "a bundle no secrets/update.pub here signed gets the release key's public half, keys/release.pub")
    run(O + ["keygen", f"{t}/other.key", f"{t}/other.pub"])
    chosen = overlay.update_key(f"{t}/hassmic.bundle", None, owner=f"{t}/key.pub", release=release)
    check(chosen == (f"{t}/key.pub", f"the owner's, {t}/key.pub: it signed this bundle"),
          "the key where the owner's update key lives, when its signature is on the bundle")
    chosen = overlay.update_key(f"{t}/hassmic.bundle", None, owner=f"{t}/other.pub", release=release)
    check(chosen == (release, "the release key's public half"), "the release key's public half when the owner's did not sign the bundle")
    check(overlay.update_key(f"{t}/hassmic.bundle", "keys/release.pub") == (release, "named") and
          overlay.release_pub() == release, "a named key is taken as named; RELEASE_PUB is read as device.sh reads it")
    done = run(L + ["pack", f"{t}/hassmic.bundle", f"{t}/mine.zip", f"{t}/key.pub"])
    with zipfile.ZipFile(f"{t}/mine.zip") as z: mine = z.read("update.pub")
    check(done.returncode == 0 and mine == owner, "the key named goes in")

    # what is refused
    without = os.path.join(t, "no-rc")
    os.mkdir(without)
    pack(without, [f for f in FILES if f[0] != "hassmic.rc"])
    done = run(L + ["pack", f"{without}/hassmic.bundle", f"{without}/x.zip", f"{t}/owner.pub"])
    check(done.returncode == 1 and "no hassmic.rc" in done.stderr, "a bundle without hassmic.rc")
    with open(f"{t}/short.pub", "wb") as f: f.write(owner[:31])
    done = run(L + ["pack", f"{t}/hassmic.bundle", f"{t}/x.zip", f"{t}/short.pub"])
    check(done.returncode == 1 and "not a public key" in done.stderr and not os.path.exists(f"{t}/x.zip"), "a key that is not 32 bytes")
    zero = os.path.join(t, "zero.pub")
    with open(zero, "wb") as f: f.write(bytes(32))
    done = run(L + ["pack", f"{t}/hassmic.bundle", f"{t}/x.zip", zero])
    check(done.returncode == 1 and "not a public key" in done.stderr, "the key under which any signature holds")
    clash = os.path.join(t, "clash")
    os.mkdir(clash)
    pack(clash, [*FILES, ("VERSION", 0o644, b"1")])
    done = run(L + ["pack", f"{clash}/hassmic.bundle", f"{clash}/x.zip", f"{t}/owner.pub"])
    check(done.returncode == 1 and "VERSION" in done.stderr, "a bundle naming a file of the layer's own")
    done = run(L + ["pack", f"{t}/key.pub", f"{t}/x.zip", f"{t}/owner.pub"])
    check(done.returncode == 1 and "not a bundle" in done.stderr, "a file that is no bundle")
    done = run(L + ["pack"])
    check(done.returncode == 2 and "usage" in done.stderr, "the usage")
    # the model is the bundle's device.conf's: the Echo Dot 4's rules for its bundle, nothing for a model without a layer
    def conf_case(name, conf):
        d = os.path.join(t, name)
        os.mkdir(d)
        pack(d, [f for f in FILES if f[0] != "device.conf"] + ([("device.conf", 0o644, conf)] if conf is not None else []))
        return d, run(L + ["pack", f"{d}/hassmic.bundle", f"{d}/x.zip", f"{t}/owner.pub"])
    d, done = conf_case("brownie", b'PRODUCT="brownie"\nLAYER=1\nFIRMWARE_FILE=update-kindle-brownie_mt8512_nand-NS6575_user_8349_0013323246980.bin\n')
    with zipfile.ZipFile(f"{d}/x.zip") as z:
        bm = json.loads(z.read("overlay.json"))
        check(done.returncode == 0 and bm["policy"][0] == {"rules": "brownie.rules"} and "cannoli.rules" not in z.namelist() and
              z.read("brownie.rules") == read(os.path.join(ROOT, "devices/brownie/sepolicy.rules")) and
              z.read("hassmic.rules") == read(os.path.join(ROOT, TREE["hassmic.rules"])),
              "a brownie bundle: brownie's rules as brownie.rules, first in the chain, cannoli's not there")
        check(bm["build"] == "8349", "a brownie bundle: the build of brownie's own FIRMWARE_FILE")
    d, done = conf_case("ganache", b'PRODUCT=ganache\nLAYER=1\nFIRMWARE_FILE=update-kindle-ganache_mt8512_nand-NS6575_user_8349_0013323246980.bin\n')
    with zipfile.ZipFile(f"{d}/x.zip") as z:
        gm = json.loads(z.read("overlay.json"))
        check(done.returncode == 0 and gm["policy"][0] == {"rules": "ganache.rules"} and "cannoli.rules" not in z.namelist() and
              z.read("ganache.rules") == read(os.path.join(ROOT, "devices/ganache/sepolicy.rules")) and
              z.read("hassmic.rules") == read(os.path.join(ROOT, TREE["hassmic.rules"])) and gm["build"] == "8349",
              "a ganache bundle: ganache's rules as ganache.rules, first in the chain, cannoli's not there, and the build of ganache's own FIRMWARE_FILE")
    d, done = conf_case("churro", b'PRODUCT=churro\nLAYER=1\nFIRMWARE_FILE=update-kindle-churro-NS6575_user_8349_0013323246980.bin\n')
    with zipfile.ZipFile(f"{d}/x.zip") as z:
        cm = json.loads(z.read("overlay.json"))
        check(done.returncode == 0 and cm["policy"][0] == {"rules": "churro.rules"} and "cannoli.rules" not in z.namelist() and
              z.read("churro.rules") == read(os.path.join(ROOT, "devices/churro/sepolicy.rules")) and
              z.read("hassmic.rules") == read(os.path.join(ROOT, TREE["hassmic.rules"])) and cm["build"] == "8349",
              "a churro bundle: churro's rules as churro.rules, first in the chain, cannoli's not there, and the build of churro's own FIRMWARE_FILE")
    d, done = conf_case("laser", b'PRODUCT=laser\nLAYER=1\nFIRMWARE_FILE=update-kindle-laser_mt8512-NS6575_user_8349_0013323246980.bin\n')
    with zipfile.ZipFile(f"{d}/x.zip") as z:
        lm = json.loads(z.read("overlay.json"))
        check(done.returncode == 0 and lm["policy"][0] == {"rules": "laser.rules"} and "cannoli.rules" not in z.namelist() and
              z.read("laser.rules") == read(os.path.join(ROOT, "devices/laser/sepolicy.rules")) and
              z.read("hassmic.rules") == read(os.path.join(ROOT, TREE["hassmic.rules"])) and lm["build"] == "8349",
              "a laser bundle: laser's rules as laser.rules, first in the chain, cannoli's not there, and the build of laser's own FIRMWARE_FILE")
    # the build is the bundle's word: a bundle worked out against another update names that one, whichever the model is
    d, done = conf_case("newer", b"PRODUCT=cannoli\nLAYER=1\nFIRMWARE_FILE=update-kindle-cannoli-NS65751_user_8888_0013759592580.bin   # a comment\n")
    with zipfile.ZipFile(f"{d}/x.zip") as z:
        nm = json.loads(z.read("overlay.json"))
        check(done.returncode == 0 and nm["build"] == "8888", "a bundle pinned to another update names that build: 8888")
    for name, conf in (("nofirmware", b"PRODUCT=cannoli\nLAYER=1\n"), ("nobuild", b"PRODUCT=cannoli\nLAYER=1\nFIRMWARE_FILE=full-image.bin\n")):
        _, done = conf_case(name, conf)
        check(done.returncode == 1 and "names no Fire OS build" in done.stderr, f"a device.conf that names no Fire OS build ({name})")
    _, done = conf_case("donut", b"PRODUCT=donut_puffin\n")
    check(done.returncode == 1 and "no LAYER=1" in done.stderr, "a bundle of a model without a layer (donut)")
    _, done = conf_case("nolayer", b"PRODUCT=cannoli\nLAYER=0\n")
    check(done.returncode == 1 and "no LAYER=1" in done.stderr, "LAYER other than 1")
    _, done = conf_case("noconf", None)
    check(done.returncode == 1 and "no device.conf" in done.stderr, "a bundle without device.conf")
    _, done = conf_case("stranger", b"PRODUCT=nowhere\nLAYER=1\n")
    check(done.returncode == 1 and "names the bundle's product nowhere" in done.stderr, "a product no devices/*/device.conf names")
    # every model whose device.conf says LAYER=1 has the rules the layer takes
    for c in sorted(os.listdir(os.path.join(ROOT, "devices"))):
        conf = os.path.join(ROOT, "devices", c, "device.conf")
        if os.path.isfile(conf) and overlay.conf_var(read(conf), "LAYER") == "1":
            check(os.path.isfile(os.path.join(ROOT, "devices", c, "sepolicy.rules")) and overlay.conf_var(read(conf), "PRODUCT") == c and
                  os.path.isfile(os.path.join(ROOT, "devices", c, "prepare.sh")) and overlay.fireos_build(read(conf)).isdigit(),
                  f"{c}: a layer's model has sepolicy.rules and prepare.sh, PRODUCT is its codename, and its device.conf names a Fire OS build")
    # what the mirror makes of rules magiskpolicy printed: su's attributes and what others may do to su go to hassmic;
    # the domains su goes into on exec, unless permissive; nothing of su's own rules, and no name with a dash in it
    printed = os.path.join(t, "printed.rules")
    with open(printed, "w") as f: f.write(
        "permissive su\npermissive permdomain\ntype su\nattribute a_domain\ntype su { a_domain }\n"
        "allow amakit_server su unix_stream_socket connectto\nallow su su process setcurrent\nallow su system_file file read\n"
        "type_transition su system process init\ntype_transition su foo_data_file process permdomain\n"
        "allow neo-service-coordinator su dir search\n")
    mirror = run(["sh", os.path.join(ROOT, TREE["sepolicy-mirror.sh"]), printed])
    check(mirror.returncode == 0 and mirror.stdout == "typeattribute hassmic { a_domain }\n"
          "allow amakit_server hassmic unix_stream_socket connectto\n"
          "type_transition hassmic system process init\nallow hassmic init process { transition siginh rlimitinh noatsecure }\n",
          "the mirror script, on printed rules, as install-system.sh relies on it")
    empty = run(["sh", os.path.join(ROOT, TREE["sepolicy-mirror.sh"]), os.path.join(t, "key.pub") + "/nowhere"])
    check(empty.returncode == 1 and "no rules" in empty.stderr, "the mirror script refuses a rules file it cannot read")

# the chain's files are there and the mirror script parses as the PC runs it (sh), as on the Echo
check(all(os.path.isfile(os.path.join(ROOT, path)) for path in TREE.values()) and
      run(["sh", "-n", os.path.join(ROOT, TREE["sepolicy-mirror.sh"])]).returncode == 0, "the chain's files are in the tree; the mirror script parses")

print("FAILED" if check.failed else "passed", "overlay")
sys.exit(1 if check.failed else 0)
