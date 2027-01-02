#!/usr/bin/env python3
"""The instrument Cicadas (cicad; Ilja, 31 Dec 2026: cicadas that sing to the music in many ways): its entry in
native/app/devices/catalog.json and its presets in native/app/devices/inst_presets.json. The way of creative_keys.py.

  python3 tools/native-lab/creative_cicada.py            writes both (as often as you like)
  python3 tools/native-lab/creative_cicada.py --check    says whether the files hold what stands here, writes nothing
  python3 tools/native-lab/creative_cicada.py --levels PROGRAM   works out every preset's Volume into creative_cicada_levels.json

Both files conflict between branches: take the other side's file, then run this again."""
import json, os, re, sys
import creative_g5 as g5
from creative_g5 import dial, choice

g5.LEVELS = os.path.join(g5.HERE, 'creative_cicada_levels.json')
SRC = g5.song_notes('Notes from', 'Held keys')
SRC[0] = choice('src', 'Notes from', [('fit', 'Song chords'), ('off', 'Held keys'), ('chords', 'Chord lane'), ('song', 'Song key'), ('scale', 'Own scale'),
                                 ('track', 'MIDI track'), ('bass', 'Bass note')], 'fit')
RATES = [('free', 'Free'), ('1/4', '1/4'), ('1/2', '1/2'), ('1', '1 bar'), ('2', '2 bars'), ('4', '4 bars'), ('8', '8 bars')]
DEVICES = {'cicad': dict(
    name='Cicadas', group='Synths', color='#7fae4a',
    desc='A swarm of up to 48 cicadas that sings along: on the song\'s chords, on its beat, all at once or in turns. Leave it in the background or play it.',
    p=[dial('many', 'Voices', 1, 48, 20, 'n'), dial('tog', 'Together', 0, 100, 85, '%'), dial('call', 'Call length', 5, 100, 80, '%'),
       dial('cyc', 'Call time', .1, 20, 4, 's', 1), dial('chop', 'Rhythm', 0, 100, 0, '%'), dial('notel', 'Note length', 5, 100, 50, '%'),
       dial('pump', 'Ducking', 0, 100, 0, '%'), dial('int', 'In tune', 0, 100, 100, '%'), dial('reg', 'Register', -36, 12, 0, 'st'),
       dial('oct', 'Octaves', 0, 3, 0, 'n'), dial('det', 'Detune', 0, 100, 8, 'ct'), dial('glide', 'Glide', 0, 4, .12, 's'),
       dial('pr', 'Pulse rate', 20, 600, 230, 'Hz', 1), dial('ribs', 'Ribs', 1, 8, 3, 'n'), dial('res', 'Resonance', 0, 100, 35, '%'),
       dial('rough', 'Roughness', 0, 100, 12, '%'), dial('vary', 'Variety', 0, 100, 30, '%'), dial('haze', 'Forest', 0, 100, 15, '%'),
       dial('cut', 'Cutoff', 500, 20000, 14000, 'Hz', 1), dial('att', 'Attack', .001, 20, .6, 's', 1), dial('rel', 'Release', .01, 20, 1.2, 's', 1),
       dial('width', 'Stereo width', 0, 100, 90, '%'), dial('depth', 'Distance', 0, 100, 40, '%'), dial('space', 'Space', 0, 100, 25, '%'),
       dial('seed', 'Swarm', 1, 99, 1, 'n'), dial('tune', 'Pitch', -24, 24, 0, 'st'), dial('fine', 'Fine pitch', -100, 100, 0, 'ct'),
       dial('vsens', 'Velocity', 0, 100, 50, '%'), dial('gain', 'Volume', -24, 12, 0, 'dB')],
    sel=[choice('song', 'Song', [('hum', 'Hum'), ('pharaoh', 'Pharaoh'), ('ticks', 'Ticks and buzz'), ('evening', 'Evening'), ('siren', 'Siren'), ('rattle', 'Rattle')], 'hum'),
         choice('turn', 'Turns', [('all', 'All together'), ('sides', 'Call and response'), ('notes', 'Arpeggio'), ('one', 'One by one'), ('wave', 'Stereo sweep')], 'all'),
         choice('rate', 'A call every', RATES, '4'),
         choice('pat', 'Pattern', [('even', 'Every step'), ('off', 'Offbeat'), ('gallop', 'Gallop'), ('three', 'Three over four'), ('track', 'The MIDI track')], 'even'),
         choice('div', 'Step', [(q, q) for q in ('1/4', '1/8', '1/8T', '1/16', '1/16T', '1/32')], '1/16'),
         choice('plays', 'Sings when', [('song', 'Song plays'), ('keys', 'Key is held')], 'song'),
         choice('from', 'Calls start', [('song', 'With the bars'), ('key', 'With the key')], 'song')] + SRC,
    presets=[
        # ---- under a whole song: they need no notes
        # the first one is what a new Cicadas plays: Ilja's picks in the Desktop SDK (2 Jan 2027: the call Ticks and buzz)
        ('ticksong', 'Ticks Behind the Song', 'Background', dict(many=26, song='ticks', rate='2', tog=55, call=92, det=14, haze=32, depth=62, space=34, vary=45, att=2.5, rel=3)),
        ('summer', 'Summer Behind the Song', 'Background', dict(many=26, tog=55, call=92, det=14, haze=32, depth=62, space=34, vary=45, att=2.5, rel=3)),
        ('chordfield', 'Field on the Chords', 'Background', dict(many=32, oct=1, tog=35, call=100, res=55, rate='8', glide=.35, haze=20, depth=70, space=45, att=4, rel=4, cut=9000)),
        ('farnight', 'Far Night', 'Background', dict(many=40, tog=20, call=100, reg=-6, res=48, haze=48, depth=100, space=58, cut=5200, vary=60, rate='8', att=6, rel=6)),
        ('breathing', 'Breathes with the Kick', 'Background', dict(many=28, tog=60, call=100, pump=88, haze=30, depth=45, rate='8', att=1.5, det=12)),
        ('oldtree', 'One Old Tree', 'Background', dict(many=5, song='pharaoh', tog=40, call=70, rate='4', depth=30, haze=8, space=30, vary=50, att=.4)),
        # ---- with the beat
        ('sixteenths', 'Sixteenths', 'Rhythm', dict(many=16, tog=100, call=100, chop=100, notel=32, haze=0, att=.02, rel=.2, depth=15, space=12, pat='even', div='1/16')),
        ('offbeat', 'Off-beat Shaker', 'Rhythm', dict(many=18, tog=100, call=100, chop=100, notel=45, res=8, rough=45, haze=0, att=.02, rel=.15, depth=10, space=10, pat='off', div='1/8')),
        ('gallop', 'Gallop Swarm', 'Rhythm', dict(many=14, tog=100, call=100, chop=100, notel=38, haze=0, att=.02, rel=.15, depth=12, space=10, pat='gallop', oct=1, reg=-5)),
        ('threefour', 'Three over Four', 'Rhythm', dict(many=14, song='ticks', tog=95, call=100, rate='2', chop=80, notel=40, pat='three', haze=0, att=.02, rel=.2, depth=20)),
        ('triplets', 'Triplet Rattle', 'Rhythm', dict(many=12, song='rattle', tog=95, call=100, rate='1', chop=90, notel=40, div='1/8T', haze=0, att=.02, rel=.2, depth=15, res=15)),
        ('drumtrack', 'Follows a MIDI Track', 'Rhythm', dict(many=16, tog=100, call=100, chop=100, notel=45, pat='track', haze=0, att=.02, rel=.2, depth=15)),
        # ---- in turns
        ('leftright', 'Left Answers Right', 'Answers', dict(many=20, turn='sides', tog=92, call=85, rate='2', width=100, haze=6, depth=25, att=.05, rel=.6)),
        ('chordbychord', 'Chord Note by Note', 'Answers', dict(many=18, turn='notes', tog=96, call=100, rate='1', oct=1, res=62, haze=0, depth=20, att=.02, rel=.4)),
        ('onebyone', 'One after Another', 'Answers', dict(many=8, turn='one', tog=100, call=75, rate='2', haze=0, depth=20, res=45, att=.02, rel=.5, space=30)),
        ('treewave', 'Wave through the Trees', 'Answers', dict(many=40, turn='wave', tog=90, call=55, rate='4', width=100, haze=12, depth=40, att=.1, rel=1.5)),
        # ---- as they are
        ('greengrocer', 'Green Grocer', 'Species', dict(many=12, song='hum', pr=230, ribs=3, res=30, tog=70, call=90, int=70, vary=35, haze=14)),
        ('pharaoh', 'Pharaoh Chorus', 'Species', dict(many=30, song='pharaoh', pr=140, res=70, tog=62, call=62, rate='2', vary=40, haze=30, depth=50, space=30)),
        ('tickbuzz', 'Ticks, then a Buzz', 'Species', dict(many=24, song='ticks', pr=180, res=15, tog=94, call=78, rate='2', haze=10, rough=30)),
        ('evening', 'Evening Cicada', 'Species', dict(many=7, song='evening', pr=300, res=78, tog=30, call=80, rate='2', div='1/16', notel=60, haze=6, depth=55, space=55, vary=35)),
        ('giant', 'Giant of the Forest', 'Species', dict(many=6, song='siren', pr=154, res=85, tog=45, call=90, rate='4', haze=10, depth=35, space=40)),
        # ---- as an instrument
        ('swarmchoir', 'Swarm Choir', 'Pad', dict(many=36, oct=2, reg=-24, res=82, call=100, tog=40, rate='8', det=16, rough=5, haze=4, att=1.2, rel=2.5, glide=.3, space=45, depth=35, cut=8000, plays='keys')),
        ('glasswings', 'Glass Wings', 'Pad', dict(many=24, oct=1, reg=-12, res=100, call=100, tog=30, rate='8', det=9, rough=0, vary=15, haze=0, att=.8, rel=3, space=55, plays='keys')),
        ('lowbellies', 'Low Bellies', 'Pad', dict(many=20, oct=1, reg=-36, res=60, call=100, rate='8', det=12, pr=60, ribs=5, haze=0, att=.5, rel=1.8, cut=4500, space=30, plays='keys')),
        ('buzzlead', 'Buzz Lead', 'Lead', dict(many=4, tog=100, call=100, rate='8', reg=-24, res=55, pr=115, det=10, vary=5, haze=0, att=.004, rel=.12, glide=.06, depth=0, width=35, space=14, plays='keys')),
        ('sirenlead', 'Siren Lead', 'Lead', dict(many=6, tog=100, song='siren', call=95, rate='1/2', reg=-12, res=75, vary=8, haze=0, att=.004, rel=.2, depth=5, width=50, space=25, plays='keys', **{'from': 'key'})),
        # ---- for one moment
        ('riser', 'The Whole Forest Wakes', 'FX', dict(many=48, song='siren', tog=0, call=100, rate='8', haze=60, depth=50, att=8, rel=1, vary=70, space=40)),
        ('stopdead', 'All Stop Dead', 'FX', dict(many=48, tog=15, call=100, rate='8', haze=45, att=1, rel=.02, space=0, depth=30, vary=50)),
        ('broken', 'Broken Radio Bug', 'FX', dict(many=3, song='rattle', pr=34, ribs=8, rough=100, res=20, int=0, vary=90, chop=70, div='1/32', haze=0, att=.004, rel=.1, rate='1/2')),
    ])}
