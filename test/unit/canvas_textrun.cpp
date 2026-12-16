// FUNKGUI_TEST name=fg.canvas.textrun timeout=300 gpu=0
//
// fg.canvas.textrun (v0.29.0, Canvas::text with TextStyle::font != 0; canvas/PrimList.h TextRun): a run is recorded
// beside the primitives and the other side draws at its place in the order, everything that reads a PrimList keeps
// that place, and SoftRaster draws its glyphs with the bundled text's maths over the dynamic atlas. Plain C++ with no
// GPU: every configuration. Spec rows only.
//
// - font0.*: a frame with only bundled text (and shapes, gradients) records, dumps, fingerprints, steps and rasterises
//   byte for byte as the same frame recorded before any face was loaded.
// - record.*: the run's fields, glyph placement against text::positions, alignment, live and tag, no text primitives.
// - order.*: drawSteps with shader, image and gradient draws and runs at one place; consecutive runs one step.
// - clip.*: glyphs cut at the clip with their texels interpolated, a run clipped away, a popped clip moving `at`.
// - dump.*: the "text" and "tg" lines, a round trip bit for bit, the parser refusing what Canvas never writes.
// - fingerprint.* / same.*: what moves the text hash and what does not; sameDrawing.
// - coalesce.*: 200 labels over 200 boxes are two draw calls in the GPU sinks' plan; an overlap keeps the order.
// - raster.*: SoftRaster's coverage at known points of a 200 px 'H'; a paragraph at 12-20 px written to
//   canvas-textrun-paragraph.png (dpi 1) and canvas-textrun-paragraph-2x.png (dpi 2) in the test's sandbox.

#include "text_fixtures.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Expand.h>
#include <funkgui/canvas/Fingerprint.h>
#include <funkgui/canvas/FrameCompare.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Geometry.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace fonts = funkgui::fonts;
namespace fx = text_fixtures;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::DrawStep;
using funkgui::FrameInfo;
using funkgui::Gradient;
using funkgui::PrimList;
using funkgui::Rect;
using funkgui::TextRun;
using funkgui::TextStyle;

namespace
{
    constexpr Col kClear{ 18, 20, 24, 255 };
    constexpr Col kInk{ 236, 238, 242, 255 };
    constexpr Col kBox{ 52, 58, 70, 255 };
    constexpr uint32_t kPicture = 43;

    FrameInfo frame(int w, int h, float dpi, Col clear = kClear)
    {
        FrameInfo f;
        f.logicalW = w;
        f.logicalH = h;
        f.dpi = dpi;
        f.clear = clear;
        f.textGamma = 0.714285731f;
        f.fixedClock = true;
        return f;
    }

    TextStyle style(uint16_t font, float px, float weight = 0.0f)
    {
        TextStyle s;
        s.px = px;
        s.weight = weight;
        s.font = font;
        return s;
    }

    std::string dumpOf(const PrimList& l)
    {
        std::FILE* f = std::tmpfile();
        if (f == nullptr)
            return {};
        l.writeText(f);
        std::string s;
        std::rewind(f);
        char buf[4096];
        std::size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            s.append(buf, n);
        std::fclose(f);
        return s;
    }

    bool check(T::Probe& P, std::string_view key, bool ok, const std::string& what)
    {
        std::printf("INFO     %.*s: %s\n", static_cast<int>(key.size()), key.data(), what.c_str());
        return P.eq(key, ok, 1);
    }

