#!/usr/bin/env python3
"""Issue and pull request triage: whose turn it is, and the basics every bug report carries.

Run by .github/workflows/triage.yml (events and a sweep every three hours) and by build.yml after a beta is published.
DEVELOPMENT.md "Issues and pull requests" says what each label means and what the maintainer's commands do.

  triage.py event                    the event in $GITHUB_EVENT_NAME / $GITHUB_EVENT_PATH
  triage.py sweep                    reminders, closing what waited too long, reviews on pull requests from forks
  triage.py beta <tag>               tell the issues a beta's commits name that it is out
  triage.py labels                   create or update the labels below (by hand: GH_TOKEN=$(gh auth token))
  triage.py migrate [--apply]        whose turn it is on every open item without a status, from who spoke last

Only the standard library: no install step in the workflow, and the event's texts (issue bodies, comments: anyone's)
are only ever read as data here, never put into a shell command.
"""
import calendar
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

# ---- labels --------------------------------------------------------------------------------------------------------

ME_ISSUE, THEM_ISSUE = 'waiting: maintainer', 'waiting: reporter'
ME_PR, THEM_PR = 'waiting: review', 'waiting: author'
STATUS = (ME_ISSUE, THEM_ISSUE, ME_PR, THEM_PR)
TRACKING = 'tracking'          # long threads (a port's research, many people): no automation at all
NEEDS_VERSION = 'needs: version'
IN_BETA = 'in beta'
STALE = 'stale'

MODELS = {                     # codename: name, as devices/<codename>/board.c default_name; the forms' dropdowns
    'biscuit': 'Echo Dot 2', 'radar': 'Echo 2', 'donut': 'Echo Dot 3', 'cupcake': 'Echo Input',
    'checkers': 'Echo Show 5', 'crown': 'Echo Show 8', 'cronos': 'Echo Show 5 2nd gen',
    'athena': 'Echo Show 8 2nd gen', 'cypress': 'Echo Show 15 2nd gen', 'laser': 'Echo 4', 'cannoli': 'Echo Dot 5',
    'cheesecake': 'Echo Dot 5 with clock', 'brownie': 'Echo Dot 4',
}
AREAS = {
    'voice': 'The voice pipeline: requests, their end, replies, noise reduction',
    'wake word': "Amazon's engine, microWakeWord, the wake word's end",
    'arbitration': 'Several Echos hearing one wake word',
    'calls': 'Drop In and phone calls over Bluetooth',
    'bluetooth': 'Bluetooth proxy, audio from a phone, speakers',
    'music': 'Sendspin, Music Assistant, playback',
    'screen': "The Echo Show's screen and light band",
    'ring': 'The light ring: patterns, designs, live',
    'plugins': 'Plugins, the plugin index, the SDK',
    'radio': 'Thread and Zigbee (Echo 4)',
    'network': 'Wi-Fi, addresses, roaming, setup from a phone',
    'settings page': "The Echo's own settings page",
    'updates': 'Online and push updates, falling back',
}
LABELS = [                     # name, colour, description
    ('bug', 'd73a4a', "Something isn't working"),
    ('enhancement', 'a2eeef', 'New feature or request'),
    ('install', 'c5def5', 'Unlocking, rooting, installing or setting up'),
    ('model support', '5319e7', 'An Echo not supported yet, or a port under way'),
    ('question', 'd876e3', 'Further information is requested'),
    (ME_ISSUE, 'fbca04', "The maintainer's turn"),
    (THEM_ISSUE, 'c2e0c6', "The reporter's turn: a question, a log, a test"),
    (ME_PR, 'fbca04', "The maintainer's turn: review"),
    (THEM_PR, 'c2e0c6', "The author's turn: changes asked for"),
    (NEEDS_VERSION, 'f9d0c4', 'The hassmic version is missing from the report'),
    (IN_BETA, '0e8a16', 'A beta has changes for this: please test'),
    (STALE, 'cfd3d7', 'Closed after waiting for the reporter; a reply opens it again'),
    (TRACKING, '1d76db', 'A long thread: no status, reminders or closing'),
] + [('model: ' + c, 'd4c5f9', n) for c, n in MODELS.items()] + [('area: ' + a, 'bfdadc', d) for a, d in AREAS.items()]

