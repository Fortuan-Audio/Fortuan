import subprocess, tempfile, unittest

import check_commit_messages as c


class Messages(unittest.TestCase):
    def test_attribution_is_found(self):
        with tempfile.TemporaryDirectory() as d:
            def git(*a):
                subprocess.run(['git', '-C', d, '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'commit.gpgsign=false',
                                *a], check=True, capture_output=True)
            git('init', '-q')
            git('commit', '-q', '--allow-empty', '-m', 'start')
            git('update-ref', 'refs/remotes/origin/main', 'HEAD')
            git('commit', '-q', '--allow-empty', '-m', 'Plain change')
            self.assertEqual(c.check(d), [])
            git('commit', '-q', '--allow-empty', '-m', 'Other\n\nCo-Authored-By: Someone <s@s>')
            self.assertEqual(len(c.check(d)), 1)


if __name__ == '__main__':
    unittest.main()
