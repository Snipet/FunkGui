#!/usr/bin/env python3
"""Writes the images example's pictures into examples/images/assets/: small, original, drawn here from shapes (no
third-party artwork), a few kB each. The SVG icons beside them are written by hand.

    python3 examples/images/make_assets.py

Needs Pillow. The output is deterministic for a given Pillow; the files are committed, so the build never runs this.
"""

import math
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "assets")


def lerp(a, b, t):
    return tuple(int(round(x + (y - x) * t)) for x, y in zip(a, b))


def landscape():
    """photo.jpg, 320 x 200: a sky, a sun, three hills and a lake (a JPEG, so a photograph's format)."""
    w, h = 320, 200
    im = Image.new("RGB", (w, h))
    px = im.load()
    top, horizon = (36, 59, 112), (244, 168, 120)
    for y in range(h):
        c = lerp(top, horizon, min(1.0, y / 130.0))
        for x in range(w):
            px[x, y] = c
    d = ImageDraw.Draw(im)
    d.ellipse((196, 58, 252, 114), fill=(255, 214, 140))
    hills = [((52, 74, 92), 120, 0.020, 18), ((40, 60, 72), 138, 0.031, 14), ((28, 44, 52), 152, 0.017, 10)]
    for colour, base, freq, amp in hills:
        pts = [(x, base - amp * math.sin(x * freq + base)) for x in range(0, w + 8, 8)]
        d.polygon(pts + [(w, h), (0, h)], fill=colour)
    for y in range(168, h):                                  # the lake, darker towards the bottom
        d.line((0, y, w, y), fill=lerp((70, 92, 128), (24, 34, 56), (y - 168) / 32.0))
    for i in range(6):                                        # the sun's reflection
        d.line((206 + i * 3, 172 + i * 4, 242 - i * 3, 172 + i * 4), fill=(236, 188, 140), width=2)
    im.save(os.path.join(OUT, "photo.jpg"), "JPEG", quality=82, optimize=True)


def badge():
    """badge.png, 96 x 96 RGBA: a rounded square with a soft ring, transparent around it (a PNG with alpha)."""
    s = 96
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((8, 8, s - 9, s - 9), radius=22, fill=(255, 90, 31, 255))
    d.ellipse((26, 26, s - 27, s - 27), outline=(255, 255, 255, 230), width=7)
    d.ellipse((42, 42, s - 43, s - 43), fill=(255, 255, 255, 255))
    d.rounded_rectangle((0, 0, s - 1, s - 1), radius=28, outline=(255, 90, 31, 90), width=4)
    im.save(os.path.join(OUT, "badge.png"), "PNG", optimize=True)


def spinner():
    """spinner.gif, 48 x 48, 12 frames at 80 ms, looping forever: eight dots, the bright one going round."""
    s, n = 48, 12
    frames = []
    for f in range(n):
        im = Image.new("RGB", (s, s), (30, 32, 38))
        d = ImageDraw.Draw(im)
        for i in range(n):
            a = 2.0 * math.pi * i / n - math.pi / 2.0
            age = (f - i) % n                                 # 0: the head of the tail
            t = max(0.0, 1.0 - age / 6.0)
            c = lerp((60, 64, 72), (127, 212, 232), t)
            r = 2.5 + 2.0 * t
            cx, cy = s / 2 + 16 * math.cos(a), s / 2 + 16 * math.sin(a)
            d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=c)
        frames.append(im.convert("P", palette=Image.ADAPTIVE, colors=32))
    frames[0].save(os.path.join(OUT, "spinner.gif"), save_all=True, append_images=frames[1:], duration=80, loop=0,
                   disposal=1, optimize=False)


def corrupt():
    """corrupt.png: a PNG's signature and then nothing a decoder can read (the example shows the reason)."""
    with open(os.path.join(OUT, "corrupt.png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + b"this is not a picture" * 4)


def main():
    os.makedirs(OUT, exist_ok=True)
    landscape()
    badge()
    spinner()
    corrupt()
    for name in sorted(os.listdir(OUT)):
        print("%-12s %6d bytes" % (name, os.path.getsize(os.path.join(OUT, name))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
