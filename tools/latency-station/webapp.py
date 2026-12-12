#!/usr/bin/env python3
"""The latency station's page (docs/sendspin-latency.md): pick an Echo, the room's temperature and the microphone's
positions; the page asks for each position, runs the chirps there (station.py's measure), and shows every chirp, every
run, each chirp's recording and the one number at the end.

Every session is kept in ~/station/sessions/<id>/ (session.json, each run's folder) and is looked at by its own
address (#/s/<id>) without touching the station: only a measurement under way is the station's (the active one), and
it ends as the last position's runs do, or by Finish / Close.

    webapp.py [--port 8080]

Nothing here asks who you are: it is for the station's own network.
"""
import argparse
import asyncio
import json
import os
import re
import shutil
import statistics
import time
import traceback

from aiohttp import web

import station

HERE = os.path.dirname(os.path.abspath(__file__))
SESSIONS = os.path.expanduser("~/station/sessions")
POSITIONS_MAX = 3                       # the chart's colours: three categorical slots stay apart for every reader

active = None                           # the measurement under way, or None
task = None                             # its runs, while they run
players_cache = {"at": 0, "list": []}


def models():
    """What each model's hassmic counts as its music latency (install.sh: models.py from devices/*/board.c)."""
    try:
        return json.load(open(os.path.join(HERE, "models.json")))
    except (OSError, ValueError):
        return {"default_ms": 70, "models": {}}


def model_of(name):
    """hassmic announces its model's name and the MAC's last three bytes ("Echo Dot 5 fc66a9")."""
    m = re.fullmatch(r"(.+) [0-9a-f]{6}", name or "")
    known = models()
    entry = known["models"].get(m.group(1)) if m else None
    if entry is None:
        return {"model": m.group(1) if m else None, "codename": None, "counts_ms": known["default_ms"], "measured": False}
    ms = entry["music_latency_ms"]
    return {"model": m.group(1), "codename": entry["codename"], "counts_ms": ms or known["default_ms"],
            "measured": ms is not None}


def now_iso():
    return time.strftime("%Y-%m-%d %H:%M:%S")


def sdir(sid):
    return os.path.join(SESSIONS, sid)


def save(s):
    os.makedirs(sdir(s["id"]), exist_ok=True)
    tmp = os.path.join(sdir(s["id"]), "session.json.tmp")
    with open(tmp, "w") as f:
        json.dump({k: v for k, v in s.items() if k != "token"}, f, indent=1)
    os.replace(tmp, os.path.join(sdir(s["id"]), "session.json"))


def load(sid):
    if not sid.replace("-", "").isdigit():
        return None
    try:
        return json.load(open(os.path.join(sdir(sid), "session.json")))
    except (OSError, ValueError):
        return None


def quantile(v, q):
    v = sorted(v)
    k = (len(v) - 1) * q
    lo = int(k)
    return v[lo] + (v[min(lo + 1, len(v) - 1)] - v[lo]) * (k - lo)


def summarise(s):
    """The session's numbers: every run's, every position's, the one at the end."""
    runs = [r for r in s["runs"] if r.get("median_ms") is not None]
    if not runs:
        return None
    every = [c["late_ms"] for r in runs for c in r["chirps"]]
    meds = [r["median_ms"] for r in runs]
    final = statistics.median(every)
    by_pos = {}
    for r in runs:
        by_pos.setdefault(r["position_cm"], []).append(r)
    positions = [{"cm": cm, "median_ms": statistics.median([c["late_ms"] for r in rs for c in r["chirps"]]),
                  "runs": len(rs), "run_medians": [r["median_ms"] for r in rs]} for cm, rs in by_pos.items()]
    pm = [p["median_ms"] for p in positions]
    out = {"final_ms": final, "chirps": len(every), "runs": len(runs),
           "run_spread_ms": max(meds) - min(meds), "run_sd_ms": statistics.stdev(meds) if len(meds) > 1 else None,
           "position_spread_ms": max(pm) - min(pm) if len(pm) > 1 else None, "positions": positions,
           "p10_ms": quantile(every, 0.1), "p90_ms": quantile(every, 0.9)}
    if s.get("assumed_ms") is not None:
        out["suggested_ms"] = s["assumed_ms"] + final      # the latency the Echo should count: what it counts + how late
    return out


