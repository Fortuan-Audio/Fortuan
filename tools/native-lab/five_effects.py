#!/usr/bin/env python3
"""Move, Distort, Widen, Chop, the plate's sheets, one note and tape speed for Voice, Back in for the Rack (Ilja, 28 Dec 2026): their dials, choices and presets in
native/app/devices/catalog.json. Run again after a conflict in that file; run twice it changes nothing.

  five_effects.py            writes them
  five_effects.py --check    only says what would change

The engine: native/engine/core/dev_move.h, dev_heat.h, dev_widen.h, dev_chop.h, dev_hall.h, dev_voice.h, dev_rack.h."""
import json
import sys

from creative_time import PATH, choice, device, dial, upgrade


def tick(k, label, on, tip):
    return {'chk': True, 'k': k, 'l': label, 'o': [], 'def': '1' if on else False, 't': tip}


NOTES = [('1/16', '1/16'), ('1/8T', '1/8 triplet'), ('1/8', '1/8'), ('1/8d', '1/8 dotted'), ('1/4', '1/4'), ('1/2', '1/2'), ('1', '1 bar'), ('2', '2 bars')]

STEPS = (100, 20, 70, 20, 100, 40, 10, 60)


def steps(*s):
    return {'s%d' % (i + 1): v for i, v in enumerate(s)}


# -------------------------------------------------------------------------------------------- Move (dev_move.h)
MOVE = device(
    'move', 'Move', '#b79cf7', 'Modulation',
    'One mover drives a filter, a phaser, the sides and the level together: a wave, steps, how loud it is, every hit or chance',
    [dial('swing', 'Swing', 0, 100, 0, '%'), dial('edge', 'Edge', 0, 100, 70, '%'),
     dial('fil', 'Filter', 0, 100, 55, '%'), dial('pha', 'Phaser', 0, 100, 0, '%'), dial('pan', 'Sides', 0, 100, 35, '%'), dial('vol', 'Level', 0, 100, 0, '%'),
     dial('freq', 'Frequency', 80, 12500, 1300, 'Hz', 1), dial('res', 'Resonance', 0, 100, 30, '%'), dial('warm', 'Warmth', 0, 100, 20, '%')]
    + [dial('s%d' % (i + 1), 'Step %d' % (i + 1), 0, 100, v, '%') for i, v in enumerate(STEPS)],
    [choice('drv', 'Moved by', [('wave', 'Wave'), ('steps', 'Steps'), ('loud', 'Loudness'), ('hits', 'Hits'), ('chance', 'Chance')], 'wave'),
     choice('rate', 'Speed', NOTES, '1/4'),
     tick('opp', 'Opposite sides', False, 'The right side moves the other way')],
    [('river', 'Slow|Slow river', dict(rate='1', edge=90, pha=45, pan=30, freq=1300)),
     ('tidepool', 'Slow|Two bars open', dict(rate='2', edge=100, fil=60, pan=0, freq=1600, res=25)),
     ('opposite', 'Slow|One ear opens, one closes', dict(rate='1', edge=90, fil=45, pan=0, freq=1800, opp='1')),
     ('gaps', 'Slow|Three gaps wander', dict(rate='1', edge=100, fil=0, pha=75, pan=0, warm=10)),
     ('hitphase', 'Hits|Hits turn the phaser', dict(drv='hits', edge=45, fil=0, pha=80, pan=40, warm=10)),
     ('gate', 'Steps|Chopped in eighths', dict(drv='steps', rate='1/8', edge=5, fil=0, pan=0, vol=100, warm=10, **steps(100, 0, 100, 100, 0, 100, 0, 100))),
     ('lamp', 'Chance|Loose lamp', dict(drv='chance', rate='1/8', edge=40, fil=45, pha=50, pan=60, vol=25, freq=1650, res=35, warm=15)),
     ('dice', 'Chance|A new place every beat', dict(drv='chance', rate='1/4', edge=15, fil=60, pan=50, freq=1700, res=45))],
    'river')

