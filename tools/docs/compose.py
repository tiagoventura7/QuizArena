#!/usr/bin/env python3
"""Turns the raw shots of make_images.sh into the README images."""
import os
import random
import sys

from PIL import Image, ImageDraw, ImageFilter

src, dst = sys.argv[1], sys.argv[2]
os.makedirs(dst, exist_ok=True)
W, H = 1920, 1080


def load(name):
    p = os.path.join(src, name)
    if name.endswith(".rgba"):
        im = Image.frombytes("RGBa", (W, H), open(p, "rb").read())  # premultiplied
        return im.convert("RGBA")
    return Image.open(p).convert("RGB")


def rounded(im, r):
    m = Image.new("L", im.size, 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, im.size[0] - 1, im.size[1] - 1], r, fill=255)
    im = im.convert("RGBA")
    im.putalpha(m)
    return im


def shadow_paste(canvas, im, x, y, r=24, blur=30, alpha=150):
    sh = Image.new("RGBA", (im.size[0] + blur * 4, im.size[1] + blur * 4), (0, 0, 0, 0))
    ImageDraw.Draw(sh).rounded_rectangle([blur * 2, blur * 2, blur * 2 + im.size[0], blur * 2 + im.size[1]], r, fill=(0, 0, 0, alpha))
    sh = sh.filter(ImageFilter.GaussianBlur(blur))
    canvas.alpha_composite(sh, (x - blur * 2, y - blur * 2 + blur // 2))
    canvas.alpha_composite(im, (x, y))


def phone_frame(path, width=360):
    im = Image.open(os.path.join(src, path)).convert("RGB")
    im = im.resize((width, int(im.size[1] * width / im.size[0])), Image.LANCZOS)
    bezel = 12
    frame = Image.new("RGBA", (im.size[0] + 2 * bezel, im.size[1] + 2 * bezel), (0, 0, 0, 0))
    ImageDraw.Draw(frame).rounded_rectangle([0, 0, frame.size[0] - 1, frame.size[1] - 1], 50, fill=(18, 16, 30, 255),
                                            outline=(78, 72, 112, 255), width=3)
    frame.alpha_composite(rounded(im, 40), (bezel, bezel))
    return frame


def backdrop(w, h):
    bg = Image.new("RGBA", (w, h), (12, 10, 26, 255))
    glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(glow)
    d.ellipse([-w * 0.2, -h * 0.6, w * 0.6, h * 0.8], fill=(110, 80, 255, 90))
    d.ellipse([w * 0.55, h * 0.3, w * 1.3, h * 1.5], fill=(255, 80, 160, 60))
    bg.alpha_composite(glow.filter(ImageFilter.GaussianBlur(160)))
    return bg


def save_screen(name, out, size=(1280, 720)):
    im = load(name).resize(size, Image.LANCZOS)
    im.save(os.path.join(dst, out), optimize=True)
    return im


save_screen("lobby.ppm", "lobby.png")
save_screen("question.ppm", "question.png")
save_screen("reveal.ppm", "reveal.png")
save_screen("leaderboard.ppm", "leaderboard.png")
light = save_screen("light.ppm", "theme-light.png")
save_screen("image-question.ppm", "image-question.png")
save_screen("text-open.ppm", "text-open.png")
save_screen("text-reveal.ppm", "text-reveal.png")

# hero: screen + phone
hero = backdrop(1600, 860)
scr = rounded(load("question.ppm").resize((1200, 675), Image.LANCZOS), 22)
shadow_paste(hero, scr, 60, 92)
ph = phone_frame("phone-answer.png", 320)
shadow_paste(hero, ph, 1600 - ph.size[0] - 60, 860 - ph.size[1] - 36, r=50)
hero.convert("RGB").save(os.path.join(dst, "hero.png"), optimize=True)

# phones
frames = [phone_frame(n, 300) for n in ["phone-join.png", "phone-answer.png", "phone-result.png", "phone-leaderboard.png"]]
pw = sum(f.size[0] for f in frames) + 44 * (len(frames) + 1)
canvas = backdrop(pw, max(f.size[1] for f in frames) + 88)
x = 44
for f in frames:
    shadow_paste(canvas, f, x, 44, r=50)
    x += f.size[0] + 44
canvas.convert("RGB").save(os.path.join(dst, "phones.png"), optimize=True)

# written answers on the phone
frames = [phone_frame(n, 300) for n in ["phone-text.png", "phone-picked.png"]]
canvas = backdrop(sum(f.size[0] for f in frames) + 44 * 3, max(f.size[1] for f in frames) + 88)
x = 44
for f in frames:
    shadow_paste(canvas, f, x, 44, r=50)
    x += f.size[0] + 44
canvas.convert("RGB").save(os.path.join(dst, "phones-text.png"), optimize=True)

# control panel
for n in ["admin.png", "admin-players.png", "admin-text.png"]:
    Image.open(os.path.join(src, n)).convert("RGB").save(os.path.join(dst, n), optimize=True)

# transparent theme over a stage-like picture (drawn here, not a photo)
stage = Image.new("RGBA", (W, H), (5, 4, 12, 255))
for i, (cx, col) in enumerate([(300, (255, 60, 140)), (800, (80, 120, 255)), (1250, (255, 170, 40)), (1700, (120, 80, 255))]):
    beam = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(beam).polygon([(cx - 30, 0), (cx + 30, 0), (cx + 380 - i * 90, H), (cx - 380 + i * 60, H)], fill=col + (80,))
    stage.alpha_composite(beam.filter(ImageFilter.GaussianBlur(40)))
crowd = Image.new("RGBA", (W, H), (0, 0, 0, 0))
cd = ImageDraw.Draw(crowd)
rnd = random.Random(3)
for _ in range(140):
    x, y, r = rnd.randint(-40, W + 40), rnd.randint(900, 1030), rnd.randint(34, 52)
    cd.ellipse([x - r, y - r, x + r, y + r], fill=(0, 0, 0, 255))
    cd.rectangle([x - r * 1.4, y + r * 0.6, x + r * 1.4, H], fill=(0, 0, 0, 255))
stage.alpha_composite(crowd.filter(ImageFilter.GaussianBlur(2)))
stage.alpha_composite(load("transparent.rgba"))
transparent = stage.convert("RGB").resize((1280, 720), Image.LANCZOS)
transparent.save(os.path.join(dst, "theme-transparent.png"), optimize=True)

# themes side by side
both = Image.new("RGB", (1280 * 2 + 30, 720), (12, 10, 26))
both.paste(light, (0, 0))
both.paste(transparent, (1310, 0))
both.resize((1600, 720 * 1600 // 2590), Image.LANCZOS).save(os.path.join(dst, "themes.png"), optimize=True)
print("images written to", dst)
