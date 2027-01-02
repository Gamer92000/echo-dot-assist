#!/usr/bin/env python3
"""Runs the PC tests, each in a network namespace of its own, and prints the log of each one that fails.

    tests/run.py [-j N] [-t secs] [--strict] [--skip name]... [--shard K/N] [--unit K/N] [name ...]
                                                     names: see TESTS (default all); -l lists them

The tests mostly wait (audio at real time, timers of hassmic's), so they overlap well beyond the CPUs.  Each one gets a
loopback of its own (unshare -rn, then a user namespace again with the caller's uid, so files and permissions look as
they do outside): the tests bind fixed ports, hassmic its defaults (28928-28932) and the arbitration beacons go to
127.255.255.255, which would otherwise reach the Echos of every other test.  Each also gets a TMPDIR of its own,
whose text files go into build/test-logs/<name>.files when it fails.  Logs in build/test-logs/<name>.log, the time
each took in build/test-logs/times.json (to keep DURATIONS true).
Ubuntu 24.04 lets only programs with an AppArmor profile make user namespaces: sysctl
kernel.apparmor_restrict_unprivileged_userns=0 (CI does).

--shard K/N runs the K-th of N shards: the tests packed by DURATIONS (each alone on this PC, 2026-12-08) onto -j
lanes, longest first, so every shard ends at about the same time.  CI runs eight shards, two at a time each, with
--strict (2026-12-08): before, all 70 ran at once on one runner's four cores and a test that failed under that load
ran again alone and counted as flaky when it passed; in 100 runs that hid three races of hassmic's own among ~20
tests whose checks ran ahead of what they checked, and every run had some.  At two at a time a failure is a failure.

A test that fails without --strict runs again alone afterwards (up to RETRY_MAX of them, one after the other): passing
alone, it counts as flaky (a warning with its first log, <name>.first.log), not a failure; failing again, it fails.
Locally, with -j 8 or more, that is still handy; a flaky test is worth a look all the same.  --unit K/N runs every
N-th of make's unit tests from the K-th on (`make unit-list`) in place of `make unit`, for CI's two unit jobs; those
that measure time (`make unit-timed-list`) after the others, two at once: beside four compilers their threads came late."""
import argparse, json, os, shlex, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor, as_completed

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PY = os.path.join(ROOT, ".venv", "bin", "python")

