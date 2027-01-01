"""Draws the small pictures of the song page and the map icon: scripts/festival/ui/*.png"""
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter
out = Path(__file__).parent.parent / "scripts" / "festival" / "ui"
out.mkdir(parents=True, exist_ok=True)
N, S = 128, 4
def sheet(): 
    im = Image.new("L", (N * S, N * S), 0); return im, ImageDraw.Draw(im)
def save(mask, name, colour=(255, 255, 255)):
    im = Image.new("RGBA", (N, N), colour + (0,)); im.putalpha(mask.resize((N, N), Image.LANCZOS)); im.save(out / f"{name}.png")
P = lambda *v: [x * S for x in v]
im, d = sheet(); d.polygon([(64 * S + math.cos(math.radians(36 * i - 90)) * r * S, 68 * S + math.sin(math.radians(36 * i - 90)) * r * S) for i in range(10) for r in [62 if i % 2 == 0 else 27]], 255); save(im, "star")
im, d = sheet(); pts = []
for k in range(200):
    a = 2 * math.pi * k / 200; pts.append(((64 + 3.55 * 16 * math.sin(a) ** 3) * S, (58 - 3.55 * (13 * math.cos(a) - 5 * math.cos(2 * a) - 2 * math.cos(3 * a) - math.cos(4 * a))) * S))
d.polygon(pts, 255); save(im, "heart")
def pad(name, draw):
    im, d = sheet(); d.ellipse(P(2, 2, 126, 126), 255); draw(d); save(im, "pad_" + name)
W = 11 * S
def cross(name, arm):      # the D-pad with one of its arms lit
    im, d = sheet(); arms = dict(up=(46, 8, 82, 46), down=(46, 82, 82, 120), left=(8, 46, 46, 82), right=(82, 46, 120, 82))
    d.rounded_rectangle(P(44, 6, 84, 122), 10 * S, 90); d.rounded_rectangle(P(6, 44, 122, 84), 10 * S, 90); d.rounded_rectangle(P(*arms[arm]), 8 * S, 255); save(im, "pad_" + name)
for n in ("up", "down", "left", "right"): cross(n, n)
pad("cross", lambda d: (d.line(P(40, 40, 88, 88), 0, W), d.line(P(88, 40, 40, 88), 0, W)))
pad("circle", lambda d: d.ellipse(P(34, 34, 94, 94), None, 0, W))
pad("square", lambda d: d.rectangle(P(37, 37, 91, 91), None, 0, W))
pad("triangle", lambda d: d.line(P(64, 32, 97, 88, 31, 88, 64, 32, 97, 88), 0, W, "curve"))
# The map icon: only the microphone, the game's own plate shows around it
im, d = sheet(); q = Image.new("L", (N * S, N * S), 0); g = ImageDraw.Draw(q)
g.ellipse(P(40, 14, 88, 62), 255); g.polygon(P(45, 62, 83, 62, 71, 116, 57, 116), 255); g.rectangle(P(38, 54, 90, 62.8), 0)
q = q.rotate(-38, Image.BICUBIC, center=(64 * S, 64 * S)); q = q.resize((int(N * S * .84),) * 2, Image.LANCZOS); im.paste(q, ((N * S - q.width) // 2,) * 2); save(im, "mic")
# The same on its ground, for the map: black, and as big as the plate allows
ic = Image.new("RGB", (N * S, N * S), (140, 160, 213)); big = q.crop(q.getbbox()); k = N * S * .74 / max(big.size); big = big.resize((round(big.width * k), round(big.height * k)), Image.LANCZOS)
ic.paste((16, 16, 16), ((N * S - big.width) // 2, (N * S - big.height) // 2), big); ic.resize((N * 2, N * 2), Image.LANCZOS).save(out / "icon.png")
# What the screens are made of (festival_look.luau): the dark fade over the game, lines and the chosen row that fade out, slanted ends of tabs
def ease(k): k = min(1, max(0, k)); return k * k * (3 - 2 * k)
w, h = 640, 360; sh = Image.new("RGBA", (w, h)); px = sh.load()
for y in range(h):
    for x in range(w):
        side = .955 - .05 * ease(x / w / .46) - .40 * ease((x / w - .46) / .34); low = .62 * ease((y / h - .80) / .16)
        px[x, y] = (33, 30, 45, round(255 * (1 - (1 - side) * (1 - low))))
sh.save(out / "shade.png")
def strip(name, f, n=512):
    im = Image.new("RGBA", (n, 4), (255, 255, 255, 0)); im.putalpha(Image.frombytes("L", (n, 4), bytes(round(255 * f((i + .5) / n)) for i in range(n)) * 4)); im.save(out / f"{name}.png")
strip("line", lambda k: (1 - .62 * k) * (1 - ease((k - .78) / .22)))
strip("chosen", lambda k: 1 - .48 * ease((k - .46) / .44))
for name, pts in (("slant_left", [(23.5, 0), (24, 0), (24, 128), (0, 128)]), ("slant_right", [(0, 0), (24, 0), (.5, 128), (0, 128)])):
    im = Image.new("L", (24 * 8, 128 * 8), 0); ImageDraw.Draw(im).polygon([(x * 8, y * 8) for x, y in pts], 255)
    o = Image.new("RGBA", (24, 128), (255, 255, 255, 0)); o.putalpha(im.resize((24, 128), Image.LANCZOS)); o.save(out / f"{name}.png")
# Behind the loading screen and the settings
bg = Image.new("RGB", (w, h)); px = bg.load()
for y in range(h):
    for x in range(w): px[x, y] = tuple(round(a + (b - a) * ease(.66 * x / w + .5 * (1 - y / h) - .12)) for a, b in zip((27, 24, 38), (72, 56, 98)))
bg.save(out / "back.png")
print(sorted(p.name for p in out.iterdir()))
