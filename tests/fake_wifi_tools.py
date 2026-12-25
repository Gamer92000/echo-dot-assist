#!/usr/bin/env python3
"""Stand-ins for what scripts/device/wifi.sh calls on the Echo (wpa_cli, ifconfig, getprop, setprop, dhcpcd, ping, stop,
start), named by argv[0], over one JSON file (FAKE_WIFI_WORLD): wpa_supplicant's networks and the one it is on, the
networks on the air with their password, DHCP and router, and dhcpcd's lease.  As wpa_supplicant does: a new network
starts disabled, select_network disables the others, nothing reaches the saved configuration before save_config, SSIDs
print with printf_encode.  As the Dot 2 does (2026-10-07): dhcpcd runs with -K, so the lease, the address on wlan0 and
the old router's ARP entry stay through any change of network until "dhcpcd -n" asks again; its hook writes the
dhcp.wlan0.* properties then.  A fixed address as on the Dot 2 (2026-11-24): init's dhcpcd-static takes the
dhcp.wlan0.* properties at its start, its address alone on wlan0, reason STATIC; on Android as on checkers: the
network's IP configuration is stored at once and taken at the next association (wifictl reassoc).  Addresses another
device has (world "taken") answer a ping's ARP.  For tests/fake_web_wifi.py."""
import fcntl, hashlib, json, os, sys

WORLD = os.environ.get("FAKE_WIFI_WORLD")         # unset where a test imports dex_esc


def esc(b):
    """wpa_supplicant's printf_encode"""
    out = ""
    for c in b:
        if c in (0x22, 0x5c): out += "\\" + chr(c)
        elif c == 0x1b: out += "\\e"
        elif c == 0x0a: out += "\\n"
        elif c == 0x0d: out += "\\r"
        elif c == 0x09: out += "\\t"
        elif 0x20 <= c < 0x7f: out += chr(c)
        else: out += "\\x%02x" % c
    return out


def dex_esc(b):
    """wifictl.dex's sesc: a name as WifiService hands it (text), only backslash, tab, LF and CR escaped"""
    t = b.decode("utf-8", "replace")
    return t.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n").replace("\r", "\\r")


def value(v):
    """a set_network value: "quoted text" or hex"""
    return v[1:-1].encode() if v.startswith('"') and v.endswith('"') and len(v) >= 2 else bytes.fromhex(v)


def psk_of(net):
    p = net.get("psk")
    if p is None: return None
    if p.startswith('"'): return hashlib.pbkdf2_hmac("sha1", p[1:-1].encode(), bytes.fromhex(net["ssid"]), 4096, 32).hex()
    return p


def air_of(w, net):
    return next((a for a in w["air"] if a["hex"] == net.get("ssid")), None)


def associate(w):
    """what wpa_supplicant gets to by the time anyone asks: on the network it was told to take, or the best enabled one"""
    if w.get("current") is not None: return "COMPLETED"
    tgt = next((n for n in w["networks"] if n["id"] == w.get("target")), None)
    if w.get("settle") and tgt and air_of(w, tgt): w["settle"] -= 1; return "ASSOCIATING"     # a look or two on the way, as on the Echo
    nets = [n for n in w["networks"] if n["id"] == w.get("target")] if w.get("target") is not None else \
        sorted((n for n in w["networks"] if not n["disabled"]), key=lambda n: -n["priority"])
    state = "SCANNING"
    for n in nets:
        a = air_of(w, n)
        if not a: continue
        want = a.get("psk")
        if (want is None and n.get("key_mgmt") == "NONE") or (want is not None and n.get("key_mgmt") == "WPA-PSK" and psk_of(n) == want):
            w["current"] = n["id"]; return "COMPLETED"
        state = "4WAY_HANDSHAKE" if want is not None else "ASSOCIATING"
    return state


def connected(w):
    """(network, its air entry) while on one"""
    associate(w)
    n = next((n for n in w["networks"] if n["id"] == w.get("current")), None)
    return (n, air_of(w, n)) if n else (None, None)


