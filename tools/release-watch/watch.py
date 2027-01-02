#!/usr/bin/env python3
"""Did the update really arrive? Looks at the Latest release as a user's computer would, repairs what a plain retry can
repair, and writes the rest into the issue "Update watch". No AI and no secrets: .github/workflows/release-watch.yml runs
it on GitHub. README.md beside this file says what a person (or a Claude session) does with the issue.

  watch.py            look and print only
  watch.py --act      also repair, and keep the issue up to date
"""
import argparse, json, os, re, subprocess, sys, urllib.request
from datetime import datetime, timedelta, timezone
from zoneinfo import ZoneInfo

import nothing_waits

TITLE = 'Update watch'
MANIFEST = 'fortuan-native-manifest.json'
INSTALLERS = ('Fortuan-macOS.pkg', 'Fortuan-Windows-Setup.exe', 'install.sh', 'install.ps1')
LINUX = ('Fortuan-Linux.AppImage', 'Fortuan-Linux.deb', 'Fortuan-Linux.rpm')
OS_FILES = ('Fortuan-OS-MacBook.zip', 'Fortuan-OS-MacBook.pkg')
MODELS = (('singer-models', 'soulx-q8.gguf', 'singer-models.yml'),)
BRUSSELS = ZoneInfo('Europe/Brussels')
DUE_HOUR = 20          # Ilja, 30 Dec 2026: the day's update is out between about 18:00 and 20:00 in Belgium
MAX_TRIES = 3          # the same repair, in 24 hours
MAX_ATTEMPTS = 5       # of one publishing run


def when(text):
    return datetime.fromisoformat(text.replace('Z', '+00:00'))


def version_tuple(text):
    return tuple(int(n) for n in text.strip().split('.'))


class Result:
    def __init__(self):
        self.problems = []   # lines that need somebody
        self.fixes = []      # lines: what was started again
        self.actions = []    # ('dispatch', workflow, inputs) | ('rerun', run id)


def dispatch(res, world, workflow, inputs, why):
    """Start a workflow again, unless one is running or it has been tried often enough."""
    runs = world.runs(workflow)
    if any(r['status'] != 'completed' for r in runs):
        return
    recent = [r for r in runs if world.now - when(r['created_at']) < timedelta(hours=24) and r['event'] == 'workflow_dispatch']
    if recent and world.now - when(recent[0]['created_at']) < timedelta(hours=1):
        return
    if len(recent) >= MAX_TRIES:
        res.problems.append(f'{why}. {workflow} was already started {len(recent)} times in 24 hours: it needs a look')
        return
    res.actions.append(('dispatch', workflow, inputs))
    res.fixes.append(f'{why}: started {workflow} again')


