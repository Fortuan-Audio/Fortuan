#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
# SPDX-License-Identifier: GPL-3.0-or-later
# Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
"""The logo's one set of measures, written into every picture of it. Ilja's pick in the Logo workshop, 2 Jan 2027:
WKb RD0 DC475 ST550 AM79 CE0 WT955 TP31 CPr MG125 PL162 PE200 PFs PR0 WCi GP30 LH980 LW0 COa SDr IKn ACg BGn ZG200 ZL80 ZW0 ZD0
Needs Google Chrome for the PNG files.

  python3 tools/native-app/make_logo.py [--check]      --check only says which SVG differs

Everything follows from the pill's height H = 390 (in a 1024 square) and one line width S:
- The wave: seven swings (1, 2 and 4), pure sine, its zero line in the pill's middle. Each step is 0.475 as high and 0.55 as
  long as the one before. The line gets finer as the swings get lower (taper 0.31).
- The end line: always gold, 98 % of the pill's height.
- The drawing adapts to its size (`size`): from a pill of 128 px down to one of 16 px the gap grows by two line widths and the
  end line gets 80 % fatter, evenly per halving.
- Flat colours, no gradient anywhere (Ilja, 2 Jan 2027).
native/app/arrange/fortuan_logo.cpp draws the same measures live. Afterwards: make_icon.py, check_icon.py,
tools/store/make_assets.py and windows/make_art.py."""
import base64, io, math, pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
H, TOP, MID = 390, 317, 512
S, WIDE = .0955 * H, 1.62 * H
AIR, FIRST, LOWER, SHORTER, TAPER, LINE_TALL = 1.25, .79, .475, .55, .31, .98
EYE = 474   # the x that stands on the middle of a picture when the logo is large
NAVY, INK, CREAM, GOLD, DEEP, SIGNS = '#1b2060', '#1b2060', '#f4f6ff', '#f4c35a', '#c48a1c', '#6f7ce0'


def size(px):
    """The measures for a pill of px pixels: its left and right end, the end line's left edge, width and right edge, the middle by eye"""
    t = min(1, max(0, math.log2(128 / px) / 3))
    gap, bar = (.3 + 2 * t) * S, (1 + .8 * t) * S
    def eye(gap, bar):
        mass = bar * H * LINE_TALL
        return mass * (WIDE / 2 + gap + bar / 2) / (WIDE * H + mass)
    left = EYE - eye(.3 * S, S) - WIDE / 2
    return dict(left=left, right=left + WIDE, x=left + WIDE + gap, bar=bar, end=left + WIDE + gap + bar, mid=left + WIDE / 2 + eye(gap, bar))


def wave(left, n=48):
    """The wave's outline: seven swings of n points each, the line's two edges and its round ends"""
    lens = [SHORTER ** j for j in (0, 1, 1, 2, 2, 2, 2)]
    room, high = WIDE - S * (1 + 2 * AIR), FIRST * (H / 2 - 1.4 * S)
    one, tall = room / sum(lens), [LOWER ** j for j in (0, 1, 1, 2, 2, 2, 2)]
    def area(p):   # the swings' heights added up as far as p
        k = min(6, int(p))
        return sum(tall[:k]) + tall[k] * (p - k)
    pts = []
    for i in range(7 * n + 1):
        p = i / n
        k = min(6, int(p))
        a, b = max(0, p - .5), min(7, p + .5)
        x = left + S * (AIR + .5) + one * (sum(lens[:k]) + lens[k] * (p - k))
        pts.append((x, MID - high * tall[k] * math.sin(math.pi * p), S / 2 * (1 - TAPER * (1 - (area(b) - area(a)) / (b - a)))))
    up, down = [], []
    for i, (x, y, r) in enumerate(pts):
        a, b = pts[max(0, i - 1)], pts[min(len(pts) - 1, i + 1)]
        dx, dy = b[0] - a[0], b[1] - a[1]
        q = r / math.hypot(dx, dy)
        up.append((x + dy * q, y - dx * q))
        down.append((x - dy * q, y + dx * q))
    f = lambda p: f'{p[0]:.1f} {p[1]:.1f}'
    r0, r1 = pts[0][2] * .99, pts[-1][2] * .99   # a little too small for the gap: a browser then draws exactly half a circle
    return 'M' + 'L'.join(map(f, up)) + f'A{r1:.2f} {r1:.2f} 0 0 1 ' + 'L'.join(map(f, reversed(down))) + f'A{r0:.2f} {r0:.2f} 0 0 1 {f(up[0])}Z'


