#!/usr/bin/env python3
"""Is every watcher still watching? (2 January 2027: the bug watch ran on GitHub, GitHub stopped starting jobs on
1 January, and nothing said that it had gone quiet.)

A watcher counts only when its GitLab job passed lately, not because something started it. One line for each that is
silent. nothing_waits.py asks this too. A new watcher gets its line in WATCHERS."""
import json, sys, urllib.request
from datetime import datetime, timedelta, timezone

GITLAB = 'https://gitlab.com/api/v4/projects/90964595'
WATCHERS = {   # job name: (hours it may be quiet, what is not looked at meanwhile, how to start it: SYSTEM=)
    'tests': (48, 'the whole test suite', 'tests'),
    'bugs': (72, 'random clicks and pictures (bug watch)', 'bugs'),
    'installed': (48, 'whether the released app starts', 'installed'),
}


def silent(passed, now):
    """passed: {job name: when it last passed}."""
    out = []
    for name, (hours, what, system) in WATCHERS.items():
        at = passed.get(name)
        if at and now - at <= timedelta(hours=hours):
            continue
        since = f'since {at:%d %b %H:%M} UTC' if at else 'in the runs looked at'
        out.append(f'Nobody checked {what}: no "{name}" job passed {since}. Start a GitLab run with SYSTEM={system} and repair what fails.')
    return out


def get(url):
    with urllib.request.urlopen(url, timeout=60) as r:
        return json.load(r)


def look():
    passed = {}
    for name in WATCHERS:   # newest first; the jobs list covers every run, whatever started it
        for page in (1, 2, 3):
            jobs = get(f'{GITLAB}/jobs?scope[]=success&per_page=100&page={page}')
            hit = next((j for j in jobs if j['name'] == name), None)
            if hit:
                passed[name] = datetime.fromisoformat(hit['finished_at'].replace('Z', '+00:00'))
            if hit or len(jobs) < 100:
                break
    return silent(passed, datetime.now(timezone.utc))


if __name__ == '__main__':
    lines = look()
    print('\n'.join(lines) or 'Every watcher passed lately.')
    sys.exit(1 if lines else 0)
