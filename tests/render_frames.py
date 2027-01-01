"""Turns what the offline rig's HUD drew into pictures: render_frames.py <file.frames> <out folder> [seconds...]"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

W, H, AA = 2560, 1440, 1
frames, cur = {}, None
for line in Path(sys.argv[1]).read_text(encoding="utf-8").splitlines():
    if line.startswith("F "):
        cur = frames.setdefault(float(line[2:]), [])
    elif cur is not None:
        cur.append(line)
out = Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
font = ImageFont.truetype("C:/Windows/Fonts/segoeui.ttf", 20)
for want in map(float, sys.argv[3:] or ["8"]):
    t = min(frames, key=lambda k: abs(k - want))
    img = Image.new("RGB", (W, H), (70, 95, 120))
    for l in frames[t]:
        kind, *p = l.split(" ", 9 if l[0] == "T" else -1)
        layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        d = ImageDraw.Draw(layer)
        if kind == "R":
            x, y, w, h, r, g, b, a, rd = map(float, p)
            x, y = round(x), round(y)
            box = (x, y, max(x, round(x + w - 1)), max(y, round(y + h - 1)))
            c = tuple(int(v * 255) for v in (r, g, b, min(1, max(0, a))))
            rd = int(min(rd, (box[2] - box[0]) / 2 - 1, (box[3] - box[1]) / 2 - 1))
            d.rounded_rectangle(box, rd, c) if rd >= 2 and w > 6 and h > 6 else d.rectangle(box, c)
        elif kind == "I":
            x, y, w, h, r, g, b, a = map(float, p[:8])
            pic = Image.open(Path(__file__).parent.parent / "scripts" / p[8]).convert("RGBA").resize((round(w), round(h)), Image.BILINEAR)
            ch = [c.point(lambda v, k=k: int(v * min(1, k))) for c, k in zip(pic.split(), (r, g, b, a))]
            layer.paste(Image.merge("RGBA", ch), (round(x), round(y)))
        elif kind == "L":
            x, y, x2, y2, r, g, b, a, th = map(float, p)
            d.line((x, y, x2, y2), tuple(int(v * 255) for v in (r, g, b, a)), max(1, round(th)))
        elif kind == "T":
            x, y, r, g, b, a = map(float, p[:6])
            t_, f_, an = " ".join(p[6:]), font, "la"
            if t_.startswith("#"): # our own font: as high as the overlay makes it
                px, t_ = t_[1:].split("|", 1); px = int(px)
                name, tall, up = (("Roboto-Medium", 1.172, .927), ("BarlowCondensed-SemiBold", 1.2, 1), ("Lexend", 1.25, 1))[px // 1000]; px %= 1000
                d.text((x, y + px * up / tall), t_, font=ImageFont.truetype(str(Path(__file__).parent.parent / f"scripts/festival/fonts/{name}.ttf"), round(px / tall)), anchor="ls", fill=tuple(int(v * 255) for v in (r, g, b, max(0, a)))); img = Image.alpha_composite(img.convert("RGBA"), layer).convert("RGB"); continue
            if t_.startswith("@"):
                px, wt, al, t_ = t_[1:].split("|", 3)
                f_ = ImageFont.truetype("C:/Windows/Fonts/" + ("segoeuib.ttf" if wt == "2" else "segoeui.ttf"), max(1, round(float(px) * 0.78)))
                an = {0: "la", 1: "ma", 2: "ra"}[int(float(al))]
            d.text((x, y), t_, font=f_, anchor=an, fill=tuple(int(v * 255) for v in (r, g, b, max(0, a))))
        img = Image.alpha_composite(img.convert("RGBA"), layer).convert("RGB")
    f = out / f"{Path(sys.argv[1]).stem}_{t:.1f}.png"
    img.resize((W // 2, H // 2)).save(f)
    print(f, len(frames[t]), "draws")
