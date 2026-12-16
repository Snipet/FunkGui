// FUNKGUI_TEST name=fg.canvas.gradient timeout=300 gpu=0
//
// fg.canvas.gradient (v0.29.0, Canvas::gradient; canvas/PrimList.h GradientDraw): a gradient draw is recorded beside
// the primitives, the shader draws and the image draws at its place in the order, everything that reads a PrimList
// keeps that place, and SoftRaster draws it by the stated rule. Plain C++ with no GPU: every configuration. Spec rows
// only.
//
// - record.*: the positions (prims, shader draws and image draws before it), the fields, the sanitising of
//   canvas/Gradient.h and Canvas.h (empty or non-finite rect, none, no stops, one stop, unsorted and non-finite stop
//   positions, kind and spread outside their enums, degenerate periods and radii, radii and opacity), the clip in force,
//   a popped clip moving the position, live and tag, begin() clearing.
// - dump.*: the exact "gradient" line, its place among the "p", "shader" and "image" lines, a round trip bit for bit,
//   a frame without gradient draws written exactly as before, the parser refusing a wrong position and what Canvas
//   never records (so every draw it accepts shades with finite geometry: a radial radius of 1/1024 at least).
// - fingerprint.* / same.*: what moves the geometry hash and what does not, live ones left out, the count; sameDrawing.
// - steps.*: drawSteps with shader, image and gradient draws interleaved at one place, and gradients alone.
// - expand.* / pixels.*: expandGradient's corners, gradientPixels' apron and clip, gradientTurns against atan2.
// - raster.*: SoftRaster (one sample a pixel) against a reference written from the rule in double, for every kind x
//   spread with smooth, translucent, hard and single stops, angles, centres, radii, corners, opacity and a clip, at
//   dpi 1 and 2. The contact sheet is written to canvas-gradient.png (dpi 2) in the test's sandbox.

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

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::DrawStep;
using funkgui::FrameInfo;
using funkgui::Gradient;
using funkgui::GradientDraw;
using funkgui::GradientShading;
using funkgui::Image;
using funkgui::PrimList;
using funkgui::Rect;

namespace
{
    constexpr double kPi = 3.14159265358979323846;
    constexpr Col kClear{ 18, 20, 24, 255 };
    constexpr Col kRed{ 255, 0, 0, 255 }, kGreen{ 0, 200, 0, 255 }, kBlue{ 0, 0, 255, 255 };
    constexpr Col kWhite{ 255, 255, 255, 255 }, kClearBlue{ 0, 0, 255, 0 }, kHalfYellow{ 255, 220, 0, 128 };
    constexpr uint32_t kPicture = 41;

    FrameInfo frame(int w, int h, float dpi)
    {
        FrameInfo f;
        f.logicalW = w;
        f.logicalH = h;
        f.dpi = dpi;
        f.clear = kClear;
        f.textGamma = 0.714285731f;
        f.fixedClock = true;
        return f;
    }

    // A dump into a string through a temporary file (no POSIX memory streams).
    std::string dumpOf(const PrimList& l, bool& ok)
    {
        std::FILE* f = std::tmpfile();
        if (f == nullptr)
        {
            ok = false;
            return {};
        }
        ok = l.writeText(f);
        std::string s;
        std::rewind(f);
        char buf[4096];
        std::size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            s.append(buf, n);
        std::fclose(f);
        return s;
    }

    bool sameGradientDraw(const GradientDraw& a, const GradientDraw& b)
    {
        PrimList x, y;
        x.gradients.push_back(a);
        y.gradients.push_back(b);
        return funkgui::sameDrawing(x, y) && a.live == b.live && a.tag == b.tag;
    }

    // ---- the reference: canvas/PrimList.h GradientDraw's rule, straight, in double ----------------------------------
    struct D4
    {
        double r = 0, g = 0, b = 0, a = 0;
    };

    double smooth(double e0, double e1, double x)
    {
        const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    }

    double tOf(const GradientDraw& d, double px, double py)
    {
        const Gradient& g = d.gradient;
        const double w = d.rect.w, h = d.rect.h;
        switch (g.kind)
        {
            case Gradient::Kind::linear:
            {
                const double a = g.angle * kPi / 180.0;
                const double dx = std::sin(a), dy = -std::cos(a);
                const double length = std::abs(w * dx) + std::abs(h * dy);
                return ((px - w * 0.5) * dx + (py - h * 0.5) * dy) / length + 0.5;
            }
            case Gradient::Kind::radial:
                return std::hypot((px - g.cx * w) / (g.rx * w), (py - g.cy * h) / (g.ry * h));
            case Gradient::Kind::diamond:
                return std::abs((px - g.cx * w) / (g.rx * w)) + std::abs((py - g.cy * h) / (g.ry * h));
            case Gradient::Kind::conic:
            {
                const double e = px - g.cx * w, n = -(py - g.cy * h);
                const double turns = (e == 0.0 && n == 0.0 ? 0.0 : std::atan2(e, n) / (2.0 * kPi)) - g.angle / 360.0;
                return turns - std::floor(turns);
            }
            case Gradient::Kind::none:
                break;
        }
        return 0.0;
    }

    D4 premul(Col c)
    {
        const double a = c.a / 255.0;
        return { c.r / 255.0 * a, c.g / 255.0 * a, c.b / 255.0 * a, a };
    }

