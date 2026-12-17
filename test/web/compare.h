#pragma once

// The browser pages' comparison of a frame WebGL2 drew with SoftRaster's image of the same PrimList (v0.29.0, factored
// out of test/web/page.cpp for test/web/view.cpp; page.cpp and host.cpp keep their own copies, unchanged). Not a test:
// a header of the pages, plain C++ (no Emscripten header), so it compiles wherever it is included.
//
// The rule is the sink page's (page.cpp has the measurements the bounds come from): a frame passes when no sample
// differs by more than kWorst and at most kOverPerMille per mille of its samples by more than kTolerance. A gradient's
// discontinuities (a hard stop, a repeat's seam, a conic's start through a pixel centre) are ties that a float decides
// either way: takeSeamTies() gives such a sample SoftRaster's value before the comparison when SoftRaster's own 3 x 3
// neighbourhood of it holds an edge (two values differ by more than kWorst in that channel) and WebGL's value lies
// within that neighbourhood's range (with kWorst of room); at most kTiesPerMille per mille may be taken so.

#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Col.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace fgweb
{
    constexpr int    kTolerance = 2;             // "over tolerance" counts the samples that differ by more than this
    constexpr int    kWorst = 16;                // no sample may differ by more
    constexpr double kOverPerMille = 10.0;       // at most this share of a frame's samples may be over kTolerance
    constexpr double kTiesPerMille = 1.0;        // at most this share may be taken as ties on a gradient's edges
    constexpr int    kBins = 10;                 // |difference| 0..8, then 9 or more

    struct Diff
    {
        bool        sameSize = false;
        int         worst = 0, worstX = 0, worstY = 0, worstChannel = 0, worstGl = 0, worstSoft = 0;
        std::size_t samples = 0, over = 0;
        std::size_t histogram[kBins] = {};
    };

    inline Diff compare(const funkgui::Image& gl, const funkgui::Image& soft)
    {
        Diff d;
        d.sameSize = gl.w == soft.w && gl.h == soft.h && gl.w > 0 && gl.rgba.size() == soft.rgba.size()
                  && gl.rgba.size() == static_cast<std::size_t>(gl.w) * static_cast<std::size_t>(gl.h) * 4u;
        if (!d.sameSize)
            return d;
        d.samples = gl.rgba.size();
        for (std::size_t i = 0; i < gl.rgba.size(); ++i)
        {
            const int delta = std::abs(static_cast<int>(gl.rgba[i]) - static_cast<int>(soft.rgba[i]));
            ++d.histogram[std::min(delta, kBins - 1)];
            if (delta > kTolerance)
                ++d.over;
            if (delta > d.worst)
            {
                d.worst = delta;
                d.worstX = static_cast<int>((i / 4u) % static_cast<std::size_t>(gl.w));
                d.worstY = static_cast<int>((i / 4u) / static_cast<std::size_t>(gl.w));
                d.worstChannel = static_cast<int>(i % 4u);
                d.worstGl = gl.rgba[i];
                d.worstSoft = soft.rgba[i];
            }
        }
        return d;
    }

    inline double overPerMille(const Diff& d) noexcept
    {
        return d.samples > 0 ? static_cast<double>(d.over) * 1000.0 / static_cast<double>(d.samples) : 0.0;
    }

    inline bool within(const Diff& d) noexcept
    {
        return d.sameSize && d.worst <= kWorst && overPerMille(d) <= kOverPerMille;
    }

    inline std::string describe(const Diff& d)
    {
        if (!d.sameSize)
            return "the images differ in size";
        char text[512];
        int n = std::snprintf(text, sizeof text,
                              "largest channel difference %d (WebGL %d, SoftRaster %d, channel %c at %d,%d); %zu of "
                              "%zu samples over %d (%.2f per mille); samples by |difference|",
                              d.worst, d.worstGl, d.worstSoft, "rgba"[d.worstChannel], d.worstX, d.worstY, d.over,
                              d.samples, kTolerance, overPerMille(d));
        for (int b = 0; b < kBins && n > 0 && static_cast<std::size_t>(n) < sizeof text; ++b)
            if (d.histogram[b] != 0 || b <= kTolerance)
                n += std::snprintf(text + n, sizeof text - static_cast<std::size_t>(n),
                                   b + 1 < kBins ? " %d: %zu" : " %d or more: %zu", b, d.histogram[b]);
        return text;
    }

    inline std::size_t takeSeamTies(funkgui::Image& gl, const funkgui::Image& soft)
    {
        if (gl.w != soft.w || gl.h != soft.h || gl.rgba.size() != soft.rgba.size()
            || gl.rgba.size() != static_cast<std::size_t>(gl.w) * static_cast<std::size_t>(gl.h) * 4u)
            return 0;
        std::size_t ties = 0;
        const funkgui::Image glBefore = gl;
        for (int y = 0; y < gl.h; ++y)
            for (int x = 0; x < gl.w; ++x)
                for (int ch = 0; ch < 4; ++ch)
                {
                    const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(gl.w)
                                           + static_cast<std::size_t>(x)) * 4u + static_cast<std::size_t>(ch);
                    const int g = glBefore.rgba[i], r = soft.rgba[i];
                    if (std::abs(g - r) <= kWorst)
                        continue;
                    int lo = 255, hi = 0;
                    for (int ny = std::max(0, y - 1); ny <= std::min(gl.h - 1, y + 1); ++ny)
                        for (int nx = std::max(0, x - 1); nx <= std::min(gl.w - 1, x + 1); ++nx)
                        {
                            const int v = soft.rgba[(static_cast<std::size_t>(ny) * static_cast<std::size_t>(gl.w)
                                                     + static_cast<std::size_t>(nx)) * 4u
                                                    + static_cast<std::size_t>(ch)];
                            lo = std::min(lo, v);
                            hi = std::max(hi, v);
                        }
                    if (hi - lo > kWorst && g >= lo - kWorst && g <= hi + kWorst)
                    {
                        gl.rgba[i] = static_cast<uint8_t>(r);
                        ++ties;
                    }
                }
        return ties;
    }

    // Pixels that are not the clear colour.
    inline std::size_t drawnPixels(const funkgui::Image& image, funkgui::Col clear)
    {
        std::size_t n = 0;
        for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4)
            if (image.rgba[i] != clear.r || image.rgba[i + 1] != clear.g || image.rgba[i + 2] != clear.b)
                ++n;
        return n;
    }

    // Pixels of `a` and `b` (the same size) that differ in any channel, within the device-px rectangle given.
    inline std::size_t changedPixels(const funkgui::Image& a, const funkgui::Image& b, int x0, int y0, int x1, int y1)
    {
        if (a.w != b.w || a.h != b.h || a.rgba.size() != b.rgba.size())
            return 0;
        std::size_t n = 0;
        for (int y = std::max(0, y0); y < std::min(a.h, y1); ++y)
            for (int x = std::max(0, x0); x < std::min(a.w, x1); ++x)
            {
                const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(a.w)
                                       + static_cast<std::size_t>(x)) * 4u;
                if (a.rgba[i] != b.rgba[i] || a.rgba[i + 1] != b.rgba[i + 1] || a.rgba[i + 2] != b.rgba[i + 2])
                    ++n;
            }
        return n;
    }
}
