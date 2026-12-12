#!/usr/bin/env python3
"""The station's tie between samples and the server's clock (docs/sendspin-latency.md "The station").

Reads capstamp's "<frame> <ns>" lines and fits T(n) = a + b n to the early edge of the cloud: a timestamp is taken
when the kernel looks at the DMA position, never before the position got there, so the earliest points are the
truest.  Prints b against the nominal sample period (ppm), how the points lie above the edge, the step the position
moves in, and the slope of each half (a drift that changes over the run shows there).

    fit.py stamps.txt
"""
import sys

import numpy as np


def edge_fit(n, t, keep=0.2, rounds=6):
    """Least squares on the lowest `keep` of the residuals, again and again: the line under the cloud."""
    sel = np.ones(len(n), bool)
    for _ in range(rounds):
        b, a = np.polyfit(n[sel], t[sel], 1)
        r = t - (a + b * n)
        sel = r <= np.quantile(r, keep)
    return a, b, t - (a + b * n)


def main(path):
    head = open(path).readline()
    rate = int(head.split("rate")[1].split()[0])
    d = np.loadtxt(path, comments="#", dtype=np.int64)
    n = d[:, 0].astype(float)
    t = (d[:, 1] - d[0, 1]).astype(float)          # ns, from the first stamp
    nominal = 1e9 / rate
    a, b, r = edge_fit(n, t)
    r -= r.min()
    steps = np.diff(d[:, 0])
    vals, counts = np.unique(steps, return_counts=True)
    common = vals[np.argsort(counts)[::-1][:3]]
    print(f"{len(n)} stamps over {t[-1] / 1e9:.1f} s, {int(n[-1])} frames at {rate} Hz")
    print(f"position moves in steps of {', '.join(str(v) for v in common)} frames (most common first)")
    print(f"sample period {b:.4f} ns, nominal {nominal:.4f} ns: {(b / nominal - 1) * 1e6:+.2f} ppm")
    q = np.quantile(r, [0.01, 0.1, 0.5, 0.9, 0.99]) / 1e3
    print("above the edge (us): 1% {:.1f}  10% {:.1f}  50% {:.1f}  90% {:.1f}  99% {:.1f}  max {:.1f}".format(*q, r.max() / 1e3))
    h = len(n) // 2
    for name, s in (("first half", slice(0, h)), ("second half", slice(h, None))):
        _, bh, _ = edge_fit(n[s], t[s])
        print(f"{name}: {(bh / nominal - 1) * 1e6:+.2f} ppm")


if __name__ == "__main__":
    main(sys.argv[1])
