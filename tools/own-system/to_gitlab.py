#!/usr/bin/env python3
"""Fortuan OS on GitLab too: the image and a small list in the shape of GitHub's "latest release", which the system's
update asks beside GitHub (system/usr/lib/fortuan-system/update).   to_gitlab.py out TAG VERSION   (in GitLab CI)"""
import hashlib, json, os, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'native-app'))
import gitlab_mirror
import publish_system as ps

IMAGE = 'Fortuan-OS-MacBook.img.xz'
LIST = 'fortuan-os-release.json'


def listing(image, url, tag):
    h = hashlib.sha256()
    with open(image, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return {'tag_name': tag, 'assets': [{'name': IMAGE, 'size': os.path.getsize(image), 'digest': 'sha256:' + h.hexdigest(),
                                         'browser_download_url': url}]}


def main(folder, tag, version, registry, token, upload=gitlab_mirror.upload, current=gitlab_mirror.current):
    latest = f'{registry}/updates/latest/{LIST}'
    there = current(latest)
    old = there and there['tag_name'].split('-')[1]
    if old and ps.rank(old, 0) > ps.rank(version, 0):
        return print(f'{old} is on GitLab already')
    image = Path(folder) / IMAGE
    url = f'{registry}/fortuan-os/{version}/{IMAGE}'
    upload(url, image, token)
    part = Path(folder) / LIST
    part.write_text(json.dumps(listing(image, url, tag)), encoding='utf-8')
    upload(latest, part, token)  # last: the list names only a file that is there
    print(f'Fortuan OS {version} is on GitLab')


if __name__ == '__main__':
    project = f'{os.environ["CI_API_V4_URL"]}/projects/{os.environ["CI_PROJECT_ID"]}'
    main(*sys.argv[1:4], f'{project}/packages/generic', os.environ['CI_JOB_TOKEN'])
