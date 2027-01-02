#!/usr/bin/env python3
"""The pictures of the installers: the cartouche between rows of hieroglyphs. Needs Google Chrome.

  python3 tools/native-app/windows/make_art.py

- art/side-*.png: the tall picture beside the first page of the Windows installer, for 100 to 200 percent.
- art/small-*.png: the icon at the top right of its other pages.
- ../mac/pkg/resources/background.png: the corner of Apple's installer window.
signs.json holds the signs: outlines of Noto Sans Egyptian Hieroglyphs (SIL Open Font License 1.1), and one dinosaur
drawn for Fortuan. Ilja, 26 Dec 2026: real and famous signs, one dinosaur, none cut off at the edge."""
import json, os, re, subprocess, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BRAND = os.path.join(HERE, '..', '..', '..', 'docs', 'brand')
OUT = os.path.join(HERE, 'art')
SIGNS = json.load(open(os.path.join(HERE, 'signs.json'), encoding='utf-8'))
LOGO = re.sub(r' width="1024" height="1024"', '', open(os.path.join(BRAND, 'fortuan-app-icon-small.svg'), encoding='utf-8').read(), count=1)
TOP = [['falcon', 'eye', 'ankh', 'ibis'], ['beetle', 'owl', 'djed feather', 'cobra']]
BOTTOM = [['cat', 'papyrus', 'anubis', 'triceratops'], ['bee', 'god', 'lion', 'soul']]


def sign(name, x, y, w, h, colour):
    """One sign (or two narrow ones side by side) as large as the box allows, in its middle."""
    parts = name.split()
    out, each = [], w / len(parts)
    for i, n in enumerate(parts):
        g = SIGNS[n]
        k = min(each * (.92 if len(parts) == 1 else .8) / g['w'], h / g['h'])
        tx, ty = x + each * (i + .5) - g['w'] * k / 2, y + h / 2 - g['h'] * k / 2
        if 'line' in g:   # the dinosaur is a line drawing: its line as thick as the outlines of the font's signs
            out.append(f'<g transform="translate({tx} {ty}) scale({k}) translate(-{g["x"]} -{g["y"]})"><path d="{g["line"]}" fill="none" stroke="{colour}" stroke-width="{.8 / k}" stroke-linejoin="round" stroke-linecap="round"/><path d="{g["dot"]}" fill="{colour}"/></g>')
        else:
            out.append(f'<path transform="translate({tx} {ty}) scale({k})" d="{g["d"]}" fill="{colour}" stroke="{colour}" stroke-width="{.25 / k}"/>')
    return ''.join(out)


def wall(rows, x, y, cell, rowh, colour, opacity):
    """Rows of signs with the lines between the columns, as on a temple wall."""
    n = len(rows[0])
    lines = ''.join(f'<path d="M{x + c * cell} {y}V{y + len(rows) * rowh}" stroke="{colour}" stroke-width=".8"/>' for c in range(n + 1))
    return f'<g opacity="{opacity}">{lines}' + ''.join(sign(s, x + c * cell + 4, y + r * rowh + 4, cell - 8, rowh - 8, colour) for r, row in enumerate(rows) for c, s in enumerate(row)) + '</g>'


def shot(html, w, h, scale, name, clear=False):
    with tempfile.TemporaryDirectory() as t:
        p = os.path.join(t, 'a.html')
        open(p, 'w', encoding='utf-8').write(f'<!doctype html><meta charset=utf-8><style>*{{margin:0}}body{{width:{w}px;height:{h}px;overflow:hidden;font-family:Inter}}svg{{display:block}}</style>{html}')
        subprocess.run(['google-chrome', '--headless=new', '--no-sandbox', '--disable-gpu', '--hide-scrollbars', f'--window-size={w},{h}',
                        f'--force-device-scale-factor={scale}', *(['--default-background-color=00000000'] if clear else []),
                        f'--screenshot={os.path.join(OUT, name)}', 'file://' + p], check=True, capture_output=True)
        print(name)


os.makedirs(OUT, exist_ok=True)
side = f'''<svg width="164" height="314" viewBox="0 0 164 314">
<rect width="164" height="314" fill="#1b2060"/>{wall(TOP, 4, 5, 39, 40, "#a9b4ff", .72)}{wall(BOTTOM, 4, 229, 39, 40, "#a9b4ff", .6)}</svg>'''
logo = lambda x, y, s: re.sub('<svg ', f'<svg style="position:absolute;left:{x}px;top:{y}px;width:{s}px;height:{s}px" ', LOGO, count=1)
bare = lambda t: re.sub(r'<rect width="1024" height="1024"[^<>]*/>', '', t)   # the cartouche alone, without its tile
word = lambda y, w: f'<div style="position:absolute;left:0;top:{y}px;width:{w}px;text-align:center;color:#fff;font-weight:700;font-size:20px;letter-spacing:-.2px">Fortuan</div>'
for p in (100, 125, 150, 175, 200):
    mark = bare(logo(27, 92, 110))
    shot(f'<div style="position:relative">{side}{mark}{word(192, 164)}</div>', 164, 314, p / 100, f'side-{p}.png')
    shot(re.sub('<svg ', '<svg style="width:58px;height:58px" ', LOGO, count=1), 58, 58, p / 100, f'small-{p}.png', clear=True)
MAC = os.path.join(HERE, '..', 'mac', 'pkg', 'resources')
OUT = MAC
card = f'''<svg style="position:absolute;left:14px;top:246px" width="150" height="158" viewBox="0 0 150 158">
<rect width="150" height="158" rx="16" fill="#1b2060"/>{wall([TOP[0]], 9, 8, 33, 34, "#a9b4ff", .8)}{wall([["beetle", "cat", "anubis", "triceratops"]], 9, 116, 33, 34, "#a9b4ff", .7)}</svg>'''
shot(card + bare(logo(36, 272, 106)), 620, 418, 2, 'background.png', clear=True)
