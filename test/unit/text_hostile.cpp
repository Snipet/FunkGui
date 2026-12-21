// FUNKGUI_TEST name=fg.text.hostile timeout=600 gpu=0
//
// fg.text.hostile (v0.29.0, the security review's findings on loadable fonts; text/Fonts.h states the budgets and the
// locking rule): hostile faces made at run time from the embedded fixtures (text_fixtures.h) by the same edits the
// review's generators made, so no such file is committed, each shown refused, bounded or degraded with the face still
// usable; and the ordinary fixtures still load and measure as before. Plain C++ with no GPU: every configuration.
// Spec rows only. Times are printed as INFO and checked against bounds far above what the fixed code takes (seconds
// or forever before) and far below it, so a loaded machine does not fail them.
//
// - gpos.*: a LangSys and a 'kern' feature that list 65,535 indices (it aborted the process in load()); 20,000
//   lookups x 20,000 subtables at one offset (2.6 s and 1.6 GB in load(), 10 s for "Hello"); 1,000 and 2,000 distinct
//   subtables (under and over the cap: kerning kept, then FontInfo::kerningOff).
// - cff.*: a CFF 'H' whose global subroutines nest 9 deep, each calling the next 10 times (10 s in load()), and 10 deep
//   x 100 (about 10^18 calls); one 4 deep x 10, within the budget, drawn.
// - tt.*: a TrueType 'H' of 255 references to a 1,024-point zigzag (2 s a glyph); 128 x 128 points at the points
//   budget, refused by the rasteriser's budget before it runs; a heavy glyph within every budget, drawn.
// - lock.*: while one thread loads faces and rasterises that heavy glyph over and over, another measures text in the
//   fixture face: it never waits for a rasterisation (not run under Emscripten, which builds without threads here).
// - atlas.*: a frame that needs more glyphs than a small atlas holds converges (one rebuild, then the same generation,
//   no glyph rasterised again, sameDrawing); a cell larger than the atlas can hold is missing, never "full".
// - utf8.*: codepoints that are not Unicode scalar values (surrogates, above U+10FFFF) are missing in a loaded face and
//   never looked up; a frame recording one (font 0 as at v0.28.0, and a loaded face) dumps and parses back; a string
//   of every codepoint measures and the face measures as before afterwards.

#include "text_fixtures.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/FrameCompare.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/core/Col.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontAtlasSdf.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/text/TextStyle.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <vector>
#if !defined(__EMSCRIPTEN__)
  #include <thread>
#endif

namespace T = funkgui::test;
namespace fonts = funkgui::fonts;
namespace fx = text_fixtures;
using funkgui::TextStyle;
using Bytes = std::vector<uint8_t>;
using Clock = std::chrono::steady_clock;

namespace
{
    double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

    uint32_t be16(const Bytes& b, std::size_t o) { return (uint32_t(b[o]) << 8) | b[o + 1]; }
    uint32_t be32(const Bytes& b, std::size_t o) { return (be16(b, o) << 16) | be16(b, o + 2); }
    void put16(Bytes& b, std::size_t o, uint32_t v)
    {
        b[o] = uint8_t(v >> 8);
        b[o + 1] = uint8_t(v);
    }
    void put32(Bytes& b, std::size_t o, uint32_t v)
    {
        put16(b, o, v >> 16);
        put16(b, o + 2, v & 0xFFFFu);
    }
    void add16(Bytes& b, uint32_t v)
    {
        b.push_back(uint8_t(v >> 8));
        b.push_back(uint8_t(v));
    }
    void add32(Bytes& b, uint32_t v)
    {
        add16(b, v >> 16);
        add16(b, v & 0xFFFFu);
    }
    void addTag(Bytes& b, const char* t) { b.insert(b.end(), t, t + 4); }

    Bytes latin() { return Bytes(fx::latinTtf, fx::latinTtf + sizeof fx::latinTtf); }

    // The table directory record of tag (its offset in the file), or 0.
    std::size_t record(const Bytes& b, const char* tag)
    {
        const uint32_t n = be16(b, 4);
        for (uint32_t i = 0; i < n; ++i)
            if (std::memcmp(b.data() + 12 + 16 * i, tag, 4) == 0)
                return 12 + 16 * i;
        return 0;
    }
    std::size_t tableAt(const Bytes& b, const char* tag) { return be32(b, record(b, tag) + 8); }

