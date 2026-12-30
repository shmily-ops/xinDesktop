"""Draw iceluna icon candidates in the original app's hard-edged monochrome geometric language."""
from PIL import Image, ImageDraw
import os

OUT = os.path.join(os.path.dirname(__file__), 'generated-images')
os.makedirs(OUT, exist_ok=True)
S = 2048                    # 4x supersampling for crisp edges
BOARD = (10, 10, 12, 255)  # near-black rounded tile, like the original
WHITE = (255, 255, 255, 255)


def board():
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.22), fill=BOARD)
    return im, d


def crescent(d):
    """Clean geometric crescent: one circle minus an offset circle."""
    cx = cy = S * 0.5
    r = S * 0.285
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=WHITE)
    ox, oy = cx + S * 0.115, cy - S * 0.075
    ir = S * 0.255
    d.ellipse([ox - ir, oy - ir, ox + ir, oy + ir], fill=BOARD)


def fold_crescent(d):
    """Faceted C-shaped crescent built from straight segments, echoing the original folded line."""
    cx, cy = S * 0.5, S * 0.5
    ro, ri = S * 0.30, S * 0.175
    # Outer and inner hex-ish arcs, joined with slanted cut ends.
    outer = [(cx + ro * __import__('math').cos(a), cy + ro * __import__('math').sin(a))
             for a in [__import__('math').radians(v) for v in (-58, -20, 20, 58, 100, 140, 180, 220)]]
    inner = [(cx + ri * __import__('math').cos(a), cy + ri * __import__('math').sin(a))
             for a in [__import__('math').radians(v) for v in (220, 180, 140, 100, 58, 20, -20, -58)]]
    d.polygon(outer + inner, fill=WHITE)


def ring_moon(d):
    """Bold open ring: a crescent-shaped bite leaves a geometric C."""
    cx, cy = S * 0.5, S * 0.5
    r, w = S * 0.285, int(S * 0.085)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=WHITE)
    d.ellipse([cx - r + w, cy - r + w, cx + r - w, cy + r - w], fill=BOARD)
    ox, oy = cx + S * 0.125, cy - S * 0.085
    ir = S * 0.265
    d.ellipse([ox - ir, oy - ir, ox + ir, oy + ir], fill=BOARD)


variants = {
    'candidate-A-crescent': crescent,
    'candidate-B-fold': fold_crescent,
    'candidate-C-ring': ring_moon,
}
sizes = [(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48),
         (64, 64), (128, 128), (256, 256)]

for name, draw in variants.items():
    im, d = board()
    draw(d)
    png = os.path.join(OUT, name + '.png')
    im.resize((512, 512), Image.LANCZOS).save(png)
    im.save(os.path.join(OUT, name + '.ico'), format='ICO', sizes=sizes)
    print('wrote', png)
