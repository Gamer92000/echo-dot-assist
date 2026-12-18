#!/usr/bin/env python3
"""On the PC: `net.listen` and `net.announce` (docs/plugins.md 4.6, issue #206: AirPlay as a plugin), with a stand-in
(tests/plugins/testlisten.c) under build/plugrun-host and build/hassmic-host, this script as the settings page, as
avahi's folder (the one of HASSMIC_MDNS_FILE) and as the devices that connect.

The devices are other hosts behind a veth pair, in a network namespace of theirs (tests/peerhost.py, which
tests/run.py makes for this test): 10.250.0.2 private, 198.51.100.7 outside the local network; the Echo's own side is
10.250.0.1.  Run alone, the script starts itself in such a namespace.

The install: both capabilities' lines; types the Echo or Home Assistant announce refused, an announcement on a port it
has not refused.  The port: one of the plugins' range, the plugin's (the card), the same after a restart of the plugin;
a device on the network connects and the plugin answers it over the socket hassmic accepted; a connection from outside
the local network and one from the Echo itself never reach the plugin (closed by the broker where the kernel took no
socket filter: Linux 7.3 on a PC refuses one on TCP without CAP_NET_ADMIN; dropped before by the filter elsewhere).
The announcement: avahi's service file with the plugin's name, type, port and TXT items, written again for a new name,
gone when the plugin withdraws it, when it is switched off and when it is removed; a file of a run before swept at
hassmic's start, hassmic's own left alone.  request.audio beside net.listen: the second press.

`net.ptp` (tests/plugins/testptp.c): PTP's own ports, 319 and 320, bound by the plugins' launcher as on an Echo,
where hassmic may not bind them (HASSMIC_PTP_SELF=0: hassmic does not try), and the plugin's: its line, the
card; a device on the network sends to either and gets the plugin's answer from that port at its own 320; one outside
the local network is never heard; sends hassmic refuses (outside, the Echo's own, another port, the broadcast); both
ports free again when it is switched off and when it is removed."""
import asyncio, json, os, shutil, signal, socket, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from webclient import wait_port, Browser
import fake_plugins as fp
import fake_plugins_net as fn
import peerhost
# HASSMIC_TEST_SELF_UID=other: the second pass, where the test's uid is not root's (its own-address connection refused)
SELF_UID = str(os.getuid()) if os.environ.get("HASSMIC_TEST_SELF_UID") != "other" else str(os.getuid() + 1)

PROC_TCP = os.path.join(tempfile.gettempdir(), f"hm-listen-proc-net-tcp-{os.getpid()}")   # a link to /proc/net/tcp, swapped for a made-up table below
if os.path.lexists(PROC_TCP): os.remove(PROC_TCP)
os.symlink("/proc/net/tcp", PROC_TCP)
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "sdk"))
import plugcheck
check = fp.check
LAN, OUT, OWN = fn.LAN, fn.OUT, fn.OWN


def talk(src, port, line="ping", secs=3):
    """a connection from SRC (one of the other hosts, or None: this namespace, the Echo's own) to the plugin's PORT:
    what came back, b"" for a connection closed, None for none made"""
    s = peerhost.peer_socket("tcpc", src, 0) if src else socket.socket()
    s.settimeout(secs)
    try:
        s.connect((OWN, port)); s.sendall(line.encode() + b"\n")
        got = b""
        while not got.endswith(b"\n"):
            k = s.recv(200)
            if not k: break
            got += k
        return got
    except (ConnectionResetError, BrokenPipeError): return b""
    except (socket.timeout, ConnectionRefusedError, OSError): return None
    finally: s.close()


def bindable(port):
    """whether nothing in this namespace (the Echo's) holds UDP PORT"""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try: s.bind(("0.0.0.0", port)); return True
    except OSError: return False
    finally: s.close()


