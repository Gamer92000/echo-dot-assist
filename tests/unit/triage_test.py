#!/usr/bin/env python3
"""The issue triage (.github/triage.py) against a stand-in GitHub: whose turn it is after each event, the maintainer's
commands, the version check, the exemption for tracking threads, the sweep's reminders and closing, a beta's notes."""
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('triage', os.path.join(HERE, '..', '..', '.github', 'triage.py'))
T = importlib.util.module_from_spec(spec)
spec.loader.exec_module(T)

DAY = 86400


def iso(t):
    return time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(t))


class FakeGitHub:
    """Issues by number with labels, comments and a timeline of label additions; releases; pull requests."""

    repo = 'o/r'

    def __init__(self):
        self.items, self.releases, self.reviews, self.closing = {}, [], {}, {}
        self.now = time.time()

    def issue(self, n, author='alice', assoc='NONE', labels=(), body='', state='open', pr=False, draft=False):
        d = {'number': n, 'user': {'login': author, 'type': 'User'}, 'author_association': assoc,
             'labels': [{'name': x} for x in labels], 'body': body, 'state': state, 'title': 't%d' % n,
             'comments': [], 'timeline': [], 'draft': draft}
        if pr:
            d['pull_request'] = {}
        self.items[n] = d
        return d

    def labels_of(self, n):
        return {l['name'] for l in self.items[n]['labels']}

    def _n(self, path):
        return int(re.search(r'/issues/(\d+)|/pulls/(\d+)', path).group(1) or re.search(r'/pulls/(\d+)', path).group(1))

    def get(self, path, ok404=False):
        if path.startswith('/repos/{repo}/releases'):
            return self.releases
        m = re.match(r'/repos/\{repo\}/(issues|pulls)/(\d+)$', path)
        if m:
            n = int(m.group(2))
            if n not in self.items:
                return None
            d = dict(self.items[n])
            if m.group(1) == 'pulls':
                d.pop('pull_request', None)
            return d
        raise AssertionError('GET ' + path)

    def pages(self, path):
        m = re.match(r'/repos/\{repo\}/issues/(\d+)/(comments|timeline)', path)
        if m:
            return list(self.items[int(m.group(1))][m.group(2)])
        m = re.match(r'/repos/\{repo\}/pulls/(\d+)/reviews', path)
        if m:
            return self.reviews.get(int(m.group(1)), [])
        m = re.match(r'/repos/\{repo\}/issues\?state=open(?:&labels=(.*))?$', path)
        if m:
            want = urllib.parse.unquote(m.group(1)) if m.group(1) else None
            return [dict(d) for d in self.items.values()
                    if d['state'] == 'open' and (not want or want in {l['name'] for l in d['labels']})]
        raise AssertionError('PAGES ' + path)

    def post(self, path, body):
        n = int(re.search(r'/issues/(\d+)', path).group(1))
        d = self.items[n]
        if path.endswith('/labels'):
            for x in body['labels']:
                if x not in self.labels_of(n):
                    d['labels'].append({'name': x})
                    d['timeline'].append({'event': 'labeled', 'label': {'name': x}, 'created_at': iso(self.now)})
        elif path.endswith('/comments'):
            d['comments'].append({'body': body['body'], 'created_at': iso(self.now),
                                  'user': {'login': 'github-actions[bot]', 'type': 'Bot'}})
        else:
            raise AssertionError('POST ' + path)

    def patch(self, path, body):
        n = int(re.search(r'/issues/(\d+)', path).group(1))
        self.items[n]['state'] = body['state']
        self.items[n]['state_reason'] = body.get('state_reason')

    def delete(self, path):
        m = re.match(r'/repos/\{repo\}/issues/(\d+)/labels/(.*)$', path)
        n, name = int(m.group(1)), urllib.parse.unquote(m.group(2))
        self.items[n]['labels'] = [l for l in self.items[n]['labels'] if l['name'] != name]

    def graphql(self, query, owner, name, n):
        return {'data': {'repository': {'pullRequest': {'closingIssuesReferences': {
            'nodes': [{'number': x} for x in self.closing.get(n, [])]}}}}}


