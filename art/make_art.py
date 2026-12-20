"""Generates the VitaTrader4 bubble icon and LiveArea images.

Requires Pillow and macOS system fonts (DIN Alternate, Avenir Next).
Run:  python3 art/make_art.py
Writes 8-bit palette PNGs, as the Vita expects, into sce_sys/.
"""
import math
import os
import random
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 4  # supersampling factor

# Astro UX Design System dark tokens (@astrouxds/tokens 1.14).
NAVY = (16, 25, 35)      # background-base-default #101923
DEEP = (10, 16, 23)
HEADER = (23, 38, 53)    # background-surface-header #172635
PANEL = (27, 45, 62)     # background-surface-default #1b2d3e
GRID = (28, 56, 81)      # background-surface-hover #1c3851
TEAL = (86, 240, 0)      # status-normal #56f000 (rising)
RED = (255, 56, 56)      # status-critical #ff3838 (falling)
GOLD = (77, 172, 255)    # interactive-default #4dacff
WHITE = (255, 255, 255)  # text-primary
MUTED = (164, 171, 182)  # status-off / placeholder #a4abb6

DIN = "/System/Library/Fonts/Supplemental/DIN Alternate Bold.ttf"
AVENIR = "/System/Library/Fonts/Avenir Next.ttc"


def font(path, size, index=0):
    return ImageFont.truetype(path, size * S, index=index)


def gradient(w, h, top, bottom, glow=None):
    img = Image.new("RGB", (w * S, h * S))
    px = img.load()
    for y in range(h * S):
        t = y / (h * S - 1)
        row = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3))
        for x in range(w * S):
            px[x, y] = row
    if glow:
        cx, cy, r, col, strength = glow
        layer = Image.new("RGB", img.size, (0, 0, 0))
        d = ImageDraw.Draw(layer)
        d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=col)
        layer = layer.filter(ImageFilter.GaussianBlur(r * S / 2))
        img = Image.blend(img, Image.composite(layer, img, layer.convert("L")), strength)
    return img


def grid(d, w, h, step, colour):
    for x in range(0, w + 1, step):
        d.line([(x * S, 0), (x * S, h * S)], fill=colour, width=S)
    for y in range(0, h + 1, step):
        d.line([(0, y * S), (w * S, y * S)], fill=colour, width=S)


def series(n, seed, start, drift, vol):
    """Deterministic up-trending candles: (open, high, low, close)."""
    rnd = random.Random(seed)
    out, price = [], start
    for i in range(n):
        o = price
        c = o + drift + rnd.uniform(-vol, vol) * (1.4 if i % 5 == 3 else 1)
        h = max(o, c) + rnd.uniform(0.1, 0.6) * vol
        l = min(o, c) - rnd.uniform(0.1, 0.6) * vol
        out.append((o, h, l, c))
        price = c
    return out


def candles(d, bars, x0, x1, y_of, body=0.62, wick=1.0):
    step = (x1 - x0) / len(bars)
    centres = []
    for i, (o, h, l, c) in enumerate(bars):
        x = x0 + step * (i + 0.5)
        col = TEAL if c >= o else RED
        d.line([(x * S, y_of(h) * S), (x * S, y_of(l) * S)], fill=col, width=max(1, int(wick * S)))
        top, bot = y_of(max(o, c)), y_of(min(o, c))
        if bot - top < 1.2:
            bot = top + 1.2
        half = step * body / 2
        d.rectangle([(x - half) * S, top * S, (x + half) * S, bot * S], fill=col)
        centres.append((x, c))
    return centres


def smooth(points, k):
    out = []
    for i in range(len(points)):
        win = points[max(0, i - k + 1): i + 1]
        out.append((points[i][0], sum(p[1] for p in win) / len(win)))
    return out


def glow_line(img, pts, colour, width, blur):
    layer = Image.new("RGB", img.size, (0, 0, 0))
    ImageDraw.Draw(layer).line([(x * S, y * S) for x, y in pts], fill=colour, width=int(width * 3 * S), joint="curve")
    layer = layer.filter(ImageFilter.GaussianBlur(blur * S))
    img.paste(Image.composite(layer, img, layer.convert("L").point(lambda v: int(v * 0.55))))
    ImageDraw.Draw(img).line([(x * S, y * S) for x, y in pts], fill=colour, width=int(width * S), joint="curve")


def finish(img, w, h, path):
    img = img.resize((w, h), Image.LANCZOS)
    pal = img.quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal.save(path, optimize=True)
    print("wrote", os.path.relpath(path, ROOT), pal.size, pal.mode)


