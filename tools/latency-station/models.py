#!/usr/bin/env python3
"""What each model's hassmic counts as Sendspin's output latency (board.h music_latency_ms; unset: 70), by the name it
announces (board.default_name), as JSON for the station's page: install.sh puts it beside webapp.py.

    models.py <devices folder> > models.json
"""
import json
import os
import re
import sys

out = {}
for code in sorted(os.listdir(sys.argv[1])):
    try:
        src = open(os.path.join(sys.argv[1], code, "board.c")).read()
    except OSError:
        continue
    name = re.search(r'\.default_name\s*=\s*"([^"]+)"', src)
    lat = re.search(r'\.music_latency_ms\s*=\s*(\d+)', src)
    if name:
        out[name.group(1)] = {"codename": code, "music_latency_ms": int(lat.group(1)) if lat else None}
json.dump({"default_ms": 70, "models": out}, sys.stdout, indent=1)
print()