    // Straight colour and alpha of one sample at (px, py) from the rect's top-left corner.
    D4 reference(const GradientDraw& d, double px, double py, double aa)
    {
        const Gradient& g = d.gradient;
        const int n = g.count;
        double t = tOf(d, px, py);
        const double first = g.stops[0].at, period = static_cast<double>(g.stops[n - 1].at) - first;
        if (g.spread != Gradient::Spread::pad && period >= 1e-6)
        {
            double u = (t - first) / period;
            if (g.spread == Gradient::Spread::repeat)
                u -= std::floor(u);
            else
            {
                u -= 2.0 * std::floor(u / 2.0);
                if (u > 1.0)
                    u = 2.0 - u;
            }
            t = first + u * period;
        }
        D4 c;
        if (t <= g.stops[0].at)
            c = premul(g.stops[0].col);
        else if (t >= g.stops[n - 1].at)
            c = premul(g.stops[n - 1].col);
        else
        {
            int i = 0;
            while (i + 1 < n && g.stops[i + 1].at <= t)
                ++i;                                 // the last stop at or before t; the next one is past t
            const D4 a = premul(g.stops[i].col), b = premul(g.stops[i + 1].col);
            const double f = (t - g.stops[i].at) / (static_cast<double>(g.stops[i + 1].at) - g.stops[i].at);
            c = { a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f, a.a + (b.a - a.a) * f };
        }
        // The mask.
        const double bx = d.rect.w * 0.5, by = d.rect.h * 0.5;
        const double lx = px - bx, ly = py - by;
        const double rq = ly > 0 ? (lx > 0 ? d.radii[2] : d.radii[3]) : (lx > 0 ? d.radii[1] : d.radii[0]);
        const double r = std::min(rq, std::min(bx, by));
        const double qx = std::abs(lx) - bx + r, qy = std::abs(ly) - by + r;
        const double dist = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - r;
        const double cover = (1.0 - smooth(-aa, aa, dist)) * d.opacity;
        const double k = 1.0 / std::max(c.a, 1e-5);
        return { std::min(c.r * k, 1.0), std::min(c.g * k, 1.0), std::min(c.b * k, 1.0),
                 std::clamp(c.a * cover, 0.0, 1.0) };
    }

    // The whole frame of gradient draws by the reference, one sample a pixel at its centre.
    Image referenceImage(const PrimList& l)
    {
        Image img;
        const double dpi = l.info.dpi;
        img.w = static_cast<int>(std::lround(l.info.logicalW * dpi));
        img.h = static_cast<int>(std::lround(l.info.logicalH * dpi));
        std::vector<D4> fb(static_cast<std::size_t>(img.w) * static_cast<std::size_t>(img.h),
                           D4{ kClear.r / 255.0, kClear.g / 255.0, kClear.b / 255.0, 1.0 });
        for (const GradientDraw& d : l.gradients)
        {
            double x0 = d.rect.x - 1.5, y0 = d.rect.y - 1.5, x1 = d.rect.x + d.rect.w + 1.5;
            double y1 = d.rect.y + d.rect.h + 1.5;
            if (d.clipped)
            {
                x0 = std::max(x0, static_cast<double>(d.clip.x));
                y0 = std::max(y0, static_cast<double>(d.clip.y));
                x1 = std::min(x1, static_cast<double>(d.clip.x) + d.clip.w);
                y1 = std::min(y1, static_cast<double>(d.clip.y) + d.clip.h);
            }
            for (int y = 0; y < img.h; ++y)
                for (int x = 0; x < img.w; ++x)
                {
                    const double fx = (x + 0.5) / dpi, fy = (y + 0.5) / dpi;
                    if (fx < x0 || !(fx < x1) || fy < y0 || !(fy < y1))
                        continue;
                    const D4 s = reference(d, fx - d.rect.x, fy - d.rect.y, 1.0 / dpi);
                    D4& o = fb[static_cast<std::size_t>(y) * static_cast<std::size_t>(img.w) + static_cast<std::size_t>(x)];
                    o = { s.r * s.a + o.r * (1 - s.a), s.g * s.a + o.g * (1 - s.a), s.b * s.a + o.b * (1 - s.a),
                          s.a + o.a * (1 - s.a) };
                }
        }
        img.rgba.resize(fb.size() * 4u);
        const auto to8 = [](double v) { return static_cast<uint8_t>(std::clamp(v, 0.0, 1.0) * 255.0 + 0.5); };
        for (std::size_t i = 0; i < fb.size(); ++i)
        {
            img.rgba[i * 4] = to8(fb[i].r);
            img.rgba[i * 4 + 1] = to8(fb[i].g);
            img.rgba[i * 4 + 2] = to8(fb[i].b);
            img.rgba[i * 4 + 3] = to8(fb[i].a);
        }
        return img;
    }

    // ---- the contact sheet: every kind x spread x stop set, varied geometry -----------------------------------------
    constexpr int kCellW = 80, kCellH = 56, kCols = 9, kRows = 8;

