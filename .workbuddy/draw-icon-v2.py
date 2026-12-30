"""Second pass: icons derived from the product itself (Dock, island, glass, widgets)."""
from PIL import Image, ImageDraw, ImageChops
from pathlib import Path
import os

OUT = Path(__file__).parent / 'generated-images'
OUT.mkdir(exist_ok=True)
S = 2048
BOARD = (10, 10, 12, 255)
WHITE = (255, 255, 255, 255)
C = S * 0.5


def board():
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.22), fill=BOARD)
    return im, d


def rrect(d, box, radius, fill, width=0, outline=None):
    if outline:
        d.rounded_rectangle(box, radius=radius, outline=outline, width=width)
    else:
        d.rounded_rectangle(box, radius=radius, fill=fill)


def capsule(d):
    """Dynamic Island: an outlined capsule with a single status dot."""
    w, h = S * 0.62, S * 0.245
    r = int(h / 2)
    box = [C - w / 2, C - h / 2, C + w / 2, C + h / 2]
    stroke = int(S * 0.055)
    d.rounded_rectangle(box, radius=r, outline=WHITE, width=stroke)
    dot = S * 0.062
    d.ellipse([C - w * 0.29 - dot, C - dot, C - w * 0.29 + dot, C + dot], fill=WHITE)
    bar = [C + w * 0.06, C - S * 0.026, C + w * 0.34, C + S * 0.026]
    d.rounded_rectangle(bar, radius=int(S * 0.026), fill=WHITE)


def island_dock(d):
    """The two signature shapes: a short island above a longer Dock bar."""
    hi = S * 0.135
    wi = S * 0.34
    d.rounded_rectangle([C - wi / 2, C - S * 0.235 - hi / 2, C + wi / 2, C - S * 0.235 + hi / 2],
                        radius=int(hi / 2), fill=WHITE)
    hd = S * 0.135
    wd = S * 0.56
    d.rounded_rectangle([C - wd / 2, C + S * 0.235 - hd / 2, C + wd / 2, C + S * 0.235 + hd / 2],
                        radius=int(hd / 2), fill=WHITE)
    # A single icon slot carved out of the Dock bar.
    q = S * 0.062
    d.rounded_rectangle([C - q, C + S * 0.235 - q, C + q, C + S * 0.235 + q],
                        radius=int(q * 0.32), fill=BOARD)


def layers(d):
    """Stacked glass panels, the liquid-glass material in one glyph."""
    w, h, off = S * 0.46, S * 0.46, S * 0.115
    r = int(S * 0.10)
    # Back panel: outline only.
    d.rounded_rectangle([C - w / 2 + off, C - h / 2 - off, C + w / 2 + off, C - h / 2 - off + h],
                        radius=r, outline=WHITE, width=int(S * 0.048))
    # Front panel: solid, then hollowed with the board colour to read as glass.
    front = [C - w / 2 - off * 0.4, C - h / 2 + off * 0.7,
             C + w / 2 - off * 0.4, C - h / 2 + off * 0.7 + h]
    d.rounded_rectangle(front, radius=r, fill=WHITE)
    inset = int(S * 0.075)
    d.rounded_rectangle([front[0] + inset, front[1] + inset, front[2] - inset, front[3] - inset],
                        radius=max(1, r - inset), fill=BOARD)
    # A single bright corner glint.
    d.rounded_rectangle([front[0] + inset * 1.6, front[1] + inset * 1.6,
                         front[0] + inset * 3.4, front[1] + inset * 2.2],
                        radius=int(inset * 0.3), fill=WHITE)


def fold(d):
    """Hard-edged corner bracket: the original icon's folded geometry, distilled."""
    k, t = S * 0.30, S * 0.135
    # Two perpendicular arms joined by a folded corner.
    d.polygon([(C - k, C - k), (C - k + t, C - k), (C - k + t, C + k - t),
               (C + k, C + k - t), (C + k, C + k), (C - k, C + k)], fill=WHITE)
    q = S * 0.085
    d.rounded_rectangle([C + k - q * 1.6, C - k, C + k, C - k + q * 1.6],
                        radius=int(q * 0.3), fill=WHITE)


variants = {
    'v2-A-capsule': capsule,
    'v2-B-island-dock': island_dock,
    'v2-C-layers': layers,
    'v2-D-fold': fold,
}
sizes = [(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48),
         (64, 64), (128, 128), (256, 256)]

def clip_to_board(im):
    """Keep every glyph inside the rounded tile, including arc overshoot."""
    mask = Image.new('L', (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.22), fill=255)
    im.putalpha(ImageChops.multiply(im.getchannel('A'), mask))


for name, draw in variants.items():
    im, d = board()
    draw(d)
    clip_to_board(im)
    im.resize((512, 512), Image.LANCZOS).save(OUT / (name + '.png'))
    im.save(OUT / (name + '.ico'), format='ICO', sizes=sizes)
    print('wrote', name)
