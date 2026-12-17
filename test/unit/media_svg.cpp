// FUNKGUI_TEST name=fg.media.svg timeout=300 gpu=0
//
// fg.media.svg (v0.29.0; media/Svg.h SvgDocument): parsing and rasterising SVG through the vendored nanosvg. Plain C++
// with no GPU and no file (test/unit/media_fixtures.h). Every configuration, natively and under node. Spec rows only.
//
// - size.*: the intrinsic size from width/height, from a viewBox alone, from width/height around a viewBox of another
//   aspect; fit() (xMidYMid meet).
// - raster.*: coverage and colour at known points at several sizes (1x, 2x, a box of another aspect letterboxed),
//   paths with strokes and dashes, a linear gradient's ramp, viewBox content centred.
// - tint.*: currentColor black with no tint, replaced by the tint (keeping fill-opacity, times the tint's alpha) while
//   other paints keep their colours; Tint::everything replacing them all.
// - refuse.*: what parse() and rasterise() refuse (no SVG, no size, absurd size, raster sizes), with a reason.
// - hostile.*: documents with absurd numbers (huge and overflowing coordinates, a tiny dash over a long path, a huge
//   stroke, a degenerate gradient) rasterise without a crash and in bounded time.
// - decode.*: media::decode() of an SVG is its intrinsic size.
// Writes media-svg-shapes.png and media-svg-icon.png (the rasters, 8x) into the test's sandbox.

#include "media_fixtures.h"

#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/media/Bitmap.h>
#include <funkgui/media/Svg.h>
#include <funkgui/test/Harness.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace T = funkgui::test;
namespace M = funkgui::media;
namespace F = media_fixtures;
using funkgui::Col;
using funkgui::Rect;

namespace
{
    struct Rgba
    {
        int r, g, b, a;
    };

