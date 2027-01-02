#!/usr/bin/env python3
"""One conductor instead of many clocks (Ilja, 2 January 2027): checks start when the situation calls for them.

  python3 tools/release-watch/conductor.py            what is failing or has gone unchecked (nothing_waits.py asks this)
  python3 tools/release-watch/conductor.py --start    and start what is due, on GitLab, saying why
      --tight      usage is nearly gone: only the checks that protect songs, sound and releases start

No AI and no state file: when each check ran and how it ended is read from GitLab's own list of jobs. A check is due
when what it looks at changed (a new commit, a new release) and its pause is over. The pause doubles, twice at most,
while it keeps passing, and is back to the shortest after a finding. One that failed is not run again on the same commit:
its line is work to repair, and the repair's commit starts it again. A new check is one line in CHECKS."""
import io, json, os, re, subprocess, sys, tempfile, time, urllib.error, urllib.request, zipfile
from pathlib import Path
from datetime import datetime, timedelta, timezone
from zoneinfo import ZoneInfo

GITLAB = 'https://gitlab.com/api/v4/projects/90964595'
LATEST = 'https://api.github.com/repos/Fortuan421/Fortuan/releases/latest'
BRUSSELS = ZoneInfo('Europe/Brussels')
ROOT = Path(__file__).resolve().parents[2]
# job name and SYSTEM=: what it protects, shortest pause in hours, what makes it due, whether it also runs when usage is tight
CHECKS = {
    'installed': ('whether the released app starts', 168, 'release', True),
    'songs': ('whether real songs sound as before, and the scoreboard', 168, 'release', True),
    'tests': ('the whole test suite', 24, 'commit', True),
    'bugs': ('random clicks and pictures (bug watch)', 44, 'commit', False),
    'rtsan': ('whether the sound thread ever waits', 24, 'commit', True),
    'reports': ('crash reports people sent', 5, 'time', True),
    'broken-files': ('whether damaged files are thrown out safely', 72, 'commit', True),
    'tsan': ('whether threads get in each other\'s way', 72, 'commit', True),
    'engine': ('the engine\'s own checks, with sanitizers', 72, 'commit', True),
    'vst3': ('plug-ins in the engine, ARA too', 168, 'commit', False),
    'instruments': ('whether every instrument still works', 168, 'commit', False),
    'login': ('the login server', 24, 'commit', False),
}
# A check named here runs only when one of these changed (a ! leaves a folder out). The others: any change.
ENGINE = ('native/', 'tools/native-lab/', '!native/app/')
PATHS = {
    'broken-files': ENGINE, 'tsan': ENGINE, 'engine': ENGINE, 'vst3': ENGINE, 'rtsan': ENGINE,
    'instruments': ('native/instruments/', 'native/common/'),
    'login': ('login/',),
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


def wanted(files, paths):
    yes = [p for p in paths if p[0] != '!']
    no = [p[1:] for p in paths if p[0] == '!']
    return any(f.startswith(tuple(yes)) and not f.startswith(tuple(no)) for f in files)


def touched(name, old, head):
    """Did anything this check looks at change between the two commits? When GitLab cannot say, yes."""
    if name not in PATHS:
        return True
    try:
        d = call(f'{GITLAB}/repository/compare?from={old}&to={head}&straight=true')
    except urllib.error.HTTPError:
        return True
    files = [x[k] for x in d.get('diffs') or [] for k in ('old_path', 'new_path')]
    return bool(d.get('compare_timeout')) or len(files) >= 2000 or wanted(files, PATHS[name])


def judge(jobs, head, released, now, tight=False, touched=lambda name, old, head: True):
    """jobs: GitLab's jobs, newest first. Returns ([(check, why)] to start, lines that are work for somebody)."""
    start, work = [], []
    for name, (what, hours, on, vital) in CHECKS.items():
        mine = [j for j in jobs if j['name'] == name and j['ref'] in ('main', 'check-' + name)]
        runs = [j for j in mine if j['status'] in DONE]
        busy = any(j['status'] in ('running', 'pending') for j in mine)
        last = runs[0] if runs else None
        timed = on == 'time'   # reports arrive whether or not anything changed here
        pause = timedelta(hours=hours * (1 if timed else 2 ** min(max(passes(runs) - 1, 0), 2)))
        changed = bool(last) and last['commit']['id'] != head and (now - when(last['created_at']) >= pause or last['status'] == 'failed') \
            and touched(name, last['commit']['id'], head)
        if last and last['status'] == 'failed':
            work.append(f'{what}: "{name}" failed, repair it: {last["web_url"]}')
        elif not busy and (not last or now - when(last['created_at']) > pause * 1.5 and (timed or changed)):
            since = f'since {when(last["created_at"]):%d %b %H:%M} UTC' if last else 'yet'
            work.append(f'Nobody checked {what} {since}: conductor.py --start runs it.')
        if busy or (tight and not vital):
            continue
        if not last:
            start.append((name, 'it has never run'))
        elif on == 'release' and released > when(last['created_at']):
            start.append((name, 'a new version is out'))
        elif timed:
            if now - when(last['created_at']) >= pause:
                start.append((name, f'{hours} h have passed'))
        elif changed:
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


def unnamed(tag, assets, files):
    """A release whose crash reports cannot be read: a system went out and no function names were published for it."""
    ver, build = re.fullmatch(r'fortuan-([0-9.]+)-build(\d+)', tag).groups()
    if int(build) <= 2048:   # older ones were repaired by hand as far as their files allowed
        return []
    out = {'Fortuan-macOS.pkg': 'mac-arm64', 'Fortuan-Windows-Setup.exe': 'win-x64', 'Fortuan-Linux.AppImage': 'linux-x64'}
    missing = [p for a, p in out.items() if a in assets and not any(f.startswith(f'symbols-{ver}-') and f.endswith(f'-{p}.txt.gz') for f in files)]
    return [f'Release {tag} has no function names for {", ".join(missing)} in the release crash-symbols, so those crashes cannot be '
            'read: see the make_symbols lines in .gitlab-ci.yml and the publish jobs\' log.'] if missing else []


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
    start, work = judge(jobs, head, out_at, now, tight, touched)
    files = [a['name'] for a in call(f'{LATEST.rsplit("/", 1)[0]}/tags/crash-symbols')['assets']]
    return start, work + unnamed(latest['tag_name'], [a['name'] for a in latest['assets']], files) + reminders((latest['tag_name'], out_at, commit), head, now)


def sync(wait=time.sleep, tries=30):
    """GitLab's copy lags GitHub. A check branch made from an old main may have no rule for its job, and then a whole
    release build of every system starts instead (2 January). So: ask for a fresh copy, and wait for GitHub's main."""
    want = call(f'{LATEST.rsplit("/releases", 1)[0]}/commits/main')['sha']
    for i in range(tries):
        try:
            refs = call(f'{GITLAB}/repository/commits/{want}/refs?type=branch&per_page=100')
            if any(r['name'] == 'main' for r in refs):
                return True
        except urllib.error.HTTPError as e:
            if e.code != 404:   # 404: the commit is not there yet
                raise
        if i % 10 == 0:
            try:
                call(f'{GITLAB}/mirror/pull', method='POST')
            except urllib.error.HTTPError:
                pass            # asked too soon after the last time: it comes by itself
        wait(30)
    return False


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


def open_branches(job):
    """What a reports run found becomes branches bug/<id> on GitHub (watch.mjs open leaves out what somebody is on)."""
    for _ in range(40):
        got = call(f'{GITLAB}/jobs/{job["id"]}')
        if got['status'] in DONE + ('canceled', 'skipped'):
            break
        time.sleep(15)
    if got['status'] != 'success':
        return f'crash reports were not read ({got["status"]}): {got["web_url"]}'
    try:
        with urllib.request.urlopen(f'{GITLAB}/jobs/{job["id"]}/artifacts', timeout=60) as r:
            packed = zipfile.ZipFile(io.BytesIO(r.read()))
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return 'crash reports read, nothing new'
        raise
    with tempfile.TemporaryDirectory() as tmp:
        for name in packed.namelist():
            if re.fullmatch(r'found/[0-9a-f]{8}\.json', name):
                packed.extract(name, tmp)
        env = dict(os.environ, GITHUB_REPOSITORY='Fortuan421/Fortuan', RUN_URL=got['web_url'], NODE_USE_ENV_PROXY='1')
        env.setdefault('GITHUB_TOKEN', 'x')   # in Claude's cloud the proxy puts the real one in
        bundle = os.path.expanduser('~/.ccr/ca-bundle.crt')
        if os.path.exists(bundle):
            env.setdefault('NODE_EXTRA_CA_CERTS', bundle)
        out = subprocess.run(['node', str(ROOT / 'tools/bugs/watch.mjs'), 'open', os.path.join(tmp, 'found')],
                             env=env, capture_output=True, text=True, check=True).stdout.strip()
    return out + '\nRepair each "opened" branch: docs/bugs/FIX.md.' if out else 'crash reports read, nothing new to repair'


def look():
    return read()[1]


def main(args):
    start, work = read('--tight' in args)
    print('\n'.join(work) or 'Nothing failing, nothing unchecked.')
    fresh = None
    for name, why in start:
        if '--start' in args:
            fresh = sync() if fresh is None else fresh
            if not fresh:
                print(f'not started {name}: GitLab has not copied GitHub\'s main yet; the next run starts it')
                continue
            run = run_check(name)
            print(f'started {name}, because {why}: {run["web_url"]}')
            if name == 'reports':
                jobs = call(f'{GITLAB}/pipelines/{run["id"]}/jobs')
                print(open_branches(next(j for j in jobs if j['name'] == 'reports')))
        else:
            print(f'due {name}, because {why}')
    return 1 if work else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
