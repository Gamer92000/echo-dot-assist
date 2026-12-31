#!/usr/bin/env python3
"""web/plugins.js's installed-plugin sidebar links: one link per installed plugin, in the Echo's order, with a
route target that opens Plugins and reveals the corresponding card. Browsed but uninstalled plugins are not inputs."""
import json, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
JS = """
const m = require(process.argv[1]).hmpluginnav;
const out = [
  m.entries(),
  m.entries([{ id: 'voice-one', name: 'Voice One' }, { id: 'model/with space', name: 'Model & Voice' }]),
];
console.log(JSON.stringify(out));
"""
r = subprocess.run(["node", "-e", JS, os.path.join(ROOT, "web/plugins.js")], capture_output=True, text=True)
if r.returncode:
    print(r.stderr)
    sys.exit(1)
o = json.loads(r.stdout)
expected = [
    {"id": "voice-one", "name": "Voice One", "target": "plugin-voice-one", "href": "#/plugins/plugin-voice-one"},
    {"id": "model/with space", "name": "Model & Voice", "target": "plugin-model/with space", "href": "#/plugins/plugin-model%2Fwith%20space"},
]
if o != [[], expected]:
    print(f"FAIL installed plugins become safe, ordered card links: {o}")
    sys.exit(1)
print("web plugin navigation: 2 checks passed")