    // Appends a table (4-byte aligned) and points tag's directory record at it.
    void replaceTable(Bytes& b, const char* tag, const Bytes& t)
    {
        while (b.size() % 4 != 0)
            b.push_back(0);
        const std::size_t rec = record(b, tag);
        put32(b, rec + 8, static_cast<uint32_t>(b.size()));
        put32(b, rec + 12, static_cast<uint32_t>(t.size()));
        b.insert(b.end(), t.begin(), t.end());
    }

    // The fixture's glyph for a BMP codepoint, from its cmap's format 4 subtable.
    uint32_t glyphOf(uint32_t cp)
    {
        const Bytes b = latin();
        const std::size_t c = tableAt(b, "cmap");
        for (uint32_t i = 0, n = be16(b, c + 2); i < n; ++i)
        {
            const std::size_t t = c + be32(b, c + 4 + 8 * i + 4);
            if (be16(b, t) != 4)
                continue;
            const uint32_t segs = be16(b, t + 6) / 2;
            for (uint32_t k = 0; k < segs; ++k)
            {
                const uint32_t end = be16(b, t + 14 + 2 * k), start = be16(b, t + 16 + 2 * segs + 2 * k);
                if (cp < start || cp > end)
                    continue;
                const uint32_t delta = be16(b, t + 16 + 4 * segs + 2 * k);
                const std::size_t ro = t + 16 + 6 * segs + 2 * k;
                if (be16(b, ro) == 0)
                    return (cp + delta) & 0xFFFFu;
                const uint32_t g = be16(b, ro + be16(b, ro) + 2 * (cp - start));
                return g == 0 ? 0 : (g + delta) & 0xFFFFu;
            }
        }
        return 0;
    }

    // review-d/mkgpos.py: the default LangSys's featureIndexCount and the 'kern' feature's lookupIndexCount to 0xFFFF.
    Bytes gposBomb()
    {
        Bytes b = latin();
        const std::size_t g = tableAt(b, "GPOS");
        const std::size_t s = g + be16(b, g + 4), f = g + be16(b, g + 6);
        const std::size_t script = s + be16(b, s + 2 + 4);
        const std::size_t ls = script + be16(b, script);
        put16(b, ls + 4, 0xFFFF);
        for (uint32_t i = 0, nf = be16(b, f); i < nf; ++i)
            if (std::memcmp(b.data() + f + 2 + 6 * i, "kern", 4) == 0)
                put16(b, f + be16(b, f + 2 + 6 * i + 4) + 2, 0xFFFF);
        return b;
    }

    // review-d/mkgpos2.py: one 'kern' feature naming `lookups` lookups that all point at one PairPos lookup of `subs`
    // subtables (empty coverage); distinct: each subtable its own copy at its own offset (else all at one offset).
    Bytes gposMany(uint32_t lookups, uint32_t subs, bool distinct)
    {
        Bytes sub;
        for (const uint32_t v : { 1u, 10u, 4u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u })
            add16(sub, v);                               // PairPos 1, coverage at 10 (format 1, empty), 8 bytes pad
        Bytes lookup;
        add16(lookup, 2);
        add16(lookup, 0);
        add16(lookup, subs);
        for (uint32_t k = 0; k < subs; ++k)
            add16(lookup, 6 + 2 * subs + (distinct ? 22 * k : 0));
        for (uint32_t k = 0; k < (distinct ? subs : 1u); ++k)
            lookup.insert(lookup.end(), sub.begin(), sub.end());
        Bytes lookupList;
        add16(lookupList, lookups);
        for (uint32_t k = 0; k < lookups; ++k)
            add16(lookupList, 2 + 2 * lookups);
        lookupList.insert(lookupList.end(), lookup.begin(), lookup.end());
        Bytes feature;
        add16(feature, 0);
        add16(feature, lookups);
        for (uint32_t k = 0; k < lookups; ++k)
            add16(feature, k);
        Bytes featureList;
        add16(featureList, 1);
        addTag(featureList, "kern");
        add16(featureList, 8);
        featureList.insert(featureList.end(), feature.begin(), feature.end());
        Bytes scriptList;
        add16(scriptList, 1);
        addTag(scriptList, "DFLT");
        add16(scriptList, 8);
        for (const uint32_t v : { 4u, 0u, 0u, 0xFFFFu, 1u, 0u })
            add16(scriptList, v);                        // Script: LangSys at 4; LangSys: feature 0
        Bytes gpos;
        add32(gpos, 0x00010000u);
        add16(gpos, 10);
        add16(gpos, static_cast<uint32_t>(10 + scriptList.size()));
        add16(gpos, static_cast<uint32_t>(10 + scriptList.size() + featureList.size()));
        gpos.insert(gpos.end(), scriptList.begin(), scriptList.end());
        gpos.insert(gpos.end(), featureList.begin(), featureList.end());
        gpos.insert(gpos.end(), lookupList.begin(), lookupList.end());
        Bytes b = latin();
        replaceTable(b, "GPOS", gpos);
        return b;
    }

