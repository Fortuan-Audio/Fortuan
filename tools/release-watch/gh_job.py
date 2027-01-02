#!/usr/bin/env python3
"""Runs the steps of one job of a GitHub workflow on any Linux machine:  gh_job.py native-ci.yml tsan

The checks that stopped when GitHub's builders did (1 January 2027) run on GitLab through this, so each keeps one list
of steps: the one in .github/workflows. Every step runs even when an earlier one failed, and the failed ones are named at
the end. Steps that only set the machine up (uses: ...) are left to .gitlab-ci.yml, and so are the packages."""
import os, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def steps(text, job):
    """[(name, script, env, folder)] of the job's run steps."""
    import yaml
    d = yaml.safe_load(text)
    j = d['jobs'][job]
    base = {**(d.get('env') or {}), **(j.get('env') or {})}
    folder = ((j.get('defaults') or {}).get('run') or {}).get('working-directory', '.')
    out = []
    for i, s in enumerate(j['steps']):
        if 'run' not in s:
            continue
        env = {k: str(v) for k, v in {**base, **(s.get('env') or {})}.items()}
        if '${{' in s['run'] + str(env):
            raise ValueError(f'{job}: step {i + 1} needs a value only GitHub has')
        out.append((s.get('name') or s['run'].split('\n')[0], s['run'], env, s.get('working-directory', folder)))
    return out


def run(todo, root=ROOT):
    bad = []
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        for name, script, env, folder in todo:
            print(f'\n=== {name}', flush=True)
            mine = dict(os.environ, RUNNER_TEMP=tmp, GITHUB_STEP_SUMMARY=os.path.join(tmp, 'summary.md'), **env)
            if subprocess.run(['bash', '-eo', 'pipefail', '-c', script], cwd=root / folder, env=mine).returncode:
                bad.append(name)
    print('\n' + ('FAILED:\n  ' + '\n  '.join(bad) if bad else f'all {len(todo)} steps passed'))
    return 1 if bad else 0


def main(args):
    workflow, job = args
    return run(steps((ROOT / '.github/workflows' / workflow).read_text(encoding='utf-8'), job))


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