def look_at_release(res, world):
    rel = world.latest()
    tag = rel['tag_name']
    m = re.fullmatch(r'fortuan-(\d+\.\d+)-build(\d+)', tag)
    if not m:
        res.problems.append(f'The Latest release is {tag}, which is not a Fortuan build: installed copies find no update')
        return rel, None
    version, build = m[1], int(m[2])
    age = world.now - when(rel['published_at'])
    names = {a['name']: a for a in rel['assets']}
    empty = [n for n, a in names.items() if not a['size']]
    if empty:
        res.problems.append(f'{tag}: empty file(s) {", ".join(empty)}')

    # what installed copies read: the list, and the two zips it names
    if MANIFEST not in names:
        res.problems.append(f'{tag} has no {MANIFEST}: no installed copy hears of this update')
    else:
        man = world.manifest(names[MANIFEST])
        # one list for systems published one by one carries the LOWEST of their builds (hand_publish.py)
        if man.get('version') != version or int(man.get('build') or 0) > int(build):
            res.problems.append(f'{tag}: the update list says {man.get("version")} build {man.get("build")}')
        # a release may go out for one system first: its list then has only that system's part
        for entry in [e for e in (man if 'url' in man else None, man.get('win')) if e] or [man]:
            url = entry.get('url', '')
            name = url.rsplit('/', 1)[-1]
            there = world.older().get(name)
            if not there:
                res.problems.append(f'{tag}: the update list names {name or "no file"}, which is not on Older versions')
            elif there['size'] != entry.get('size') or there.get('digest') not in (None, 'sha256:' + entry.get('sha256', '')):
                res.problems.append(f'{tag}: {name} differs from the update list, so the app refuses it')
            elif not world.reachable(url):
                res.problems.append(f'{tag}: {url} does not download')

    # the download page and Fortuan OS follow the release by some minutes
    if age > timedelta(minutes=90):
        lost = [n for n in INSTALLERS if n not in names]
        if lost:
            dispatch(res, world, 'downloads.yml', {'tag': tag}, f'{tag} lacks {", ".join(lost)}')
        if not all(n in names for n in LINUX):
            res.problems.append(f'{tag} has no full set of Linux packages')
        elif OS_FILES[0] not in names:
            run = world.build_run(build)
            if run:
                dispatch(res, world, 'own-system.yml', {'release_tag': tag, 'app_run': str(run)}, f'{tag} lacks Fortuan OS')
        elif OS_FILES[1] not in names:   # the MacBook app is made by its own workflow; the system need not be built again
            dispatch(res, world, 'own-system-mac-app.yml', {'release_tag': tag}, f'{tag} lacks {OS_FILES[1]}')

    for release, asset, workflow in MODELS:
        if not world.has_asset(release, asset):
            dispatch(res, world, workflow, {}, f'The download {release}/{asset} is gone')

    store = [r for r in world.runs('store-package.yml') if r['status'] == 'completed' and r['event'] != 'push' and r['conclusion'] != 'cancelled']
    if store and store[0]['conclusion'] == 'failure':
        dispatch(res, world, 'store-package.yml', {}, 'The last Microsoft Store run failed')
    return rel, version


def never_started(job):
    """GitHub found no machine for it: no step ran."""
    return job['conclusion'] in ('failure', 'cancelled') and not job.get('steps')


def look_at_publishing(res, world, rel, released):
    """main carries a newer version than the Latest release: publishing runs, or has failed."""
    main_version, bumped = world.main_version()
    if not released or version_tuple(main_version) <= version_tuple(released):
        return
    runs = [r for r in world.runs('native-ui.yml') if r['head_branch'] == 'main' and r['event'] != 'pull_request']
    if any(r['status'] != 'completed' for r in runs):
        if world.now - bumped > timedelta(hours=6):
            res.problems.append(f'{main_version} is in main since {bumped:%d %b %H:%M} UTC and still not out')
        return
    if not runs or runs[0]['conclusion'] == 'success':
        if world.now - bumped > timedelta(hours=1):
            res.problems.append(f'{main_version} is in main but no run is publishing it')
        return
    run = runs[0]
    failed = [j for j in world.jobs(run['id']) if j['conclusion'] in ('failure', 'cancelled') and j['name'] != 'web']
    if failed and all(never_started(j) for j in failed) and any('billing' in m for m in world.job_messages(failed[0].get('id'))):
        res.problems.append(f'Publishing {main_version} cannot run: GitHub has locked the account over billing. Only the owner '
                            'can clear it, at https://github.com/settings/billing. Then re-run the failed jobs')
    elif world.workflows_changed(run['head_sha']):
        res.problems.append(f'Publishing {main_version} failed (run {run["id"]}) and .github/workflows on main differs from that '
                            'run: a re-run cannot create the release. Start native-ui.yml on main afresh')
    elif failed and all(never_started(j) for j in failed) and run['run_attempt'] < MAX_ATTEMPTS:
        res.actions.append(('rerun', run['id']))
        res.fixes.append(f'GitHub gave no machine for {", ".join(j["name"] for j in failed)} of {main_version}: asked again')
    else:
        res.problems.append(f'Publishing {main_version} failed: run {run["id"]}, job(s) {", ".join(j["name"] for j in failed) or "?"}')


