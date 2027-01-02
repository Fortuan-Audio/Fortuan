#!/usr/bin/env python3
"""May a system publish? The long Linux test suite holds nobody back while it runs, but a red one stops the next
publishing of every system (1 Jan 2027).

  linux_gate.py --repo Fortuan421/Fortuan --run <run id>

This run's own Linux job decides when it has finished; else the newest finished Linux job of an earlier run on main.
Cancelled jobs and jobs for which GitHub found no machine (no step ran) say nothing. Ends with 1 when red."""
import argparse, json, subprocess, sys


def verdict(jobs):
    """'success', 'failure' or None: what the Linux job of one run says."""
    for j in jobs:
        if j['name'] == 'linux' and j['conclusion'] in ('success', 'failure', 'timed_out') and j.get('steps'):
            return 'success' if j['conclusion'] == 'success' else 'failure'
    return None


def decide(world, run_id):
    """(may publish, the run that decided or None)"""
    own = verdict(world.jobs(run_id))
    if own:
        return own == 'success', run_id
    runs = world.runs()
    number = world.number(run_id)
    for r in sorted(runs, key=lambda r: r['run_number'], reverse=True):
        if r['run_number'] >= number or r['event'] == 'pull_request':
            continue
        said = verdict(world.jobs(r['id']))
        if said:
            return said == 'success', r['id']
    return True, None


class GitHub:
    def __init__(self, repo):
        self.repo = repo

    def api(self, path):
        return json.loads(subprocess.run(['gh', 'api', f'repos/{self.repo}/{path}'], check=True, capture_output=True, text=True).stdout)

    def jobs(self, run):
        return self.api(f'actions/runs/{run}/jobs?per_page=100')['jobs']

    def number(self, run):
        return self.api(f'actions/runs/{run}')['run_number']

    def runs(self):
        return self.api('actions/workflows/native-ui.yml/runs?branch=main&per_page=50')['workflow_runs']


if __name__ == '__main__':
    a = argparse.ArgumentParser()
    a.add_argument('--repo', required=True)
    a.add_argument('--run', required=True, type=int)
    a = a.parse_args()
    ok, by = decide(GitHub(a.repo), a.run)
    if not ok:
        print(f'::error title=Linux tests are red::run {by} failed the Linux suite, so nothing is published. Fix it, or start the build '
              'with "ignore_linux"; once this run\'s own Linux job is green, "Re-run failed jobs" publishes it.')
        sys.exit(1)
    print('Linux suite: ' + (f'green in run {by}' if by else 'no finished run to go by'))
