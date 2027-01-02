#!/usr/bin/env python3
"""Lessons travel (Ilja, 2 January 2027): what was learned in one part of Fortuan is shown where it may help next.

The cards are in docs/lessons/cards.json (how to write one: docs/lessons/README.md). No AI, no clock, a second at most.

  python3 tools/lessons/match.py             the cards that fit the files this branch changes, not tried there yet
  python3 tools/lessons/match.py a.cpp b/    the same for these files or folders
  python3 tools/lessons/match.py --find slow scroll   the other way round: a problem in words looks for a card that solved it
  python3 tools/lessons/match.py --sweep [card]   every place in the code where a card could fit
  python3 tools/lessons/match.py --check     exit 1 when the code does what a card says never to do (before_merge runs this)
  python3 tools/lessons/match.py --said      answers threads left in commit messages: "Lesson: <card> used, 9 -> 6 ms"
                                             or "Lesson: <card> does not fit: why" (they go into the card's tried list)
  python3 tools/lessons/match.py --harvest [days]   the "Better:" lines with the biggest gains: where the next card may come from"""
import fnmatch, json, os, re, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
CARDS = 'docs/lessons/cards.json'
MOST = 5   # cards shown at once: more than a few are not read
SAID = re.compile(r'^Lesson: ([a-z0-9-]+) (used\b.*|does not fit: .+)$', re.M)
BETTER = re.compile(r'^Better: (.+)$', re.M)
NUMBER = re.compile(r'(\d[\d,]*\.?\d*)')


def cards(root=ROOT):
    with open(os.path.join(root, CARDS), encoding='utf-8') as f:
        return json.load(f)


