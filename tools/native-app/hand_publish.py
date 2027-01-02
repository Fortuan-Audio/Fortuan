#!/usr/bin/env python3
"""Publish local builds, one system at a time. Leave off --publish to check the plan.
Run one publisher at a time. Repeat the same command after an interruption.
"""
import argparse, hashlib, json, re, shutil, struct, subprocess, sys, tempfile, zipfile
from pathlib import Path
from urllib.request import urlopen

sys.dont_write_bytecode = True
import fill_lines
import publish_system as ps
import sign_manifest
from keep_older import MANIFEST, sha
from release_page import RENAME

PKG, SETUP = 'Fortuan-macOS.pkg', 'Fortuan-Windows-Setup.exe'
LINUX = 'Fortuan-Native-linux-x64.'
SERVER = 'https://downloads.fortuan421.com/latest/' + MANIFEST
SYSTEMS = {'mac': 'Mac', 'win': 'Windows'}


def args(argv=None):
    p = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    for k in ('version', 'sha', 'notes'):
        p.add_argument('--' + k, required=True, type=str.strip)   # Windows line ends in build-info.txt
    p.add_argument('--build', type=int, required=True)
    p.add_argument('--repo', default='Fortuan421/Fortuan')
    p.add_argument('--link-repo', default='Audio-lab-DAW/Fortuan421')
    for k in ('mac-zip', 'mac-pkg', 'win-zip', 'win-setup', 'linux'):
        p.add_argument('--' + k, type=Path)
    p.add_argument('--publish', action='store_true')
    p.add_argument('--server', metavar='USER@HOST')
    return p.parse_args(argv)


def universal(path):
    # fat_header and fat_arch (or fat_arch_64). ditto also writes AppleDouble resource forks.
    found = False
    with zipfile.ZipFile(path) as z:
        for item in z.infolist():
            name = item.filename
            if item.is_dir() or name.startswith('__MACOSX/') or Path(name).name.startswith('._'):
                continue
            with z.open(item) as f:
                magic = int.from_bytes(f.read(4), 'big')
                order = '<' if magic in (0xbebafeca, 0xbfbafeca) else '>'
                if magic in (0xcafebabe, 0xcafebabf, 0xbebafeca, 0xbfbafeca):
                    count, = struct.unpack(order + 'I', f.read(4))
                    arch = struct.Struct(order + ('5I' if magic in (0xcafebabe, 0xbebafeca) else 'IIQQII'))
                    if 2 <= count <= 64:
                        cpus = {arch.unpack(f.read(arch.size))[0] for _ in range(count)}
                        if {0x1000007, 0x100000c} <= cpus:
                            found = True
                            continue
                elif '/Contents/MacOS/' not in '/' + name and magic not in (
                        0xcffaedfe, 0xcefaedfe, 0xfeedfacf, 0xfeedface):
                    continue
                raise ValueError(f'{name} needs both arm64 and x86_64')
    if not found:
        raise ValueError(f'{path} has no universal Mach-O executable')


class Gh(ps.Gh):
    def api(self, path, *options):
        return subprocess.run(['gh', 'api', f'repos/{self.repo}/releases/{path}', *options],
                              check=True, capture_output=True, text=True).stdout

    def release(self, tag=None):
        try:
            r = json.loads(self.api('tags/' + tag if tag else 'latest'))
        except subprocess.CalledProcessError as e:
            if 'HTTP 404' in e.stderr:
                return None, {}
            raise
        return r['tag_name'], {x['name']: x for x in r['assets'] if x['state'] == 'uploaded'}

    def rename(self, asset, name):
        self.api(f'assets/{asset["id"]}', '-X', 'PATCH', '-f', 'name=' + name)

    def upload(self, tag, path):
        # gh --clobber deletes first. Stage new bytes, then keep the old asset under its own id.
        path = Path(path)
        name, digest = path.name, sha(path)
        assets = self.release(tag)[1]
        old = assets.get(name)
        if old and old.get('digest') == 'sha256:' + digest:
            return
        if tag == ps.OLDER and old:
            raise ValueError(f'{name} already exists with a different or unknown checksum')
        stage = 'pending-' + digest + '-' + name
        if stage not in assets:
            if not old:
                self.run('release', 'upload', tag, str(path))
                return
            staged = path.with_name(stage)
            shutil.copyfile(path, staged)
            self.run('release', 'upload', tag, str(staged))
            assets = self.release(tag)[1]
        new = assets[stage]
        if new.get('digest') != 'sha256:' + digest:
            raise ValueError(f'Check upload of {stage}')
        try:
            if old:
                self.rename(old, f'previous-{old["id"]}-{name}')
            self.rename(new, name)
        except (Exception, KeyboardInterrupt):
            if old and name not in self.release(tag)[1]:
                self.rename(old, name)
            raise

    def open(self, url):
        return urlopen(url, timeout=60)


