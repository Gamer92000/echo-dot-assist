#!/usr/bin/env python3
"""tools/esphome-version.py against a stand-in GitHub: the walk (same API and proto follows on, another API version or
a proto change stops it), when it asks for attention (ESPHOME_LOOKED), and what --write, --to, --looked write."""

import contextlib
import importlib.util
import io
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..', '..')
spec = importlib.util.spec_from_file_location('esphome_version', os.path.join(ROOT, 'tools', 'esphome-version.py'))
ev = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ev)

fails = 0


def check(what, got, want):
    global fails
    if got != want:
        fails += 1
        print(f'FAIL {what}: {got!r} != {want!r}')


class Fake:
    """releases: tag -> (minor, proto text)"""

    def __init__(self, releases):
        self.rel = releases

    def releases(self, since):
        return sorted((t for t in self.rel if ev.vkey(t) > ev.vkey(since)), key=ev.vkey)

    def file(self, tag, path):
        assert path == ev.PROTO, path
        return self.rel[tag][1]

    def api_version(self, tag):
        return 1, self.rel[tag][0]


def header(dirname, version, looked, minor=15):
    p = os.path.join(dirname, 'esphome_api.h')
    shutil.copy(os.path.join(ROOT, 'src', 'hassmic', 'esphome_api.h'), p)
    text = open(p).read()
    for name, val in (('ESPHOME_API_MINOR', str(minor)), ('ESPHOME_VERSION', f'"{version}"'),
                      ('ESPHOME_LOOKED', f'"{looked}"')):
        lines = [l if not l.startswith(f'#define {name} ') else f'#define {name} {val}' for l in text.split('\n')]
        text = '\n'.join(lines)
    open(p, 'w').write(text)
    return p


def run(argv, gh, p):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = ev.main(argv, gh=gh, header=p)
    return rc, out.getvalue()


A, B = 'message A {}\n', 'message A {}\nmessage B {}\n'
REL = {'2026.8.0': (15, A), '2026.8.1': (15, A), '2026.8.2': (15, A), '2026.9.0': (16, B), '2026.9.1': (16, B)}

with tempfile.TemporaryDirectory() as d:
    # the header in the tree reads: a minor no lower than the 1.15 DeviceCapabilitiesRequest came with, two releases
    h = ev.read_header(os.path.join(ROOT, 'src', 'hassmic', 'esphome_api.h'))
    check('tree header minor', h['minor'] >= 15, True)
    check('tree header releases', all(ev.TAG.match(h[k]) for k in ('version', 'looked')), True)

    # same API, same proto: the walk reaches the last 2026.8, stops at 2026.9.0
    p = header(d, '2026.8.0', '2026.8.0')
    w = ev.walk(Fake(REL), ev.read_header(p))
    check('reach', w['reach'], '2026.8.2')
    check('stop', w['stop'], '2026.9.0')
    check('attention', w['attention'], True)
    rc, out = run([], Fake(REL), p)
    check('rc with a bump', rc, ev.ATTENTION)
    check('words name the bump', '**2026.8.2**' in out, True)

    rc, out = run(['--write'], Fake(REL), p)
    check('--write', ev.read_header(p), {'minor': 15, 'version': '2026.8.2', 'looked': '2026.8.2'})

    # nothing to name, a stop not looked at: attention
    rc, out = run([], Fake(REL), p)
    check('rc with a stop', rc, ev.ATTENTION)
    check('words say why', 'speaks API 1.16, hassmic 1.15' in out, True)

    # --looked: quiet until a release after the newest now
    run(['--looked'], Fake(REL), p)
    check('--looked', ev.read_header(p)['looked'], '2026.9.1')
    rc, out = run([], Fake(REL), p)
    check('rc after --looked', rc, 0)
    rel2 = dict(REL, **{'2026.10.0': (16, B)})
    rc, out = run([], Fake(rel2), p)
    check('rc with a release after LOOKED', rc, ev.ATTENTION)

    # an api.proto change within our API stops the walk too
    rel3 = {'2026.8.2': (15, A), '2026.8.3': (15, A + '// x\n'), '2026.8.4': (15, A + '// x\n')}
    p = header(d, '2026.8.2', '2026.8.2')
    w = ev.walk(Fake(rel3), ev.read_header(p))
    check('proto stop', (w['reach'], w['stop']), (None, '2026.8.3'))
    check('proto why', 'changed api.proto' in w['why'], True)
    rc, out = run(['--diff'], Fake(rel3), p)
    check('--diff', '+// x' in out, True)

    # --to after reading the diff; refused for another API version or an older release
    run(['--to', '2026.8.4'], Fake(rel3), p)
    check('--to', ev.read_header(p)['version'], '2026.8.4')
    for bad in ('2026.8.3', '2026.9.0'):
        try:
            run(['--to', bad], Fake(dict(rel3, **{'2026.9.0': (16, B)})), p)
            check(f'--to {bad} refused', 'no', 'yes')
        except SystemExit:
            pass
    check('--to refused leaves it', ev.read_header(p)['version'], '2026.8.4')

    # nothing newer
    rc, out = run([], Fake({'2026.8.4': (15, A)}), p)
    check('rc up to date', rc, 0)

print('esphome_version: %s' % ('ok' if not fails else f'{fails} failed'))
sys.exit(1 if fails else 0)