def bot_comments(gh, n):
    return [c['body'] for c in gh.items[n]['comments']]


def comment(gh, n, login, assoc='NONE', body='thanks'):
    data = dict(gh.items[n])
    data.pop('comments'); data.pop('timeline')
    ev = {'action': 'created', 'issue': data,
          'comment': {'user': {'login': login, 'type': 'User'}, 'author_association': assoc, 'body': body}}
    T.event(gh, 'issue_comment', ev)


def opened(gh, n, sender=None, changes=None):
    ev = {'action': 'opened', 'issue': dict(gh.items[n]), 'sender': {'login': sender or gh.items[n]['user']['login']}}
    if changes:
        ev['changes'] = changes
    T.event(gh, 'issues', ev)


BUG = """### hassmic version

%s

### Model

Echo Dot 3 (donut)

### Area

wake word, arbitration

### What happened

it broke

### What you expected

it works
"""

fails = 0


def check(what, cond):
    global fails
    print(('ok   ' if cond else 'FAIL ') + what)
    if not cond:
        fails += 1


def main():
    ME, THEM = T.ME_ISSUE, T.THEM_ISSUE

    # a bug without its version: asked for, the reporter's turn; the form's model and areas as labels
    gh = FakeGitHub()
    gh.releases = [{'tag_name': 'v2026.11.28.120000-beta', 'prerelease': True},
                   {'tag_name': 'v2026.11.20.100000', 'prerelease': False}]
    gh.issue(1, labels=['bug'], body=BUG % '_No response_')
    opened(gh, 1)
    L = gh.labels_of(1)
    check('no version: needs version, reporter', {T.NEEDS_VERSION, THEM} <= L and ME not in L)
    check('no version: asked', any('hassmic version' in c for c in bot_comments(gh, 1)))
    check('form labels', {'model: donut', 'area: wake word', 'area: arbitration'} <= L)
    # the reporter edits the version in: the maintainer's turn, and told it is behind the release
    gh.items[1]['body'] = BUG % '2026.11.01.000000'
    T.event(gh, 'issues', {'action': 'edited', 'issue': dict(gh.items[1]), 'sender': {'login': 'alice'}})
    L = gh.labels_of(1)
    check('edited in: maintainer', ME in L and THEM not in L and T.NEEDS_VERSION not in L)
    check('edited in: behind the release said', any('2026.11.20.100000' in c and 'beta 2026.11.28.120000' in c
                                                      for c in bot_comments(gh, 1)))

    # a current version: no comment, the maintainer's turn
    gh.issue(2, labels=['bug'], body=BUG % 'v2026.11.28.120000-beta')
    opened(gh, 2)
    check('current version: maintainer, no comment', ME in gh.labels_of(2) and not bot_comments(gh, 2))

    # the install form's version is optional
    gh.issue(3, labels=['install'], body='### hassmic version\n\n_No response_\n\n### Model\n\nEcho Dot 2 (biscuit)\n'
             '\n### Where it stops\n\nthe unlock\n')
    opened(gh, 3)
    check('install form: no version asked', T.NEEDS_VERSION not in gh.labels_of(3) and ME in gh.labels_of(3))

    # not through a form (the API, gh issue create): closed, pointed at the forms, no status, no labels of a form's
    for n, body in ((6, ''), (7, '### What you expected\n\n_No response_\n'), (8, 'Option to switch the reset off')):
        gh.issue(n, body=body)
        opened(gh, n)
        check('no form %d: closed not planned' % n, gh.items[n]['state'] == 'closed'
              and gh.items[n]['state_reason'] == 'not_planned')
        check('no form %d: pointed at the forms, no status' % n, any('o/r/issues/new/choose' in c for c in bot_comments(gh, n))
              and not gh.labels_of(n) & set(T.STATUS))
    gh.issue(9, labels=['enhancement'], body='### What you want to do\n\nlock the button\n')
    opened(gh, 9)
    check('feature form: open, maintainer', gh.items[9]['state'] == 'open' and ME in gh.labels_of(9))
    # a required answer "None" is an answer (form_field reads it as none: the version's rule, not the forms')
    gh.issue(11, labels=['model'], body='### Model\n\nEcho Spot\n\n### What you found or tried\n\nNone\n')
    opened(gh, 11)
    check('form answered "None": open', gh.items[11]['state'] == 'open' and not bot_comments(gh, 11))
    gh.issue(14, labels=['model'], body='### Model\n\nEcho Spot\n\n### What you found or tried\n\n### UART\n\nboot log\n')
    opened(gh, 14)
    check('an answer opening with its own heading: open', gh.items[14]['state'] == 'open' and not bot_comments(gh, 14))
    # brought in by a maintainer: a discussion made an issue (the sender not the author), a transfer (changes.old_issue,
    # whoever the sender): left open, no form asked for
    gh.issue(12, body='From the discussion: the ring stays orange')
    opened(gh, 12, sender='owner')
    check('made from a discussion: open', gh.items[12]['state'] == 'open' and not bot_comments(gh, 12))
    gh.issue(13, body='Moved here from hassmic-plugins')
    opened(gh, 13, changes={'old_issue': {'number': 4}, 'old_repository': {'full_name': 'o/hassmic-plugins'}})
    check('transferred in: open', gh.items[13]['state'] == 'open' and not bot_comments(gh, 13))

    # turns: the maintainer's comment hands it over, the reporter's back, anyone else's moves nothing
    comment(gh, 2, 'owner', 'OWNER', 'Can you send the log?')
    check('maintainer comment: reporter', THEM in gh.labels_of(2) and ME not in gh.labels_of(2))
    comment(gh, 2, 'mallory', 'NONE', '+1')
    check('third party: nothing', THEM in gh.labels_of(2))
    comment(gh, 2, 'alice', 'NONE', 'here: v2026.11.28.120000')
    check('reporter comment: maintainer', ME in gh.labels_of(2) and THEM not in gh.labels_of(2))
    comment(gh, 2, 'owner', 'OWNER', 'Looking into it.\n/mine')
    check('/mine keeps it', ME in gh.labels_of(2))
    comment(gh, 2, 'owner', 'OWNER', '/model biscuit cannoli\n/area music')
    check('commands only: no turn', ME in gh.labels_of(2)
          and {'model: biscuit', 'model: cannoli', 'area: music'} <= gh.labels_of(2))
    comment(gh, 2, 'owner', 'OWNER', 'In a quote:\n> /reporter\n```\n/reporter\n```\nok?')
    check('quoted and fenced commands ignored, the text hands over', THEM in gh.labels_of(2))
    comment(gh, 2, 'owner', 'OWNER', 'Wait.\n/mine')
    comment(gh, 2, 'owner', 'OWNER', '/reporter')
    check('/reporter', THEM in gh.labels_of(2))

    # tracking: no status, no turns, no version check
    comment(gh, 2, 'owner', 'OWNER', '/tracking')
    check('/tracking clears the status', T.TRACKING in gh.labels_of(2) and not gh.labels_of(2) & set(T.STATUS))
    comment(gh, 2, 'alice', 'NONE', 'more')
    comment(gh, 2, 'owner', 'OWNER', 'what?')
    check('tracking: comments move nothing', not gh.labels_of(2) & set(T.STATUS))
    gh.issue(4, labels=['bug', T.TRACKING], body=BUG % '_No response_')
    opened(gh, 4)
    check('tracking at opening: nothing', gh.labels_of(4) == {'bug', T.TRACKING} and not bot_comments(gh, 4))
    comment(gh, 2, 'owner', 'OWNER', '/untracking')
    check('/untracking: maintainer', T.TRACKING not in gh.labels_of(2) and ME in gh.labels_of(2))

    # the maintainer's own issue: the maintainer's, and their comments move nothing
    gh.issue(5, author='owner', assoc='OWNER', body='a plan')
    opened(gh, 5)
    comment(gh, 5, 'owner', 'OWNER', 'note')
    check('own issue stays mine', ME in gh.labels_of(5))

    # closed: no status; the reporter's reply is the maintainer's again, the maintainer's answer clears it
    T.event(gh, 'issues', {'action': 'closed', 'issue': dict(gh.items[2]), 'sender': {'login': 'owner'}})
    gh.items[2]['state'] = 'closed'
    check('closed: no status', not gh.labels_of(2) & set(T.STATUS))
    comment(gh, 2, 'alice', 'NONE', 'still happens')
    check('reply on a closed one: maintainer', ME in gh.labels_of(2) and gh.items[2]['state'] == 'closed')
    comment(gh, 2, 'owner', 'OWNER', 'that is #9')
    check('maintainer on a closed one: none', not gh.labels_of(2) & set(T.STATUS))

    # the sweep: a reminder after 14 days, closed as stale after 30 with a reminder, a reply opens it again
    gh = FakeGitHub()
    gh.issue(10)
    gh.now -= 15 * DAY
    T.Item(gh, gh.items[10]).status('them')
    gh.now += 15 * DAY
    T.sweep(gh)
    check('14 days: reminded', sum('triage:reminder' in c for c in bot_comments(gh, 10)) == 1
          and gh.items[10]['state'] == 'open')
    T.sweep(gh)
    check('reminded once', sum('triage:reminder' in c for c in bot_comments(gh, 10)) == 1)
    gh.items[10]['timeline'][-1]['created_at'] = iso(time.time() - 31 * DAY)
    gh.items[10]['comments'][-1]['created_at'] = iso(time.time() - 16 * DAY)
    T.sweep(gh)
    check('30 days: closed as stale', gh.items[10]['state'] == 'closed' and T.STALE in gh.labels_of(10)
          and gh.items[10].get('state_reason') == 'not_planned' and not gh.labels_of(10) & set(T.STATUS))
    comment(gh, 10, 'alice', 'NONE', 'sorry, here it is')
    check('stale reply: opened again', gh.items[10]['state'] == 'open' and T.STALE not in gh.labels_of(10)
          and ME in gh.labels_of(10))
    # a reminder older than the label does not count: a new wait starts over
    gh.issue(11, labels=[T.TRACKING])
    gh.now -= 40 * DAY
    T.Item(gh, gh.items[11]).add(THEM)
    gh.now += 40 * DAY
    T.sweep(gh)
    check('tracking: never swept', not bot_comments(gh, 11) and gh.items[11]['state'] == 'open')

    # pull requests: draft none, open the maintainer's, a push after "changes" back to review, a review by the sweep
    gh = FakeGitHub()
    t0 = gh.now
    gh.now = t0 - 100
    gh.issue(20, author='bob', pr=True)
    pr = lambda n: dict(gh.items[n], _pr=True)
    T.event(gh, 'pull_request_target', {'action': 'opened', 'pull_request': pr(20), 'sender': {}})
    check('PR opened: review', T.ME_PR in gh.labels_of(20))
    gh.reviews[20] = [{'user': {'login': 'owner'}, 'author_association': 'OWNER', 'state': 'CHANGES_REQUESTED',
                       'submitted_at': iso(t0 - 50)}]
    T.sweep(gh)
    check('review by the sweep: author', T.THEM_PR in gh.labels_of(20) and T.ME_PR not in gh.labels_of(20))
    gh.now = t0
    T.event(gh, 'pull_request_target', {'action': 'synchronize', 'pull_request': pr(20), 'sender': {}})
    check('push: review', T.ME_PR in gh.labels_of(20))
    T.sweep(gh)
    check('an older review does not hand it back', T.ME_PR in gh.labels_of(20))
    gh.items[20]['draft'] = True
    T.event(gh, 'pull_request_target', {'action': 'converted_to_draft', 'pull_request': pr(20), 'sender': {}})
    check('draft: none', not gh.labels_of(20) & set(T.STATUS))
    comment(gh, 20, 'owner', 'OWNER', 'nice')
    check('comment on a draft: none', not gh.labels_of(20) & set(T.STATUS))
    gh.issue(21, author='owner', assoc='OWNER', pr=True)
    T.event(gh, 'pull_request_target', {'action': 'opened', 'pull_request': pr(21), 'sender': {}})
    check("maintainer's own PR: none", not gh.labels_of(21) & set(T.STATUS))

    # a beta: the issues its commits name and the ones its pull requests close told once, the reporter's turn
    with tempfile.TemporaryDirectory() as d:
        g = lambda *a: subprocess.run(['git', '-C', d] + list(a), check=True, capture_output=True, text=True)
        g('init', '-q'); g('config', 'user.email', 't@t'); g('config', 'user.name', 't')
        g('config', 'commit.gpgSign', 'false'); g('config', 'tag.gpgSign', 'false')
        g('commit', '-q', '--allow-empty', '-m', 'start'); g('tag', 'v2026.11.01.000000-beta')
        g('commit', '-q', '--allow-empty', '-m', 'Wake word: fixed (#30)')
        g('commit', '-q', '--allow-empty', '-m', 'Music: merged (#31)\n\nCo-Authored-By: x #99')
        g('commit', '-q', '--allow-empty', '-m', 'Docs: see issue #32 and a/b#33')
        g('tag', 'v2026.11.02.000000-beta')
        gh = FakeGitHub()
        gh.issue(30); gh.issue(31, author='bob', pr=True); gh.issue(34); gh.issue(32, labels=[T.TRACKING])
        gh.issue(35, state='closed')
        gh.closing[31] = [34, 35]
        cwd = os.getcwd(); os.chdir(d)
        try:
            T.beta(gh, 'v2026.11.02.000000-beta')
            T.beta(gh, 'v2026.11.02.000000-beta')
        finally:
            os.chdir(cwd)
    check('beta: named issue told once, reporter', len(bot_comments(gh, 30)) == 1 and THEM in gh.labels_of(30)
          and T.IN_BETA in gh.labels_of(30) and '**2026.11.02.000000** (beta)' in bot_comments(gh, 30)[0])
    check("beta: a PR's closing issue told", len(bot_comments(gh, 34)) == 1 and 'Music: merged' in bot_comments(gh, 34)[0])
    check('beta: closed one told, no status', len(bot_comments(gh, 35)) == 1 and not gh.labels_of(35) & set(T.STATUS))
    check('beta: tracking and the PR itself left alone', not bot_comments(gh, 32) and not bot_comments(gh, 31))

    # the labels the forms name exist in the table
    names = {x[0] for x in T.LABELS}
    tmpl = os.path.join(HERE, '..', '..', '.github', 'ISSUE_TEMPLATE')
    for f in os.listdir(tmpl):
        text = open(os.path.join(tmpl, f)).read()
        m = re.search(r'^labels: \[(.*)\]', text, re.M)
        for x in (m.group(1).split(',') if m else []):
            check('%s: label %s known' % (f, x.strip()), x.strip() in names)
        for c in re.findall(r'^\s+- [^\n]*\(([a-z]+)\)$', text, re.M):
            check('%s: model %s known' % (f, c), c in T.MODELS)
        if f != 'config.yml':
            req = re.findall(r'^\s+label: (.+)\n(?:(?!\s+- type:).*\n)*?\s+required: true', text, re.M)
            check('%s: one of FORM_KEYS is a required field' % f, len(set(req) & set(T.FORM_KEYS)) == 1)
        if f in ('bug.yml', 'feature.yml'):
            areas = re.search(r'label: Area\n(?:.*\n)*?\s+options:\n((?: {8}- .*\n)+)', text).group(1)
            check('%s: areas are the table' % f, [a.strip()[2:] for a in areas.splitlines()] == list(T.AREAS))
    for c in T.MODELS:
        check('model %s has a folder' % c, os.path.isdir(os.path.join(HERE, '..', '..', 'devices', c)))

    print('triage: %s' % ('all passed' if not fails else '%d failed' % fails))
    sys.exit(1 if fails else 0)


main()
