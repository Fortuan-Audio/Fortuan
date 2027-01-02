"""Cuts the pictures of the site out of the store pictures: python3 crop.py <folder with final-4 pictures>"""
import sys
from PIL import Image, ImageDraw
src, out = sys.argv[1], 'public/img/'
def cut(name, file, box, key=0, width=1600):
    im = Image.open(f'{src}/{file}.png').convert('RGBA'); k = im.width / 1920
    im = im.crop([round(v * k) for v in box])
    if key:  # flat ground (and its flat shadow) becomes see-through
        for seed in key: ImageDraw.floodfill(im, (round(seed[0] * k), round(seed[1] * k)), (0, 0, 0, 0), thresh=26)
    if im.width > width: im = im.resize((width, round(im.height * width / im.width)), Image.LANCZOS)
    im.save(out + name + '.webp', quality=84, method=6); print(name, im.size)
cut('arrange', '1-transform-box', (97, 189, 1823, 1054))
cut('room', '2-mix-in-3d', (104, 232, 1180, 956))
cut('mixer', '6-mixer', (49, 188, 1066, 1060), width=1400)
cut('curve', '5-automation', (49, 188, 1357, 774))
cut('keys', '8-shortcuts', (49, 188, 1586, 800))
cut('mouse', '9-mouse-buttons', (49, 188, 1422, 790))
cut('push', '7-push-and-lessons', (0, 300, 1030, 1080), key=[(5, 5), (1020, 20), (1020, 770)], width=1300)
cut('deck', '10-stream-deck-and-loupedeck', (40, 180, 1900, 880), key=[(3, 3), (1855, 695), (3, 695), (720, 300), (1855, 3)])
for n, b in {'proxima': (96, 190, 815, 468), 'quasar': (96, 486, 715, 764), 'carousel': (1275, 486, 1755, 764), 'ballistic': (96, 782, 900, 1060), 'vector': (1342, 782, 1919, 1060)}.items(): cut(n, '3-instruments', b, width=900)
for n, b in {'ceiba': (48, 190, 490, 468), 'blackhole': (1158, 190, 1600, 468), 'dune': (48, 486, 490, 764), 'serpent': (1025, 486, 1465, 764), 'chimera': (48, 782, 490, 1060), 'punch': (1110, 782, 1590, 1060)}.items(): cut(n, '4-effects', b, width=900)
im = Image.open('../docs/store/0-logo-wall.jpg').convert('RGB'); im.thumbnail((2000, 2000)); im.save(out + 'wall.webp', quality=80); print('wall', im.size)
