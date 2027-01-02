import unittest
from datetime import datetime, timedelta, timezone

import conductor as c

NOW = datetime(2027, 1, 9, 12, tzinfo=timezone.utc)
OLD = NOW - timedelta(days=30)


def job(name, status, hours, commit='old'):
    return {'name': name, 'status': status, 'created_at': (NOW - timedelta(hours=hours)).isoformat(), 'commit': {'id': commit}, 'web_url': 'u'}


def names(start):
    return [n for n, _ in start]


class Conductor(unittest.TestCase):
    def test_what_never_ran_starts_and_is_named(self):
        start, work = c.judge([], 'new', OLD, NOW)
        self.assertEqual(names(start), ['installed', 'songs', 'tests', 'bugs'])
        self.assertEqual(len(work), 4)

    def test_nothing_changed_nothing_runs(self):
        jobs = [job(n, 'success', 500, 'head') for n in c.CHECKS]
        self.assertEqual(c.judge(jobs, 'head', OLD, NOW), ([], []))

    def test_a_new_release_starts_the_installed_check(self):
        jobs = [job(n, 'success', 5, 'head') for n in c.CHECKS]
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

    def test_tight_usage_keeps_only_the_protecting_ones(self):
        self.assertEqual(names(c.judge([], 'new', OLD, NOW, tight=True)[0]), ['installed', 'songs', 'tests'])

    def test_a_running_one_is_not_started_twice(self):
        self.assertNotIn('tests', names(c.judge([job('tests', 'running', 1)], 'new', OLD, NOW)[0]))


if __name__ == '__main__':
    unittest.main()