# -------------------------------------------------------------------------------------------- Distort (dev_heat.h)
HEAT = device(
    'heat', 'Distort', '#ff9a3c', 'Colour & distortion',
    'Squash, then heat, then tone: five algorithms bend the sound, the loudness stays put, the highs stay soft and the lows can stay clean',
    [dial('squash', 'Squash', 0, 100, 20, '%'), dial('heat', 'Heat', 0, 100, 40, '%'), dial('soft', 'Soft highs', 0, 100, 60, '%'),
     dial('low', 'Low', -12, 12, 0, 'dB'), dial('mid', 'Middle', -12, 12, 0, 'dB'), dial('high', 'High', -12, 12, 0, 'dB'),
     dial('mix', 'Mix', 0, 100, 100, '%'), dial('out', 'Output', -24, 24, 0, 'dB'),
     # Crush and Echo (30 Dec 2026, heat_crush.h): all rest at 0
     dial('crush', 'Note crush', 0, 100, 0, '%'), dial('grit', 'Grit', 0, 100, 0, '%'), dial('shadow', 'Shadow', 0, 100, 0, '%'),
     dial('echo', 'Echo', 0, 100, 0, '%'), dial('bend', 'Bend', 0, 100, 0, '%'), dial('feed', 'Repeats', 0, 100, 35, '%')],
    [choice('note', 'Note', [(n.lower().replace('#', 's'), n) for n in ('C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B')], 'c'),
     choice('etime', 'Echo time', [('1/16', '1/16'), ('1/8T', '1/8 triplet'), ('1/8', '1/8'), ('1/8d', '1/8 dotted'), ('1/16d', '1/16 dotted'), ('1/4', '1/4'), ('1/2', '1/2')], '1/8d'),
     choice('rel', 'Lets go', [('fast', 'Fast'), ('slow', 'Slow')], 'fast'),
     choice('metal', 'Algorithm', [('clay', 'Soft'), ('iron', 'Warm'), ('copper', 'Smooth'), ('glass', 'Sharp'), ('coal', 'Rough')], 'clay'),
     tick('lows', 'Keep lows clean', False, 'Nothing below 130 Hz is bent or squashed')],
    # Ilja, 30 Dec: the first ones were sharp and hissed; softer on top and at the same time harder. So: more heat, less middle, Soft highs
    [('warm', 'Warm|Warm hands', dict(squash=40, heat=70, low=2, mid=.5, soft=55, out=-2)),
     ('desk', 'Warm|Old copper desk', dict(squash=30, rel='slow', heat=78, metal='copper', low=1.5, soft=55, out=-1)),
     ('blanket', 'Warm|Under a wool blanket', dict(squash=35, rel='slow', heat=65, low=2, high=-3, soft=70, out=-1)),
     ('voice', 'Voice|Voice in front', dict(squash=50, rel='slow', heat=48, metal='iron', low=1, mid=-.5, soft=65, out=-2)),
     ('whisper', 'Voice|A whisper up close', dict(squash=88, heat=55, low=3.5, mid=-2.5, soft=65, mix=85, out=-2.5)),
     ('radio', 'Voice|Through a small radio', dict(squash=60, heat=75, metal='iron', low=-12, mid=5, high=-5, soft=80, out=-5)),
     ('room', 'Drums|Room falls down', dict(squash=90, heat=68, metal='coal', lows='1', low=1, mid=-3, soft=60, mix=65, out=-1.5)),
     ('snap', 'Drums|Thick snare', dict(squash=50, heat=58, metal='iron', lows='1', low=1, mid=-1.5, soft=55, mix=80, out=-1.5)),
     ('brick', 'Drums|Pressed into a brick', dict(squash=80, heat=72, lows='1', low=2, mid=-4, soft=60, mix=85, out=-2)),
     ('edge', 'Whole song|A firm hand', dict(squash=30, heat=62, metal='iron', lows='1', soft=55, mix=65, out=-1.5)),
     ('dust', 'Whole song|A little dust', dict(squash=25, heat=88, metal='coal', lows='1', mid=1, soft=65, mix=50, out=-1.5)),
     ('growl', 'Bass|Growl above the bass', dict(squash=35, heat=82, metal='coal', lows='1', mid=-.5, high=-1, soft=70, out=-2.5)),
     ('fuzz', 'Bass|Everything burns', dict(squash=40, heat=100, metal='coal', low=3, mid=-1, high=-2, soft=60, out=-2)),
     ('clean', 'Clean|Only the squash', dict(squash=95, heat=0, low=1, soft=60, out=-1.5)),
     ('tuned', 'Crush|Tuned to C', dict(squash=20, heat=25, soft=30, crush=55, out=-1)),
     ('phoneline', 'Crush|Old line, quiet parts clear', dict(squash=30, heat=20, soft=40, grit=65, out=0)),
     ('under', 'Crush|A second voice under it', dict(squash=25, heat=55, soft=55, shadow=55, crush=20, out=-1)),
     ('bender', 'Echo|The echo bends it', dict(squash=25, heat=60, soft=50, echo=30, bend=55, feed=45, out=0)),
     ('swamp', 'Echo|Falling down a pipe', dict(squash=30, heat=55, metal='coal', soft=45, crush=45, echo=40, bend=75, feed=70, etime='1/16d', out=-1))],
    'warm')

