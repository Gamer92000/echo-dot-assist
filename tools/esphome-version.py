#!/usr/bin/env python3
"""Which ESPHome release hassmic names: the newest one that speaks our API version with an api.proto we looked at.

hassmic speaks ESPHome's native API, reimplemented (src/hassmic/proto_esphome.c); it has no ESPHome code.  Home
Assistant shows DeviceInfoResponse's esphome_version on the device page ("<hassmic version> (ESPHome <it>)"), so that
number should say which ESPHome's protocol we match, and move with ESPHome's releases for as long as they speak what we
speak.  src/hassmic/esphome_api.h holds the three values; its comment says what each means.

Walk ESPHome's releases after ESPHOME_VERSION, oldest first.  A release follows on when HelloResponse's API version in
it is ours and its api.proto is byte for byte ESPHOME_VERSION's.  The walk stops at the first that is not: another API
version (what it brings is work, or a decision not to), or an api.proto change within ours (fields and messages are
added without a minor sometimes: read the diff, then --to it or --looked).

    tools/esphome-version.py            say what there is; exit 0 nothing to do, 3 something to do or look at
    tools/esphome-version.py --write    name the newest release the walk reached (no review needed: same API, same proto)
    tools/esphome-version.py --diff     api.proto from ESPHOME_VERSION to where the walk stopped (or --diff TAG)
    tools/esphome-version.py --to TAG   name TAG after reading its diff (its API version must be ours)
    tools/esphome-version.py --looked   leave it where it is: say nothing again until a release after the newest now
    --report FILE                       the same words as Markdown, for the monthly issue

The monthly workflow (.github/workflows/esphome-version.yml) runs it with --report and keeps one issue labelled
`tracking` open while it exits 3.  Raising ESPHOME_API_MINOR is code first (what that version changes), then --to.

GitHub: the releases API (GH_TOKEN or GITHUB_TOKEN if set: 60 requests an hour without) and raw files.  Stdlib only.
"""

import argparse
import difflib
import json
import os
import re
import sys
import urllib.request

REPO = 'esphome/esphome'
HEADER = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'hassmic', 'esphome_api.h')
PROTO = 'esphome/components/api/api.proto'
# where the HelloResponse's version is set: `resp.api_version_minor = 15;` from 2025.5 (at least) to 2026.11
HELLO = 'esphome/components/api/api_connection.cpp'
LINE = re.compile(r'^#define (ESPHOME_API_MINOR|ESPHOME_VERSION|ESPHOME_LOOKED) (.*)$', re.M)
TAG = re.compile(r'^(\d+)\.(\d+)\.(\d+)$')
ATTENTION = 3


def vkey(tag):
    m = TAG.match(tag)
    if not m:
        raise ValueError(f'not a release number: {tag!r}')
    return tuple(int(x) for x in m.groups())


class GitHub:
    """What the walk reads, one place so the test can stand in for it."""

    def __init__(self):
        self.token = os.environ.get('GH_TOKEN') or os.environ.get('GITHUB_TOKEN')
        self.cache = {}

    def _get(self, url, api):
        req = urllib.request.Request(url, headers={'User-Agent': 'hassmic-tools'})
        if api:
            req.add_header('Accept', 'application/vnd.github+json')
            if self.token:
                req.add_header('Authorization', f'Bearer {self.token}')
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.read()

    def releases(self, since):
        """Release numbers (no betas, no drafts) newer than `since`, oldest first."""
        out = []
        for page in range(1, 11):
            got = json.loads(self._get(f'https://api.github.com/repos/{REPO}/releases?per_page=100&page={page}', True))
            for r in got:
                if not r.get('draft') and not r.get('prerelease') and TAG.match(r.get('tag_name', '')):
                    out.append(r['tag_name'])
            # newest first: once a page reaches back to `since` everything after it is older
            if not got or any(TAG.match(r.get('tag_name', '')) and vkey(r['tag_name']) <= vkey(since) for r in got):
                break
        return sorted({t for t in out if vkey(t) > vkey(since)}, key=vkey)

    def file(self, tag, path):
        k = (tag, path)
        if k not in self.cache:
            self.cache[k] = self._get(f'https://raw.githubusercontent.com/{REPO}/{tag}/{path}', False).decode()
        return self.cache[k]

    def api_version(self, tag):
        src = self.file(tag, HELLO)
        major = re.search(r'\bapi_version_major\s*=\s*(\d+)\s*;', src)
        minor = re.search(r'\bapi_version_minor\s*=\s*(\d+)\s*;', src)
        if not major or not minor:
            raise SystemExit(f'{tag}: no "api_version_minor = N;" in {HELLO}: ESPHome moved the HelloResponse, '
                             'teach HELLO where it is now')
        return int(major.group(1)), int(minor.group(1))


def read_header(path):
    vals = dict(LINE.findall(open(path).read()))
    if set(vals) != {'ESPHOME_API_MINOR', 'ESPHOME_VERSION', 'ESPHOME_LOOKED'}:
        raise SystemExit(f'{path}: the three #define lines are not as this tool writes them')
    h = {'minor': int(vals['ESPHOME_API_MINOR']),
         'version': json.loads(vals['ESPHOME_VERSION']), 'looked': json.loads(vals['ESPHOME_LOOKED'])}
    vkey(h['version']), vkey(h['looked'])
    return h