    void sheet(Canvas& c)
    {
        const Gradient::Kind kinds[] = { Gradient::Kind::linear, Gradient::Kind::radial, Gradient::Kind::conic,
                                         Gradient::Kind::diamond };
        const Gradient::Spread spreads[] = { Gradient::Spread::pad, Gradient::Spread::repeat,
                                             Gradient::Spread::reflect };
        const float angles[] = { 0.0f, 37.0f, 90.0f, 135.0f, 180.0f, 250.0f, 300.0f, -45.0f };
        int cell = 0;
        for (const Gradient::Kind kind : kinds)
            for (const Gradient::Spread spread : spreads)
                for (int set = 0; set < 6; ++set)
                {
                    Gradient g;
                    g.kind = kind;
                    g.spread = spread;
                    g.angle = angles[(cell * 3) % 8];
                    g.cx = 0.3f + 0.1f * static_cast<float>(set % 4);
                    g.cy = 0.6f - 0.1f * static_cast<float>(set % 3);
                    g.rx = 0.3f + 0.05f * static_cast<float>(set);
                    g.ry = 0.25f + 0.07f * static_cast<float>(cell % 3);
                    switch (set)
                    {
                        case 0:                      // three smooth stops, the middle one translucent
                            g.count = 3;
                            g.stops[0] = { 0.0f, kRed };
                            g.stops[1] = { 0.4f, kHalfYellow };
                            g.stops[2] = { 1.0f, kBlue };
                            break;
                        case 1:                      // hard stops: stripes
                            g.count = 4;
                            g.stops[0] = { 0.1f, kWhite };
                            g.stops[1] = { 0.35f, kWhite };
                            g.stops[2] = { 0.35f, kGreen };
                            g.stops[3] = { 0.6f, kBlue };
                            break;
                        case 2:                      // to transparent (premultiplied: no grey fringe)
                            g.count = 2;
                            g.stops[0] = { 0.0f, kRed };
                            g.stops[1] = { 0.5f, kClearBlue };
                            break;
                        case 3:                      // one stop: a flat colour
                            g.count = 1;
                            g.stops[0] = { 0.3f, kHalfYellow };
                            break;
                        case 4:                      // eight stops
                            g.count = 8;
                            for (int i = 0; i < 8; ++i)
                                g.stops[i] = { static_cast<float>(i) / 7.0f,
                                               Col{ static_cast<uint8_t>(i * 36), static_cast<uint8_t>(255 - i * 30),
                                                    static_cast<uint8_t>((i % 2) * 255),
                                                    static_cast<uint8_t>(255 - i * 12) } };
                            break;
                        default:                     // a short period
                            g.count = 3;
                            g.stops[0] = { 0.2f, kBlue };
                            g.stops[1] = { 0.3f, kWhite };
                            g.stops[2] = { 0.45f, kRed };
                            break;
                    }
                    const float x = 4.0f + static_cast<float>((cell % kCols) * kCellW) + 0.25f * (cell % 3);
                    const float y = 4.0f + static_cast<float>((cell / kCols) * kCellH) + 0.5f * (cell % 2);
                    const Rect r{ x, y, kCellW - 8.0f - static_cast<float>(cell % 4), kCellH - 8.0f };
                    const float opacity = cell % 5 == 4 ? 0.6f : 1.0f;
                    if (cell % 4 == 1)
                        c.gradient(r, g, 2.0f, 12.0f, 0.0f, 30.0f, opacity);
                    else if (cell % 7 == 3)
                    {
                        Canvas::ClipScope clip(c, Rect{ x + 10.0f, y + 5.0f, 40.0f, 30.0f });
                        c.gradient(r, g, 6.0f, opacity);
                    }
                    else
                        c.gradient(r, g, static_cast<float>(cell % 3) * 5.0f, opacity);
                    ++cell;
                }
    }

    struct Diff
    {
        int worst = 0;
        std::size_t over = 0, samples = 0;
    };

