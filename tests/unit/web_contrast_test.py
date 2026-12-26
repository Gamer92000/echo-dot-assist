#!/usr/bin/env python3
"""The settings page's text colours (web/index.html) on the backgrounds they are used on: WCAG AA's 4.5:1 for small text,
light and dark.  And the two dark blocks, the system's choice and the page's own switch, are the same."""
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
css = open(os.path.join(ROOT, "web/index.html"), encoding="utf-8").read()
light, auto, dark = (dict(re.findall(r"--([\w-]+): (#[0-9a-f]{6});", b)) for b in re.findall(r":root[^{]*\{([^}]*--bg:[^}]*)\}", css))
bad = [] if auto == dark else ["the two dark blocks differ"]


def lum(c):
    v = [int(c[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    return sum(k * (x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4) for k, x in zip((0.2126, 0.7152, 0.0722), v))


PAIRS = [(t, b) for t in ("fg", "muted", "faint", "accent") for b in ("bg", "surface", "surface-2", "accent-soft")]
PAIRS += [(t, b) for t in ("ok", "warn", "bad") for b in ("surface", t + "-soft")] + [("accent-fg", "accent")]
for name, c in ("light", light), ("dark", dark):
    for t, b in PAIRS:
        hi, lo = sorted((lum(c[t]), lum(c[b])), reverse=True)
        r = (hi + 0.05) / (lo + 0.05)
        if r < 4.5:
            bad.append(f"{name}: --{t} on --{b} is {r:.2f}")
print("\n".join("FAIL " + x for x in bad) or f"web contrast: {2 * len(PAIRS)} pairs, all 4.5:1 or more")
sys.exit(bool(bad))
