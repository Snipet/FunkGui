#!/usr/bin/env python3
"""Writes test/unit/media_fixtures.h: the media tests' files as byte arrays (fg.media.*), so that the tests need no
file at run time and run in every configuration (Windows, wasm32 under node).

    python3 tools/media/make_fixtures.py [<repo root>]

Needs Pillow (PNG, JPEG, BMP) and ImageMagick's `convert` (the interlaced PNG). The GIFs and the PNM are written by
hand (a GIF encoder of our own, so that every frame's rectangle, disposal, transparency and delay is exactly what the
tests expect; Pillow would optimise them). The pixel patterns are the functions below; test/unit/media_decode.cpp
repeats them.
"""

import io
import os
import subprocess
import sys
import tempfile

from PIL import Image


# ---- Patterns (repeated in test/unit/media_decode.cpp) ------------------------------------------------------------------
def rgb_pattern(x, y):
    return (x * 36 % 256, y * 50 % 256, (x + y) * 20 % 256)


def rgba_pattern(x, y):
    return (x * 40 % 256, 255 - y * 60, (x * y * 17) % 256, (x * 40 + y * 10 + 15) % 256)


def png_rgb():
    im = Image.new("RGB", (7, 5))
    im.putdata([rgb_pattern(x, y) for y in range(5) for x in range(7)])
    return save(im, "PNG")


def png_rgba():
    im = Image.new("RGBA", (6, 4))
    im.putdata([rgba_pattern(x, y) for y in range(4) for x in range(6)])
    return save(im, "PNG")


PALETTE = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (250, 250, 250)]


def png_palette():
    im = Image.new("P", (5, 3))
    flat = []
    for c in PALETTE:
        flat += list(c)
    im.putpalette(flat + [0] * (768 - len(flat)))
    im.putdata([(x + y) % 4 for y in range(3) for x in range(5)])
    # index 3 is half transparent (tRNS)
    return save(im, "PNG", transparency=bytes([255, 255, 255, 128]))


def png_gray16():
    im = Image.new("I;16", (4, 3))
    im.putdata([(x * 16411 + y * 5003) % 65536 for y in range(3) for x in range(4)])
    return save(im, "PNG")


def png_interlaced():
    im = Image.new("RGB", (9, 9))
    im.putdata([rgb_pattern(x, y) for y in range(9) for x in range(9)])
    with tempfile.TemporaryDirectory() as d:
        src, dst = os.path.join(d, "in.png"), os.path.join(d, "out.png")
        im.save(src)
        subprocess.run(["convert", src, "-strip", "-interlace", "PNG", "PNG24:" + dst], check=True)
        data = open(dst, "rb").read()
    # IHDR's interlace byte (offset 8 + 8 + 12) must be 1 (Adam7)
    assert data[28] == 1, "convert did not interlace"
    return data


# 16 x 16 in four 8 x 8 blocks of one colour each: JPEG keeps them within a few levels at quality 95, 4:4:4.
JPEG_BLOCKS = [(200, 40, 40), (40, 200, 40), (40, 40, 200), (220, 220, 60)]


