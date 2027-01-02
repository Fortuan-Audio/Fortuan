#!/usr/bin/env python3
"""One conductor instead of many clocks (Ilja, 2 January 2027): checks start when the situation calls for them.

  python3 tools/release-watch/conductor.py            what is failing or has gone unchecked (nothing_waits.py asks this)
  python3 tools/release-watch/conductor.py --start    and start what is due, on GitLab, saying why
      --tight      usage is nearly gone: only the checks that protect songs, sound and releases start

No AI and no state file: when each check ran and how it ended is read from GitLab's own list of jobs. A check is due
when what it looks at changed (a new commit, a new release) and its pause is over. The pause doubles, twice at most,
while it keeps passing, and is back to the shortest after a finding. One that failed is not run again on the same commit:
its line is work to repair, and the repair's commit starts it again. A new check is one line in CHECKS."""
import json, sys, urllib.error, urllib.request
from datetime import datetime, timedelta, timezone
from zoneinfo import ZoneInfo

GITLAB = 'https://gitlab.com/api/v4/projects/90964595'
LATEST = 'https://api.github.com/repos/Fortuan421/Fortuan/releases/latest'
BRUSSELS = ZoneInfo('Europe/Brussels')
# job name and SYSTEM=: what it protects, shortest pause in hours, what makes it due, whether it also runs when usage is tight
CHECKS = {
    'installed': ('whether the released app starts', 168, 'release', True),
    'tests': ('the whole test suite', 24, 'commit', True),
    'bugs': ('random clicks and pictures (bug watch)', 44, 'commit', False),
}
DONE = ('success', 'failed')


def when(text):
    return datetime.fromisoformat(text.replace('Z', '+00:00'))


def passes(runs):
    n = 0
    for r in runs:
        if r['status'] != 'success':
            break
        n += 1
    return n


def judge(jobs, head, released, now, tight=False):
    """jobs: GitLab's jobs, newest first. Returns ([(check, why)] to start, lines that are work for somebody)."""
    start, work = [], []
    for name, (what, hours, on, vital) in CHECKS.items():
        mine = [j for j in jobs if j['name'] == name and j['ref'] in ('main', 'check-' + name)]
        runs = [j for j in mine if j['status'] in DONE]
        busy = any(j['status'] in ('running', 'pending') for j in mine)
        last = runs[0] if runs else None
        pause = timedelta(hours=hours * 2 ** min(max(passes(runs) - 1, 0), 2))
        if last and last['status'] == 'failed':
            work.append(f'{what}: "{name}" failed, repair it: {last["web_url"]}')
        elif not busy and (not last or now - when(last['created_at']) > pause * 1.5 and last['commit']['id'] != head):
            since = f'since {when(last["created_at"]):%d %b %H:%M} UTC' if last else 'yet'
            work.append(f'Nobody checked {what} {since}: conductor.py --start runs it.')
        if busy or (tight and not vital):
            continue
        if not last:
            start.append((name, 'it has never run'))
        elif on == 'release' and released > when(last['created_at']):
            start.append((name, 'a new version is out'))
        elif last['commit']['id'] != head and (last['status'] == 'failed' or now - when(last['created_at']) >= pause):
            start.append((name, 'there are new changes since it failed' if last['status'] == 'failed'
                          else f'there are new changes and {pause.total_seconds() / 3600:.0f} h have passed'))
    return start, work


def reminders(release, head, now):
    """Two things only an AI or a person can do, asked for at the moment they matter. release: tag, published, commit."""
    tag, out_at, commit = release
    work = []
    if now - out_at < timedelta(hours=6):
        work.append(f'New release {tag}: confirm every ask marked done since the one before is really in it '
                    f'(gh api repos/Fortuan421/Fortuan/compare/{tag}...<merge commit> says behind or identical). Reopen what is not.')
    here = now.astimezone(BRUSSELS)
    if 16 <= here.hour < 22 and out_at.astimezone(BRUSSELS).date() < here.date() and commit != head:
        work.append("No release yet today and main has moved: make sure today's update is coming. If it will miss 20:00 "
                    "Brussels, tell Ilja what is late, why, and when it will be out.")
    return work


def call(url, body=None, method=None):
    req = urllib.request.Request(url, data=body and json.dumps(body).encode(), headers={'Content-Type': 'application/json'} if body else {}, method=method)
    with urllib.request.urlopen(req, timeout=60) as r:
        text = r.read()
        return json.loads(text) if text else None


def read(tight=False):
    jobs = []
    for page in range(1, 6):
        got = call(f'{GITLAB}/jobs?per_page=100&page={page}')
        jobs += got
        if len(got) < 100 or all(any(j['name'] == n and j['status'] in DONE for j in jobs) for n in CHECKS):
            break
    head = call(f'{GITLAB}/repository/commits/main')['id']
    latest, now = call(LATEST), datetime.now(timezone.utc)
    out_at = when(latest['published_at'])
    commit = call(f'{LATEST.rsplit("/releases", 1)[0]}/commits/{latest["tag_name"]}')['sha']
    start, work = judge(jobs, head, out_at, now, tight)
    return start, work + reminders((latest['tag_name'], out_at, commit), head, now)


def run_check(name):
    """GitLab lets this key set no variables, so the branch's name says which job runs (.gitlab-ci.yml, workflow)."""
    branch = 'check-' + name   # no slash: the way to GitLab turns %2F back into one, and the branch is not found
    try:
        call(f'{GITLAB}/repository/branches/{branch}', method='DELETE')
    except urllib.error.HTTPError as e:
        if e.code != 404:
            raise
    call(f'{GITLAB}/repository/branches?branch={branch}&ref=main', method='POST')
    return call(f'{GITLAB}/pipeline', {'ref': branch})


def look():
    return read()[1]


def main(args):
    start, work = read('--tight' in args)
    print('\n'.join(work) or 'Nothing failing, nothing unchecked.')
    for name, why in start:
        if '--start' in args:
            run = run_check(name)
            print(f'started {name}, because {why}: {run["web_url"]}')
        else:
            print(f'due {name}, because {why}')
    return 1 if work else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
