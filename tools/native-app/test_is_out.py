#!/usr/bin/env python3
"""python3 tools/native-app/test_is_out.py"""
import json, unittest
from is_out import BASE, is_out


def web(files, latest='fortuan-1.873-build2008'):
    def fetch(url, text=True):
        if url == f'{BASE}/latest':
            return f'{BASE}/tag/{latest}', ''
        return (url, files[url]) if url in files else None
    return fetch


class IsOut(unittest.TestCase):
    def test_list(self):
        w = web({f'{BASE}/download/update-lists/fortuan-native-manifest-mac.json': json.dumps({'version': '1.873'})})
        self.assertTrue(is_out('mac', '1.873', w))
        self.assertFalse(is_out('mac', '1.874', w))
        self.assertTrue(is_out('mac', '1.872', w))    # a newer one is out: the older is not offered again
        self.assertFalse(is_out('mac', '1.1000', w))  # numbers, not letters
        self.assertFalse(is_out('win', '1.873', w))   # no list yet

    def test_list_moved_but_latest_did_not(self):  # a publish that stopped halfway runs again
        w = web({f'{BASE}/download/update-lists/fortuan-native-manifest-mac.json': json.dumps({'version': '1.874'})})
        self.assertFalse(is_out('mac', '1.874', w))

    def test_broken_list(self):
        for text in ('<html>', '[]', '{}'):
            self.assertFalse(is_out('mac', '1.873', web({f'{BASE}/download/update-lists/fortuan-native-manifest-mac.json': text})))

    def test_linux(self):
        app = {f'{BASE}/download/fortuan-1.873-build2008/Fortuan-Linux.AppImage': ''}
        self.assertTrue(is_out('linux', '1.873', web(app)))
        self.assertTrue(is_out('linux', '1.87', web(app)))
        self.assertFalse(is_out('linux', '1.874', web(app)))
        self.assertFalse(is_out('linux', '1.873', web({})))   # Latest without the Linux app


if __name__ == '__main__':
    unittest.main()
