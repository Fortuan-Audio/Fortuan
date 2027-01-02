#!/usr/bin/env python3
"""Puts a system's build and its update list in this GitLab project's package registry as well, so installed copies still
hear of it when GitHub is down, locked or behind (updater.cpp asks both). Runs in the publish jobs, before GitHub.

  gitlab_mirror.py --system mac|win|linux --version 1.880 --build 2050 --notes update-notes.txt --zip FILE [MORE FILES]

Uses only the job's own CI_JOB_TOKEN. An older build never replaces a newer list."""
import argparse, json, os, subprocess, sys, tempfile, urllib.error, urllib.request
from pathlib import Path

import publish_system as ps
import sign_manifest

HERE = Path(__file__).resolve().parent


def upload(url, path, token):
    # curl streams the file; -f: a refusal is an error
    subprocess.run(['curl', '-fsS', '--retry', '5', '--retry-all-errors', '-H', f'JOB-TOKEN: {token}', '-T', str(path), url],
                   check=True, stdout=subprocess.DEVNULL)


def current(url):
    try:
        with urllib.request.urlopen(url, timeout=60) as r:
            return json.load(r)
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return None
        raise


def mirror(a, registry, token, upload=upload, current=current):
    name = ps.manifest_name(a.system)
    latest = f'{registry}/updates/latest/{name}'
    there = current(latest)
    if there and ps.rank(there['version'], there['build']) > ps.rank(a.version, a.build):
        print(f'{there["version"]} build {there["build"]} is on GitLab already; build {a.build} is not offered there')
        return False
    base = f'{registry}/fortuan/{a.version}.{a.build}'
    for f in [a.zip, *a.more]:
        upload(f'{base}/{Path(f).name}', f, token)
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, name)
        subprocess.run([sys.executable, str(HERE / 'make_manifest.py'), '--version', a.version, '--build', str(a.build),
                        '--base', base, f'--{a.system}', a.zip, '--notes', a.notes, '--out', out], check=True)
        sign_manifest.sign_file(out)
        upload(latest, out, token)  # last: the list names only files that are there
    print(f'{a.system}: Fortuan {a.version} build {a.build} is on GitLab')
    return True


def args(argv=None):
    a = argparse.ArgumentParser()
    for k in ('version', 'notes', 'zip'):
        a.add_argument('--' + k, required=True)
    a.add_argument('--system', required=True, choices=list(ps.ZIP))
    a.add_argument('--build', required=True, type=int)
    a.add_argument('more', nargs='*')
    return a.parse_args(argv)


if __name__ == '__main__':
    project = f'{os.environ["CI_API_V4_URL"]}/projects/{os.environ["CI_PROJECT_ID"]}'
    mirror(args(), f'{project}/packages/generic', os.environ['CI_JOB_TOKEN'])
