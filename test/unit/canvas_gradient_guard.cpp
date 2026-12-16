// FUNKGUI_TEST name=fg.canvas.gradient_guard timeout=300 gpu=0
//
// fg.canvas.gradient_guard (v0.29.0, Canvas::gradient against hostile values; the draw calls of a screen of gradient
// cards). Plain C++ with no GPU: every configuration. Spec rows only. The dump parser's gradient rows are
// fg.canvas.gradient's.
//   refuse.*     a rectangle not finite (or whose right or bottom edge overflows): nothing recorded, one rejected
//   sanitise.*   radius, opacity, angle, centre, radii and stop positions not finite: recorded as canvas/Gradient.h
//                sanitises them, every number finite, nothing rejected
//   huge.*       rectangles of 1e30 and FLT_MAX: recorded, their shading numbers and scissor finite and inside the
//                frame, SoftRaster's work bounded by the frame (the time is printed)
//   calls.*      the draw calls of 60 gradient cards (drawSteps, one call per step on BgfxSink and WebGlSink): one per
//                gradient, as gpu/BgfxSink.h states (no batching); printed for the handoff's measurement

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Expand.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Geometry.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/TextStyle.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::DrawStep;
using funkgui::FrameInfo;
using funkgui::Gradient;
using funkgui::PrimList;
using funkgui::Rect;

namespace
{
    constexpr int kW = 400, kH = 300;
    const float kNaN = std::numeric_limits<float>::quiet_NaN();
    const float kInf = std::numeric_limits<float>::infinity();
    constexpr float kMax = std::numeric_limits<float>::max();

    FrameInfo frame()
    {
        FrameInfo f;
        f.logicalW = kW;
        f.logicalH = kH;
        f.dpi = 2.0f;
        f.clear = Col{ 20, 22, 26, 255 };
        return f;
    }

    void claim(T::Probe& P, const std::string& key, bool ok, const std::string& what)
    {
        std::printf("%s %s: %s\n", ok ? "CLAIM   " : "FAILED  ", key.c_str(), what.c_str());
        P.eq(key, ok ? 1 : 0, 1);
    }

    bool finite(const float* v, int n)
    {
        for (int i = 0; i < n; ++i)
            if (!std::isfinite(v[i]))
                return false;
        return true;
    }

    bool shadingFinite(const funkgui::GradientShading& s)
    {
        return finite(s.rect, 4) && finite(s.radii, 4) && finite(s.geom, 4) && finite(s.params, 4)
            && finite(s.range, 4) && finite(&s.pos[0][0], 4 * Gradient::kMaxStops)
            && finite(&s.col[0][0], 4 * Gradient::kMaxStops);
    }

    bool drawFinite(const funkgui::GradientDraw& d)
    {
        const Gradient& g = d.gradient;
        bool ok = std::isfinite(d.rect.x) && std::isfinite(d.rect.y) && std::isfinite(d.rect.w)
               && std::isfinite(d.rect.h) && std::isfinite(d.opacity) && finite(d.radii, 4) && std::isfinite(g.angle)
               && std::isfinite(g.cx) && std::isfinite(g.cy) && std::isfinite(g.rx) && std::isfinite(g.ry);
        for (const Gradient::Stop& s : g.stops)
            ok = ok && std::isfinite(s.at);
        return ok;
    }