TIPS = dict(
    many='How many cicadas sing', tog='100: every call starts on the beat. 0: each sings when it likes', call='How much of its time a call lasts, the rest is silence',
    cyc='From one call to the next, with A call every on Free', chop='Cuts the song into the steps of the pattern', notel='How long each step sounds',
    pump='Dips on every beat and recovers, like a sidechain', int='100: exactly on the notes. 0: every insect on its own pitch',
    reg='Higher or lower than the real animal sings, the notes stay the song\'s', oct='Spreads the swarm over octaves below', det='How far two on one note lie apart',
    glide='How slowly they move to the next chord', pr='How often the drum skin clicks: slow is a rattle, fast a buzz', ribs='Clicks inside each stroke: more is harsher',
    res='From a dry rattle to a clear whistle', rough='How uneven the strokes are', vary='How much one insect differs from another',
    haze='Hundreds more, too far away to hear one by one', cut='Dark to bright', att='How slowly the swarm joins in', rel='How long it takes to fall silent',
    width='How far left and right they sit', depth='How far into the trees they sit', space='The room of the forest around them', seed='Another swarm: other insects in other places',
    tune='Semitones up or down', fine='Cents up or down', vsens='How much your touch changes loudness', gain='How loud Cicadas is',
    song='Which kind of song they sing', turn='Who sings when', rate='How often the call comes back, in time with the song', pat='Where the steps fall. The MIDI track: on its notes, the one chosen under Notes',
    div='How long one step is', plays='Song plays: it needs no notes of its own', src='Which notes they sing. Song chords: the chord lane, or the chords of your other tracks',
    root='The first note of the scale', scale='The notes they may sing', srcT='The MIDI track they listen to')