def logo(px, pill, cut, line):
    m, n = size(px), lambda v: f'{v:.2f}'.rstrip('0').rstrip('.')
    tall = H * LINE_TALL
    return (f'<rect x="{n(m["left"])}" y="{TOP}" width="{n(WIDE)}" height="{H}" rx="{n(H / 2)}" fill="{pill}"/>'
            f'<rect x="{n(m["x"])}" y="{n(MID - tall / 2)}" width="{n(m["bar"])}" height="{n(tall)}" rx="{n(m["bar"] / 2)}" fill="{line}"/>'
            f'<path d="{wave(m["left"], 48 if px > 64 else 16)}" fill="{cut}"/>')


def square(inside, ground=NAVY):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024" width="1024" height="1024">'
            f'<rect width="1024" height="1024" fill="{ground}"/>{inside}</svg>')


def put(px, scale, y=512, mid=None, colours=(CREAM, NAVY, GOLD)):
    return f'<g transform="translate(512 {y}) scale({scale}) translate(-{mid or size(px)["mid"]:.2f} -512)">{logo(px, *colours)}</g>'


def small(px):
    """the icon without the signs: the whole mark is centred by its ends, and as large as leaves the tile an edge"""
    m = size(px)
    return square(put(px, 1.04, mid=(m['left'] + m['end']) / 2))


def signs():
    """the hieroglyphs of the app icon, kept as they are"""
    svg = (ROOT / 'docs/brand/fortuan-app-icon.svg').read_text(encoding='utf-8')
    a = svg.index(f'<g fill="{SIGNS}"')
    depth = 0
    for m in re.finditer(r'<g\b|</g>', svg[a:]):
        depth += 1 if m[0] == '<g' else -1
        if not depth:
            return svg[a:a + m.end()]
    raise SystemExit('no hieroglyphs in the app icon')


def big(px):
    return square(signs() + put(px, .9))


def dots():
    out, x = '', -304.0
    for n, r, gap in ((4, 20, 12), (2, 29, 12), (1, 42, 12)):
        for i in range(n):
            out += f'<circle cx="{x + r:.0f}" cy="0" r="{r}" fill="{GOLD if n == 1 else CREAM}"/>'
            x += 2 * r + gap
        x += 20
    return f'<g transform="translate(512 730) scale(1.3)">{out}</g>'


def word():
    """the name's outlines (Schibsted Grotesk 600), which stand where they stood beside the first logo"""
    return re.findall(r'<path d="([^"]+)" fill="#fff"/>', (ROOT / 'docs/brand/fortuan-wordmark.svg').read_text(encoding='utf-8'))[-1]


def named(px, cut=NAVY):
    """the logo and the name, 240 high; also how wide"""
    k, m = .611413, size(px)
    move = (m['end'] - m['left']) * k - 451   # the first logo was 451 wide
    return (f'<g transform="translate(0 .774) scale({k}) translate(-{m["left"]:.2f} -317)">{logo(px, "#fff", cut, GOLD)}</g>'
            f'<g transform="translate({move:.2f} 0)"><path d="{word()}" fill="#fff"/></g>'), math.ceil(1184 + move)


def wordmark(px):
    art, w = named(px)
    return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} 240" width="{w}" height="240"><title>Fortuan</title>{art}</svg>'


def wordmark_navy(px):
    art, w = named(px)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w + 240} 480" width="{w + 240}" height="480"><title>Fortuan</title>'
            f'<rect width="{w + 240}" height="480" fill="{NAVY}"/><g transform="translate(120 120)">{art}</g></svg>')


def mark(px):
    m = size(px)
    return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{m["left"]:.2f} 317 {m["end"] - m["left"]:.2f} 390">{logo(px, "#fff", NAVY, GOLD)}</svg>'