# -------------------------------------------------------------------------------------------- Widen (dev_widen.h)
WIDEN = device(
    'widen', 'Widen', '#4cc9f0', 'Stereo & utility',
    'Two copies beside your sound, one a little higher on the left, one a little lower on the right; in mono only your sound is left',
    [dial('width', 'Width', 0, 100, 60, '%'), dial('cents', 'Tuning', 0, 40, 9, 'ct'), dial('gap', 'Distance', 3, 45, 15, 'ms'), dial('above', 'Only above', 30, 3000, 280, 'Hz', 1)],
    [choice('how', 'They move', [('steady', 'Steady'), ('drift', 'Drift'), ('hits', 'Each hit')], 'steady'),
     tick('safe', 'Safe in mono', True, 'In mono the two copies cancel each other out: only your own sound is left')],
    [('voice', 'Voice|Wide voice', dict(width=55)),
     ('lead', 'Voice|A thin halo', dict(width=65, cents=6, gap=10, above=600)),
     ('choir', 'Voice|Two more singers', dict(width=80, cents=16, gap=28, above=200, how='drift')),
     ('guitars', 'Chords|Three guitars', dict(width=55, cents=13, gap=26, above=160, how='drift')),
     ('keys', 'Chords|Keys with wide arms', dict(width=70, cents=8, gap=12, above=220)),
     ('sea', 'Chords|Slow and seasick', dict(width=90, cents=30, gap=35, above=250, how='drift')),
     ('hits', 'Drums|No two hits alike', dict(width=85, cents=18, gap=17, above=230, how='hits')),
     ('air', 'Whole song|Air on both sides', dict(width=75, cents=7, gap=11, above=620)),
     ('huge', 'Clear|As wide as it goes', dict(width=85, cents=14, gap=22, above=120))],
    'voice')