MAINTAINERS = ('OWNER', 'MEMBER', 'COLLABORATOR')     # author_association of whoever may triage
DAY = 86400
REMIND_S, CLOSE_S = 14 * DAY, 30 * DAY
BETA_MAX = 40                  # issues one beta comments on at most (a long range is a mistake, not a beta)

VERSION_RE = re.compile(r'(?<![\d.])v?(20\d\d\.\d\d\.\d\d\.\d{6})(?![\d])')
MARK = '<!-- triage:%s -->'

# One required field of each form (.github/ISSUE_TEMPLATE/*.yml) by its label; make unit-triage holds them to the
# forms.  A body with none of them answered came by the API or `gh issue create`, which no repository setting holds to
# the forms (blank_issues_enabled: false only hides the blank issue in the web's chooser): closed, pointed at them.
FORM_KEYS = ('What you expected', 'What you want to do', 'Where it stops', 'What you found or tried')

# ---- GitHub --------------------------------------------------------------------------------------------------------


class GitHub:
    def __init__(self, repo, token):
        self.repo, self.token = repo, token

    def call(self, method, path, body=None, ok404=False):
        url = path if path.startswith('https://') else 'https://api.github.com' + path.replace('{repo}', self.repo)
        req = urllib.request.Request(url, method=method, data=None if body is None else json.dumps(body).encode())
        req.add_header('Authorization', 'Bearer ' + self.token)
        req.add_header('Accept', 'application/vnd.github+json')
        req.add_header('X-GitHub-Api-Version', '2022-11-28')
        req.add_header('User-Agent', 'hassmic-triage')
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                data = r.read()
                link = r.headers.get('Link', '')
        except urllib.error.HTTPError as e:
            if ok404 and e.code in (404, 410):
                return None, ''
            raise SystemExit('%s %s: HTTP %d %s' % (method, url, e.code, e.read()[:300].decode(errors='replace')))
        return (json.loads(data) if data else None), link

    def get(self, path, ok404=False):
        return self.call('GET', path, ok404=ok404)[0]

    def pages(self, path):
        sep = '&' if '?' in path else '?'
        url, out = path + sep + 'per_page=100', []
        while url:
            data, link = self.call('GET', url)
            out += data
            m = re.search(r'<([^>]+)>;\s*rel="next"', link)
            url = m.group(1) if m else None
        return out

    def post(self, path, body):
        return self.call('POST', path, body)[0]

    def patch(self, path, body):
        return self.call('PATCH', path, body)[0]

    def delete(self, path):
        return self.call('DELETE', path, ok404=True)[0]

    def graphql(self, query, **vars):
        return self.call('POST', '/graphql', {'query': query, 'variables': vars})[0]


class Item:
    """An issue or a pull request, its labels kept here as they are changed."""

    def __init__(self, gh, data):
        self.gh, self.d = gh, data
        self.n = data['number']
        self.pr = 'pull_request' in data or data.get('_pr', False)
        self.labels = {l['name'] for l in data.get('labels', [])}
        self.author = data['user']['login']
        self.own = data.get('author_association') in MAINTAINERS
        self.open = data.get('state') == 'open'
        self.draft = bool(data.get('draft'))

    me = property(lambda s: ME_PR if s.pr else ME_ISSUE)
    them = property(lambda s: THEM_PR if s.pr else THEM_ISSUE)

    def add(self, *names):
        new = [x for x in names if x not in self.labels]
        if new:
            self.gh.post('/repos/{repo}/issues/%d/labels' % self.n, {'labels': new})
            self.labels |= set(new)

    def remove(self, *names):
        for x in names:
            if x in self.labels:
                self.gh.delete('/repos/{repo}/issues/%d/labels/%s' % (self.n, urllib.parse.quote(x, safe='')))
                self.labels.discard(x)

    def status(self, which):
        """which: 'me', 'them' or None (no status)."""
        want = {'me': self.me, 'them': self.them}.get(which)
        self.remove(*[x for x in STATUS if x != want])
        if want:
            self.add(want)

    def comment(self, text):
        self.gh.post('/repos/{repo}/issues/%d/comments' % self.n, {'body': text})

    def comments(self):
        return self.gh.pages('/repos/{repo}/issues/%d/comments' % self.n)

    def timeline(self):
        return self.gh.pages('/repos/{repo}/issues/%d/timeline' % self.n)

    def state(self, state, reason=None):
        body = {'state': state}
        if reason:
            body['state_reason'] = reason
        self.gh.patch('/repos/{repo}/issues/%d' % self.n, body)
        self.open = state == 'open'


