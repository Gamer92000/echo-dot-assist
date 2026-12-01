#!/usr/bin/env python3
"""Runs scripts/device/wifictl.dex on the PC with tests/unit/dexrun.py's Dalvik interpreter, against a fake
WifiService behind the reflection.  No ART here (qemu-user cannot run the firmware's), and the type checks of
mkwifictl.py --check say nothing about what the code computes; this does: every verb, its output, and what it
hands WifiService.  The reflection lookups must name the signatures mkwifictl.py's REFLECTED list holds, which
--framework=<rootfs> checks against the firmware's own classes."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dexrun                                                  # noqa: E402
from dexrun import Exit, ROOT                                  # noqa: E402
import mkwifictl as mk                                         # noqa: E402  (dexrun put tools/ on the path)

DEX = os.path.join(ROOT, "scripts", "device", "wifictl.dex")


class Enum:
    def __init__(self, n):
        self.n = n

    def toString(self):
        return self.n


class Config:                                                  # android.net.wifi.WifiConfiguration
    JAVA = "android.net.wifi.WifiConfiguration"

    def __init__(self):
        self.networkId, self.SSID, self.preSharedKey, self.hiddenSSID = -1, None, None, False
        self.status, self.allowedKeyManagement = 2, set()
        self.ipAssignment, self.staticIp = "UNASSIGNED", None

    def setIpAssignment(self, a):
        assert isinstance(a, Enum) and a.n in ("STATIC", "DHCP"), a
        self.ipAssignment = a.n

    def setStaticIpConfiguration(self, s):
        assert s is None or isinstance(s, StaticIp), s
        self.staticIp = s


class JList:                                                   # java.util.ArrayList
    JAVA = "java.util.ArrayList"

    def __init__(self):
        self.items = []

    def add(self, x):
        self.items.append(x); return True


class Inet:                                                    # java.net.Inet4Address, from getByName
    JAVA = "java.net.Inet4Address"

    def __init__(self, s):
        parts = s.split(".")
        assert len(parts) == 4 and all(p.isdigit() and int(p) < 256 for p in parts), f"getByName({s!r}) would look it up"
        self.s = s


class LinkAddress:                                             # android.net.LinkAddress(String "a.b.c.d/n")
    JAVA = "android.net.LinkAddress"

    def __init__(self, s):
        a, n = s.split("/")
        Inet(a); assert 0 <= int(n) <= 32
        self.s = s


class StaticIp:                                                # android.net.StaticIpConfiguration
    JAVA = "android.net.StaticIpConfiguration"

    def __init__(self):
        self.ipAddress, self.gateway, self.dnsServers = None, None, JList()

    def view(self):
        return (self.ipAddress.s, self.gateway.s, [d.s for d in self.dnsServers.items])


class Info:                                                    # android.net.wifi.WifiInfo
    JAVA = "android.net.wifi.WifiInfo"

    def __init__(self, w):
        self.w = w

    def getSupplicantState(self): return Enum(self.w.state)
    def getNetworkId(self): return self.w.current
    def getSSID(self):
        n = self.w.net(self.w.current)
        return n.SSID if n else "<unknown ssid>"
    def getIpAddress(self): return self.w.ip
    def getFrequency(self): return 2437 if self.w.current >= 0 else -1


class Scan:                                                    # android.net.wifi.ScanResult
    JAVA = "android.net.wifi.ScanResult"

    def __init__(self, bssid, freq, level, caps, ssid):
        self.BSSID, self.frequency, self.level, self.capabilities, self.SSID = bssid, freq, level, caps, ssid


class Wifi:
    """IWifiManager's proxy as the reflection reaches it; records what it is asked"""
    JAVA = "android.net.wifi.IWifiManager$Stub$Proxy"
    AS = ("Landroid/net/wifi/IWifiManager;",)

    def __init__(self):
        self.nets, self.next, self.current, self.state, self.ip = [], 0, -1, "DISCONNECTED", 0
        self.calls, self.enabled = [], False

    def net(self, i):
        return next((n for n in self.nets if n.networkId == i), None)

    def getConnectionInfo(self): return Info(self)
    def getConfiguredNetworks(self): return list(self.nets)
    def getPrivilegedConfiguredNetworks(self): return list(self.nets)
    scans = [Scan("aa:00:00:00:00:01", 2437, -60, "[WPA2-PSK-CCMP][ESS]", "Home"),
             Scan("aa:00:00:00:00:02", 5180, -71, "[ESS]", "Café")]
    def getScanResults(self, pkg): return list(self.scans)
    def startScan(self, settings, ws): self.calls.append("scan")
    def addOrUpdateNetwork(self, c):
        self.calls.append(("add", c.SSID, c.preSharedKey, c.hiddenSSID, sorted(c.allowedKeyManagement)))
        for n in self.nets:
            if n.SSID == c.SSID:
                c.networkId = n.networkId; self.nets[self.nets.index(n)] = c; return c.networkId
        c.networkId, self.next = self.next, self.next + 1
        self.nets.append(c)
        return c.networkId
    def enableNetwork(self, i, others):
        if not self.net(i): return False
        self.calls.append(("enable", i, others)); return True
    def removeNetwork(self, i):
        n = self.net(i)
        if not n: return False
        self.nets.remove(n); self.calls.append(("remove", i)); return True
    def reconnect(self): self.calls.append("reconnect")
    def reassociate(self): self.calls.append("reassociate")
    def setWifiEnabled(self, pkg, on): self.enabled = on; self.calls.append(("wifi", pkg, on)); return True


