#!/usr/bin/env python3
"""Installed plugin links and bookmarks, including names shared with other pages and malformed addresses."""
import pathlib
import subprocess

root = pathlib.Path(__file__).resolve().parents[2]
subprocess.run(["node", "-e", r"""
const assert = require('node:assert/strict');
const nav = require(process.argv[1]).hmpluginnav;
assert.deepEqual(nav.entries(), []);
const plugins = [{ id: 'browse', name: 'One' }, { id: 'voice-one', name: 'One' }];
const links = nav.entries(plugins);
assert.deepEqual(links, [{ name: 'One', href: '#/plugins/installed/browse' },
                         { name: 'One', href: '#/plugins/installed/voice-one' }]);
assert.deepEqual(links.map((l) => nav.selected(l.href)), ['browse', 'voice-one']);
assert.equal(nav.href('a/b c'), '#/plugins/installed/a%2Fb%20c');
assert.equal(nav.selected(nav.href('a/b c')), 'a/b c');
for (const hash of ['#/plugins', '#/plugins/browse', '#/plugins/plugins_community', '#/voice/mic_level',
                    '#/plugins/installed/', '#/plugins/installed/a/b', '#/plugins/installed/%zz'])
  assert.equal(nav.selected(hash), '');
console.log('web plugin navigation: passed');
""", str(root / "web/plugins.js")], check=True)