# ---- the forms -----------------------------------------------------------------------------------------------------


def form_field(body, heading):
    """An answer of an issue form: the text under '### <heading>' up to the next heading; None if empty."""
    m = re.search(r'^###\s+' + re.escape(heading) + r'\s*$(.*?)(?=^###\s|\Z)', body or '', re.M | re.S)
    if not m:
        return None
    v = m.group(1).strip()
    return None if v in ('', '_No response_', 'None') else v


def version_of(text):
    m = VERSION_RE.search(text or '')
    return m.group(1) if m else None


def newest(gh):
    """The newest release and the newest beta, as versions."""
    rel = beta = None
    for r in gh.get('/repos/{repo}/releases?per_page=30') or []:
        if r.get('draft'):
            continue
        v = version_of(r['tag_name'])
        if not v:
            continue
        if r.get('prerelease'):
            beta = beta or v
        else:
            rel = rel or v
    return rel, beta


VERSION_ASK = MARK % 'version' + """
Thanks for the report. It does not say which hassmic version runs on the Echo, and most problems depend on it. You find it on the Echo's settings page (the "Firmware" tile on the first page), or in Home Assistant under Settings › Devices & services › the Echo's device › "Firmware". It looks like `2026.11.25.231912`.

Please edit the report's **hassmic version** field, or reply with it here."""

VERSION_OLD = MARK % 'old' + """
This was reported on hassmic %s; the newest release is %s%s. If you can, please try that one (the "Online updates" setting, then the Echo's "Firmware" entity in Home Assistant) and say whether it still happens."""


NO_FORM = MARK % 'noform' + """
This issue did not come through one of the forms, so it is missing what every report needs (version, model, what happened, the log). It is closed; please open it again through %s and pick the form that fits. Questions go to the discussions."""


def from_form(body):
    """Whether the body is an issue form's: one of FORM_KEYS answered.  Not form_field's reading: that takes "None" for
    no answer (right for the optional version field), and ends an answer at any '### ' line, where a person's own
    heading can open one (notes, a log).  Here the heading is there and the first line after it is not GitHub's
    `_No response_`, which is how a form writes a field left empty."""
    for h in FORM_KEYS:
        m = re.search(r'^###\s+' + re.escape(h) + r'\s*\n\s*(\S[^\n]*)', body or '', re.M)
        if m and m.group(1).strip() != '_No response_':
            return True
    return False


def check_version(item, body, comment=True):
    """Bug form: the version present (else asked for: the reporter's turn) and not behind the newest release."""
    if 'bug' not in item.labels or not re.search(r'^###\s+hassmic version\s*$', body or '', re.M):
        return True                                    # not the bug form (the install form's is optional)
    v = version_of(form_field(body, 'hassmic version'))
    if not v:
        item.add(NEEDS_VERSION)
        item.status('them')
        if comment:
            item.comment(VERSION_ASK)
        return False
    item.remove(NEEDS_VERSION)
    rel, beta = newest(item.gh)
    if comment and rel and v < rel and not any(MARK % 'old' in c['body'] for c in item.comments()):
        item.comment(VERSION_OLD % (v, rel, ' and the newest beta %s' % beta if beta and beta > rel else ''))
    return True


def apply_form_labels(item, body):
    """The model and area dropdowns as labels: 'Echo Dot 3 (donut)' -> 'model: donut'."""
    want = []
    for heading in ('Model', 'Models'):
        for c in re.findall(r'\(([a-z]+)\)', form_field(body, heading) or ''):
            if c in MODELS:
                want.append('model: ' + c)
    for a in re.split(r',\s*', form_field(body, 'Area') or ''):
        if a.strip().lower() in AREAS:
            want.append('area: ' + a.strip().lower())
    if want:
        item.add(*want)


# ---- the maintainer's commands -------------------------------------------------------------------------------------


def commands(body):
    """Lines '/word [args]' outside code blocks and quotes."""
    out, fenced = [], False
    for line in (body or '').splitlines():
        s = line.strip()
        if s.startswith('```') or s.startswith('~~~'):
            fenced = not fenced
            continue
        if fenced or s.startswith('>'):
            continue
        m = re.match(r'^/([a-z]+)\b\s*(.*)$', s)
        if m:
            out.append((m.group(1), m.group(2).strip()))
    return out