class Slice:                                                   # android.content.pm.ParceledListSlice
    JAVA = "android.content.pm.ParceledListSlice"

    def __init__(self, items):
        self.items = items

    def getList(self): return list(self.items)


class Wifi9(Wifi):
    """Android 9's IWifiManager: the caller's package name behind every call that knows a caller, the network
    lists as ParceledListSlice, startScan(String); the SSID and the scan only for the package "android"."""
    def __init__(self):
        super().__init__()
        self.pkgs = []

    def _p(self, pkg):
        assert isinstance(pkg, str) and pkg == "android", f"caller package {pkg!r}"
        self.pkgs.append(pkg)

    def getConnectionInfo(self, pkg): self._p(pkg); return Info(self)
    def getConfiguredNetworks(self): return Slice(self.nets)
    def getPrivilegedConfiguredNetworks(self): return Slice(self.nets)
    def getScanResults(self, pkg): self._p(pkg); return Wifi.getScanResults(self, pkg)
    def startScan(self, pkg): self._p(pkg); self.calls.append("scan")
    def addOrUpdateNetwork(self, c, pkg): self._p(pkg); return Wifi.addOrUpdateNetwork(self, c)
    def enableNetwork(self, i, others, pkg): self._p(pkg); return Wifi.enableNetwork(self, i, others)
    def removeNetwork(self, i, pkg): self._p(pkg); return Wifi.removeNetwork(self, i)
    def reconnect(self, pkg): self._p(pkg); self.calls.append("reconnect")
    def reassociate(self, pkg): self._p(pkg); self.calls.append("reassociate")
    def setWifiEnabled(self, pkg, on): self._p(pkg); return Wifi.setWifiEnabled(self, pkg, on)


class Audio:
    """IAudioService's proxy: stream maxima as 8149's AudioService has them by default"""
    JAVA = "android.media.IAudioService$Stub$Proxy"
    AS = ("Landroid/media/IAudioService;",)

    def __init__(self):
        self.max = {0: 5, 1: 7, 2: 7, 3: 15, 4: 7, 5: 7}
        self.vol = {k: 2 for k in self.max}
        self.calls = []

    def getStreamMaxVolume(self, k): return self.max[k]
    def setStreamVolume(self, k, i, flags, pkg):
        self.calls.append((k, i, flags, pkg)); self.vol[k] = min(i, self.max[k])