def public(s):
    if s is None:
        return None
    d = {k: v for k, v in s.items() if k not in ("token",)}
    d["has_token"] = bool(s.get("token"))
    d["summary"] = summarise(s)
    d["runs"] = [{k: v for k, v in r.items() if k != "capture"} for r in s["runs"]]
    d["active"] = active is not None and active["id"] == s["id"]
    return d


async def discover():
    """The Sendspin players announced over mDNS (avahi-browse: hassmic's own announcement names the Echo)."""
    if time.time() - players_cache["at"] < 8 and players_cache["list"]:
        return players_cache["list"]
    found = {}
    for _ in range(3):                  # -t ends with the cache's dump: a cold cache can end it before any answer
        found = parse_avahi(await avahi_once())
        if found:
            break
        await asyncio.sleep(1.5)
    if found:
        players_cache.update(at=time.time(), list=sorted(found.values(), key=lambda p: p["name"]))
    return sorted(found.values(), key=lambda p: p["name"])


async def avahi_once():
    proc = await asyncio.create_subprocess_exec("avahi-browse", "-rtp", "_sendspin._tcp", stdout=asyncio.subprocess.PIPE,
                                                stderr=asyncio.subprocess.DEVNULL)
    try:
        out, _ = await asyncio.wait_for(proc.communicate(), 6)
    except asyncio.TimeoutError:
        proc.kill(); out = b""
    return out.decode(errors="replace")


def parse_avahi(text):
    found = {}
    for line in text.splitlines():
        f = line.split(";")
        if len(f) < 10 or f[0] != "=" or f[2] != "IPv4":
            continue
        txt = {}
        for part in f[9:]:
            for kv in part.split('" "'):
                kv = kv.strip('"')
                if "=" in kv:
                    k, v = kv.split("=", 1); txt[k] = v
        name = txt.get("name", f[3])
        url = f"ws://{f[7]}:{f[8]}{txt.get('path', '/sendspin')}"
        found[url] = {"name": name, "url": url, "address": f[7], **model_of(name)}
    return found


def progress(**kw):
    active["progress"] = {**active.get("progress", {}), **kw, "at": time.time()}


async def run_position():
    """The runs at the current position, one after the other; then the next position's question, or the end."""
    global active
    s = active
    cm = s["positions"][s["pos"]]
    try:
        for k in range(s["run_in_pos"], s["runs_per_position"]):
            s["run_in_pos"] = k
            name = f"{cm:g}cm-{k + 1}"
            o = station.Opts(player=s["player"]["url"], distance=cm / 100, temp=s["temp"], chirps=s["chirps"],
                             lead=s["lead"], volume=s["volume"], token=s.get("token"))
            progress(stage="starting", run=k + 1, runs=s["runs_per_position"], sent=0, of=s["chirps"], started=time.time())
            res = await station.measure(o, os.path.join(sdir(s["id"]), name), lambda stage, **kw: progress(stage=stage, **kw))
            s.pop("token", None)                         # paired now: the record is the station's, the token not needed
            res.update(position_cm=cm, run=k + 1, name=name, temp_c=s["temp"], at=now_iso())
            s["runs"].append(res)
            save(s)
        s["run_in_pos"] = 0
        s["pos"] += 1
        s["progress"] = {}
        if s["pos"] < len(s["positions"]):
            s["state"] = "place"
        else:
            s["state"] = "done"; s["finished"] = now_iso(); active = None
        save(s)
    except asyncio.CancelledError:
        s["state"] = "place"; s["progress"] = {}
        save(s)
        raise
    except Exception as e:  # noqa: BLE001  shown on the page, the run can be tried again
        traceback.print_exc()
        s["state"] = "error"
        s["error"] = str(e) or type(e).__name__
        s["needs_token"] = "pairing token" in s["error"]
        s["progress"] = {}
        save(s)


def busy():
    return task is not None and not task.done()


def jerr(msg, status=409):
    return web.json_response({"error": msg}, status=status)


async def api_state(_req):
    return web.json_response({"active": public(active), "busy": busy(), "positions_max": POSITIONS_MAX})


async def api_players(_req):
    return web.json_response({"players": await discover()})