def look_at_the_day(res, world, rel):
    """After the evening hour: is there work from before today that no release holds?"""
    local = world.now.astimezone(BRUSSELS)
    if local.hour < DUE_HOUR:
        return
    today_noon = local.replace(hour=12, minute=0, second=0, microsecond=0)
    # only a release made after today's cut-off can hold today's work; yesterday's update, out after midnight, does not
    if when(rel['published_at']) >= today_noon:
        return
    waiting = world.waiting(rel['tag_name'], today_noon)
    if waiting:
        res.problems.append(f'No update today: {waiting} change(s) from before noon are in no release')


def look_at_systems(res, world):
    """Each system's own list (publish_system.py) names a zip that is there, and the Linux suite is not red."""
    older = world.older()
    for name, man in world.lists().items():
        if name.startswith('previous-'):   # the list replaced last, kept by the publisher
            continue
        block = man if 'url' in man else man.get('win') or man.get('linux') or {}
        there = older.get(block.get('url', '').rsplit('/', 1)[-1])
        if not there or there['size'] != block.get('size') or there.get('digest') not in (None, 'sha256:' + block.get('sha256', '')):
            res.problems.append(f'{name} names a file that is not on Older versions as listed: that system gets no update')
    runs = [r for r in world.runs('native-ui.yml') if r['head_branch'] == 'main' and r['event'] != 'pull_request']
    for r in runs[:5]:  # the newest finished Linux job
        said = [j for j in world.jobs(r['id']) if j['name'] == 'linux' and j['conclusion'] in ('success', 'failure', 'timed_out') and j.get('steps')]
        if said:
            if said[0]['conclusion'] != 'success':
                res.problems.append(f'The Linux test suite is red (run {r["id"]}): no system publishes until it is green')
            return


def look(world):
    res = Result()
    rel, version = look_at_release(res, world)
    look_at_systems(res, world)
    look_at_publishing(res, world, rel, version)
    look_at_the_day(res, world, rel)
    return res


class GitHub:
    def __init__(self, repo):
        self.repo, self.now, self.cache = repo, datetime.now(timezone.utc), {}

    def api(self, path, *args, raw=False):
        out = subprocess.run(['gh', 'api', f'repos/{self.repo}/{path}', *args], check=True, capture_output=True, text=True).stdout
        return out if raw else json.loads(out or 'null')

    def once(self, key, get):
        if key not in self.cache:
            self.cache[key] = get()
        return self.cache[key]

    def latest(self):
        return self.once('latest', lambda: self.api('releases/latest'))

    def release(self, tag):
        try:
            return self.once('tag ' + tag, lambda: self.api(f'releases/tags/{tag}'))
        except subprocess.CalledProcessError as e:
            if 'Not Found' in e.stderr:
                return None
            raise

    def has_asset(self, tag, name):
        rel = self.release(tag)
        return bool(rel) and any(a['name'] == name and a['size'] for a in rel['assets'])

    def older(self):
        rel = self.release('older-versions') or {'assets': []}
        return {a['name']: a for a in rel['assets']}

    def lists(self):
        rel = self.release('update-lists') or {'assets': []}
        return {a['name']: self.manifest(a) for a in rel['assets']}

    def manifest(self, asset):
        return self.api(f'releases/assets/{asset["id"]}', '-H', 'Accept: application/octet-stream')

    def reachable(self, url):
        try:
            # the first byte only; GitHub's file store refuses HEAD
            with urllib.request.urlopen(urllib.request.Request(url, headers={'Range': 'bytes=0-0'}), timeout=60) as r:
                return r.status in (200, 206)
        except OSError:
            return False

    def runs(self, workflow):
        return self.once('runs ' + workflow, lambda: self.api(f'actions/workflows/{workflow}/runs?per_page=30')['workflow_runs'])

    def jobs(self, run):
        return self.api(f'actions/runs/{run}/jobs?per_page=100')['jobs']

    def build_run(self, number):
        return next((r['id'] for r in self.api('actions/workflows/native-ui.yml/runs?per_page=100&branch=main')['workflow_runs']
                     if r['run_number'] == number), None)

    def main_version(self):
        path = 'native/app/res/daw-version.txt'
        version = self.api(f'contents/{path}?ref=main', '-H', 'Accept: application/vnd.github.raw', raw=True).split()[0]
        commit = self.api(f'commits?path={path}&sha=main&per_page=1')[0]
        return version, when(commit['commit']['committer']['date'])

    def workflows_changed(self, sha):
        def tree(ref):
            return {f['path']: f['sha'] for f in self.api(f'contents/.github/workflows?ref={ref}')}
        return tree(sha) != tree('main')

    def job_messages(self, job):
        try:
            return [a.get('message') or '' for a in self.api(f'check-runs/{job}/annotations')]
        except subprocess.CalledProcessError:
            return []

    def waiting(self, tag, before):
        """Commits to the app in main, older than `before`, that the release of `tag` does not hold."""
        ahead = self.api(f'compare/{tag}...main?per_page=1')['ahead_by']
        if not ahead:
            return 0
        since = self.api(f'commits/{tag}')['commit']['committer']['date']
        commits = self.api(f'commits?sha=main&path=native&since={since}&until={before.astimezone(timezone.utc):%Y-%m-%dT%H:%M:%SZ}&per_page=100')
        return sum(1 for c in commits if when(c['commit']['committer']['date']) > when(since))