    // review-d/mkcff.py: a minimal CFF OpenType face whose 'H' runs global subroutines `levels` deep, each calling the
    // next `fan` times (the deepest draws a line).
    Bytes cffIndex(const std::vector<Bytes>& items)
    {
        Bytes out;
        add16(out, static_cast<uint32_t>(items.size()));
        if (items.empty())
            return out;
        out.push_back(4);
        uint32_t off = 1;
        add32(out, off);
        for (const Bytes& it : items)
            add32(out, off += static_cast<uint32_t>(it.size()));
        for (const Bytes& it : items)
            out.insert(out.end(), it.begin(), it.end());
        return out;
    }
    uint8_t num(int i) { return static_cast<uint8_t>(i + 139); }

    Bytes cffFont(int levels, int fan)
    {
        const int bias = 107;
        std::vector<Bytes> gsubrs;
        for (int k = 0; k < levels; ++k)
        {
            Bytes body;
            if (k + 1 < levels)
                for (int i = 0; i < fan; ++i)
                {
                    body.push_back(num(k + 1 - bias));
                    body.push_back(29);
                }
            else
                body = { num(1), num(1), 5 };
            body.push_back(11);
            gsubrs.push_back(body);
        }
        const Bytes notdef = { 14 };
        const Bytes glyph = { num(0), num(0), 21, num(0 - bias), 29, num(50), num(50), 5, 14 };
        const Bytes header = { 1, 0, 4, 4 };
        const Bytes name = cffIndex({ Bytes{ 'A' } });
        const Bytes strings = cffIndex({});
        const Bytes gs = cffIndex(gsubrs);
        const auto topdict = [](uint32_t off) {
            Bytes d = { 29 };
            add32(d, off);
            d.push_back(17);
            return d;
        };
        const std::size_t tdLen = cffIndex({ topdict(0) }).size();
        const uint32_t csOff = static_cast<uint32_t>(header.size() + name.size() + tdLen + strings.size() + gs.size());
        Bytes cff = header;
        for (const Bytes& part : { name, cffIndex({ topdict(csOff) }), strings, gs, cffIndex({ notdef, glyph }) })
            cff.insert(cff.end(), part.begin(), part.end());

        Bytes head(54, 0), hhea(36, 0), maxp, hmtx, cmap;
        put32(head, 0, 0x00010000u);
        put32(head, 12, 0x5F0F3CF5u);
        put16(head, 18, 1000);
        put32(hhea, 0, 0x00010000u);
        put16(hhea, 4, 800);
        put16(hhea, 6, static_cast<uint16_t>(-200));
        put16(hhea, 34, 2);
        add32(maxp, 0x00005000u);
        add16(maxp, 2);
        for (const uint32_t v : { 500u, 0u, 600u, 0u })
            add16(hmtx, v);
        Bytes f4;                                        // cmap format 4: 'H' -> 1
        for (const uint32_t v : { 4u, 0u, 0u, 4u, 2u, 0u, 0u, 0x48u, 0xFFFFu, 0u, 0x48u, 0xFFFFu,
                                  (1u - 0x48u) & 0xFFFFu, 1u, 0u, 0u })
            add16(f4, v);
        put16(f4, 2, static_cast<uint32_t>(f4.size()));
        for (const uint32_t v : { 0u, 1u, 3u, 1u })
            add16(cmap, v);
        add32(cmap, 12);
        cmap.insert(cmap.end(), f4.begin(), f4.end());

        const char* tags[] = { "CFF ", "cmap", "head", "hhea", "hmtx", "maxp" };
        const Bytes* tables[] = { &cff, &cmap, &head, &hhea, &hmtx, &maxp };
        Bytes out;
        addTag(out, "OTTO");
        for (const uint32_t v : { 6u, 0u, 0u, 0u })
            add16(out, v);
        uint32_t off = 12 + 16 * 6;
        Bytes body;
        for (int i = 0; i < 6; ++i)
        {
            addTag(out, tags[i]);
            add32(out, 0);
            add32(out, off + static_cast<uint32_t>(body.size()));
            add32(out, static_cast<uint32_t>(tables[i]->size()));
            body.insert(body.end(), tables[i]->begin(), tables[i]->end());
            while (body.size() % 4 != 0)
                body.push_back(0);
        }
        out.insert(out.end(), body.begin(), body.end());
        return out;
    }