def mail():
    """the head of the sign-in mail: 356 wide there, so its pill is 58 px tall; twice that for sharp screens"""
    art, w = named(58, '#1e1f20')
    k = 117 / 239
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 712 189" width="712" height="189"><rect width="712" height="189" fill="#1e1f20"/>'
            f'<g transform="translate({(712 - w * k) / 2:.1f} {(189 - 240 * k) / 2:.1f}) scale({k:.4f})">{art}</g></svg>')


def files():
    brand = 'docs/brand/fortuan-'
    return {
        brand + 'logo.svg': square(put(390, 1)),
        brand + 'logo-light.svg': square(put(390, 1, colours=(INK, '#ffffff', DEEP)), '#ffffff'),
        brand + 'logo-dots.svg': square(put(390, .94, 418, 474) + dots()),
        brand + 'app-icon.svg': big(390), brand + 'app-icon-small.svg': small(26),
        brand + 'wordmark.svg': wordmark(240), brand + 'wordmark-navy.svg': wordmark_navy(240),
        'feedback/public/logo.svg': small(13), 'feedback/public/mark.svg': mark(32), 'phone/public/mark.svg': mark(20), 'install/icon.svg': small(45),
    }


# the app icon as it is drawn at each size (make_icon.py and make_assets.py read them): a pill of 0.35 or 0.41 of the icon
ICONS = {'fortuan-app-icon-master.png': lambda: big(390), 'fortuan-app-icon-256-master.png': lambda: big(90), 'fortuan-app-icon-128-master.png': lambda: big(45),
         'fortuan-app-icon-small-master.png': lambda: small(26), 'fortuan-app-icon-tiny-master.png': lambda: small(13)}
PNGS = {'logo': ('logo-master', 1), 'logo-light': ('logo-light', 1), 'wordmark': ('wordmark', 2), 'wordmark-navy': ('wordmark-navy', 2)}


def shot(svg, out, scale=1):
    w, h = re.search(r' width="(\d+)" height="(\d+)"', svg).groups()
    with tempfile.TemporaryDirectory() as t:
        page = pathlib.Path(t) / 'a.html'
        page.write_text(f'<!doctype html><meta charset=utf-8><style>*{{margin:0}}body{{overflow:hidden}}svg{{display:block}}</style>{svg}', encoding='utf-8')
        subprocess.run(['google-chrome', '--headless=new', '--no-sandbox', '--disable-gpu', '--hide-scrollbars', f'--window-size={w},{h}', f'--force-device-scale-factor={scale}',
                        '--default-background-color=00000000', f'--screenshot={out}', page.as_uri()], check=True, capture_output=True)


def write_mail():
    from PIL import Image
    with tempfile.TemporaryDirectory() as t:
        shot(mail(), pathlib.Path(t) / 'a.png')
        b = io.BytesIO()
        Image.open(pathlib.Path(t) / 'a.png').convert('RGB').quantize(128, dither=Image.Dither.NONE).save(b, 'PNG', optimize=True)
    p = ROOT / 'login/src/logo.js'
    p.write_text(re.sub(r"LOGO = '[^']*'", lambda _: "LOGO = '" + base64.b64encode(b.getvalue()).decode() + "'", p.read_text(encoding='utf-8')), encoding='utf-8')


def main():
    new = files()
    bad = [n for n, svg in new.items() if (ROOT / n).read_text(encoding='utf-8') != svg]
    if '--check' in sys.argv:
        print('the logo differs in: ' + ', '.join(bad) if bad else 'every logo has the same measures')
        return 1 if bad else 0
    icons = {n: f() for n, f in ICONS.items()}
    for n in bad:
        (ROOT / n).write_text(new[n], encoding='utf-8')
    brand = ROOT / 'docs/brand'
    for n, svg in icons.items():
        shot(svg, brand / n)
    for n, (png, scale) in PNGS.items():
        shot(new[f'docs/brand/fortuan-{n}.svg'], brand / f'fortuan-{png}.png', scale)
    write_mail()
    print('written:', ', '.join(bad) or 'nothing new', 'and', len(ICONS) + len(PNGS) + 1, 'PNG pictures')
    return 0


if __name__ == '__main__':
    sys.exit(main())
