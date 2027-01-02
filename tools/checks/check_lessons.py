#!/usr/bin/env python3
"""A lesson that can be said as a pattern is not forgotten: the code never does again what a card in docs/lessons/cards.json
says never to do (tools/lessons/match.py --check), and the cards themselves can be read."""
import os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'lessons'))
import match  # noqa: E402

NEEDS = ('id', 'name', 'for', 'trick', 'why', 'proof', 'check', 'adapt', 'tried')
RESULTS = ('better', 'worse', 'same', 'open')


def cards_ok(cards):
    found, seen = [], set()
    for c in cards:
        name = c.get('id', '?')
        found += [f'card "{name}" has no "{k}"' for k in NEEDS if not c.get(k)]
        if name in seen or not re.fullmatch(r'[a-z0-9-]+', name):
            found.append(f'card "{name}": its id is taken or is not small letters, digits and dashes')
        seen.add(name)
        found += [f'card "{name}": a try says "{t.get("result")}", not one of {", ".join(RESULTS)}' for t in c.get('tried', []) if t.get('result') not in RESULTS]
        for key in ('fits', 'never'):
            rule = (c.get(key) or {}).get('code' if key == 'fits' else 'pattern')
            try:
                re.compile(rule or '')
            except re.error as e:
                found.append(f'card "{name}": its {key} pattern cannot be read: {e}')
        found += [f'card "{name}": "{k}" names {x}, which is not a file here' for k in ('already',) for x in c.get(k, []) if not os.path.exists(os.path.join(ROOT, x))]
        if not any(p.get('number') for p in c.get('proof', [])):
            found.append(f'card "{name}" has no measured proof: a lesson without a number is not a card')
    return found


def main():
    try:
        cards = match.cards(ROOT)
    except (OSError, ValueError) as e:
        print(f'{match.CARDS} cannot be read: {e}')
        return 1
    found = cards_ok(cards) + match.never(ROOT)
    print('\n'.join(found))
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
