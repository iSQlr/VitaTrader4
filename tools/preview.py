"""Renders preview/*.txt from tools/preview.cpp into PNGs (needs Pillow).

Text uses a system font at roughly the Vita PGF size, so spacing is close to,
but not exactly, what the console draws.
"""
import glob
import os
import sys
from PIL import Image, ImageDraw, ImageFont

FONT = "/System/Library/Fonts/HelveticaNeue.ttc"


def rgba(abgr):
    v = int(abgr)
    return (v & 255, (v >> 8) & 255, (v >> 16) & 255, (v >> 24) & 255)


def render(path):
    img = Image.new("RGBA", (960, 544))
    d = ImageDraw.Draw(img)
    for line in open(path):
        kind, *rest = line.rstrip("\n").split(" ", 6 if line[0] == "T" else 99)
        if kind == "B":
            d.rectangle([0, 0, 960, 544], fill=rgba(rest[0]))
        elif kind == "R":
            x, y, w, h = map(float, rest[:4])
            if w > 0 and h > 0:
                d.rectangle([x, y, x + w - 1, y + h - 1], fill=rgba(rest[4]))
        elif kind == "C":
            x, y, r = map(float, rest[:3])
            d.ellipse([x - r, y - r, x + r, y + r], fill=rgba(rest[3]))
        elif kind == "L":
            x0, y0, x1, y1 = map(float, rest[:4])
            d.line([x0, y0, x1, y1], fill=rgba(rest[4]), width=1)
        elif kind == "T":
            x, y, c, scale = int(rest[0]), int(rest[1]), rest[2], float(rest[3])
            text = line.split(" ", 5)[5].rstrip("\n")
            f = ImageFont.truetype(FONT, int(round(22 * scale)))
            d.text((x, y), text, font=f, fill=rgba(c), anchor="ls")
    out = os.path.splitext(path)[0] + ".png"
    img.convert("RGB").save(out)
    return out


if __name__ == "__main__":
    for p in sorted(glob.glob(os.path.join(sys.argv[1] if len(sys.argv) > 1 else "preview", "*.txt"))):
        print(render(p))