class JavaEnv(dexrun.JavaEnv):
    CLASSES = (Config, Info, Scan, Wifi, Slice, Audio, JList, Inet, LinkAddress, StaticIp)
    NAMES = ("android.os.ServiceManager", "android.os.SystemProperties", "android.net.wifi.IWifiManager$Stub", "android.media.IAudioService$Stub",
             "android.os.IBinder", "android.net.wifi.ScanSettings", "android.os.WorkSource",
             "android.net.IpConfiguration$IpAssignment", "java.net.InetAddress", "java.lang.Object")

    def __init__(self, wifi, audio=None):
        super().__init__(mk.PROG)
        self.wifi, self.audio = wifi, audio or Audio()
        self.sdk = "28" if isinstance(wifi, Wifi9) else "24"

    def static_call(self, cls, name, args):
        if cls == "android.os.ServiceManager":
            assert args in (["wifi"], ["audio"]); return "binder:" + args[0]
        if cls == "android.os.SystemProperties":
            assert args == ["ro.build.version.sdk"]; return self.sdk
        if cls == "android.net.wifi.IWifiManager$Stub":
            assert args == ["binder:wifi"]; return self.wifi
        if cls == "android.media.IAudioService$Stub":
            assert args == ["binder:audio"]; return self.audio
        if cls == "android.net.IpConfiguration$IpAssignment":
            assert name == "valueOf" and args[0] in ("STATIC", "DHCP", "UNASSIGNED"); return Enum(args[0])
        if cls == "java.net.InetAddress":
            assert name == "getByName"; return Inet(args[0])
        return super().static_call(cls, name, args)


