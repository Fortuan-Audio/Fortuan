#!/usr/bin/env python3
"""The dials of 27 Dec 2026 for the echoes, put into native/app/devices/catalog.json:

  etape           nine more machines and three more kinds of warmth; the colour: Low, Mid and High of every echo, what each trip
                  round the loop adds to them, and where the three bands sit; whether Lean moves each echo further or all alike
  delay, tdelay   Swing and Lean (native/engine/core/echo_groove.h)

At their defaults the new dials do nothing, and every preset gets them there, so all presets sound as before. Presets of its own
are added only when Ilja has marked them good (GOOD).

  python3 tools/native-lab/echo_character.py            adds what catalog.json lacks
  python3 tools/native-lab/echo_character.py --check    says what it would change, writes nothing

catalog.json is one line, so two branches that change it always conflict: take the other side's file, then run this again."""
import json, os, sys

PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'native', 'app', 'devices', 'catalog.json')


def dial(k, label, lo, hi, default, unit, log=0):
    return {'dial': True, 'k': k, 'l': label, 's': [lo, hi, default, unit, log]}


GROOVE = [dial('swing', 'Swing', -100, 100, 0, '%'), dial('lean', 'Lean', -100, 100, 0, '%')]
DIALS = {
    'delay': GROOVE,
    'tdelay': GROOVE,
    'etape': [dial('cl', 'Low', -12, 12, 0, 'dB'), dial('cm', 'Mid', -12, 12, 0, 'dB'), dial('ch', 'High', -12, 12, 0, 'dB'),
              dial('el', 'Low per trip', -6, 6, 0, 'dB'), dial('em', 'Mid per trip', -6, 6, 0, 'dB'), dial('eh', 'High per trip', -6, 6, 0, 'dB'),
              dial('cfl', 'Low from', 60, 800, 200, 'Hz', 1), dial('cfm', 'Mid at', 200, 6000, 1000, 'Hz', 1), dial('cfh', 'High from', 1500, 14000, 4000, 'Hz', 1)],
}
OPTIONS = {('etape', 'mach'): ['Oil', 'Ensemble', 'Drum', 'Portable', 'Phone', 'Radio', 'Press', 'Burnt', 'Rack'], ('etape', 'wtype'): ['Press', 'Burn', 'Bits']}
CHOICES = {'etape': [{'chk': False, 'k': 'leanw', 'l': 'Lean moves', 'o': [['each', 'Each further'], ['row', 'All alike']]}]}   # the first is what songs before it have
DESC = {'etape': 'Tape and analogue echo: sixteen machines, five ways of working, one of them with eight heads on one loop.'}
GOOD = {   # type: [(id, name, what differs from a new device)]; Ilja's marks of 27 to 29 Dec 2026
    'etape': [
        # Ghost (2 Jan 2027, from a producers' video): a delay of a few thousandths of a second that slowly sways, heard as phase and width, not as an echo
        ('gh-wide', 'Ghost|Wide phase', dict(mach='Clean', sync='free', time=2.5, rep=0, blend=35, warm=0, fade=0, lowc=20, highc=20000, drag=19, drate=0.12, dshape='Sine', dlink=100, offset=3, spread=150)),
        ('gh-crack', 'Ghost|Bending and cracking', dict(mach='Clean', sync='free', time=6, rep=0, blend=40, warm=0, fade=0, lowc=20, highc=20000, drag=75, drate=0.3, dshape='Sine', dlink=100, offset=4, spread=120)),
        ('gh-ring', 'Ghost|Hollow ring', dict(mach='Clean', sync='free', time=1.6, rep=55, blend=35, warm=0, fade=0, lowc=40, highc=16000, drag=8, drate=0.15, dshape='Sine', dlink=0, offset=0, spread=0, level=2)),
        ('c-walkman', 'Machines|A walkman answers', dict(mach='Portable', mode='Bounce', sync='dotted', note='1/8', noteR='1/16', rep=50, lowc=200, highc=9000, warm=45, spread=90, drag=45, blend=50)),
        ('c-burnt', 'Machines|Burnt amp, laid back', dict(mach='Burnt', sync='note', note='1/4', swing=45, rep=48, lean=25, lowc=260, highc=5000, warm=70, spread=80, blend=47, leanw='row')),
        ('c-pedal', 'Machines|Chorus pedal on the offbeat', dict(mach='Ensemble', sync='dotted', note='1/8', rep=42, lowc=260, highc=8000, warm=35, spread=130, blend=33)),
        ('c-bloom', 'Colour|Only the middle stays', dict(mach='Reel', mode='Bounce', sync='note', note='1/8', noteR='1/4', rep=68, lowc=180, highc=12000, warm=30, el=-5, em=2, eh=-5, cfl=350, cfm=900, cfh=2600, spread=100, blend=42)),
        ('c-sink', 'Colour|Sinking under water', dict(mach='Reel', sync='triplet', note='1/2', rep=62, lowc=240, highc=12000, warm=35, el=1, em=0, eh=-6, cfh=1800, drag=45, spread=110, blend=39)),
    ],
    'delay': [
        ('g-sway-dark', 'Groove|Swaying answer, dark', dict(time=.25, feedback=58, mix=51, lowcut=60, highcut=2800, blo=160, bhi=900, blv=6, swing=60, sync='1/8 dotted', ping=True, part='band')),
        ('g-sway-triplet', 'Groove|Swaying answer in triplets', dict(time=.25, feedback=58, mix=50, lowcut=20, highcut=20000, blo=320, bhi=2200, blv=6, swing=0, sync='1/4 triplet', ping=True, part='band')),
    ],
    'tdelay': [
        ('g-push', 'Groove|Tape that pushes', dict(sync='1/4 triplet', feedback=27, lean=-25, lowcut=260, highcut=5000, drive=15, tape=40, wow=35, width=80, mix=32)),
    ],
}


def main():
    check = '--check' in sys.argv
    text = open(PATH, encoding='utf-8').read()
    cat = json.loads(text)
    assert json.dumps(cat, separators=(',', ':'), ensure_ascii=False) == text, 'catalog.json is not in its plain one-line form'
    for d in cat['fx']:
        t = d['type']
        d['desc'] = DESC.get(t, d['desc'])
        for q in DIALS.get(t, []):
            if not any(x['k'] == q['k'] for x in d['p']):
                d['p'].append(q)
            for p in d['presets']:
                p['v'].setdefault(q['k'], q['s'][2])
        for q in CHOICES.get(t, []):
            if not any(x['k'] == q['k'] for x in d['sel']):
                d['sel'].append(q)
            for p in d['presets']:
                p['v'].setdefault(q['k'], q['o'][0][0])
        for s in d['sel']:
            for o in OPTIONS.get((t, s['k']), []):
                if [o, o] not in s['o']:
                    s['o'].append([o, o])
        have = {p['id'] for p in d['presets']}
        for i, name, v in GOOD.get(t, []):
            if i not in have:
                d['presets'].append({'id': i, 'name': name, 'v': {**{q['k']: q['s'][2] for q in d['p']}, **{q['k']: q.get('def', q['o'][0][0] if q['o'] else False) for q in d['sel'] if q['k'] != 'empty'}, **v}})
    out = json.dumps(cat, separators=(',', ':'), ensure_ascii=False)
    print('nothing to change' if out == text else 'would change it' if check else 'changed')
    if out != text and not check:
        open(PATH, 'w', encoding='utf-8').write(out)


if __name__ == '__main__':
    main()
