#!/usr/bin/env python3
"""publish_system.py against releases that are dictionaries in memory."""
import os
os.environ['UPDATE_KEY_FILE'] = os.devnull  # unsealed, whatever this copy of the repository holds
os.environ.pop('UPDATE_SIGNING_KEY', None)
import json, os, sys, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from publish_system import LISTS, OLDER, args, manifest_name, publish


class Fake:
    def __init__(self):
        self.page, self.wrong, self.order = {}, False, []

    def ensure(self, tag, target): self.page.setdefault(tag, {})
    def upload(self, tag, path):
        self.order.append(tag)
        self.page[tag][os.path.basename(path)] = open(path, 'rb').read()
    def read(self, tag, name): return self.page[tag][name].decode() if name in self.page[tag] else None
    def fetch(self, url, path):
        tag, name = url.split('/')[-2:]
        open(path, 'wb').write(b'other' if self.wrong else self.page[tag][name])


fails = 0
def check(ok, what):
    global fails
    fails += not ok
    print('ok  ' if ok else 'FAIL', what)


with tempfile.TemporaryDirectory() as tmp:
    notes = os.path.join(tmp, 'notes.txt')
    open(notes, 'w').write('v1.872 A change\n')

    def run(gh, system, build):
        z = os.path.join(tmp, f'{system}{build}.zip')
        open(z, 'wb').write(f'{system}{build}'.encode())
        a = args(['--repo', 'o/r', '--link-repo', 'o/r', '--system', system, '--zip', z, '--version', '1.872', '--build', str(build),
                  '--sha', 'abc', '--notes', notes])
        with tempfile.TemporaryDirectory() as work:
            return publish(gh, a, work)

    g = Fake()
    run(g, 'mac', 10)
    mac = json.loads(g.page[LISTS][manifest_name('mac')])
    check(mac['build'] == 10 and mac['url'] == mac['macx64']['url'] and 'win' not in mac, 'the Mac goes out with a list of its own')
    check(manifest_name('win') not in g.page[LISTS] and g.order == [OLDER, LISTS], 'without Windows, and the zip is there before the list')
    run(g, 'win', 10)
    win = json.loads(g.page[LISTS][manifest_name('win')])
    check(win['win']['url'].endswith('build10-windows-x64.zip') and 'url' not in win, 'Windows names only its own block')
    check(json.loads(g.page[LISTS][manifest_name('mac')]) == mac, 'and leaves the Mac\'s list as it is')
    before = dict(g.page[LISTS])
    check(run(g, 'mac', 9) is False and g.page[LISTS] == before, 'an older build never replaces a newer list')
    g.wrong = True
    try:
        run(g, 'mac', 11)
        check(False, 'a wrong file is refused')
    except SystemExit:
        check(g.page[LISTS] == before, 'a file that differs at its address: the list stays')
print(f'{fails} failed')
sys.exit(fails > 0)
