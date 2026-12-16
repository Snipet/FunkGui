#!/usr/bin/env python3
"""Measures what font files need of the glyph budgets in src/text/TrueType.h (text/Fonts.h states them), and checks
that TrueTypeFace's count of CFF interpreter steps (cffOps, a replica of stb_truetype's charstring interpreter) is the
number of steps stb_truetype's interpreter takes, glyph for glyph.

    python3 -I tools/fonts/measure_budgets.py <build dir> <font file>...      e.g. $(fc-list --format '%{file}\\n')

It copies src/text/TrueType.cpp and third_party/stb/stb_truetype.h into <build dir>/measure_budgets/ with one line
added to the copy of the interpreter (a step counter for its counting pass), compiles them with
tools/fonts/measure_budgets.cpp by the host's c++ (or $CXX), and runs it on the files. Per face it prints the largest
CFF steps, TrueType points and components, outline vertices, flattened edges and their span in texels at the base
size (48 px from ascent to descent), how many glyphs a budget refuses, and whether the GPOS kerning is over its cap;
then every glyph whose two step counts differ (there must be none). Nothing in the build uses it.
"""

import os
import shlex
import subprocess
import sys


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    out = os.path.join(os.path.abspath(sys.argv[1]), "measure_budgets")
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(root, "third_party", "stb", "stb_truetype.h"), encoding="utf-8") as f:
        stb = f.read()
    anchor = "   b = stbtt__cff_index_get(info->charstrings, glyph_index);\n   while (b.cursor < b.size) {\n"
    if stb.count(anchor) != 1:
        print("stb_truetype.h's interpreter loop is not where this script expects it: update the anchor")
        return 1
    stb = "static long long g_csops = 0;\n" + stb.replace(anchor, anchor + "      if (c->bounds) ++g_csops;\n")
    with open(os.path.join(out, "stb_counted.h"), "w", encoding="utf-8") as f:
        f.write(stb)
    with open(os.path.join(root, "src", "text", "TrueType.cpp"), encoding="utf-8") as f:
        tt = f.read()
    tt = tt.replace('"../../third_party/stb/stb_truetype.h"', '"stb_counted.h"')
    tt += "\nnamespace funkgui::detail { long long csops() { return stbtt::g_csops; } }\n"
    with open(os.path.join(out, "TrueTypeCounted.cpp"), "w", encoding="utf-8") as f:
        f.write(tt)
    exe = os.path.join(out, "measure_budgets")
    cxx = shlex.split(os.environ.get("CXX", "c++"))
    subprocess.check_call(cxx + ["-O2", "-std=c++20", "-I" + os.path.join(root, "include"),
                                 "-I" + os.path.join(root, "src", "text"), "-I" + out,
                                 os.path.join(root, "tools", "fonts", "measure_budgets.cpp"),
                                 os.path.join(out, "TrueTypeCounted.cpp"), "-o", exe])
    return subprocess.call([exe] + sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
