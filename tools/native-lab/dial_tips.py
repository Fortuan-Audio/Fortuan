#!/usr/bin/env python3
"""One sentence for every dial: what you hear when you turn it up. The sentences are in dial_tips.json
({"fx:type" or "inst:type": {key: sentence}}); this puts them into native/app/devices/catalog.json ("t").

  dial_tips.py           write them (run again after a merge conflict in catalog.json: take theirs, then this)
  dial_tips.py --check   change nothing; fail if catalog.json does not hold them
  dial_tips.py --left [fx:type ...]   dials still without a sentence
"""
import json, os, sys

H = os.path.dirname(os.path.abspath(__file__))
CAT = os.path.join(H, '../../native/app/devices/catalog.json')
TIPS = os.path.join(H, 'dial_tips.json')


def main():
    tips = json.load(open(TIPS, encoding='utf-8'))
    raw = open(CAT, encoding='utf-8').read()
    cat = json.loads(raw)
    devs = {f'{kind}:{e["type"]}': e for kind in ('fx', 'inst') for e in cat[kind]}
    if '--left' in sys.argv:
        want = [a for a in sys.argv[1:] if not a.startswith('-')] or list(devs)
        for d in want:
            left = [f'{p["k"]}={p["l"]}' for p in devs[d]['p'] if not p.get('t')]
            if left: print(d, len(left), ', '.join(left))
        return 0
    stale, lost = [], []
    for d, ts in tips.items():
        ps = {p['k']: p for p in devs.get(d, {}).get('p', [])}
        for k, t in ts.items():
            if k not in ps: lost.append(f'{d}.{k}')
            elif ps[k].get('t') != t:
                stale.append(f'{d}.{k}')
                ps[k]['t'] = t
    total = sum(len(e['p']) for e in devs.values())
    have = sum(1 for e in devs.values() for p in e['p'] if p.get('t'))
    for x in lost: print('no such dial:', x)
    if '--check' in sys.argv:
        for x in stale[:20]: print('not in catalog.json (run tools/native-lab/dial_tips.py):', x)
        print(f'{have} of {total} dials have a sentence')
        return 1 if stale else 0  # a dial another change took away is only listed
    out = json.dumps(cat, ensure_ascii=False, separators=(',', ':'))
    open(CAT, 'w', encoding='utf-8').write(out + ('\n' if raw.endswith('\n') else ''))
    print(f'{len(stale)} written; {have} of {total} dials have a sentence')
    return 1 if lost else 0


if __name__ == '__main__':
    sys.exit(main())