# -------------------------------------------------------------------------------------------- Chop (dev_chop.h)
CHOP = device(
    'chop', 'Chop', '#f06292', 'Delay & space',
    'Cuts what you just played into small pieces and lays them after it, higher or lower; each repeat is cut and moved again, so it climbs or sinks',
    [dial('soft', 'Edges', 0, 100, 50, '%'), dial('pitch', 'Pitch', -12, 12, 12, 'st'), dial('scat', 'Scatter', 0, 100, 0, '%'), dial('rep', 'Repeats', 0, 100, 45, '%'),
     dial('room', 'Duck', 0, 100, 40, '%'), dial('mix', 'Mix', 0, 100, 35, '%')],
    [choice('cut', 'Piece', [('1/32', '1/32'), ('1/16T', '1/16 triplet'), ('1/16', '1/16'), ('1/16d', '1/16 dotted'), ('1/8', '1/8'), ('1/4', '1/4')], '1/16'),
     choice('after', 'After', NOTES, '1/8d'),
     choice('dir', 'Runs', [('forward', 'Forward'), ('back', 'Back'), ('both', 'Both')], 'forward'),
     tick('sides', 'Left and right', True, 'The pieces land left and right in turn')],
    [('glitter', 'Up|Glitter on a voice', dict(cut='1/16d', soft=60, scat=15, rep=50, room=55, mix=28)),
     ('fifths', 'Up|Climbing fifths', dict(cut='1/8', soft=80, pitch=7, after='1/4', rep=60, mix=36)),
     ('dustup', 'Up|Dust in the light', dict(cut='1/32', soft=70, scat=60, rep=55, after='1/4', room=60, mix=28)),
     ('onlycut', 'Same pitch|Only the cut', dict(soft=15, pitch=0, after='1/8T', scat=60, rep=20, room=20, mix=36)),
     ('gone', 'Alone|Only the pieces', dict(cut='1/16', soft=35, scat=25, pitch=12, after='1/8', rep=50, room=0, mix=100))],
    'glitter')

# -------------------------------------------------------------------------------------------- the plate's sheets (dev_hall.h), in Hall
PLATE = {'an': 'post', 'mode': 'plate', 'damp': 9000, 'decay': 2, 'diff': 80, 'duck': 0, 'freeze': 0, 'lowcut': 180, 'mix': 32, 'mod': 25, 'out': 0, 'pdl': 10, 'rate': .6,
         'shim': 0, 'size': 1, 'width': 100, 'sheet': 'steel', 'swell': 0, 'aside': 0}


def plate(**v):
    p = {**PLATE, **v}
    del p['an']
    return p


# -------------------------------------------------------------------------------------------- Voice (dev_voice.h) and the Rack (dev_rack.h)
VOICE = {'an': 'post', 'auto': False, 'ch': 'none', 'corr': 0, 'dbl': 0, 'det': 0, 'fm': 0, 'fsp': 0, 'gs': 100, 'harm': 'uni', 'keep': True, 'key': 0, 'lin': False, 'mix': 100,
         'nv': 1, 'pitch': 0, 'rg': 'n', 'scaleN': 'chrom', 'spd': 40, 'spr': 0, 'tune': 0, 'wd': 80, 'one': False, 'note': 48}


def voice(**v):
    return {**VOICE, **v}


