#!/usr/bin/env python3
"""No attribution lines in commit messages (CLAUDE.md, the owner's request). Nine commits on 1 and 2 January 2027
carried them, so the rule is now checked: every commit the branch adds to origin/main. Takes a second.

  python3 tools/checks/check_commit_messages.py [folder]"""
import os, re, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
BAD = re.compile(r'^(Co-Authored-By:|Claude-Session:|.*Generated with \[Claude)', re.I | re.M)


def check(root):
    r = subprocess.run(['git', '-C', root, 'log', '--format=%x00%h %B', 'origin/main..HEAD'], capture_output=True, text=True)
    if r.returncode:   # no origin/main here, so nothing to compare with
        return []
    return [f'{m.split()[0]}: remove the attribution line from this commit message (git commit --amend or rebase)'
            for m in r.stdout.split('\0')[1:] if BAD.search(m)]


if __name__ == '__main__':
    found = check(sys.argv[1] if len(sys.argv) > 1 else ROOT)
    print('\n'.join(found))
    sys.exit(1 if found else 0)