def on_bss(w, air):
    """the access point of the network it is on: world "bssid" (roaming, tests/fake_wifi_roam.py), else the first"""
    return next((b for b in air["bss"] if b[0] == w.get("bssid")), air["bss"][0])


def roam_to(w, target):
    """wpa_cli roam as the Dots' wpa_supplicant does it: Amazon's picker (world "picker") takes another access point
    unless the network is pinned to the target; one in "refuse" is not joined (the Echo stays where it was), one in
    "hang" never answers its authentication (issue #282: the Echo is off the network until told to go elsewhere)"""
    n, air = connected(w)
    if not n or not any(b[0] == target for b in air["bss"]): return "FAIL"
    if n.get("bssid") not in (None, target): return "FAIL"
    if target in w.get("refuse", []): return "OK"
    if target in w.get("hang", []): w["authing"] = target; return "OK"
    w.pop("authing", None)
    w["bssid"] = target if n.get("bssid") == target or not w.get("picker") else w["picker"]
    w.setdefault("roams", []).append([target, n.get("bssid")])
    return "OK"


def wpa(w, args):
    cmd, a = args[0], args[1:]
    net = lambda i: next((n for n in w["networks"] if str(n["id"]) == i), None)
    if cmd == "status":
        st = "AUTHENTICATING" if w.get("authing") else associate(w)
        if st != "COMPLETED": return f"wpa_state={st}\naddress=02:00:00:00:00:01"
        n, air = connected(w)
        b = on_bss(w, air)
        lines = [f"bssid={b[0]}", f"freq={b[1]}", f"ssid={esc(bytes.fromhex(n['ssid']))}", f"id={n['id']}",
                 "mode=station", "wpa_state=COMPLETED"]
        if "addrs" in w and "svc" in w:            # wpa_cli reads the interface's address (init's dhcpcd world)
            if w["addrs"]: lines.append(f"ip_address={w['addrs'][0]}")
        elif air.get("dhcp", True): lines.append(f"ip_address={air['ip']}")
        return "\n".join(lines + ["address=02:00:00:00:00:01"])
    if cmd == "list_networks":
        rows = ["network id / ssid / bssid / flags"]
        for n in w["networks"]:
            fl = "[CURRENT]" if n["id"] == w.get("current") else "[DISABLED]" if n["disabled"] else ""
            rows.append(f"{n['id']}\t{esc(bytes.fromhex(n.get('ssid', '')))}\tany\t{fl}")
        return "\n".join(rows)
    if cmd == "add_network":
        i = w["next_id"]; w["next_id"] += 1
        w["networks"].append({"id": i, "disabled": 1, "priority": 0}); return str(i)
    if cmd == "set_network":
        n = net(a[0])
        if not n or len(a) != 3: return "FAIL"
        k, v = a[1], a[2]
        if k == "ssid": n["ssid"] = value(v).hex()
        elif k == "psk":
            if not (v.startswith('"') or (len(v) == 64 and all(c in "0123456789abcdef" for c in v))): return "FAIL"
            n["psk"] = v
        elif k in ("priority", "scan_ssid", "disabled"): n[k] = int(v)
        elif k == "bssid" and v == "any": n.pop("bssid", None)
        else: n[k] = v
        return "OK"
    if cmd == "get_network":
        n = net(a[0])
        if not n: return "FAIL"
        if a[1] == "ssid":
            if w.get("ssid_fails"): return "FAIL"            # wpa_cli not answering as it should
            b = bytes.fromhex(n["ssid"])
            return f'"{b.decode()}"' if all(0x20 <= c < 0x7f for c in b) else n["ssid"]
        if a[1] == "psk": return "*"
        return str(n.get(a[1], "FAIL"))
    if cmd == "select_network":
        if not net(a[0]): return "FAIL"
        for n in w["networks"]:
            if n["disabled"] != 2: n["disabled"] = 0 if str(n["id"]) == a[0] else 1
        w["current"] = None; w["target"] = int(a[0]); w["settle"] = 2; return "OK"
    if cmd == "enable_network":
        n = net(a[0])
        if not n: return "FAIL"
        n["disabled"] = 0; return "OK"
    if cmd == "remove_network":
        n = net(a[0])
        if not n: return "FAIL"
        w["networks"].remove(n)
        if w.get("current") == n["id"] or w.get("target") == n["id"]: w["current"] = w["target"] = None
        return "OK"
    if cmd == "reassociate": w["current"] = w["target"] = None; w.pop("authing", None); return "OK"
    if cmd == "signal_poll":
        if w.get("authing"): return "FAIL"
        n, air = connected(w)
        return f"RSSI={on_bss(w, air)[2]}\nLINKSPEED=65\nNOISE=9999\nFREQUENCY={on_bss(w, air)[1]}" if n else "FAIL"
    if cmd == "bss":                                # what the roaming reads: age and the access point's elements
        for air in w["air"]:
            for b in air["bss"]:
                if b[0] == a[0]: return f"bssid={b[0]}\nfreq={b[1]}\nlevel={b[2]}\nage=0\nie={w.get('ies', {}).get(b[0], '0003616263')}"
        return "FAIL"
    if cmd == "roam": return roam_to(w, a[0])
    if cmd == "wnm_bss_query":                      # an access point that takes BSS transition queries moves the Echo
        if w.get("btm_to"): w["bssid"] = w.pop("btm_to")
        return "OK"
    if cmd == "save_config":
        if w.get("save_fails"): return "FAIL"
        w["saved"] = json.loads(json.dumps(w["networks"])); return "OK"
    if cmd == "scan": return "OK"
    if cmd == "scan_results":
        rows = ["bssid / frequency / signal level / flags / ssid"]
        for air in w["air"]:
            for bssid, freq, sig in air["bss"]:          # world "country": the column a Dot 5 prints before the SSID
                rows.append(f"{bssid}\t{freq}\t{sig}\t{air['flags']}\t" + (f"{w['country']} \t" if w.get("country") else "") + esc(bytes.fromhex(air['hex'])))
        return "\n".join(rows)
    return "UNKNOWN COMMAND"


