#!/usr/bin/env python3
"""One system's update goes out by itself (Ilja, 1 Jan 2027: a slow Linux or Windows build holds up nobody else).

  publish_system.py --repo Fortuan421/Fortuan --link-repo Audio-lab-DAW/Fortuan421 --system mac|win|linux \\
      --zip Fortuan-Native-mac-universal.zip --version 1.872 --build 2000 --sha <commit> --notes update-notes.txt

Puts the zip on "Older versions", checks that the address installed copies get gives exactly that file, and only then
writes the system's own list (fortuan-native-manifest-<system>.json) on the release "update-lists", where the installed
app looks first (native/app/frame/updater.cpp). A list is never replaced by an older build's."""
import argparse, json, os, shutil, subprocess, sys, tempfile

import sign_manifest

HERE = os.path.dirname(os.path.abspath(__file__))
OLDER, LISTS = 'older-versions', 'update-lists'
ZIP = {'mac': 'mac-universal.zip', 'win': 'windows-x64.zip', 'linux': 'linux-x64.AppImage'}  # the file each system's app updates from
ABOUT = {OLDER: ('Older versions', 'Files for the app itself: its updates, and earlier builds for Help > Revert to Older Version. To install Fortuan, take the release marked Latest.'),
         LISTS: ('Update lists', 'Read by the app itself: the newest build of each system. To install Fortuan, take the release marked Latest.')}


def manifest_name(system):
    return f'fortuan-native-manifest-{system}.json'


class Gh:
    def __init__(self, repo):
        self.repo = repo

    def run(self, *a):
        return subprocess.run(['gh', *a, '-R', self.repo], check=True, capture_output=True, text=True).stdout

    def ensure(self, tag, target):
        """The release of `tag` is there. Two systems may make it at the same moment."""
        try:
            self.run('release', 'view', tag)
        except subprocess.CalledProcessError:
            title, notes = ABOUT[tag]
            try:
                self.run('release', 'create', tag, '--prerelease', '--latest=false', '--target', target, '--title', title, '--notes', notes)
            except subprocess.CalledProcessError:
                self.run('release', 'view', tag)

    def upload(self, tag, path):
        self.run('release', 'upload', tag, path, '--clobber')

    def read(self, tag, name):
        """The file's text, or None when the release does not hold it. Any other failure stops the publishing."""
        if name not in self.run('release', 'view', tag, '--json', 'assets', '--jq', '.assets[].name').split('\n'):
            return None
        return self.run('release', 'download', tag, '-p', name, '-O', '-')

    def fetch(self, url, path):
        subprocess.run(['curl', '-fsSL', '--retry', '5', '--retry-all-errors', '-o', path, url], check=True)


def rank(version, build):
    """What is newer: first the version, then the build, as the app itself sees it (frame/updater.cpp). The build alone
    is not enough: it counts GitLab's runs, and a run for an older version may start later."""
    return tuple(int(x) for x in version.split('.')), int(build)


def publish(gh, a, folder):
    gh.ensure(OLDER, a.sha)
    gh.ensure(LISTS, a.sha)
    name = manifest_name(a.system)
    zipped = os.path.join(folder, f'Fortuan-Native-{a.version}-build{a.build}-{ZIP[a.system]}')
    shutil.copyfile(a.zip, zipped)
    gh.upload(OLDER, zipped)  # also for a build that is not offered: the release of both systems names it
    there = gh.read(LISTS, name)
    there = json.loads(there) if there else None
    if there and rank(there['version'], there['build']) > rank(a.version, a.build):
        print(f'::warning title=Update list::{there["version"]} build {there["build"]} is already out for {a.system}; build {a.build} is not offered')
        return False
    out = os.path.join(folder, name)
    subprocess.run([sys.executable, os.path.join(HERE, 'make_manifest.py'), '--version', a.version, '--build', str(a.build),
                    '--base', f'https://github.com/{a.link_repo}/releases/download/{OLDER}', f'--{a.system}', zipped,
                    '--notes', a.notes, '--out', out], check=True)
    sign_manifest.sign_file(out)
    with open(out, encoding='utf-8') as f:
        m = json.load(f)
    block = m if a.system == 'mac' else m[a.system]
    # the address must give exactly this file, as an installed copy fetches it, before a copy hears of the build
    got = os.path.join(folder, 'fetched')
    gh.fetch(block['url'], got)
    with open(got, 'rb') as f, open(zipped, 'rb') as g:
        if f.read() != g.read():
            sys.exit(f'{block["url"]} does not give the file that was uploaded')
    gh.upload(LISTS, out)
    print(f'{a.system}: Fortuan {a.version} build {a.build} is out')
    return True


def args(argv=None):
    a = argparse.ArgumentParser()
    for k in ('repo', 'link-repo', 'zip', 'version', 'sha', 'notes'):
        a.add_argument('--' + k, required=True)
    a.add_argument('--system', required=True, choices=list(ZIP))
    a.add_argument('--build', required=True, type=int)
    return a.parse_args(argv)


if __name__ == '__main__':
    a = args()
    with tempfile.TemporaryDirectory() as tmp:
        publish(Gh(a.repo), a, tmp)
