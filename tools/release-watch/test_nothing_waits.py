import unittest
from datetime import datetime, timezone

import nothing_waits as n

NOW = datetime(2027, 1, 2, 12, tzinfo=timezone.utc)


class Waits(unittest.TestCase):
    def test_gitlab_address_is_by_number(self):
        # with the name written as fortuan%2Ffortuan-app every build check answered 404 and saw nothing
        for module in (n, n.build_times):
            self.assertRegex(module.GITLAB, r'/projects/\d+$')

    def test_a_test_build_is_not_waiting_to_be_released(self):
        # the sign-in test app (branch login-app) builds with no publish job: nobody is meant to get it
        done = {'status': 'success', 'finished_at': '2027-01-02T09:00:00Z'}
        runs = {1: [dict(done, name='mac'), {'name': 'publish-mac', 'status': 'failed'}, dict(done, name='windows-fast'),
                    {'name': 'publish-windows-fast', 'status': 'created'}], 2: [dict(done, name='mac')]}
        real, n.get = n.get, lambda url: ([{'id': 1, 'iid': 8, 'ref': 'main'}, {'id': 2, 'iid': 13, 'ref': 'login-app'}]
                                          if url.endswith('per_page=10') else runs[int(url.split('/')[-2])])
        try:
            got = [(system, build) for system, build, _, _ in n.gitlab_jobs()]
        finally:
            n.get = real
        self.assertEqual(got, [('mac', 2008), ('win', 2008)])

    def test_one_system_built_and_not_out(self):
        jobs = [('mac', 2006, '2027-01-02T09:00:00Z', 'main'), ('win', 1899, '2027-01-02T09:00:00Z', 'main'),
                ('linux', 2007, '2027-01-02T11:45:00Z', 'main')]
        got = n.unpublished(jobs, {'mac': 1899, 'win': 1899, 'linux': 1899}, NOW)
        self.assertEqual(len(got), 1)
        self.assertIn('mac: build 2006', got[0])

    def test_system_left_out_of_the_newest_release(self):
        got = n.behind({'mac': 2007, 'win': 1899, 'linux': 2007}, 2007, {'mac': '1.873', 'win': '1.871', 'linux': '1.873'}, '1.873')
        self.assertEqual(len(got), 1)
        self.assertIn('win: people get build 1899', got[0])

    def test_a_rebuild_of_the_same_version_is_not_waiting(self):
        self.assertEqual(n.behind({'mac': 2007}, 2008, {'mac': '1.873'}, '1.873'), [])

    def test_idle_work_counts_drafts(self):
        pulls = [{'number': 1, 'draft': False, 'updated_at': '2027-01-02T08:00:00Z'},
                 {'number': 2, 'draft': True, 'updated_at': '2027-01-01T08:00:00Z'},
                 {'number': 3, 'draft': True, 'updated_at': '2027-01-02T08:00:00Z'}]
        got = n.idle(pulls, NOW)
        self.assertEqual([l.split(': ')[1] for l in got], ['#1', '#2'])


if __name__ == '__main__':
    unittest.main()
