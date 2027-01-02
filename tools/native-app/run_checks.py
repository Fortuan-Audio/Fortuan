#!/usr/bin/env python3
"""Runs the app's whole Linux test suite side by side, on any machine.

  run_checks.py [-j N] [--only WORD] [--list]

The tests are the steps of the linux job in .github/workflows/native-ui.yml, so there is one list and a new test is one
new step there. They need the program built first (.gitlab-ci.yml, job "tests"). Every step runs even when another one
failed; the failed ones are named at the end, with all they said in checks/<number>.log."""
import argparse, concurrent.futures, os, re, subprocess, sys, tempfile, time

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
NOT_TESTS = ('Tools', 'Build')
FIRST = ('Arrangement (stage 6)',)   # makes the song the others open
ALONE = ('Press again to close', 'Energy saver', 'Benchmark B1', 'After Stop', 'Crash reports', 'Measure DAC',
         'A million live notes')     # they measure time: nothing may run beside them
AFTER = {'Decode IAMF exports': 'Files, export, recording'}   # reads what the other one wrote


def read(text):
    """[[kind, name, script, env]] in the order of the file."""
    import yaml
    out = []
    for step in yaml.safe_load(text)['jobs']['linux']['steps']:
        name, script = step.get('name', ''), step.get('run')
        if not script or name in NOT_TESTS:
            continue
        kind = 'first' if name.startswith(FIRST) else 'alone' if name.startswith(ALONE) else 'side'
        env = {k: str(v) for k, v in (step.get('env') or {}).items()}
        head = next((h for a, h in AFTER.items() if name.startswith(a)), None)
        before = next((g for g in out if head and g[1].startswith(head)), None)
        if before:
            before[1] += ' + ' + name
            before[2] += '\n' + script
            before[3].update(env)
        else:
            out.append([kind, name, script, env])
    return out


def run(group, number, logs):
    _, _, script, env = group
    start = time.time()
    # a folder for passing files of its own: a test that looks for forgotten ones must not find a neighbour's
    with open(os.path.join(logs, f'{number}.log'), 'wb') as out, tempfile.TemporaryDirectory(prefix='check-', ignore_cleanup_errors=True) as own:
        try:
            code = subprocess.run(['bash', '-eo', 'pipefail', '-c', script], cwd=ROOT, stdout=out, stderr=subprocess.STDOUT,
                                  stdin=subprocess.DEVNULL, timeout=3600,
                                  env=dict(os.environ, TMPDIR=own, GITHUB_STEP_SUMMARY=os.path.join(logs, f'{number}.md'), **env)).returncode
        except subprocess.TimeoutExpired:
            code = 'no end after an hour'
    return number, code, time.time() - start


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-j', type=int, default=os.cpu_count() or 2)
    ap.add_argument('--only', help='only tests whose name holds this (the first one runs too)')
    ap.add_argument('--list', action='store_true')
    a = ap.parse_args()
    with open(os.path.join(ROOT, '.github', 'workflows', 'native-ui.yml'), encoding='utf-8') as f:
        groups = read(f.read())
    if a.only:
        groups = [g for g in groups if g[0] == 'first' or a.only.lower() in g[1].lower()]
    if a.list:
        print('\n'.join(f'{kind:5} {name}' for kind, name, _, _ in groups))
        return 0
    logs = os.path.join(ROOT, 'checks')
    os.makedirs(logs, exist_ok=True)
    os.makedirs(os.path.join(ROOT, 'nui-out'), exist_ok=True)   # the tests write here
    os.environ.setdefault('RUNNER_TEMP', tempfile.gettempdir())
    os.environ.setdefault('GITHUB_RUN_NUMBER', '1')
    os.environ.setdefault('GITHUB_REPOSITORY', 'Fortuan421/Fortuan')
    failed, times = [], []

    def show(result):
        number, code, secs = result
        name = groups[number][1]
        times.append((secs, name))
        print(f'{"FAILED" if code else "ok    "} {secs:5.0f} s  {name}', flush=True)
        if code:
            failed.append(name)
            with open(os.path.join(logs, f'{number}.log'), encoding='utf-8', errors='replace') as f:
                said = f.read().strip().split('\n')
            marked = [x for x in said if re.search(r'FAIL|Error|error:|assert', x)][:20]
            print('\n'.join('    ' + x[:300] for x in marked + ['...'] + said[-25:]), f'\n    ({code}; checks/{number}.log)', flush=True)

    todo = {kind: [(g, n, logs) for n, g in enumerate(groups) if g[0] == kind] for kind in ('first', 'side', 'alone')}
    for job in todo['first']:
        show(run(*job))
    with concurrent.futures.ThreadPoolExecutor(a.j) as pool:
        for job in concurrent.futures.as_completed([pool.submit(run, *job) for job in todo['side']]):
            show(job.result())
    for job in todo['alone']:
        show(run(*job))
    print('Slowest: ' + ', '.join(f'{n.split(" (")[0][:40]} {s:.0f} s' for s, n in sorted(times, reverse=True)[:8]))
    print(f'{len(failed)} of {len(groups)} failed: ' + '; '.join(failed) if failed else f'all {len(groups)} passed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
