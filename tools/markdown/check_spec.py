#!/usr/bin/env python3
"""Runs the examples of a CommonMark or GFM specification (a spec.txt) through FunkGuiMarkdownHtml.

    python3 -I tools/markdown/check_spec.py <build>/tools/FunkGuiMarkdownHtml spec.txt [--show N]

The specification is not part of this repository (it is CC BY-SA 4.0): take spec.txt from the `commonmark-spec` package
on npm, or test/spec.txt and test/extensions.txt from cmark-gfm. Exits 1 when an example differs. In GFM's files an
example fence may name extensions; `disabled` ones and `tagfilter` are left out (text/Markdown.h says why).
"""
import argparse
import re
import subprocess
import sys


def examples(path):
    out, md, want, state, line_no, start = [], [], [], 0, 0, 0
    fence = "`" * 32
    skip = False
    for line in open(path, encoding="utf-8"):
        line_no += 1
        s = line.rstrip("\n")
        if state == 0 and s.startswith(fence + " example"):
            words = s.split()[2:]
            skip = "disabled" in words or "tagfilter" in words
            state, start, md, want = 1, line_no, [], []
        elif state and s == fence:
            if not skip:
                t = lambda v: "".join(v).replace("\u2192", "\t")
                out.append((start, t(md), t(want)))
            state = 0
        elif state == 1 and s == ".":
            state = 2
        elif state == 1:
            md.append(line)
        elif state == 2:
            want.append(line)
    return out


def tidy(h):
    h = re.sub(r"\s*\n\s*(?=<)", "\n", h)            # white space between tags is not what is tested
    h = re.sub(r"<input[^>]*>", lambda m: "<input%s>" % (" checked" if "checked=" in m.group(0) else ""), h)
    return h.strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tool")
    ap.add_argument("spec")
    ap.add_argument("--show", type=int, default=5, help="differences printed in full")
    a = ap.parse_args()
    ex = examples(a.spec)
    run = subprocess.run([a.tool, "--batch"], input="".join(m + "\x1e" for _, m, _ in ex).encode("utf-8"),
                         stdout=subprocess.PIPE, check=True)
    got = run.stdout.decode("utf-8", "replace").split("\x1e")[:-1]
    bad = 0
    for (line, md, want), g in zip(ex, got, strict=True):
        if g == want or tidy(g) == tidy(want):
            continue
        bad += 1
        if bad <= a.show:
            print("---- line %d\n%s---- expected\n%s---- got\n%s" % (line, md, want, g))
    print("%d of %d examples differ" % (bad, len(ex)))
    return 1 if bad or not ex else 0


sys.exit(main())