def verify(gh, block):
    url = block['url']
    print('Fetch and check size and SHA-256:', url)
    if not re.fullmatch(r'https://github.com/[\w.-]+/[\w.-]+/releases/download/[\w./-]+', url):
        raise ValueError(f'Unexpected download address: {url}')
    h, size = hashlib.sha256(), 0
    with gh.open(url) as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
            size += len(chunk)
    if not size or size != block['size'] or h.hexdigest() != block['sha256']:
        raise ValueError(f'{url} differs from its update list')


def carry_names(assets):
    return {n for n in assets if not n.startswith(('previous-', 'pending-'))} - {'install.sh', 'install.ps1'}


def install_scripts(gh, repo, tag, folder):
    assets = gh.release(tag)[1]
    mac = json.loads(gh.read(tag, MANIFEST))
    if 'url' not in mac:
        return set()
    url = re.sub(r'^https://github\.com/[^/]+/[^/]+/', f'https://github.com/{repo}/', mac['url'])
    if not re.fullmatch(r'https://github\.com/[\w./-]+', url):
        raise ValueError(f'Unexpected download address: {url}')
    mac_zip = fill_lines.SUMS['SUM_MAC']
    sums = {mac_zip: mac['sha256']}
    for name in (set(fill_lines.SUMS.values()) & assets.keys()) - {mac_zip}:
        digest = assets[name].get('digest') or ''
        if re.fullmatch(r'sha256:[0-9a-f]{64}', digest):
            sums[name] = digest[7:]
        else:
            path = folder / ('check-' + name)
            gh.run('release', 'download', tag, '-p', name, '-O', str(path))
            sums[name] = sha(path)
    scripts = set()
    for src, needs in (('install.sh', mac_zip), ('windows/install.ps1', SETUP)):
        if needs not in sums:
            continue
        template = Path(fill_lines.HERE) / src
        dest = folder / template.name
        dest.write_text(fill_lines.fill(template.read_text(encoding='utf-8'), repo, tag, sums, url), encoding='utf-8')
        gh.upload(tag, dest)
        scripts.add(dest.name)
    return scripts


