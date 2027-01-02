import os, subprocess, sys, tempfile, unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'lessons'))
import check_lessons as c
import match as m


def repo(files):
    d = tempfile.mkdtemp()
    for path, body in files.items():
        os.makedirs(os.path.join(d, os.path.dirname(path)), exist_ok=True)
        with open(os.path.join(d, path), 'w') as f:
            f.write(body)
    g = lambda *a: subprocess.run(['git', '-C', d, '-c', 'user.name=t', '-c', 'user.email=t@t', *a], check=True, capture_output=True)
    g('init', '-q')
    g('add', '.')
    g('commit', '-q', '-m', 'start')
    return d


CARD = '''[{"id": "slide", "name": "Slide", "for": "x", "trick": "keep the picture", "why": "y", "proof": [{"where": "a", "number": "9 -> 6 ms"}],
 "check": "same picture", "adapt": ["what moves?"], "fits": {"paths": ["native/app/**/*.cpp"], "code": "::scroll\\\\("},
 "never": {"paths": ["native/**/*.cpp"], "pattern": "name\\\\.substr\\\\(0, \\\\d+\\\\)", "except": {"native/app/id.cpp": "an id"}, "say": "cuts a name"},
 "tried": [{"where": "native/app/arrange/ (one file)", "result": "better", "note": ""}, {"where": "native/app/mixer/", "result": "open", "note": ""}]}]'''


class Lessons(unittest.TestCase):
    def test_a_card_is_shown_where_it_fits_and_was_not_tried(self):
        d = repo({m.CARDS: CARD, 'native/app/notes/roll.cpp': 'bool Roll::scroll(e) {}', 'native/app/notes/plain.cpp': 'int x;',
                  'native/app/arrange/time.cpp': 'bool T::scroll(e) {}', 'native/app/mixer/row.cpp': 'bool Row::scroll(e) {}'})
        got = m.show(d, m.tracked(d))
        self.assertEqual([x['id'] for x, _ in got], ['slide'])
        # the arrangement has it already; an open try still counts as a place to try
        self.assertEqual(sorted(got[0][1]), ['native/app/mixer/row.cpp', 'native/app/notes/roll.cpp'])

    def test_what_a_card_forbids_fails_and_its_exception_passes(self):
        d = repo({m.CARDS: CARD, 'native/app/a.cpp': 'x = name.substr(0, 60);', 'native/app/id.cpp': 'x = name.substr(0, 10);',
                  'native/app/tests/a_test.cpp': 'x = name.substr(0, 60);', 'native/app/b.cpp': 'x = utf8::cut(name, 60);'})
        found = m.never(d)
        self.assertEqual(len(found), 1)
        self.assertTrue(found[0].startswith('native/app/a.cpp:1:'))

    def test_the_real_cards_are_whole_and_the_code_keeps_them(self):
        self.assertEqual(c.cards_ok(m.cards(ROOT)), [])
        self.assertEqual(m.never(ROOT), [])

    def test_a_card_without_a_number_is_refused(self):
        bad = [{'id': 'x', 'name': 'X', 'for': 'a', 'trick': 'b', 'why': 'c', 'proof': [{'where': 'a'}], 'check': 'd', 'adapt': ['e'], 'tried': [{'where': 'a', 'result': 'maybe'}]}]
        said = ' '.join(c.cards_ok(bad))
        self.assertIn('no measured proof', said)
        self.assertIn('"maybe"', said)

    def test_a_problem_in_words_finds_its_card_and_a_place_that_does_it_already_is_no_candidate(self):
        real = m.cards(ROOT)
        self.assertEqual(m.find(real, ['scroll', 'redraws', 'everything'])[0]['id'], 'kept-picture')
        kept = next(c for c in real if c['id'] == 'kept-picture')
        self.assertTrue(m.tried_there(kept, 'native/app/mixer/stage.h'))
        self.assertIn('Do not use it when', m.say_card(kept, ['x']))

    def test_answers_and_gains_are_read_from_commit_messages(self):
        log = 'Notes slide\n\nBetter: a scrolled frame, 9 ms -> 6 ms\nLesson: kept-picture used, 9 -> 6 ms\nLesson: one-ahead does not fit: nothing to guess\nLesson: vague'
        self.assertEqual(m.said(log), [('kept-picture', 'used, 9 -> 6 ms'), ('one-ahead', 'does not fit: nothing to guess')])
        self.assertAlmostEqual(m.gain('30 scroll steps, 4,871 -> 243 ms'), 4871 / 243)
        self.assertEqual(m.gain('Mac closed -> opens'), 0)


if __name__ == '__main__':
    unittest.main()