def jpeg_image():
    im = Image.new("RGB", (16, 16))
    im.putdata([JPEG_BLOCKS[(y // 8) * 2 + x // 8] for y in range(16) for x in range(16)])
    return im


def jpeg_baseline():
    return save(jpeg_image(), "JPEG", quality=95, subsampling=0)


def jpeg_progressive():
    return save(jpeg_image(), "JPEG", quality=95, subsampling=0, progressive=True)


def bmp_rgb():
    im = Image.new("RGB", (5, 3))
    im.putdata([rgb_pattern(x, y) for y in range(3) for x in range(5)])
    return save(im, "BMP")


def pnm_p6():
    px = bytes(sum((list(rgb_pattern(x, y)) for y in range(2) for x in range(3)), []))
    return b"P6\n3 2\n255\n" + px


def save(im, fmt, **kw):
    b = io.BytesIO()
    im.save(b, fmt, **kw)
    return b.getvalue()


# ---- GIF, by hand -----------------------------------------------------------------------------------------------------
GIF_PALETTE = [(0, 0, 0), (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255), (0, 0, 0), (0, 0, 0), (0, 0, 0)]


def lzw(indices, min_code=3):
    """GIF LZW data that only ever emits literals, clearing often enough that the code size never grows."""
    clear, eoi = 1 << min_code, (1 << min_code) + 1
    width = min_code + 1
    codes = []
    for i, v in enumerate(indices):
        if i % 4 == 0:
            codes.append(clear)
        codes.append(v)
    codes.append(eoi)
    out, acc, n = bytearray(), 0, 0
    for c in codes:
        acc |= c << n
        n += width
        while n >= 8:
            out.append(acc & 0xFF)
            acc >>= 8
            n -= 8
    if n:
        out.append(acc & 0xFF)
    blocks = bytearray([min_code])
    for i in range(0, len(out), 255):
        chunk = out[i:i + 255]
        blocks += bytes([len(chunk)]) + chunk
    blocks.append(0)
    return bytes(blocks)


def gif(w, h, frames, loop=None, palette=GIF_PALETTE):
    """frames: (x, y, fw, fh, indices, disposal, delay_cs, transparent index or None)."""
    out = bytearray(b"GIF89a")
    out += w.to_bytes(2, "little") + h.to_bytes(2, "little")
    out += bytes([0x80 | 0x70 | 2, 0, 0])            # global table of 8, background index 0
    for c in palette:
        out += bytes(c)
    if loop is not None:
        out += b"\x21\xFF\x0BNETSCAPE2.0\x03\x01" + loop.to_bytes(2, "little") + b"\x00"
    for (x, y, fw, fh, idx, disposal, delay, transparent) in frames:
        flags = (disposal << 2) | (1 if transparent is not None else 0)
        out += bytes([0x21, 0xF9, 4, flags]) + delay.to_bytes(2, "little") + bytes([transparent or 0, 0])
        out += b"\x2C" + x.to_bytes(2, "little") + y.to_bytes(2, "little") + fw.to_bytes(2, "little")
        out += fh.to_bytes(2, "little") + b"\x00"
        out += lzw(idx)
    out += b"\x3B"
    return bytes(out)


# The animation (test/unit/media_decode.cpp gif.*): an 8 x 6 canvas, palette 0 black (transparent where a frame says so),
# 1 red, 2 green, 3 blue, 4 white.
def anim_frames():
    f0 = [1] * 48
    f0[0] = 0                                        # (0, 0) transparent over a cleared canvas
    f1 = [2, 0, 2, 2, 2, 2]                          # 3 x 2 at (2, 1); local (1, 0) transparent: red shows through
    f2 = [3] * 4                                     # 2 x 2 at (5, 3), restored to the previous picture after
    f3 = [4] * 8                                     # 8 x 1 at (0, 5)
    f4 = [3]                                         # 1 x 1 at (7, 0)
    return [
        (0, 0, 8, 6, f0, 1, 10, 0),                  # 100 ms, keep
        (2, 1, 3, 2, f1, 2, 0, 0),                   # 0 -> 100 ms, restore to background
        (5, 3, 2, 2, f2, 3, 25, 0),                  # 250 ms, restore to previous
        (0, 5, 8, 1, f3, 1, 1, 0),                   # 10 ms -> 100 ms
        (7, 0, 1, 1, f4, 1, 2, 0),                   # 20 ms
    ]


def gif_anim_forever():
    return gif(8, 6, anim_frames(), loop=0)


def gif_anim_twice():
    return gif(8, 6, anim_frames(), loop=2)


def gif_anim_once():
    return gif(8, 6, anim_frames(), loop=None)


def gif_big():
    """96 x 64, 10 full frames; frame i is palette index (i % 4) + 1 everywhere, delay (i + 1) * 10 ms."""
    return gif(96, 64, [(0, 0, 96, 64, [(i % 4) + 1] * 6144, 1, i + 1, None) for i in range(10)], loop=0)


# ---- SVG ---------------------------------------------------------------------------------------------------------------
SVG_SHAPES = """<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20">
  <rect x="0" y="0" width="20" height="20" fill="#ff0000"/>
  <circle cx="30" cy="10" r="8" fill="rgb(0,0,255)"/>
</svg>
"""

SVG_PATH = """<?xml version="1.0" encoding="UTF-8"?>
<!-- a comment before the root -->
<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 32 32">
  <path d="M4 28 L16 4 L28 28 Z" fill="#00ff00" stroke="#000000" stroke-width="2"/>
  <path d="M2 2 h6 v6 h-6 z" fill="none" stroke="#0000ff" stroke-width="2" stroke-dasharray="3 1"/>
</svg>
"""

SVG_GRADIENT = """<svg xmlns="http://www.w3.org/2000/svg" width="100" height="10">
  <defs>
    <linearGradient id="g" x1="0%" y1="0%" x2="100%" y2="0%">
      <stop offset="0" stop-color="#000000"/>
      <stop offset="1" stop-color="#ffffff"/>
    </linearGradient>
    <radialGradient id="r" cx="50%" cy="50%" r="50%">
      <stop offset="0" stop-color="#ff0000"/>
      <stop offset="1" stop-color="#ff0000" stop-opacity="0"/>
    </radialGradient>
  </defs>
  <rect width="100" height="10" fill="url(#g)"/>
</svg>
"""

SVG_VIEWBOX = """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 100">
  <rect x="0" y="0" width="100" height="100" fill="#00ff00"/>
  <rect x="100" y="0" width="100" height="100" fill="#ffff00"/>
</svg>
"""

# width 100 x height 50 around a square viewBox: nanosvg centres it (xMidYMid meet), 50 x 50 at x 25..75.
SVG_ASPECT = """<svg xmlns="http://www.w3.org/2000/svg" width="100" height="50" viewBox="0 0 10 10">
  <rect width="10" height="10" fill="#0000ff"/>
</svg>
"""

SVG_ICON = """<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24">
  <path d="M4 4 H20 V20 H4 Z" fill="currentColor"/>
  <rect x="0" y="0" width="2" height="2" fill="#ff0000"/>
  <rect x="22" y="22" width="2" height="2" fill="currentColor" fill-opacity="0.5"/>
</svg>
"""


def svg(text):
    return text.encode("utf-8")


FIXTURES = [
    ("png_rgb", png_rgb),
    ("png_rgba", png_rgba),
    ("png_palette", png_palette),
    ("png_gray16", png_gray16),
    ("png_interlaced", png_interlaced),
    ("jpeg_baseline", jpeg_baseline),
    ("jpeg_progressive", jpeg_progressive),
    ("bmp_rgb", bmp_rgb),
    ("pnm_p6", pnm_p6),
    ("gif_anim_forever", gif_anim_forever),
    ("gif_anim_twice", gif_anim_twice),
    ("gif_anim_once", gif_anim_once),
    ("gif_big", gif_big),
    ("svg_shapes", lambda: svg(SVG_SHAPES)),
    ("svg_path", lambda: svg(SVG_PATH)),
    ("svg_gradient", lambda: svg(SVG_GRADIENT)),
    ("svg_viewbox", lambda: svg(SVG_VIEWBOX)),
    ("svg_aspect", lambda: svg(SVG_ASPECT)),
    ("svg_icon", lambda: svg(SVG_ICON)),
]


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "..")
    lines = [
        "#pragma once",
        "",
        "// Generated by tools/media/make_fixtures.py: do not edit. The media tests' files as bytes (fg.media.*).",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "#include <span>",
        "",
        "namespace media_fixtures",
        "{",
    ]
    names = []
    for name, make in FIXTURES:
        data = make()
        names.append(name)
        lines.append(f"    inline constexpr uint8_t {name}_bytes[{len(data)}] = {{")
        for i in range(0, len(data), 24):
            lines.append("        " + ", ".join(f"0x{b:02x}" for b in data[i:i + 24]) + ",")
        lines.append("    };")
        lines.append(f"    inline constexpr std::span<const uint8_t> {name}{{ {name}_bytes }};")
        lines.append("")
    lines.append("    struct Named")
    lines.append("    {")
    lines.append("        const char* name;")
    lines.append("        std::span<const uint8_t> bytes;")
    lines.append("    };")
    lines.append(f"    inline constexpr Named all[{len(names)}] = {{")
    for n in names:
        lines.append(f'        {{ "{n}", {n} }},')
    lines.append("    };")
    lines.append("}")
    path = os.path.join(root, "test", "unit", "media_fixtures.h")
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"wrote {path}")


if __name__ == "__main__":
    main()
