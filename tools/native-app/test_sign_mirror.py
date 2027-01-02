#!/usr/bin/env python3
"""python3 tools/native-app/test_sign_mirror.py: our seal on the lists, and the copy on GitLab."""
import os
os.environ['UPDATE_KEY_FILE'] = os.devnull  # unsealed, whatever this copy of the repository holds
os.environ.pop('UPDATE_SIGNING_KEY', None)
import base64, json, subprocess, tempfile, unittest, zipfile
from pathlib import Path

import gitlab_mirror
import sign_manifest as sm

SEED = base64.b64encode(bytes(range(32))).decode()
PUB = sm.public_of(bytes(range(32)))
LIST = {'version': '1.9', 'build': 7, 'url': 'https://x/a.zip', 'size': 3, 'sha256': 'ab' * 32,
        'macx64': {'url': 'https://x/a.zip', 'size': 3, 'sha256': 'ab' * 32}}


class Test(unittest.TestCase):
    def test_signs_each_platform_and_openssl_accepts(self):
        m = sm.sign(json.loads(json.dumps(LIST)), SEED, PUB)
        self.assertNotEqual(m['sig'], m['macx64']['sig'])
        with tempfile.TemporaryDirectory() as t:
            key, sig, msg = (Path(t) / n for n in ('k', 's', 'm'))
            key.write_bytes(bytes.fromhex('302a300506032b6570032100') + base64.b64decode(PUB))
            sig.write_bytes(base64.b64decode(m['sig']))
            msg.write_bytes(sm.text('mac-arm64', m, m).encode())
            subprocess.run(['openssl', 'pkeyutl', '-verify', '-rawin', '-pubin', '-inkey', key, '-keyform', 'DER', '-sigfile', sig, '-in', msg],
                           check=True, capture_output=True)

    def test_without_a_key(self):
        self.assertNotIn('sig', sm.sign(dict(LIST), '', ''))
        self.assertNotIn('sig', sm.sign(dict(LIST), 'not a key', ''))  # no seal in the app yet: the release still goes out
        with self.assertRaises(SystemExit):
            sm.sign(dict(LIST), '', PUB)  # the app holds a seal: nothing unsigned goes out
        with self.assertRaises(SystemExit):
            sm.sign(dict(LIST), base64.b64encode(bytes(32)).decode(), PUB)

    def test_mirror_and_never_back(self):
        with tempfile.TemporaryDirectory() as t:
            z, notes = Path(t) / 'Fortuan-Native-windows-x64.zip', Path(t) / 'notes'
            with zipfile.ZipFile(z, 'w') as f:
                f.writestr('a', 'b')
            notes.write_text('v1.9 A change')
            sent = {}
            a = gitlab_mirror.args(['--system', 'win', '--version', '1.9', '--build', '7', '--notes', str(notes), '--zip', str(z)])
            reg = 'https://gitlab.com/api/v4/projects/90964595/packages/generic'
            up = lambda url, path, token: sent.__setitem__(url, Path(path).read_bytes())
            self.assertTrue(gitlab_mirror.mirror(a, reg, 't', up, lambda u: None))
            self.assertEqual(list(sent)[-1], reg + '/updates/latest/fortuan-native-manifest-win.json')
            m = json.loads(sent[list(sent)[-1]])
            self.assertEqual(m['win']['url'], reg + '/fortuan/1.9.7/' + z.name)
            self.assertIn(m['win']['url'], sent)
            sent.clear()
            self.assertFalse(gitlab_mirror.mirror(a, reg, 't', up, lambda u: {'version': '1.10', 'build': 3}))
            self.assertEqual(sent, {})


if __name__ == '__main__':
    unittest.main()
