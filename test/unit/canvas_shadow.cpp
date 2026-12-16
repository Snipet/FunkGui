// FUNKGUI_TEST name=fg.canvas.shadow timeout=300 gpu=0
//
// fg.canvas.shadow (v0.29.0, Canvas::shadow): CSS's outer box-shadow as one soft rrect primitive. Plain C++ with no
// GPU: every configuration. Spec rows only.
// - record.*: one rrect primitive (the main batch: no side draw), its geometry (offset, spread), softness
//   (Canvas::kShadowSoftPerSigma * blur / 2), corner radii (CSS's spread rule, then at least kShadowCornerPerSigma *
//   sigma, at most half the shorter side), the colour's alpha scaled for a small box, a crisp shadow for blur 0, and
//   nothing for what Canvas.h says records nothing.
// - gauss.*: SoftRaster's pixels (dpi 1, one sample a pixel, a white shadow over black) against a Gaussian blur of the
//   same box (sigma = blur / 2), computed numerically: for several boxes, radii, spreads and blurs, the largest and
//   the mean difference of the shadow's coverage. The bounds are the measured errors with a little room; the numbers
//   are printed. A contact sheet of the shadows is written to canvas-shadow.png in the test's sandbox.

#include <funkgui/canvas/Canvas.h>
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
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::FrameInfo;
using funkgui::Image;
using funkgui::Prim;
using funkgui::PrimList;
using funkgui::Rect;

namespace
{
    FrameInfo frame(int w, int h, float dpi)
    {
        FrameInfo f;
        f.logicalW = w;
        f.logicalH = h;
        f.dpi = dpi;
        f.clear = Col{ 0, 0, 0, 255 };
        f.fixedClock = true;
        return f;
    }

    double sdf(double x, double y, double hx, double hy, double r)
    {
        r = std::min(r, std::min(hx, hy));
        const double qx = std::abs(x) - hx + r, qy = std::abs(y) - hy + r;
        return std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - r;
    }

    // CSS's spread radius (Backgrounds 3), for the reference's shape.
    double spreadRadius(double r, double s)
    {
        if (r <= 0.0)
            return 0.0;
        if (s >= 0.0)
        {
            const double ratio = r / s;
            if (s == 0.0 || ratio >= 1.0)
                return r + s;
            const double k = ratio - 1.0;
            return r + s * (1.0 + k * k * k);
        }
        return std::max(0.0, r + s);
    }

    struct Case
    {
        float w, h, radius, blur, spread, dx, dy;
    };

