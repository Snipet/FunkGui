#pragma once

// A helper of fg.canvas.guard and fg.desktop.guard (not a test: no FUNKGUI_TEST line): a well-formed scene of every
// record call, the same scene with hostile calls between its calls (every argument of every call NaN, +inf or -inf
// in turn), huge but finite calls (1e30, FLT_MAX), and a check that a recorded frame holds only finite numbers.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Geometry.h>
#include <funkgui/text/TextStyle.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>

namespace guardstorm
{
    using funkgui::Canvas;
    using funkgui::Col;
    using funkgui::Gradient;
    using funkgui::Point;
    using funkgui::Rect;

    inline constexpr uint32_t kPicture = 0x4755u;            // the test registers a picture under it
    inline constexpr uint32_t kShaderId = 0x4756u;           // never registered: a placeholder on SoftRaster

    inline const float kNaN = std::numeric_limits<float>::quiet_NaN();
    inline const float kInf = std::numeric_limits<float>::infinity();
    inline constexpr float kHuge = 1.0e30f;
    inline constexpr float kMax = std::numeric_limits<float>::max();

    inline bool fin(float v) noexcept { return std::isfinite(v); }
    inline bool fin(const Rect& r) noexcept { return fin(r.x) && fin(r.y) && fin(r.w) && fin(r.h); }

    // Every float a sink reads of the frame is finite.
    inline bool allFinite(const funkgui::PrimList& l)
    {
        for (const funkgui::Prim& p : l.prims)
        {
            bool ok = fin(p.x0) && fin(p.y0) && fin(p.x1) && fin(p.y1) && fin(p.e0[0]) && fin(p.e0[1]);
            for (int i = 0; i < 4; ++i)
                ok = ok && fin(p.d0[i]) && fin(p.d1[i]) && fin(p.d2[i]);
            if (!ok)
                return false;
        }
        for (const funkgui::ShaderDraw& s : l.shaders)
        {
            if (!fin(s.rect) || !fin(s.clip) || !fin(s.rect.x + s.rect.w) || !fin(s.rect.y + s.rect.h))
                return false;
            for (const float v : s.params)
                if (!fin(v))
                    return false;
        }
        for (const funkgui::ImageDraw& m : l.images)
            if (!fin(m.dst) || !fin(m.uv) || !fin(m.radius) || !fin(m.opacity) || !fin(m.clip)
                || !fin(m.dst.x + m.dst.w) || !fin(m.dst.y + m.dst.h))
                return false;
        for (const funkgui::GradientDraw& g : l.gradients)
        {
            const Gradient& q = g.gradient;
            if (!fin(g.rect) || !fin(g.clip) || !fin(g.opacity) || !fin(q.angle) || !fin(q.cx) || !fin(q.cy)
                || !fin(q.rx) || !fin(q.ry) || !fin(g.rect.x + g.rect.w) || !fin(g.rect.y + g.rect.h))
                return false;
            for (const float r : g.radii)
                if (!fin(r))
                    return false;
            for (const Gradient::Stop& s : q.stops)
                if (!fin(s.at))
                    return false;
        }
        for (const funkgui::TextRun& r : l.textRuns)
            if (!fin(r.weight) || !fin(r.aa) || !fin(r.gamma) || !fin(r.bounds) || !fin(r.clip))
                return false;
        for (const funkgui::RunGlyph& g : l.runGlyphs)
            if (!fin(g.x0) || !fin(g.y0) || !fin(g.x1) || !fin(g.y1) || !fin(g.u0) || !fin(g.v0) || !fin(g.u1)
                || !fin(g.v1))
                return false;
        return true;
    }

    inline bool recordedNothing(const funkgui::PrimList& l)
    {
        return l.prims.empty() && l.shaders.empty() && l.images.empty() && l.gradients.empty() && l.textRuns.empty()
            && l.runGlyphs.empty();
    }

    // One record call with one of its float arguments replaced by v (slot 0, 1, ...); false once slot is past its
    // last argument. `face` is a loaded face for text runs (0: the bundled face only).
    struct Call
    {
        const char* name;
        int slots;                                           // float arguments
        // Whether a value that is not finite in this slot is sanitised as the header states (recorded, counted
        // nothing) rather than refused.
        uint32_t sanitised;                                  // bit per slot
        std::function<void(Canvas&, int slot, float v, uint16_t face)> run;
    };

    inline float pick(int slot, int at, float v, float otherwise) noexcept { return slot == at ? v : otherwise; }

