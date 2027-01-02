import unittest

import build_times as b

LOG = '''2027-01-02T05:00:00.1Z 00O \x1b[0KRunning
2027-01-02T05:05:00.1Z 01O == install
2027-01-02T05:25:00.1Z 01O == compile
2027-01-02T05:50:00.1Z 01O == test and package
2027-01-02T05:55:00.1Z 00O done'''


def job(name, status='success', minutes=55, why=None):
    return {'id': 1, 'name': name, 'status': status, 'duration': minutes * 60, 'failure_reason': why}


class Times(unittest.TestCase):
    def test_steps(self):
        self.assertEqual(b.steps(LOG), [('start', 5), ('install', 20), ('compile', 25), ('test and package', 5)])
        self.assertEqual(b.steps(''), [])

    def test_out_of_time_in_a_passed_run(self):
        got = b.judge([job('windows', 'failed', 125, 'job_token_expired')], {}, {})
        self.assertIn('ran out of time after 125 min', got[0])

    def test_half_of_it_is_setup(self):
        got = b.judge([job('windows-build')], {}, {1: LOG})
        self.assertEqual(got, ['windows-build: 25 of 55 min went into setting up, not building'])

    def test_near_the_limit_and_slower_than_usual(self):
        got = b.judge([job('windows', minutes=35)], {'windows': [700, 800, 900]}, {})
        self.assertEqual(len(got), 2)
        self.assertIn('35 of the 40 min', got[0])

    def test_all_well(self):
        self.assertEqual(b.judge([job('mac', minutes=30), job('linux', 'canceled', 1)], {'mac': [1800] * 3}, {}), [])


if __name__ == '__main__':
    unittest.main()