    int countKind(const std::vector<DrawStep>& steps, DrawStep::Kind k)
    {
        int n = 0;
        for (const DrawStep& s : steps)
            n += s.kind == k ? 1 : 0;
        return n;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.canvas.gradient_guard", "", argc, argv);
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    Canvas c(atlas);
    const Col red{ 220, 40, 40, 255 }, blue{ 40, 90, 220, 255 };
    const Gradient lin = Gradient::linear(90.0f, red, blue);

    // ---- refuse.*
    {
        const Rect bad[] = { { kNaN, 0, 10, 10 }, { 0, kInf, 10, 10 }, { 0, 0, -kInf, 10 }, { 0, 0, 10, kNaN },
                             { 3.0e38f, 0, 3.0e38f, 10 }, { 0, -3.0e38f, 10, -3.0e38f } };
        bool all = true;
        for (const Rect& r : bad)
        {
            c.begin(frame());
            c.gradient(r, lin, 4.0f);
            const PrimList& l = c.end();
            all = all && l.gradients.empty() && l.rejected == 1;
        }
        claim(P, "refuse.rect", all, "a rectangle not finite, or whose edge overflows, records nothing, one rejected");
        c.begin(frame());
        c.gradient(Rect{ 0, 0, 0, 10 }, lin);
        c.gradient(Rect{ 0, 0, 10, 10 }, Gradient{});
        claim(P, "refuse.degenerate", c.end().gradients.empty() && c.rejected() == 0,
              "an empty rectangle or no gradient records nothing and refuses nothing (as before)");
    }

    // ---- sanitise.*
    {
        const float values[] = { kNaN, kInf, -kInf };
        bool all = true;
        int recorded = 0;
        for (const float v : values)
            for (int slot = 0; slot < 9; ++slot)
            {
                Gradient g = slot < 4 ? Gradient::radial({ { 0, red }, { 1, blue } }) : Gradient::conic(30.0f, { { 0, red }, { 1, blue } });
                if (slot == 0) g.cx = v;
                if (slot == 1) g.cy = v;
                if (slot == 2) g.rx = v;
                if (slot == 3) g.ry = v;
                if (slot == 4) g.angle = v;
                if (slot == 5) g.stops[0].at = v;
                if (slot == 6) g.stops[1].at = v;
                c.begin(frame());
                c.gradient(Rect{ 10, 10, 100, 60 }, g, slot == 7 ? v : 4.0f, slot == 8 ? v : 1.0f);
                const PrimList& l = c.end();
                recorded += static_cast<int>(l.gradients.size());
                all = all && l.gradients.size() == 1 && l.rejected == 0 && drawFinite(l.gradients[0])
                   && shadingFinite(funkgui::gradientShading(l.gradients[0]));
            }
        claim(P, "sanitise.finite", all && recorded == 27,
              "geometry, stop positions, radius and opacity not finite are sanitised: recorded, finite, not refused");
    }

    // ---- huge.*
    {
        const Rect huge[] = { { -1.0e30f, -1.0e30f, 2.0e30f, 2.0e30f }, { 0, 0, kMax, kMax },
                              { -kMax, -kMax, kMax, kMax }, { 1.0e30f, 1.0e30f, 10, 10 } };
        const Gradient kinds[] = { lin, Gradient::radial(red, blue), Gradient::conic(10.0f, { { 0, red }, { 1, blue } }),
                                   Gradient::diamond({ { 0, red }, { 1, blue } }).withSpread(Gradient::Spread::repeat) };
        c.begin(frame());
        c.rrect(-10, -10, kW + 20, kH + 20, 0, Col{ 0, 0, 0, 255 });
        for (const Rect& r : huge)
            for (const Gradient& g : kinds)
                c.gradient(r, g, 1.0e30f, 0.5f);
        const PrimList& l = c.end();
        bool finiteAll = l.gradients.size() == 16 && l.rejected == 0;
        bool inside = true;
        for (const funkgui::GradientDraw& d : l.gradients)
        {
            finiteAll = finiteAll && drawFinite(d) && shadingFinite(funkgui::gradientShading(d));
            const funkgui::PixelRect px = funkgui::gradientPixels(d, l.info, 2 * kW, 2 * kH);
            inside = inside && px.x >= 0 && px.y >= 0 && px.w >= 0 && px.h >= 0 && px.x + px.w <= 2 * kW
                  && px.y + px.h <= 2 * kH;
        }
        claim(P, "huge.recorded", finiteAll, "huge rectangles are recorded with finite numbers and shading");
        claim(P, "huge.scissor", inside, "their scissors lie inside the frame");
        const auto t0 = std::chrono::steady_clock::now();
        const funkgui::Image img = funkgui::rasterise(l, atlas, 1);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("NOTE     16 huge gradients over a %d x %d frame rasterised in %.3f s\n", img.w, img.h, s);
        claim(P, "huge.raster", img.w == 2 * kW && img.h == 2 * kH, "SoftRaster draws them");
        P.le("huge.raster_seconds", s, 60.0);
    }

    // ---- calls.*: 60 gradient cards, as a screen of them (a title bar and a label on each), and 60 in a row
    {
        c.begin(frame());
        funkgui::TextStyle label{ 11.0f };
        for (int i = 0; i < 60; ++i)
        {
            const float x = 4.0f + static_cast<float>(i % 10) * 39.0f, y = 4.0f + static_cast<float>(i / 10) * 49.0f;
            c.shadow(Rect{ x, y, 36, 46 }, 4, 0, 2, 6, 0, Col{ 0, 0, 0, 120 });
            c.gradient(Rect{ x, y, 36, 46 }, Gradient::linear(static_cast<float>(i * 6), red, blue), 4.0f);
            c.rrect(x, y + 34, 36, 12, 0, Col{ 0, 0, 0, 90 });
            c.text("Card", x + 3, y + 35, label, Col{ 255, 255, 255, 255 });
        }
        const PrimList& cards = c.end();
        std::vector<DrawStep> steps;
        funkgui::drawSteps(cards, steps);
        const int g = countKind(steps, DrawStep::Kind::gradient), runs = countKind(steps, DrawStep::Kind::prims);
        std::printf("NOTE     60 gradient cards (shadow, gradient, title bar, label): %zu draw calls (%d gradient, "
                    "%d runs of primitives)\n", steps.size(), g, runs);
        claim(P, "calls.cards", g == 60 && runs == 61 && steps.size() == 121,
              "60 cards are 121 draw calls: each gradient one, and the 61 runs of primitives around them");

        c.begin(frame());
        for (int i = 0; i < 60; ++i)
            c.gradient(Rect{ 4.0f + static_cast<float>(i % 10) * 39.0f, 4.0f + static_cast<float>(i / 10) * 49.0f,
                             36, 46 },
                       Gradient::radial(red, blue), 4.0f);
        const PrimList& row = c.end();
        funkgui::drawSteps(row, steps);
        std::printf("NOTE     60 consecutive gradients: %zu draw calls\n", steps.size());
        claim(P, "calls.consecutive", steps.size() == 60, "60 consecutive gradients are 60 draw calls (not batched)");
    }
    return P.finish();
}