    // review-d/mkttbomb.py: 'H' made a composite of `components` references (each offset by `step` units in y) to a
    // `points`-point zigzag of `amplitude` units that replaces 'z', and hhea's height cut to 140 units so that the
    // cell is large. The glyf and loca tables are rewritten (long loca) at the end of the file.
    Bytes ttBomb(int components, int points, int amplitude, int step)
    {
        Bytes b = latin();
        const std::size_t head = tableAt(b, "head"), hhea = tableAt(b, "hhea"), maxp = tableAt(b, "maxp");
        const std::size_t loca = tableAt(b, "loca"), glyf = tableAt(b, "glyf");
        const bool longLoca = be16(b, head + 50) == 1;
        const uint32_t glyphs = be16(b, maxp + 4);
        const uint32_t victim = glyphOf('z'), target = glyphOf('H');
        const auto at = [&](uint32_t g) { return longLoca ? be32(b, loca + 4 * g) : 2 * be16(b, loca + 2 * g); };

        Bytes zig;                                       // one contour, on-curve points, x and y as words
        add16(zig, 1);
        for (int i = 0; i < 4; ++i)
            add16(zig, 0);
        add16(zig, static_cast<uint32_t>(points - 1));
        add16(zig, 0);                                   // no instructions
        for (int i = 0; i < points; ++i)
            zig.push_back(1);
        for (int i = 0; i < points; ++i)
            add16(zig, i == 0 ? 0u : 1u);                // x: +1 unit a point
        for (int i = 0; i < points; ++i)
            add16(zig, static_cast<uint16_t>(i == 0 ? 0 : (i % 2 == 1 ? amplitude : -amplitude)));
        Bytes comp;
        add16(comp, 0xFFFF);                             // -1 contours: composite
        for (int i = 0; i < 4; ++i)
            add16(comp, 0);
        for (int k = 0; k < components; ++k)
        {
            add16(comp, 0x0001u | 0x0002u | (k + 1 < components ? 0x0020u : 0u));   // words, xy values, more
            add16(comp, victim);
            add16(comp, 0);
            add16(comp, static_cast<uint16_t>(k * step));
        }

        Bytes newGlyf, newLoca;
        for (uint32_t g = 0; g < glyphs; ++g)
        {
            add32(newLoca, static_cast<uint32_t>(newGlyf.size()));
            if (g == victim)
                newGlyf.insert(newGlyf.end(), zig.begin(), zig.end());
            else if (g == target)
                newGlyf.insert(newGlyf.end(), comp.begin(), comp.end());
            else
                newGlyf.insert(newGlyf.end(), b.begin() + static_cast<std::ptrdiff_t>(glyf + at(g)),
                               b.begin() + static_cast<std::ptrdiff_t>(glyf + at(g + 1)));
            while (newGlyf.size() % 4 != 0)
                newGlyf.push_back(0);
        }
        add32(newLoca, static_cast<uint32_t>(newGlyf.size()));
        put16(b, head + 50, 1);
        put16(b, hhea + 4, 100);
        put16(b, hhea + 6, static_cast<uint16_t>(-40));
        replaceTable(b, "glyf", newGlyf);
        replaceTable(b, "loca", newLoca);
        return b;
    }