async def api_start(req):
    global active
    if active is not None:
        return jerr(f"a measurement is under way ({active['player']['name']}): finish or close it first")
    b = await req.json()
    try:
        positions = [float(p) for p in b["positions"]][:POSITIONS_MAX]
        if not positions or any(not 1 <= p <= 300 for p in positions):
            raise ValueError("positions between 1 and 300 cm")
        sid = time.strftime("%Y%m%d-%H%M%S")
        active = {
            "id": sid, "started": now_iso(), "state": "place",
            "player": {"name": b["player"]["name"], "url": b["player"]["url"]},
            "temp": float(b["temp"]), "positions": positions, "pos": 0, "run_in_pos": 0,
            "runs_per_position": max(1, min(10, int(b.get("runs", 3)))),
            "chirps": max(5, min(200, int(b.get("chirps", 30)))),
            "volume": None if b.get("volume") in (None, "") else max(0, min(100, int(b["volume"]))),
            "lead": max(2.0, min(300.0, float(b.get("lead", 70)))),
            "assumed_ms": None if b.get("assumed_ms") in (None, "") else float(b["assumed_ms"]),
            "note": str(b.get("note") or "")[:200],
            "runs": [], "progress": {}, "token": (b.get("token") or "").strip() or None,
        }
    except (KeyError, ValueError, TypeError) as e:
        return jerr(f"bad settings: {e}", 400)
    save(active)
    return web.json_response({"active": public(active)})


async def api_go(req):
    """The microphone is in place: run this position.  May carry the temperature now and a pairing token."""
    global task
    if active is None or active["state"] not in ("place", "error"):
        return jerr("nothing to run")
    if busy():
        return jerr("a run is under way")
    b = await req.json() if req.can_read_body else {}
    if b.get("temp") not in (None, ""):
        active["temp"] = float(b["temp"])
    if (b.get("token") or "").strip():
        active["token"] = b["token"].strip()
    active["state"] = "running"
    active.pop("error", None); active.pop("needs_token", None)
    task = asyncio.create_task(run_position())
    return web.json_response({"active": public(active)})


async def api_stop(_req):
    """Stop the run under way; the position stays to be run (again)."""
    if busy():
        task.cancel()
        try:
            await task
        except asyncio.CancelledError:
            pass
    return web.json_response({"active": public(active)})


async def api_close(_req):
    """The active measurement ends here: done with what it has (kept, as every session), or left to continue later."""
    global active
    if busy():
        return jerr("a run is under way: stop it first")
    sid = None
    if active is not None:
        sid = active["id"]
        if active["runs"]:
            active["state"] = "done"; active["finished"] = now_iso()
        else:
            active["state"] = "empty"
        save(active)
        active = None
    return web.json_response({"closed": sid})


async def api_sessions(_req):
    out = []
    if os.path.isdir(SESSIONS):
        for sid in sorted(os.listdir(SESSIONS), reverse=True):
            s = load(sid)
            if s is None:
                continue
            sm = summarise(s)
            out.append({"id": sid, "player": s["player"]["name"], "codename": model_of(s["player"]["name"])["codename"],
                        "started": s["started"], "state": s["state"],
                        "positions": s["positions"], "runs": len(s["runs"]), "chirps": s["chirps"],
                        "note": s.get("note", ""), "assumed_ms": s.get("assumed_ms"),
                        "run_medians": [r.get("median_ms") for r in s["runs"]],
                        "run_positions": [r.get("position_cm") for r in s["runs"]],
                        "final_ms": sm["final_ms"] if sm else None,
                        "run_spread_ms": sm["run_spread_ms"] if sm else None,
                        "active": active is not None and active["id"] == sid})
    return web.json_response({"sessions": out})


async def api_delete(req):
    """Sessions gone for good, each with its folder (recordings included); the one under way is the station's and stays."""
    b = await req.json()
    ids = b.get("ids") if isinstance(b, dict) else None
    if not isinstance(ids, list) or not ids or not all(isinstance(i, str) for i in ids):
        return jerr("ids: a list of session ids", 400)
    gone, kept = [], []
    for sid in dict.fromkeys(ids):
        if active is not None and active["id"] == sid:
            kept.append({"id": sid, "why": "under way"}); continue
        if load(sid) is None:                       # also refuses anything that is not a session id (load's check)
            kept.append({"id": sid, "why": "no such session"}); continue
        path = os.path.realpath(sdir(sid))
        if os.path.dirname(path) != os.path.realpath(SESSIONS):
            kept.append({"id": sid, "why": "not a session folder"}); continue
        shutil.rmtree(path)
        gone.append(sid)
    return web.json_response({"deleted": gone, "kept": kept})