    // A frame of bundled text, shapes and a gradient (font0.*).
    void bundledFrame(Canvas& c)
    {
        c.begin(frame(320, 160, 2.0f));
        c.rrect(10, 10, 300, 140, 8, kBox, 1.0f, kInk);
        c.text("Gain -12.5 dB \xe2\x80\xa6", 20, 20, TextStyle{ 13.0f }, kInk);
        c.text("0123", 300, 40, TextStyle{ 11.0f, 0.5f, 0.05f, true }, kInk, funkgui::Align::right);
        c.gradient(Rect{ 20, 60, 100, 40 }, Gradient::linear(90.0f, { { 0, kBox }, { 1, kInk } }), 6.0f);
        {
            Canvas::ClipScope clip(c, Rect{ 20, 110, 60, 20 });
            c.text("clipped text here", 20, 112, TextStyle{ 13.0f }, kInk);
        }
        c.segment(10, 150, 300, 150, 1.0f, kInk);
    }

    struct Sample
    {
        int r = 0, g = 0, b = 0;
    };

    Sample at(const funkgui::Image& im, float x, float y, float dpi)
    {
        const int px = static_cast<int>(x * dpi), py = static_cast<int>(y * dpi);
        if (px < 0 || py < 0 || px >= im.w || py >= im.h)
            return {};
        const std::size_t i = (static_cast<std::size_t>(py) * static_cast<std::size_t>(im.w) + static_cast<std::size_t>(px)) * 4u;
        return { im.rgba[i], im.rgba[i + 1], im.rgba[i + 2] };
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.canvas.textrun", "", argc, argv);
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    Canvas c(atlas);
    const uint8_t white[4] = { 255, 255, 255, 255 };
    funkgui::images::set(kPicture, 1, 1, white);

    // ---- font0: recorded before any face is loaded ------------------------------------------------------------------
    bundledFrame(c);
    const PrimList before = c.end();
    const std::string dumpBefore = dumpOf(before);
    const funkgui::Fingerprint fpBefore = funkgui::fingerprint(before);
    std::vector<DrawStep> stepsBefore;
    funkgui::drawSteps(before, stepsBefore);
    const funkgui::Image imageBefore = funkgui::rasterise(before, atlas, 2);

    const uint16_t latin = fonts::load(std::span<const uint8_t>(fx::latinTtf, sizeof fx::latinTtf), "latin");
    const uint16_t symbols = fonts::load(std::span<const uint8_t>(fx::symbolsOtf, sizeof fx::symbolsOtf), "symbols");
    P.eq("setup.loaded", latin != 0 && symbols != 0, 1);
    const uint16_t chain[] = { symbols };
    fonts::setFallbacks(latin, chain);

    // A frame in a loaded face, so the registry and the atlas are in use, then the bundled frame again.
    c.begin(frame(200, 60, 1.0f));
    c.text("Warm up \xe2\x86\x92", 4, 4, style(latin, 16.0f), kInk);
    P.eq("setup.run", c.end().textRuns.size(), 1);
    bundledFrame(c);
    {
        const PrimList& after = c.end();
        const std::string dumpAfter = dumpOf(after);
        const funkgui::Fingerprint fpAfter = funkgui::fingerprint(after);
        std::vector<DrawStep> stepsAfter;
        funkgui::drawSteps(after, stepsAfter);
        const funkgui::Image imageAfter = funkgui::rasterise(after, atlas, 2);
        P.eq("font0.dump", !dumpBefore.empty() && dumpBefore == dumpAfter, 1);
        P.eq("font0.dump.no_text_lines", dumpAfter.find("\ntext ") == std::string::npos
                                             && dumpAfter.find("\ntg ") == std::string::npos, 1);
        P.eq("font0.fingerprint", fpBefore.geometry == fpAfter.geometry && fpBefore.text == fpAfter.text
                                      && fpBefore.texts == fpAfter.texts && fpAfter.textRuns == 0
                                      && fpBefore.maxX == fpAfter.maxX && fpBefore.maxY == fpAfter.maxY, 1);
        bool sameSteps = stepsBefore.size() == stepsAfter.size();
        for (std::size_t i = 0; sameSteps && i < stepsAfter.size(); ++i)
            sameSteps = stepsBefore[i].kind == stepsAfter[i].kind && stepsBefore[i].first == stepsAfter[i].first
                     && stepsBefore[i].count == stepsAfter[i].count;
        P.eq("font0.steps", sameSteps, 1);
        P.eq("font0.pixels", imageBefore.rgba == imageAfter.rgba && imageBefore.w == imageAfter.w, 1);
        P.eq("font0.same_drawing", funkgui::sameDrawing(before, after), 1);
        P.eq("font0.no_runs", after.textRuns.empty() && after.runGlyphs.empty() && !after.prims.empty(), 1);
        std::vector<DrawStep> plan;
        funkgui::coalesceText(after, stepsAfter, plan);
        bool samePlan = plan.size() == stepsAfter.size();
        for (std::size_t i = 0; samePlan && i < plan.size(); ++i)
            samePlan = plan[i].kind == stepsAfter[i].kind && plan[i].first == stepsAfter[i].first
                    && plan[i].count == stepsAfter[i].count;
        P.eq("font0.plan", samePlan, 1);
    }

    // ---- record ------------------------------------------------------------------------------------------------------
    {
        FrameInfo f = frame(400, 200, 2.0f);
        c.begin(f);
        c.rrect(5, 5, 100, 30, 4, kBox);
        c.setTag(7);
        c.setLive(true);
        c.text("HH", 10, 20, style(latin, 24.0f, 0.05f), Col{ 10, 20, 30, 200 });
        c.setLive(false);
        c.setTag(0);
        c.text("Hello", 300, 60, style(latin, 24.0f), kInk, funkgui::Align::right);
        c.text("Hello", 300, 100, style(latin, 24.0f), kInk);
        const PrimList& l = c.end();
        P.eq("record.runs", l.textRuns.size(), 3);
        P.eq("record.no_text_prims", l.prims.size(), 1);
        if (l.textRuns.size() == 3)
        {
            const TextRun& r = l.textRuns[0];
            const float scale = 24.0f / 48.0f;
            P.eq("record.fields", r.at == 1 && r.shaderAt == 0 && r.imageAt == 0 && r.gradientAt == 0 && r.first == 0
                                      && r.count == 2 && r.font == latin && r.colour == 0xC81E140Au
                                      && r.weight == 0.05f && r.gamma == f.textGamma && r.live && r.tag == 7
                                      && !r.clipped, 1);
            P.eq("record.aa", r.aa == 1.0f / (2.0f * 2.0f * 6.0f * scale), 1);
            P.eq("record.atlas", r.atlas == fonts::atlasStats().generation, 1);
            const funkgui::RunGlyph& g0 = l.runGlyphs[0];
            const funkgui::RunGlyph& g1 = l.runGlyphs[1];
            float xs[2] = {};
            funkgui::text::positions(atlas, "HH", style(latin, 24.0f), xs, 2);
            P.near("record.pen", g1.x0 - g0.x0, xs[0] - 10.0f + 10.0f, 1e-4);
            P.eq("record.glyph", g0.glyph == g1.glyph && g0.font == latin && g0.glyph != 0, 1);
            P.near("record.texels", (g0.u1 - g0.u0) * scale, g0.x1 - g0.x0, 1e-4);
            P.near("record.baseline", g0.y1 - g0.y0, (g0.v1 - g0.v0) * scale, 1e-4);
            const float w = funkgui::text::width(atlas, "Hello", style(latin, 24.0f));
            const funkgui::RunGlyph& right = l.runGlyphs[l.textRuns[1].first];
            const funkgui::RunGlyph& left = l.runGlyphs[l.textRuns[2].first];
            P.near("record.align_right", left.x0 - right.x0, w, 1e-3);
            P.near("record.align_y", left.y0 - right.y0, 40.0f, 1e-4);
            const funkgui::text::TextMetrics m = funkgui::text::metrics(atlas, style(latin, 24.0f));
            // 'H''s cell starts 7 texels (the pad, at 48 px) above the top of its outline, which is the cap height
            // above the baseline.
            float capTop = 0.0f;
            for (const fx::Bounds& b : fx::latinBounds)
                if (b.cp == 'H')
                    capTop = static_cast<float>(b.y1) * 48.0f / static_cast<float>(fx::latinAscender - fx::latinDescender);
            P.near("record.on_baseline", g0.y0, 20.0f + m.ascent - (capTop + 7.0f) * scale, 1e-3);
            P.eq("record.bounds", r.bounds.x == g0.x0 && r.bounds.right() >= g1.x1 - 1e-4f, 1);
            P.eq("record.canvas_helpers", c.textWidth("Hello", style(latin, 24.0f)) == w
                                              && c.capCentreTop(50.0f, style(latin, 24.0f))
                                                     == 50.0f - (m.ascent - m.capHeight * 0.5f), 1);
            const float top = c.sharedBaselineTop(10.0f, TextStyle{ 13.0f }, style(latin, 24.0f));
            const float base0 = 10.0f + funkgui::text::metrics(atlas, TextStyle{ 13.0f }).ascent;
            P.near("record.shared_baseline", top + m.ascent, base0, 1e-4);
            P.eq("record.shared_baseline.font0", c.sharedBaselineTop(10.0f, TextStyle{ 13.0f }, TextStyle{ 20.0f })
                                                     == 10.0f + (13.0f - 20.0f) * (atlas.ascent() / 48.0f), 1);
        }
    }

    // ---- order -------------------------------------------------------------------------------------------------------
    {
        c.begin(frame(400, 200, 1.0f));
        c.rrect(1, 1, 10, 10, 0, kBox);                                         // p0
        c.shader(7, Rect{ 0, 0, 10, 10 });                                     // s0
        c.text("A", 0, 0, style(latin, 13.0f), kInk);                          // t0 (before the image at one place)
        c.image(kPicture, Rect{ 0, 0, 10, 10 });                               // i0
        c.gradient(Rect{ 0, 0, 10, 10 }, Gradient::linear(0.0f, { { 0, kBox }, { 1, kInk } }));   // g0
        c.text("B", 0, 0, style(latin, 13.0f), kInk);                          // t1
        c.text("C", 0, 0, style(latin, 13.0f), kInk);                          // t2: one step with t1
        c.rrect(1, 1, 10, 10, 0, kBox);                                         // p1
        c.text("D", 0, 0, style(latin, 13.0f), kInk);                          // t3
        c.gradient(Rect{ 0, 0, 10, 10 }, Gradient::linear(0.0f, { { 0, kBox }, { 1, kInk } }));   // g1
        const PrimList& l = c.end();
        std::vector<DrawStep> steps;
        funkgui::drawSteps(l, steps);
        using K = DrawStep::Kind;
        const DrawStep want[] = { { K::prims, 0, 1 }, { K::shader, 0, 1 }, { K::text, 0, 1 }, { K::image, 0, 1 },
                                  { K::gradient, 0, 1 }, { K::text, 1, 2 }, { K::prims, 1, 1 }, { K::text, 3, 1 },
                                  { K::gradient, 1, 1 } };
        bool ok = steps.size() == std::size(want);
        for (std::size_t i = 0; ok && i < steps.size(); ++i)
            ok = steps[i].kind == want[i].kind && steps[i].first == want[i].first && steps[i].count == want[i].count;
        P.eq("order.steps", ok, 1);
        P.eq("order.fields", l.textRuns.size() == 4 && l.textRuns[0].shaderAt == 1 && l.textRuns[0].imageAt == 0
                                 && l.textRuns[1].imageAt == 1 && l.textRuns[1].gradientAt == 1
                                 && l.textRuns[3].at == 2 && l.textRuns[3].gradientAt == 1, 1);
        const std::string d = dumpOf(l);
        const std::size_t s0 = d.find("\nshader "), t0 = d.find("\ntext "), i0 = d.find("\nimage ");
        P.eq("order.dump", s0 < t0 && t0 < i0, 1);
    }

    // ---- clip --------------------------------------------------------------------------------------------------------
    {
        c.begin(frame(400, 200, 1.0f));
        c.text("WWWW", 10, 10, style(latin, 40.0f), kInk);
        const std::vector<funkgui::RunGlyph> whole = c.end().runGlyphs;
        c.begin(frame(400, 200, 1.0f));
        c.rrect(0, 0, 400, 5, 0, kBox);
        {
            Canvas::ClipScope clip(c, Rect{ 0, 0, 60, 200 });
            c.rrect(300, 100, 10, 10, 0, kBox);                                // outside: dropped at popClip
            c.text("WWWW", 10, 10, style(latin, 40.0f), kInk);
            c.text("Nothing here", 200, 10, style(latin, 13.0f), kInk);     // clipped away
        }
        const PrimList& l = c.end();
        P.eq("clip.runs", l.textRuns.size(), 1);
        if (l.textRuns.size() == 1 && !whole.empty())
        {
            const TextRun& r = l.textRuns[0];
            P.eq("clip.fields", r.clipped && r.clip.x == 0.0f && r.clip.w == 60.0f && r.at == 1 && r.count >= 1
                                    && r.count < whole.size(), 1);
            bool inside = true, interpolated = true;
            for (uint32_t i = 0; i < r.count; ++i)
            {
                const funkgui::RunGlyph& g = l.runGlyphs[r.first + i];
                const funkgui::RunGlyph& o = whole[i];
                inside = inside && g.x1 <= 60.0f;
                if (o.x1 > 60.0f)
                {
                    const float t = (60.0f - o.x0) / (o.x1 - o.x0);
                    interpolated = interpolated && g.x1 == 60.0f && std::fabs(g.u1 - (o.u0 + (o.u1 - o.u0) * t)) < 1e-3f
                                && g.u0 == o.u0 && g.v0 == o.v0 && g.v1 == o.v1;
                }
            }
            P.eq("clip.cut", inside, 1);
            P.eq("clip.texels", interpolated, 1);
            P.eq("clip.missing", l.missingGlyphs, 0);
        }
    }

    // ---- dump --------------------------------------------------------------------------------------------------------
    {
        c.begin(frame(300, 120, 2.0f));
        c.rrect(4, 4, 290, 110, 6, kBox);
        c.setTag(3);
        c.text("Kerning: AV To \xe2\x86\x92 \xc3\xa9", 10, 10, style(latin, 15.0f, 0.03f), kInk);
        c.setTag(0);
        {
            Canvas::ClipScope clip(c, Rect{ 10, 40, 50, 30 });
            c.setLive(true);
            c.text("Clipped", 10, 45, style(latin, 15.0f), Col{ 200, 100, 50, 255 });
            c.setLive(false);
        }
        c.gradient(Rect{ 10, 80, 50, 20 }, Gradient::linear(0.0f, { { 0, kBox }, { 1, kInk } }));
        const PrimList& l = c.end();
        const std::string d = dumpOf(l);
        PrimList back;
        const bool parsed = PrimList::parseText(d, back);
        P.eq("dump.parse", parsed, 1);
        P.eq("dump.same_drawing", parsed && funkgui::sameDrawing(l, back), 1);
        bool flags = parsed && back.textRuns.size() == l.textRuns.size();
        for (std::size_t i = 0; flags && i < l.textRuns.size(); ++i)
            flags = back.textRuns[i].live == l.textRuns[i].live && back.textRuns[i].tag == l.textRuns[i].tag
                 && back.textRuns[i].bounds.x == l.textRuns[i].bounds.x
                 && back.textRuns[i].bounds.w == l.textRuns[i].bounds.w;
        P.eq("dump.flags_bounds", flags, 1);
        P.eq("dump.again", parsed && dumpOf(back) == d, 1);
        const std::size_t t = d.find("\ntext at 1 shader 0 image 0 gradient 0  font ");
        P.eq("dump.line", t != std::string::npos && d.find("\ntg ", t) != std::string::npos, 1);
        const std::size_t firstTg = d.find("\ntg ");
        const std::string tgLine = d.substr(firstTg + 1, d.find('\n', firstTg + 1) - firstTg - 1);
        std::printf("INFO     a glyph line: %s\n", tgLine.c_str());
        // Refused: a "tg" line out of place, a glyph count that does not match, a wrong position, font 0.
        PrimList junk;
        std::string bad = d;
        bad.erase(firstTg, d.find('\n', firstTg + 1) - firstTg);             // one "tg" line fewer
        P.eq("dump.refuse.count", PrimList::parseText(bad, junk), 0);
        P.eq("dump.refuse.stray_tg", PrimList::parseText(d + tgLine + "\n", junk), 0);
        std::string wrongAt = d;
        wrongAt.replace(t + 1, 9, "text at 0");
        P.eq("dump.refuse.at", PrimList::parseText(wrongAt, junk), 0);
        std::string font0 = d;
        const std::size_t fp = font0.find("font ", t);
        font0.replace(fp, font0.find(' ', fp + 5) - fp, "font 0");
        P.eq("dump.refuse.font0", PrimList::parseText(font0, junk), 0);
    }

    // ---- fingerprint, same -------------------------------------------------------------------------------------------
    {
        const auto frameWith = [&](Col ink, float dx, bool live, bool withRun) {
            c.begin(frame(300, 100, 1.0f));
            c.rrect(4, 4, 200, 50, 6, kBox);
            c.text("Bundled", 10, 10, TextStyle{ 13.0f }, kInk);
            if (withRun)
            {
                c.setLive(live);
                c.text("Proportional", 10 + dx, 30, style(latin, 15.0f), ink);
                c.setLive(false);
            }
            return c.end();
        };
        const PrimList a = frameWith(kInk, 0.0f, false, true);
        const PrimList recoloured = frameWith(Col{ 255, 0, 0, 255 }, 0.0f, false, true);
        const PrimList moved = frameWith(kInk, 1.0f, false, true);
        const PrimList live = frameWith(kInk, 0.0f, true, true);
        const PrimList none = frameWith(kInk, 0.0f, false, false);
        const funkgui::Fingerprint fa = funkgui::fingerprint(a), fr = funkgui::fingerprint(recoloured),
                                   fm = funkgui::fingerprint(moved), fl = funkgui::fingerprint(live),
                                   fn = funkgui::fingerprint(none);
        P.eq("fingerprint.colour_ignored", fa.text == fr.text && fa.geometry == fr.geometry, 1);
        P.eq("fingerprint.moved", fa.text != fm.text && fa.geometry == fm.geometry, 1);
        P.eq("fingerprint.live_left_out", fl.text == fn.text && fl.live == fn.live + 1 && fl.textRuns == 0, 1);
        P.eq("fingerprint.counts", fa.textRuns == 1 && fa.runGlyphs == 12 && fa.geometry == fn.geometry
                                       && fa.text != fn.text, 1);
        P.eq("same.equal", funkgui::sameDrawing(a, frameWith(kInk, 0.0f, false, true)), 1);
        P.eq("same.colour", funkgui::sameDrawing(a, recoloured), 0);
        P.eq("same.moved", funkgui::sameDrawing(a, moved), 0);
        P.eq("same.none", funkgui::sameDrawing(a, none), 0);
    }

    // ---- coalesce ----------------------------------------------------------------------------------------------------
    {
        c.begin(frame(1000, 800, 1.0f));
        for (int i = 0; i < 200; ++i)
        {
            const float x = 10.0f + static_cast<float>(i % 8) * 120.0f, y = 10.0f + static_cast<float>(i / 8) * 30.0f;
            c.rrect(x, y, 110.0f, 26.0f, 4.0f, kBox);
            c.text(("Label " + std::to_string(i)).c_str(), x + 8.0f, y + 5.0f, style(latin, 13.0f), kInk);
        }
        const PrimList& l = c.end();
        std::vector<DrawStep> steps, plan;
        funkgui::drawSteps(l, steps);
        funkgui::coalesceText(l, steps, plan);
        std::printf("INFO     200 labels over 200 boxes: drawSteps %zu steps, the GPU sinks' plan %zu draw calls\n",
                    steps.size(), plan.size());
        P.eq("coalesce.steps", steps.size(), 400);
        P.eq("coalesce.plan", plan.size() == 2 && plan[0].kind == DrawStep::Kind::prims && plan[0].count == 200
                                  && plan[1].kind == DrawStep::Kind::text && plan[1].count == 200, 1);
        // Pixels: the plan's order and drawSteps' order draw alike (SoftRaster draws drawSteps' order; here the plan
        // is drawn by hand as a second list in plan order: all the boxes first, then every run).
        PrimList reordered = l;
        for (TextRun& r : reordered.textRuns)
            r.at = static_cast<uint32_t>(reordered.prims.size());
        const funkgui::Image x = funkgui::rasterise(l, atlas, 1), y = funkgui::rasterise(reordered, atlas, 1);
        P.eq("coalesce.same_pixels", x.rgba == y.rgba, 1);

        // A box drawn over a label stays over it.
        c.begin(frame(200, 100, 1.0f));
        c.rrect(0, 0, 100, 30, 0, kBox);
        c.text("Under", 10, 5, style(latin, 13.0f), kInk);
        c.rrect(5, 5, 40, 20, 0, Col{ 200, 0, 0, 255 });
        c.text("Elsewhere", 110, 60, style(latin, 13.0f), kInk);
        const PrimList& o = c.end();
        funkgui::drawSteps(o, steps);
        funkgui::coalesceText(o, steps, plan);
        P.eq("coalesce.overlap_kept", plan.size() == 4 && plan[1].kind == DrawStep::Kind::text
                                          && plan[2].kind == DrawStep::Kind::prims, 1);
        funkgui::coalesceText(o, steps, plan, 0);
        P.eq("coalesce.budget", plan.size(), 4);
    }

    // ---- raster ------------------------------------------------------------------------------------------------------
    {
        // A 200 px 'H' (Inter's 'H' bounds from fontTools): ink in its left stem, none between the stems below the
        // bar, none left of it.
        const fx::Bounds* hb = nullptr;
        for (const fx::Bounds& b : fx::latinBounds)
            if (b.cp == 'H')
                hb = &b;
        const float px = 200.0f;
        const float s = px / static_cast<float>(fx::latinAscender - fx::latinDescender);
        c.begin(frame(260, 260, 1.0f));
        c.text("H", 20, 10, style(latin, px), Col{ 255, 255, 255, 255 });
        const PrimList& l = c.end();
        const funkgui::Image im = funkgui::rasterise(l, atlas, 2);
        if (hb != nullptr)
        {
            const float base = 10.0f + static_cast<float>(fx::latinAscender) * s;
            const float midY = base - static_cast<float>(fx::latinCapHeight) * 0.25f * s;
            const Sample stem = at(im, 20.0f + (static_cast<float>(hb->x0) + 60.0f) * s, midY, 1.0f);
            const Sample gap = at(im, 20.0f + static_cast<float>(hb->x0 + hb->x1) * 0.5f * s, midY, 1.0f);
            const Sample left = at(im, 20.0f + (static_cast<float>(hb->x0) - 80.0f) * s, midY, 1.0f);
            const Sample above = at(im, 20.0f + (static_cast<float>(hb->x0) + 60.0f) * s,
                                    base - static_cast<float>(fx::latinCapHeight + 80) * s, 1.0f);
            std::printf("INFO     H at 200 px: stem %d, between the stems %d, left of it %d, above it %d\n", stem.r,
                        gap.r, left.r, above.r);
            P.ge("raster.stem", stem.r, 250);
            P.le("raster.gap", gap.r, kClear.r + 2);
            P.le("raster.left", left.r, kClear.r + 2);
            P.le("raster.above", above.r, kClear.r + 2);
        }
        // A run of another generation draws nothing (the atlas was rebuilt since).
        PrimList stale = l;
        for (TextRun& r : stale.textRuns)
            r.atlas += 1000;
        const funkgui::Image none = funkgui::rasterise(stale, atlas, 1);
        bool blank = true;
        for (std::size_t i = 0; i < none.rgba.size(); i += 4)
            blank = blank && none.rgba[i] == kClear.r;
        P.eq("raster.stale_generation", blank, 1);

        // The paragraph: Inter at 12-20 px beside the bundled face, light on dark and dark on light.
        for (const float dpi : { 1.0f, 2.0f })
        {
            const char* lines[] = {
                "The quick brown fox jumps over the lazy dog. 0123456789",
                "AVATAR Toyota WAVE Yo, Te. \xe2\x80\x9cQuoted\xe2\x80\x9d \xe2\x80\x93 dash \xe2\x80\x94 and more\xe2\x80\xa6",
                "Diacritics: caf\xc3\xa9, \xc3\xa7\x61, ni\xc3\xb1o, \xc3\xbc\x62\x65r, Stra\xc3\x9f\x65, \xc3\xb8re, \xc3\x85se, \xc5\x81\x65\x62\x61, Gy\xc5\x91r, \xc5\xbe\x61l \xe2\x80\xa2 \xe2\x86\x90 \xe2\x86\x92 \xe2\x82\xac 12",
            };
            c.begin(frame(600, 400, dpi));
            c.rrect(0, 200, 600, 200, 0, Col{ 244, 244, 240, 255 });
            float y = 6.0f;
            for (const float size : { 12.0f, 13.0f, 14.0f })
                for (const char* line : lines)
                {
                    c.text(line, 10, y, style(latin, size * 1.21f), kInk);   // px is ascent + descent: ~1.21 em
                    y += size * 1.5f;
                }
            c.text("Bundled face, 13 px: The quick brown fox 0123", 10, y, TextStyle{ 13.0f }, kInk);
            float y2 = 206.0f;
            for (const float size : { 12.0f, 13.0f, 14.0f, 16.0f })
            {
                c.text(lines[0], 10, y2, style(latin, size * 1.21f), Col{ 30, 32, 36, 255 });
                y2 += size * 1.5f;
                c.text(lines[2], 10, y2, style(latin, size * 1.21f), Col{ 30, 32, 36, 255 });
                y2 += size * 1.5f;
            }
            c.text("Bundled face, 13 px: The quick brown fox 0123", 10, y2, TextStyle{ 13.0f }, Col{ 30, 32, 36, 255 });
            const PrimList& pl = c.end();
            const funkgui::Image page = funkgui::rasterise(pl, atlas, 2);
            const char* name = dpi < 1.5f ? "canvas-textrun-paragraph.png" : "canvas-textrun-paragraph-2x.png";
            const bool wrote = funkgui::writePng(page, name);
            std::printf("INFO     paragraph (%zu runs, %zu glyphs, %u missing) %s %s\n", pl.textRuns.size(),
                        pl.runGlyphs.size(), static_cast<unsigned>(pl.missingGlyphs),
                        wrote ? "written to" : "not written:", name);
            check(P, dpi < 1.5f ? "raster.paragraph" : "raster.paragraph_2x",
                  pl.textRuns.size() == 17 && pl.missingGlyphs == 0, std::to_string(pl.runGlyphs.size()) + " glyphs");
        }
    }

    funkgui::images::remove(kPicture);
    fonts::unload(latin);
    fonts::unload(symbols);
    return P.finish();
}
