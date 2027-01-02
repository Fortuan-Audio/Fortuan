#!/usr/bin/env python3
"""Exercise the real manifest writer and upload logic against in-memory releases."""
import os
os.environ['UPDATE_KEY_FILE'] = os.devnull  # unsealed, whatever this copy of the repository holds
os.environ.pop('UPDATE_SIGNING_KEY', None)
import hashlib, io, json, struct, tempfile, unittest, zipfile
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import hand_publish as hp

OLD, TAG = 'fortuan-1.871-build1900', 'fortuan-1.872-build2000'
DEB = 'Fortuan-Linux.deb'


class Fake(hp.Gh):
    def __init__(self):
        self.latest = OLD
        self.pages = {OLD: {hp.MANIFEST: b'{"build":1900}', hp.PKG: b'old', DEB: b'deb', 'extra': b'x'}}
        self.fail = None
        self.ids = {}
        self.writes = []

    def release(self, tag=None):
        tag = tag or self.latest
        if tag not in self.pages:
            return None, {}
        return tag, {n: {'id': self.ids.setdefault((tag, n), len(self.ids) + 1),
                         'digest': 'sha256:' + hashlib.sha256(b).hexdigest()}
                     for n, b in self.pages[tag].items()}

    def ensure(self, tag, target):
        self.writes.append(tag)
        self.pages.setdefault(tag, {})

    def read(self, tag, name):
        return self.pages[tag][name].decode() if name in self.pages[tag] else None

    def open(self, url):
        tag, name = url.split('/')[-2:]
        return io.BytesIO(self.pages[self.latest if tag == 'latest' else tag][name])

    def fetch(self, url, path):
        Path(path).write_bytes(self.open(url).read())

    def rename(self, asset, name):
        tag, before = next(key for key, value in self.ids.items() if value == asset['id'])
        if self.fail == name:
            self.fail = None
            raise KeyboardInterrupt
        self.writes.append(name)
        self.ids[tag, name] = self.ids.pop((tag, before))
        self.pages[tag][name] = self.pages[tag].pop(before)

    def run(self, command, action, tag, *args):
        assert command == 'release' and '--clobber' not in args
        if action == 'download':
            Path(args[3]).write_bytes(self.pages[tag][args[1]])
            return
        self.writes.append((action, tag))
        if action == 'create':
            assert '--latest=false' in args and tag not in self.pages
            self.pages[tag] = {}
        elif action == 'upload':
            path = Path(args[0])
            assert path.name not in self.pages[tag]
            if path.name == self.fail:
                raise OSError('interrupted')
            self.pages[tag][path.name] = path.read_bytes()
        else:
            assert action == 'edit' and args == ('--latest',)
            assert hp.carry_names(self.pages[self.latest]) <= self.pages[tag].keys()
            assert tag.encode() in self.pages[tag]['install.sh']
            if hp.SETUP in self.pages[tag]:
                assert tag.encode() in self.pages[tag]['install.ps1']
            self.latest = tag


