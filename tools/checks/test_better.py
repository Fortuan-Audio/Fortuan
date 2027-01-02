import os, subprocess, tempfile, unittest

import check_better as b


def repo(path, message):
    d = tempfile.mkdtemp()
    g = lambda *a: subprocess.run(['git', '-C', d, '-c', 'user.name=t', '-c', 'user.email=t@t', *a], check=True, capture_output=True)
    g('init', '-q')
    g('commit', '-q', '--allow-empty', '-m', 'start')
    g('update-ref', 'refs/remotes/origin/main', 'HEAD')
    os.makedirs(os.path.join(d, os.path.dirname(path)), exist_ok=True)
    open(os.path.join(d, path), 'w').close()
    g('add', '.')
    g('commit', '-q', '-m', message)
    return d


class Better(unittest.TestCase):
    def test_an_app_change_without_the_line_fails(self):
        self.assertTrue(b.check(repo('native/app/x.cpp', 'Faster meters')))
        self.assertTrue(b.check(repo('native/app/x.cpp', 'Faster meters\n\nBetter: much faster')))

    def test_the_line_passes(self):
        self.assertFalse(b.check(repo('native/app/x.cpp', 'Meters\n\nBetter: frame time, 9 ms -> 6 ms')))
        self.assertFalse(b.check(repo('native/app/x.cpp', 'Tidy\n\nSame: one function moved to its own file')))

    def test_tests_and_tools_need_none(self):
        self.assertFalse(b.check(repo('native/app/tests/x_test.cpp', 'A test')))
        self.assertFalse(b.check(repo('tools/x.py', 'A tool')))


if __name__ == '__main__':
    unittest.main()