    TextStyle style(uint16_t font, float px = 13.0f)
    {
        TextStyle s;
        s.px = px;
        s.font = font;
        return s;
    }

    // load + measure "Hello" + draw "H" in a fresh canvas: what the review timed. Returns the frame's missing glyphs.
    struct Probe1
    {
        uint16_t id = 0;
        std::string why;
        double loadMs = 0, measureMs = 0, drawMs = 0;
        uint32_t missing = 0;
        float width = 0;
    };
    Probe1 exercise(const Bytes& b, const char* name)
    {
        Probe1 r;
        auto t = Clock::now();
        r.id = fonts::load(b, name, &r.why);
        r.loadMs = msSince(t);
        if (r.id == 0)
            return r;
        t = Clock::now();
        r.width = funkgui::text::width(funkgui::FontService::get().atlas(), "Hello", style(r.id));
        r.measureMs = msSince(t);
        funkgui::Canvas c(funkgui::FontService::get().atlas());
        funkgui::FrameInfo info;
        info.logicalW = 200;
        info.logicalH = 100;
        t = Clock::now();
        c.begin(info);
        c.text("H", 10, 10, style(r.id), funkgui::Col{ 255, 255, 255, 255 });
        r.missing = c.end().missingGlyphs;
        r.drawMs = msSince(t);
        return r;
    }

    bool check(T::Probe& P, std::string_view key, bool ok, const std::string& what)
    {
        std::printf("INFO     %.*s: %s\n", static_cast<int>(key.size()), key.data(), what.c_str());
        return P.eq(key, ok, 1);
    }

    std::string times(const Probe1& r)
    {
        char s[200];
        std::snprintf(s, sizeof s, "id %u (%s) load %.1f ms, width(Hello) %.2f in %.1f ms, draw H %.1f ms, missing %u",
                      r.id, r.why.c_str(), r.loadMs, r.width, r.measureMs, r.drawMs, r.missing);
        return s;
    }