class Test(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.gh = Fake()
        self.notes = self.dir / 'notes'
        self.notes.write_text('v1.872 A change')
        self.mac, self.win = self.dir / 'm.zip', self.dir / 'w.zip'
        fat = struct.pack('>II', 0xcafebabe, 2)
        for cpu in (0x1000007, 0x100000c):
            fat += struct.pack('>5I', cpu, 0, 0, 0, 0)
        with zipfile.ZipFile(self.mac, 'w') as z:
            z.writestr('Test.app/Contents/MacOS/Test', fat)
        with zipfile.ZipFile(self.win, 'w') as z:
            z.writestr('Test.exe', b'win')
        self.both = ['--mac-zip', self.mac, '--win-zip', self.win]

    def go(self, *args, dry=False, build=2000):
        argv = ['--version', '1.872', '--build', build, '--sha', 'abc', '--notes', self.notes, *args]
        if not dry:
            argv.append('--publish')
        with redirect_stdout(io.StringIO()) as out:
            hp.publish(self.gh, hp.args(list(map(str, argv))))
        return out.getvalue()

    def test_dry(self):
        with patch.object(hp.tempfile, 'TemporaryDirectory', side_effect=AssertionError):
            plan = self.go(*self.both, dry=True)
        self.assertIn('mark Latest', plan)
        self.assertIn(DEB, plan)
        self.assertFalse(self.gh.writes)

    def test_separate(self):
        self.assertIn('without Windows', self.go('--mac-zip', self.mac))
        self.assertEqual(self.gh.latest, TAG)  # out at once, Windows is not waited for
        m = json.loads(self.gh.pages[TAG][hp.MANIFEST])
        self.assertEqual(m['macx64']['sha256'], hp.sha(self.mac))
        self.assertNotIn('win', m)
        self.go('--win-zip', self.win)
        m = json.loads(self.gh.pages[TAG][hp.MANIFEST])
        self.assertEqual(m['macx64']['sha256'], hp.sha(self.mac))
        self.assertEqual(m['win']['sha256'], hp.sha(self.win))
        self.assertEqual(m['build'], 2000)

    def test_windows_alone(self):
        self.gh.pages[OLD]['install.sh'] = TAG.encode()
        self.go('--win-zip', self.win)
        self.assertEqual(self.gh.latest, TAG)
        m = json.loads(self.gh.pages[TAG][hp.MANIFEST])
        self.assertNotIn('url', m)
        self.assertEqual(m['win']['sha256'], hp.sha(self.win))

    def test_later_system_keeps_earlier_build(self):
        self.go('--mac-zip', self.mac)
        self.go('--win-zip', self.win, build=2001)
        m = json.loads(self.gh.pages[self.gh.latest][hp.MANIFEST])
        self.assertEqual((m['build'], m['macx64']['sha256'], m['win']['sha256']), (2000, hp.sha(self.mac), hp.sha(self.win)))

    def test_verify_previous(self):
        self.go('--mac-zip', self.mac)
        page = self.gh.pages[hp.ps.OLDER]
        page[next(iter(page))] = b'changed'
        with self.assertRaisesRegex(ValueError, 'differs'):
            self.go('--win-zip', self.win)
        self.assertNotIn('win', json.loads(self.gh.pages[TAG][hp.MANIFEST]))
        self.assertIn(hp.ps.manifest_name('win'), self.gh.pages[hp.ps.LISTS])

    def test_carry_and_late_linux(self):
        leftovers = {'previous-1-extra': b'backup', 'pending-abc-extra': b'staged'}
        self.gh.pages[OLD].update(leftovers)
        self.go('--mac-pkg', self.notes)
        self.go(*self.both)
        page = self.gh.pages[TAG]
        self.assertFalse(leftovers.keys() & page.keys())
        self.assertEqual(page[hp.PKG], self.notes.read_bytes())
        self.assertEqual(page[DEB], b'deb')
        self.assertEqual(page['extra'], b'x')
        (self.dir / (hp.LINUX + 'deb')).write_bytes(b'new')
        self.go('--linux', self.dir)
        self.assertEqual(page[DEB], b'new')
        self.assertIn(b'deb', page.values())
        self.assertEqual(self.gh.pages[OLD][DEB], b'deb')

    def test_linux_list(self):
        image = self.dir / (hp.LINUX + 'AppImage')
        image.write_bytes(b'image one')
        self.go(*self.both, '--linux', self.dir)
        block = json.loads(self.gh.pages[hp.ps.LISTS][hp.ps.manifest_name('linux')])['linux']
        self.assertEqual(block['sha256'], hp.sha(image))
        self.assertIn('older-versions/Fortuan-Native-1.872-build2000-linux-x64.AppImage', block['url'])

    def test_install_scripts(self):
        self.gh.pages[OLD].update({hp.SETUP: b'setup', 'install.sh': b'old', 'install.ps1': b'old'})
        self.go('--mac-zip', self.mac)
        self.go('--win-zip', self.win)
        page = self.gh.pages[TAG]
        url = json.loads(page[hp.MANIFEST])['url'].replace('Audio-lab-DAW/Fortuan421', 'Fortuan421/Fortuan')
        self.assertIn('MAC_URL=' + url, page['install.sh'].decode())
        self.assertIn('SUM_MAC=' + hp.sha(self.mac), page['install.sh'].decode())
        def check_sums():
            self.assertIn(hashlib.sha256(page[DEB]).hexdigest().encode(), page['install.sh'])
            self.assertIn(hashlib.sha256(page[hp.SETUP]).hexdigest().encode(), page['install.ps1'])

        check_sums()
        (self.dir / (hp.LINUX + 'deb')).write_bytes(b'new deb')
        self.go('--linux', self.dir)
        check_sums()
        self.go('--win-setup', self.notes)
        self.assertEqual(page[hp.SETUP], self.notes.read_bytes())
        check_sums()

    def test_older_version_started_later(self):
        """2 Jan 2027: 1.873 for Windows was built in a later run than 1.874 for the Mac."""
        newer = 'fortuan-1.873-build1999'
        self.gh.latest = newer
        self.gh.pages[newer] = {hp.MANIFEST: b'{"version":"1.873","build":1999}', DEB: b'deb'}
        self.gh.pages[hp.ps.LISTS] = {hp.ps.manifest_name('mac'): b'{"version":"1.873","build":1999}'}
        self.assertIn('Latest stays', self.go('--win-zip', self.win))
        self.assertEqual(self.gh.latest, newer)
        self.assertEqual(json.loads(self.gh.pages[hp.ps.LISTS][hp.ps.manifest_name('win')])['version'], '1.872')
        with self.assertRaisesRegex(ValueError, 'Mac already has 1.873'):
            self.go('--mac-zip', self.mac)

    def test_no_page_no_list(self):
        """2 Jan 2027: the Mac's list said 1.874 while its page could not be made, so no later run finished it."""
        run = self.gh.run

        def refuse(command, action, *args):
            if action == 'create':
                raise hp.subprocess.CalledProcessError(1, 'gh')
            return run(command, action, *args)
        with patch.object(self.gh, 'run', refuse), self.assertRaises(hp.subprocess.CalledProcessError):
            self.go('--mac-zip', self.mac)
        self.assertNotIn(hp.ps.LISTS, self.gh.pages)
        self.go('--mac-zip', self.mac)
        self.assertEqual(self.gh.latest, TAG)

    def test_newer_version_with_a_lower_build(self):
        self.gh.latest = 'fortuan-1.871-build2005'
        self.gh.pages[self.gh.latest] = self.gh.pages[OLD]
        self.go('--mac-zip', self.mac)
        self.assertEqual(self.gh.latest, TAG)

    def test_build(self):
        with self.assertRaisesRegex(ValueError, 'above 1899'):
            self.go(*self.both, build=1899)
        self.gh.latest = 'fortuan-1.872-build1950'
        self.gh.pages[self.gh.latest] = self.gh.pages[OLD]
        with self.assertRaisesRegex(ValueError, 'Latest'):
            self.go(*self.both, build=1901)
        self.assertFalse(self.gh.writes)
        self.go('--mac-zip', self.mac)
        with self.assertRaisesRegex(ValueError, 'Mac already'):
            self.go('--mac-zip', self.mac, build=1999)

    def test_thin_helper(self):
        with zipfile.ZipFile(self.mac, 'a') as z:
            z.writestr('Test.app/Contents/MacOS/helper', b'\xcf\xfa\xed\xfe')
        with self.assertRaisesRegex(ValueError, 'arm64'):
            self.go(*self.both)
        self.assertFalse(self.gh.writes)

    def test_interrupted(self):
        self.gh.fail = 'extra'
        with self.assertRaises(OSError):
            self.go(*self.both)
        self.assertEqual(self.gh.latest, OLD)
        self.gh.fail = None
        self.go(*self.both)
        self.assertEqual(self.gh.latest, TAG)

    def test_server(self):
        run = hp.subprocess.run
        def fake(cmd, **kwargs):
            if cmd[0] == 'ssh':
                self.assertEqual(self.gh.latest, TAG)
                self.assertEqual(cmd, ['ssh', 'me@host', '/usr/local/bin/fortuan-copy'])
                return
            return run(cmd, **kwargs)
        with patch.object(hp.subprocess, 'run', side_effect=fake), patch.object(self.gh, 'open', wraps=self.gh.open) as get:
            self.go(*self.both, '--server', 'me@host')
            get.assert_called_with(hp.SERVER)

    def test_windows_line_ends(self):
        # build-info.txt from the Windows job ends its lines with \r; the tag must not get it
        a = hp.args(['--version', '1.873\r', '--build', '2000\r', '--sha', 'abc\r', '--notes', 'n'])
        self.assertEqual((a.version, a.build, a.sha), ('1.873', 2000, 'abc'))

    def test_next_build(self):
        self.go(*self.both)
        self.gh.fail = hp.ps.manifest_name('mac')
        with self.assertRaises(KeyboardInterrupt):
            self.go('--mac-zip', self.mac, build=2001)
        self.assertIn(hp.ps.manifest_name('mac'), self.gh.pages[hp.ps.LISTS])
        self.go('--mac-zip', self.mac, build=2001)
        self.assertEqual(self.gh.latest, TAG.replace('2000', '2001'))  # the newer Mac build does not wait
        self.assertIn('win', json.loads(self.gh.pages[self.gh.latest][hp.MANIFEST]))  # Windows keeps its 2000 build
        self.assertEqual(json.loads(self.gh.pages[hp.ps.LISTS][hp.ps.manifest_name('mac')])['build'], 2001)


if __name__ == '__main__':
    unittest.main()