async def main():
    top = tempfile.mkdtemp(); state = os.path.join(top, "state"); os.mkdir(state); log = os.path.join(top, "log")
    avahi = os.path.join(top, "avahi"); os.mkdir(avahi)
    for k in ("author", "index"): plugcheck.otatool.keygen(os.path.join(top, k + ".key"), os.path.join(top, k + ".pub"))
    man = json.load(open(f"{ROOT}/tests/plugins/testlisten.json"))
    service = os.path.join(avahi, "hassmic-plugin-testlisten-0.service")

    def package(base=man, **changes):
        """listed by the index as official"""
        m = dict(base, **changes); "requires" in changes or m.update(requires=plugcheck.requires_for(m["capabilities"])); mp = os.path.join(top, "m.json"); json.dump(m, open(mp, "w")); out = os.path.join(top, "p.hmp")
        plugcheck.pack(mp, f"{ROOT}/build/testlisten", os.path.join(top, "author.key"), out, license_=f"{ROOT}/LICENSE", arch="x86_64")
        plugcheck.list_package(out, os.path.join(top, "index.key"), os.path.join(top, "o.hmp"), arch="x86_64")
        return open(os.path.join(top, "o.hmp"), "rb").read()

    # a file of a plugin's from a run before (hassmic killed), and hassmic's own beside it
    stale, own = os.path.join(avahi, "hassmic-plugin-gone-0.service"), os.path.join(avahi, "hassmic.service")
    for f in (stale, own): open(f, "w").write("<service-group/>\n")
    # a process of root's on the Echo itself reaches its plugin's port: here the test's uid stands for root's, and
    # another uid (HASSMIC_LISTEN_SELF_UID's default, 0, which the test is not) for the Echo's other processes
    proc = fp.start(state, log, env={"HASSMIC_MDNS_FILE": own, "HASSMIC_PTP_SELF": "0", "HASSMIC_LISTEN_SELF_UID": SELF_UID, "HASSMIC_PROC_NET_TCP": PROC_TCP})
    plog = lambda: [l.split("plugin testlisten: ", 1)[1] for l in open(log, errors="replace").read().splitlines() if "plugin testlisten: " in l]
    def says(text, n0=0, secs=10): return fp.until(lambda: any(text in l for l in plog()[n0:]), secs)
    tlog = lambda: [l.split("plugin testptp: ", 1)[1] for l in open(log, errors="replace").read().splitlines() if "plugin testptp: " in l]
    def tsays(text, n0=0, secs=10): return fp.until(lambda: any(text in l for l in tlog()[n0:]), secs)

    def ptp_package():
        m = json.load(open(f"{ROOT}/tests/plugins/testptp.json")); mp = os.path.join(top, "t.json"); json.dump(m, open(mp, "w")); out = os.path.join(top, "t.hmp")
        plugcheck.pack(mp, f"{ROOT}/build/testptp", os.path.join(top, "author.key"), out, license_=f"{ROOT}/LICENSE", arch="x86_64")
        plugcheck.list_package(out, os.path.join(top, "index.key"), os.path.join(top, "to.hmp"), arch="x86_64")
        return open(os.path.join(top, "to.hmp"), "rb").read()
    try:
        wait_port(fp.PORT, fp.WEB)
        check(fp.until(lambda: not os.path.exists(stale), 5) and os.path.exists(own), "a plugin's service file of a run before: swept at the start; hassmic's own kept")
        b = Browser(fp.WEB)
        check(b.login_with_button(proc), "logged in with the button")
        b.set(plugins="on")

        # ---- the install: what it may do
        st, r = fp.upload(b, package())
        lines = [c["line"] for c in r.get("caps", [])]
        check(st == 200 and r.get("button") is True and r.get("requires", {}).get("net.listen") == 1 and r.get("requires", {}).get("net.announce") == 1,
              f"a new plugin waits for the button (what it requires in the check's answer): {st} {r.get('error')}")
        check("Takes connections from devices on your network (1 TCP port of its own)" in lines
              and "Announces itself on your network, for devices to find (_hmtest._tcp on its TCP port 1)" in lines, f"one line per capability: {lines}")
        fp.post(b, "/api/plugins/install"); proc.send_signal(signal.SIGUSR2)
        check(fp.until(lambda: (fp.plug(b, "testlisten") or {}).get("accepted")), "the press installs it")
        for caps, why in (({"net.listen": 1, "net.announce": [{"type": "_esphomelib._tcp", "listen": 0}]}, "Home Assistant announces"),
                          ({"net.listen": 1, "net.announce": [{"type": "_home-assistant._tcp", "listen": 0}]}, "Home Assistant announces"),
                          ({"net.listen": 1, "net.announce": [{"type": "_hmtest._tcp", "listen": 1}]}, "does not have"),
                          ({"net.announce": [{"type": "_hmtest._tcp", "listen": 0}]}, "does not have"),
                          ({"net.listen": 5}, "1 to 4 ports"),
                          ({"wake": True, "files": 1, "net.listen": 1}, "way out")):
            st, r = fp.upload(b, package(id="badlisten", capabilities=caps, settings=[]))
            check(st == 400 and why in r.get("error", ""), f"refused: {why}: {r.get('error')}")
            fp.post(b, "/api/plugins/cancel")
        st, r = fp.upload(b, package(id="hearlisten", capabilities={"request.audio": True, "net.listen": 1}, settings=[]))
        check(st == 200 and r.get("second") == "This plugin hears every request and can send what it hears to your network.",
              f"request.audio with net.listen: the second press: {r.get('second')}")
        fp.post(b, "/api/plugins/cancel")

        # ---- the port
        check(fp.until(lambda: (fp.plug(b, "testlisten") or {}).get("state") == "running", 20), "the plugin runs")
        check(says("listen: 0 port 28940 (0)"), f"LISTEN: the first port of the plugins' range: {plog()[-3:]}")
        p = fp.plug(b, "testlisten") or {}
        check(p.get("tcp_ports") == [28940] and p.get("connections") == 0, f"the card: its TCP port: {p.get('tcp_ports')} {p.get('connections')}")
        check(fp.logged(log, "plugins: testlisten: takes connections from the network on TCP port 28940"), "said in the log")
        got = talk(LAN, 28940)
        check(got == b"echo ping\n" and says(f"accepted 0 from {LAN}:"), f"a device on the network connects: the plugin has the connection and answers it: {got} {plog()[-2:]}")
        check(fp.until(lambda: (fp.plug(b, "testlisten") or {}).get("connections") == 1, 5), "the card counts it")
        n0 = len(plog())
        got = talk(OUT, 28940)
        check(not got and not says("accepted", n0, 2), f"a device outside the local network: never the plugin's: {got} {plog()[n0:]}")
        check(fp.logged(log, "testlisten: a connection to its TCP port 28940 from outside the local network: closed") or got is None,
              "(closed by the broker, said; or never let in by the socket's filter)")
        got = talk(None, 28940)
        if SELF_UID == str(os.getuid()):
            check(got == b"echo ping\n" and says("accepted 0 from ", n0, 2), f"the Echo itself, a process of root's: the plugin's: {got} {plog()[n0:]}")
            check(fp.logged(log, "testlisten: a connection to its TCP port 28940 from a process of root's on the Echo itself: the plugin's"), "(said)")
        else:
            check(not got and not says("accepted", n0, 2), f"the Echo itself (its own address), not root's: never the plugin's: {got}")

        # connect, send and close before hassmic looks at the connection: the closed socket's entry in /proc/net/tcp can
        # show uid 0, whoever opened it (Gamer92000's review of PR #384), so only an ESTABLISHED socket (st 01) counts as
        # root's.  hassmic (and plugrun) are stopped while the connection is made and closed, so the broker sees it only
        # after the close; meanwhile /proc/net/tcp's place is a table with that connection's entry closed (st 06,
        # TIME_WAIT) and owned by the uid taken for root's
        kids = [proc.pid] + [int(x) for x in subprocess.run(["ps", "-o", "pid=", "--ppid", str(proc.pid)],
                                                           capture_output=True, text=True).stdout.split()]
        n0 = len(plog())
        hexip = lambda ip: "%08X" % int.from_bytes(socket.inet_aton(ip), "little")
        for k in kids: os.kill(k, signal.SIGSTOP)
        try:
            c = socket.socket(); c.connect((OWN, 28940)); sport = c.getsockname()[1]
            c.sendall(b"ping\n"); time.sleep(0.2); c.close(); time.sleep(0.3)
            os.remove(PROC_TCP)
            open(PROC_TCP, "w").write("  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
                                      f"   0: {hexip(OWN)}:{sport:04X} {hexip(OWN)}:{28940:04X} 06 00000000:00000000"
                                      f" 00:00000000 00000000 {SELF_UID:>5}        0 0 1 0000000000000000 0 0 0 10 0\n")
        finally:
            for k in kids: os.kill(k, signal.SIGCONT)
        got = says("accepted", n0, 2)
        os.remove(PROC_TCP); os.symlink("/proc/net/tcp", PROC_TCP)
        check(not got, f"the Echo itself, connect-send-close before the accept (closed entry, root's uid): never the plugin's: {plog()[n0:]}")

        # ---- the announcement
        check(fp.until(lambda: os.path.exists(service), 10), "announced: avahi's folder has its service file")
        text = open(service).read() if os.path.exists(service) else ""
        check('<name replace-wildcards="no">Echo test</name>' in text and "<type>_hmtest._tcp</type>" in text and "<port>28940</port>" in text
              and "<txt-record>tp=TCP</txt-record>" in text and "<txt-record>v=1</txt-record>" in text and (os.stat(service).st_mode & 0o777) == 0o644,
              f"the file: its name, type, port and TXT items, readable by avahi: {text}")
        p = fp.plug(b, "testlisten") or {}
        check(p.get("announced") == [{"type": "_hmtest._tcp", "port": 28940, "name": "Echo test"}], f"the card: what it announces: {p.get('announced')}")
        fp.post(b, "/api/plugins/testlisten/set", "name=Kitchen & <Hall>")
        check(fp.until(lambda: "Kitchen &amp; &lt;Hall&gt;" in (open(service).read() if os.path.exists(service) else ""), 10), "a new name: the file written again, as XML text")
        fp.post(b, "/api/plugins/testlisten/set", "name=")
        check(says("withdraw: 0") and fp.until(lambda: not os.path.exists(service), 10), "withdrawn: the file gone")
        fp.post(b, "/api/plugins/testlisten/set", "name=Echo test")
        check(fp.until(lambda: os.path.exists(service), 10), "(announced again)")

        # ---- its end, and the next start
        fp.post(b, "/api/plugins/testlisten/enable", "off")
        check(fp.until(lambda: not os.path.exists(service), 10), "switched off: the file gone")
        check(fp.until(lambda: talk(LAN, 28940, secs=1) is None, 5), "and nothing listens on its port")
        fp.post(b, "/api/plugins/testlisten/enable", "on")
        check(fp.until(lambda: (fp.plug(b, "testlisten") or {}).get("state") == "running", 20) and fp.until(lambda: os.path.exists(service), 10),
              "switched on: it runs and announces again")
        check(fp.until(lambda: talk(LAN, 28940) == b"echo ping\n", 10), "on the same port")
        fp.post(b, "/api/plugins/testlisten/remove", "remove")
        check(fp.until(lambda: not os.path.exists(service), 10) and os.path.exists(own), "removed: its file gone, hassmic's own kept")

        # ---- net.ptp: PTP's own ports, 319 and 320, bound by build/plugrun-host (this namespace lets its user bind
        # them: tests/run.py LO_ADDRS); on an Echo root's launcher does it, hassmic may not
        st, r = fp.upload(b, ptp_package())
        lines = [c["line"] for c in r.get("caps", [])]
        check(st == 200 and r.get("button") is True and r.get("requires", {}).get("net.ptp") == 1
              and lines == ["Keeps time with AirPlay 2 speakers and other devices on your network (PTP, UDP ports 319 and 320)"], f"net.ptp: its line, the button: {st} {lines} {r.get('error')}")
        fp.post(b, "/api/plugins/install"); proc.send_signal(signal.SIGUSR2)
        check(fp.until(lambda: (fp.plug(b, "testptp") or {}).get("accepted")) and fp.until(lambda: (fp.plug(b, "testptp") or {}).get("state") == "running", 20), "the press installs it, it runs")
        check(tsays("open 319: ok (0)") and tsays("open 320: ok (0)"), f"PTP_OPEN: both ports: {tlog()[-3:]}")
        check(fp.until(lambda: (fp.plug(b, "testptp") or {}).get("ptp_ports") == [319, 320], 5), f"the card: {(fp.plug(b, 'testptp') or {}).get('ptp_ports')}")
        check(fp.logged(log, "plugins: testptp: keeps time with the network on UDP port 319 (PTP)"), "said in the log")
        check(not bindable(319) and not bindable(320), "the ports are the plugin's (nothing else binds them)")
        dev = peerhost.peer_socket("udp", LAN, 320); dev.settimeout(3)
        out = peerhost.peer_socket("udp", OUT, 320); out.settimeout(1)
        try:
            for port in (319, 320):
                n0 = len(tlog()); dev.sendto(b"ping", (OWN, port))
                try: got, frm = dev.recvfrom(200)
                except socket.timeout: got, frm = None, None
                check(got == b"echo ping" and frm == (OWN, port) and tsays(f"heard on {port}: ping from {LAN}:320", n0),
                      f"a device on the network sends to {port}: the plugin hears it and answers from {port} to the device's 320: {got} {frm} {tlog()[n0:]}")
            n0 = len(tlog()); out.sendto(b"ping", (OWN, 319))
            check(not tsays("heard", n0, 2), f"a device outside the local network: never the plugin's: {tlog()[n0:]}")
            for what in ("out", "own", "port", "bcast"):
                n0 = len(tlog()); dev.sendto(what.encode(), (OWN, 320))
                check(tsays(f"send {what}: -1 (2)", n0), f"PTP_SEND {what}: DENIED: {tlog()[n0:]}")
            try: got = out.recvfrom(200)[0]
            except socket.timeout: got = None
            check(got is None, f"nothing reached the host outside the local network: {got}")
        finally:
            dev.close(); out.close()
        fp.post(b, "/api/plugins/testptp/enable", "off")
        check(fp.until(lambda: bindable(319) and bindable(320), 10), "switched off: both ports free again")
        fp.post(b, "/api/plugins/testptp/enable", "on")
        check(fp.until(lambda: (fp.plug(b, "testptp") or {}).get("ptp_ports") == [319, 320], 20), "switched on: both again")
        fp.post(b, "/api/plugins/testptp/remove", "remove")
        check(fp.until(lambda: bindable(319) and bindable(320), 10), "removed: both ports free")
    finally:
        proc.terminate()
        try: proc.wait(5)
        except subprocess.TimeoutExpired: proc.kill()
    if check.failed:
        print("---- log"); print(open(log, errors="replace").read()[-8000:])
    shutil.rmtree(top, ignore_errors=True)              # (its own folder, by its name: nothing else in /tmp)
    print("plugins-listen: " + ("FAILED" if check.failed else "all passed"))
    sys.exit(1 if check.failed else 0)


if __name__ == "__main__":
    if not fn.reachable():
        if os.environ.get("HASSMIC_NETNS_DONE"): sys.exit("fake_plugins_listen: no other hosts in this namespace (tests/run.py netns(peer=True))")
        import run
        os.environ["HASSMIC_NETNS_DONE"] = "1"
        os.execvp("unshare", run.netns([sys.executable, os.path.abspath(__file__)], peer=True, name="plugins-listen"))
    try: asyncio.run(main())
    except SystemExit as done:
        # the second pass in the same namespace: the Echo's own address, a process that is not root's, refused
        if done.code or os.environ.get("HASSMIC_TEST_SELF_UID") == "other": raise
        os.environ["HASSMIC_TEST_SELF_UID"] = "other"
        os.execv(sys.executable, [sys.executable, os.path.abspath(__file__)])
    finally:                                            # the other hosts' socket and its folder (tests/run.py made them)
        d = os.path.dirname(os.environ.get("HASSMIC_PEER_SOCK", "")) if fn.reachable() else ""
        if d and os.path.basename(d).startswith("hassmic-peer."):
            for f in os.listdir(d): os.unlink(os.path.join(d, f))
            os.rmdir(d)
