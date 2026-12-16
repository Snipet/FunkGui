#!/usr/bin/env python3
"""Writes fonts/Inter/Inter-Regular-Latin.ttf: a Latin subset of Inter 4.0 Regular (SIL OFL 1.1, no Reserved Font Name;
fonts/Inter/LICENSE.txt) with TrueType outlines, for FunkGui's examples and tests. The library never embeds it.

    python3 -I tools/fonts/cut_inter.py [<Inter-Regular.otf>] [<out.ttf>]

The source is Debian/Ubuntu's fonts-inter 4.0+ds-1 (/usr/share/fonts/opentype/inter/Inter-Regular.otf, sha256
be6d709dcb730ddaf050cbdae6fe89bd56d5d14dc66885639bbf6f06bd03521b, CFF outlines). Kept: Basic Latin, Latin-1, Latin
Extended-A, general punctuation and a few symbols (the list below), the GPOS 'kern' feature, no hinting; the CFF
outlines become TrueType quadratics (cu2qu, 1 font unit of error), so the file exercises the glyf path and is a
plain .ttf for any application. Needs fontTools (`pip install --break-system-packages fonttools`).
"""

import hashlib
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fontlib  # noqa: E402

SOURCE = "/usr/share/fonts/opentype/inter/Inter-Regular.otf"
SOURCE_SHA256 = "be6d709dcb730ddaf050cbdae6fe89bd56d5d14dc66885639bbf6f06bd03521b"

UNICODES = (
    list(range(0x20, 0x7F))            # Basic Latin
    + list(range(0xA0, 0x100))         # Latin-1 Supplement
    + list(range(0x100, 0x180))        # Latin Extended-A
    + list(range(0x2010, 0x2028))      # dashes, quotes, bullet, ellipsis
    + [0x2030, 0x2032, 0x2033, 0x2039, 0x203A, 0x2044, 0x20AC, 0x2122, 0x2190, 0x2191, 0x2192, 0x2193, 0x2212,
       0x2713, 0x00D7]
)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(os.path.dirname(here))
    src = sys.argv[1] if len(sys.argv) > 1 else SOURCE
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, "fonts", "Inter", "Inter-Regular-Latin.ttf")
    with open(src, "rb") as f:
        digest = hashlib.sha256(f.read()).hexdigest()
    if digest != SOURCE_SHA256:
        print(f"warning: {src} is not the pinned source ({digest})", file=sys.stderr)
    font = fontlib.subset_font(src, UNICODES)
    fontlib.cff_to_truetype(font)
    data = fontlib.to_bytes(font)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "wb") as f:
        f.write(data)
    print(f"{out}: {len(data)} bytes, sha256 {hashlib.sha256(data).hexdigest()}")


if __name__ == "__main__":
    main()