UPGRADES = [
    ('voice', [dial('note', 'Note', 24, 84, 48, 'note')],
     [{'chk': True, 'k': 'keep', 'l': 'Size', 'o': [['1', 'Natural'], ['0', 'Tape speed']], 'def': '1',
       't': 'When the pitch moves: the voice keeps its own size, or it grows and shrinks with it, like a tape that runs slower or faster'},
      tick('one', 'One note', False, 'Everything is sung on the one note of the dial beside it')], [
        ('o-low', 'One note|Low and large', voice(one=True, note=36, fm=-4)),
        ('o-chord', 'One note|One word, a whole chord', voice(one=True, note=48, nv=6, harm='triad', scaleN='minor', spr=12, det=6, wd=90)),
        ('t-slow', 'Tape speed|Slower tape', voice(keep=False, pitch=-5)),
        ('t-night', 'Tape speed|Slow double behind you', voice(keep=False, pitch=-12, dbl=30, mix=45)),
        ('t-fast', 'Tape speed|A little too fast', voice(keep=False, pitch=3))]),
    ('ftrack', [dial('back', 'Back in', 0, 100, 0, '%'), dial('after', 'After', 5, 500, 30, 'ms', 1),
                dial('x1', 'Split at', 40, 6000, 200, 'Hz', 1), dial('x2', 'Upper split', 200, 12000, 2500, 'Hz', 1),
                dial('sens', 'Sensitivity', 0, 100, 50, '%'), dial('len', 'Hit length', 10, 400, 80, 'ms', 1)],
     [{**choice('split', 'Split', [('off', 'Together'), ('two', 'Lows and highs'), ('three', 'Lows, middle, highs'), ('ms', 'Middle and sides'), ('lr', 'Left and right'), ('hits', 'Hits and tails')], 'off'),
       't': 'What each chain hears: the whole sound, or its own part of it'}], []),
    ('hall', [dial('swell', 'Swell', 0, 100, 0, '%'), dial('aside', 'Step aside', 0, 100, 0, '%')],
     [choice('sheet', 'Sheet', [('steel', 'Steel'), ('gold', 'Gold foil'), ('tin', 'Tin'), ('bronze', 'Bronze'), ('glass', 'Glass')], 'steel')], [
        ('p-gold', 'Sheets|Gold on a voice', plate(sheet='gold', pdl=40, lowcut=205, aside=40, out=2)),
        ('p-bronze', 'Sheets|Long bronze, out of the way', plate(sheet='bronze', pdl=22, lowcut=205, decay=8.8, swell=20, aside=75, mix=36)),
        ('p-bronzedark', 'Sheets|Dark bronze', plate(sheet='bronze', damp=3500, lowcut=140, decay=3.5, mix=30)),
        ('p-glasswide', 'Sheets|Wide glass above it all', plate(sheet='glass', damp=16000, lowcut=600, decay=3.2, width=160, aside=30, mix=28, out=1.5)),
        ('p-breathe', 'Swell|Drums breathe in', plate(pdl=0, lowcut=300, decay=1.6, swell=85, aside=20, mix=50, out=2.5)),
        ('p-words', 'Out of the way|Between the words', plate(sheet='gold', pdl=30, decay=3, lowcut=250, aside=85, duck=25, mix=36, out=2.5))]),
]
DEVICES = [MOVE, HEAT, WIDEN, CHOP]
# Ilja marked these Weak in the sound picker, 29 and 30 Dec 2026 (sheen was the same sound as sticks): never bring them back.
# move stairs bounce loudopen drift hitopen hitside loudphase tiny, chop answer echo ladder fourth floor halo slide sparks third,
# widen sticks sheen double, voice o-high o-robot, hall p-glass p-cloud p-goldlong p-polite p-tide p-tin p-tinslap.
GONE = {'hall': ['p-glass', 'p-cloud', 'p-goldlong', 'p-polite', 'p-tide', 'p-tin', 'p-tinslap'], 'voice': ['o-high', 'o-robot']}


def main():
    check = '--check' in sys.argv
    text = open(PATH, encoding='utf-8').read()
    cat = json.loads(text)
    changed = []
    def put(i, d):
        if i is None:
            cat['fx'].append(d)
        elif cat['fx'][i] == d:
            return
        else:
            cat['fx'][i] = d
        changed.append(d['name'])
    at = lambda t: next((i for i, q in enumerate(cat['fx']) if q['type'] == t), None)
    for d in DEVICES:
        put(at(d['type']), d)
    for t, *more in UPGRADES:
        put(at(t), upgrade(cat['fx'][at(t)], *more))
    for t, ids in GONE.items():
        d = cat['fx'][at(t)]
        if any(q['id'] in ids for q in d['presets']):
            put(at(t), {**d, 'presets': [q for q in d['presets'] if q['id'] not in ids]})
    print(('would change: ' if check else 'changed: ') + (', '.join(changed) or 'nothing'))
    if changed and not check:
        open(PATH, 'w', encoding='utf-8').write(json.dumps(cat, separators=(',', ':'), ensure_ascii=False))


if __name__ == '__main__':
    main()
