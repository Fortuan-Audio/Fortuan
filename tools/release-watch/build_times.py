#!/usr/bin/env python3
"""Where the time of the GitLab builds goes, and what failed without anyone seeing it.

  python3 tools/release-watch/build_times.py      what is wrong with the newest finished run (nothing_waits.py asks this too)
  python3 tools/release-watch/build_times.py -v   and the steps of each of its jobs, in minutes

On 1 and 2 January 2027 the Windows build ran out of time twice in runs that GitLab called passed, and half of the
minutes of its replacement went into setting the machine up. Both stood in the logs; nothing read them. The steps are
the lines "== name" a job prints (.gitlab-ci.yml). Needs no key: the project is public."""
import json, re, statistics, sys, urllib.request
from datetime import datetime

GITLAB = 'https://gitlab.com/api/v4/projects/90964595'   # the number: the name with %2F answers 404
LOGS = 'https://gitlab.com/fortuan/fortuan-app/-/jobs/{}/raw'
LIMIT = {'windows': 40, 'windows-build': 90}   # minutes its script may take; the others have 3 hours
NEAR, SETUP, SLOWER = .8, .4, 1.5
QUIET = {'msix', 'bugs', 'installed', 'reports', 'rtsan', 'engine', 'broken-files', 'tsan', 'vst3', 'instruments', 'login'}   # a run of only these is no release run and must not stand in front of one
LINE = re.compile(r'^(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d)\S* \S+ ?(.*)$')
COLOUR = re.compile(r'\x1b\[[0-9;]*[A-Za-z]')


def kind(name):
    return name.split(' ')[0]


def steps(log):
    """[(step, minutes)], from the time each line of a GitLab log starts with. What comes before the first mark is 'start'."""
    out, name, since, last = [], 'start', None, None
    for line in log.split('\n'):
        m = LINE.match(line)
        if not m:
            continue
        last = datetime.fromisoformat(m[1])
        since = since or last
        said = COLOUR.sub('', m[2]).strip()
        if said.startswith('== '):
            out.append((name, (last - since).total_seconds() / 60))
            name, since = said[3:], last
    if last:
        out.append((name, (last - since).total_seconds() / 60))
    return out


def judge(jobs, before, logs):
    """jobs of one run: {name, status, duration, failure_reason, id}. before: {kind: [seconds of earlier passed ones]}."""
    out, late = [], {'job_execution_timeout', 'job_token_expired', 'stuck_or_timeout_failure'}
    for j in jobs:
        name, minutes = j['name'], (j.get('duration') or 0) / 60
        if j['status'] == 'failed':
            why = 'ran out of time' if j.get('failure_reason') in late else 'failed'
            out.append(f'{name} {why} after {minutes:.0f} min (GitLab may still call the run passed): {LOGS.format(j["id"])}')
        if j['status'] != 'success':
            continue
        limit = LIMIT.get(kind(name), 180)
        if minutes > NEAR * limit:
            out.append(f'{name} took {minutes:.0f} of the {limit} min it may take: split it or make it faster before it stops')
        usual = before.get(kind(name), [])
        if len(usual) >= 3 and minutes > 10 and minutes * 60 > SLOWER * statistics.median(usual):
            out.append(f'{name} took {minutes:.0f} min, usually {statistics.median(usual) / 60:.0f}')
        got = steps(logs.get(j['id'], ''))
        setup = sum(m for s, m in got[:next((i for i, (s, _) in enumerate(got) if s == 'compile'), 0)])
        if minutes > 20 and setup > 10 and setup > SETUP * minutes:
            out.append(f'{name}: {setup:.0f} of {minutes:.0f} min went into setting up, not building')
    return out


def get(url):
    with urllib.request.urlopen(url, timeout=60) as r:
        return r.read().decode('utf-8', 'replace')


def look(say=None):
    runs = [p for p in json.loads(get(f'{GITLAB}/pipelines?per_page=20')) if p['status'] in ('success', 'failed')]
    newest, before = None, {}
    for p in runs[:8]:
        jobs = json.loads(get(f'{GITLAB}/pipelines/{p["id"]}/jobs?per_page=100'))
        if newest is None:
            if any(kind(j['name']) not in QUIET and j['status'] in ('success', 'failed') for j in jobs):
                newest = jobs
            continue
        for j in jobs:
            if j['status'] == 'success' and j.get('duration'):
                before.setdefault(kind(j['name']), []).append(j['duration'])
    if newest is None:
        return []
    logs = {j['id']: get(LOGS.format(j['id'])) for j in newest if j['status'] == 'success' and (j.get('duration') or 0) > 20 * 60}
    if say:
        for j in newest:
            say(f'{j["name"]}: {j["status"]}, {(j.get("duration") or 0) / 60:.0f} min  '
                + ', '.join(f'{s} {m:.0f}' for s, m in steps(logs.get(j['id'], ''))))
    return judge(newest, before, logs)


if __name__ == '__main__':
    lines = look(print if '-v' in sys.argv else None)
    print('\n'.join(lines) or 'Build times: nothing wrong.')
    sys.exit(1 if lines else 0)