TIPS['from'] = 'Whether a call waits for the bar or starts with your key'


def main():
    if '--levels' in sys.argv:
        g5.DEVICES.clear(); g5.DEVICES.update(DEVICES)
        g5.work_out(sys.argv[sys.argv.index('--levels') + 1], [])
    levels = json.load(open(g5.LEVELS, encoding='utf-8')) if os.path.exists(g5.LEVELS) else {}
    cat = json.load(open(g5.CATALOG, encoding='utf-8')); was = json.dumps(cat, separators=(',', ':'), ensure_ascii=False)
    text = new = open(g5.PRESETS, encoding='utf-8').read()
    for t, d in DEVICES.items():
        e = g5.entry(t, d); assert {q['k'] for q in e['p'] + e['sel']} == set(TIPS), {q['k'] for q in e['p'] + e['sel']} ^ set(TIPS)
        for q in e['p'] + e['sel']: q['t'] = TIPS[q['k']]
        at = [i for i, q in enumerate(cat['inst']) if q['type'] == t]
        if at: cat['inst'][at[0]] = e
        else: cat['inst'].append(e)
        new = re.sub(r',\n"%s":\{"def".*?\n\]\}' % t, '', new, flags=re.S)
    end = new.rstrip(); assert end.endswith('}')
    new = end[:-1].rstrip() + ''.join(',\n' + g5.block(t, d, levels) for t, d in DEVICES.items()) + '\n}' + new[len(end):]
    json.loads(new); now = json.dumps(cat, separators=(',', ':'), ensure_ascii=False)
    if '--check' in sys.argv:
        ok = was == now and text == new
        print('catalog.json and inst_presets.json', 'hold Cicadas' if ok else 'lack something of Cicadas: run this without --check'); sys.exit(0 if ok else 1)
    open(g5.CATALOG, 'w', encoding='utf-8').write(now); open(g5.PRESETS, 'w', encoding='utf-8').write(new)
    print('written:', ', '.join('%s (%d dials, %d choices, %d presets)' % (d['name'], len(d['p']), len(d['sel']), len(d['presets'])) for d in DEVICES.values()))


if __name__ == '__main__':
    main()