def write_header(path, version=None, looked=None):
    text = open(path).read()
    for name, val in (('ESPHOME_VERSION', version), ('ESPHOME_LOOKED', looked)):
        if val is not None:
            vkey(val)
            text = re.sub(rf'^#define {name} .*$', f'#define {name} "{val}"', text, count=1, flags=re.M)
    open(path, 'w').write(text)


def walk(gh, h):
    """-> dict: newer (all releases after ours), reach (the newest the walk got to, or None), stop (the release it
    stopped at, or None), why (words), attention (something to do or look at)."""
    newer = gh.releases(h['version'])
    base = gh.file(h['version'], PROTO)
    reach = stop = None
    why = ''
    for tag in newer:
        major, minor = gh.api_version(tag)
        if (major, minor) != (1, h['minor']):
            stop, why = tag, f'ESPHome {tag} speaks API {major}.{minor}, hassmic 1.{h["minor"]}'
            break
        if gh.file(tag, PROTO) != base:
            stop, why = tag, f'ESPHome {tag} changed api.proto within API 1.{h["minor"]}'
            break
        reach = tag
    newest = newer[-1] if newer else h['version']
    attention = reach is not None or (stop is not None and vkey(newest) > vkey(h['looked']))
    return {'newer': newer, 'reach': reach, 'stop': stop, 'why': why, 'newest': newest, 'attention': attention}


def proto_diff(gh, a, b):
    return ''.join(difflib.unified_diff(gh.file(a, PROTO).splitlines(True), gh.file(b, PROTO).splitlines(True),
                                        f'api.proto@{a}', f'api.proto@{b}'))


def words(gh, h, w):
    """Plain text, Markdown enough for the issue."""
    out = [f'hassmic speaks ESPHome API 1.{h["minor"]} and names ESPHome {h["version"]} '
           f'(`src/hassmic/esphome_api.h`).  Newest ESPHome release: {w["newest"]}.', '']
    if not w['newer']:
        out.append('Nothing newer.')
        return '\n'.join(out) + '\n'
    if w['reach']:
        out += [f'- **{w["reach"]}** speaks the same API with the same api.proto: '
                '`tools/esphome-version.py --write` names it, no review needed.', '']
    if w['stop']:
        diff = proto_diff(gh, h['version'], w['stop'])
        n = sum(1 for l in diff.splitlines() if l[:1] in '+-' and l[:3] not in ('+++', '---'))
        out += [f'- Stopped: {w["why"]}.  api.proto from {h["version"]} to {w["stop"]}: {n} lines changed '
                f'(`tools/esphome-version.py --diff`; '
                f'https://github.com/{REPO}/compare/{h["version"]}...{w["stop"]}).']
        if vkey(w['newest']) <= vkey(h['looked']):
            out.append(f'  Looked at up to {h["looked"]} already (`ESPHOME_LOOKED`).')
        else:
            out += ['', 'Either:',
                    f'- the change is work: implement it, raise `ESPHOME_API_MINOR` where that is the step, then '
                    f'`tools/esphome-version.py --to <release>`;',
                    '- or it touches nothing hassmic offers or claims: `--to <release>` (same API version) or '
                    f'`--looked` (stay at {w["reach"] or h["version"]}, say nothing until a release after '
                    f'{w["newest"]}).']
    return '\n'.join(out) + '\n'


def main(argv=None, gh=None, header=HEADER):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--write', action='store_true')
    ap.add_argument('--diff', nargs='?', const='', metavar='TAG')
    ap.add_argument('--to', metavar='TAG')
    ap.add_argument('--looked', action='store_true')
    ap.add_argument('--report', metavar='FILE')
    a = ap.parse_args(argv)
    gh = gh or GitHub()
    h = read_header(header)

    if a.to:
        if vkey(a.to) <= vkey(h['version']):
            raise SystemExit(f'{a.to} is not after {h["version"]}')
        major, minor = gh.api_version(a.to)
        if (major, minor) != (1, h['minor']):
            raise SystemExit(f'{a.to} speaks API {major}.{minor}, hassmic 1.{h["minor"]}: '
                             'the code and ESPHOME_API_MINOR first')
        write_header(header, version=a.to, looked=max(a.to, h['looked'], key=vkey))
        print(f'ESPHOME_VERSION {a.to}')
        return 0

    w = walk(gh, h)
    if a.diff is not None:
        to = a.diff or w['stop'] or w['newest']
        sys.stdout.write(proto_diff(gh, h['version'], to) or f'api.proto: {h["version"]} and {to} are the same\n')
        return 0
    if a.write:
        if not w['reach']:
            print(f'nothing to name: {w["why"] or "no newer release"}')
            return 0
        write_header(header, version=w['reach'], looked=max(w['reach'], h['looked'], key=vkey))
        print(f'ESPHOME_VERSION {w["reach"]}')
        return 0
    if a.looked:
        write_header(header, looked=max(w['newest'], h['looked'], key=vkey))
        print(f'ESPHOME_LOOKED {max(w["newest"], h["looked"], key=vkey)}')
        return 0

    text = words(gh, h, w)
    sys.stdout.write(text)
    if a.report:
        open(a.report, 'w').write(text)
    return ATTENTION if w['attention'] else 0


if __name__ == '__main__':
    sys.exit(main())