    inline const std::vector<Call>& calls()
    {
        static const std::vector<Call> all = [] {
            const Col ink{ 220, 225, 230, 255 }, blue{ 40, 90, 220, 255 }, red{ 220, 40, 40, 255 };
            std::vector<Call> v;
            v.push_back({ "rrect", 7, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.rrect(pick(s, 0, x, 10), pick(s, 1, x, 12), pick(s, 2, x, 50), pick(s, 3, x, 20), pick(s, 4, x, 4),
                        ink, pick(s, 5, x, 1), blue, pick(s, 6, x, 0.5f));
            } });
            v.push_back({ "rrect4", 10, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.rrect4(pick(s, 0, x, 10), pick(s, 1, x, 12), pick(s, 2, x, 50), pick(s, 3, x, 20), pick(s, 4, x, 1),
                         pick(s, 5, x, 2), pick(s, 6, x, 3), pick(s, 7, x, 4), ink, pick(s, 8, x, 1), blue,
                         pick(s, 9, x, 0));
            } });
            v.push_back({ "hairlineH", 3, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.hairlineH(pick(s, 0, x, 10), pick(s, 1, x, 30.3f), pick(s, 2, x, 80), ink);
            } });
            v.push_back({ "hairlineV", 3, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.hairlineV(pick(s, 0, x, 30.3f), pick(s, 1, x, 10), pick(s, 2, x, 60), ink);
            } });
            v.push_back({ "segment", 6, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.segment(pick(s, 0, x, 10), pick(s, 1, x, 10), pick(s, 2, x, 90), pick(s, 3, x, 40),
                          pick(s, 4, x, 2), ink, pick(s, 5, x, 0));
            } });
            const auto textCall = [=](Canvas& c, int s, float x, uint16_t font) {
                funkgui::TextStyle st;
                st.px = pick(s, 2, x, 14.0f);
                st.tracking = pick(s, 3, x, 0.0f);
                st.weight = pick(s, 4, x, 0.0f);
                st.font = font;
                c.text("Guard 42", pick(s, 0, x, 20), pick(s, 1, x, 60), st, ink);
            };
            v.push_back({ "text", 5, 0, [=](Canvas& c, int s, float x, uint16_t) { textCall(c, s, x, 0); } });
            v.push_back({ "text (run)", 5, 0, [=](Canvas& c, int s, float x, uint16_t face) {
                if (face != 0)
                    textCall(c, s, x, face);
            } });
            v.push_back({ "text (run, centred)", 5, 0, [=](Canvas& c, int s, float x, uint16_t face) {
                funkgui::TextStyle st;
                st.px = pick(s, 2, x, 14.0f);
                st.tracking = pick(s, 3, x, 0.0f);
                st.weight = pick(s, 4, x, 0.0f);
                st.font = face;
                c.text("Centre", pick(s, 0, x, 120), pick(s, 1, x, 60), st, ink, funkgui::Align::centre);
            } });
            v.push_back({ "area", 7, 1u << 6, [=](Canvas& c, int s, float x, uint16_t) {
                c.area(pick(s, 0, x, 10), pick(s, 1, x, 30), pick(s, 2, x, 50), pick(s, 3, x, 45), pick(s, 4, x, 90),
                       pick(s, 5, x, 90), blue, pick(s, 6, x, 1.5f), ink);
            } });
            v.push_back({ "areaStrip", 4, 0, [=](Canvas& c, int s, float x, uint16_t) {
                float xs[4] = { 10, 30, 50, 70 }, top[4] = { 60, 50, 55, 40 }, bot[4] = { 90, 90, 90, 90 };
                if (s == 0)
                    xs[2] = x;
                if (s == 1)
                    top[3] = x;
                if (s == 2)
                    bot[1] = x;
                c.areaStrip(xs, 4, top, s == 3 ? nullptr : bot, pick(s, 3, x, 95), blue);
            } });
            v.push_back({ "polyline", 3, 0, [=](Canvas& c, int s, float x, uint16_t) {
                float xs[4] = { 10, 40, 70, 100 }, ys[4] = { 80, 60, 85, 70 };
                if (s == 0)
                    xs[2] = x;
                if (s == 1)
                    ys[3] = x;
                c.polyline(xs, ys, 4, pick(s, 2, x, 1.5f), ink);
            } });
            v.push_back({ "disc", 4, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.disc(pick(s, 0, x, 50), pick(s, 1, x, 50), pick(s, 2, x, 12), ink, pick(s, 3, x, 2), blue);
            } });
            v.push_back({ "dotted", 4, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.dotted(pick(s, 0, x, 10), pick(s, 1, x, 100), pick(s, 2, x, 80), pick(s, 3, x, 4), ink);
            } });
            v.push_back({ "arc", 7, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.arc(Point{ pick(s, 0, x, 60), pick(s, 1, x, 60) }, pick(s, 2, x, 20), pick(s, 3, x, 0),
                      pick(s, 4, x, 3), pick(s, 5, x, 2), ink, pick(s, 6, x, 0.1f));
            } });
            v.push_back({ "arcDotted", 7, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.arcDotted(Point{ pick(s, 0, x, 60), pick(s, 1, x, 60) }, pick(s, 2, x, 20), pick(s, 3, x, 0),
                            pick(s, 4, x, 3), pick(s, 5, x, 4), pick(s, 6, x, 2), ink);
            } });
            v.push_back({ "cubic", 10, 0, [=](Canvas& c, int s, float x, uint16_t) {
                const Point p[4] = { { pick(s, 0, x, 10), pick(s, 1, x, 10) }, { pick(s, 2, x, 40), pick(s, 3, x, 90) },
                                     { pick(s, 4, x, 70), pick(s, 5, x, 0) }, { pick(s, 6, x, 100), pick(s, 7, x, 50) } };
                c.cubic(p, pick(s, 8, x, 2), ink, pick(s, 9, x, 0.6f));
            } });
            v.push_back({ "shader", 6, 0, [=](Canvas& c, int s, float x, uint16_t) {
                const float params[2] = { pick(s, 4, x, 0.5f), pick(s, 5, x, 1.0f) };
                c.shader(kShaderId, Rect{ pick(s, 0, x, 140), pick(s, 1, x, 10), pick(s, 2, x, 40), pick(s, 3, x, 30) },
                         params, 2);
            } });
            v.push_back({ "image", 10, 0x3f0u, [=](Canvas& c, int s, float x, uint16_t) {
                c.image(kPicture, Rect{ pick(s, 0, x, 190), pick(s, 1, x, 10), pick(s, 2, x, 40), pick(s, 3, x, 30) },
                        pick(s, 4, x, 4), pick(s, 5, x, 0.9f),
                        Rect{ pick(s, 6, x, 0), pick(s, 7, x, 0), pick(s, 8, x, 1), pick(s, 9, x, 1) });
            } });
            v.push_back({ "gradient", 15, 0x7ff0u, [=](Canvas& c, int s, float x, uint16_t) {
                Gradient g = Gradient::linear(pick(s, 9, x, 90.0f), { { pick(s, 10, x, 0.0f), red },
                                                                      { pick(s, 11, x, 1.0f), blue } });
                g.cx = pick(s, 12, x, 0.5f);
                g.rx = pick(s, 13, x, 0.5f);
                g.cy = pick(s, 14, x, 0.5f);
                c.gradient(Rect{ pick(s, 0, x, 240), pick(s, 1, x, 10), pick(s, 2, x, 60), pick(s, 3, x, 30) }, g,
                           pick(s, 4, x, 4), pick(s, 5, x, 6), pick(s, 6, x, 2), pick(s, 7, x, 0), pick(s, 8, x, 1));
            } });
            v.push_back({ "shadow", 12, 0xf0u, [=](Canvas& c, int s, float x, uint16_t) {
                c.shadow(Rect{ pick(s, 0, x, 20), pick(s, 1, x, 120), pick(s, 2, x, 60), pick(s, 3, x, 30) },
                         pick(s, 4, x, 6), pick(s, 5, x, 6), pick(s, 6, x, 6), pick(s, 7, x, 6), pick(s, 8, x, 2),
                         pick(s, 9, x, 3), pick(s, 10, x, 8), pick(s, 11, x, 0), Col{ 0, 0, 0, 160 });
            } });
            v.push_back({ "pushClip", 4, 0, [=](Canvas& c, int s, float x, uint16_t) {
                c.pushClip(Rect{ pick(s, 0, x, 0), pick(s, 1, x, 0), pick(s, 2, x, 300), pick(s, 3, x, 200) });
                c.rrect(10, 10, 30, 30, 4, ink);
                c.gradient(Rect{ 50, 10, 30, 30 }, Gradient::linear(90.0f, { { 0, red }, { 1, blue } }));
                c.popClip();
            } });
            return v;
        }();
        return all;
    }

    // A well-formed scene of every call; between(c) is called between every two calls.
    inline void scene(Canvas& c, uint16_t face, const std::function<void(Canvas&)>& between)
    {
        const std::vector<Call>& all = calls();
        for (std::size_t i = 0; i < all.size(); ++i)
        {
            between(c);
            all[i].run(c, -1, 0.0f, face);                    // slot -1: every argument as given
        }
        between(c);
    }

    // Every call with every argument NaN, +inf and -inf in turn.
    inline void nonFinite(Canvas& c, uint16_t face)
    {
        const float values[] = { kNaN, kInf, -kInf };
        for (const Call& call : calls())
            for (int s = 0; s < call.slots; ++s)
                if ((call.sanitised & (1u << s)) == 0)
                    for (const float v : values)
                        call.run(c, s, v, face);
    }

    // Every call with every argument huge (1e30, -1e30, FLT_MAX, -FLT_MAX) in turn: finite, so recorded as given
    // unless what it records overflows.
    inline void huge(Canvas& c, uint16_t face)
    {
        const float values[] = { kHuge, -kHuge, kMax, -kMax };
        for (const Call& call : calls())
            for (int s = 0; s < call.slots; ++s)
                for (const float v : values)
                    call.run(c, s, v, face);
    }
}