def mark(d, cx, cy, size):
    """The logo mark: three rising candles inside a rounded square."""
    r = size / 2
    d.rounded_rectangle([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S],
                        radius=size * 0.22 * S, fill=PANEL, outline=GOLD, width=max(1, int(size * 0.035 * S)))
    specs = [(-0.26, 0.20, -0.06, 0.32, -0.16, RED),   # x, open, close, high, low (fractions of r, +down)
             (0.00, 0.10, -0.22, 0.22, -0.34, TEAL),
             (0.26, -0.12, -0.42, 0.00, -0.54, TEAL)]
    for x, o, c, lo, hi, col in specs:
        X = cx + x * r * 1.3
        d.line([(X * S, (cy + lo * r * 1.4) * S), (X * S, (cy + hi * r * 1.2) * S)], fill=col, width=max(1, int(size * 0.03 * S)))
        top, bot = cy + min(o, c) * r * 1.3, cy + max(o, c) * r * 1.3
        bw = size * 0.075
        d.rectangle([(X - bw) * S, top * S, (X + bw) * S, bot * S], fill=col)


def icon():
    # The Vita shows the icon inside a circle, so keep everything near the centre.
    w = h = 128
    img = gradient(w, h, HEADER, DEEP, glow=(64, 50, 60, GOLD, 0.22))
    d = ImageDraw.Draw(img)
    grid(d, w, h, 16, PANEL)
    specs = [(40, 70, 82, 58, 92, RED),  # x, open, close, high, low (pixels)
             (64, 76, 54, 44, 84, TEAL),
             (88, 56, 30, 22, 64, TEAL)]
    for x, o, c, hi, lo, col in specs:
        d.line([(x * S, hi * S), (x * S, lo * S)], fill=col, width=3 * S)
        d.rounded_rectangle([(x - 8) * S, min(o, c) * S, (x + 8) * S, max(o, c) * S], radius=2 * S, fill=col)
    glow_line(img, [(30, 90), (52, 78), (76, 62), (100, 40)], GOLD, 2.4, 3)
    d = ImageDraw.Draw(img)
    d.text((64 * S, 116 * S), "VT4", font=font(DIN, 22), fill=WHITE, anchor="ms")
    finish(img, w, h, os.path.join(ROOT, "sce_sys/icon0.png"))


def background():
    w, h = 840, 500
    img = gradient(w, h, HEADER, DEEP, glow=(640, 180, 260, GOLD, 0.16))
    d = ImageDraw.Draw(img)
    grid(d, w, h, 40, PANEL)
    bars = series(46, 21, 0, 0.42, 1.6)
    lo = min(b[2] for b in bars)
    hi = max(b[1] for b in bars)
    y_of = lambda p: 470 - 290 * (p - lo) / (hi - lo)
    pts = candles(d, bars, 330, 832, y_of, body=0.6, wick=1.4)
    glow_line(img, [(x, y_of(p)) for x, p in smooth(pts, 6)], GOLD, 2.6, 5)
    # Left side fades the chart so the title stays readable.
    fade = Image.new("L", img.size, 0)
    fd = ImageDraw.Draw(fade)
    for x in range(0, 520 * S, S):
        a = int(255 * max(0.0, 1 - x / (520 * S)) ** 1.3)
        fd.line([(x, 0), (x, h * S)], fill=a)
    base = gradient(w, h, HEADER, DEEP)
    img = Image.composite(base, img, fade)
    d = ImageDraw.Draw(img)
    mark(d, 92, 112, 76)
    d.text((148 * S, 132 * S), "VitaTrader4", font=font(DIN, 50), fill=WHITE, anchor="ls")
    d.text((150 * S, 160 * S), "CHARTS  ·  12 INDICATORS  ·  DRAWING TOOLS", font=font(AVENIR, 14, 1), fill=MUTED, anchor="ls")
    # Status chip: this build trades only simulated practice accounts.
    chip = "PRACTICE MODE"
    cf = font(AVENIR, 13, 2)
    cw = d.textlength(chip, font=cf) / S
    d.rounded_rectangle([54 * S, 196 * S, (54 + cw + 28) * S, 224 * S], radius=14 * S, outline=GOLD, width=2 * S)
    d.text(((54 + 14) * S, 215 * S), chip, font=cf, fill=GOLD, anchor="ls")
    finish(img, w, h, os.path.join(ROOT, "sce_sys/livearea/contents/bg.png"))


def startup():
    w, h = 280, 158
    img = gradient(w, h, HEADER, DEEP, glow=(140, 60, 110, GOLD, 0.2))
    d = ImageDraw.Draw(img)
    grid(d, w, h, 20, PANEL)
    mark(d, 140, 58, 58)
    f = font(DIN, 26)
    d.text((140 * S, 120 * S), "VitaTrader4", font=f, fill=WHITE, anchor="ms")
    d.text((140 * S, 141 * S), "START", font=font(AVENIR, 12, 2), fill=GOLD, anchor="ms")
    finish(img, w, h, os.path.join(ROOT, "sce_sys/livearea/contents/startup.png"))


if __name__ == "__main__":
    icon()
    background()
    startup()
