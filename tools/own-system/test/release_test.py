#!/usr/bin/env python3
"""release.py against releases kept in memory."""
import contextlib, hashlib, io, os, subprocess, sys, tempfile, unittest
from pathlib import Path
from unittest import mock

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import release as r

OLD, NEW = 'fortuan-1.873-build2008', 'fortuan-1.874-build2014'
digest = lambda b: 'sha256:' + hashlib.sha256(b).hexdigest()


class Gh:
    def __init__(self, pages, latest):
        self.pages, self.latest, self.after = pages, latest, None
    def release(self, tag=None):
        tag = tag or self.latest
        return (tag, {n: {'digest': digest(b)} for n, b in self.pages[tag].items()}) if tag in self.pages else (None, {})
    def api(self, *a): return 'abc123\n'
    def run(self, _r, what, tag, _p, name, _o, to, *more):
        b = self.pages[tag][name]
        return b.decode() if to == '-' else Path(to).write_bytes(b) and ''
    def upload(self, tag, path):
        self.pages[tag][Path(path).name] = Path(path).read_bytes()
        if self.after: self.after(); self.after = None


def release(version, image=b'old image', mark=None):
    p = {r.DEB: version.encode(), **{f: image for f in r.FILES}}
    if mark: p[r.MARK] = f'{mark} {digest(image)}\n'.encode()
    return p


class Test(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory(); self.addCleanup(t.cleanup); self.f = Path(t.name)
        p = mock.patch.object(r, 'deb_version', lambda path: Path(path).read_text()); p.start(); self.addCleanup(p.stop)
    def due(self, gh):
        with contextlib.redirect_stdout(io.StringIO()): r.due(gh, self.f)
        e = self.f / 'due.env'; return e.read_text() if e.exists() else None
    def put(self, gh, tag):
        (self.f / 'fortuan.deb').write_text(r.version_of(tag))
        for n in r.FILES[::2]: (self.f / n).write_bytes(b'new ' + n.encode())
        with contextlib.redirect_stdout(io.StringIO()): r.put(gh, self.f, tag)

    def test_carried_image_is_due(self):   # no marker (1.873), and the marker of the version before
        self.assertIn('VERSION=1.874', self.due(Gh({NEW: release('1.874')}, NEW)))
        self.assertIn(f'TAG={NEW}', self.due(Gh({NEW: release('1.874', mark='1.873')}, NEW)))
    def test_own_image_is_not_due(self):
        self.assertIsNone(self.due(Gh({NEW: release('1.874', mark='1.874')}, NEW)))
    def test_marker_of_another_image_is_due(self):
        p = release('1.874', mark='1.874'); p[r.IMAGE] = b'another'
        self.assertIsNotNone(self.due(Gh({NEW: p}, NEW)))
    def test_linux_package_not_out_yet(self):
        self.assertIsNone(self.due(Gh({NEW: release('1.873')}, NEW)))
    def test_put_then_nothing_due(self):
        gh = Gh({NEW: release('1.874')}, NEW); self.put(gh, NEW)
        self.assertEqual(gh.pages[NEW][r.IMAGE], b'new ' + r.IMAGE.encode()); self.assertIsNone(self.due(gh))
    def test_newer_build_of_the_version_gets_it_too(self):
        gh = Gh({OLD: release('1.873')}, OLD); later = 'fortuan-1.873-build2011'
        def out(): gh.pages[later] = release('1.873'); gh.latest = later
        gh.after = out; self.put(gh, OLD); self.assertIsNone(self.due(gh))
    def test_newer_version_is_left_alone(self):
        gh = Gh({OLD: release('1.873'), NEW: release('1.874')}, NEW); self.put(gh, OLD)
        self.assertEqual(gh.pages[NEW][r.IMAGE], b'old image'); self.assertIsNotNone(self.due(gh))


if __name__ == '__main__': unittest.main()