def run_commands(item, cmds):
    """Returns whether a command decided the status (then no automatic turn)."""
    decided = False
    for word, arg in cmds:
        if word == 'mine':
            item.status('me'); decided = True
        elif word in ('reporter', 'author'):
            item.status('them'); decided = True
        elif word == 'tracking':
            item.status(None); item.add(TRACKING); decided = True
        elif word == 'untracking':
            item.remove(TRACKING); item.status('me' if item.open else None); decided = True
        elif word == 'model':
            item.add(*['model: ' + c for c in re.split(r'[,\s]+', arg.lower()) if c in MODELS])
        elif word == 'area':
            item.add(*['area: ' + a.strip() for a in arg.lower().split(',') if a.strip() in AREAS])
    return decided


# ---- events --------------------------------------------------------------------------------------------------------


def on_issue_opened(item, body, by_author=True):
    """by_author: the reporter opened it.  An issue a maintainer brought in (transferred from another repository,
    made from a discussion, opened for someone) keeps its author and has no form: never closed for that."""
    if TRACKING in item.labels:
        return
    if not item.own and by_author and not from_form(body):
        item.comment(NO_FORM % ('https://github.com/%s/issues/new/choose' % item.gh.repo))
        item.state('closed', 'not_planned')
        item.status(None)
        return
    apply_form_labels(item, body)
    if item.own:
        item.status('me')
        return
    if check_version(item, body):
        item.status('me')


def on_issue_edited(item, body, sender):
    if TRACKING in item.labels or sender != item.author or NEEDS_VERSION not in item.labels or not item.open:
        return
    if version_of(form_field(body, 'hassmic version')):
        check_version(item, body)
        item.status('me')


def on_closed(item):
    item.status(None)


def on_reopened(item):
    if TRACKING not in item.labels and not (item.pr and item.draft):
        item.status('me')


def on_comment(item, comment):
    user, assoc, body = comment['user'], comment.get('author_association'), comment.get('body') or ''
    if user.get('type') == 'Bot':
        return
    login = user['login']
    maintainer = assoc in MAINTAINERS
    if maintainer:
        cmds = commands(body)
        decided = run_commands(item, cmds)
        only = cmds and all(re.match(r'^\s*(/[a-z]+\b.*)?$', l) for l in body.splitlines())
        if decided or only or TRACKING in item.labels or login == item.author:
            return
        if not item.open:
            item.status(None)                          # a closed item answered: nobody's turn
        elif not (item.pr and item.draft):
            item.status('them')
        return
    if login != item.author or TRACKING in item.labels:
        return                                         # anyone else's comment moves nothing (a "+1", a guess)
    if NEEDS_VERSION in item.labels and version_of(body):
        item.remove(NEEDS_VERSION)
    if not item.open and STALE in item.labels:
        item.state('open')
        item.remove(STALE)
    if item.pr and item.draft:
        return
    item.status('me')                                  # also on a closed one: the queue shows replies there too


def on_pr(item, action, sender_assoc):
    if TRACKING in item.labels:
        return
    if action == 'closed' or action == 'converted_to_draft' or item.draft:
        item.status(None)
    elif action in ('opened', 'reopened', 'ready_for_review'):
        item.status(None if item.own else 'me')
    elif action == 'synchronize' and THEM_PR in item.labels:
        item.status('me')


def event(gh, name, ev):
    if name == 'issues':
        item = Item(gh, ev['issue'])
        a = ev['action']
        if a == 'opened':
            moved = (ev.get('changes') or {}).get('old_issue')         # a transfer: the sender is who moved it
            on_issue_opened(item, ev['issue'].get('body'),
                            not moved and ev['sender']['login'] == ev['issue']['user']['login'])
        elif a == 'edited':
            on_issue_edited(item, ev['issue'].get('body'), ev['sender']['login'])
        elif a == 'closed':
            on_closed(item)
        elif a == 'reopened':
            on_reopened(item)
    elif name == 'issue_comment' and ev['action'] == 'created':
        data = ev['issue']
        if 'pull_request' in data:                      # the comment's payload has no draft flag
            pr = gh.get('/repos/{repo}/pulls/%d' % data['number'])
            data = dict(data, draft=pr.get('draft'))
        on_comment(Item(gh, data), ev['comment'])
    elif name in ('pull_request_target', 'pull_request'):
        data = dict(ev['pull_request'], _pr=True)
        on_pr(Item(gh, data), ev['action'], ev['sender'].get('author_association'))