    std::string dump(const funkgui::PrimList& l)
    {
        std::FILE* f = std::tmpfile();
        if (f == nullptr)
            return {};
        l.writeText(f);
        std::rewind(f);
        std::string s;
        char buf[4096];
        std::size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            s.append(buf, n);
        std::fclose(f);
        return s;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.text.hostile", "", argc, argv);
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    constexpr double kBound = 2000.0;                // ms: every hostile case took seconds to forever before
    const uint16_t good = fonts::load(std::span<const uint8_t>(fx::latinTtf, sizeof fx::latinTtf), "good");
    const float hello = funkgui::text::width(atlas, "Hello AVATAR", style(good));

    // ---- gpos --------------------------------------------------------------------------------------------------------
    {
        const Probe1 r = exercise(gposBomb(), "gpos-bomb");
        check(P, "gpos.bomb", r.id != 0 && r.loadMs < kBound && r.measureMs < kBound && r.missing == 0, times(r));
        fonts::unload(r.id);
    }
    {
        const Probe1 r = exercise(gposMany(20000, 20000, false), "gpos-cpu");
        fonts::FontInfo i;
        fonts::info(r.id, i);
        check(P, "gpos.repeated", r.id != 0 && !i.kerningOff && r.loadMs < kBound && r.measureMs < kBound, times(r));
        fonts::unload(r.id);
    }
    {
        const Probe1 r = exercise(gposMany(1, 1000, true), "gpos-1000");
        fonts::FontInfo i;
        fonts::info(r.id, i);
        // Every pair of a 200-glyph text in a face at the cap: each new pair walks 1,000 subtables.
        std::string s;
        for (uint32_t k = 0; k < 200; ++k)
            s += static_cast<char>('A' + (k * 7) % 26), s += static_cast<char>('a' + (k * 11) % 26);
        const auto t = Clock::now();
        const float w = funkgui::text::width(atlas, s.c_str(), style(r.id));
        const double ms = msSince(t);
        check(P, "gpos.cap.under", r.id != 0 && !i.kerningOff && w > 0 && ms < kBound,
              times(r) + "; 400 pairs measured in " + std::to_string(ms) + " ms");
        fonts::unload(r.id);
    }
    {
        const Probe1 r = exercise(gposMany(1, 2000, true), "gpos-2000");
        fonts::FontInfo i;
        fonts::info(r.id, i);
        check(P, "gpos.cap.over", r.id != 0 && i.kerningOff && r.loadMs < kBound && r.measureMs < kBound, times(r));
        fonts::unload(r.id);
    }
    {
        // The fixture itself: kerning kept and measured as before (fg.text.fonts pins every pair).
        fonts::FontInfo i;
        P.eq("gpos.fixture", fonts::info(good, i) && !i.kerningOff && i.family == "Inter" && i.source.empty()
                                 && hello == funkgui::text::width(atlas, "Hello AVATAR", style(good)), 1);
    }

    // ---- cff ---------------------------------------------------------------------------------------------------------
    {
        const Probe1 r = exercise(cffFont(9, 10), "cff-9-10");
        check(P, "cff.nest_9x10", r.id != 0 && r.missing == 1 && r.loadMs < kBound && r.drawMs < kBound, times(r));
        fonts::unload(r.id);
    }
    {
        const Probe1 r = exercise(cffFont(10, 100), "cff-10-100");
        check(P, "cff.nest_10x100", r.id != 0 && r.missing == 1 && r.loadMs < kBound && r.drawMs < kBound, times(r));
        fonts::unload(r.id);
    }
    {
        const Probe1 r = exercise(cffFont(4, 10), "cff-4-10");       // 6,340 steps: within the budget
        fonts::FontInfo i;
        fonts::info(r.id, i);
        check(P, "cff.nest_4x10.drawn", r.id != 0 && r.missing == 0 && i.cff && i.capHeight > 0, times(r));
        fonts::unload(r.id);
    }

    // ---- tt ----------------------------------------------------------------------------------------------------------
    {
        const Probe1 r = exercise(ttBomb(255, 1024, 1400, 0), "tt-bomb");
        check(P, "tt.bomb", r.id != 0 && r.missing == 1 && r.loadMs < kBound && r.drawMs < kBound, times(r));
        fonts::unload(r.id);
    }
    {
        const Probe1 r = exercise(ttBomb(128, 128, 1400, 0), "tt-points");   // 16,384 points: the rasteriser's budget
        check(P, "tt.at_points_budget", r.id != 0 && r.missing == 1 && r.loadMs < kBound && r.drawMs < kBound,
              times(r));
        fonts::unload(r.id);
    }
    const Bytes heavy = ttBomb(15, 1000, 38, 88);     // 15,000 edges spanning 220,704 texels: within every budget
    [[maybe_unused]] double heavyMs = 0;             // the lock row compares with it (not run without threads)
    {
        const Probe1 r = exercise(heavy, "tt-heavy");
        heavyMs = r.drawMs;
        check(P, "tt.heavy.drawn", r.id != 0 && r.missing == 0 && r.drawMs < kBound, times(r));
        fonts::unload(r.id);
    }

    // ---- lock --------------------------------------------------------------------------------------------------------
#if !defined(__EMSCRIPTEN__)
    {
        // One thread loads the heavy face, draws its 'H' (rasterised anew: a new face each time) and unloads it, over
        // and over; this thread measures text in the fixture face meanwhile. Before v0.29.0 every measurement could
        // wait for a whole rasterisation (the registry's lock was held through it).
        std::atomic<bool> stop{ false };
        std::atomic<int> heavyDraws{ 0 };
        std::thread worker([&] {
            while (!stop.load())
            {
                const Probe1 r = exercise(heavy, "tt-heavy-loop");
                fonts::unload(r.id);
                heavyDraws.fetch_add(1);
            }
        });
        std::vector<double> waits;
        const auto t0 = Clock::now();
        while (heavyDraws.load() < 1 && msSince(t0) < 20000.0)
            std::this_thread::yield();
        while ((heavyDraws.load() < 8 || waits.size() < 200) && msSince(t0) < 60000.0)
        {
            const auto t = Clock::now();
            funkgui::text::width(atlas, "Hello AVATAR", style(good));
            waits.push_back(msSince(t));
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        stop.store(true);
        worker.join();
        std::sort(waits.begin(), waits.end());
        const double p50 = waits[waits.size() / 2], p90 = waits[waits.size() * 9 / 10];
        char what[200];
        std::snprintf(what, sizeof what, "%zu measurements during %d heavy draws (%.1f ms each alone): median %.3f ms, "
                      "90th percentile %.3f ms, worst %.3f ms", waits.size(), heavyDraws.load(), heavyMs, p50, p90,
                      waits.back());
        check(P, "lock.measure_while_rasterising", heavyDraws.load() >= 8 && p90 < std::max(0.5, heavyMs / 4.0), what);
    }
#else
    std::printf("INFO     lock.*: not run (this Emscripten build has no threads)\n");
#endif

    // ---- atlas -------------------------------------------------------------------------------------------------------
    {
        fonts::setAtlasLimits({ 256, 256 });
        std::string all;
        for (const fx::Advance& a : fx::latinAdvances)
            if (a.cp > ' ')
            {
                const uint32_t cp = a.cp;
                if (cp < 0x80)
                    all += static_cast<char>(cp);
                else if (cp < 0x800)
                    all += static_cast<char>(0xC0 | (cp >> 6)), all += static_cast<char>(0x80 | (cp & 0x3F));
                else
                    all += static_cast<char>(0xE0 | (cp >> 12)), all += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)),
                        all += static_cast<char>(0x80 | (cp & 0x3F));
            }
        std::string text;
        for (int k = 0; k < 20; ++k)
            text += all;
        funkgui::Canvas c(atlas);
        funkgui::FrameInfo info;
        info.logicalW = 800;
        info.logicalH = 600;
        std::vector<funkgui::PrimList> frames;
        std::vector<fonts::AtlasStats> stats;
        std::vector<double> ms;
        for (int f = 0; f < 8; ++f)
        {
            const auto t = Clock::now();
            c.begin(info);
            c.text(text.c_str(), 0, 0, style(good, 48.0f), funkgui::Col{ 255, 255, 255, 255 });
            frames.push_back(c.end());
            ms.push_back(msSince(t));
            stats.push_back(fonts::atlasStats());
        }
        bool settled = true, same = true;
        for (std::size_t f = 2; f < frames.size(); ++f)
        {
            settled = settled && stats[f].generation == stats[1].generation && stats[f].rebuilds == stats[1].rebuilds
                   && stats[f].rasterised == stats[1].rasterised && stats[f].revision == stats[1].revision;
            same = same && funkgui::sameDrawing(frames[f], frames[f - 1]);
        }
        char what[300];
        std::snprintf(what, sizeof what, "frame ms %.1f %.1f %.1f %.1f ...%.1f; rebuilds %u %u %u; rasterised %llu %llu "
                      "%llu; drawn %zu, missing %u a frame", ms[0], ms[1], ms[2], ms[3], ms.back(), stats[0].rebuilds,
                      stats[1].rebuilds, stats.back().rebuilds, static_cast<unsigned long long>(stats[0].rasterised),
                      static_cast<unsigned long long>(stats[1].rasterised),
                      static_cast<unsigned long long>(stats.back().rasterised), frames.back().runGlyphs.size(),
                      frames.back().missingGlyphs);
        check(P, "atlas.overflow.converges", settled && stats[0].full && stats[1].rebuilds == stats[0].rebuilds + 1
                                                 && frames.back().missingGlyphs > 0 && !frames.back().runGlyphs.empty(),
              what);
        P.eq("atlas.overflow.same_drawing", same, 1);
        // Each glyph was rasterised at most once a generation: frame 0 and frame 1 (after the one rebuild).
        P.le("atlas.overflow.rasterised_once", static_cast<double>(stats.back().rasterised - stats[0].rasterised),
             static_cast<double>(fx::latinGlyphCount));

        // A text that changes is drawn again from a rebuilt atlas once its old glyphs have gone 4 frames undrawn.
        uint32_t rebuiltAt = 0;
        for (int f = 0; f < 8 && rebuiltAt == 0; ++f)
        {
            c.begin(info);
            c.text("0123456789", 0, 0, style(good, 48.0f), funkgui::Col{ 255, 255, 255, 255 });
            if (c.end().missingGlyphs == 0)
                rebuiltAt = static_cast<uint32_t>(f + 1);
        }
        check(P, "atlas.overflow.recovers", rebuiltAt >= 1 && rebuiltAt <= 6,
              "new text fully drawn at frame " + std::to_string(rebuiltAt));

        // A cell larger than the atlas can ever hold (the heavy 'H', about 360 x 450 texels): missing, not full; no
        // rebuild, no new generation, rasterised once.
        const uint16_t big = fonts::load(heavy, "too-large");
        fonts::setAtlasLimits({ 256, 256 });
        const fonts::AtlasStats s0 = fonts::atlasStats();
        uint32_t missing = 0;
        for (int f = 0; f < 3; ++f)
        {
            c.begin(info);
            c.text("H", 0, 0, style(big, 48.0f), funkgui::Col{ 255, 255, 255, 255 });
            missing += c.end().missingGlyphs;
        }
        fonts::unload(big);
        const fonts::AtlasStats s1 = fonts::atlasStats();
        check(P, "atlas.too_large", missing == 3 && !s1.full && s1.generation == s0.generation
                                        && s1.rebuilds == s0.rebuilds && s1.rasterised == s0.rasterised + 1,
              "missing " + std::to_string(missing) + ", rasterised once");
        fonts::setAtlasLimits({});
    }

