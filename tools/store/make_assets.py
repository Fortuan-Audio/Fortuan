#!/usr/bin/env python3
"""The Store package's pictures (tools/store/assets) from the app icon in docs/brand. Needs Pillow. Run again after a new icon."""
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
BRAND = os.path.join(HERE, '..', '..', 'docs', 'brand')
OUT = os.path.join(HERE, 'assets')
# the logo is drawn for its size (tools/native-app/make_logo.py): up to so many pixels this picture
ART = [(top, Image.open(os.path.join(BRAND, 'fortuan-app-icon-%smaster.png' % name)).convert('RGB'))
       for top, name in ((32, 'tiny-'), (64, 'small-'), (128, '128-'), (256, '256-'), (1024, ''))]


def save(name, px):
    src = next(art for top, art in ART if px <= top)
    src.resize((px, px), Image.LANCZOS).save(os.path.join(OUT, name + '.png'), optimize=True)


os.makedirs(OUT, exist_ok=True)
for scale in (100, 200, 400):
    save('Square150x150Logo.scale-%d' % scale, 150 * scale // 100)
    save('Square44x44Logo.scale-%d' % scale, 44 * scale // 100)
    save('StoreLogo.scale-%d' % scale, 50 * scale // 100)
for px in (16, 24, 32, 48, 256):
    save('Square44x44Logo.targetsize-%d' % px, px)
    save('Square44x44Logo.targetsize-%d_altform-unplated' % px, px)