def git(root, *a):
    r = subprocess.run(['git', '-C', root, *a], capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else ''


def tracked(root):
    return [p for p in git(root, 'ls-files').split('\n') if p]


def changed(root):
    out = git(root, 'diff', '--name-only', 'origin/main...HEAD') + git(root, 'diff', '--name-only', 'HEAD')
    return sorted({p for p in out.split('\n') if p})


def under(path, globs):
    # '**/' also stands for no folder at all, as people expect
    return any(fnmatch.fnmatch(path, g) or fnmatch.fnmatch(path, g.replace('**/', '')) for g in globs)


def text(root, path):
    try:
        with open(os.path.join(root, path), encoding='utf-8', errors='replace') as f:
            return f.read()
    except OSError:
        return ''


def wins(card):
    return sum(1 for t in card.get('tried', []) if t['result'] == 'better')


def proven(card):
    """Better in two places: the shared rule can be seen (two examples, Gick and Holyoak). It is still a guess in a third."""
    return wins(card) >= 2


def tried_there(card, path):
    """A place counts as tried when a tried entry names the file or a folder it lies in, with a result."""
    if path in card.get('already', []):   # the place does this already: not a candidate
        return True
    for t in card.get('tried', []):
        if t['result'] == 'open':
            continue
        for word in t['where'].replace(',', ' ').split():
            if '/' in word and (path == word or path.startswith(word.rstrip('/') + '/')):
                return True
    return False


def fits(card, path, body):
    f = card.get('fits')
    if not f or not under(path, f['paths']):
        return False
    return not f.get('code') or re.search(f['code'], body) is not None


def show(root, paths):
    """[(card, [files])], proven cards first, MOST at most."""
    out = []
    for c in cards(root):
        hit = [p for p in paths if fits(c, p, text(root, p)) and not tried_there(c, p)]
        if hit:
            out.append((c, hit))
    out.sort(key=lambda x: (not proven(x[0]), -len(x[1])))
    return out[:MOST]


def never(root, files=None):
    """Lines that do what a card says never to do."""
    found = []
    files = tracked(root) if files is None else files
    for c in cards(root):
        n = c.get('never')
        if not n:
            continue
        rule = re.compile(n['pattern'])
        for p in files:
            if not under(p, n['paths']) or '/tests/' in p or p in n.get('except', {}):
                continue
            for i, line in enumerate(text(root, p).split('\n'), 1):
                if rule.search(line):
                    found.append(f'{p}:{i}: {n["say"]} (lesson "{c["id"]}")')
    return found


def said(log):
    return [(m.group(1), m.group(2)) for m in SAID.finditer(log)]


def gain(line):
    """How many times better a "Better:" line says it got, 0 when it has no two numbers."""
    parts = re.split(r'->|→', line)
    if len(parts) < 2:
        return 0.0
    a, b = NUMBER.findall(parts[-2]), NUMBER.findall(parts[-1])
    if not a or not b:
        return 0.0
    x, y = float(a[-1].replace(',', '')), float(b[0].replace(',', ''))
    return max(x, y) / min(x, y) if min(x, y) > 0 else 0.0


def say_card(c, files):
    tries = c.get('tried', [])
    good = [t['where'] for t in tries if t['result'] == 'better']
    bad = [f'{t["where"]} ({t["note"]})' for t in tries if t['result'] in ('worse', 'same')]
    lines = [f'  {c["name"]}  [{c["id"]}, {"better in " + str(len(good)) + " places" if proven(c) else "seen once"}]',
             f'    {c["trick"]}',
             f'    Why it works: {c["why"]}',
             f'    May fit: {", ".join(files[:4])}{" and more" if len(files) > 4 else ""}']
    if c.get('needs'):
        lines.append(f'    It needs: {"; ".join(c["needs"])}')
    if c.get('not_when'):
        lines.append(f'    Do not use it when: {"; ".join(c["not_when"])}')
    lines.append('    To adapt it, answer: ' + ' '.join(c['adapt']))
    if c.get('own'):
        lines.append(f'    Yours to set: {c["own"]}')
    lines.append(f'    Take its check along: {c["check"]}')
    if bad:
        lines.append(f'    Did not work: {"; ".join(bad)}')
    lines.append(f'    Then say so in a commit message: "Lesson: {c["id"]} used, <before> -> <after>" or "Lesson: {c["id"]} does not fit: <why>"')
    return '\n'.join(lines)


def find(cards_, words):
    """Cards whose situation, trick or reason holds the words of a problem, most words first."""
    words = [w.lower() for w in words if len(w) > 2]
    out = []
    for c in cards_:
        hay = ' '.join([c['name'], c['for'], c['trick'], c['why']] + c.get('traps', [])).lower()
        n = sum(1 for w in words if w in hay)
        if n:
            out.append((n, wins(c), c))
    out.sort(key=lambda x: (-x[0], -x[1]))
    return [c for _, _, c in out[:MOST]]


def main(args):
    if args[:1] == ['--find']:
        for c in find(cards(ROOT), args[1:]):
            print(say_card(c, ['(you say where)']) + '\n')
        return 0
    if args[:1] == ['--check']:
        found = never(ROOT)
        print('\n'.join(found))
        return 1 if found else 0
    if args[:1] == ['--sweep']:
        files = tracked(ROOT)
        for c in cards(ROOT):
            if len(args) > 1 and c['id'] != args[1]:
                continue
            hit = [p for p in files if '/tests/' not in p and fits(c, p, text(ROOT, p))]
            print(f'{c["id"]}: {len(hit)} places could fit, {sum(tried_there(c, p) for p in hit)} of them tried')
            for p in hit:
                print(f'  {"tried" if tried_there(c, p) else "open "} {p}')
        return 0
    if args[:1] == ['--said']:
        known = {c['id'] for c in cards(ROOT)}
        for card, what in said(git(ROOT, 'log', '--format=%h %s%n%b', '-n', '400')):
            print(f'{card}{"" if card in known else " (no such card)"}: {what}')
        return 0
    if args[:1] == ['--harvest']:
        days = args[1] if len(args) > 1 else '7'
        lines = sorted(set(BETTER.findall(git(ROOT, 'log', f'--since={days}.days', '--format=%b'))), key=gain, reverse=True)
        for line in lines[:25]:
            print(f'{gain(line):8.1f}x  {line}')
        return 0
    paths = []
    for a in args:
        rel = os.path.relpath(os.path.abspath(a), ROOT)
        paths += [p for p in tracked(ROOT) if p == rel or p.startswith(rel.rstrip('/') + '/')]
    got = show(ROOT, paths or changed(ROOT))
    if got:
        print('Lessons from other parts of Fortuan that may fit what you are changing (docs/lessons/README.md):\n')
        print('\n\n'.join(say_card(c, files) for c, files in got))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
