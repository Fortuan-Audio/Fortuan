#!/usr/bin/env python3
"""A change to the app says what got better (Ilja, 2 January 2027: check that results really got better).

A branch that changes the app (native/, tests apart) carries one line in a commit message:
    Better: <what>, <before> -> <after>      measured or seen the same way both times
    Same: <why nothing a person notices changes>      for tidying up
Takes a second.

  python3 tools/checks/check_better.py [folder]"""
import os, re, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
SAID = re.compile(r'^(Better: .*\S.*(->|→).*\S|Same: .{10,})', re.M)


def app(path):
    return path.startswith('native/') and '/tests/' not in path and not path.endswith('.md')


def git(root, *a):
    return subprocess.run(['git', '-C', root, *a], capture_output=True, text=True)


def check(root):
    files = git(root, 'log', '--no-merges', '--name-only', '--format=', 'origin/main..HEAD')
    if files.returncode or not any(app(p) for p in files.stdout.split('\n')):   # no origin/main here, or the app is untouched
        return []
    if SAID.search(git(root, 'log', '--format=%B', 'origin/main..HEAD').stdout):
        return []
    return ['The app changed and no commit says what got better. Add one line to a commit message: '
            '"Better: <what>, <before> -> <after>", or "Same: <why nobody notices a difference>".']


if __name__ == '__main__':
    found = check(sys.argv[1] if len(sys.argv) > 1 else ROOT)
    print('\n'.join(found))
    sys.exit(1 if found else 0)
