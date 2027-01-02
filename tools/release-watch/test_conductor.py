import unittest
from datetime import datetime, timedelta, timezone

import conductor as c

NOW = datetime(2027, 1, 9, 12, tzinfo=timezone.utc)
OLD = NOW - timedelta(days=30)


def job(name, status, hours, commit='old'):
    return {'name': name, 'ref': 'main', 'status': status, 'created_at': (NOW - timedelta(hours=hours)).isoformat(), 'commit': {'id': commit}, 'web_url': 'u'}


def names(start):
    return [n for n, _ in start]


class Conductor(unittest.TestCase):
    def test_what_never_ran_starts_and_is_named(self):
        start, work = c.judge([], 'new', OLD, NOW)
        self.assertEqual(names(start), list(c.CHECKS))
        self.assertEqual(len(work), len(c.CHECKS))

    def test_nothing_changed_nothing_runs(self):
        jobs = [job(n, 'success', 500, 'head') for n in c.CHECKS if n != 'reports'] + [job('reports', 'success', 1, 'head')]
        self.assertEqual(c.judge(jobs, 'head', OLD, NOW), ([], []))

    def test_a_new_release_starts_the_installed_check(self):
        jobs = [job(n, 'success', 5 if n != 'reports' else 1, 'head') for n in c.CHECKS]
        self.assertEqual(names(c.judge(jobs, 'head', NOW - timedelta(hours=1), NOW)[0]), ['installed', 'songs'])

    def test_the_pause_grows_while_it_passes_and_resets_after_a_finding(self):
        calm = [job('tests', 'success', h) for h in (30, 60, 90)]
        self.assertNotIn('tests', names(c.judge(calm, 'new', OLD, NOW)[0]))
        shaky = [job('tests', 'success', 30), job('tests', 'failed', 60)]
        self.assertIn('tests', names(c.judge(shaky, 'new', OLD, NOW)[0]))

    def test_a_failure_is_work_and_waits_for_a_change(self):
        start, work = c.judge([job('tests', 'failed', 100, 'head')], 'head', OLD, NOW)
        self.assertNotIn('tests', names(start))
        self.assertTrue(any('"tests" failed' in w for w in work))
        self.assertIn('tests', names(c.judge([job('tests', 'failed', 1)], 'new', OLD, NOW)[0]))

    def test_reports_are_read_by_the_clock_not_by_commits(self):
        start = c.judge([job('reports', 'success', h, 'head') for h in (6, 12, 18)], 'head', OLD, NOW)[0]
        self.assertIn('reports', names(start))
        self.assertNotIn('reports', names(c.judge([job('reports', 'success', 2, 'head')], 'new', OLD, NOW)[0]))

    def test_a_release_without_function_names_is_named(self):
        out = ['Fortuan-macOS.pkg', 'Fortuan-Linux.AppImage']
        both = ['symbols-1.879-2060-mac-arm64.txt.gz', 'symbols-1.879-2061-linux-x64.txt.gz']
        self.assertEqual(c.unnamed('fortuan-1.879-build2061', out, both), [])
        self.assertIn('for linux-x64', c.unnamed('fortuan-1.879-build2061', out, both[:1])[0])

    def test_no_check_starts_from_an_old_copy(self):
        old, asked = c.call, []

        def fake(url, body=None, method=None):
            asked.append((url, method))
            if url.endswith('/commits/main'):
                return {'sha': 'new'}
            if '/refs?' in url:
                return [{'name': 'main'}] if len(asked) > 4 else [{'name': 'other'}]
            return None
        c.call = fake
        try:
            self.assertTrue(c.sync(wait=lambda s: None))
            self.assertTrue(any(u.endswith('/mirror/pull') and m == 'POST' for u, m in asked))
            asked.clear()
            self.assertFalse(c.sync(wait=lambda s: None, tries=2))
        finally:
            c.call = old

    def test_a_check_of_one_part_waits_until_that_part_changed(self):
        self.assertTrue(c.wanted(['native/engine/x.cpp'], c.PATHS['tsan']))
        self.assertFalse(c.wanted(['native/app/x.cpp', 'docs/a.md'], c.PATHS['tsan']))
        jobs = [job('tsan', 'success', 500)]
        self.assertNotIn('tsan', names(c.judge(jobs, 'new', OLD, NOW, touched=lambda *a: False)[0]))
        self.assertIn('tsan', names(c.judge(jobs, 'new', OLD, NOW)[0]))

    def test_tight_usage_keeps_only_the_protecting_ones(self):
        self.assertEqual(names(c.judge([], 'new', OLD, NOW, tight=True)[0]), [n for n in c.CHECKS if c.CHECKS[n][3]])

    def test_a_running_one_is_not_started_twice(self):
        self.assertNotIn('tests', names(c.judge([job('tests', 'running', 1)], 'new', OLD, NOW)[0]))

    def test_promises_after_a_release_and_a_late_update(self):
        evening = datetime(2027, 1, 9, 16, tzinfo=timezone.utc)   # 17:00 in Brussels
        just = c.reminders(('v', evening - timedelta(hours=1), 'a'), 'a', evening)
        self.assertEqual(len(just), 1)
        self.assertIn('New release v', just[0])
        late = c.reminders(('v', evening - timedelta(days=1), 'a'), 'b', evening)
        self.assertIn('No release yet today', late[0])
        self.assertEqual(c.reminders(('v', evening - timedelta(days=1), 'a'), 'a', evening), [])


if __name__ == '__main__':
    unittest.main()