# slowest first: with fewer slots than tests the long ones must not start last
TESTS = [
    ("arbitration", [PY, "tests/fake_ha_arbitration.py"]),
    ("arb-window", [PY, "tests/fake_ha_arbitration_window.py"]),
    ("arb-kiosk", [PY, "tests/fake_ha_arbitration_kiosk.py"]),
    ("arb-rounds", [PY, "tests/fake_ha_arbitration_rounds.py"]),
    ("arb-ring", [PY, "tests/fake_ha_arbitration_ring.py"]),
    ("arb-join", [PY, "tests/fake_ha_arbitration_join.py"]),
    ("arb-afe", [PY, "tests/fake_ha_arbitration_afe.py"]),
    ("arb-duck", [PY, "tests/fake_ha_arbitration_duck.py"]),
    ("arb-ringstop", [PY, "tests/fake_ha_arbitration_ringstop.py"]),
    ("stop-word", [PY, "tests/fake_ha_stop_word.py"]),
    ("esphome-features", [PY, "tests/fake_ha_esphome_features.py"]),
    ("bt-chime", [PY, "tests/fake_ha_bt_chime.py"]),
    ("esphome-address", [PY, "tests/fake_ha_esphome_address.py"]),
    ("esphome-media", [PY, "tests/fake_ha_esphome_media.py"]),
    ("radio", [PY, "tests/fake_radio.py"]),
    ("zigbee", [PY, "tests/fake_zigbee.py"]),
    ("zigbee-z2m", [PY, "tests/fake_zigbee_z2m.py"]),
    ("zigbee-choice", [PY, "tests/fake_zigbee_choice.py"]),
    ("zigbee-rejoin", [PY, "tests/fake_zigbee_rejoin.py"]),
    ("esphome", [PY, "tests/fake_ha_esphome.py"]),
    ("instance", [PY, "tests/fake_instance.py"]),
    ("log-detail", [PY, "tests/fake_log_detail.py"]),
    ("esphome-buttons", [PY, "tests/fake_ha_esphome_buttons.py"]),
    ("esphome-timers", [PY, "tests/fake_ha_esphome_timers.py"]),
    ("end-of-request", [PY, "tests/fake_ha_end.py"]),
    ("wakealign", [PY, "tests/fake_ha_wakealign.py"]),
    ("sendspin", [PY, "tests/fake_ma_sendspin.py"]),
    ("sendspin-9", [PY, "tests/fake_ma_sendspin.py", "--legacy"]),
    ("sendspin-14", [PY, "tests/fake_ma_sendspin.py", "--v14"]),
    ("wifi", [PY, "tests/fake_web_wifi.py"]),
    ("time", [PY, "tests/fake_web_time.py"]),
    ("clock-step", [PY, "tests/fake_clock_step.py"]),
    ("wifi-join", [PY, "tests/fake_wifi_join.py"]),
    ("wifi-roam", [PY, "tests/fake_wifi_roam.py"]),
    ("volumes", [PY, "tests/fake_ha_volumes.py"]),
    ("timer-sound", [PY, "tests/fake_ha_timer_sound.py"]),
    ("sounds", [PY, "tests/fake_web_sounds.py"]),
    ("wake-clips", [PY, "tests/fake_web_wakeclips.py"]),
    ("improv", [PY, "tests/fake_improv.py"]),
    ("bt-proxy", [PY, "tests/fake_ha_bt_proxy.py"]),
    ("dropin", [PY, "tests/fake_ha_dropin.py"]),
    ("hfp", [PY, "tests/fake_hfp.py"]),
    ("bt-reconnect", [PY, "tests/fake_bt_reconnect.py"]),
    ("unit", ["make", "-s", "-j4", "unit"]),
    ("mww", [PY, "tests/fake_web_mww.py"]),
    ("plugins", [PY, "tests/fake_plugins.py"]),
    ("plugins-ha", [PY, "tests/fake_plugins_ha.py"]),
    ("plugins-fetch", [PY, "tests/fake_plugins_fetch.py"]),
    ("plugins-race", [PY, "tests/fake_plugins_race.py"]),
    ("plugins-sync", [PY, "tests/fake_plugins_sync.py"]),
    ("plugins-selftest", [PY, "tests/fake_plugins_selftest.py"]),
    ("plugins-net", [PY, "tests/fake_plugins_net.py"]),
    ("plugins-lan", [PY, "tests/fake_plugins_lan.py"]),
    ("plugins-listen", [PY, "tests/fake_plugins_listen.py"]),
    ("plugins-music", [PY, "tests/fake_plugins_music.py"]),
    ("plugins-call", [PY, "tests/fake_plugins_call.py"]),
    ("plugins-request", [PY, "tests/fake_plugins_request.py"]),
    ("plugins-button", [PY, "tests/fake_plugins_button.py"]),
    ("plugins-community", [PY, "tests/fake_plugins_community.py"]),
    ("mww-migrate", [PY, "tests/fake_mww_migrate.py"]),
    ("web", [PY, "tests/fake_web.py"]),
    ("web-conns", [PY, "tests/fake_web_conns.py"]),
    ("update", [PY, "tests/fake_ha_update.py"]),
    ("sources", [PY, "tests/fake_ha_sources.py"]),
    ("wakesound", [PY, "tests/fake_ha_wakesound.py"]),
    ("wake-sound-auto", [PY, "tests/fake_ha_wake_sound.py"]),
    ("wake-pause", [PY, "tests/fake_ha_pause.py"]),
    ("remote-bargein", [PY, "tests/fake_ha_remote_bargein.py"]),
    ("remote-followup", [PY, "tests/fake_ha_remote_followup.py"]),
    ("remote-retry", [PY, "tests/fake_ha_remote_retry.py"]),
    ("davs", [PY, "tests/fake_web_davs.py"]),
    ("ota-push", ["sh", "tests/ota_push_test.sh"]),
    ("ota-port", [PY, "tests/fake_ota_port.py"]),
    ("ring", [PY, "tests/fake_ha_ring.py"]),
    ("ring-acs", [PY, "tests/fake_ha_ring_acs.py"]),
    ("ring-designs", [PY, "tests/fake_web_ring.py"]),
    ("ring-live", [PY, "tests/fake_ha_ring_live.py"]),
    ("ring-live-acs", [PY, "tests/fake_ha_ring_live_acs.py"]),
    ("offline-ring", [PY, "tests/fake_ha_offline_ring.py"]),
    ("clock", [PY, "tests/fake_ha_clock.py"]),
    ("artifacts", [PY, "tests/fake_web_artifacts.py"]),
    ("wyoming", [PY, "tests/fake_ha.py"]),
    ("talk-duplex", [PY, "tests/fake_talk_duplex.py"]),
    ("screen", [PY, "tests/fake_screen.py"]),
    ("screen-9", [PY, "tests/fake_screen.py", "--legacy"]),
    ("screen-words", [PY, "tests/fake_screen_words.py"]),
    ("ma-api", [PY, "tests/fake_ma_api.py"]),
    ("otatool", ["sh", "tests/otatool_test.sh"]),
    ("overlay", [PY, "tests/overlay_test.py"]),
]
# what a test needs from the network, made here before the namespaces (each a no-op once done); a test whose setup
# failed says so itself
SETUP = {"sendspin-9": [PY, "tests/fake_ma_sendspin.py", "--setup"],      # aiosendspin 9.1.1 and 14.0.0 beside .venv's
         "sendspin-14": [PY, "tests/fake_ma_sendspin.py", "--setup"],
         "screen-9": [PY, "tests/fake_ma_sendspin.py", "--setup"]}
