#!/usr/bin/env python3
"""GitLab refuses the whole run, releases too, when a job needs one of a later stage (2 January 2027: "installed" needed
publish-linux and no release run could start). Takes a second; reads the two CI files as text.

  python3 tools/checks/check_ci_needs.py [folder]"""
import os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
FILES = ['.gitlab-ci.yml', '.gitlab/own-system.yml']
STAGES = ['.pre', 'build', 'test', 'deploy', '.post']   # GitLab's own; a job without one is in test


def jobs(text):
    out = {}
    for block in re.split(r'^(?=\S)', text, flags=re.M):
        name = re.match(r'([\w.-]+):\s*$', block.split('\n', 1)[0])
        if not name:
            continue
        needs = re.search(r'^  needs:(.*(?:\n    .*)*)', block, re.M)
        names = []
        if needs:
            names = re.findall(r'job: *([\w.-]+)', needs[1]) or re.findall(r'[\w.-]+', needs[1])
        stage, base = re.search(r'^  stage: *(\S+)', block, re.M), re.search(r'^  extends: *(\S+)', block, re.M)
        out[name[1]] = (stage and stage[1], base and base[1], names)
    return out


def check(texts):
    all_jobs = {k: v for t in texts for k, v in jobs(t).items()}

    def rank(name):
        stage, base, _ = all_jobs[name]
        return rank(base) if not stage and base in all_jobs else STAGES.index(stage or 'test') if (stage or 'test') in STAGES else 2

    return [f'.gitlab-ci.yml: "{name}" needs "{n}" of a later stage, so GitLab starts no run at all: give "{name}" that stage'
            for name, (_, _, needs) in all_jobs.items() for n in needs if n in all_jobs and rank(n) > rank(name)]


if __name__ == '__main__':
    root = sys.argv[1] if len(sys.argv) > 1 else ROOT
    found = check([open(os.path.join(root, f), encoding='utf-8').read() for f in FILES if os.path.exists(os.path.join(root, f))])
    print('\n'.join(found))
    sys.exit(1 if found else 0)