    // ---- utf8 --------------------------------------------------------------------------------------------------------
    {
        P.eq("utf8.not_scalar", !fonts::hasGlyph(good, 0xD800) && !fonts::hasGlyph(good, 0xDFFF)
                                    && !fonts::hasGlyph(good, 0x110000) && !fonts::hasGlyph(good, 0x1FFFFF)
                                    && fonts::hasGlyph(good, 'A'), 1);
        // A 4-byte sequence beyond Unicode and a surrogate, in font 0 (recorded as at v0.28.0) and in a loaded face:
        // the dump names them and parses back.
        bool roundTrip = true;
        std::string lines;
        for (const uint16_t font : { uint16_t(0), good })
        {
            funkgui::Canvas c(atlas);
            funkgui::FrameInfo info;
            info.logicalW = 200;
            info.logicalH = 100;
            c.begin(info);
            c.text("A\xF7\xBF\xBF\xBF\xED\xA0\x80" "B", 10, 10, style(font), funkgui::Col{ 255, 255, 255, 255 });
            const funkgui::PrimList& l = c.end();
            const std::string d = dump(l);
            funkgui::PrimList back;
            const bool ok = funkgui::PrimList::parseText(d, back);
            roundTrip = roundTrip && ok && l.missingGlyphs == 2 && l.missingFirst[0] == 0x1FFFFFu
                     && l.missingFirst[1] == 0xD800u && back.missingGlyphs == 2 && back.missingFirst[0] == 0x1FFFFFu
                     && back.missingFirst[1] == 0xD800u;
            const std::size_t at = d.find("glyphs missing");
            lines += "font " + std::to_string(font) + ": '" + d.substr(at, d.find('\n', at) - at) + "' ";
        }
        check(P, "utf8.dump_round_trip", roundTrip, lines);

        // Every codepoint 0x80..0x1FFFFF in one string (8.3 MB): measured, and the face measures as before after.
        std::string s;
        s.reserve(8400000);
        for (uint32_t cp = 0x80; cp < 0x200000; ++cp)
        {
            if (cp < 0x800)
                s += static_cast<char>(0xC0 | (cp >> 6)), s += static_cast<char>(0x80 | (cp & 63));
            else if (cp < 0x10000)
                s += static_cast<char>(0xE0 | (cp >> 12)), s += static_cast<char>(0x80 | ((cp >> 6) & 63)),
                    s += static_cast<char>(0x80 | (cp & 63));
            else
                s += static_cast<char>(0xF0 | (cp >> 18)), s += static_cast<char>(0x80 | ((cp >> 12) & 63)),
                    s += static_cast<char>(0x80 | ((cp >> 6) & 63)), s += static_cast<char>(0x80 | (cp & 63));
        }
        const auto t = Clock::now();
        const float w = funkgui::text::width(atlas, s.c_str(), style(good));
        const double ms = msSince(t);
        check(P, "utf8.every_codepoint", w > 0 && ms < 10.0 * kBound
                                             && hello == funkgui::text::width(atlas, "Hello AVATAR", style(good)),
              std::to_string(s.size()) + " bytes measured in " + std::to_string(ms) + " ms");
    }

    fonts::unload(good);
    return P.finish();
}