RETRY_MAX = 4           # more failing at once than load makes (at most 2 a run seen): something is broken, no reruns

# Seconds each takes, for --shard (CI: shards of the tests, each on a runner of its own, one test after the other).
# Measured alone (tests/run.py -j 8 on a PC with cores to spare, 2026-12-08); build/test-logs/times.json has every
# run's, to bring these up to date.  One missing counts as DEFAULT_SECS
DURATIONS = {
    "plugins-request": 216, "improv": 196, "plugins": 191, "plugins-sync": 149, "web": 137, "plugins-selftest": 98,
    "screen": 96, "plugins-net": 95, "wifi": 87, "zigbee-z2m": 87, "plugins-call": 82, "plugins-fetch": 82,
    "arb-window": 80, "zigbee": 78, "zigbee-choice": 32, "zigbee-rejoin": 63, "screen-9": 77, "wifi-roam": 73, "ma-api": 69, "ota-port": 68,
    "plugins-community": 61, "esphome": 58, "sources": 58, "screen-words": 57, "dropin": 56, "remote-retry": 55,
    "wifi-join": 54, "arb-duck": 54, "esphome-features": 51, "arb-ringstop": 49, "plugins-race": 47, "plugins-music": 46,
    "wake-pause": 28, "mww-migrate": 42, "wakealign": 40, "ring-live": 50, "stop-word": 35, "bt-reconnect": 56, "hfp": 34, "bt-chime": 32,
    "end-of-request": 49, "esphome-timers": 25, "ota-push": 25, "arbitration": 23, "sounds": 22,
    "plugins-lan": 21, "arb-kiosk": 19, "arb-rounds": 19, "wakesound": 19, "mww": 19, "wake-sound-auto": 19,
    "sendspin": 17, "sendspin-14": 17, "update": 17, "esphome-buttons": 17, "time": 16, "plugins-ha": 16, "esphome-address": 15, "esphome-media": 60,
    "sendspin-9": 15, "timer-sound": 13, "radio": 25, "talk-duplex": 78, "plugins-button": 12, "volumes": 15,
    "plugins-listen": 11, "arb-join": 10, "clock-step": 9, "arb-ring": 9, "arb-afe": 16, "davs": 8, "remote-bargein": 7, "bt-proxy": 6,
    "ring-live-acs": 6, "ring": 5, "ring-designs": 5, "wyoming": 4, "ring-acs": 28, "remote-followup": 2,
    "artifacts": 1, "otatool": 1, "overlay": 1, "log-detail": 25, "instance": 15, "wake-clips": 24, "web-conns": 25, "clock": 22, "offline-ring": 17
}
DEFAULT_SECS = 60


