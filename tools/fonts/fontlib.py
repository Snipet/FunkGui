"""Shared by tools/fonts/cut_inter.py and tools/fonts/make_fixtures.py: subsetting with fontTools, CFF-to-TrueType
conversion, and the numbers FunkGui's font registry (src/text/TrueType.cpp) reads, computed independently with
fontTools so that fg.text.fonts can hold the C++ reader to them.

Needs fontTools (`pip install --break-system-packages fonttools`); not a build dependency.
"""

import io

from fontTools import subset
from fontTools.pens.boundsPen import ControlBoundsPen
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont, newTable


def subset_font(path, unicodes, features=("kern",)):
    """A subset of the face at `path`: the codepoints, the layout features named (GPOS 'kern' by default), no hinting,
    no glyph names beyond what the format needs."""
    font = TTFont(path)
    opts = subset.Options()
    opts.layout_features = list(features)
    opts.hinting = False
    opts.desubroutinize = True
    opts.name_IDs = [0, 1, 2, 3, 4, 5, 6, 13, 14]
    opts.notdef_outline = True
    opts.glyph_names = False
    opts.drop_tables += ["DSIG", "STAT", "MVAR", "HVAR", "GDEF", "GSUB"]
    sub = subset.Subsetter(opts)
    sub.populate(unicodes=unicodes)
    sub.subset(font)
    return font


def cff_to_truetype(font, max_err=1.0):
    """Converts a CFF face (in place) to TrueType quadratic outlines (glyf + loca), as fontTools' otf2ttf snippet does,
    with cu2qu's error of `max_err` font units."""
    glyph_order = font.getGlyphOrder()
    glyph_set = font.getGlyphSet()
    glyf = newTable("glyf")
    glyf.glyphOrder = glyph_order
    glyf.glyphs = {}
    for name in glyph_order:
        pen = TTGlyphPen(glyph_set)
        glyph_set[name].draw(Cu2QuPen(pen, max_err, reverse_direction=True))
        glyf.glyphs[name] = pen.glyph()
    font["glyf"] = glyf
    font["loca"] = newTable("loca")
    font["maxp"] = newTable("maxp")
    maxp = font["maxp"]
    maxp.tableVersion = 0x00010000
    for attr in ("maxZones", "maxTwilightPoints", "maxStorage", "maxFunctionDefs", "maxInstructionDefs",
                 "maxStackElements", "maxSizeOfInstructions", "maxComponentElements"):
        setattr(maxp, attr, 0)
    maxp.maxZones = 1
    maxp.maxComponentDepth = 0
    font["head"].glyphDataFormat = 0
    font["post"].formatType = 3.0
    font["post"].extraNames = []
    font["post"].mapping = {}
    del font["CFF "]
    if "VORG" in font:
        del font["VORG"]
    font.sfntVersion = "\x00\x01\x00\x00"
    return font


def to_bytes(font):
    buf = io.BytesIO()
    font.save(buf)
    return buf.getvalue()


def reload(data):
    return TTFont(io.BytesIO(data))


# ---- the numbers FunkGui reads --------------------------------------------------------------------------------------


def cmap(font):
    return font.getBestCmap()


def glyph_id(font, cp):
    name = cmap(font).get(cp)
    return font.getGlyphID(name) if name is not None else 0


def advance(font, gid):
    return font["hmtx"].metrics[font.getGlyphOrder()[gid]][0]


def control_bounds(font, gid):
    """(xMin, yMin, xMax, yMax) over the outline's on- and off-curve points (stb_truetype's vertices), or None."""
    gs = font.getGlyphSet()
    pen = ControlBoundsPen(gs)
    gs[font.getGlyphOrder()[gid]].draw(pen)
    return pen.bounds


def _kern_lookups(font):
    """The lookup indices of the 'kern' features of script DFLT's default language (else latn's, else the first
    script's), in lookup order: src/text/TrueType.cpp's choice."""
    if "GPOS" not in font:
        return []
    gpos = font["GPOS"].table
    feats = gpos.FeatureList.FeatureRecord if gpos.FeatureList else []
    indices = None
    if gpos.ScriptList and gpos.ScriptList.ScriptRecord:
        recs = gpos.ScriptList.ScriptRecord
        chosen = None
        for want in ("DFLT", "latn"):
            for r in recs:
                if r.ScriptTag == want:
                    chosen = r
                    break
            if chosen:
                break
        if chosen is None:
            chosen = recs[0]
        ls = chosen.Script.DefaultLangSys
        indices = list(ls.FeatureIndex) if ls else []
    else:
        indices = list(range(len(feats)))
    lookups = set()
    for fi in indices:
        if fi < len(feats) and feats[fi].FeatureTag == "kern":
            lookups.update(feats[fi].Feature.LookupListIndex)
    return sorted(lookups)


def _pair_value(sub, g1, g2, order):
    """(applies, xAdvance) of one PairPos subtable for the glyph pair."""
    n1, n2 = order[g1], order[g2]
    cov = sub.Coverage.glyphs
    if n1 not in cov:
        return False, 0
    if sub.Format == 1:
        ps = sub.PairSet[cov.index(n1)]
        for rec in ps.PairValueRecord:
            if rec.SecondGlyph == n2:
                v = rec.Value1
                return True, (getattr(v, "XAdvance", 0) or 0) if v is not None else 0
        return False, 0
    c1 = sub.ClassDef1.classDefs.get(n1, 0) if sub.ClassDef1 else 0
    c2 = sub.ClassDef2.classDefs.get(n2, 0) if sub.ClassDef2 else 0
    if c1 >= sub.Class1Count or c2 >= sub.Class2Count:
        return True, 0
    v = sub.Class1Record[c1].Class2Record[c2].Value1
    return True, (getattr(v, "XAdvance", 0) or 0) if v is not None else 0


def kerning(font, g1, g2):
    """The kerning FunkGui applies between two glyph ids, font units: each 'kern' lookup's first applicable PairPos
    subtable, summed over the lookups; else the legacy 'kern' table's first subtable."""
    order = font.getGlyphOrder()
    lookups = _kern_lookups(font)
    if lookups:
        total = 0
        found_any = False
        for li in lookups:
            lk = font["GPOS"].table.LookupList.Lookup[li]
            subs = lk.SubTable
            if lk.LookupType == 9:
                subs = [s.ExtSubTable for s in subs if s.ExtensionLookupType == 2]
            elif lk.LookupType != 2:
                continue
            found_any = True
            for s in subs:
                ok, v = _pair_value(s, g1, g2, order)
                if ok:
                    total += v
                    break
        if found_any:
            return total
    if "kern" in font:
        t = font["kern"].kernTables[0]
        return t.kernTable.get((order[g1], order[g2]), 0)
    return 0