# ---- the sweep -----------------------------------------------------------------------------------------------------


def ts(s):
    return calendar.timegm(time.strptime(s, '%Y-%m-%dT%H:%M:%SZ')) if s else 0


def labelled_at(events, name):
    """When the label was last added (0: never seen)."""
    t = 0
    for e in events:
        if e.get('event') == 'labeled' and e.get('label', {}).get('name') == name:
            t = max(t, ts(e.get('created_at')))
    return t


REMIND = MARK % 'reminder' + """
@%s, this has been waiting for you for two weeks: %s If nothing comes, it closes in another two weeks; a reply opens it again."""
REMIND_PR = MARK % 'reminder' + """
@%s, this has been waiting for your changes for two weeks. Still on it? Say so, or push, and it goes back into review."""
CLOSED = MARK % 'stale' + """
Closed: no answer for a month, so there is nothing to go on. Reply here with what was asked above and it opens again."""


def sweep_item(gh, item, now):
    if TRACKING in item.labels or not item.open:
        return
    if item.pr and ME_PR in item.labels and not item.draft:
        # A review of a pull request from a fork runs its workflow with a read-only token, so the review itself
        # cannot move the label: here, a maintainer's review newer than the label is the author's turn.
        since = labelled_at(item.timeline(), ME_PR)
        for r in gh.pages('/repos/{repo}/pulls/%d/reviews' % item.n):
            if (r.get('author_association') in MAINTAINERS and r['user']['login'] != item.author
                    and r['state'] in ('CHANGES_REQUESTED', 'COMMENTED') and ts(r.get('submitted_at')) > since):
                item.status('them')
                break
        return
    if item.them not in item.labels:
        return
    since = labelled_at(item.timeline(), item.them)
    if not since:
        return
    age = now - since
    reminded = any(MARK % 'reminder' in c['body'] and ts(c['created_at']) >= since for c in item.comments())
    if not item.pr and age >= CLOSE_S and reminded:
        item.comment(CLOSED)
        item.add(STALE)
        item.state('closed', 'not_planned')
        item.status(None)
    elif age >= REMIND_S and not reminded:
        what = ('the report still needs the hassmic version.' if NEEDS_VERSION in item.labels
                else 'see the question above.')
        item.comment(REMIND_PR % item.author if item.pr else REMIND % (item.author, what))


def sweep(gh):
    now = time.time()
    seen = set()
    for label in (THEM_ISSUE, THEM_PR, ME_PR):
        for d in gh.pages('/repos/{repo}/issues?state=open&labels=%s' % urllib.parse.quote(label)):
            if d['number'] in seen:
                continue
            seen.add(d['number'])
            if 'pull_request' in d:
                d = dict(gh.get('/repos/{repo}/pulls/%d' % d['number']), _pr=True)
            sweep_item(gh, Item(gh, d), now)


# ---- a beta is out -------------------------------------------------------------------------------------------------


def git(*args):
    return subprocess.run(['git'] + list(args), check=True, capture_output=True, text=True).stdout


BETA_NOTE = MARK % 'beta %s' + """
**%s** (beta) is out with changes for this:

%s

An Echo on the Beta channel of "Online updates" gets it from Home Assistant's "Firmware" entity. Does it work for you now?"""

CLOSING = """query($owner:String!,$name:String!,$n:Int!){repository(owner:$owner,name:$name){pullRequest(number:$n){
closingIssuesReferences(first:10){nodes{number}}}}}"""