def act(world, res):
    for a in res.actions:
        try:
            if a[0] == 'rerun':
                world.api(f'actions/runs/{a[1]}/rerun-failed-jobs', '-X', 'POST')
            else:
                fields = [x for k, v in a[2].items() for x in ('-f', f'inputs[{k}]={v}')]
                world.api(f'actions/workflows/{a[1]}/dispatches', '-X', 'POST', '-f', 'ref=main', *fields)
        except subprocess.CalledProcessError as e:
            res.problems.append(f'A repair did not start ({" ".join(str(x) for x in a[:2])}): {e.stderr.strip()[:200]}')


def body_for(res):
    lines = ['Problems:' if res.problems else 'No problem left. Repairs under way:']
    lines += [f'- {p}' for p in res.problems]
    if res.fixes:
        lines += (['', 'Started by the watch:'] if res.problems else []) + [f'- {f}' for f in res.fixes]
    return '\n'.join(lines)


def tell(world, res, late):
    """One open issue while something is wrong; it closes itself. The owner is named only when an update is overdue."""
    open_issues = [i for i in world.api('issues?state=open&creator=github-actions%5Bbot%5D&per_page=100') if i['title'] == TITLE]
    issue = open_issues[0] if open_issues else None
    if not res.problems and not res.fixes:
        if issue:
            world.api(f'issues/{issue["number"]}/comments', '-f', 'body=All clear.')
            world.api(f'issues/{issue["number"]}', '-X', 'PATCH', '-f', 'state=closed')
        return
    body = body_for(res)
    if late:
        body = f'@{world.repo.split("/")[0]} today\'s update is not out.\n\n{body}'
    if not issue:
        world.api('issues', '-f', f'title={TITLE}', '-f', f'body={body}')
    elif issue['body'].replace('\r\n', '\n') != body:
        world.api(f'issues/{issue["number"]}', '-X', 'PATCH', '-f', f'body={body}')
        world.api(f'issues/{issue["number"]}/comments', '-f', f'body={body}')


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--repo', default=os.environ.get('GITHUB_REPOSITORY', 'Fortuan421/Fortuan'))
    p.add_argument('--act', action='store_true')
    a = p.parse_args()
    world = GitHub(a.repo)
    res = look(world)
    # what is ready and still waiting (nothing_waits.py)
    res.problems += nothing_waits.look()
    if a.act:
        act(world, res)
        tell(world, res, any(p.startswith('No update today') for p in res.problems))
    out = body_for(res) if res.problems or res.fixes else 'All clear.'
    print(out)
    if os.environ.get('GITHUB_STEP_SUMMARY'):
        with open(os.environ['GITHUB_STEP_SUMMARY'], 'a') as f:
            f.write(out + '\n')


if __name__ == '__main__':
    main()
