import unittest
from datetime import datetime, timedelta, timezone

import pulse

NOW = datetime(2027, 1, 2, 12, tzinfo=timezone.utc)


class Pulse(unittest.TestCase):
    def test_a_watcher_that_went_quiet_or_never_ran_is_named(self):
        got = pulse.silent({'tests': NOW - timedelta(hours=1), 'bugs': NOW - timedelta(hours=73)}, NOW)
        self.assertEqual(len(got), 2)
        self.assertIn('SYSTEM=bugs', got[0])
        self.assertIn('SYSTEM=installed', got[1])

    def test_all_heard_from(self):
        self.assertEqual(pulse.silent({n: NOW for n in pulse.WATCHERS}, NOW), [])


if __name__ == '__main__':
    unittest.main()
