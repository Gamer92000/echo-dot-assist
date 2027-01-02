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
// Group only complete, declared controls. Values are plugin text, including the statistics line.
const group = require(process.argv[1]).plgGroups;
const name = { type: 'text', name: 'voice_2_name', value: '<b>Example</b>' };
const mode = { type: 'select', name: 'mode' }, model = { type: 'files', name: 'model' };
const enroll = { name: 'enroll_2', page: true }, forget = { name: 'forget_2', page: true };
const reset = { name: 'reset', page: true }, hidden = { name: 'other', page: false };
const light = { kind: 'binary_sensor', name: 'voice_2', value: 'off' };
const stats = { kind: 'text_sensor', name: 'statistics', value: 'Enrolling Voice 2: 1/3' };
const p = { settings: [mode, name, model], actions: [reset, forget, hidden, enroll], rows: [stats, light] };
assert.deepEqual(group(p), { voices: [{ setting: name, enroll, forget, light }],
                             actions: [reset], rows: [stats], settings: [mode], files: [model] });
assert.deepEqual(group({ settings: [] }), { voices: [], actions: [], rows: [], settings: [], files: [] });
assert.equal(group({ ...p, rows: [] }).voices[0].light, undefined);
const text = { ...light, kind: 'text_sensor' };
assert.deepEqual(group({ ...p, rows: [text] }).rows, [text]);
for (const actions of [[enroll], [enroll, { ...forget, page: false }], [enroll, { ...forget, name: 'forget_3' }]]) {
  const ordinary = group({ ...p, actions });
  assert.deepEqual(ordinary.voices, []);
  assert.deepEqual(ordinary.settings, [mode, name]);
  assert.deepEqual(ordinary.actions, actions.filter(a => a.page));
  assert.deepEqual(ordinary.rows, p.rows);
}
const secret = { name: name.name, type: 'secret', set: true };
assert.deepEqual(group({ ...p, settings: [secret] }).settings, [secret]);
const many = group({ ...p, settings: [name, { ...name, name: 'voice_1_name' }],
                     actions: [...p.actions, { ...enroll, name: 'enroll_1' }, { ...forget, name: 'forget_1' }] });
assert.deepEqual(many.voices.map(v => v.enroll.name), ['enroll_2', 'enroll_1']);
// A summary says why a plugin does not run, and nothing for one that runs or was switched off
const notice = require(process.argv[1]).plgNotice;
const on = { here: true, accepted: true, enabled: true, state: 'running', detail: '', withdrawn: '', anyway: false, newer: false };
for (const [change, want] of [
  [{}, ''], [{ detail: 'says more on its page' }, ''],
  [{ enabled: false, state: 'stopped', detail: 'stopped' }, ''], [{ enabled: false, state: 'stopping' }, ''],
  [{ state: 'waiting', detail: '128 MB are taken' }, 'Waits for a place: 128 MB are taken'],
  [{ state: 'restarting' }, 'Stopped: started again shortly'],
  [{ state: 'stopped', detail: 'community plugins are off' }, 'Not running: community plugins are off'],
  [{ state: 'stopped' }, 'Not running'],
  [{ enabled: false, state: 'crashed' }, 'Switched off after crashing five times'],
  [{ here: false, accepted: false, enabled: false, state: 'stopped', detail: 'manifest.json: no name' }, 'Not running: manifest.json: no name'],
  [{ accepted: false, state: 'stopped' }, 'Permissions not accepted'],
  [{ newer: true, here: false, state: 'stopped' }, 'Needs a newer hassmic'],
  [{ withdrawn: 'bad', state: 'stopped' }, 'Withdrawn by the plugin index'],
  [{ proposals: [{ setting: 'host', label: 'Server', value: '192.168.1.20' }] }, 'Found 192.168.1.20 for "Server". Open the plugin to use it.'],
  [{ proposals: [] }, ''],
  [{ withdrawn: 'bad', anyway: true }, 'Withdrawn by the plugin index, run anyway'],
  [{ withdrawn: 'bad', anyway: true, state: 'waiting', detail: 'x' }, 'Waits for a place: x'],
]) assert.equal(notice({ ...on, ...change }), want);
console.log('web plugin navigation and cards: passed');
""", str(root / "web/plugins.js")], check=True)
