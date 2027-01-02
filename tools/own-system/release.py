#!/usr/bin/env python3
"""The Fortuan OS image of the newest release, made and published without GitHub's own machines (.gitlab/own-system.yml).

  release.py due <folder>         is an image missing? Fetches Fortuan's .deb into the folder and writes due.env there
                                  (TAG, VERSION, SHA). Writes no due.env when there is nothing to make
  release.py put <folder> <tag>   puts the finished files of the folder on that release, the marker last

The marker, Fortuan-OS-MacBook.version, holds "<version> <checksum of the image>". A release is published with the files of
the one before it until its own are there (hand_publish.py), and only the marker tells the two apart: for this script, and
for installed copies (system/usr/lib/fortuan-system/update), which would otherwise download 700 MB and then refuse them."""
import hashlib, os, re, subprocess, sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'native-app'))

REPO = 'Fortuan421/Fortuan'
DEB, IMAGE, MARK = 'Fortuan-Linux.deb', 'Fortuan-OS-MacBook.img.xz', 'Fortuan-OS-MacBook.version'
FILES = (IMAGE, IMAGE + '.sha256', 'Fortuan-OS-MacBook.zip', 'Fortuan-OS-MacBook.zip.sha256')


def version_of(tag):
    m = re.fullmatch(r'fortuan-(\d+(?:\.\d+)+)-build\d+', tag or '')
    return m[1] if m else None


def short(version):
    return re.split(r'[-+~]', version.strip())[0]


def is_there(tag, assets, mark):
    """The release holds its own image, not the one carried over from the release before."""
    return IMAGE in assets and (mark or '').split() == [version_of(tag), assets[IMAGE].get('digest')]


def deb_version(path):
    return short(subprocess.run(['dpkg-deb', '-f', str(path), 'Version'], check=True, capture_output=True, text=True).stdout)


def read_mark(gh, tag, assets):
    return gh.run('release', 'download', tag, '-p', MARK, '-O', '-') if MARK in assets else None


def due(gh, folder):
    tag, assets = gh.release()
    version = version_of(tag)
    if not version:
        raise SystemExit(f'Latest is {tag}, not a release of Fortuan')
    if is_there(tag, assets, read_mark(gh, tag, assets)):
        return print(f'Fortuan OS {version} is out already')
    if DEB not in assets:
        return print(f'{tag} has no {DEB} yet: the Linux build brings it and starts this again')
    deb = folder / 'fortuan.deb'
    gh.run('release', 'download', tag, '-p', DEB, '-O', str(deb), '--clobber')
    if 'sha256:' + hashlib.sha256(deb.read_bytes()).hexdigest() != assets[DEB]['digest']:
        raise SystemExit(f'{DEB} arrived damaged')
    if deb_version(deb) != version:   # carried over as well: this release has no Linux package of its own yet
        return print(f'{tag} still holds the Linux package of {deb_version(deb)}: the Linux build of {version} starts this again')
    sha = gh.api('tags/' + tag, '--jq', '.target_commitish').strip()
    if not re.fullmatch(r'[\w./-]+', sha):
        raise SystemExit(f'Unexpected commit {sha}')
    (folder / 'due.env').write_text(f'TAG={tag}\nVERSION={version}\nSHA={sha}\n')
    print(f'To make: Fortuan OS {version} for {tag}')


def put(gh, folder, tag):
    version = version_of(tag)
    sums = {}
    for name in FILES[::2]:
        sums[name] = subprocess.run(['sha256sum', name], cwd=folder, check=True, capture_output=True, text=True).stdout
        (folder / (name + '.sha256')).write_text(sums[name])
    if deb_version(folder / 'fortuan.deb') != version:
        raise SystemExit(f'The image does not hold Fortuan {version}')
    (folder / MARK).write_text(f'{version} sha256:{sums[IMAGE].split()[0]}\n')
    # a newer build of the same version may have become Latest meanwhile, with the old image: it gets this one as well
    for _ in range(3):
        latest, _assets = gh.release()
        for t in dict.fromkeys((tag, latest)):
            if version_of(t) == version and gh.release(t)[0]:
                for name in (*FILES, MARK):
                    gh.upload(t, folder / name)
        if gh.release()[0] == latest:
            break
    if version_of(latest) != version:
        return print(f'{latest} came out meanwhile: its own image is next')
    assets = gh.release(latest)[1]
    if not is_there(latest, assets, read_mark(gh, latest, assets)):
        raise SystemExit(f'{latest} does not hold the new image. Run again.')
    print(f'Fortuan OS {version} is out, on {latest}')


if __name__ == '__main__':
    from hand_publish import Gh
    what, where, *more = sys.argv[1:]
    try:
        {'due': due, 'put': put}[what](Gh(os.environ.get('RELEASE_REPO', REPO)), Path(where).resolve(), *more)
    except subprocess.CalledProcessError as e:
        sys.exit(e.stderr or str(e))