async def api_session(req):
    sid = req.match_info["sid"]
    s = active if active is not None and active["id"] == sid else load(sid)
    if s is None:
        raise web.HTTPNotFound()
    return web.json_response({"session": public(s)})


async def api_assumed(req):
    """What the Echo counted during the session, set afterwards: the suggestion is what it counts + the result."""
    sid = req.match_info["sid"]
    live = active is not None and active["id"] == sid
    s = active if live else load(sid)
    if s is None:
        raise web.HTTPNotFound()
    b = await req.json()
    try:
        v = float(b["ms"])
        if not 0 <= v <= 1000:
            raise ValueError
    except (KeyError, ValueError, TypeError):
        return jerr("a latency in ms, 0 to 1000", 400)
    s["assumed_ms"] = v
    save(s)
    return web.json_response({"session": public(s)})


async def api_continue(req):
    """A session that stopped before its last position becomes the active one again, at its next position."""
    global active
    if active is not None:
        return jerr("another measurement is under way")
    s = load(req.match_info["sid"])
    if s is None:
        raise web.HTTPNotFound()
    if s["pos"] >= len(s["positions"]):
        return jerr("every position of it was run")
    s["state"] = "place"; s.pop("finished", None)
    active = s
    save(s)
    return web.json_response({"active": public(active)})


def run_of(req):
    s = load(req.match_info["sid"])
    if s is None:
        raise web.HTTPNotFound()
    r = next((r for r in s["runs"] if r.get("name") == req.match_info["run"]), None)
    if r is None:
        raise web.HTTPNotFound()
    out = os.path.join(sdir(s["id"]), r["name"])
    if r.get("chirps") and "frame" not in r["chirps"][0]:      # analysed before the page drew recordings: once more
        due = [int(v) for v in open(os.path.join(out, "due.txt")).read().split()]
        o = station.Opts(player=r.get("player", ""), distance=r["distance_m"], temp=r["temp_c"],
                         tau_frames=r["tau_us"] * station.RATE / 1e6)
        new = station.analyse(out, station.chirp(), due, o)
        keep = {k: r[k] for k in ("position_cm", "run", "name", "temp_c", "at") if k in r}
        r.clear(); r.update(new, **keep)
        live = active if active is not None and active["id"] == s["id"] else None
        if live is None:
            save(s)
    return s, r, out


async def api_overview(req):
    s, r, out = await asyncio.to_thread(run_of, req)
    return web.json_response(await asyncio.to_thread(station.run_overview, out, r))


async def api_chirp(req):
    s, r, out = await asyncio.to_thread(run_of, req)
    try:
        i = int(req.match_info["i"])
    except ValueError:
        raise web.HTTPNotFound()
    if not any(c["i"] == i for c in r["chirps"]):
        raise web.HTTPNotFound()
    return web.json_response(await asyncio.to_thread(station.chirp_view, out, i, r))


async def index(_req):
    return web.FileResponse(os.path.join(HERE, "web", "index.html"), headers={"Cache-Control": "no-store"})


async def eagle(_req):
    return web.FileResponse(os.path.join(HERE, "web", "eagle.js"), headers={"Cache-Control": "no-store"})


async def scream(_req):
    return web.FileResponse(os.path.join(HERE, "web", "scream.mp3"))


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--port", type=int, default=8080)
    a = p.parse_args()
    app = web.Application()
    app.add_routes([web.get("/", index), web.get("/eagle.js", eagle), web.get("/scream.mp3", scream), web.get("/api/state", api_state), web.get("/api/players", api_players),
                    web.post("/api/start", api_start), web.post("/api/go", api_go), web.post("/api/stop", api_stop),
                    web.post("/api/close", api_close), web.get("/api/sessions", api_sessions),
                    web.post("/api/sessions/delete", api_delete),
                    web.get("/api/sessions/{sid}", api_session), web.post("/api/sessions/{sid}/continue", api_continue),
                    web.post("/api/sessions/{sid}/assumed", api_assumed),
                    web.get("/api/sessions/{sid}/runs/{run}/overview", api_overview),
                    web.get("/api/sessions/{sid}/runs/{run}/chirp/{i}", api_chirp)])
    web.run_app(app, port=a.port, access_log=None)


if __name__ == "__main__":
    main()