def wifictl(w, args):
    """scripts/device/wifictl.dex, as WifiService would answer: the framework world of a model with
    ANDROID=1 (checkers).  Its calls land in the same world the wpa_cli fake serves; the shapes it prints
    are wpa_cli's (that is what wifi.sh expects), with WifiService's habits: adding a network with a name
    already there replaces it, the framework saves every change at once (the world is the store), it hands
    out an address with the network it connects to (no dhcpcd), and WifiInfo quotes the name."""
    verb = args[0] if args else ""
    if verb == "wifi-on": return "OK"
    if verb == "name": return bytes.fromhex(args[1]).decode() if len(args) > 1 else ""
    if verb == "scan": return "OK"
    if verb in ("status", "list_networks", "scan_results"):
        if verb == "status" and w.get("reassoc_off"):          # a look off the network while it reassociates
            w["reassoc_off"] -= 1; return "wpa_state=DISCONNECTED\nid=-1"
        if verb == "status":
            st = associate(w)
            n, air = connected(w)
            if st == "COMPLETED" and air and air.get("gw") and air["gw"] not in ("", "0"):
                gwhex = "".join("%02X" % int(x) for x in reversed(air["gw"].split(".")))
                with open(w["route_file"], "w") as r:          # the default route, as /proc/net/route has it
                    r.write("Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\n"
                            f"wlan0\t00000000\t{gwhex}\t0003\t0\t0\t0\t00000000\t0\t0\t0\n")
            if st != "COMPLETED": return "wpa_state=%s\nid=-1" % st
            lines = ["wpa_state=COMPLETED", "id=%d" % n["id"], 'ssid="%s"' % dex_esc(bytes.fromhex(n["ssid"]))]
            if (n.get("ipconf_on") or {}).get("ip"): lines.append("ip_address=%s" % n["ipconf_on"]["ip"])
            elif air.get("dhcp", True) and air["ip"] not in ("", "0"):
                lines.append("ip_address=%s" % air["ip"])
            return "\n".join(lines)
        if verb == "scan_results":                              # ScanResult.SSID through sesc, no country column
            return "\n".join(["bssid / frequency / signal level / flags / ssid"] +
                             [f"{b}\t{f}\t{g}\t{air['flags']}\t" + dex_esc(bytes.fromhex(air["hex"]))
                              for air in w["air"] for b, f, g in air["bss"]])
        return wpa(w, args)
    if verb == "keys":                                          # getPrivilegedConfiguredNetworks: the stored keys
        return "\n".join("%d\t%s" % (n["id"], n.get("psk") or "-") for n in w["networks"])
    if verb == "add" and w.get("radio_off", 0) > 0:             # the radio still coming up: no network added
        w["radio_off"] -= 1; return "-1"
    # Android 7: only a network's creator or the system user may change it ("Not authorized to update network"):
    # "creator" of a network (a uid; none = anyone may), the caller's uid from runas (FAKE_WIFI_UID, root otherwise)
    uid = int(os.environ.get("FAKE_WIFI_UID", "0"))
    may = lambda n: n.get("creator") in (None, uid) or uid == 1000
    if verb == "add":
        ssid = value(args[1])
        for n in w["networks"]:
            if n.get("ssid") == ssid.hex():                     # the same name replaces, not a second entry
                if not may(n): return "-1"
                break
        else:
            i = w["next_id"]; w["next_id"] += 1
            n = {"id": i, "disabled": 0, "priority": 0, "ssid": ssid.hex(), "creator": uid}
            w["networks"].append(n)
        n["scan_ssid"] = 1                                      # wifictl sets hiddenSSID: found when not broadcast
        if args[2] == "-": n.pop("psk", None); n["key_mgmt"] = "NONE"
        else: n["psk"] = args[2]; n["key_mgmt"] = "WPA-PSK"
        w["saved"] = json.loads(json.dumps(w["networks"])); return str(n["id"])
    if verb == "select":
        n = next((n for n in w["networks"] if str(n["id"]) == args[1]), None)
        if not n or not may(n): return "FAIL"
        n["ipconf_on"] = n.get("ipconf")
        for n in w["networks"]:
            if n["disabled"] != 2: n["disabled"] = 0 if str(n["id"]) == args[1] else 1
        w["current"] = None; w["target"] = int(args[1]); w["settle"] = 2; w["saved"] = json.loads(json.dumps(w["networks"])); return "OK"
    if verb == "enable":
        n = next((n for n in w["networks"] if str(n["id"]) == args[1]), None)
        if not n: return "FAIL"
        n["disabled"] = 0
        if len(args) > 2 and args[2] == "only":
            for o in w["networks"]:
                if o["disabled"] != 2 and o is not n: o["disabled"] = 1
        w["saved"] = json.loads(json.dumps(w["networks"])); return "OK"
    if verb == "remove":
        n = next((n for n in w["networks"] if str(n["id"]) == args[1]), None)
        if not n: return "FAIL"
        w["networks"].remove(n)
        if w.get("current") == n["id"] or w.get("target") == n["id"]: w["current"] = w["target"] = None
        w["saved"] = json.loads(json.dumps(w["networks"])); return "OK"
    if verb == "reassociate": w["current"] = w["target"] = None; return "OK"
    if verb == "reassoc":                                       # the link made again: each network's IP configuration taken
        w["current"] = w["target"] = None; w["reassoc_off"] = 1
        for n in w["networks"]: n["ipconf_on"] = n.get("ipconf")
        return "OK"
    if verb == "ip":                                            # stored, not taken until the network is joined again
        n = next((n for n in w["networks"] if str(n["id"]) == args[1]), None)
        if not n or not may(n): return "-1"
        if args[2] == "auto": n.pop("ipconf", None)
        else:
            a, pre = args[2].split("/")
            n["ipconf"] = {"ip": a, "prefix": int(pre), "gw": args[3], "dns": args[4:]}
        w["saved"] = json.loads(json.dumps(w["networks"])); return str(n["id"])
    return "FAIL"


