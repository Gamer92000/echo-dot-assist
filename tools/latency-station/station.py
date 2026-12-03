#!/usr/bin/env python3
"""The latency station's run (docs/sendspin-latency.md): one Sendspin player, chirps due at known server times,
their arrival at the microphone on the same clock.

Runs on the station's Pi, beside capstamp (in the same folder).  The server is aiosendspin's own, whose clock is
CLOCK_MONOTONIC_RAW (clock.py RawMonotonicClock), the clock capstamp stamps on: the chirp's due time T0 (what
commit_audio returns for its chunk, plus its offset in it) and the arrival T(n) need no conversion.

    station.py --player ws://<ip>:28928/sendspin --token token.txt --distance 0.10 --temp 23.5 [--chirps 30]
    station.py --again <run folder> --distance 0.10 --temp 23.5        (analyse a kept run again)

The first run pairs with the player's pairing token (an Echo's boot log, or Home Assistant's "Sendspin pairing
token"); the station's identity and the pairing record stay in --state, so later runs need no token.  webapp.py
runs the same functions behind a page.
"""
import argparse
import asyncio
import json
import os
import signal
import sys
import time
from dataclasses import dataclass

import numpy as np

import aiosendspin.noise as noise
from aiosendspin.noise import Identity
from aiosendspin.noise.pairing import PairingAttempt
from aiosendspin.noise.trust_store import FileServerPairingStore
from aiosendspin.models.types import ConnectionReason, PairMethod, PlayerCommand
from aiosendspin.server import SendspinServer, AudioFormat, ClientAddedEvent

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from fit import edge_fit  # noqa: E402

RATE = 48000
CHUNK = RATE // 10                      # 100 ms a commit
TAU_INMP441 = 17.2                      # the microphone's group delay, frames: 17.2/fs, its datasheet rev 1.1


@dataclass
class Opts:
    player: str                         # ws://<ip>:28928/sendspin
    distance: float                     # m, the speaker's grille to the microphone's port
    temp: float                         # °C
    chirps: int = 30
    every: float = 1.0                  # s between chirps
    settle: float = 10.0                # s for the player's clock filter on the new server
    lead: float = 2.0                   # s of the stream before the first chirp (mixsteer's glide: 70)
    level: float = -12.0                # dBFS
    volume: int | None = None           # the player's volume for the run, set back after
    tau_frames: float = TAU_INMP441
    state: str = "~/station/state"
    port: int = 8927
    token: str | None = None            # the pairing token's text (first run only)


def chirp(f0=500.0, f1=10000.0, ms=50, level_db=-12.0):
    """A linear sweep with a Hann window: broadband, one sharp correlation peak, no click at its ends."""
    n = int(RATE * ms / 1000)
    t = np.arange(n) / RATE
    x = np.sin(2 * np.pi * (f0 * t + (f1 - f0) * t * t / (2 * t[-1]))) * np.hanning(n)
    return x * 10 ** (level_db / 20)


def sound_speed(temp_c):
    return 331.3 * np.sqrt(1 + temp_c / 273.15)



async def set_volume(player, volume, say):
    """The player's volume for a run; returns what it was, to set back after.  aiosendspin sends the command only once
    the player's client/state has listed "volume" among its supported commands, and drops it without a word before
    that; until that state its volume reads 100, the dataclass's default.  The player role exists from the hello on,
    its first state comes after it: set right away, the volume command was dropped and the run played at whatever the
    Echo was set to (the chirps barely audible on an Echo turned down).  So: wait for the state, set, and wait for the
    player to report the new volume back."""
    for _ in range(100):
        if player.state_supported_commands:
            break
        await asyncio.sleep(0.1)
    if PlayerCommand.VOLUME not in player.state_supported_commands:
        raise RuntimeError("the Echo takes no volume from the server (no \"volume\" in its supported commands)")
    was = player.volume
    player.set_volume(volume)
    for _ in range(50):
        if player.volume == volume:
            say("volume", was=was, now=volume)
            return was
        await asyncio.sleep(0.1)
    raise RuntimeError(f"the Echo did not take volume {volume} (it reports {player.volume})")