    // The Gaussian blur (sigma = blur / 2) of the shadow's shape (the box grown by spread, CSS's radii), sampled at
    // the pixel centres of a W x H frame at dpi 1: the shape on a grid of quarter px, blurred separably.
    std::vector<double> gaussian(const Case& k, float bx, float by, int W, int H)
    {
        constexpr double step = 0.25;
        const int gw = W * 4, gh = H * 4;
        const double hx = k.w * 0.5 + k.spread, hy = k.h * 0.5 + k.spread;
        const double cx = bx + k.w * 0.5 + k.dx, cy = by + k.h * 0.5 + k.dy;
        const double r = spreadRadius(std::min<double>(k.radius, std::min(k.w, k.h) * 0.5), k.spread);
        std::vector<double> a(static_cast<std::size_t>(gw) * gh), b(a.size());
        for (int j = 0; j < gh; ++j)
            for (int i = 0; i < gw; ++i)
                a[static_cast<std::size_t>(j) * gw + i] =
                    sdf((i + 0.5) * step - cx, (j + 0.5) * step - cy, hx, hy, r) <= 0.0 ? 1.0 : 0.0;
        const double sigma = k.blur * 0.5;
        const int taps = static_cast<int>(std::ceil(4.0 * sigma / step));
        std::vector<double> kernel(static_cast<std::size_t>(2 * taps + 1));
        double sum = 0.0;
        for (int t = -taps; t <= taps; ++t)
            sum += kernel[static_cast<std::size_t>(t + taps)] = std::exp(-(t * step) * (t * step) / (2 * sigma * sigma));
        for (double& v : kernel)
            v /= sum;
        for (int j = 0; j < gh; ++j)
            for (int i = 0; i < gw; ++i)
            {
                double s = 0.0;
                for (int t = -taps; t <= taps; ++t)
                {
                    const int x = i + t;
                    if (x >= 0 && x < gw)
                        s += kernel[static_cast<std::size_t>(t + taps)] * a[static_cast<std::size_t>(j) * gw + x];
                }
                b[static_cast<std::size_t>(j) * gw + i] = s;
            }
        std::vector<double> out(static_cast<std::size_t>(W) * H);
        // A pixel centre (x + 0.5) lies between grid cells 4x + 1 and 4x + 2: their mean (a linear interpolation).
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
            {
                double v = 0.0;
                for (int jj = 4 * y + 1; jj <= 4 * y + 2; ++jj)
                    for (int ii = 4 * x + 1; ii <= 4 * x + 2; ++ii)
                    {
                        double s = 0.0;
                        for (int t = -taps; t <= taps; ++t)
                        {
                            const int yy = jj + t;
                            if (yy >= 0 && yy < gh)
                                s += kernel[static_cast<std::size_t>(t + taps)] * b[static_cast<std::size_t>(yy) * gw + ii];
                        }
                        v += s;
                    }
                out[static_cast<std::size_t>(y) * W + x] = v * 0.25;
            }
        return out;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.canvas.shadow", "", argc, argv);
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    Canvas c(atlas);

    // ---- record -----------------------------------------------------------------------------------------------------
    {
        c.begin(frame(200, 200, 1.0f));
        c.shadow(Rect{ 40, 50, 60, 30 }, 6.0f, 3.0f, 4.0f, 10.0f, 2.0f, Col{ 0, 0, 0, 200 });
        const PrimList& l = c.end();
        P.eq("record.one_prim", l.prims.size() == 1 && l.gradients.empty() && l.images.empty(), 1);
        if (l.prims.size() == 1)
        {
            const Prim& p = l.prims[0];
            const float soft = Canvas::kShadowSoftPerSigma * 5.0f;
            const float pad = 1.5f + soft;
            // The box grown by 2 and moved by (3, 4): x 41, y 52, w 64, h 34.
            P.eq("record.geometry", p.x0 == 41.0f - pad && p.y0 == 52.0f - pad && p.x1 == 41.0f + 64.0f + pad
                                        && p.y1 == 52.0f + 34.0f + pad && p.d0[2] == 32.0f && p.d0[3] == 17.0f, 1);
            P.eq("record.rrect_with_softness", p.d2[2] == 0.0f && p.d2[1] == soft && p.d2[0] == 0.0f, 1);
            // Radius 6 + spread 2 = 8, then at least 1.75 * 5 = 8.75.
            P.eq("record.radii", p.d1[0] == 8.75f && p.d1[1] == 8.75f && p.d1[2] == 8.75f && p.d1[3] == 8.75f, 1);
            P.eq("record.colour_kept_for_a_large_box", (p.c0 >> 24) == 200u && (p.c0 & 0xffffffu) == 0u, 1);
        }

        c.begin(frame(200, 200, 1.0f));
        c.shadow(Rect{ 40, 50, 60, 30 }, 0.0f, 1.0f, 2.0f, 30.0f, 0.0f, 3.0f, 3.0f, 0.0f, Col{ 0, 0, 0, 255 });
        c.shadow(Rect{ 40, 50, 4, 4 }, 0.0f, 0.0f, 0.0f, 20.0f, 0.0f, Col{ 0, 0, 0, 255 });
        c.shadow(Rect{ 40, 50, 60, 30 }, 10.0f, 0.0f, 0.0f, 0.0f, -4.0f, Col{ 0, 0, 0, 255 });
        c.shadow(Rect{ 40, 50, 60, 30 }, 0.0f, 0.0f, 0.0f, 0.0f, 5.0f, Col{ 0, 0, 0, 255 });
        const PrimList& m = c.end();
        P.eq("record.count", static_cast<int64_t>(m.prims.size()), 4);
        if (m.prims.size() == 4)
        {
            // Four radii: 0 -> at least 1.75 * 1.5; 30 -> clamped to 15 (half of 30).
            P.eq("record.four_radii", m.prims[0].d1[0] == 2.625f && m.prims[0].d1[3] == 15.0f, 1);
            P.eq("record.small_box_fainter", (m.prims[1].c0 >> 24) < 80u, 1);
            std::printf("INFO     a 4 x 4 box under blur 20: alpha %u of 255\n", m.prims[1].c0 >> 24);
            P.eq("record.blur0_crisp", m.prims[2].d2[1] == 0.0f && m.prims[2].d1[0] == 6.0f
                                           && m.prims[2].d0[2] == 26.0f && (m.prims[2].c0 >> 24) == 255u, 1);
            P.eq("record.sharp_corner_stays_sharp", m.prims[3].d1[0] == 0.0f && m.prims[3].d0[2] == 35.0f, 1);
        }

        c.begin(frame(200, 200, 1.0f));
        const float nan = std::nanf("");
        c.shadow(Rect{ 0, 0, 0, 10 }, 0, 0, 0, 4, 0, Col{ 0, 0, 0, 255 });
        c.shadow(Rect{ 0, 0, 10, 10 }, 0, 0, 0, 4, -5, Col{ 0, 0, 0, 255 });
        c.shadow(Rect{ 0, 0, 10, 10 }, 0, 0, 0, -1, 0, Col{ 0, 0, 0, 255 });
        c.shadow(Rect{ 0, 0, 10, 10 }, 0, nan, 0, 4, 0, Col{ 0, 0, 0, 255 });
        c.shadow(Rect{ 0, 0, 10, 10 }, 0, 0, 0, 4, 0, Col{ 0, 0, 0, 0 });
        P.eq("record.nothing", static_cast<int64_t>(c.end().prims.size()), 0);
    }

    // ---- gauss --------------------------------------------------------------------------------------------------------
    {
        const Case cases[] = {
            { 60, 40, 0, 8, 0, 0, 0 },   { 60, 40, 8, 8, 0, 3, 4 },   { 80, 30, 4, 16, 2, 0, 6 },
            { 40, 40, 20, 12, 0, 0, 0 }, { 12, 12, 0, 12, 0, 0, 0 },  { 8, 8, 4, 16, 0, 0, 0 },
            { 50, 30, 6, 4, -3, 2, 2 },  { 70, 50, 12, 24, 4, 0, 8 }, { 30, 60, 0, 2, 6, 0, 0 },
        };
        constexpr int kCell = 200;
        constexpr int nCases = static_cast<int>(sizeof cases / sizeof cases[0]);
        double worstAll = 0.0, worstStraight = 0.0;
        Image sheet;
        sheet.w = kCell * 3;
        sheet.h = kCell * 3;
        sheet.rgba.assign(static_cast<std::size_t>(sheet.w) * sheet.h * 4u, 0);
        for (int i = 0; i < nCases; ++i)
        {
            const Case& k = cases[i];
            const float bx = kCell * 0.5f - k.w * 0.5f, by = kCell * 0.5f - k.h * 0.5f;
            c.begin(frame(kCell, kCell, 1.0f));
            c.shadow(Rect{ bx, by, k.w, k.h }, k.radius, k.dx, k.dy, k.blur, k.spread, Col{ 255, 255, 255, 255 });
            const Image img = funkgui::rasterise(c.end(), atlas, 1);
            const std::vector<double> ref = gaussian(k, bx, by, kCell, kCell);
            double worst = 0.0, sum = 0.0;
            for (int y = 0; y < kCell; ++y)
                for (int x = 0; x < kCell; ++x)
                {
                    const double got = img.rgba[(static_cast<std::size_t>(y) * kCell + x) * 4u] / 255.0;
                    const double diff = std::abs(got - ref[static_cast<std::size_t>(y) * kCell + x]);
                    worst = std::max(worst, diff);
                    sum += diff;
                    const int sx = (i % 3) * kCell + x, sy = (i / 3) * kCell + y;
                    uint8_t* o = &sheet.rgba[(static_cast<std::size_t>(sy) * sheet.w + sx) * 4u];
                    o[0] = img.rgba[(static_cast<std::size_t>(y) * kCell + x) * 4u];
                    o[1] = static_cast<uint8_t>(std::lround(ref[static_cast<std::size_t>(y) * kCell + x] * 255.0));
                    o[2] = o[0];
                    o[3] = 255;
                }
            const double mean = sum / (kCell * kCell);
            std::printf("INFO     box %gx%g radius %g blur %g spread %g: largest coverage difference %.4f, mean %.5f\n",
                        static_cast<double>(k.w), static_cast<double>(k.h), static_cast<double>(k.radius),
                        static_cast<double>(k.blur), static_cast<double>(k.spread), worst, mean);
            worstAll = std::max(worstAll, worst);
            if (k.radius == 0.0f && k.w >= 4.0f * k.blur && k.h >= 4.0f * k.blur)
                worstStraight = std::max(worstStraight, worst);
            P.le("gauss.case" + std::to_string(i) + ".largest", worst, 0.12);
            P.le("gauss.case" + std::to_string(i) + ".mean", mean, 0.012);
        }
        std::printf("INFO     largest coverage difference over every case %.4f; over sharp boxes large against the blur "
                    "%.4f\n", worstAll, worstStraight);
        funkgui::writePng(sheet, "canvas-shadow.png");   // magenta/green: SoftRaster above / below the Gaussian
    }
    return P.finish();
}
