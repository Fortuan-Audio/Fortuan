#!/usr/bin/env python3
"""python3 tools/checks/test_checks.py"""
import os, tempfile, unittest
from check_files import conflicts, unreadable
from check_windows_names import check


class Names(unittest.TestCase):
    def look(self, **files):
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, 'native', 'app'))
            for name, text in files.items():
                with open(os.path.join(d, 'native', 'app', name.replace('_', '.')), 'w') as f:
                    f.write(text)
            return check(d)

    def test_through_a_header(self):
        found = self.look(a_h='#include <windows.h>\n', b_h='#include "a.h"\n', c_cpp='#include "b.h"\nfloat near = 1;\n')
        self.assertEqual(len(found), 1)
        self.assertIn('c.cpp:2', found[0])

    def test_header_read_beside_windows(self):
        found = self.look(a_h='struct S { float far = 1; };\n', c_cpp='#include <windows.h>\n#include "a.h"\n')
        self.assertEqual(len(found), 1)
        self.assertIn('a.h:1', found[0])

    def test_file_time(self):
        bad = 'auto s = std::to_string(fs::last_write_time(p, ec).time_since_epoch().count());\n'
        self.assertEqual(len(self.look(c_cpp=bad)), 1)
        self.assertEqual(self.look(c_cpp=bad.replace('(fs', '((long long)fs')), [])

    def test_array(self):
        use = 'std::array<int, 3> a;\n'
        self.assertEqual(len(self.look(a_h='#include <functional>\n' + use)), 1)
        self.assertEqual(self.look(a_h='#include <array>\n', c_cpp='#include "a.h"\n' + use), [])

    def test_no_windows_header(self):
        self.assertEqual(self.look(c_cpp='float near = 1;\n'), [])

    def test_only_words(self):
        self.assertEqual(self.look(c_cpp='#include <windows.h>\n// near\nconst char* s = "far"; int nearest;\n'), [])

    def test_headers_in_a_ring(self):
        self.assertEqual(self.look(a_h='#include "b.h"\n', b_h='#include "a.h"\n', c_cpp='#include "a.h"\nint far;\n'), [])


class Files(unittest.TestCase):
    def test_conflict(self):
        self.assertEqual(len(conflicts('x', 'a\n' + '<' * 7 + ' HEAD\nb\n' + '=' * 7 + '\nc\n' + '>' * 7 + ' main\n')), 2)
        self.assertEqual(conflicts('x', 'Title\n=======\n'), [])

    def test_yaml(self):
        self.assertEqual(unreadable('x', 'a: !reference [b, c]\n'), [])


if __name__ == '__main__':
    unittest.main()
