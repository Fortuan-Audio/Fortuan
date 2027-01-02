#!/usr/bin/env python3
"""The watch against made-up releases: python3 tools/release-watch/test_watch.py"""
import unittest
from datetime import datetime, timedelta, timezone

import watch

NOW = datetime(2026, 12, 31, 10, 0, tzinfo=timezone.utc)
ZIPS = ('Fortuan-Native-1.871-build9-mac-universal.zip', 'Fortuan-Native-1.871-build9-windows-x64.zip')


def iso(t):
    return t.strftime('%Y-%m-%dT%H:%M:%SZ')


def run(conclusion='success', hours=5, event='workflow_dispatch', status='completed', attempt=1):
    return {'id': 7, 'status': status, 'conclusion': conclusion, 'event': event, 'head_branch': 'main', 'head_sha': 'abc',
            'run_attempt': attempt, 'created_at': iso(NOW - timedelta(hours=hours))}


class World:
    def __init__(self):
        self.now = NOW
        self.published = NOW - timedelta(hours=3)
        self.files = [watch.MANIFEST, *watch.INSTALLERS, *watch.LINUX, *watch.OS_FILES]
        self.zips = {n: {'size': 5, 'digest': 'sha256:aa'} for n in ZIPS}
        self.version = '1.871'
        self.history, self.job_list, self.models, self.changed, self.queued = {}, [], True, False, 0
        self.own = {}
        self.notes = []

    def latest(self):
        return {'tag_name': 'fortuan-1.871-build9', 'published_at': iso(self.published),
                'assets': [{'name': n, 'size': 1, 'id': 1} for n in self.files]}

    def manifest(self, asset):
        entry = lambda n: {'url': 'https://x/' + n, 'size': 5, 'sha256': 'aa'}
        return {'version': '1.871', 'build': 9, **entry(ZIPS[0]), 'win': entry(ZIPS[1])}

    def older(self): return self.zips
    def lists(self): return self.own
    def reachable(self, url): return True
    def runs(self, workflow): return self.history.get(workflow, [])
    def jobs(self, run_id): return self.job_list
    def build_run(self, number): return 7
    def has_asset(self, tag, name): return self.models
    def main_version(self): return self.version, NOW - timedelta(hours=8)
    def workflows_changed(self, sha): return self.changed
    def waiting(self, tag, before): return self.queued
    def job_messages(self, job): return self.notes


class Tests(unittest.TestCase):
    def test_all_clear(self):
        r = watch.look(World())
        self.assertEqual((r.problems, r.actions), ([], []))

    def test_missing_installer_starts_downloads(self):
        w = World()
        w.files.remove('Fortuan-macOS.pkg')
        self.assertEqual(watch.look(w).actions, [('dispatch', 'downloads.yml', {'tag': 'fortuan-1.871-build9'})])

    def test_missing_installer_gives_up_after_three(self):
        w = World()
        w.files.remove('Fortuan-macOS.pkg')
        w.history['downloads.yml'] = [run('failure', h) for h in (2, 3, 4)]
        r = watch.look(w)
        self.assertEqual(r.actions, [])
        self.assertIn('3 times', r.problems[0])

    def test_missing_macbook_app_starts_only_its_workflow(self):
        w = World()
        w.files.remove('Fortuan-OS-MacBook.pkg')
        self.assertEqual(watch.look(w).actions, [('dispatch', 'own-system-mac-app.yml', {'release_tag': 'fortuan-1.871-build9'})])

    def test_yesterdays_update_out_after_midnight_does_not_count_for_today(self):
        w = World()
        w.now = datetime(2026, 12, 31, 20, 0, tzinfo=timezone.utc)
        w.published = datetime(2026, 12, 31, 0, 50, tzinfo=timezone.utc)
        w.queued = 3
        self.assertTrue(watch.look(w).problems[-1].startswith('No update today'))

    def test_a_systems_own_list_names_a_missing_file(self):
        w = World()
        w.own = {'fortuan-native-manifest-mac.json': {'url': 'https://x/' + ZIPS[0], 'size': 5, 'sha256': 'aa'}}
        self.assertEqual(watch.look(w).problems, [])
        w.own['fortuan-native-manifest-mac.json']['url'] = 'https://x/gone.zip'
        self.assertIn('gets no update', watch.look(w).problems[0])

    def test_the_linux_list_and_a_replaced_list(self):
        w = World()
        w.own = {'fortuan-native-manifest-linux.json': {'linux': {'url': 'https://x/' + ZIPS[0], 'size': 5, 'sha256': 'aa'}},
                 'previous-1-fortuan-native-manifest-mac.json': {'url': 'https://x/gone.zip'}}
        self.assertEqual(watch.look(w).problems, [])

    def test_a_release_out_for_mac_only(self):
        w = World()
        both = w.manifest(None)
        del both['win']
        w.manifest = lambda asset: both
        self.assertEqual(watch.look(w).problems, [])

    def test_systems_published_one_by_one_carry_the_lowest_build(self):
        w = World()
        man = w.manifest(None)
        man['build'] = 8
        w.manifest = lambda asset: man
        self.assertEqual(watch.look(w).problems, [])
        man['build'] = 10
        self.assertIn('build 10', watch.look(w).problems[0])

    def test_a_red_linux_suite_is_reported(self):
        w = World()
        w.history['native-ui.yml'] = [run()]
        w.job_list = [{'name': 'linux', 'conclusion': 'failure', 'steps': [{}]}]
        self.assertIn('Linux test suite is red', watch.look(w).problems[0])

    def test_billing_lock_is_not_retried(self):
        w = World()
        w.version = '1.872'
        w.history['native-ui.yml'] = [run('failure', 2)]
        w.job_list = [{'id': 1, 'name': 'mac', 'conclusion': 'failure', 'steps': []}]
        w.notes = ['The job was not started because your account is locked due to a billing issue.']
        r = watch.look(w)
        self.assertEqual(r.actions, [])
        self.assertIn('billing', r.problems[0])

    def test_wrong_zip(self):
        w = World()
        w.zips[ZIPS[1]] = {'size': 5, 'digest': 'sha256:bb'}
        self.assertIn('differs', watch.look(w).problems[0])

    def test_model_gone(self):
        w = World()
        w.models = False
        self.assertEqual(watch.look(w).actions, [('dispatch', 'singer-models.yml', {})])

    def test_no_machine_is_asked_again(self):
        w = World()
        w.version = '1.872'
        w.history['native-ui.yml'] = [run('failure')]
        w.job_list = [{'name': 'mac', 'conclusion': 'failure', 'steps': []}]
        self.assertEqual(watch.look(w).actions, [('rerun', 7)])
        w.changed = True
        self.assertEqual(watch.look(w).actions, [])

    def test_real_failure_is_reported(self):
        w = World()
        w.version = '1.872'
        w.history['native-ui.yml'] = [run('failure')]
        w.job_list = [{'name': 'windows', 'conclusion': 'failure', 'steps': [{}]}]
        r = watch.look(w)
        self.assertEqual(r.actions, [])
        self.assertIn('windows', r.problems[0])

    def test_late_day(self):
        w = World()
        w.now = NOW.replace(hour=19, minute=30)   # 20:30 in Brussels
        w.published = NOW - timedelta(days=2)
        w.queued = 4
        self.assertTrue(watch.look(w).problems[-1].startswith('No update today'))


if __name__ == '__main__':
    unittest.main()