async def play(o: Opts, ref, say=lambda stage, **kw: None):
    """Pairs if need be, streams silence with the chirps in it; returns each chirp's due time (server ns)."""
    state = os.path.expanduser(o.state)
    os.makedirs(state, exist_ok=True)
    keyf = os.path.join(state, "identity.key")
    if not os.path.exists(keyf):
        with open(os.open(keyf, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f:
            f.write(Identity.generate().private_bytes)
    ident = Identity.from_private_bytes(open(keyf, "rb").read())
    store = await FileServerPairingStore.open(os.path.join(state, "pairing.json"))
    loop = asyncio.get_running_loop()
    server = SendspinServer(loop, ident, "latency-station", pairing_store=store)
    added = asyncio.Queue()
    server.add_event_listener(lambda _s, ev: isinstance(ev, ClientAddedEvent) and added.put_nowait(ev.client_id))
    due = []
    try:
        await server.start_server(port=o.port, discover_clients=False)
        # A player keeps one server (hassmic: playback > pairing > idle, an idle newcomer only where it played
        # last; Music Assistant usually holds it, idle).  Paired: dial for playback, which takes it over.  Not
        # paired: a playback session is refused (pairing required), so dial once to learn the player, then pair by
        # dialling with the attempt, whose first activate is the pairing one and takes over as well.
        say("connecting")
        paired = any(True for _ in await store.list_records())
        server.connect_to_client(o.player, retry_initial_connection=False, retry_indefinitely=False,
                                 connection_reason=ConnectionReason.PLAYBACK if paired else ConnectionReason.DISCOVERY)
        try:
            cid = await asyncio.wait_for(added.get(), 20)
        except asyncio.TimeoutError:
            raise RuntimeError(f"no answer from {o.player}")
        client = server.get_client(cid)
        say("connected", name=client.info.name)
        if await store.record_by_client_id(cid) is None:
            if not o.token:
                raise RuntimeError("not paired with this Echo yet: its pairing token is needed once")
            tok = noise.decode_psk_token(o.token.strip())
            if tok.client_id != cid:
                raise RuntimeError("the pairing token is another Echo's")
            for _ in range(100):                        # turned away by the server it keeps: the dial ends
                if client.connection is None:
                    break
                await asyncio.sleep(0.1)
            say("pairing")
            await asyncio.wait_for(server.initiate_pairing(cid, PairingAttempt(
                method=PairMethod.PAIRING_PSK, pairing_psk=tok.pairing_psk, client_id=tok.client_id)), 30)
        for _ in range(300):
            if client.role("player@v1") is not None:
                break
            await asyncio.sleep(0.1)
        player = client.role("player@v1")
        if player is None:
            raise RuntimeError("the Echo gave no player role (not paired?)")
        was = None
        if o.volume is not None:
            was = await set_volume(player, o.volume, say)
        say("settling", seconds=o.settle)
        await asyncio.sleep(o.settle)           # the player's clock filter converges on the new server

        fmt = AudioFormat(sample_rate=RATE, bit_depth=16, channels=2)
        stream = client.group.start_stream()
        every = int(o.every * RATE)
        first = int(o.lead * RATE)              # silence first: the stream's start and its snap (and mixsteer's glide) done
        total = first + o.chirps * every + 2 * RATE
        starts = [first + i * every for i in range(o.chirps)]
        pos = 0
        say("lead", seconds=o.lead)
        while pos < total:
            buf = np.zeros(CHUNK)
            for s in starts:
                lo, hi = max(s, pos), min(s + len(ref), pos + CHUNK)
                if lo < hi:
                    buf[lo - pos:hi - pos] = ref[lo - s:hi - s]
            pcm = (np.clip(buf, -1, 1) * 32767).astype("<i2")
            stream.prepare_audio(np.repeat(pcm, 2).tobytes(), fmt)
            t0 = await stream.commit_audio()            # server µs (CLOCK_MONOTONIC_RAW) of this chunk's first frame
            for s in starts:
                if pos <= s < pos + CHUNK:
                    due.append(t0 * 1000 + (s - pos) * 1_000_000_000 // RATE)
                    say("chirps", sent=len(due), of=o.chirps)
            pos += CHUNK
            await stream.sleep_to_limit_buffer(1_000_000)
        await asyncio.sleep(2.5)                        # the last second queued in the player plays out
        await client.group.stop()
        if was is not None and was != o.volume:
            player.set_volume(was); await asyncio.sleep(0.5)
    finally:
        await server.close()
    return due


def tie(out):
    """The run's samples on the server's clock: T(k) = base + a + b k ns at which frame position k was reached (the
    early edge of capstamp's stamps), kept in tie.json with a sample of the stamps above it for the page."""
    path = os.path.join(out, "tie.json")
    try:
        return json.load(open(path))
    except (OSError, ValueError):
        pass
    head = open(os.path.join(out, "stamps.txt")).readline().strip()
    d = np.loadtxt(os.path.join(out, "stamps.txt"), comments="#", dtype=np.int64)
    n, t = d[:, 0].astype(float), (d[:, 1] - d[0, 1]).astype(float)
    a, b, r = edge_fit(n, t)
    a += np.quantile(r, 0.001)                          # the edge itself, under the fitted lowest fifth
    r = r - np.quantile(r, 0.001)
    pick = np.linspace(0, len(n) - 1, min(len(n), 2400)).astype(int)
    q = np.quantile(r, [0.1, 0.5, 0.9]) / 1e3
    res = {"capture": head, "base": int(d[0, 1]), "a": float(a), "b": float(b), "frames": int(n[-1]),
           "stamps": int(len(n)), "ppm": float((b / (1e9 / RATE) - 1) * 1e6),
           "above_us": {"p10": float(q[0]), "p50": float(q[1]), "p90": float(q[2])},
           "sample": {"s": (t[pick] / 1e9).round(3).tolist(), "us": (r[pick] / 1e3).round(1).tolist()}}
    json.dump(res, open(path, "w"))
    return res


def T_of(tj):
    return lambda k: tj["base"] + tj["a"] + tj["b"] * k                     # noqa: E731


def frame_at(tj, ns):
    return (ns - tj["base"] - tj["a"]) / tj["b"]


def envelope(seg, ref):
    """The matched filter's output and its envelope (analytic signal) for seg against ref, len(seg) - len(ref) long."""
    m = len(seg) + len(ref)
    corr = np.fft.irfft(np.fft.rfft(seg, m) * np.conj(np.fft.rfft(ref, m)), m)
    h = np.zeros(m); h[0] = 1; h[1:(m + 1) // 2] = 2
    if m % 2 == 0: h[m // 2] = 1
    env = np.abs(np.fft.ifft(np.fft.fft(corr) * h))
    return corr[:len(seg) - len(ref)], env[:len(seg) - len(ref)]


def detect(env):
    """The direct sound is the first arrival, not the strongest: a reflection ~10 ms later correlated stronger in some
    chirps at 20 cm.  The first rise over half the strongest peak, then its own peak within 2 ms, to a fraction of a
    sample (a parabola).  Returns (index, its strongest peak's index), index None at the window's start."""
    top = int(np.argmax(env))
    rise = int(np.argmax(env >= 0.5 * env[top]))
    j = rise + int(np.argmax(env[rise:rise + RATE // 500]))
    if j == 0:
        return None, top
    y0, y1, y2 = env[j - 1], env[j], env[j + 1] if j + 1 < len(env) else env[j]
    frac = 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2) if (y0 - 2 * y1 + y2) else 0.0
    return j + frac, top


WIN_LO, WIN_HI = RATE // 5, RATE // 2                   # -200 ms .. +500 ms around the due frame (the Dot 5: ~40 early)


def analyse(out, ref, due, o: Opts):
    """Each chirp's arrival against its due time, flight and microphone taken off (ms, + late).  ref: as played."""
    ref = ref / np.abs(ref).max()
    tj = tie(out)
    T = T_of(tj)
    x = np.memmap(os.path.join(out, "audio.raw"), "<i4", mode="r")
    c = sound_speed(o.temp)
    flight = o.distance / c * 1e9
    tau = o.tau_frames / RATE * 1e9
    chirps, skipped = [], []
    for i, t0 in enumerate(due):
        k0 = frame_at(tj, t0)                           # the frame position due at T0
        lo, hi = int(k0) - WIN_LO, int(k0) + WIN_HI
        if lo < 0 or hi + len(ref) > len(x):
            skipped.append({"i": i, "why": "outside the recording"}); continue
        _, env = envelope(x[lo:hi + len(ref)].astype(float) / 2**31, ref)
        j, top = detect(env)
        if j is None:
            skipped.append({"i": i, "why": "at the search window's start"}); continue
        arr = lo + j                                    # frame index of the chirp's first frame, as heard
        heard = T(arr + 1)                              # frame k is in memory once the position is k + 1
        chirps.append({"i": i, "late_ms": (heard - t0 - flight - tau) / 1e6,
                       "peak_db": float(20 * np.log10(env[int(j)] / np.median(env))),
                       "stronger_after_ms": (top - j) / RATE * 1e3 if top - j > RATE // 1000 else None,
                       "due_s": (t0 - tj["base"]) / 1e9, "frame": float(arr)})
    L = np.array([ch["late_ms"] for ch in chirps])
    res = {"capture": tj["capture"], "clock_ppm": tj["ppm"], "sound_mps": float(c),
           "flight_us": flight / 1e3, "tau_us": tau / 1e3, "distance_m": o.distance, "temp_c": o.temp,
           "chirps": chirps, "skipped": skipped, "player": o.player}
    if len(L):
        q = np.quantile(L, [0.1, 0.5, 0.9])
        res.update(median_ms=float(q[1]), p10_ms=float(q[0]), p90_ms=float(q[2]), std_ms=float(L.std()),
                   min_ms=float(L.min()), max_ms=float(L.max()))
    return res


def chirp_view(out, i, res, level=-12.0, cols=900):
    """One chirp as the page draws it: the recording around it (min/max per column), the matched filter's envelope,
    a spectrogram (0-12 kHz, 60 dB, bytes), and the moments that matter, in ms from the moment it was due."""
    due = [int(v) for v in open(os.path.join(out, "due.txt")).read().split()]
    tj = tie(out)
    x = np.memmap(os.path.join(out, "audio.raw"), "<i4", mode="r")
    ref = chirp(level_db=level); ref = ref / np.abs(ref).max()
    k0 = frame_at(tj, due[i])
    lo, hi = int(k0) - WIN_LO, int(k0) + WIN_HI
    seg = x[max(0, lo):hi + len(ref)].astype(float) / 2**31
    _, env = envelope(seg, ref)
    j, top = detect(env)
    flight_ms = res["flight_us"] / 1e3 + res["tau_us"] / 1e3
    heard = None if j is None else (lo + j - k0) / RATE * 1e3 + 1000 / RATE      # ms after due (frame k + 1, as analyse)
    at_mic = flight_ms                                    # where it should have been heard: due + flight + τ
    # the view: from before the earlier of the two to the chirp's end after the later, 12 ms on each side
    first = min(0.0, heard if heard is not None else 0.0) - 12
    last = max(at_mic, heard if heard is not None else at_mic) + 50 + 22
    a0, a1 = int(k0 + first * RATE / 1000), int(k0 + last * RATE / 1000)
    w = x[a0:a1].astype(float) / 2**31
    w = w - w.mean()                                      # the microphone's DC offset out of the drawn wave too
    peak = float(np.abs(w).max()) or 1.0
    edges = np.linspace(0, len(w), cols + 1).astype(int)
    wmin = [float(w[edges[c]:edges[c + 1]].min() / peak) for c in range(cols)]
    wmax = [float(w[edges[c]:edges[c + 1]].max() / peak) for c in range(cols)]
    e = env[a0 - lo:a1 - lo] if a0 >= lo else env[:a1 - lo]
    emax = float(env.max()) or 1.0
    ecol = [float(e[edges[c]:edges[c + 1]].max() / emax) if edges[c + 1] <= len(e) and edges[c + 1] > edges[c] else 0.0
            for c in range(cols)]
    # spectrogram: 512-point frames (10.7 ms), 1 ms apart, Hann; 0-12 kHz in 128 rows
    nfft, hop = 512, RATE // 1000
    wd = w                                                # DC out (above): else a bright 0 Hz row and edges
    pad = np.concatenate([np.zeros(nfft // 2), wd, np.zeros(nfft // 2)])
    frames = [pad[s:s + nfft] * np.hanning(nfft) for s in range(0, len(w), hop)]
    S = np.abs(np.fft.rfft(np.array(frames), axis=1))[:, :int(12000 / (RATE / nfft))]
    db = 20 * np.log10(S + 1e-12)
    db = np.clip((db - (db.max() - 60)) / 60, 0, 1)
    rows = 128
    idx = np.linspace(0, db.shape[1] - 1, rows).astype(int)
    spec = (db[:, idx].T[::-1] * 255).astype(np.uint8)  # top row = 12 kHz
    import base64
    ch = next((c for c in res["chirps"] if c["i"] == i), None)
    others = []
    if j is not None:                                     # the later arrivals the window holds: reflections
        env_n = env / emax
        for k in range(1, len(env_n) - 1):
            if env_n[k] > 0.25 and env_n[k] >= env_n[k - 1] and env_n[k] > env_n[k + 1] and abs(k - j) > RATE // 1000:
                others.append(round((lo + k - k0) / RATE * 1e3 + 1000 / RATE, 2))
    return {"i": i, "from_ms": first, "to_ms": last, "cols": cols, "wmin": wmin, "wmax": wmax, "env": ecol,
            "peak_dbfs": float(20 * np.log10(peak)), "spec": {"rows": rows, "cols": int(spec.shape[1]), "hz": 12000,
            "data": base64.b64encode(spec.tobytes()).decode()},
            "due_ms": 0.0, "at_mic_ms": at_mic, "heard_ms": heard, "late_ms": ch["late_ms"] if ch else None,
            "peak_db": ch["peak_db"] if ch else None, "reflections_ms": others[:8], "sweep": {"f0": 500, "f1": 10000, "ms": 50},
            "flight_us": res["flight_us"], "tau_us": res["tau_us"]}


def run_overview(out, res, cols=1400):
    """The whole recording at a glance (dBFS of the loudest sample per column), where each chirp was due and heard, and
    the clock fit's stamps above its edge."""
    tj = tie(out)
    x = np.memmap(os.path.join(out, "audio.raw"), "<i4", mode="r")
    n = len(x)
    edges = np.linspace(0, n, cols + 1).astype(int)
    lvl = []
    for c in range(cols):
        blk = np.abs(x[edges[c]:edges[c + 1]]).max() if edges[c + 1] > edges[c] else 0
        lvl.append(round(float(20 * np.log10(blk / 2**31 + 1e-9)), 1))
    t_of_frame = lambda k: (tj["a"] + tj["b"] * k) / 1e9           # noqa: E731  s after the first stamp
    return {"seconds": t_of_frame(n), "level_dbfs": lvl,
            "chirps": [{"i": c["i"], "due_s": c["due_s"], "heard_s": t_of_frame(c["frame"] + 1), "late_ms": c["late_ms"]}
                       for c in res["chirps"] if "frame" in c],
            "tie": {k: tj[k] for k in ("ppm", "stamps", "frames", "above_us", "sample")}}


async def measure(o: Opts, out, say=lambda stage, **kw: None):
    """One run: capture, play, analyse; the run folder keeps the recording, the stamps, the due times, the result."""
    os.makedirs(out, exist_ok=True)
    ref = chirp(level_db=o.level)
    cap = await asyncio.create_subprocess_exec(os.path.join(HERE, "capstamp"), "-s", "3600", "-w",
                                               os.path.join(out, "audio.raw"), os.path.join(out, "stamps.txt"),
                                               stderr=asyncio.subprocess.DEVNULL)
    await asyncio.sleep(1.0)                            # the microphone settles before anything plays
    try:
        due = await play(o, ref, say)
        await asyncio.sleep(0.5)
    finally:
        if cap.returncode is None:
            cap.send_signal(signal.SIGTERM)
        await cap.wait()
    open(os.path.join(out, "due.txt"), "w").write("".join(f"{v}\n" for v in due))     # server ns, CLOCK_MONOTONIC_RAW
    say("analysing")
    res = await asyncio.to_thread(analyse, out, ref, due, o)
    json.dump(res, open(os.path.join(out, "result.json"), "w"), indent=1)
    return res


def report(res):
    print(f"\n{res['capture']}\nclock: {res['clock_ppm']:+.2f} ppm against nominal; sound {res['sound_mps']:.1f} m/s at "
          f"{res['temp_c']} °C, {res['distance_m'] * 100:.1f} cm = {res['flight_us']:.1f} µs; microphone delay "
          f"{res['tau_us']:.0f} µs")
    for s in res["skipped"]:
        print(f"chirp {s['i']}: {s['why']}, not taken")
    for ch in res["chirps"]:
        later = f", a stronger one {ch['stronger_after_ms']:.1f} ms after it" if ch["stronger_after_ms"] else ""
        print(f"chirp {ch['i']:3d}: late {ch['late_ms']:8.3f} ms  (peak {ch['peak_db']:5.1f} dB over the median{later})")
    if "median_ms" in res:
        print(f"\n{len(res['chirps'])} chirps: median {res['median_ms']:.3f} ms late, 10–90 % {res['p10_ms']:.3f}.."
              f"{res['p90_ms']:.3f} ms, spread {res['max_ms'] - res['min_ms']:.3f} ms, std {res['std_ms']:.3f} ms")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--player")
    p.add_argument("--token", help="a file with the player's pairing token (first run only)")
    p.add_argument("--state", default="~/station/state")
    p.add_argument("--port", type=int, default=8927)
    p.add_argument("--distance", type=float, required=True, help="speaker grille to the microphone's port, m")
    p.add_argument("--temp", type=float, required=True, help="air temperature, °C")
    p.add_argument("--tau-frames", type=float, default=TAU_INMP441,
                   help="the microphone's group delay, frames (INMP441: 17.2/fs, its datasheet rev 1.1, digital filter)")
    p.add_argument("--chirps", type=int, default=30)
    p.add_argument("--every", type=float, default=1.0, help="seconds between chirps")
    p.add_argument("--settle", type=float, default=10.0, help="seconds for the player's clock filter")
    p.add_argument("--level", type=float, default=-12.0, help="chirp level, dBFS")
    p.add_argument("--lead", type=float, default=2.0, help="seconds of the stream before the first chirp (a Dot with "
                   "board.music_latency_ms: 70, the mixer's count glided onto)")
    p.add_argument("--volume", type=int, default=None, help="the player's volume for the run (0-100), set back after")
    p.add_argument("--out", default=None)
    p.add_argument("--again", metavar="RUN", help="analyse a kept run again (its due.txt), nothing played")
    a = p.parse_args()
    o = Opts(player=a.player or "", distance=a.distance, temp=a.temp, chirps=a.chirps, every=a.every, settle=a.settle,
             lead=a.lead, level=a.level, volume=a.volume, tau_frames=a.tau_frames, state=a.state, port=a.port,
             token=open(a.token).read() if a.token else None)
    if a.again:
        due = [int(v) for v in open(os.path.join(a.again, "due.txt")).read().split()]
        report(analyse(a.again, chirp(level_db=o.level), due, o))
        return
    if not a.player:
        p.error("--player is needed for a run")
    out = a.out or os.path.join(HERE, "runs", time.strftime("%Y%m%d-%H%M%S"))
    res = asyncio.run(measure(o, out, lambda stage, **kw: print(stage, kw or "", flush=True)))
    report(res)
    print(f"\nrun kept in {out}")


if __name__ == "__main__":
    main()