def main():
    tool = os.path.basename(sys.argv[0]); args = sys.argv[1:]
    if tool == "app_process": args = args[2:]                 # app_process / Wifictl <verb> ...
    with open(WORLD, "r+") as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        w = json.load(f); out = ""; rc = 0
        w.setdefault("calls", []).append(" ".join([tool] + args))
        if tool == "wpa_cli":
            while args and (args[0] in ("-i", "-p") or args[0].startswith("-g") or args[0].startswith("IFNAME=")):
                args = args[2:] if args[0] in ("-i", "-p") else args[1:]     # the interface's socket, or the global one
            out = wpa(w, args)
        elif tool == "app_process":
            out = wifictl(w, args)
        elif tool == "ifconfig":                    # the lease's address, whatever network the Echo is on now
            ip = w["lease"]["ip"]; mask = "255.255.255.0"
            if "svc" in w:                          # init's dhcpcd: the interface's own addresses, the first shown
                addrs = w.setdefault("addrs", [ip] if ip else [])
                if args[1:2] == ["0.0.0.0"]: addrs[:1] = []
                ip = addrs[0] if addrs else ""
                if w["svc"].get("dhcpcd-static") == "running" and ip == w["props"].get("ipaddress"): mask = w["props"].get("mask", mask)
            if os.environ.get("ANDROID"):
                n, air = connected(w)               # Android's DHCP: the address comes with its network
                ip = air["ip"] if n and air and air.get("dhcp", True) and air["ip"] not in ("", "0") else ""
                fx = (n or {}).get("ipconf_on")
                if fx: ip = fx["ip"]; mask = ".".join(str((0xffffffff << (32 - fx["prefix"]) & 0xffffffff) >> k & 255) for k in (24, 16, 8, 0))
            out = "wlan0     Link encap:Ethernet  HWaddr 02:00:00:00:00:01" if len(args) <= 1 else ""   # setting prints nothing
            if ip and out: out += f"\n          inet addr:{ip}  Bcast:{ip.rsplit('.', 1)[0]}.255  Mask:{mask}"
        elif tool == "getprop":
            k = args[0] if args else ""
            if k.startswith("dhcp.wlan0."):
                p = k[len("dhcp.wlan0."):]
                out = w["props"].get(p, "") or {"ipaddress": w["lease"]["ip"], "gateway": w["lease"]["gw"]}.get(p, "")
            elif k.startswith("init.svc."):          # "svc" in the world: as init, nothing for a service never started
                service = k[len("init.svc."):]
                if service == "wifisvc" and w.get("svc", {}).get(service) == "restarting":
                    polls = w.get("wifisvc_stop_polls", 0) + 1
                    w["wifisvc_stop_polls"] = polls
                    if not w.get("wifisvc_stuck") and polls >= w.get("wifisvc_stop_delay", 1):
                        w["svc"][service] = "stopped"
                out = "stopped" if "svc" not in w else w["svc"].get(service, "")
        elif tool == "setprop":
            if args[0].startswith("dhcp.wlan0."): w["props"][args[0][len("dhcp.wlan0."):]] = args[1]
        elif tool == "stop" and args[:1] in (["dhcpcd-wlan0"], ["dhcpcd-static"]) and "svc" in w:
            if args[0] in w["svc"]: w["svc"][args[0]] = "stopped"
        elif tool == "start" and args[:1] == ["dhcpcd-static"] and "svc" in w:
            # dhcpcd_static.sh: the properties as they are now; the address on wlan0 at once, reason STATIC
            n, air = connected(w)
            w["svc"]["dhcpcd-static"] = "running"; pr = w["props"]
            w.setdefault("static_starts", []).append([pr.get("ipaddress"), pr.get("mask"), pr.get("gateway"), pr.get("dns1"), pr.get("dns2")])
            addrs = w.setdefault("addrs", [])
            if n and pr.get("ipaddress") and pr["ipaddress"] not in addrs: addrs.append(pr["ipaddress"])
            pr.update(result="ok", reason="STATIC")
            if n and air.get("reason_after_lease"): pr["reason"] = air["reason_after_lease"]   # dhcpcd with -S: IPv6 as with a lease
        elif tool == "ip":                          # Android's route tables: what the world says (none here)
            out = w.get("ip_route", "")
        elif tool == "dhcpcd" or (tool == "start" and args[:1] == ["dhcpcd-wlan0"]):   # -n: ask again, or init's service
            n, air = connected(w)                   # starting: a lease only from a network that has DHCP
            if tool == "start" and "svc" in w:      # init's -K: the carrier is read once, at its start
                w["svc"]["dhcpcd-wlan0"] = "running"; w["carrier"] = n is not None
            # "dhcpcd -n" takes its own arguments, link checks on: started off a network, it waits for a carrier for good
            stale = tool == "dhcpcd" and "svc" in w and not w.get("carrier")
            if n and air.get("dhcp", True) and not stale:
                w["props"].update(result="ok", reason="RENEW" if w["lease"]["ip"] == air["ip"] else "BOUND", ipaddress="", gateway="")
                if air.get("reason_after_lease"):   # IPv6's hook writes over the reason of the IPv4 lease
                    w["props"]["reason"] = air["reason_after_lease"]
                if "svc" in w:                      # a dhcpcd started anew does not know what a killed one left (SIGKILL)
                    addrs = w.setdefault("addrs", [w["lease"]["ip"]] if w["lease"]["ip"] else [])
                    if tool == "dhcpcd" and w["lease"]["ip"] in addrs: addrs.remove(w["lease"]["ip"])
                    if air["ip"] not in addrs: addrs.append(air["ip"])
                w["lease"] = {"ip": air["ip"], "gw": air["gw"]}
        elif tool in ("stop", "start") and "svc" in w:
            service = args[0]
            if tool == "stop" and service == "wifisvc" and (w.get("wifisvc_stuck") or w.get("wifisvc_stop_delay")):
                w["svc"][service] = "restarting"
                w["wifisvc_stop_polls"] = 0
            else:
                w["svc"][service] = "stopped" if tool == "stop" else "running"
        elif tool == "sleep":
            pass
        elif tool == "ping":                        # the ARP cache: entries stay, the one asked for is filled in if there
            n, air = connected(w); rc = 1
            arp = {l.split()[0]: l for l in open(w["arp_file"]).read().splitlines()[1:] if l.strip()} if os.path.exists(w["arp_file"]) else {}
            if n and air.get("arp", True) and air["gw"] == args[-1]:
                arp[air["gw"]] = f"{air['gw']:<16} 0x1         0x2         aa:bb:cc:dd:ee:ff     *        wlan0"; rc = 0
            elif n and args[-1] in w.get("taken", []):  # another device has that address
                arp[args[-1]] = f"{args[-1]:<16} 0x1         0x2         aa:bb:cc:dd:ee:09     *        wlan0"; rc = 0
            with open(w["arp_file"], "w") as a:
                a.write("IP address       HW type     Flags       HW address            Mask     Device\n" + "".join(l + "\n" for l in arp.values()))
        # stop, start (other services): nothing to say
        f.seek(0); f.truncate(); json.dump(w, f)
    if out: print(out)
    sys.exit(rc)


if __name__ == "__main__":      # tests import dex_esc
    main()