    Rgba at(const M::Bitmap& b, int x, int y)
    {
        const uint8_t* p = b.rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(b.w)
                                            + static_cast<std::size_t>(x)) * 4u;
        return { p[0], p[1], p[2], p[3] };
    }

    // Opaque colour c at (x, y), within tol.
    bool is(const M::Bitmap& b, int x, int y, Rgba want, int tol = 2)
    {
        if (x < 0 || y < 0 || x >= b.w || y >= b.h)
            return false;
        const Rgba g = at(b, x, y);
        const bool ok = std::abs(g.r - want.r) <= tol && std::abs(g.g - want.g) <= tol && std::abs(g.b - want.b) <= tol
                        && std::abs(g.a - want.a) <= tol;
        if (!ok)
            std::printf("INFO     (%d, %d) = %d %d %d %d, want %d %d %d %d\n", x, y, g.r, g.g, g.b, g.a, want.r, want.g,
                        want.b, want.a);
        return ok;
    }

    bool clear(const M::Bitmap& b, int x, int y) { return x >= 0 && y >= 0 && x < b.w && y < b.h && at(b, x, y).a == 0; }

    std::string_view text(std::span<const uint8_t> s) { return { reinterpret_cast<const char*>(s.data()), s.size() }; }

    void writeBig(const M::Bitmap& b, int k, const char* path)
    {
        funkgui::Image img;
        img.w = b.w * k;
        img.h = b.h * k;
        img.rgba.resize(static_cast<std::size_t>(img.w) * static_cast<std::size_t>(img.h) * 4u);
        for (int y = 0; y < img.h; ++y)
            for (int x = 0; x < img.w; ++x)
            {
                const Rgba c = at(b, x / k, y / k);
                const bool light = ((x / 8) + (y / 8)) % 2 == 0;          // a checkerboard under the alpha
                const int bg = light ? 200 : 150;
                uint8_t* d = img.rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.w)
                                                + static_cast<std::size_t>(x)) * 4u;
                d[0] = static_cast<uint8_t>((c.r * c.a + bg * (255 - c.a)) / 255);
                d[1] = static_cast<uint8_t>((c.g * c.a + bg * (255 - c.a)) / 255);
                d[2] = static_cast<uint8_t>((c.b * c.a + bg * (255 - c.a)) / 255);
                d[3] = 255;
            }
        if (!funkgui::writePng(img, path))
            std::printf("INFO     no PNG written to %s\n", path);
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.media.svg", "", argc, argv);
    const Rgba red{ 255, 0, 0, 255 }, blue{ 0, 0, 255, 255 }, green{ 0, 255, 0, 255 }, yellow{ 255, 255, 0, 255 },
               black{ 0, 0, 0, 255 };
    std::string why;

    // ---- size ---------------------------------------------------------------------------------------------------------
    const M::SvgDocument shapes = M::SvgDocument::parse(text(F::svg_shapes), &why);
    P.eq("size.parsed", static_cast<bool>(shapes), 1);
    P.eq("size.width_height", shapes.width() == 40.0f && shapes.height() == 20.0f, 1);
    const M::SvgDocument viewbox = M::SvgDocument::parse(F::svg_viewbox);
    P.eq("size.viewbox_only", viewbox.width() == 200.0f && viewbox.height() == 100.0f, 1);
    const M::SvgDocument aspect = M::SvgDocument::parse(F::svg_aspect);
    P.eq("size.viewbox_other_aspect", aspect.width() == 100.0f && aspect.height() == 50.0f, 1);
    {
        const Rect r = shapes.fit({ 0.0f, 0.0f, 100.0f, 100.0f });
        P.eq("size.fit_meet", r.x == 0.0f && r.y == 25.0f && r.w == 100.0f && r.h == 50.0f, 1);
        const Rect t = shapes.fit({ 10.0f, 10.0f, 20.0f, 30.0f });
        P.eq("size.fit_meet_narrow", t.x == 10.0f && t.y == 20.0f && t.w == 20.0f && t.h == 10.0f, 1);
        const Rect e = M::SvgDocument{}.fit({ 1.0f, 2.0f, 3.0f, 4.0f });
        P.eq("size.fit_empty_document", e.x == 1.0f && e.w == 3.0f, 1);
    }

    // ---- raster -------------------------------------------------------------------------------------------------------
    {
        M::Bitmap b;
        P.eq("raster.1x_ok", shapes.rasterise(40, 20, b, nullptr, M::Tint::currentColor, &why) && b.w == 40 && b.h == 20, 1);
        P.eq("raster.1x_rect", is(b, 10, 10, red) && is(b, 0, 0, red) && is(b, 19, 19, red), 1);
        P.eq("raster.1x_circle", is(b, 30, 10, blue) && is(b, 25, 10, blue), 1);
        P.eq("raster.1x_outside", clear(b, 30, 0) && clear(b, 39, 19) && clear(b, 21, 1), 1);
        const Rgba edge = at(b, 22, 10);                         // the circle's left edge (x 22) is partly covered
        P.in("raster.1x_antialiased_edge", edge.a, 30, 225);

        P.eq("raster.2x", shapes.rasterise(80, 40, b) && is(b, 20, 20, red) && is(b, 60, 20, blue) && clear(b, 60, 2)
                              && clear(b, 79, 39), 1);
        writeBig(b, 4, "media-svg-shapes.png");
        // A square box: scale min(40/40, 40/20) = 1, the 40 x 20 drawing centred (rows 10..29).
        P.eq("raster.letterboxed", shapes.rasterise(40, 40, b) && clear(b, 10, 5) && is(b, 10, 20, red)
                                       && is(b, 30, 20, blue) && clear(b, 10, 34), 1);
        // Half size: the circle (r 4 at 15, 5).
        P.eq("raster.half", shapes.rasterise(20, 10, b) && is(b, 5, 5, red) && is(b, 15, 5, blue) && clear(b, 15, 0), 1);

        const M::SvgDocument path = M::SvgDocument::parse(F::svg_path);
        P.eq("raster.path_parsed", path.width() == 32.0f && path.height() == 32.0f, 1);
        P.eq("raster.path_fill", path.rasterise(32, 32, b) && is(b, 16, 20, green), 1);
        P.eq("raster.path_stroke", is(b, 16, 3, black, 60) || is(b, 16, 4, black, 60), 1);
        int dashBlue = 0, dashGap = 0;
        for (int x = 2; x < 8; ++x)
        {
            const Rgba c = at(b, x, 2);
            dashBlue += c.b > 150 && c.a > 150 ? 1 : 0;
            dashGap += c.a < 100 ? 1 : 0;
        }
        P.eq("raster.dashed_stroke", dashBlue >= 2 && dashGap >= 1, 1);

        const M::SvgDocument grad = M::SvgDocument::parse(F::svg_gradient);
        P.eq("raster.gradient_ok", grad.rasterise(100, 10, b), 1);
        const Rgba g0 = at(b, 2, 5), g1 = at(b, 50, 5), g2 = at(b, 97, 5);
        P.le("raster.gradient_dark_left", g0.r, 20);
        P.in("raster.gradient_mid", g1.r, 110, 145);
        P.ge("raster.gradient_light_right", g2.r, 235);
        P.eq("raster.gradient_grey", g1.r == g1.g && g1.g == g1.b && g1.a == 255, 1);

        P.eq("raster.viewbox_centred", viewbox.rasterise(100, 100, b) && clear(b, 50, 10) && is(b, 25, 50, green)
                                           && is(b, 75, 50, yellow) && clear(b, 50, 90), 1);
        P.eq("raster.viewbox_meet_in_size", aspect.rasterise(100, 50, b) && clear(b, 10, 25) && is(b, 50, 25, blue)
                                                && clear(b, 90, 25) && is(b, 26, 1, blue), 1);
    }

    // ---- tint ---------------------------------------------------------------------------------------------------------
    {
        const M::SvgDocument icon = M::SvgDocument::parse(F::svg_icon);
        P.eq("tint.uses_current_color", icon.usesCurrentColor() && !shapes.usesCurrentColor(), 1);
        M::Bitmap b;
        P.eq("tint.none_is_black", icon.rasterise(24, 24, b) && is(b, 12, 12, black) && is(b, 1, 1, red), 1);
        P.in("tint.none_keeps_fill_opacity", at(b, 23, 23).a, 120, 135);
        const Col sky{ 0, 128, 255, 255 };
        P.eq("tint.current_color", icon.rasterise(24, 24, b, &sky) && is(b, 12, 12, { 0, 128, 255, 255 })
                                       && is(b, 1, 1, red), 1);
        const Rgba half = at(b, 23, 23);
        P.eq("tint.current_color_keeps_opacity", half.r == 0 && half.g >= 125 && half.g <= 130 && half.b == 255 && half.a >= 120
                                                     && half.a <= 135, 1);
        writeBig(b, 8, "media-svg-icon.png");
        P.eq("tint.everything", icon.rasterise(24, 24, b, &sky, M::Tint::everything) && is(b, 1, 1, { 0, 128, 255, 255 })
                                    && is(b, 12, 12, { 0, 128, 255, 255 }), 1);
        const Col faint{ 255, 255, 255, 128 };
        P.eq("tint.alpha_multiplies", icon.rasterise(24, 24, b, &faint) && is(b, 12, 12, { 255, 255, 255, 128 })
                                          && is(b, 1, 1, red), 1);
        P.eq("tint.leaves_document_unchanged", icon.rasterise(24, 24, b) && is(b, 12, 12, black), 1);
        P.eq("tint.shapes_everything", shapes.rasterise(40, 20, b, &sky, M::Tint::everything)
                                           && is(b, 10, 10, { 0, 128, 255, 255 }) && is(b, 30, 10, { 0, 128, 255, 255 }), 1);
    }

    // ---- refuse -------------------------------------------------------------------------------------------------------
    {
        const auto refused = [&](std::string_view t) {
            why.clear();
            const M::SvgDocument d = M::SvgDocument::parse(t, &why);
            if (!d)
                std::printf("INFO     refused: %s\n", why.c_str());
            return !d && !why.empty();
        };
        P.eq("refuse.empty", refused(""), 1);
        P.eq("refuse.not_markup", refused("just words"), 1);
        P.eq("refuse.no_size", refused("<svg xmlns='http://www.w3.org/2000/svg'></svg>"), 1);
        P.eq("refuse.absurd_size", refused("<svg width='1e9' height='10'><rect width='5' height='5'/></svg>"), 1);
        P.eq("refuse.tiny_size", refused("<svg width='1e-9' height='1e-9'><rect width='5' height='5'/></svg>"), 1);
        M::Bitmap b;
        P.eq("refuse.raster_zero", shapes.rasterise(0, 10, b, nullptr, M::Tint::currentColor, &why) == false && b.empty(), 1);
        P.eq("refuse.raster_too_large", shapes.rasterise(5000, 10, b) == false, 1);
        P.eq("refuse.empty_document_raster", M::SvgDocument{}.rasterise(10, 10, b) == false, 1);
        M::SvgDocument moved = M::SvgDocument::parse(F::svg_shapes);
        M::SvgDocument into = std::move(moved);
        P.eq("refuse.moved_from_is_empty", !moved && static_cast<bool>(into) && into.width() == 40.0f, 1);
    }

    // ---- hostile ------------------------------------------------------------------------------------------------------
    {
        const char* docs[] = {
            "<svg width='10' height='10'><path d='M0 0 L1e38 5 L-1e38 5z' fill='red'/></svg>",
            "<svg width='10' height='10'><path d='M0 0 L9e39 5 L5 9e39z' fill='red' stroke='blue'/></svg>",
            "<svg width='10' height='10'><path d='M0 0 L100000 0 L100000 100000 Z' fill='none' stroke='red' "
            "stroke-dasharray='0.0001 0.0001'/></svg>",
            "<svg width='10' height='10'><circle cx='5' cy='5' r='4' stroke='red' stroke-width='1e30' "
            "stroke-linecap='round' stroke-linejoin='round'/></svg>",
            "<svg width='10' height='10'><defs><linearGradient id='g' x1='0' x2='0' y1='0' y2='0' "
            "gradientUnits='userSpaceOnUse'><stop offset='nan' stop-color='red'/><stop offset='1e40' stop-color='blue'/>"
            "</linearGradient></defs><rect width='10' height='10' fill='url(#g)'/></svg>",
            "<svg width='10' height='10' viewBox='0 0 1e-30 1e-30'><rect width='1' height='1'/></svg>",
            "<svg width='10' height='10'><g transform='scale(1e30)'><g transform='scale(1e30)'><rect width='1' "
            "height='1'/></g></g></svg>",
            "<svg width='10' height='10'><rect width='5' height='5' opacity='nan' fill-opacity='1e39'/></svg>",
            "<svg width='10' height='10'><polygon points='1,1 2 3 4,4 5'/><polyline points=''/><path d='M'/></svg>",
        };
        int survived = 0, i = 0;
        for (const char* d : docs)
        {
            const M::SvgDocument doc = M::SvgDocument::parse(std::string_view(d));
            M::Bitmap b;
            const bool ok = !doc || (doc.rasterise(64, 64, b) && b.w == 64 && b.rgba.size() == 64u * 64u * 4u
                                     && doc.rasterise(1, 1, b) && doc.rasterise(4096, 3, b));
            std::printf("INFO     hostile %d: %s\n", i++, !doc ? "refused" : ok ? "rasterised" : "FAILED");
            survived += ok ? 1 : 0;
        }
        P.eq("hostile.all_survive", survived, static_cast<int>(sizeof docs / sizeof docs[0]));
    }

    // ---- decode -------------------------------------------------------------------------------------------------------
    {
        M::Bitmap b;
        P.eq("decode.intrinsic_size", M::decode(F::svg_shapes, b) && b.w == 40 && b.h == 20 && is(b, 10, 10, red), 1);
        P.eq("decode.viewbox_size", M::decode(F::svg_viewbox, b) && b.w == 200 && b.h == 100 && is(b, 150, 50, yellow), 1);
        const std::string big = "<svg width='10000' height='5000'><rect width='10000' height='5000' fill='red'/></svg>";
        P.eq("decode.large_fitted", M::decode({ reinterpret_cast<const uint8_t*>(big.data()), big.size() }, b)
                                        && b.w == 4096 && b.h == 2048 && is(b, 2000, 1000, red), 1);
    }

    return P.finish();
}
