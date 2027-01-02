#!/usr/bin/env python3
"""Starts a release by itself when main holds a version people cannot get yet, then numbers main for the next one.

GitLab's schedule on main runs this (job release-start in .gitlab-ci.yml). It needs no AI and no key of its own: the
build is started with the job's token, the number is written with RELEASE_GITHUB_TOKEN. Until 2 January 2027 nothing
started a build from main, and 1.880 waited for somebody to notice.

  python3 tools/release-watch/release_start.py --dry-run     say what it would do"""
import base64, json, os, re, sys, urllib.error, urllib.parse, urllib.request
from datetime import datetime, timedelta, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/native-app'))
from is_out import is_out  # noqa: E402

API = os.environ.get('CI_API_V4_URL', 'https://gitlab.com/api/v4')
PROJECT = f'{API}/projects/{os.environ.get("CI_PROJECT_ID", "90964595")}'
VERSION_FILE = 'native/app/res/daw-version.txt'
FILE_URL = f'https://api.github.com/repos/Fortuan421/Fortuan/contents/{VERSION_FILE}'
BUSY = ('created', 'waiting_for_resource', 'preparing', 'pending', 'running')
PAUSE = timedelta(hours=1)


def decide(version, notes, out, pipelines, head, now):
    """(start a build?, number main for the next version?, why). pipelines: GitLab's on main, newest first."""
    if out:
        return False, True, f'{version} is out on Mac, Windows and Linux'
    if not re.search(rf'^v{re.escape(version)} ', notes, re.M):
        return False, False, f'no news yet for {version}'
    releases = [p for p in pipelines if p['source'] != 'schedule']   # the schedule's own runs build nothing
    if any(p['status'] in BUSY for p in releases):
        return False, False, 'a release build is running'
    if releases and releases[0]['sha'] == head:
        return False, False, 'this commit was built already; a new commit starts the next try'
    if releases and now - datetime.fromisoformat(releases[0]['created_at'].replace('Z', '+00:00')) < PAUSE:
        return False, False, 'the last build is less than an hour old'
    return True, True, f'{version} is not out yet'


def following(version):
    major, minor = version.split('.')
    return f'{major}.{int(minor) + 1:0{len(minor)}d}'


def call(url, data=None, headers={}, method=None):
    with urllib.request.urlopen(urllib.request.Request(url, data=data, headers=headers, method=method), timeout=60) as r:
        return json.loads(r.read())


def number_next(version, token):
    """Main moves to the next number, so that what is merged from now on is news of the next version."""
    headers = {'Authorization': f'Bearer {token}', 'Accept': 'application/vnd.github+json'}
    got = call(FILE_URL + '?ref=main', headers=headers)
    if base64.b64decode(got['content']).decode().strip() != version:
        return 'main has its next number already'
    new = following(version)
    who = {'name': 'Fortuan421', 'email': '360039460+Fortuan421@users.noreply.github.com'}
    body = {'message': f'Version {new} [skip ci]\n\nSame: only the number for what is merged after {version}.',
            'content': base64.b64encode(f'{new}\n'.encode()).decode(), 'sha': got['sha'], 'branch': 'main',
            'author': who, 'committer': who}
    call(FILE_URL, json.dumps(body).encode(), headers, 'PUT')
    return f'main is numbered {new}'


def main(args):
    version = (ROOT / VERSION_FILE).read_text().split()[0]
    notes = (ROOT / 'native/app/res/update-notes.txt').read_text(encoding='utf-8')
    out = all(is_out(system, version) for system in ('mac', 'win', 'linux'))
    pipelines = call(f'{PROJECT}/pipelines?ref=main&per_page=30')
    head = os.environ.get('CI_COMMIT_SHA') or call(f'{PROJECT}/repository/branches/main')['commit']['id']
    start, renumber, why = decide(version, notes, out, pipelines, head, datetime.now(timezone.utc))
    print(why)
    if '--dry-run' in args:
        print(f'start: {start}, number next: {renumber}')
        return 0
    if start:
        form = urllib.parse.urlencode({'token': os.environ['CI_JOB_TOKEN'], 'ref': 'main'}).encode()
        print('started', call(f'{PROJECT}/trigger/pipeline', form)['web_url'])
    if renumber:
        try:
            print(number_next(version, os.environ['RELEASE_GITHUB_TOKEN']))
        except (KeyError, urllib.error.URLError) as e:   # the build matters more than the number
            print(f'main was not numbered: {e}')
            return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
