"""Run the actual radio watcher's Thread startup and settings loop with a recording ot-ctl."""
import shutil
import socket
import subprocess
import tempfile
from pathlib import Path


script = (Path(__file__).resolve().parents[2] / "scripts/system/main.sh").read_text()
helpers = script.split("# >>> Thread OMR")[1].split("# <<< Thread OMR")[0]
watch = script[script.index("        omr=\n", script.index("radio_watch() {")):]
tick = watch.split("        sleep 2\n")[0]

# An OpenThread CLI error can still exit with status zero. Successful replies have CRLF line endings.
ctl = r"""#!/bin/sh
[ "$1 $2" = '-I ot0' ] || exit 1
shift 2
echo "$*" >> calls
case $1 in
    extpanid) printf '%s\r\n' "$id";;
    panid) printf '%s\r\n' "$pan";;
esac
case "$*" in
    "br omrconfig custom "*) [ "$fail" != yes ] || { printf 'Error 7: InvalidArgs\r\n'; exit 0; };;
    "br omrprefix favored") printf 'fd75::/64 prf:low\r\n';;
esac
printf 'Done\r\n'
"""

setup = r"""
D=$PWD; RADIO_DIR=$PWD; RADIO_OMR=$PWD/saved; RADIO_OMR_INFO=$PWD/info
WLAN=wlan0; prog=gprcp; po=pid; have=br; now=60; to=0; nat=off; pd_want=off; up=no
export id=dead00beef00cafe pan=0x1234 fail=no
radio_alive() { [ "$up" = yes ]; }
radio_spawn() { echo "spawn $*" >> calls; up=yes; }
radio_opt() { if [ "$1" = thread_pd ]; then echo "$pd_want"; else echo off; fi; }
radio_sysctl() { :; }
radio_dns() { :; }
"""

fixed = "fd12:3456:789a:1::/64"
custom = "br omrconfig custom " + fixed + " low"
saved = "dead00beef00cafe " + fixed + "\n"


def test(shell):
    with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_UNIX) as sock:
        root = Path(tmp)
        sock.bind(str(root / "rcp.sock"))
        (root / "ot-ctl").write_text(ctl)
        (root / "ot-ctl").chmod(0o755)

        def run(commands="", data=saved):
            (root / "saved").write_text(data)
            (root / "calls").write_text("")
            body = helpers + setup + "\ntick() {\n" + tick + "\n}\n" + commands + "\ntick\n"
            subprocess.run([shell, "-c", body], cwd=root, check=True, stdout=subprocess.DEVNULL)
            return (root / "calls").read_text().splitlines()

        calls = run()
        assert "--auto-attach=0" in calls[0]
        assert calls[1:] == ["nat64 disable", "br pd disable", "extpanid", custom, "panid", "ifconfig up",
                             "thread start", "br omrprefix favored"], calls
        assert (root / "info").read_text().strip() == saved.strip() + " fd75::/64"
        run(data="")
        assert (root / "info").read_text().strip() == "dead00beef00cafe auto fd75::/64"
        assert run("fail=yes")[-1] == custom and (root / "info").read_text().strip() == "waiting"
        retry = run("fail=yes; tick; fail=no")
        assert retry.count(custom) == 2 and retry.count("thread start") == 1
        assert run("tick; up=no; now=90").count("thread start") == 2
        assert run("tick; now=62").count(custom) == 1
        assert run("tick; now=92").count(custom) == 2
        assert "thread start" not in run("pan=0xffff")
        assert "thread start" not in run("id=unknown")
        other = run("id=0102030405060708")
        assert custom not in other and "thread start" in other
        for change in ("id=0102030405060708; now=92", ": > saved", "pd_want=on"):
            assert "br omrconfig auto" in run("tick; " + change)
        for calls in (run(data=""), run(data=saved.strip() + " extra\n"), run("pd_want=on"), run("have=router"),
                      run("mv saved setting; ln -s setting saved")):
            assert "--auto-attach" not in calls[0] and custom not in calls and "thread start" not in calls
    print("Thread OMR startup and settings passed on", shell)


if __name__ == "__main__":
    test("bash")
    if shutil.which("mksh"):
        test("mksh")