    Diff compare(const Image& a, const Image& b, int tol)
    {
        Diff d;
        if (a.w != b.w || a.h != b.h || a.rgba.size() != b.rgba.size())
        {
            d.worst = 1000;
            return d;
        }
        d.samples = a.rgba.size();
        for (std::size_t i = 0; i < a.rgba.size(); ++i)
        {
            const int delta = std::abs(static_cast<int>(a.rgba[i]) - static_cast<int>(b.rgba[i]));
            d.worst = std::max(d.worst, delta);
            if (delta > tol)
                ++d.over;
        }
        return d;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.canvas.gradient", "", argc, argv);
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    Canvas c(atlas);
    const uint8_t white[4] = { 255, 255, 255, 255 };
    funkgui::images::set(kPicture, 1, 1, white);

    // ---- record -----------------------------------------------------------------------------------------------------
    {
        c.begin(frame(320, 200, 1.0f));
        c.rrect(1, 1, 10, 10, 0, kRed);
        c.shader(7, Rect{ 0, 0, 10, 10 });
        c.image(kPicture, Rect{ 0, 0, 10, 10 });
        c.setTag(5);
        c.setLive(true);
        c.gradient(Rect{ 10, 20, 100, 50 }, Gradient::linear(45.0f, kRed, kBlue), 8.0f, 0.5f);
        c.setLive(false);
        c.setTag(0);
        c.rrect(1, 1, 10, 10, 0, kRed);
        c.gradient(Rect{ 10, 20, 100, 50 }, Gradient::radial(kRed, kBlue), 1.0f, 2.0f, 3.0f, 4.0f);
        const PrimList& l = c.end();
        P.eq("record.count", static_cast<int64_t>(l.gradients.size()), 2);
        const GradientDraw& a = l.gradients[0];
        P.eq("record.positions", a.at == 1 && a.shaderAt == 1 && a.imageAt == 1 && l.gradients[1].at == 2
                                     && l.gradients[1].shaderAt == 1 && l.gradients[1].imageAt == 1, 1);
        P.eq("record.fields", a.rect.x == 10.0f && a.rect.w == 100.0f && a.radii[0] == 8.0f && a.radii[3] == 8.0f
                                  && a.opacity == 0.5f && a.gradient == Gradient::linear(45.0f, kRed, kBlue)
                                  && a.live && a.tag == 5 && !a.clipped, 1);
        const GradientDraw& b = l.gradients[1];
        P.eq("record.four_radii", b.radii[0] == 1.0f && b.radii[1] == 2.0f && b.radii[2] == 3.0f && b.radii[3] == 4.0f
                                      && b.opacity == 1.0f && !b.live && b.tag == 0, 1);
        P.eq("record.prims_untouched", static_cast<int64_t>(l.prims.size()), 2);
    }
    {
        // Sanitising.
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        c.begin(frame(320, 200, 1.0f));
        const Gradient lin = Gradient::linear(90.0f, kRed, kBlue);
        c.gradient(Rect{ 0, 0, 0, 10 }, lin);
        c.gradient(Rect{ 0, 0, -5, 10 }, lin);
        c.gradient(Rect{ nan, 0, 5, 10 }, lin);
        c.gradient(Rect{ 0, 0, inf, 10 }, lin);
        c.gradient(Rect{ 0, 0, 10, 10 }, Gradient{});
        Gradient none = lin;
        none.count = 0;
        c.gradient(Rect{ 0, 0, 10, 10 }, none);
        Gradient badKind = lin;
        badKind.kind = static_cast<Gradient::Kind>(9);
        c.gradient(Rect{ 0, 0, 10, 10 }, badKind);
        P.eq("record.nothing_for_empty_or_none", static_cast<int64_t>(c.end().gradients.size()), 0);

        c.begin(frame(320, 200, 1.0f));
        Gradient one;
        one.kind = Gradient::Kind::conic;
        one.count = 1;
        one.stops[0] = { 0.4f, kGreen };
        c.gradient(Rect{ 0, 0, 10, 10 }, one);
        Gradient messy = lin;
        messy.count = 5;
        messy.stops[0] = { 0.5f, kRed };
        messy.stops[1] = { 0.2f, kGreen };          // below an earlier one: raised to 0.5
        messy.stops[2] = { nan, kBlue };             // not finite: the previous position
        messy.stops[3] = { 1.7f, kWhite };           // clamped to 1
        messy.stops[4] = { -3.0f, kRed };            // clamped to 0, then raised to 1
        messy.spread = static_cast<Gradient::Spread>(7);
        messy.angle = inf;
        c.gradient(Rect{ 0, 0, 10, 10 }, messy, -4.0f, nan);
        Gradient flat = lin;                         // every stop at one place: repeat pads
        flat.stops[1].at = 0.0f;
        flat.spread = Gradient::Spread::repeat;
        c.gradient(Rect{ 0, 0, 10, 10 }, flat, 100.0f, 3.0f);
        Gradient thin = Gradient::radial({ { 0.0f, kRed }, { 1.0f, kBlue } }, nan, 0.2f, 0.0f, inf);
        thin.spread = Gradient::Spread::reflect;
        c.gradient(Rect{ 0, 0, 10, 10 }, thin, 0.0f, 0.0f);
        Gradient many = lin;
        many.count = 200;
        c.gradient(Rect{ 0, 0, 20, 10 }, many, 7.0f, 30.0f, inf, 2.0f, -1.0f);
        const PrimList& l = c.end();
        P.eq("record.sanitised_count", static_cast<int64_t>(l.gradients.size()), 5);
        if (l.gradients.size() == 5)
        {
            const Gradient& g1 = l.gradients[0].gradient;
            P.eq("record.one_stop_kept", g1.count == 1 && g1.stops[0].at == 0.4f && g1.kind == Gradient::Kind::conic,
                 1);
            const GradientDraw& m = l.gradients[1];
            const Gradient& g2 = m.gradient;
            P.eq("record.stops_fixed_up", g2.count == 5 && g2.stops[0].at == 0.5f && g2.stops[1].at == 0.5f
                                              && g2.stops[2].at == 0.5f && g2.stops[3].at == 1.0f
                                              && g2.stops[4].at == 1.0f, 1);
            P.eq("record.bad_spread_is_pad_angle_180", g2.spread == Gradient::Spread::pad && g2.angle == 180.0f, 1);
            P.eq("record.negative_radius_zero_nan_opacity_zero", m.radii[0] == 0.0f && m.opacity == 0.0f, 1);
            const GradientDraw& f = l.gradients[2];
            P.eq("record.zero_period_pads", f.gradient.spread == Gradient::Spread::pad, 1);
            P.eq("record.radius_at_most_half_opacity_clamped", f.radii[0] == 5.0f && f.opacity == 1.0f, 1);
            const Gradient& g4 = l.gradients[3].gradient;
            P.eq("record.radii_sanitised", g4.cx == 0.5f && g4.cy == 0.2f && g4.rx == 1.0f / 1024.0f
                                               && g4.ry == 0.5f && g4.spread == Gradient::Spread::pad, 1);
            P.eq("record.opacity_zero_recorded", l.gradients[3].opacity == 0.0f, 1);
            const GradientDraw& g5 = l.gradients[4];
            P.eq("record.count_clamped", g5.gradient.count == Gradient::kMaxStops, 1);
            P.eq("record.four_radii_sanitised", g5.radii[0] == 5.0f && g5.radii[1] == 5.0f && g5.radii[2] == 0.0f
                                                    && g5.radii[3] == 2.0f && g5.opacity == 0.0f, 1);
        }
    }
    {
        // Clips: in force (intersected), clipped away, a later pop moving `at`.
        c.begin(frame(320, 200, 1.0f));
        const Gradient lin = Gradient::linear(90.0f, kRed, kBlue);
        c.pushClip(Rect{ 0, 0, 100, 100 });
        c.pushClip(Rect{ 50, 50, 100, 100 });
        c.gradient(Rect{ 40, 40, 30, 30 }, lin);
        c.gradient(Rect{ 0, 0, 20, 20 }, lin);      // outside the inner clip: nothing
        c.popClip();
        c.rrect(200, 200, 5, 5, 0, kRed);            // outside the outer clip: dropped at its pop
        c.rrect(10, 10, 5, 5, 0, kRed);
        c.gradient(Rect{ 0, 0, 20, 20 }, lin);
        c.popClip();
        const PrimList& l = c.end();
        P.eq("record.clip_count", static_cast<int64_t>(l.gradients.size()), 2);
        if (l.gradients.size() == 2)
        {
            const GradientDraw& a = l.gradients[0];
            P.eq("record.clip_intersected", a.clipped && a.clip.x == 50.0f && a.clip.y == 50.0f && a.clip.w == 50.0f
                                                && a.clip.h == 50.0f && a.rect.x == 40.0f && a.rect.w == 30.0f, 1);
            P.eq("record.clip_pop_moves_at", l.prims.size() == 1 && l.gradients[1].at == 1 && l.gradients[0].at == 0,
                 1);
        }
        c.begin(frame(320, 200, 1.0f));
        P.eq("record.begin_clears", static_cast<int64_t>(c.end().gradients.size()), 0);
    }

    // ---- dump -------------------------------------------------------------------------------------------------------
    {
        c.begin(frame(320, 200, 1.0f));
        c.rrect(1, 1, 10, 10, 0, kRed);
        c.image(kPicture, Rect{ 0, 0, 10, 10 });
        c.gradient(Rect{ 10, 20, 200, 100 }, Gradient::linear(90.0f, kRed, kBlue), 6.0f);
        c.shader(3, Rect{ 0, 0, 10, 10 });
        c.setTag(funkgui::tags::none);
        Gradient cg = Gradient::conic(30.0f, { { 0.0f, kRed }, { 0.25f, kGreen }, { 0.25f, kBlue } }, 0.25f, 0.75f);
        cg.spread = Gradient::Spread::reflect;
        c.setLive(true);
        {
            Canvas::ClipScope clip(c, Rect{ 0, 0, 64, 32 });
            c.gradient(Rect{ 0.5f, 1.25f, 30, 30 }, cg, 1.0f, 2.0f, 3.0f, 4.0f, 0.75f);
        }
        c.setLive(false);
        c.rrect(1, 1, 10, 10, 0, kRed);
        const PrimList l = c.end();
        bool ok = false;
        const std::string text = dumpOf(l, ok);
        P.eq("dump.written", ok, 1);
        const std::string line1 = "gradient at 1 shader 0 image 1  rect 10 20 200 100  radii 6 6 6 6  opacity 1  "
                                  "linear pad  angle 90  centre 0.5 0.5  radius 0.5 0.5  stops 2 0 ff0000ff 1 0000ffff"
                                  "  clip -  live 0\n";
        const std::string line2 = "gradient at 1 shader 1 image 1  rect 0.5 1.25 30 30  radii 1 2 3 4  opacity 0.75  "
                                  "conic reflect  angle 30  centre 0.25 0.75  radius 0.5 0.5  stops 3 0 ff0000ff "
                                  "0.25 00c800ff 0.25 0000ffff  clip 0 0 64 32  live 1\n";
        const auto at1 = text.find(line1), at2 = text.find(line2);
        if (at1 == std::string::npos || at2 == std::string::npos)
            std::printf("INFO     dump:\n%s", text.c_str());
        P.eq("dump.lines", at1 != std::string::npos && at2 != std::string::npos, 1);
        // Order: p, image, gradient, shader, gradient, p.
        const auto img = text.find("\nimage "), sh = text.find("\nshader "), lastP = text.rfind("\np ");
        P.eq("dump.order", img < at1 && at1 < sh && sh < at2 && at2 < lastP, 1);
        PrimList back;
        const bool parsed = PrimList::parseText(text, back);
        P.eq("dump.parsed", parsed, 1);
        bool same = parsed && back.gradients.size() == l.gradients.size();
        for (std::size_t i = 0; same && i < l.gradients.size(); ++i)
            same = sameGradientDraw(back.gradients[i], l.gradients[i]);
        P.eq("dump.round_trip", same && funkgui::sameDrawing(back, l), 1);
        bool ok2 = false;
        P.eq("dump.round_trip_text", dumpOf(back, ok2) == text && ok2, 1);

        // Refusals.
        const auto refused = [&](const std::string& from, const std::string& to)
        {
            std::string t = text;
            const auto at = t.find(from);
            if (at == std::string::npos)
                return false;
            t.replace(at, from.size(), to);
            PrimList x;
            return !PrimList::parseText(t, x);
        };
        P.eq("dump.refuses_wrong_at", refused("gradient at 1 shader 0", "gradient at 0 shader 0"), 1);
        P.eq("dump.refuses_wrong_image", refused("shader 0 image 1", "shader 0 image 0"), 1);
        P.eq("dump.refuses_wrong_shader", refused("gradient at 1 shader 1", "gradient at 1 shader 0"), 1);
        P.eq("dump.refuses_descending", refused("0.25 00c800ff 0.25", "0.25 00c800ff 0.2"), 1);
        P.eq("dump.refuses_outside", refused("stops 2 0 ff0000ff 1 ", "stops 2 0 ff0000ff 1.5 "), 1);
        P.eq("dump.refuses_count", refused("stops 2 0 ff0000ff 1 0000ffff", "stops 3 0 ff0000ff 1 0000ffff"), 1);
        P.eq("dump.refuses_none", refused("linear pad", "none pad"), 1);
        P.eq("dump.refuses_spread", refused("linear pad", "linear wrap"), 1);
        P.eq("dump.refuses_opacity", refused("opacity 0.75", "opacity 1.5"), 1);
        P.eq("dump.refuses_radius", refused("radii 1 2 3 4", "radii 1 -2 3 4"), 1);
        P.eq("dump.refuses_empty", refused("rect 10 20 200 100", "rect 10 20 0 100"), 1);
        P.eq("dump.refuses_colour", refused("1 0000ffff", "1 0000fff"), 1);
        P.eq("dump.refuses_v1", refused("funkgui-dump 2\n", ""), 1);

        // Only what Canvas::gradient could have recorded parses, so a parsed draw always shades with finite numbers:
        // a radial or diamond radius of at least 1/1024 (a linear or conic one is unused: any finite number), corner
        // radii within half the shorter side, repeat/reflect over stops that span something, a clip the rect overlaps.
        const auto parsedShading = [&](const std::string& from, const std::string& to, bool& finiteGeom)
        {
            std::string t = text;
            const auto at = t.find(from);
            finiteGeom = false;
            if (at == std::string::npos)
                return false;
            t.replace(at, from.size(), to);
            PrimList x;
            if (!PrimList::parseText(t, x) || x.gradients.empty())
                return false;
            finiteGeom = true;
            for (const GradientDraw& d : x.gradients)
            {
                const GradientShading s = gradientShading(d);
                for (const float v : s.geom)
                    finiteGeom = finiteGeom && std::isfinite(v);
            }
            return true;
        };
        const std::string lin = "linear pad  angle 90  centre 0.5 0.5  radius 0.5 0.5";
        bool geomOk = false;
        P.eq("dump.refuses_radial_negative_radius",
             refused(lin, "radial pad  angle 90  centre 0.5 0.5  radius -3 0"), 1);
        P.eq("dump.refuses_radial_zero_radius", refused(lin, "radial pad  angle 90  centre 0.5 0.5  radius 0.5 0"), 1);
        P.eq("dump.refuses_diamond_tiny_radius",
             refused(lin, "diamond pad  angle 90  centre 0.5 0.5  radius 0.0009 0.5"), 1);
        P.eq("dump.refuses_radius_inf", refused(lin, "radial pad  angle 90  centre 0.5 0.5  radius inf 0.5"), 1);
        P.eq("dump.refuses_radius_nan", refused(lin, "radial pad  angle 90  centre 0.5 0.5  radius nan 0.5"), 1);
        P.eq("dump.refuses_angle_inf", refused("angle 90", "angle inf"), 1);
        P.eq("dump.accepts_radial_least_radius",
             parsedShading(lin, "radial pad  angle 90  centre 0.5 0.5  radius 0.0009765625 0.5", geomOk) && geomOk, 1);
        P.eq("dump.accepts_linear_any_radius",
             parsedShading(lin, "linear pad  angle 90  centre 0.5 0.5  radius -3 0", geomOk) && geomOk, 1);
        P.eq("dump.refuses_corner_over_half", refused("radii 6 6 6 6", "radii 6 6 6 50.5"), 1);
        P.eq("dump.accepts_corner_half", parsedShading("radii 6 6 6 6", "radii 50 6 6 6", geomOk) && geomOk, 1);
        const std::string flat = "stops 3 0.25 ff0000ff 0.25 00c800ff 0.25 0000ffff";
        P.eq("dump.refuses_reflect_over_one_position",
             refused("conic reflect  angle 30  centre 0.25 0.75  radius 0.5 0.5  stops 3 0 ff0000ff 0.25 00c800ff "
                     "0.25 0000ffff",
                     "conic reflect  angle 30  centre 0.25 0.75  radius 0.5 0.5  " + flat), 1);
        P.eq("dump.accepts_pad_over_one_position",
             parsedShading("conic reflect  angle 30  centre 0.25 0.75  radius 0.5 0.5  stops 3 0 ff0000ff 0.25 "
                           "00c800ff 0.25 0000ffff",
                           "conic pad  angle 30  centre 0.25 0.75  radius 0.5 0.5  " + flat, geomOk) && geomOk, 1);
        P.eq("dump.refuses_empty_clip", refused("clip 0 0 64 32", "clip 0 0 0 32"), 1);
        P.eq("dump.refuses_clip_missing_rect", refused("clip 0 0 64 32", "clip 100 100 5 5"), 1);

        // A frame without gradient draws: no gradient line, and its dump is what it was (the same text as the frame
        // recorded with no gradient call at all).
        c.begin(frame(320, 200, 1.0f));
        c.rrect(1, 1, 10, 10, 0, kRed);
        c.image(kPicture, Rect{ 0, 0, 10, 10 });
        c.shader(3, Rect{ 0, 0, 10, 10 });
        c.gradient(Rect{ 0, 0, 0, 10 }, Gradient::linear(90.0f, kRed, kBlue));   // records nothing
        c.rrect(1, 1, 10, 10, 0, kRed);
        bool ok3 = false;
        const std::string plain = dumpOf(c.end(), ok3);
        const std::string want =
            "funkgui-dump 2\nclear 121418\nview 320 200 dpi 1 theme 0 frame 0 dt 0 clock fixed fps 0.0 rate idle "
            "seconds 0 gamma 0.714285731\nglyphs missing 0\n"
            "p -0.5 -0.5 12.5 12.5  c0 ff0000ff c1 ff000000  d0 -6.5 -6.5 5 5  e0 6.5 6.5  d1 0 0 0 0  d2 0 0 0 0\n"
            "image 41 at 1 shader 0  dst 0 0 10 10  uv 0 0 1 1  radius 0  opacity 1  clip -  live 0\n"
            "shader 3 at 1  rect 0 0 10 10  clip -  params 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0  live 0\n"
            "p -0.5 -0.5 12.5 12.5  c0 ff0000ff c1 ff000000  d0 -6.5 -6.5 5 5  e0 6.5 6.5  d1 0 0 0 0  d2 0 0 0 0\n";
        if (plain != want)
            std::printf("INFO     the plain dump:\n%s", plain.c_str());
        P.eq("dump.without_gradients_unchanged", ok3 && plain == want, 1);
    }

    // ---- fingerprint, sameDrawing -------------------------------------------------------------------------------------
    {
        const auto record = [&](const Gradient& g, Rect r, float opacity, bool live)
        {
            c.begin(frame(320, 200, 1.0f));
            c.rrect(1, 1, 10, 10, 0, kRed);
            c.setLive(live);
            c.gradient(r, g, 4.0f, opacity);
            c.setLive(false);
            return c.end();
        };
        const Gradient base = Gradient::linear(30.0f, { { 0.0f, kRed }, { 0.6f, kGreen }, { 1.0f, kBlue } });
        const Rect r{ 10, 10, 60, 40 };
        const PrimList a = record(base, r, 1.0f, false);
        const auto fp = [](const PrimList& l) { return funkgui::fingerprint(l); };
        Gradient recoloured = base;
        recoloured.stops[1].col = kWhite;
        Gradient moved = base;
        moved.stops[1].at = 0.5f;
        Gradient turned = base;
        turned.angle = 31.0f;
        Gradient other = base;
        other.kind = Gradient::Kind::diamond;
        Gradient spread = base.withSpread(Gradient::Spread::repeat);
        P.eq("fingerprint.counted", fp(a).gradients, 1);
        P.eq("fingerprint.colour_not_hashed", fp(record(recoloured, r, 1.0f, false)).geometry == fp(a).geometry, 1);
        P.eq("fingerprint.opacity_not_hashed", fp(record(base, r, 0.3f, false)).geometry == fp(a).geometry, 1);
        P.eq("fingerprint.stop_position_hashed", fp(record(moved, r, 1.0f, false)).geometry != fp(a).geometry, 1);
        P.eq("fingerprint.angle_hashed", fp(record(turned, r, 1.0f, false)).geometry != fp(a).geometry, 1);
        P.eq("fingerprint.kind_hashed", fp(record(other, r, 1.0f, false)).geometry != fp(a).geometry, 1);
        P.eq("fingerprint.spread_hashed", fp(record(spread, r, 1.0f, false)).geometry != fp(a).geometry, 1);
        P.eq("fingerprint.rect_hashed", fp(record(base, Rect{ 11, 10, 60, 40 }, 1.0f, false)).geometry
                                            != fp(a).geometry, 1);
        P.eq("fingerprint.extent", fp(a).maxX == 70.0f && fp(a).maxY == 50.0f, 1);
        const PrimList live = record(base, r, 1.0f, true);
        c.begin(frame(320, 200, 1.0f));
        c.rrect(1, 1, 10, 10, 0, kRed);
        const PrimList without = c.end();
        P.eq("fingerprint.live_left_out", fp(live).geometry == fp(without).geometry && fp(live).gradients == 0
                                              && fp(live).live == 1, 1);
        P.eq("fingerprint.without_gradients", fp(without).gradients == 0, 1);
        P.eq("same.equal", funkgui::sameDrawing(a, record(base, r, 1.0f, false)), 1);
        P.eq("same.colour_differs", funkgui::sameDrawing(a, record(recoloured, r, 1.0f, false)), 0);
        P.eq("same.opacity_differs", funkgui::sameDrawing(a, record(base, r, 0.5f, false)), 0);
        P.eq("same.missing_differs", funkgui::sameDrawing(a, without), 0);
    }

    // ---- steps --------------------------------------------------------------------------------------------------------
    {
        const Gradient lin = Gradient::linear(90.0f, kRed, kBlue);
        c.begin(frame(320, 200, 1.0f));
        c.rrect(1, 1, 10, 10, 0, kRed);               // p0
        c.gradient(Rect{ 0, 0, 5, 5 }, lin);         // g0
        c.shader(1, Rect{ 0, 0, 5, 5 });             // s0
        c.image(kPicture, Rect{ 0, 0, 5, 5 });       // m0
        c.gradient(Rect{ 0, 0, 5, 5 }, lin);         // g1
        c.image(kPicture, Rect{ 0, 0, 5, 5 });       // m1
        c.shader(1, Rect{ 0, 0, 5, 5 });             // s1
        c.gradient(Rect{ 0, 0, 5, 5 }, lin);         // g2
        c.rrect(1, 1, 10, 10, 0, kRed);               // p1
        c.gradient(Rect{ 0, 0, 5, 5 }, lin);         // g3
        std::vector<DrawStep> steps;
        funkgui::drawSteps(c.end(), steps);
        using K = DrawStep::Kind;
        const std::vector<std::pair<K, uint32_t>> want = { { K::prims, 0 },    { K::gradient, 0 }, { K::shader, 0 },
                                                           { K::image, 0 },    { K::gradient, 1 }, { K::image, 1 },
                                                           { K::shader, 1 },   { K::gradient, 2 }, { K::prims, 1 },
                                                           { K::gradient, 3 } };
        bool ok = steps.size() == want.size();
        for (std::size_t i = 0; ok && i < want.size(); ++i)
            ok = steps[i].kind == want[i].first && steps[i].first == want[i].second && steps[i].count == 1;
        P.eq("steps.recording_order", ok, 1);

        c.begin(frame(320, 200, 1.0f));
        c.gradient(Rect{ 0, 0, 5, 5 }, lin);
        c.gradient(Rect{ 0, 0, 5, 5 }, lin);
        funkgui::drawSteps(c.end(), steps);
        P.eq("steps.gradients_alone", steps.size() == 2 && steps[0].kind == K::gradient && steps[1].first == 1, 1);

        c.begin(frame(320, 200, 1.0f));
        c.rrect(1, 1, 10, 10, 0, kRed);
        c.shader(1, Rect{ 0, 0, 5, 5 });
        c.image(kPicture, Rect{ 0, 0, 5, 5 });
        c.rrect(1, 1, 10, 10, 0, kRed);
        funkgui::drawSteps(c.end(), steps);
        P.eq("steps.without_gradients", steps.size() == 4 && steps[0].kind == K::prims && steps[1].kind == K::shader
                                            && steps[2].kind == K::image && steps[3].kind == K::prims, 1);
    }

    // ---- expand, pixels, turns ----------------------------------------------------------------------------------------
    {
        GradientDraw d;
        d.rect = Rect{ 10, 20, 40, 30 };
        funkgui::Vtx v[6];
        funkgui::expandGradient(d, v);
        P.eq("expand.corners", v[0].x == 8.5f && v[0].y == 18.5f && v[2].x == 51.5f && v[2].y == 51.5f
                                   && v[0].d0[2] == -1.5f && v[2].d0[2] == 41.5f && v[2].d0[3] == 31.5f
                                   && v[1].x == 51.5f && v[5].y == 51.5f, 1);
        FrameInfo f = frame(100, 100, 2.0f);
        funkgui::PixelRect px = funkgui::gradientPixels(d, f, 200, 200);
        P.eq("pixels.apron", px.x == 17 && px.y == 37 && px.w == 86 && px.h == 66, 1);
        d.clipped = true;
        d.clip = Rect{ 20, 0, 10, 40 };
        px = funkgui::gradientPixels(d, f, 200, 200);
        P.eq("pixels.clip", px.x == 40 && px.y == 37 && px.w == 20 && px.h == 43, 1);
        double worst = 0.0;
        for (int i = 0; i < 3600; ++i)
        {
            const double a = i * 2.0 * kPi / 3600.0 + 0.0001;
            const double rr = 0.5 + (i % 7) * 13.0;
            const float x = static_cast<float>(std::sin(a) * rr), y = static_cast<float>(-std::cos(a) * rr);
            const double want = std::atan2(static_cast<double>(x), -static_cast<double>(y)) / (2.0 * kPi);
            double diff = std::abs(funkgui::gradientTurns(x, y) - (want - std::floor(want)));
            diff = std::min(diff, 1.0 - diff);
            worst = std::max(worst, diff);
        }
        std::printf("INFO     gradientTurns: largest error %.3g turns (%.3g radians)\n", worst, worst * 2.0 * kPi);
        P.le("turns.error_radians", worst * 2.0 * kPi, 2.0e-6);
        P.eq("turns.origin_is_zero", funkgui::gradientTurns(0.0f, 0.0f) == 0.0f, 1);
        P.near("turns.right_is_quarter", funkgui::gradientTurns(5.0f, 0.0f), 0.25, 1e-6);
        P.near("turns.down_is_half", funkgui::gradientTurns(0.0f, 5.0f), 0.5, 1e-6);
    }

    // ---- raster: SoftRaster against the reference -------------------------------------------------------------------
    {
        const int W = 4 + kCols * kCellW, H = 4 + kRows * kCellH;
        for (const float dpi : { 1.0f, 2.0f })
        {
            c.begin(frame(W, H, dpi));
            sheet(c);
            const PrimList& l = c.end();
            const Image soft = funkgui::rasterise(l, atlas, 1);
            const Image ref = referenceImage(l);
            const Diff d = compare(soft, ref, 1);
            const std::string k = dpi < 1.5f ? "raster.dpi1" : "raster.dpi2";
            const double share = d.samples > 0 ? static_cast<double>(d.over) / static_cast<double>(d.samples) : 1.0;
            std::printf("INFO     %s: %zu draws, %d x %d px; largest channel difference %d, %zu of %zu samples over 1 "
                        "(%.4f %%)\n", k.c_str(), l.gradients.size(), soft.w, soft.h, d.worst, d.over, d.samples,
                        share * 100.0);
            P.eq(k + ".draws", static_cast<int64_t>(l.gradients.size()), 72);
            P.eq(k + ".size", soft.w == ref.w && soft.h == ref.h, 1);
            // Rounding alone moves a channel by 1; a sample whose t lies within float's reach of a hard stop or a
            // tile's seam may take the other colour, so a few samples may differ by more.
            P.le(k + ".share_over_1", share, 0.0005);
            std::size_t drawn = 0;
            for (std::size_t i = 0; i + 3 < soft.rgba.size(); i += 4)
                if (soft.rgba[i] != kClear.r || soft.rgba[i + 1] != kClear.g || soft.rgba[i + 2] != kClear.b)
                    ++drawn;
            P.ge(k + ".drawn", static_cast<double>(drawn), 0.5 * static_cast<double>(soft.w) * soft.h);
            if (dpi > 1.5f)
            {
                const bool wrote = funkgui::writePng(soft, "canvas-gradient.png");
                std::printf("INFO     contact sheet %s canvas-gradient.png\n", wrote ? "written to" : "not written:");
                funkgui::writePng(ref, "canvas-gradient-reference.png");
            }
        }
    }
    funkgui::images::remove(kPicture);
    return P.finish();
}