def main():
    dex = dexrun.Dex(open(DEX, "rb").read(), mk.PROG)
    check = dexrun.Checks()

    def run(w, *argv):
        env = JavaEnv(w)
        code = 0
        try:
            dex.run(env, "main", [list(argv)])
        except Exit as e:
            code = e.args[0]
        return env.out, env.err, code

    w = Wifi()
    out, err, code = run(w)
    check(code == 2 and err == ["wifictl: no verb"], "no verb: exit 2")
    out, err, code = run(w, "frob")
    check(code == 2 and err == ["wifictl: unknown frob"], "unknown verb: exit 2")
    out, _, _ = run(w, "name", "4b69746368656e20c3a4")
    check(out == ["Kitchen ä"], "name: hex to text, UTF-8")
    out, _, _ = run(w, "wifi-on")
    check(out == ["OK"] and w.enabled and w.calls[-1] == ("wifi", None, True), "wifi-on: setWifiEnabled(null, true)")
    psk = "0123456789abcdefABCDEF0123456789abcdef0123456789abcdef0123456789"
    out, _, _ = run(w, "add", "486f6d65", psk)
    check(out == ["0"], "add: prints the new id")
    check(w.calls[-1] == ("add", '"Home"', psk, True, [1]),
          "add: SSID quoted, the PSK as given (64 hex, unquoted), hidden, WPA_PSK")
    out, _, _ = run(w, "add", "436166c3a9", "-")
    check(out == ["1"] and w.calls[-1] == ("add", '"Café"', None, True, []), "add: open network, no key")
    out, _, _ = run(w, "add", "486f6d65", "f" * 64)
    check(out == ["0"] and len(w.nets) == 2, "add: the same name replaces")
    out, _, _ = run(w, "select", "1")
    check(out == ["OK"] and w.calls[-2:] == [("enable", 1, True), "reconnect"], "select: enableNetwork(id, true), reconnect")
    out, _, _ = run(w, "enable", "0", "keep")
    check(out == ["OK"] and w.calls[-1] == ("enable", 0, False), "enable keep")
    out, _, _ = run(w, "enable", "0", "only")
    check(out == ["OK"] and w.calls[-1] == ("enable", 0, True), "enable only")
    out, _, _ = run(w, "enable", "7", "keep")
    check(out == ["FAIL"], "enable of no such network: FAIL")
    w.current, w.state, w.ip = 1, "COMPLETED", 0x1401a8c0
    for n in w.nets: n.status = 0 if n.networkId == 1 else 1
    out, _, _ = run(w, "status")
    check(out == ["wpa_state=COMPLETED", "id=1", 'ssid="Café"', "ip_address=192.168.1.20", "freq=2437"],
          "status: wpa_cli's shape, address in dotted form")
    keep = w.net(1).SSID; w.net(1).SSID = '"a\\b\tc"'
    out, _, _ = run(w, "status")
    check(out[2] == 'ssid="a\\\\b\\tc"', f"status: the name escaped as wpa_cli's, inside WifiInfo's quotes ({out[2]!r})")
    w.net(1).SSID = keep
    w.state, w.ip = "FOUR_WAY_HANDSHAKE", 0
    out, _, _ = run(w, "status")
    check(out[0] == "wpa_state=4WAY_HANDSHAKE" and not any(x.startswith("ip_address") for x in out),
          "status: FOUR_WAY_HANDSHAKE as wpa_cli names it, no address line without one")
    out, _, _ = run(w, "list_networks")
    check(out == ["network id / ssid / bssid / flags", '0\t"Home"\tany\t[DISABLED]', '1\t"Café"\tany\t[CURRENT]'],
          "list_networks: ids, quoted names, Status 0 current / 1 disabled")
    out, _, _ = run(w, "keys")
    check(out == ["0\t" + "f" * 64, "1\t-"], "keys: id, tab, the stored key as it is, - for none")
    out, _, _ = run(w, "scan_results")
    check(out == ["bssid / frequency / signal level / flags / ssid",
                  "aa:00:00:00:00:01\t2437\t-60\t[WPA2-PSK-CCMP][ESS]\tHome",
                  "aa:00:00:00:00:02\t5180\t-71\t[ESS]\tCafé"], "scan_results: one row per network")
    w.scans = [Scan("aa:00:00:00:00:03", 2412, -50, "[ESS]", "a\tb\\c\nd\re"), Scan("aa:00:00:00:00:04", 2412, -40, "[ESS]", "")]
    out, _, _ = run(w, "scan_results")
    check(out[1:] == ["aa:00:00:00:00:03\t2412\t-50\t[ESS]\ta\\tb\\\\c\\nd\\re", "aa:00:00:00:00:04\t2412\t-40\t[ESS]\t"],
          "scan_results: the SSID escaped as wpa_cli's (a tab, a backslash, line ends), the last field (issue #252); hidden: empty")
    del w.scans
    out, _, _ = run(w, "scan")
    check(out == ["OK"] and w.calls[-1] == "scan", "scan")
    out, _, _ = run(w, "remove", "0")
    check(out == ["OK"] and [n.networkId for n in w.nets] == [1], "remove")
    out, _, _ = run(w, "remove", "0")
    check(out == ["FAIL"], "remove of no such network: FAIL")
    au = Audio()
    env = JavaEnv(Wifi(), au)
    dex.run(env, "main", [["volume-max"]])
    check(env.out == ["0=5", "1=7", "3=15", "OK"] and au.calls == [(0, 5, 0, "root"), (1, 7, 0, "root"), (3, 15, 0, "root")],
          "volume-max: voice call, system and music at their maximum, as \"root\" (no Wi-Fi asked)")
    out, _, _ = run(w, "reassociate")
    check(out == ["OK"] and w.calls[-1] == "reconnect", "reassociate: reconnect")
    out, _, _ = run(w, "reassoc")
    check(out == ["OK"] and w.calls[-1] == "reassociate", "reassoc: reassociate")
    # a fixed address on network 1, its key kept (the privileged list's own config goes back in)
    n1 = w.net(1); n1.preSharedKey = "k" * 64
    out, _, _ = run(w, "ip", "1", "192.168.1.50/24", "192.168.1.1", "192.168.1.1", "9.9.9.9")
    c1 = w.net(1)
    check(out == ["1"] and c1 is n1 and c1.ipAssignment == "STATIC" and c1.staticIp.view() == ("192.168.1.50/24", "192.168.1.1", ["192.168.1.1", "9.9.9.9"])
          and w.calls[-1][:3] == ("add", '"Café"', "k" * 64), "ip: StaticIpConfiguration on the network, STATIC, its key kept, the id printed")
    out, _, _ = run(w, "ip", "1", "10.0.0.7/8", "10.0.0.1", "10.0.0.1")
    check(out == ["1"] and w.net(1).staticIp.view() == ("10.0.0.7/8", "10.0.0.1", ["10.0.0.1"]), "ip: one DNS server")
    out, _, _ = run(w, "ip", "1", "auto")
    check(out == ["1"] and w.net(1).ipAssignment == "DHCP" and w.net(1).staticIp is None, "ip auto: DHCP, no static configuration")
    out, _, _ = run(w, "ip", "9", "auto")
    check(out == ["FAIL"], "ip of no such network: FAIL")
    # Android 9: the same verbs through the signatures with a package name; every call must carry "android"
    w9 = Wifi9()
    out, _, _ = run(w9, "wifi-on")
    check(out == ["OK"] and w9.enabled and w9.calls[-1] == ("wifi", "android", True), "api 28: wifi-on names the caller")
    out, _, _ = run(w9, "add", "486f6d65", psk)
    check(out == ["0"] and w9.calls[-1] == ("add", '"Home"', psk, True, [1]), "api 28: add (config, package)")
    out, _, _ = run(w9, "select", "0")
    check(out == ["OK"] and w9.calls[-2:] == [("enable", 0, True), "reconnect"], "api 28: select, reconnect(package)")
    out, _, _ = run(w9, "enable", "0", "keep")
    check(out == ["OK"] and w9.calls[-1] == ("enable", 0, False), "api 28: enable keep")
    w9.current, w9.state, w9.ip = 0, "COMPLETED", 0x1401a8c0
    out, _, _ = run(w9, "status")
    check(out == ["wpa_state=COMPLETED", "id=0", 'ssid="Home"', "ip_address=192.168.1.20", "freq=2437"],
          "api 28: status through getConnectionInfo(package)")
    out, _, _ = run(w9, "list_networks")
    check(out == ["network id / ssid / bssid / flags", '0\t"Home"\tany\t'],
          "api 28: list_networks unwraps the ParceledListSlice")
    out, _, _ = run(w9, "keys")
    check(out == ["0\t" + psk], "api 28: keys through the privileged list slice")
    out, _, _ = run(w9, "scan")
    check(out == ["OK"] and w9.calls[-1] == "scan", "api 28: scan is startScan(package)")
    out, _, _ = run(w9, "scan_results")
    check(len(out) == 3 and out[1].endswith("\tHome"), "api 28: scan_results asks with the package")
    out, _, _ = run(w9, "remove", "0")
    check(out == ["OK"] and not w9.nets, "api 28: remove (id, package)")
    out, _, _ = run(w9, "reassociate")
    check(out == ["OK"] and w9.calls[-1] == "reconnect", "api 28: reassociate")
    out, _, _ = run(w9, "add", "486f6d65", psk)
    out, _, _ = run(w9, "ip", out[0], "192.168.1.50/24", "192.168.1.1", "192.168.1.1")
    check(out == ["1"] and w9.net(1).ipAssignment == "STATIC" and w9.net(1).staticIp.view()[0] == "192.168.1.50/24",
          "api 28: ip through the privileged slice and addOrUpdateNetwork(config, package)")
    out, _, _ = run(w9, "reassoc")
    check(out == ["OK"] and w9.calls[-1] == "reassociate", "api 28: reassoc(package)")
    check(set(w9.pkgs) == {"android"}, "api 28: every call carried the package")
    check.done("wifictl.dex: all verbs as expected")


if __name__ == "__main__":
    main()