def shard(tests, k, n, lanes=1):
    """the K-th of N shards (1-based), each running LANES tests at once: longest first, each to the shard whose lane
    frees first (deterministic: ties by name, then by shard number), so every shard ends near the same time and the
    long ones start first.  Returns the tests, in the order they should start, and each shard's expected end"""
    ends = [[0.0] * lanes for _ in range(n)]; out = [[] for _ in range(n)]
    for name, argv in sorted(tests, key=lambda t: (-DURATIONS.get(t[0], DEFAULT_SECS), t[0])):
        i = min(range(n), key=lambda j: (min(ends[j]), j)); lane = ends[i].index(min(ends[i]))
        ends[i][lane] += DURATIONS.get(name, DEFAULT_SECS); out[i].append((name, argv))
    return out[k - 1], [max(e) for e in ends]


# Tests that need other hosts (tests/fake_plugins_net.py, fake_plugins_lan.py, fake_plugins_music.py, fake_plugins_listen.py: plugins' sockets): a namespace of theirs behind a veth pair
# (tests/peerhost.py), 10.250.0.2 private and 198.51.100.7 outside the local network, the Echo's side 10.250.0.1.  Not
# addresses a "local" route delivers over lo, as before: hassmic refuses those now, as it must (a review of 08399dc)
PEER_TESTS = ("plugins-net", "plugins-lan", "plugins-music", "plugins-listen")
# their networks (names kept for the plugins' own repositories' tests, which may import them)
OTHER_HOSTS = ("10.250.0.0/24", "198.51.100.0/24")


def other_socket(kind, host, port, backlog=4):
    """a server's socket on one of the other hosts ("udp" or "tcp", 10.250.0.2, 10.250.0.3 or 198.51.100.7), in a
    namespace made by netns(..., peer=True): the test uses it as its own (tests/peerhost.py peer_socket)"""
    sys.path.insert(0, os.path.join(ROOT, "tests")); import peerhost
    return peerhost.peer_socket(kind, host, port, backlog)


# What a test needs of its namespace that only the namespace's root may do, done here before the caller's uid comes
# back: an address on lo to send from one that is not on a local network (plugins-sync: a member's word from outside
# it, which plugin_fetch.c pf_message drops)
LO_ADDRS = {"plugins-sync": "ip addr add 198.51.100.9/32 dev lo && ",
            # PTP's ports, 319 and 320, for the caller's uid: root's launcher binds them on an Echo, here
            # plugrun-host does as the caller again (the sysctl is the namespace's own)
            "plugins-listen": "echo 319 > /proc/sys/net/ipv4/ip_unprivileged_port_start && "}


def netns(argv, peer=False, name=""):
    """argv in a network namespace of its own with lo up, as the caller's uid again; multicast on it for zeroconf
    (aiosendspin, avahi stand-ins), which fails without an interface that takes the mDNS group (ENODEV).  PEER: with
    the other hosts (tests/peerhost.py), whose socket's folder is the test's to remove"""
    pre = ""
    if peer:
        import tempfile
        sys.path.insert(0, os.path.join(ROOT, "tests")); import peerhost
        pre = peerhost.shell(os.path.join(tempfile.mkdtemp(prefix="hassmic-peer."), "peer"), PY)
    inner = ("ip link set lo multicast on up && ip route add 224.0.0.0/4 dev lo && " + pre + LO_ADDRS.get(name, "")
             + "exec unshare -U --map-user=%d --map-group=%d \"$@\"" % (os.getuid(), os.getgid()))
    return ["unshare", "-rn", "sh", "-c", inner, "sh", *argv]