def beta(gh, tag):
    tags = [t for t in git('tag', '-l', 'v*', '--sort=-creatordate').split() if t != tag]
    prev = tags[0] if tags else None
    log = git('log', '--no-merges', '--format=%h%x00%s%x00%b%x1e', '%s..%s' % (prev, tag) if prev else tag)
    refs = {}                                          # issue number: [commit lines]
    for entry in log.split('\x1e'):
        if not entry.strip():
            continue
        sha, subject, body = (entry.strip('\n').split('\x00') + ['', ''])[:3]
        text = subject + '\n' + '\n'.join(l for l in body.splitlines() if not l.lower().startswith('co-authored-by'))
        for n in sorted({int(x) for x in re.findall(r'(?<![\w/])#(\d+)\b', text)}):
            refs.setdefault(n, []).append('- %s (%s)' % (subject, sha))
    owner, name = gh.repo.split('/')
    issues = {}
    for n, lines in refs.items():
        d = gh.get('/repos/{repo}/issues/%d' % n, ok404=True)
        if not d:
            continue
        if 'pull_request' in d:                         # a pull request: the issues it closes
            r = gh.graphql(CLOSING, owner=owner, name=name, n=n)
            pr = ((r or {}).get('data') or {}).get('repository', {}).get('pullRequest') or {}
            for node in (pr.get('closingIssuesReferences') or {}).get('nodes', []):
                issues.setdefault(node['number'], []).extend(lines)
        else:
            issues.setdefault(n, []).extend(lines)
    if len(issues) > BETA_MAX:
        print('::warning::%d issues named since %s: only the first %d told' % (len(issues), prev, BETA_MAX))
    version = version_of(tag) or tag
    for n in sorted(issues)[:BETA_MAX]:
        item = Item(gh, gh.get('/repos/{repo}/issues/%d' % n))
        if TRACKING in item.labels or item.own:
            continue
        mark = MARK % ('beta ' + tag)
        if any(mark in c['body'] for c in item.comments()):
            continue
        lines = list(dict.fromkeys(issues[n]))
        item.comment(BETA_NOTE % (tag, version, '\n'.join(lines)))
        item.add(IN_BETA)
        if item.open:
            item.status('them')
        print('#%d told' % n)


# ---- set-up and migration ------------------------------------------------------------------------------------------


def labels(gh):
    have = {l['name'].lower(): l for l in gh.pages('/repos/{repo}/labels')}
    for name, colour, desc in LABELS:
        old = have.get(name.lower())
        if not old:
            gh.post('/repos/{repo}/labels', {'name': name, 'color': colour, 'description': desc})
            print('created', name)
        elif old['color'] != colour or (old.get('description') or '') != desc or old['name'] != name:
            gh.patch('/repos/{repo}/labels/%s' % urllib.parse.quote(old['name'], safe=''),
                     {'new_name': name, 'color': colour, 'description': desc})
            print('updated', name)


def derive(gh, item):
    """Whose turn by who of reporter and maintainers spoke last (comments, reviews, pushes)."""
    last = None
    for e in item.timeline():
        kind = e.get('event')
        actor = (e.get('actor') or e.get('user') or {}).get('login')
        assoc = e.get('author_association')
        if kind == 'commented' or kind == 'reviewed':
            if (e.get('user') or {}).get('type') == 'Bot':
                continue
            if actor == item.author:
                last = 'me'
            elif assoc in MAINTAINERS:
                last = 'them'
        elif kind in ('committed', 'head_ref_force_pushed') and item.pr:
            last = 'me'
    return last or 'me'


def migrate(gh, apply):
    for d in gh.pages('/repos/{repo}/issues?state=open'):
        if 'pull_request' in d:
            d = dict(gh.get('/repos/{repo}/pulls/%d' % d['number']), _pr=True)
        item = Item(gh, d)
        if TRACKING in item.labels or item.labels & set(STATUS) or (item.pr and (item.draft or item.own)):
            continue
        who = 'me' if item.own else derive(gh, item)
        print('#%d %s -> %s' % (item.n, d['title'][:70], item.me if who == 'me' else item.them))
        if apply:
            item.status(who)


def main(argv):
    repo = os.environ.get('GITHUB_REPOSITORY') or 'Gamer92000/echo-dot-assist'
    token = os.environ.get('GH_TOKEN') or os.environ.get('GITHUB_TOKEN')
    if not token:
        raise SystemExit('GH_TOKEN missing (by hand: GH_TOKEN=$(gh auth token))')
    gh = GitHub(repo, token)
    cmd = argv[1] if len(argv) > 1 else ''
    if cmd == 'event':
        with open(os.environ['GITHUB_EVENT_PATH']) as f:
            event(gh, os.environ['GITHUB_EVENT_NAME'], json.load(f))
    elif cmd == 'sweep':
        sweep(gh)
    elif cmd == 'beta' and len(argv) == 3:
        beta(gh, argv[2])
    elif cmd == 'labels':
        labels(gh)
    elif cmd == 'migrate':
        migrate(gh, '--apply' in argv)
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main(sys.argv)
