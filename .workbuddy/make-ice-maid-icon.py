"""Turn the ice maid portrait into app-icon variants."""
from PIL import Image, ImageDraw, ImageChops
from pathlib import Path

here = Path(__file__).parent
base = here / 'generated-images'
source = base / 'ice-maid.png'
S = 2048

portrait = Image.open(source).convert('RGBA').resize((S, S), Image.LANCZOS)

# Remove the white backdrop so the character can sit on any tile.
r, g, b, _ = portrait.split()
high = lambda ch: ch.point(lambda v: 255 if v >= 244 else 0)
white = ImageChops.multiply(ImageChops.multiply(high(r), high(g)), high(b))
portrait.putalpha(ImageChops.multiply(portrait.getchannel('A'), ImageChops.invert(white)))
cutout = portrait
portrait = Image.open(source).convert('RGBA').resize((S, S), Image.LANCZOS)

def tile(color):
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(im).rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.22), fill=color)
    return im

def clip(im):
    mask = Image.new('L', (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.22), fill=255)
    im.putalpha(ImageChops.multiply(im.getchannel('A'), mask))

def fit(im, scale=0.94):
    layer = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    w = int(S * scale)
    layer.paste(im.resize((w, w), Image.LANCZOS), ((S - w) // 2, (S - w) // 2))
    return layer

variants = {}
white_tile = tile((250, 250, 252, 255))
white_tile.alpha_composite(fit(portrait))
clip(white_tile)
variants['ice-maid-A-white'] = white_tile

dark = tile((18, 22, 38, 255))
dark.alpha_composite(fit(cutout, 0.98))
clip(dark)
variants['ice-maid-B-dark'] = dark

variants['ice-maid-C-transparent'] = fit(cutout, 0.98)

ice = tile((214, 232, 248, 255))
ice.alpha_composite(fit(cutout, 0.98))
clip(ice)
variants['ice-maid-D-iceblue'] = ice

sizes = [(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48),
         (64, 64), (128, 128), (256, 256)]
for name, im in variants.items():
    im.resize((512, 512), Image.LANCZOS).save(base / (name + '.png'))
    im.save(base / (name + '.ico'), format='ICO', sizes=sizes)
    print('wrote', name)
