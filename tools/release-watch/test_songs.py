import io, json, unittest, zipfile

import songs as s


def archive(version):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w') as z:
        z.writestr('songs-out/scoreboard.json', json.dumps({'version': version}))
    return b.getvalue()


class Songs(unittest.TestCase):
    def test_only_what_is_clearly_worse_is_named(self):
        old = {'cpu': 0.2, 'delayMs': 0.0, 'memoryMB': 500, 'downloadMB': 88}
        self.assertEqual(s.worse(old, {'cpu': 0.24, 'delayMs': 0.0, 'memoryMB': 560, 'downloadMB': 90}), [])
        self.assertEqual([k for k, _, _ in s.worse(old, {'cpu': 0.3, 'delayMs': 1.3, 'memoryMB': 700, 'downloadMB': 99})],
                         ['delayMs', 'cpu', 'memoryMB', 'downloadMB'])

    def test_a_number_that_was_not_measured_is_not_compared(self):
        self.assertEqual(s.worse({'startSec': None}, {'startSec': 9}), [])

    def test_it_compares_with_the_version_before_not_with_a_rerun(self):
        jobs = [{'name': 'songs', 'status': 'success', 'id': n, 'artifacts_file': {}} for n in (3, 2, 1)]
        for j in jobs:
            j['artifacts_file'] = {'size': 1}
        zips = {3: archive('1.878'), 2: archive('1.877'), 1: archive('1.876')}

        def fetch(url):
            return json.dumps(jobs).encode() if 'per_page' in url else zips[int(url.split('/')[-2])]
        pick = lambda v: json.loads(s.before(v, fetch).read('songs-out/scoreboard.json'))['version']
        self.assertEqual(pick('1.878'), '1.877')
        self.assertEqual(pick('1.879'), '1.878')


if __name__ == '__main__':
    unittest.main()