def publish(gh, a):
    tag = f'fortuan-{a.version}-build{a.build}'
    print('Publish' if a.publish else 'Dry run, no writes:', a.repo, tag, a.sha)
    errors = []
    if a.build <= 1899:
        errors.append('--build must be above 1899')
    if not re.fullmatch(r'\d+(\.\d+)+', a.version):
        errors.append(f'--version needs dotted numbers: {a.version}')
    if a.server and not re.fullmatch(r'[\w.][\w.-]*@[\w.:-]+', a.server):
        errors.append('--server needs user@host')
    zips = {s: getattr(a, s + '_zip') for s in SYSTEMS if getattr(a, s + '_zip')}
    files = {n: p for n, p in ((PKG, a.mac_pkg), (SETUP, a.win_setup)) if p}
    if a.linux:
        packages = sorted(a.linux.glob(LINUX + '*'))
        if not packages:
            errors.append(f'No {LINUX}* files in {a.linux}')
        for p in packages:
            short = p.name.replace(LINUX, 'Fortuan-Linux.')
            files[short if short in RENAME else p.name] = p
    if not files and not zips:
        errors.append('Give a zip, installer or Linux packages')
    for name, path in {'notes': Path(a.notes), **zips, **files}.items():
        try:
            if not path.is_file() or not path.stat().st_size:
                raise ValueError(f'Missing or empty file: {path}')
            if name == 'notes':
                path.read_text(encoding='utf-8')
            if name == 'mac':
                universal(path)
            if name == 'win' and not zipfile.is_zipfile(path):
                raise ValueError(f'{path} is not a zip')
        except (OSError, ValueError, zipfile.BadZipFile, struct.error) as e:
            errors.append(f'{name}: {e}')

    latest, old = gh.release()
    existing, have = gh.release(tag)
    lists, names = gh.release(ps.LISTS)
    print('Latest:', latest, '  Check', ps.LISTS)
    behind = False  # a newer version is out for another system: this one goes out, and Latest stays where it is
    if latest:
        match = re.search(r'-([0-9.]+)-build(\d+)$', latest)
        ranks = [ps.rank(*match.groups())] if match else []
        if MANIFEST in old:
            m = json.loads(gh.read(latest, MANIFEST))
            ranks.append(ps.rank(m.get('version') or (match[1] if match else '0'), m['build']))
        mine = ps.rank(a.version, a.build)
        behind = bool(ranks) and max(ranks)[0] > mine[0]
        if not ranks or not behind and max(ranks) > mine:
            errors.append(f'Cannot advance from Latest {latest} to {tag}')
    feeds = {}
    for s, label in SYSTEMS.items():
        name = ps.manifest_name(s)
        m = json.loads(gh.read(lists, name)) if name in names else {}
        if s in zips or (a.mac_pkg if s == 'mac' else a.win_setup):
            if m and ps.rank(m['version'], m['build']) > ps.rank(a.version, a.build):
                errors.append(f'{label} already has {m["version"]} build {m["build"]}')
        # the other system's entry stays when it is the same version from an earlier build
        if m and m['version'] == a.version and (m['build'] == a.build or s not in zips and m['build'] < a.build):
            feeds[s] = m
        if s in zips:
            print(f'Ensure older-versions and update-lists, upload {zips[s]} to older-versions, verify download, publish {name}')
            if s in feeds and m['build'] == a.build and zips[s].is_file() and sha(zips[s]) != (m if s == 'mac' else m['win'])['sha256']:
                errors.append(f'{label} build {a.build} already has a different zip')

    missing = [label for s, label in SYSTEMS.items() if s not in feeds and s not in zips]
    # Whatever is ready goes out (Ilja, 2 Jan 2027). A system that is not there gets no entry in the list, so its
    # installed copies stay as they are and read "still being published".
    move = latest != tag and not behind and bool(feeds or zips or a.linux)  # an installer alone offers nothing
    if behind:
        print('Latest stays', latest, 'because it is a newer version')
    if missing:
        print('Going out without', ' and '.join(missing), 'for', tag)
    verify_errors = []
    offers = bool(feeds or zips)  # Linux packages alone leave the old list in place
    if offers:
        for s in feeds.keys() - zips.keys():
            try:
                verify(gh, feeds[s] if s == 'mac' else feeds[s]['win'])
            except (OSError, ValueError, KeyError) as e:
                verify_errors.append(f'Latest must wait for {SYSTEMS[s]}: {e}')
    if offers:
        files[MANIFEST] = None
    if files and not existing:
        print('Create', tag, '--latest=false')
    for name, path in list(files.items()):
        alias = RENAME.get(name)
        if alias in old or alias in have:
            files[alias] = path
    for name, path in files.items():
        print('Upload', path or 'combined list', 'as', name, 'on', tag)
    if files.keys() & have.keys() or any(ps.manifest_name(s) in names for s in zips):
        print('Skip identical assets. Stage replacements and keep the previous files under their asset IDs.')
    carry = carry_names(old)
    if 'mac' not in feeds and 'mac' not in zips:
        carry |= {'install.sh', 'install.ps1'} & old.keys()  # cannot be written again without a Mac build
    carry = sorted(carry - files.keys() - have.keys()) if move else []
    for name in carry:
        print('Copy from', latest, '(still the old version):', name)
    refresh = move or (latest == tag and bool(files))
    if refresh:
        print('Regenerate install.sh and, with Windows Setup, install.ps1')
    if move:
        print('Recheck both lists and all asset names, then mark Latest:', tag)
    if a.server:
        print('ssh', a.server, '/usr/local/bin/fortuan-copy')
        if move or latest == tag:
            print('Check build at', SERVER)
    else:
        print('The download server follows within the hour.')
    if errors or (verify_errors and not a.publish):
        raise ValueError('\n'.join(errors + verify_errors))
    if not a.publish:
        return

    with tempfile.TemporaryDirectory() as tmp:
        # the page comes first: when it cannot be made, no update list has changed and the whole job can simply run again
        if files and not existing:
            create = ['release', 'create', tag, '--latest=false', '--title', f'Fortuan {a.version} (build {a.build})',
                      '--notes', f'Built from {a.sha}.']
            try:
                gh.run(*create, '--target', a.sha)
            except subprocess.CalledProcessError:
                # GitHub refuses a tag on a commit whose workflow files main has since changed (403 for a token
                # without the Workflows right); the tag then goes on main, and the notes name the built commit
                gh.run(*create)
        for s, path in zips.items():
            a.system, a.zip = s, str(path)
            if not ps.publish(gh, a, tmp):
                raise ValueError(f'A newer {s} build is out')
            feeds[s] = json.loads((Path(tmp) / ps.manifest_name(s)).read_text(encoding='utf-8'))
        image = a.linux / (LINUX + 'AppImage') if a.linux else None
        if image and image.is_file():  # Linux copies update themselves from it, by their own list
            a.system, a.zip = 'linux', str(image)
            ps.publish(gh, a, tmp)
        if verify_errors:
            raise ValueError('\n'.join(verify_errors))
        if offers:
            combined = {k: v for k, v in (feeds.get('mac') or feeds['win']).items() if k not in ('url', 'size', 'sha256', 'macx64', 'win')}
            # the lowest build, or a copy already on the older one would be offered the same file again and again
            combined['build'] = min(f['build'] for f in feeds.values())
            if 'mac' in feeds:
                mac = {k: feeds['mac'][k] for k in ('url', 'size', 'sha256')}
                combined.update(mac, macx64=mac)
            if 'win' in feeds:
                combined['win'] = feeds['win']['win']
            files[MANIFEST] = Path(tmp) / MANIFEST
            files[MANIFEST].write_text(json.dumps(sign_manifest.sign(combined), ensure_ascii=False, indent=1), encoding='utf-8')
        for name, path in files.items():
            dest = Path(tmp) / name
            if dest != path:
                shutil.copyfile(path, dest)
            gh.upload(tag, dest)
        if carry:
            (Path(tmp) / 'carry').mkdir()
        for name in carry:
            dest = Path(tmp) / 'carry' / name
            gh.run('release', 'download', latest, '-p', name, '-O', str(dest))
            gh.upload(tag, dest)
        scripts = install_scripts(gh, a.repo, tag, Path(tmp)) if refresh else set()
        if move:
            for s in feeds:
                if json.loads(gh.read(ps.LISTS, ps.manifest_name(s))) != feeds[s]:
                    raise ValueError(f'{s} update list changed. Check it before retrying.')
            current, assets = gh.release()
            required = carry_names(assets) | carry_names(old) | files.keys() | scripts
            if current != latest or required - gh.release(tag)[1].keys():
                raise ValueError('Latest changed or uploads are missing. Run again.')
            gh.run('release', 'edit', tag, '--latest')
    if a.server:
        subprocess.run(['ssh', a.server, '/usr/local/bin/fortuan-copy'], check=True)
        if move or latest == tag:
            with gh.open(SERVER) as f:
                if json.load(f)['build'] != a.build:
                    raise ValueError(f'{SERVER} does not show build {a.build}')


if __name__ == '__main__':
    options = args()
    try:
        publish(Gh(options.repo), options)
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError) as e:
        sys.exit(getattr(e, 'stderr', None) or str(e))
