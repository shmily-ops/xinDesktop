"""Turn the ice mascot portrait into app-icon variants."""
from PIL import Image, ImageDraw, ImageChops
from pathlib import Path

here = Path(__file__).parent
base = here / 'generated-images'
src = Image.open(base / 'ice-mascot.png').convert('RGBA')
S = 2048
src = src.resize((S, S), Image.LANCZOS)

# Remove the white backdrop so the character can sit on any tile.
r, g, b, _ = src.split()
high = lambda ch: ch.point(lambda v: 255 if v >= 244 else 0)
white = ImageChops.multiply(ImageChops.multiply(high(r), high(g)), high(b))
src.putalpha(ImageChops.multiply(src.getchannel('A'), ImageChops.invert(white)))
cutout = src

def tile(color):
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.22), fill=color)
    return im

def clip(im):
    mask = Image.new('L', (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.22), fill=255)
    im.putalpha(ImageChops.multiply(im.getchannel('A'), mask))

# The portrait already fills the canvas; give it a little breathing room.
def fit(im, scale=0.94):
    layer = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    w = int(S * scale)
    layer.paste(im.resize((w, w), Image.LANCZOS), ((S - w) // 2, (S - w) // 2))
    return layer

variants = {}
# 1: white rounded tile with the original portrait (safest on any taskbar)
white_tile = tile((250, 250, 252, 255))
portrait = Image.open(base / 'ice-mascot.png').convert('RGBA').resize((S, S), Image.LANCZOS)
white_tile.alpha_composite(fit(portrait))
clip(white_tile)
variants['ice-A-white'] = white_tile

# 2: dark glass tile with the cut-out character
dark = tile((18, 22, 38, 255))
dark.alpha_composite(fit(cutout, 0.98))
clip(dark)
variants['ice-B-dark'] = dark

# 3: transparent, character only
transparent = fit(cutout, 0.98)
variants['ice-C-transparent'] = transparent

sizes = [(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48),
         (64, 64), (128, 128), (256, 256)]
for name, im in variants.items():
    im.resize((512, 512), Image.LANCZOS).save(base / (name + '.png'))
    im.save(base / (name + '.ico'), format='ICO', sizes=sizes)
    print('wrote', name)
