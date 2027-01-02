#!/usr/bin/env python3
"""Is anything ready still waiting? (Ilja, 2 Jan 2027: what is ready is released at once.)

Four things are looked for, each one a line:
- a check that fails or has not looked for too long (conductor.py);
- a system (Mac, Windows, Linux) that GitLab built half an hour ago or more, with a higher build than people can get;
- a build that failed, ran out of time or lost its minutes to setting up, also in a run GitLab calls passed (build_times.py);
- work in an open pull request nobody has touched for hours (a draft counts: "waits for a builder" is still waiting).

watch.py runs this too. Alone:  python3 tools/release-watch/nothing_waits.py
Exit 1 when something waits."""
import json, subprocess, sys, urllib.request

import build_times
import conductor
from datetime import datetime, timedelta, timezone

REPO = 'Fortuan421/Fortuan'
GITLAB = 'https://gitlab.com/api/v4/projects/90964595'   # the number: the name with %2F answers 404
SYSTEMS = {'mac': 'mac', 'windows': 'win', 'linux': 'linux'}
BUILT_FOR = timedelta(minutes=30)
READY_FOR, DRAFT_FOR = timedelta(hours=3), timedelta(hours=12)


def when(text):
    return datetime.fromisoformat(text.replace('Z', '+00:00'))


def unpublished(jobs, published, now):
    """jobs: (system, build, finished, ref). The newest build of each system that is not out."""
    newest = {}
    for system, build, finished, ref in jobs:
        if build > published.get(system, 0) and now - when(finished) >= BUILT_FOR and build > newest.get(system, (0,))[0]:
            newest[system] = (build, ref)
    return [f'{s}: build {b} ({ref}) passed on GitLab and is not released (out: {published.get(s, 0)})'
            for s, (b, ref) in sorted(newest.items())]


def idle(pulls, now):
    ready = [p['number'] for p in pulls if not p['draft'] and now - when(p['updated_at']) >= READY_FOR]
    draft = [p['number'] for p in pulls if p['draft'] and now - when(p['updated_at']) >= DRAFT_FOR]
    out = []
    for label, found, hours in (('ready', ready, 3), ('draft', draft, 12)):
        if found:
            out.append(f'{len(found)} {label} pull request(s) untouched for {hours} hours or more: '
                       + ', '.join(f'#{n}' for n in sorted(found)))
    return out


def gh(path):
    return json.loads(subprocess.run(['gh', 'api', f'repos/{REPO}/{path}'], check=True, capture_output=True, text=True).stdout)


def get(url):
    with urllib.request.urlopen(url, timeout=60) as r:
        return json.load(r)


def asset(a):
    return json.loads(subprocess.run(['gh', 'api', f'repos/{REPO}/releases/assets/{a["id"]}', '-H',
                                      'Accept: application/octet-stream'], check=True, capture_output=True, text=True).stdout)


def published_builds():
    """The highest build each system can really get, and the Latest build. A system missing from the Latest release's
    list is not out there: it still has what an older release, or its own list, offers.
    Returns those builds, the Latest build, the version of each system's build and the Latest version."""
    rel = gh('releases/latest')
    latest = int(rel['tag_name'].rsplit('build', 1)[1])
    out = {'mac': 0, 'win': 0, 'linux': latest if any(a['name'] == 'Fortuan-Linux.AppImage' for a in rel['assets']) else 0}
    newest = rel['tag_name'].split('-')[1]
    versions = {'linux': newest} if out['linux'] else {}
    for r in [rel] + gh('releases?per_page=10'):
        if out['mac'] and out['win']:
            break
        for a in r['assets'] if r['tag_name'].startswith('fortuan-') else []:
            if a['name'] == 'fortuan-native-manifest.json':
                m = asset(a)
                for system, key in (('mac', 'url'), ('win', 'win')):
                    if key in m and not out[system]:
                        out[system], versions[system] = m['build'], m['version']
    try:
        assets = gh('releases/tags/update-lists')['assets']
    except subprocess.CalledProcessError as e:
        if 'Not Found' not in e.stderr:
            raise
        return out, latest, versions, newest
    for a in assets:
        system = a['name'].rsplit('-', 1)[-1].removesuffix('.json')
        if system in out:
            m = asset(a)
            if m['build'] > out[system]:
                out[system], versions[system] = m['build'], m['version']
    return out, latest, versions, newest


def behind(published, latest, versions, newest):
    """A system left out of the newest release is waiting too, whether its build failed or has not run. A newer build
    of the version people already have is not: publish_system leaves it, as it would only download the same app."""
    return [f'{s}: people get build {b}, the newest release is build {latest}: build it and publish it'
            for s, b in sorted(published.items()) if b < latest and versions.get(s) != newest]


def builds(now):
    published, latest, versions, newest = published_builds()
    return unpublished(list(gitlab_jobs()), published, now) + behind(published, latest, versions, newest)


def gitlab_jobs():
    for p in get(f'{GITLAB}/pipelines?per_page=30'):
        jobs = get(f'{GITLAB}/pipelines/{p["id"]}/jobs?per_page=100')
        publishes = [(j['name'], j.get('status')) for j in jobs if j['name'].startswith('publish-')]
        for j in jobs:
            # a run that cannot publish a system (a test app) leaves nothing of it waiting
            # and one whose publish job passed is dealt with, also when it left a same-version build alone
            if j['name'] not in SYSTEMS or j['status'] != 'success':
                continue
            states = [state for name, state in publishes if name.startswith('publish-' + j['name'].split('-')[0])]
            if states and 'success' not in states:
                yield SYSTEMS[j['name']], 2000 + p['iid'], j['finished_at'], p['ref']


def look():
    now, out = datetime.now(timezone.utc), []
    # each half on its own: one source that does not answer must not hide the other
    for name, half in (('builds', lambda: builds(now)),
                       ('build times', build_times.look),
                       ('checks', conductor.look),
                       ('pull requests', lambda: idle(gh('pulls?state=open&per_page=100'), now))):
        try:
            out += half()
        except Exception as e:  # noqa: BLE001 - a check that cannot look says so, it never says all clear
            out.append(f'Could not check waiting {name}: {e}')
    return out


if __name__ == '__main__':
    lines = look()
    print('\n'.join(lines) or 'Nothing waits.')
    sys.exit(1 if lines else 0)