def keep(tmp, dest):
    """a failed test's own temporary files (its Echos' state folders: boot logs, state/), the text ones up to 1 MB
    each, into DEST: what a test prints of hassmic's log is its last lines at most"""
    for d, _, files in os.walk(tmp):
        for f in files:
            src = os.path.join(d, f)
            try:
                if not os.path.isfile(src) or os.path.islink(src) or os.path.getsize(src) > 1 << 20: continue
                with open(src, "rb") as fh: head = fh.read(4096)
                if b"\0" in head: continue                      # audio, models, sockets' leftovers
                to = os.path.join(dest, os.path.relpath(src, tmp)); os.makedirs(os.path.dirname(to), exist_ok=True)
                shutil.copyfile(src, to)
            except OSError: pass


def run(name, argv, timeout, logdir):
    log = os.path.join(logdir, name + ".log")
    # a temporary folder of its own (TMPDIR, which tempfile and mktemp take): kept as files beside the log if it
    # fails.  Short, under /tmp: sockets go in there, and a unix socket's path has 108 bytes
    tmp = tempfile.mkdtemp(prefix=f"hm-{name}-")
    t0 = time.monotonic()
    with open(log, "w") as f:
        f.write("$ " + shlex.join(argv) + "\n"); f.flush()
        try:
            rc = subprocess.run(netns(argv, peer=name in PEER_TESTS, name=name), cwd=ROOT, stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                timeout=timeout, env=dict(os.environ, TMPDIR=tmp, HASSMIC_LOG_TOPICS="all")).returncode
        except subprocess.TimeoutExpired:
            rc = "timeout"
            f.write(f"\n*** killed after {timeout} s\n")
    if rc != 0:
        dest = os.path.join(logdir, name + ".files"); shutil.rmtree(dest, ignore_errors=True); keep(tmp, dest)
    shutil.rmtree(tmp, ignore_errors=True)
    return name, rc, time.monotonic() - t0, log


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-j", type=int, default=len(TESTS), help="tests at once (default: all)")
    ap.add_argument("-t", type=int, default=300, help="seconds before a test is killed")
    ap.add_argument("-l", action="store_true", help="list the tests")
    ap.add_argument("--strict", action="store_true", help="no reruns: a test that fails with the others fails")
    ap.add_argument("--skip", action="append", default=[], metavar="NAME", help="leave this test out (again for more)")
    ap.add_argument("--shard", metavar="K/N", help="only the K-th of N shards (by DURATIONS; -l lists that shard's)")
    ap.add_argument("--unit", metavar="K/N", help="`unit` runs every N-th of make's UNIT_TESTS from the K-th on (CI: in halves)")
    ap.add_argument("names", nargs="*")
    a = ap.parse_args()
    table = TESTS
    if a.unit:
        try: k, n = (int(x) for x in a.unit.split("/")); assert 1 <= k <= n
        except (ValueError, AssertionError): sys.exit(f"--unit K/N, 1 <= K <= N: {a.unit}")
        names, timed = (subprocess.run(["make", "-s", t], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split() for t in ("unit-list", "unit-timed-list"))
        names = [u for u in names if u not in timed] + timed        # so each half has its share of the timed ones
        part = ["unit-" + u for i, u in enumerate(names) if i % n == k - 1]
        late = [u for u in part if u[5:] in timed]; early = [u for u in part if u not in late]
        both = "; ".join(["r=0"] + [f"make -s -j{j} -k {' '.join(us)} || r=1" for j, us in ((4, early), (2, late)) if us] + ["exit $r"])
        print(f"unit {k} of {n}: {' '.join(part)}", flush=True)
        table = [(name, ["sh", "-c", both] if name == "unit" else argv) for name, argv in TESTS]
    tests = [t for t in table if (not a.names or t[0] in a.names) and t[0] not in a.skip]
    unknown = (set(a.names) | set(a.skip)) - {n for n, _ in TESTS}
    if unknown: sys.exit(f"no such test: {' '.join(sorted(unknown))} (-l lists them)")
    if a.shard:
        try: k, n = (int(x) for x in a.shard.split("/")); assert 1 <= k <= n
        except (ValueError, AssertionError): sys.exit(f"--shard K/N, 1 <= K <= N: {a.shard}")
        tests, load = shard(tests, k, n, max(1, a.j))
        print(f"shard {k} of {n}: {' '.join(t[0] for t in tests)} (about {load[k - 1]:.0f} s; the longest shard {max(load):.0f} s)", flush=True)
    if a.l:
        for n, argv in tests: print(f"{n:16} {DURATIONS.get(n, DEFAULT_SECS):5.0f} s  {shlex.join(argv)}")
        return
    if subprocess.run(["unshare", "-rn", "true"], capture_output=True).returncode:
        sys.exit("unshare -rn is not allowed here (user namespaces; Ubuntu: sysctl kernel.apparmor_restrict_unprivileged_userns=0)")
    for n, argv in SETUP.items():
        if any(t[0] == n for t in tests) and subprocess.run(argv, cwd=ROOT).returncode:
            print(f"setup of {n} failed: {shlex.join(argv)}", flush=True)
    logdir = os.path.join(ROOT, "build", "test-logs")
    os.makedirs(logdir, exist_ok=True)
    for f in os.listdir(logdir):
        if f.endswith(".first.log"): os.remove(os.path.join(logdir, f))
    gh = os.environ.get("GITHUB_ACTIONS") == "true"
    for f in os.listdir(logdir):
        if f.endswith(".files"): shutil.rmtree(os.path.join(logdir, f), ignore_errors=True)
    t0 = time.monotonic(); failed = []; flaky = []; times = {}
    with ThreadPoolExecutor(max(1, a.j)) as ex:
        for fut in as_completed([ex.submit(run, n, argv, a.t, logdir) for n, argv in tests]):
            name, rc, secs, log = fut.result()
            print(f"{'ok  ' if rc == 0 else 'FAIL'} {name:16} {secs:6.1f} s" + ("" if rc == 0 else f"  ({rc})"), flush=True)
            if rc != 0: failed.append((name, log))
            else: times[name] = round(secs, 1)
    with open(os.path.join(logdir, "times.json"), "w") as f: json.dump({"jobs": a.j, "times": times}, f, indent=0, sort_keys=True)
    if failed and not a.strict and len(failed) <= RETRY_MAX and len(tests) > 1:
        print(f"\nagain, alone: {' '.join(n for n, _ in failed)}", flush=True)
        argvs = dict(table); again = []
        for name, log in failed:
            first = log[:-len(".log")] + ".first.log"; os.replace(log, first)
            _, rc, secs, log = run(name, argvs[name], a.t, logdir)
            print(f"{'ok  ' if rc == 0 else 'FAIL'} {name:16} {secs:6.1f} s alone" + ("" if rc == 0 else f"  ({rc})"), flush=True)
            if rc == 0: flaky.append((name, first))
            else: again.append((name, log))
        failed = again
    for name, log in flaky:
        print(f"::group::{name} (flaky: its first run)" if gh else f"\n===== {name}, flaky: its first run ({os.path.relpath(log, ROOT)})")
        sys.stdout.write(open(log, errors="replace").read())
        if gh: print("::endgroup::"); print(f"::warning title=flaky test::{name} failed with the others and passed alone (first log: test-logs/{name}.first.log)")
    for name, log in failed:
        print(f"::group::{name}" if gh else f"\n===== {name} ({os.path.relpath(log, ROOT)})")
        sys.stdout.write(open(log, errors="replace").read())
        if gh: print("::endgroup::"); print(f"::error::{name} failed")
    print(f"\n{len(tests) - len(failed)} of {len(tests)} passed in {time.monotonic() - t0:.1f} s" +
          (f"; flaky (passed alone): {' '.join(n for n, _ in flaky)}" if flaky else "") +
          (f"; failed: {' '.join(n for n, _ in failed)}" if failed else ""))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
