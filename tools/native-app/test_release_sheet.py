#!/usr/bin/env python3
"""release_sheet.py against releases that are a list in memory."""
import sys

sys.dont_write_bytecode = True
from release_sheet import apply, sheet


class Fake:
    def __init__(self, sheets):
        self.kept = sheets
        self.rel = [{'id': 1, 'tag_name': 'fortuan-1.873-build2008', 'body': 'Built from abc.'},
                    {'id': 2, 'tag_name': 'fortuan-1.871-build1899', 'body': 'Old.'},
                    {'id': 3, 'tag_name': 'older-versions', 'body': 'Files.'}]

    def sheets(self):
        return self.kept

    def releases(self):
        return self.rel

    def write(self, rid, text):
        self.rel[rid - 1]['body'] = text


kept, copies = sheet({'headline': 'Ears ', 'lines': [{'s': 'One.', 'on': True}, {'s': 'Two.', 'on': False}],
                      'pictures': [{'stock': '6-mixer.jpg', 'caption': 'The [Mixer]'}, {'asset': 'x1'}]},
                     '1.873', {'x1': '/tmp/a.PNG'})
assert kept['lines'] == ['One.'] and copies == {'docs/releases/1.873/1.png': '/tmp/a.PNG'}
gh = Fake([kept])
assert apply(gh, 'o/r') == ['fortuan-1.873-build2008']
text = gh.rel[0]['body']
assert '## Ears' in text and '- One.' in text and 'Two.' not in text and text.endswith('Built from abc.')
assert 'https://github.com/o/r/raw/main/docs/store/6-mixer.jpg' in text
assert gh.rel[1]['body'] == 'Old.' and gh.rel[2]['body'] == 'Files.'
assert apply(gh, 'o/r') == []  # twice changes nothing
gh.kept = [dict(kept, headline='Voices')]
apply(gh, 'o/r')
assert gh.rel[0]['body'].count('<!-- builds-central -->') == 1 and 'Ears' not in gh.rel[0]['body']
for bad in (lambda: sheet({'pictures': [{'asset': 'y'}]}, '1.873', {}), lambda: sheet({}, '../x', {})):
    try:
        bad()
        raise SystemExit('accepted')
    except ValueError:
        pass
print('release_sheet: all passed')
