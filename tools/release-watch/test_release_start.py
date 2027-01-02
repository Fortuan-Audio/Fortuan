#!/usr/bin/env python3
"""release_start.py: when a release starts by itself."""
import unittest
from datetime import datetime, timezone

import release_start as rs

NOW = datetime(2027, 1, 2, 20, 0, tzinfo=timezone.utc)
NOTES = 'v1.880 [new Mixer] A thing. It does.\n'


def pipe(status='success', sha='old', source='api', created='2027-01-02T16:00:00.000Z'):
    return {'status': status, 'sha': sha, 'source': source, 'created_at': created}


def decide(pipelines=[pipe()], notes=NOTES, out=False, version='1.880'):
    return rs.decide(version, notes, out, pipelines, 'new', NOW)[:2]


class Start(unittest.TestCase):
    def test_a_version_with_news_that_is_not_out_starts(self):
        self.assertEqual(decide(), (True, True))

    def test_out_only_numbers_main(self):
        self.assertEqual(decide(out=True), (False, True))

    def test_no_news_no_build(self):
        self.assertEqual(decide(version='1.881'), (False, False))

    def test_waits_for_a_running_build_but_not_for_its_own_schedule(self):
        self.assertEqual(decide([pipe('running')]), (False, False))
        self.assertEqual(decide([pipe('running', source='schedule'), pipe()]), (True, True))

    def test_a_failed_commit_is_not_built_again(self):
        self.assertEqual(decide([pipe('failed', sha='new')]), (False, False))

    def test_an_hour_between_builds(self):
        self.assertEqual(decide([pipe(created='2027-01-02T19:30:00.000Z')]), (False, False))

    def test_next_number(self):
        self.assertEqual(rs.following('1.880'), '1.881')
        self.assertEqual(rs.following('1.999'), '1.1000')


if __name__ == '__main__':
    unittest.main()
